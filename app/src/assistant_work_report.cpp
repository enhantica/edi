// SPDX-License-Identifier: BSD-3-Clause
#include "assistant_work_report.hpp"
#include "engine_setup.hpp"
#include "assistant_view_model.hpp"
#include "assistant_file_primitives.hpp"
#include "assistant_result.hpp"
#include "background.hpp"
#include "codex_agent.hpp"
#include "crysta/project_output.hpp"
#include "project_folder_lock.hpp"
#include "test_observer.hpp"
#include "edi/assistant_limits.hpp"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QJsonDocument>
#include <QPointer>
#include <QThread>
#include <QtCore/qarraydata.h>
#include <cstddef>
#include <initializer_list>
#include <string>
#include <string_view>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QUuid>
#include <algorithm>
#include <array>
#include <optional>
#include <atomic>
#include <limits>
#include <mutex>
#include <utility>
#include <stdexcept>
#if defined(Q_OS_UNIX) && !defined(__EMSCRIPTEN__)
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace edi_app {
namespace {
using L=edi::assistant::Limits;
using Object=QJsonObject;
constexpr const char* reportSchema="edi.assistant.work-report/1";
QString decimal(quint64 n) { return QString::number(n); }
Object observed(const QJsonValue& v) { return work_report_observed(v); }
Object missing(const char* reason="not_observed") { return work_report_missing(reason); }
Object receiptBase(const QString& id,const QString& scope,quint64 revision,const char* disposition) {
    return {{"id",id.isEmpty()?QJsonValue(QJsonValue::Null):QJsonValue(id)},
        {"phase","terminal"},{"disposition",QLatin1StringView(disposition)},
        {"scope_id",scope.isEmpty()?missing("not_present"):observed(scope)},
        {"snapshot_revision",observed(decimal(revision))},{"scope_retired",false},
        {"complete_evidence",false},{"coverage",work_report_receipt_coverage()},
        {"artifact",missing("not_present")},{"project_mirror",missing("not_observed")},{"error_code",missing("not_present")},{"recovery_required",false}};
}
struct ReportMirror {
    QString root,identity;
    std::shared_ptr<const void> lease;
    std::shared_ptr<std::atomic<bool>> current;
};
struct FileResult { Object artifact; const char* disposition="failed_precommit"; bool recovery=false; };
// One existing writer's completion metadata, not another request or task queue.
struct WriterCompletion {
    using Fallback=std::pair<Object,QVariantMap>;
    static constexpr std::size_t publicationCases=5,cases=2*publicationCases;
    enum Delivery { Pending,Queued,Delivering,Settled,Unavailable };
    const QString scope,rootIdentity;
    const std::array<Fallback,cases> fallback;
    std::atomic<unsigned> outcome{0};
    std::atomic<Delivery> delivery{Pending};
    std::atomic<bool> consumed{false};
    WriterCompletion(QString originalScope,QString originalRootIdentity,std::array<Fallback,cases> receipts)
        :scope(std::move(originalScope)),rootIdentity(std::move(originalRootIdentity)),fallback(std::move(receipts)) {}

    void publication(const FileResult& result) noexcept {
        const unsigned selected=std::string_view(result.disposition)=="saved" || std::string_view(result.disposition)=="committed_unverified"?3:
            std::string_view(result.disposition)=="publication_indeterminate"?4:
            std::string_view(result.disposition)=="writer_busy_or_recovery_required"?2:result.recovery?1:0;
        outcome.store(selected,std::memory_order_release);
    }
    void unavailable() noexcept {
        auto expected=Pending;
        (void)delivery.compare_exchange_strong(expected,Unavailable,std::memory_order_acq_rel);
        // Successful original Queued/Delivering/Settled work is never consumed
        // as an unavailable path, even during old/new owner reentry.
    }
    bool beginDelivery() noexcept {
        auto observed=delivery.load(std::memory_order_acquire);
        while(observed==Pending || observed==Queued)
            if(delivery.compare_exchange_weak(observed,Delivering,std::memory_order_acq_rel))return true;
        return false;
    }
};
struct WriterWorkerLease {
    std::shared_ptr<WriterCompletion> completion;
    explicit WriterWorkerLease(std::shared_ptr<WriterCompletion> cell):completion(std::move(cell)) {}
    ~WriterWorkerLease() {
        // Last actual original worker capture is gone. If launch never queued
        // a completion, no future write remains hidden behind a failed launch.
        auto expected=WriterCompletion::Pending;
        (void)completion->delivery.compare_exchange_strong(expected,WriterCompletion::Unavailable,std::memory_order_acq_rel);
    }
};
std::array<WriterCompletion::Fallback,WriterCompletion::cases> completionFallbacks(const Object& receipt) {
    std::array<WriterCompletion::Fallback,WriterCompletion::cases> result;
    constexpr const char* dispositions[]={"failed_precommit","failed_precommit","writer_busy_or_recovery_required","committed_unverified","publication_indeterminate"};
    for(std::size_t i=0;i<result.size();++i) {
        auto terminal=receipt;terminal["phase"]="terminal";terminal["disposition"]=QLatin1StringView(dispositions[i%WriterCompletion::publicationCases]);
        terminal["scope_retired"]=i>=WriterCompletion::publicationCases;
        terminal["recovery_required"]=i%WriterCompletion::publicationCases!=0;terminal["artifact"]=missing("not_observed");
        terminal["error_code"]=observed("completion_dispatch_unavailable");
        auto covered=terminal.value("coverage").toObject();covered["reason"]="storage";terminal["coverage"]=covered;
        auto variant=terminal.toVariantMap();result[i]={std::move(terminal),std::move(variant)};
    }return result;
}

#if defined(Q_OS_UNIX) && !defined(__EMSCRIPTEN__)
using namespace assistant_files;
void checkDirectory(int fd,mode_t forbidden=0077) {
    struct stat s{};
    if(::fstat(fd,&s) || !S_ISDIR(s.st_mode) || s.st_uid!=::getuid() || (s.st_mode&forbidden))
        throw std::runtime_error("Work report directory ownership");
}
Fd childDirectory(int parent,const char* name,mode_t forbidden=0077) {
    if(::mkdirat(parent,name,0700) && errno!=EEXIST)throw std::runtime_error("Work report directory");
    Fd fd(::openat(parent,name,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));checkDirectory(fd.n,forbidden);return fd;
}
void privateFile(int fd) {
    struct stat s{};
    if(::fstat(fd,&s) || !S_ISREG(s.st_mode) || s.st_uid!=::getuid() || s.st_nlink!=1 || (s.st_mode&0077) || s.st_size<0)
        throw std::runtime_error("Work report file ownership");
}
QByteArray fileHash(int fd,quint64 expected) {
    privateFile(fd);const Identity identity(fd);
    if(::lseek(fd,0,SEEK_SET)<0)throw std::runtime_error("Work report readback");
    QCryptographicHash hash(QCryptographicHash::Sha256);
    std::array<char,edi::assistant::SelectedFileLimits::read_bytes> block{};quint64 count=0;
    for(;;) {
        auto n=::read(fd,block.data(),block.size());
        if(n<0){if(errno==EINTR)continue;throw std::runtime_error("Work report readback");}
        if(!n)break;
        if(static_cast<quint64>(n)>expected-count)throw std::runtime_error("Work report size changed");
        count+=static_cast<quint64>(n);hash.addData(QByteArrayView(block.data(),n));
    }
    if(count!=expected || !identity.unchanged(fd))throw std::runtime_error("Work report changed");
    return hash.result().toHex();
}
QString identityToken(const Identity& id) {
    return QString::number(static_cast<qulonglong>(id.value.st_dev))+u':'+QString::number(static_cast<qulonglong>(id.value.st_ino));
}
// Opens the report that is already in the folder; false when there is none.
bool openPriorReport(int folder,Fd& oldFile,std::optional<Identity>& oldId) {
    struct stat existing{};
    if(!::fstatat(folder,"work-report.json",&existing,AT_SYMLINK_NOFOLLOW)) {
        oldFile=Fd(::openat(folder,"work-report.json",O_RDONLY|O_NONBLOCK|O_NOFOLLOW|O_CLOEXEC));privateFile(oldFile.n);oldId.emplace(oldFile.n);return true;
    } else if(errno!=ENOENT)throw std::runtime_error("Work report destination unavailable");
    return false;
}
// Writes the report into the new file, then reads it back from the disk.
void writeCandidate(int candidate,const QByteArray& bytes,const QByteArray& digest) {
    if(work_report_test_fault(WorkReportFaultPoint::StageWrite))throw std::runtime_error("Work report test write fault");
    std::size_t off=0;
    while(off<static_cast<std::size_t>(bytes.size())) {
        auto n=::write(candidate,bytes.constData()+off,static_cast<std::size_t>(bytes.size())-off);
        if(n<0){if(errno==EINTR)continue;throw std::runtime_error("Work report write");}
        if(!n){throw std::runtime_error("Work report short write");}off+=static_cast<std::size_t>(n);
    }
    if(::fsync(candidate) || fileHash(candidate,static_cast<quint64>(bytes.size()))!=digest)throw std::runtime_error("Work report candidate verification");
}
// The new file and the earlier report must still be the ones that were opened.
void checkStagedFiles(int stageParent,const QByteArray& candidateName,const Identity& candidateId,
        int folder,const std::optional<Identity>& oldId) {
    auto named=below(stageParent,QString::fromLatin1(candidateName));
    if(!candidateId.object(named.n))throw std::runtime_error("Work report candidate changed");
    if(oldId){auto prior=below(folder,"work-report.json");if(!oldId->unchanged(prior.n))throw std::runtime_error("Work report prior changed");}
}
// True when a refused publication left both files as they were before it.
bool beforePublicationStands(int stageParent,const QByteArray& candidateName,const Identity& candidateId,
        int folder,const std::optional<Identity>& oldId) {
    // Preserve uncertainty if the platform cannot prove the namespace
    // is still exactly the precommit state after a failed syscall.
    bool original=false;
    try {auto staged=below(stageParent,QString::fromLatin1(candidateName));original=candidateId.object(staged.n);
        if(oldId){auto previous=below(folder,"work-report.json");original=original && oldId->unchanged(previous.n);}
        else {struct stat absent{};original=original && ::fstatat(folder,"work-report.json",&absent,AT_SYMLINK_NOFOLLOW)<0 && errno==ENOENT;}
    }catch(...){original=false;}
    return original;
}
// After the exchange the earlier report has the name of the new file; it is removed there.
void removeOldReport(int stageParent,const QByteArray& candidateName,const std::optional<Identity>& oldId) {
    if(oldId){auto prior=below(stageParent,QString::fromLatin1(candidateName));if(!oldId->object(prior.n))throw std::runtime_error("Work report old exchange unverified");}
    if(work_report_test_fault(WorkReportFaultPoint::OldCandidateCleanup))throw std::runtime_error("Work report test cleanup fault");
    if(oldId && ::unlinkat(stageParent,candidateName.constData(),0))throw std::runtime_error("Work report old cleanup refused");
}
// Removes the new file and the lock of an attempt that published nothing; false when either is in doubt.
bool removeStagedFiles(int lockFolder,const QByteArray& lockName,const std::optional<Identity>& lockId,
        int stageParent,const QByteArray& candidateName,bool created,const std::optional<Identity>& candidateId) {
    try {
        if(created){auto named=below(stageParent,QString::fromLatin1(candidateName));if(!candidateId || !candidateId->object(named.n) || ::unlinkat(stageParent,candidateName.constData(),0))throw std::runtime_error("Unverified candidate");}
        auto same=below(lockFolder,QString::fromLatin1(lockName),true);
        if(!lockId || !lockId->object(same.n) || ::unlinkat(lockFolder,lockName.constData(),AT_REMOVEDIR))throw std::runtime_error("Unverified lock");
    }catch(...){return false;}
    return true;
}
// Writes the report into the app's own folder. A project's copy goes through writeProjectCopy.
FileResult publishFile(const QString& appRoot,const QByteArray& bytes,const QByteArray& digest) {
    FileResult result;
    bool locked=false,created=false,changed=false,indeterminate=false,verified=false,oldPresent=false;
    Fd root,folder,lock,candidate,oldFile;
    const QByteArray lockName=".writer",candidateName="candidate.json";
    std::optional<Identity> rootId,folderId,lockId,candidateId,oldId;
    try {
        root=directory(appRoot);checkDirectory(root.n,0);rootId.emplace(root.n);
        folder=childDirectory(root.n,"reports",0);folderId.emplace(folder.n);
        if(::mkdirat(folder.n,lockName.constData(),0700)) {
            result.disposition="writer_busy_or_recovery_required";result.recovery=true;return result;
        }
        locked=true;lock=Fd(::openat(folder.n,lockName.constData(),O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));checkDirectory(lock.n);lockId.emplace(lock.n);
        candidate=Fd(::openat(lock.n,candidateName.constData(),O_RDWR|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600));created=true;candidateId.emplace(candidate.n);
        oldPresent=openPriorReport(folder.n,oldFile,oldId);
        writeCandidate(candidate.n,bytes,digest);
        auto current=below(folder.n,QString::fromLatin1(lockName),true);
        if(!folderId->object(folder.n) || !lockId->object(current.n))throw std::runtime_error("Work report lock changed");
        checkStagedFiles(lock.n,candidateName,*candidateId,folder.n,oldId);
        const auto currentNamespace=[&] {
            auto currentRoot=directory(appRoot);auto currentFolder=below(currentRoot.n,"reports",true);
            if(!rootId->object(currentRoot.n) || !folderId->object(currentFolder.n))
                throw std::runtime_error("Work report namespace changed");
        };
        currentNamespace();
        if(work_report_test_fault(WorkReportFaultPoint::BeforeAtomicPublish))throw std::runtime_error("Work report test publish fault");
        if(atomic_publish(lock.n,candidateName.constData(),folder.n,"work-report.json",oldPresent)) {
            indeterminate=!beforePublicationStands(lock.n,candidateName,*candidateId,folder.n,oldId);
            throw std::runtime_error("Work report atomic publication refused");
        }
        changed=true; // Namespace changed before any readback/callback can fail.
        if(work_report_test_fault(WorkReportFaultPoint::AfterAtomicPublishReadback))throw std::runtime_error("Work report test readback fault");
        auto installed=below(folder.n,"work-report.json");
        if(!candidateId->object(installed.n) || fileHash(installed.n,static_cast<quint64>(bytes.size()))!=digest)throw std::runtime_error("Work report installed changed");
        removeOldReport(lock.n,candidateName,oldId);
        auto sameLock=below(folder.n,QString::fromLatin1(lockName),true);
        if(!lockId->object(sameLock.n) || ::unlinkat(folder.n,lockName.constData(),AT_REMOVEDIR))throw std::runtime_error("Work report lock cleanup refused");
        currentNamespace();
        verified=true;result.disposition="saved";
        result.artifact={{"path",appRoot+QStringLiteral("/reports/work-report.json")},
            {"sha256",QString::fromLatin1(digest)},{"bytes",decimal(static_cast<quint64>(bytes.size()))},{"physical_identity",identityToken(*candidateId)}};
    } catch(...) {
        if(indeterminate){result.disposition="publication_indeterminate";result.recovery=true;}
        else if(changed){result.disposition="committed_unverified";result.recovery=true;}
        else if(locked) {
            if(!removeStagedFiles(folder.n,lockName,lockId,lock.n,candidateName,created,candidateId))result.recovery=true;
        }
    }
    Q_UNUSED(verified);return result;
}
// Whether the copy may take the place of what stands at `path`: nothing, or an earlier work report. The copy is made
// without asking, so a file of the user's own with that name, or a link, stays (ADR-0057).
bool replaceableReport(const QString& path) {
    const QFileInfo standing(path);
    if(standing.isSymLink())return false;
    if(!standing.exists())return true;
    QFile file(path);
    return standing.isFile() && file.open(QIODevice::ReadOnly) &&
        QJsonDocument::fromJson(file.readAll()).object().value("schema")==QLatin1StringView(reportSchema);
}
// Copies the report into the project at `mirror.root` as project output (ADR-0039), if it still is the folder the
// report began with.
FileResult writeProjectCopy(const ReportMirror& mirror,const QByteArray& bytes,const QByteArray& digest) {
    FileResult result;
    const auto current=[&mirror] {
        return mirror.current && mirror.current->load(std::memory_order_acquire) && identityToken(Identity(directory(mirror.root).n))==mirror.identity;
    };
    const QString path=mirror.root+QStringLiteral("/reports/work-report.json");
    bool written=false;
    try {
        if(!current() || !replaceableReport(path))return result;
        crysta::output::replace_file(mirror.root.toStdString(),path.toStdString(),bytes.toStdString());
        written=true;
        QFile file(path);
        // Private, as the app's own report is (ADR-0057). A disk without permissions keeps the copy all the same.
        file.setPermissions(QFile::ReadOwner|QFile::WriteOwner);
        if(!file.open(QIODevice::ReadOnly) || QCryptographicHash::hash(file.readAll(),QCryptographicHash::Sha256).toHex()!=digest || !current())
            throw std::runtime_error("Work report copy changed");
        result.disposition="saved";
        result.artifact={{"path",path},{"sha256",QString::fromLatin1(digest)},{"bytes",decimal(static_cast<quint64>(bytes.size()))},
            {"physical_identity",identityToken(Identity(file.handle()))}};
    }catch(...) {
        if(written){result.artifact={};result.disposition="committed_unverified";result.recovery=true;}
    }
    return result;
}
#endif
} // namespace

bool work_report_next_serial(std::uint64_t current,std::uint64_t& next) noexcept {
    if(current==std::numeric_limits<std::uint64_t>::max()){return false;}next=current+1;return true;
}
Object work_report_missing(const char* reason) {return {{"state","missing"},{"reason",QLatin1StringView(reason)}};}
Object work_report_observed(const QJsonValue& value,const char* source,const QString& row) {
    return {{"state","observed"},{"value",value},{"source",QLatin1StringView(source)},
        {"row_id",row.isEmpty()?QJsonValue(QJsonValue::Null):QJsonValue(row)}};
}
Object work_report_receipt_coverage(const QString& reason) {
    return {{"retained_rows",missing()},{"included_rows",missing()},{"excluded_rows",missing()},
        {"omitted_rows",missing()},{"omitted_automatic_captures",missing()},{"extent_unknown",true},{"reason",reason}};
}
namespace {
struct RefusalBank {Object serial,capacity;QVariantMap serialVariant,capacityVariant;};
const RefusalBank& refusal_bank() {
    static const RefusalBank bank=[] {
        RefusalBank value;
        value.serial=receiptBase({}, {},0,"report_capacity");value.serial["snapshot_revision"]=missing("capacity");
        value.serial["error_code"]=observed("serial_exhausted");value.serial["coverage"]=work_report_receipt_coverage("capacity");
        value.capacity=value.serial;value.capacity["scope_id"]=missing("capacity");
        auto coverage=work_report_receipt_coverage("capacity");
        for(const char* key:{"retained_rows","included_rows","excluded_rows","omitted_rows","omitted_automatic_captures"})coverage[key]=missing("capacity");
        value.capacity["coverage"]=coverage;value.capacity["error_code"]=observed("report_unavailable");
        value.serialVariant=value.serial.toVariantMap();value.capacityVariant=value.capacity.toVariantMap();return value;
    }();return bank;
}
}
const Object& work_report_serial_refusal(){return refusal_bank().serial;}
const QVariantMap& work_report_serial_variant(){return refusal_bank().serialVariant;}
const QVariantMap& work_report_capacity_variant(){return refusal_bank().capacityVariant;}
Object work_report_empty_document() {
    static const Object frame=[]() -> Object {
    const auto m=missing();
    Object build;for(const char* k:{"edi_commit","edi_version","edi_dirty","sdk_version","sdk_source_commit","gui_declared_commit","gui_archive_sha256","gui_source_sha256","qt_loaded_version","platform","architecture"})build[k]=m;
    build["sdk_source_kind"]="unknown";
    Object runtime;for(const char* k:{"executable","version","sha256","selected_model","effective_model","selected_effort","effective_effort"})runtime[k]=m;
    runtime["adapter"]="official";
    Object scope{{"scope_id",""},{"instance_id",""},{"owner_generation","0"},{"snapshot_revision","0"},
        {"trigger","manual"},{"lifecycle","in_progress"},{"turns",QJsonArray{}}};
    for(const char* k:{"project_generation","account_epoch","input_generation","transport_generation"})scope[k]=m;
    Object coverage{{"complete_evidence",false},{"retained_rows","0"},{"included_rows","0"},
        {"first_retained_row",m},{"last_retained_row",m},{"excluded_unbound_rows","0"},{"known_omitted_rows","0"},
        {"missing_extent_unknown",true},{"gaps",QJsonArray{}}};
    return {{"schema",QLatin1StringView(reportSchema)},{"scope_coverage",scope},
        {"identity_inputs",Object{{"build",build},{"runtime",runtime},{"skills",QJsonArray{}},
            {"tool_schema",Object{{"sha256",m},{"count",m},{"body",m}}},{"objectives",QJsonArray{}},{"inputs",QJsonArray{}}}},
        {"history_evidence",QJsonArray{}},{"observations",Object{{"ui",QJsonArray{}},{"science",QJsonArray{}}}},
        {"agent_assessment",QJsonArray{}},{"coverage",coverage},{"artifact",Object{{"receipt_id",""},{"state","prepublication_snapshot"}}}};
    }();return frame;
}

struct AssistantWorkReports::Control {
    std::shared_ptr<WriterCompletion> completion;
    AssistantWorkReportOptions options;
    QString instance=QUuid::createUuid().toString(QUuid::WithoutBraces),scope,attempt;
    std::uint64_t serial=0,revision=0,missed=0,missing=0;
    bool enabled=false,exhausted=false,serialExhausted=false,unknown=false,busy=false,closing=false;
    Object last,activeReceipt;
    QByteArray lastDocument;
    std::shared_ptr<std::atomic<bool>> mirrorCurrent=std::make_shared<std::atomic<bool>>(true);
    QVariantMap lastVariant;
    bool capturing=false;
    QString activeScope,activeRoot,storageRoot,rootIdentity;quint64 activeRevision=0;
};
AssistantWorkReports::AssistantWorkReports(AssistantWorkReportOptions options,AssistantViewModel* owner) noexcept
    :options_(options),owner_(owner),collection_requested_(options.automatic) {}
AssistantWorkReports::~AssistantWorkReports(){closeOwner();}
void AssistantWorkReports::closeOwner() noexcept {if(control_){control_->closing=true;control_->mirrorCurrent->store(false,std::memory_order_release);}}
bool AssistantWorkReports::tryInitialize() noexcept {
    if(control_)return true;
    try {
        (void)refusal_bank();
        auto state=std::make_shared<Control>();state->options=options_;
        state->enabled=collection_requested_;state->unknown=unavailable_evidence_;control_=std::move(state);
        retireScope();if(unavailable_evidence_)control_->unknown=true;return true;
    }catch(...){unavailable_evidence_=true;return false;}
}
bool AssistantWorkReports::available() const noexcept{return bool(control_);}
std::shared_ptr<const void> AssistantWorkReports::releaseOwner() const noexcept{return control_;}
bool AssistantWorkReports::automatic() const noexcept{return options_.automatic;}
bool AssistantWorkReports::collecting() const noexcept{return control_ && control_->enabled;}
void AssistantWorkReports::enableManualCollection() noexcept{collection_requested_=true;if(control_)control_->enabled=true;}
const QString& AssistantWorkReports::scope() const noexcept{static const QString empty;return control_?control_->scope:empty;}
quint64 AssistantWorkReports::revision() const noexcept{return control_?control_->revision:0;}
bool AssistantWorkReports::exhausted() const noexcept{return !control_ || control_->exhausted;}
void AssistantWorkReports::changed() noexcept {
    if(!control_){unavailable_evidence_=true;return;}
    std::uint64_t next=0;if(!work_report_next_serial(control_->revision,next)){control_->exhausted=true;control_->unknown=true;return;}control_->revision=next;
}
QString AssistantWorkReports::newEvent() {
    if(!control_){unavailable_evidence_=true;return {};}
    std::uint64_t next=0;if(control_->serialExhausted || !work_report_next_serial(control_->serial,next)){control_->serialExhausted=true;control_->exhausted=true;control_->unknown=true;return {};}
    control_->serial=next;return "we/"+control_->instance+u'/'+decimal(next);
}
void AssistantWorkReports::retireScope() noexcept {
    if(!control_){unavailable_evidence_=true;return;}
    control_->scope.clear();control_->mirrorCurrent->store(false,std::memory_order_release);
    try {const auto event=newEvent();if(event.isEmpty())return;control_->exhausted=false;control_->scope="wc/"+control_->instance+u'/'+decimal(control_->serial);
        control_->mirrorCurrent=std::make_shared<std::atomic<bool>>(true);
        if(!control_->last.isEmpty()){control_->last["scope_retired"]=true;control_->lastVariant=control_->last.toVariantMap();}
        control_->attempt.clear();control_->revision=0;control_->missed=0;control_->missing=0;control_->unknown=false;changed();}catch(...){control_->exhausted=true;control_->unknown=true;}
}
bool AssistantWorkReports::bindStorageRoot(QStringView root) noexcept {
    const auto state=control_;
    if(!state)return false;
    if(QStringView(state->storageRoot)==root && !state->rootIdentity.isEmpty())return false;
    // Root identity also distinguishes move A→B→A from A's older frozen writer.
    try {
        auto nextRoot=root.toString();auto identity=newEvent();
        if(identity.isEmpty())throw std::length_error("Report root identity exhausted");
        auto current=std::make_shared<std::atomic<bool>>(true);
        state->mirrorCurrent->store(false,std::memory_order_release);state->mirrorCurrent=std::move(current);
        state->storageRoot.swap(nextRoot);state->rootIdentity.swap(identity);
        changed();return true;
    }catch(...) {
        state->mirrorCurrent->store(false,std::memory_order_release);state->rootIdentity.clear();state->exhausted=true;state->unknown=true;
        return true;
    }
}
QString AssistantWorkReports::beginAttempt(){if(!control_){unavailable_evidence_=true;return {};}const auto event=newEvent();if(event.isEmpty())return {};control_->attempt="wa/"+control_->instance+u'/'+decimal(control_->serial);changed();static const QString empty;return control_?control_->attempt:empty;}
const QString& AssistantWorkReports::attempt() const noexcept{static const QString empty;return control_?control_->attempt:empty;}
void AssistantWorkReports::missEvidence() noexcept {if(!control_){unavailable_evidence_=true;return;}std::uint64_t n=0;if(work_report_next_serial(control_->missing,n))control_->missing=n;else control_->unknown=true;changed();}
void AssistantWorkReports::missedAutomaticCapture() noexcept {if(!control_){std::uint64_t next=0;if(work_report_next_serial(unavailable_captures_,next))unavailable_captures_=next;unavailable_evidence_=true;return;}std::uint64_t n=0;if(work_report_next_serial(control_->missed,n))control_->missed=n;else control_->unknown=true;changed();}
quint64 AssistantWorkReports::missedAutomaticCaptures() const noexcept{return control_?control_->missed:unavailable_captures_;}
bool AssistantWorkReports::coverageUnknown() const noexcept{return !control_ || control_->unknown || control_->missing;}
bool AssistantWorkReports::ownsScope(QAnyStringView scope) const noexcept {
    // JSON may expose Latin-1/UTF-8/UTF-16. Compare borrowed views only;
    // current instance spellings are ASCII and require no QString allocation.
    return control_ && scope.size()>3+control_->instance.size() &&
        QAnyStringView::compare(scope.first(3),QLatin1StringView("wc/"))==0 &&
        QAnyStringView::compare(scope.sliced(3,control_->instance.size()),control_->instance)==0 &&
        QAnyStringView::compare(scope.sliced(3+control_->instance.size(),1),QLatin1StringView("/"))==0;
}
Object AssistantWorkReports::stamp(const QString& attempt) const {if(!control_)return {};return {{"scope_id",control_->scope},{"attempt_id",attempt.isEmpty()?control_->attempt:attempt}};}
void AssistantWorkReports::settleCompletion(const std::shared_ptr<Control>& state) noexcept {
    if(!state)return;
    const auto cell=state->completion;
    if(!cell || cell->delivery.load(std::memory_order_acquire)!=WriterCompletion::Unavailable ||
       cell->consumed.exchange(true,std::memory_order_acq_rel))return;
    // Owner-thread checkpoint; clearing the cell cannot replay an accepted writer.
    if(state->completion!=cell)return;
    state->busy=false;state->activeReceipt={};state->activeRoot.clear();state->completion.reset();
    if(state->scope==cell->scope && !state->closing) {

        const auto& fallback=cell->fallback[cell->outcome.load(std::memory_order_acquire)];
        state->last=fallback.first;state->lastVariant=fallback.second;
        // No fabricated finished signal or worker retry on this unavailable path.
    }
}
QByteArray AssistantWorkReports::lastDocument() const {return control_?control_->lastDocument:QByteArray{};}
QVariantMap AssistantWorkReports::receipt() const {
    const auto state=control_;
    if(QThread::currentThread()==owner_->thread())settleCompletion(state);
    return state?state->lastVariant:work_report_capacity_variant();
}
void AssistantWorkReports::present(const Object& receipt,const QVariantMap& variant){
    const auto state=control_;

    state->last=receipt;state->lastVariant=variant;
    try {emit owner_->workReportReceiptChanged();}catch(...){}
}
QVariantMap AssistantWorkReports::immediate(const Object& receipt) {
    const auto reply=receipt.toVariantMap();present(receipt,reply);return reply;
}

bool AssistantWorkReports::artifactCurrent(const Object& artifact,QStringView storageRoot) noexcept {
    if(auto* app=QCoreApplication::instance();app && QThread::currentThread()==app->thread())return false;
#if defined(Q_OS_UNIX) && !defined(__EMSCRIPTEN__)
    try {const auto path=artifact.value("path").toString();
        constexpr QStringView suffix=u"/reports/work-report.json";
        if(!QStringView(path).endsWith(suffix) || QStringView(path).size()!=storageRoot.size()+suffix.size() ||
           QStringView(path).first(storageRoot.size())!=storageRoot)return false;
        auto root=assistant_files::directory(storageRoot.toString());checkDirectory(root.n,0);
        auto dir=assistant_files::below(root.n,"reports",true);checkDirectory(dir.n,0);
        auto file=assistant_files::below(dir.n,"work-report.json");privateFile(file.n);const Identity id(file.n);
        bool ok=false;const auto bytes=artifact.value("bytes").toString().toULongLong(&ok);
        return ok && bytes==static_cast<quint64>(id.value.st_size) && identityToken(id)==artifact.value("physical_identity").toString() &&
            fileHash(file.n,bytes)==artifact.value("sha256").toString().toLatin1();
    }catch(...){return false;}
#else
    Q_UNUSED(artifact);Q_UNUSED(storageRoot);return false;
#endif
}

#if defined(Q_OS_UNIX) && !defined(__EMSCRIPTEN__)
namespace {
ReportMirror openMirror(const QString& projectRoot,const std::shared_ptr<std::atomic<bool>>& current) {
    ReportMirror mirror;mirror.root=projectRoot;mirror.current=current;
    if(!projectRoot.isEmpty())try {
        auto fd=std::make_shared<assistant_files::Fd>(assistant_files::directory(projectRoot));checkDirectory(fd->n,0);
        mirror.identity=identityToken(assistant_files::Identity(fd->n));mirror.lease=std::move(fd);
    }catch(...) {} // An unavailable mirror cannot veto the stable primary.
    return mirror;
}
Object noWorkCoverage(const AssistantWorkReportCoverage& counts,bool unknown,quint64 missed) {
    auto zero=work_report_receipt_coverage("no_work");
    if(!counts.known)throw std::length_error("Unknown ownership is not no work");
    zero["retained_rows"]=observed("0");zero["included_rows"]=observed("0");zero["omitted_rows"]=observed("0");
    zero["excluded_rows"]=observed(decimal(counts.excluded));zero["omitted_automatic_captures"]=observed(decimal(missed));
    zero["extent_unknown"]=unknown;return zero;
}
// The receipt repeats the row counts that the report itself states.
void fillCoverage(Object& coverage,const Object& full,bool unknown,quint64 missed) {
    QString coverageReason="none";
    const auto gaps=full.value("gaps").toArray();
    if(!gaps.isEmpty()) {
        const auto reason=gaps.first().toObject().value("reason").toString();
        coverageReason=(reason=="capacity" || reason=="unbound_owner" || reason=="busy" || reason=="settlement_unknown")?reason:QStringLiteral("not_observed");
    }
    coverage=work_report_receipt_coverage(coverageReason);
    coverage["retained_rows"]=observed(full.value("retained_rows"));coverage["included_rows"]=observed(full.value("included_rows"));
    coverage["excluded_rows"]=observed(full.value("excluded_unbound_rows"));coverage["omitted_rows"]=observed(full.value("known_omitted_rows"));
    coverage["omitted_automatic_captures"]=unknown?missing("capacity"):observed(decimal(missed));
    coverage["extent_unknown"]=full.value("missing_extent_unknown").toBool() || unknown;
}
// Writes the outcome of the app-local report into the final receipt.
void recordPublication(Object& terminal,const FileResult& result,const WriterCompletion& completion) {
    terminal["disposition"]=QLatin1StringView(result.disposition);terminal["recovery_required"]=result.recovery;
    if(!result.artifact.isEmpty()) {
        terminal["artifact"]=observed(result.artifact);
        if(!terminal.value("complete_evidence").toBool())terminal["disposition"]="saved_incomplete";
    }else {
        terminal["artifact"]=missing(completion.outcome.load(std::memory_order_acquire)>=3?"not_observed":"not_present");
        terminal["error_code"]=observed(QLatin1StringView(result.disposition));
        auto covered=terminal.value("coverage").toObject();covered["reason"]="storage";terminal["coverage"]=covered;
    }
}
// Copies the report into the project folder; the answer names the outcome of the copy.
Object copyToProject(const ReportMirror& mirror,const QString& rootIdentity,
        const FileResult& result,const QByteArray& encoded,const QByteArray& hash) {
    Object copyMirror{{"binding",observed(rootIdentity)},{"disposition","not_present"},{"artifact",missing("not_present")}};
    if(!mirror.root.isEmpty()) {
        if(result.artifact.isEmpty())copyMirror["disposition"]="primary_unverified";
        else if(!mirror.lease)copyMirror["disposition"]="destination_unavailable";
        else {
            const std::lock_guard writing(project_folder_mutex()); // Not while a save reads or replaces the folder.
            const auto copied=writeProjectCopy(mirror,encoded,hash);
            copyMirror["disposition"]=QLatin1StringView(copied.disposition);copyMirror["recovery_required"]=copied.recovery;
            if(!copied.artifact.isEmpty())copyMirror["artifact"]=observed(copied.artifact);
        }
    }
    return copyMirror;
}
} // namespace
struct AssistantWorkReports::FinishCapture {
    std::shared_ptr<Control> state;
    std::shared_ptr<WriterCompletion> completion;
    Object terminal;
    QByteArray encoded;
    QString scope;
    QPointer<AssistantViewModel> receiver;
    bool fallbackOnly{};
};
// Runs on the application thread after the writer has ended.
void AssistantWorkReports::deliverCapture(const std::shared_ptr<FinishCapture>& output) {
    const auto& doneState=output->state;const auto& doneCompletion=output->completion;
    auto& doneTerminal=output->terminal;const auto& doneScope=output->scope;const auto& doneReceiver=output->receiver;
    bool doneFallbackOnly=output->fallbackOnly;
    if(!doneCompletion->beginDelivery())return; // A late old callback cannot settle another writer.
    doneCompletion->consumed.store(true,std::memory_order_release);
    const auto finished=qScopeGuard([doneCompletion]{doneCompletion->delivery.store(WriterCompletion::Settled,std::memory_order_release);});
    // Settled means original callback execution, never receiver
    // delivery/consumption acknowledgement after death/throw.
    const auto fallbackIndex=doneCompletion->outcome.load(std::memory_order_acquire)+
        (doneState->scope!=doneScope || doneState->closing?WriterCompletion::publicationCases:0);
    const auto& fallback=doneCompletion->fallback[fallbackIndex];
    QVariantMap terminalVariant;
    if(!doneFallbackOnly)try {doneTerminal["scope_retired"]=doneState->scope!=doneScope || doneState->closing;
            if(doneState->rootIdentity!=doneCompletion->rootIdentity) {auto retiredMirror=doneTerminal.value("project_mirror").toObject();retiredMirror["binding_retired"]=true;doneTerminal["project_mirror"]=retiredMirror;}terminalVariant=doneTerminal.toVariantMap();}
        catch(...) {doneFallbackOnly=true;}
    if(doneFallbackOnly){doneTerminal=fallback.first;terminalVariant=fallback.second;}
    // An unavailable old scope is never presented on a successor.
    // A normal original delivery still settles its actual waiter.
    if(doneState->completion==doneCompletion) {
        if(!output->encoded.isEmpty())doneState->lastDocument=std::move(output->encoded);
        doneState->busy=false;doneState->activeRoot.clear();doneState->activeReceipt={};doneState->completion.reset();
    }
    if(doneReceiver) {
        if(doneState->scope==doneScope && !doneState->closing) {

            doneState->last=doneTerminal;doneState->lastVariant=terminalVariant;
            try {emit doneReceiver->workReportReceiptChanged();}catch(...){}
        }
        if(doneReceiver && !doneState->closing)try {emit doneReceiver->workReportFinished(terminalVariant);}catch(...){}
    }
    doneTerminal={};
}
struct AssistantWorkReports::WorkCapture {
    std::shared_ptr<WriterWorkerLease> lease;
    std::shared_ptr<Control> state;
    std::shared_ptr<WriterCompletion> completion;
    Object document,receipt;
    QString primaryRoot,scope;
    ReportMirror mirror;
    QPointer<AssistantViewModel> receiver;
};
// Runs on the background thread: encodes and writes the report, then queues the delivery.
void AssistantWorkReports::writeCapture(const std::shared_ptr<WorkCapture>& input) {
    const auto& workState=input->state;const auto& workCompletion=input->completion;
    auto& workDocument=input->document;const auto& workReceipt=input->receipt;const auto& workRoot=input->primaryRoot;
    const auto& workScope=input->scope;const auto& workReceiver=input->receiver;
    // Worker mutates only its local Qt owners and this original cell's
    // fixed atomics. Never State/Project/QObject/owner-thread Qt data.
    try {
        auto terminal=workReceipt;QByteArray encoded;bool fallbackOnly=false;
        try {
            terminal["phase"]="terminal";
            encoded=QJsonDocument(workDocument).toJson(QJsonDocument::Compact);
            if(encoded.isEmpty())throw std::runtime_error("Report encoding failed");
            const auto hash=QCryptographicHash::hash(encoded,QCryptographicHash::Sha256).toHex();
            if(!QDir().mkpath(workRoot))throw std::runtime_error("The app-local report destination is unavailable");
            const auto result=publishFile(workRoot,encoded,hash);
            workCompletion->publication(result); // Primary outcome is latched before optional mirror work.
            recordPublication(terminal,result,*workCompletion);
            try {
                const auto copyMirror=copyToProject(input->mirror,workCompletion->rootIdentity,result,encoded,hash);
                terminal["project_mirror"]=copyMirror;
            }catch(...) {} // Optional mirror observation cannot discard the already assembled primary receipt.
        }catch(...) {fallbackOnly=true;terminal={};} // Immutable fallback already owns every field/Variant.
        workDocument={};
        const auto output=std::make_shared<FinishCapture>(FinishCapture{workState,workCompletion,std::move(terminal),std::move(encoded),workScope,workReceiver,fallbackOnly});
        auto deliver=[output] {deliverCapture(output);};
        auto* app=QCoreApplication::instance();
        if(!app || !QMetaObject::invokeMethod(app,std::move(deliver),Qt::QueuedConnection))workCompletion->unavailable();
        else {auto expected=WriterCompletion::Pending;(void)workCompletion->delivery.compare_exchange_strong(expected,WriterCompletion::Queued,std::memory_order_acq_rel);}
    }catch(...) {workCompletion->unavailable();} // No second enqueue/capture; original file outcome survives.
}
#endif

// The conversation was replaced after the request.
QVariantMap AssistantWorkReports::refuseReplacedScope(const std::shared_ptr<Control>& state,const QString& expectedScope,quint64 expectedRevision) {
    if(newEvent().isEmpty())return work_report_serial_variant();
    auto retired=receiptBase("wr/"+state->instance+u'/'+decimal(state->serial),expectedScope,expectedRevision,"superseded");
    retired["scope_retired"]=true;retired["coverage"]=work_report_receipt_coverage("superseded");
    return retired.toVariantMap(); // Do not present an old request on a replacement binding.
}
// The current turn has not settled yet.
QVariantMap AssistantWorkReports::refuseUnsettled(const std::shared_ptr<Control>& state,bool automaticTrigger) {
    // A zero byte budget is not a fence: no active/saved reuse is lawful
    // until the native terminal facts are ready, even at one revision.
    if(automaticTrigger)missedAutomaticCapture();
    if(newEvent().isEmpty())return work_report_serial_variant();
    auto limited=receiptBase("wr/"+state->instance+u'/'+decimal(state->serial),state->scope,state->revision,"report_capacity");
    if(state->exhausted)limited["snapshot_revision"]=missing("capacity");
    limited["error_code"]=observed("settlement_pending");
    limited["coverage"]=work_report_receipt_coverage("settlement_unknown");
    if(state->capturing)return limited.toVariantMap(); // No recursive presentation.
    state->capturing=true;const auto leave=qScopeGuard([state]{state->capturing=false;});
    return immediate(limited);
}
// A request that arrives while another capture is still on the stack.
QVariantMap AssistantWorkReports::replyDuringCapture(const std::shared_ptr<Control>& state,bool automaticTrigger,QStringView storageRoot) {
    if(!state->serialExhausted && !state->exhausted && state->busy &&
       state->activeScope==state->scope && state->activeRevision==state->revision && QStringView(state->activeRoot)==storageRoot) {
        auto shared=state->activeReceipt;shared["disposition"]="coalesced";
        return shared.toVariantMap(); // No recursive signal; exact active identity only.
    }
    // Never reuse a prior scope/revision or the no-Control exception. The
    // preowned reentry frame has a real ID and emits no recursive signal.
    if(automaticTrigger)missedAutomaticCapture();
    if(newEvent().isEmpty())return work_report_serial_variant();
    auto limited=receiptBase("wr/"+state->instance+u'/'+decimal(state->serial),state->scope,state->revision,"report_capacity");
    if(state->exhausted)limited["snapshot_revision"]=missing("capacity");
    limited["error_code"]=observed("report_capacity");limited["coverage"]=work_report_receipt_coverage("capacity");
    return limited.toVariantMap();
}
// The revision counter has reached its end.
QVariantMap AssistantWorkReports::refuseExhausted(const std::shared_ptr<Control>& state) {
    const auto event=newEvent();if(event.isEmpty()){return work_report_serial_variant();}
    auto receipt=receiptBase("wr/"+state->instance+u'/'+decimal(state->serial),state->scope,state->revision,"report_capacity");
    receipt["snapshot_revision"]=missing("capacity");receipt["error_code"]=observed("snapshot_revision_exhausted");
    receipt["coverage"]=work_report_receipt_coverage("capacity");return immediate(receipt);
}
QVariantMap AssistantWorkReports::capture(bool automaticTrigger,const AssistantWorkReportCoverage& counts,QStringView storageRoot,
        [[maybe_unused]] const std::function<AssistantWorkReportSnapshot(quint64)>& build,const QString& expectedScope,quint64 expectedRevision,bool projectionBlocked) {
    const QPointer<AssistantViewModel> receiver(owner_);
    if(QThread::currentThread()!=receiver->thread())throw std::logic_error("Work report capture requires its native owner thread");
    enableManualCollection();
    const auto state=control_;
    settleCompletion(state);
    if(!state){if(automaticTrigger)missedAutomaticCapture();return work_report_capacity_variant();}
    if(state->scope!=expectedScope) {
        return refuseReplacedScope(state,expectedScope,expectedRevision);
    }
    if(!projectionBlocked)bindStorageRoot(storageRoot);
    if(projectionBlocked) {
        return refuseUnsettled(state,automaticTrigger);
    }
    if(state->capturing) {
        return replyDuringCapture(state,automaticTrigger,storageRoot);
    }
    state->capturing=true;const auto leave=qScopeGuard([state]{state->capturing=false;});
    if(state->serialExhausted){return work_report_serial_variant();}
    if(state->exhausted) {
        return refuseExhausted(state);
    }
    if(state->busy && state->activeScope==state->scope && state->activeRevision==state->revision && QStringView(state->activeRoot)==storageRoot) {
        auto r=state->activeReceipt;r["disposition"]="coalesced";return immediate(r);
    }
    // Verification/readback belongs to the same original background writer,
    // never a synchronous GUI prerequisite for reusing a prior receipt.
    if(automaticTrigger && state->busy)missedAutomaticCapture();
    const auto event=newEvent();
    if(event.isEmpty()){return work_report_serial_variant();}
    const auto id="wr/"+state->instance+u'/'+decimal(state->serial);
    auto receipt=receiptBase(id,state->scope,state->revision,"report_capacity");

    auto coverage=work_report_receipt_coverage(state->busy?"busy":"capacity");
    coverage["omitted_automatic_captures"]=state->unknown?missing("capacity"):observed(decimal(state->missed));
    if(counts.known){coverage["retained_rows"]=observed(decimal(counts.retained));coverage["excluded_rows"]=observed(decimal(counts.excluded));}
    if(state->busy) {
        if(counts.known)coverage["omitted_rows"]=observed(decimal(counts.retained));
        coverage["included_rows"]=observed("0");receipt["disposition"]="busy";receipt["coverage"]=coverage;
        return immediate(receipt);
    }
#if !defined(Q_OS_UNIX) || defined(__EMSCRIPTEN__)
    receipt["disposition"]="unsupported";return immediate(receipt);
#else
    std::shared_ptr<WriterCompletion> completion;
    QVariantMap acceptedReply;bool accepted=false;
    const char* preparationCode="snapshot_unavailable";
    try {
        const auto scope=state->scope;const auto revision=state->revision;
        if(storageRoot.contains(QChar(0))) {
            preparationCode="storage_root_unavailable";throw std::runtime_error("Report storage unavailable");
        }
        const auto projectRoot=storageRoot.toString();
        const auto primaryRoot=edi_app::app_local_data_location()+"/assistant/work-reports/"+state->instance;
        auto mirror=openMirror(projectRoot,state->mirrorCurrent);

        const auto snapshot=build(static_cast<quint64>(QByteArray::maxSize()));
        if(snapshot.scope!=scope || snapshot.revision!=revision || state->scope!=scope || state->revision!=revision) {
            receipt["disposition"]="superseded";receipt["coverage"]=work_report_receipt_coverage("superseded");
            return immediate(receipt);
        }
        if(snapshot.document.isEmpty()) {
            receipt["disposition"]="no_work";const auto zero=noWorkCoverage(counts,state->unknown,state->missed);
            receipt["coverage"]=zero;return immediate(receipt);
        }
        preparationCode="artifact_capacity";
        auto document=snapshot.document;
        document["artifact"]=Object{{"receipt_id",id},{"state","prepublication_snapshot"}};
        auto scopeData=document.value("scope_coverage").toObject();scopeData["trigger"]=automaticTrigger?"automatic":"manual";document["scope_coverage"]=scopeData;
        const auto full=document.value("coverage").toObject();
        fillCoverage(coverage,full,state->unknown,state->missed);
        receipt["coverage"]=coverage;receipt["complete_evidence"]=full.value("complete_evidence").toBool();
        receipt["phase"]="accepted";receipt["disposition"]="accepted";
        completion=std::make_shared<WriterCompletion>(scope,state->rootIdentity,completionFallbacks(receipt));
        const auto workerLease=std::make_shared<WriterWorkerLease>(completion);
        state->busy=true;state->activeScope=scope;state->activeRoot=projectRoot;state->activeRevision=revision;state->activeReceipt=receipt;state->completion=completion;
        const auto acceptedVariant=receipt.toVariantMap();acceptedReply=acceptedVariant;accepted=true;
        present(receipt,acceptedVariant);
        const auto input=std::make_shared<WorkCapture>(WorkCapture{workerLease,state,completion,std::move(document),receipt,primaryRoot,scope,std::move(mirror),receiver});
        auto work=[input] {writeCapture(input);};
        run_in_background(std::move(work));return acceptedVariant;
    } catch(...) {
        if(accepted && completion) {
            // A discarded QtConcurrent future is not proof a task never began.
            // The actual last worker lease proves failed launch, or the one
            // original worker/queued callback still owns this accepted attempt.
            settleCompletion(state);
            if(completion->delivery.load(std::memory_order_acquire)==WriterCompletion::Unavailable) {
                const auto index=completion->outcome.load(std::memory_order_acquire)+
                    (state->scope!=completion->scope || state->closing?WriterCompletion::publicationCases:0);
                return completion->fallback[index].second;
            }
            return acceptedReply;
        }
        // Preparation did not start a worker. Retire only this original cell.
        if(completion && state->completion==completion) {
            state->busy=false;state->activeRoot.clear();state->activeReceipt={};state->completion.reset();
        }
        receipt["phase"]="terminal";receipt["disposition"]="report_capacity";
        receipt["coverage"]=coverage;receipt["error_code"]=observed(QLatin1StringView(preparationCode));
        const auto reply=receipt.toVariantMap();
        if(receiver && !state->closing)present(receipt,reply);
        return reply;
    }
#endif
}
} // namespace edi_app
