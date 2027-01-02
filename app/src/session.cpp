// SPDX-License-Identifier: BSD-3-Clause
#include "session.hpp"
#include "example_list_model.hpp"
#include "online_fetch.hpp"
#include "load_attempt.hpp"
#include "file_places.hpp"
#include "irrep_label.hpp"
#include "label_case.hpp"
#include "label_registry.hpp"
#include "project_folder_lock.hpp"
#include "assistant_result.hpp"
#include "../../core/src/canonical_encoding.hpp"
#include <limits>
#include <set>
#include <tuple>
#include <bit>
#include <QScopeGuard>
#include <QSet>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QStandardPaths>
#include <QPair>
#include <QPointer>
#include <QUuid>
#if !EDI_WORKER_OWNER_THREAD
#include <QEventLoop>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>
#endif
#include <algorithm>
#include <memory>
#include <cmath>
#include <exception>
#include <string>
#include <utility>
#include <filesystem>

#include "app_info.hpp"
#include "engine_setup.hpp"
#include "web_files.hpp"
#include "web_storage.hpp"
#include "edi/display.hpp"
#include "edi/report.hpp"
#include "edi/fullprof.hpp"
#include "edi/instrument_file.hpp"
#include "edi/io.hpp"
#include "edi/project_import.hpp"
#include "edi/history.hpp"
#include "edi/project_archive.hpp"
#include "edi/project_files.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/scan.hpp"
#include "edi/scan_demand.hpp"
#include "run_log.hpp"

namespace edi_app {
namespace {
// A file's identity on the disk (device and inode), which a rename keeps: what a Replace approved is what it moves.
// The identities of a project folder and its project.edi, both read now; none unless both are.
bool project_folder_identity(const QString& path, UntitledOperation::FileIdentity& folder,
                             UntitledOperation::FileIdentity& file) {
    const auto a = UntitledOperation::identity(path);
    const auto b = UntitledOperation::identity(path + QStringLiteral("/project.edi"));
    if (!a || !b) return false;
    folder = *a;
    file = *b;
    return true;
}
}  // namespace
}  // namespace edi_app

namespace edi_app {
namespace {
struct ResultDefinition {
    std::string model;
    using Parameter = std::tuple<std::string, std::string, std::uint64_t,
        std::optional<std::uint64_t>, bool, std::optional<std::uint64_t>,
        std::optional<std::uint64_t>, edi::Dependence, const edi::ParameterSpec*,
        std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t>;
    std::vector<Parameter> parameters;
    std::vector<std::tuple<std::string, std::string, std::uint64_t>> aliases;
    std::vector<std::tuple<std::string, std::string, std::uint64_t, bool, std::uint64_t>> constraints;
    bool operator==(const ResultDefinition&) const = default;
};
ResultDefinition result_definition(edi::Project& project) {
    ResultDefinition result;
    result.model = edi::detail::canonical_encoding(project);
    const auto bits = [](double v) { return std::bit_cast<std::uint64_t>(v); };
    const auto state_bits = [&bits](const edi::Uncertainty& su) -> std::optional<std::uint64_t> {
        if (su.is_none()) return std::nullopt;
        return bits(su.value_or(std::numeric_limits<double>::quiet_NaN()));
    };
    const auto optional_bits = [&bits](std::optional<double> v) -> std::optional<std::uint64_t> {
        return v ? std::optional{bits(*v)} : std::nullopt;
    };
    for (const auto& entry : edi::parameter_entries(project)) {
        const auto& p = *entry.parameter;
        result.parameters.emplace_back(entry.block_name, entry.path, bits(p.value.get()),
            state_bits(p.uncertainty.get()), p.free.get(), optional_bits(p.start_value.get()),
            state_bits(p.start_uncertainty.get()), p.dependence, p.spec,
            p.value.written(), p.uncertainty.written(), p.free.written(),
            p.start_value.written(), p.start_uncertainty.written());
    }
    for (const auto& a : project.aliases)
        result.aliases.emplace_back(a->id.value(), a->parameter_unique_name.value(), a->parameter_unique_name.written());
    for (const auto& c : project.constraints)
        result.constraints.emplace_back(c->id.value(), c->expression.value(), c->expression.written(), c->enabled.get(), c->enabled.written());
    return result;
}



// A folder name for a project named `name`: no separators, never empty.
QString folderNameFor(const QString& name) {
    QString folder = name.trimmed();
    folder.replace(QLatin1Char('/'), QLatin1Char('_')).replace(QLatin1Char('\\'), QLatin1Char('_'));
    return folder.isEmpty() || folder == QStringLiteral(".") || folder == QStringLiteral("..") ? QStringLiteral("project")
                                                                                                  : folder;
}

QString newWebKey() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }

// A browser may give each chooser result a new place key, and a ZIP can be packed more than once.
// Compare the saved member names and bytes independently of either storage key or ZIP metadata.
QString webProjectFingerprint(const QString& folder) {
    try {
        QCryptographicHash snapshot(QCryptographicHash::Sha256);
        const QDir root(folder);
        for (const auto& member : edi::project_archive_members(folder.toStdString())) {
            const auto name = QByteArray::fromStdString(member);
            QFile file(root.filePath(QString::fromUtf8(name)));
            QCryptographicHash contents(QCryptographicHash::Sha256);
            if (!file.open(QIODevice::ReadOnly) || !contents.addData(&file)) return {};
            snapshot.addData(QByteArray::number(name.size()));
            snapshot.addData(QByteArrayView(":"));
            snapshot.addData(name);
            snapshot.addData(contents.result());
        }
        return QString::fromLatin1(snapshot.result().toHex());
    } catch (const std::exception&) {
        return {}; // No receipt if the members could not be enumerated or read.
    }
}

// For scope guards: they run while the stack unwinds, where a throw would end the app. A folder left behind stays
// recorded and is removed when the app quits.
void remove_archive_directory_quietly(const QString& root) noexcept {
    try {
        edi::remove_archive_directory(root.toStdString());
    } catch (...) {
    }
}

}  // namespace

// ---- WarningListModel ---------------------------------------------------------------------------

namespace {
// A CIF import's notes as the messages list says them: crysta's code (which Python and the command line keep for
// filtering) left out, crysta named as the app, and the propagation vector a magnetic CIF leaves out said in words.
QString plain_message(QString text) {
    static const QString cif_code = QStringLiteral("crysta.schema.cif_items_not_read: ");
    if (!text.contains(cif_code)) return text;
    text.remove(cif_code);
    const std::pair<const char*, const char*> plain[] = {
        {"k = 0, as the group is grey",
         "the propagation vector is taken as k = 0: the file gives none, and a grey group allows no other"},
        {"k = 0, as the identity transform fixes it",
         "the propagation vector is taken as k = 0: the file gives none, and its parent-to-child transform implies it"},
        {"no crysta item has these names", "EasyDiffraction has no items with these names"},
        {"crysta calculates these values itself", "EasyDiffraction calculates these values itself"},
        {"crysta cannot tell an empty, ? or . text from one left out, so it reads the item as left out",
         "an empty, ? or . text cannot be told from a value left out, so the item is read as left out"},
    };
    for (const auto& [from, to] : plain) text.replace(QLatin1String(from), QLatin1String(to));
    return text;
}
}  // namespace

WarningListModel::WarningListModel(QObject* parent) : RowTableModel({"message", "severity"}, parent) {}

void WarningListModel::setMessages(const QStringList& messages, const QStringList& sources) {
    messages_.clear();
    for (qsizetype i = 0; i < messages.size(); ++i) {
        // A warning with its project file is that file's (fileKey); a Text-tab edit of the file settles it.
        const QString source = sources.value(i);
        const QString key = source.isEmpty() ? QStringLiteral("load:%1").arg(i) : fileKey(QStringLiteral("load-file:"), source, messages[i]);
        if (lists(key)) continue;
        messages_.push_back({next_id_++, key, plain_message(messages[i]), QStringLiteral("warning")});
    }
    changed();
}

QString WarningListModel::fileKey(const QString& origin, const QString& file, const QString& text) {
    return origin + file + QLatin1Char(':') + text;
}

void WarningListModel::post(const QString& key, const QString& text, const QString& severity) {
    for (const Message& message : messages_) {
        if (message.key == key) {
            return;
        }
    }
    messages_.push_back({next_id_++, key, plain_message(text), severity});
    changed();
}

void WarningListModel::withdraw(const QString& key) {
    for (std::size_t i = 0; i < messages_.size(); ++i) {
        if (messages_[i].key == key) {
            messages_.erase(messages_.begin() + static_cast<std::ptrdiff_t>(i));
            changed();
            return;
        }
    }
}

void WarningListModel::withdrawText(const QString& text) {
    const QString shown = plain_message(text);
    if (std::erase_if(messages_, [&shown](const Message& message) { return message.text == shown; }) > 0) changed();
}

bool WarningListModel::lists(const QString& key) const {
    return std::any_of(messages_.begin(), messages_.end(), [&key](const Message& message) { return message.key == key; });
}

QStringList WarningListModel::keys(const QString& prefix) const {
    QStringList found;
    for (const Message& message : messages_) {
        if (message.key.startsWith(prefix)) {
            found.append(message.key);
        }
    }
    return found;
}

void WarningListModel::markViewed() {
    for (Message& message : messages_) {
        message.viewed = true;
    }
    recount();
}

void WarningListModel::dismiss(int row) {
    if (row < 0 || row >= static_cast<int>(messages_.size())) {
        return;
    }
    messages_.erase(messages_.begin() + row);
    changed();
}

void WarningListModel::dismissAll() {
    messages_.clear();
    changed();
}

void WarningListModel::changed() {
    publish();
    recount();
}

void WarningListModel::publish() {
    QList<Row> rows;
    for (const Message& message : messages_) {
        rows.append({reinterpret_cast<const void*>(static_cast<quintptr>(message.id)), {message.text, message.severity}});
    }
    setTableRows(rows);
}

void WarningListModel::recount() {
    // An information note (a data point the 2θ offset puts out of range) is listed but not counted: the status bar's
    // count is of warnings and errors (the owner, 2026-11-22).
    const int unviewed = static_cast<int>(std::count_if(messages_.begin(), messages_.end(), [](const Message& message) {
        return !message.viewed && message.severity != QLatin1String("information");
    }));
    if (unviewed != unviewed_) {
        unviewed_ = unviewed;
        emit unviewedCountChanged();
    }
}

// ---- Session ------------------------------------------------------------------------------------

struct Session::PendingOpenSource {
    QPointer<Session> owner;
    QString path;
    PendingOpenSource(Session& session,const QString& source):owner(&session),path(source) {
        if(!path.isEmpty())session.pending_open_sources_.append(path);
    }
    PendingOpenSource(const PendingOpenSource&)=delete;
    PendingOpenSource& operator=(const PendingOpenSource&)=delete;
    ~PendingOpenSource() {
        if(owner && !path.isEmpty()) {
            owner->pending_open_sources_.removeOne(path);
            owner->releaseTemporaryRoots({});
        }
    }
};

Session::Session(QObject* parent, AssistantWorkReportOptions options)
    : QObject(parent), work_report_options_(options), examples_(new ExampleListModel(this)), warnings_(new WarningListModel(this)) {
    current_ = this;
    online_sources_ = new OnlineSourcesModel(this);
    online_search_ = new OnlineSearch(online_sources_, this);
    // The example projects come from the collections (ADR-0068); the bundled catalogue alone lists them.
    collection_examples_ = new CollectionExamples(online_sources_, this);
#if EDI_APP_ASSISTANT
    assistant_ = new AssistantViewModel(this, options);
#endif
    initializeSession();
}
#if EDI_APP_ASSISTANT && !defined(__EMSCRIPTEN__)
Session::Session(edi::assistant::native::NativeDependencies dependencies,QObject* parent,AssistantWorkReportOptions options)
    : QObject(parent),work_report_options_(options),examples_(new ExampleListModel(this)),warnings_(new WarningListModel(this)) {
    current_ = this;
    online_sources_ = new OnlineSourcesModel(this);
    online_search_ = new OnlineSearch(online_sources_, this);
    // The example projects come from the collections (ADR-0068); the bundled catalogue alone lists them.
    collection_examples_ = new CollectionExamples(online_sources_, this);
    assistant_=new AssistantViewModel(std::move(dependencies),this,options);
    initializeSession();
}
#endif
void Session::initializeSession() {
    connect(collection_examples_, &CollectionExamples::noticeChanged, this, &Session::examplesNoticeChanged);
    // After the collections, which read the changed sources first. Files of a source no longer chosen are not used.
    connect(online_sources_, &OnlineSourcesModel::sourcesChanged, this, [this] {
        if (!tutorial_staging_ && !tutorial_saving_) return;
        cancelTutorialFiles();
        emit tutorialFilesOutdated();
    });
#if EDI_APP_ASSISTANT
    connect(assistant_, &AssistantViewModel::conversationRetired, this, &Session::retireAssistantIntent);
    connect(this, &Session::projectDirectoryUsed, assistant_, &AssistantViewModel::projectSaved);
#endif
    // crysta's warnings reach Messages, never only the terminal (the owner, 2026-10-23).
    edi::collect_engine_warnings();
    // What a crash left of unpacked archives (edi ADR-0052).
    edi::remove_stale_archive_directories();
    // The web app keeps a project's unsaved state a few seconds after its last edit (edi ADR-0052 §9).
    keep_timer_ = new QTimer(this);
    keep_timer_->setSingleShot(true);
    keep_timer_->setInterval(3000);
    connect(keep_timer_, &QTimer::timeout, this, &Session::keepChanges);
    // The desktop keeps an untitled project's recovery copy the same few seconds after its last edit, and offers what
    // a stop left (edi ADR-0052, "The recovery copy").
    recovery_timer_ = new QTimer(this);
    recovery_timer_->setSingleShot(true);
    recovery_timer_->setInterval(3000);
    connect(recovery_timer_, &QTimer::timeout, this, &Session::keepRecoveryCopy);
    if (!WebFiles::available()) recovery_offers_ = RecoveryEntry::claimLeft();
    if (WebFiles::available()) {
        connect(WebStorage::instance(), &WebStorage::usableChanged, this, &Session::locationTextChanged);
    }
    // Commit the shared history lease only after this actual owner finished
    // every fallible initialization step (ADR-0057).
#if EDI_APP_ASSISTANT
    assistant_->finishHistoryInitialization();
#endif
}

#if EDI_APP_ASSISTANT
bool Session::assistantRetainsProject(ProjectViewModel* project) const { return assistant_->retainsSessionProject(project); }
bool Session::assistantPrepareRestore(ProjectViewModel* project, const QString& source, const std::function<bool()>& commit) {
    return assistant_->prepareSessionProjectRestore(project, source, commit);
}
bool Session::assistantSaveNotified(ProjectViewModel* project) const { return assistant_->ordinarySaveNotification(project); }
#else
bool Session::assistantRetainsProject(ProjectViewModel*) const { return false; }
bool Session::assistantPrepareRestore(ProjectViewModel*, const QString&, const std::function<bool()>&) { return true; }
bool Session::assistantSaveNotified(ProjectViewModel*) const { return false; }
#endif

Session::~Session() {
    if (current_ == this) current_ = nullptr;
    // An untitled operation still open ends with the session: no continuation, and its browser claim revoked.
    if (current_untitled_ && !current_untitled_->settled()) {
        current_untitled_->markSuperseding();
        if (current_untitled_->state() == UntitledOperation::State::Writing && !current_untitled_->destination.stage.isEmpty())
            WebStorage::instance()->revoke(current_untitled_->untitledKey, current_untitled_->id(),
                                           current_untitled_->destination.stage);
        current_untitled_->settle(UntitledOperation::State::Superseded);
    }
    // Quitting after Don't save deletes the copy; any other quit keeps it. Each writer ends before the app does.
    if (recovery_ && recovery_discarded_) recovery_->close();
    recovery_.reset();
    recovery_closed_.clear();
    recovery_offers_.clear();
#if EDI_APP_ASSISTANT
    delete assistant_;  // a build without the assistant never makes one, and has no complete type to delete
#endif
    assistant_=nullptr;
    // QObject normally deletes children after members. The workers/models must
    // stop before archive roots remove their files.
    project_=nullptr;
    while(auto* model=findChild<ProjectViewModel*>(QString{},Qt::FindDirectChildrenOnly)) {
        disconnect(model,nullptr,this,nullptr);model->blockSignals(true);delete model;
    }
    releaseTemporaryRoots({std::exchange(temporary_folder_,QString{}),std::exchange(web_copy_,QString{})});
}

void Session::releaseTemporaryFolder() {
    releaseTemporaryRoots({std::exchange(temporary_folder_,QString{})});
}

QString Session::prepareCopyRoot(const char* kind) {
    const auto root=QString::fromStdString(edi::fresh_archive_directory(kind));
    try { retainTemporaryRoots({root}); }
    catch(...) { edi::remove_archive_directory(root.toStdString());throw; }
    return root;
}

void Session::retainTemporaryRoots(const QStringList& candidates) {
    for(const auto& candidate:candidates)if(!candidate.isEmpty()) {
        const auto root=QString::fromStdString(edi::detail::archive_directory_root(candidate.toStdString()));
        if(!root.isEmpty() && !retained_temporary_roots_.contains(root))retained_temporary_roots_.append(root);
    }
}

namespace {
// Where the path leads with its links resolved; it need not exist yet.
std::filesystem::path physical_path(const QString& path) {
    std::error_code error;
    auto result=std::filesystem::weakly_canonical(QFileInfo(path).filesystemFilePath(),error);
    if(error)throw std::runtime_error("Temporary backing-root independence is unavailable");
    return result;
}

// Whether one of the paths of `closure` is the folder `root` or lies in it; what cannot be told counts as in use.
bool folder_in_use(const QString& root,const QStringList& closure) {
    const auto directory=physical_path(root);
    std::error_code error;
    const bool exists=std::filesystem::exists(directory,error);
    if(error)return true;
    std::set<std::filesystem::path> compared;  // a folder's files share their ancestors
    for(const auto& path:closure) {
        auto cursor=physical_path(path);
        // Canonical ancestors plus filesystem equivalence cover aliases,
        // directory mounts, descendant paths and not-yet-written leaves.
        for(;;) {
            if(!compared.insert(cursor).second)break;
            if(exists && std::filesystem::exists(cursor,error)) {
                if(std::filesystem::equivalent(directory,cursor,error))return true;
                if(error)return true;
            } else if(error)return true;
            if(!exists) {
                const auto [inside,outside]=std::mismatch(directory.begin(),directory.end(),cursor.begin(),cursor.end());
                if(inside==directory.end())return true;
            }
            const auto parent=cursor.parent_path();if(parent==cursor || parent.empty())break;cursor=parent;
        }
    }
    return false;
}
}  // namespace

void Session::addProjectFiles(ProjectViewModel* owner,const std::function<void(const QString&)>& add) {
    const auto& model=owner->project();
    add(owner->path());add(QString::fromStdString(model.metadata.path));
    add(QString::fromStdString(model.scan_data_root));add(QString::fromStdString(model.archive));
    if(model.sequential_fit.declared()) {
        const auto scan=edi::scan_datasets(model);add(QString::fromStdString(scan.directory));
        // The folder stands for its files; only a link among them can lead into another. Told from the listing, so no
        // file is looked at. A series in one HDF5 file names that file as its directory.
        if(std::filesystem::is_directory(scan.directory))
            for(const auto& file:std::filesystem::directory_iterator(scan.directory))
                if(file.is_symlink())add(QString::fromStdString(file.path().string()));
    }
    if(const auto& staged=owner->retired_result_) {
        add(staged->directory);add(staged->recovery_directory);
        if(staged->lease)add(staged->lease->path());
    }
    // The ordinary archive owner supplies the actual file/link closure.
    for(const auto& folder:{owner->path(),QString::fromStdString(model.scan_data_root)})if(!folder.isEmpty())
        for(const auto& file:edi::project_archive_members(folder.toStdString()))add(QDir(folder).filePath(QString::fromStdString(file)));
}

QStringList Session::pathsInUse(const QPointer<ProjectViewModel>& target,const QString& openedFrom) const {
    QStringList closure;
    QSet<QString> added;
    const auto add=[&](const QString& path) {
        if(path.isEmpty() || added.contains(path))return;
        added.insert(path);closure.append(path);
    };
    add(openedFrom);
    for(const auto& source:pending_open_sources_)add(source);
    if(target) {
        addProjectFiles(target,add);
        add(archive_location_);if(read_only_copy_)add(read_only_source_);
        add(temporary_folder_);add(web_copy_);add(web_source_path_);
    }
    if(aside_) {  // a project a tutorial set aside still owns its folders
        if(aside_->project)addProjectFiles(aside_->project,add);
        add(aside_->temporary_folder);add(aside_->web_copy);add(aside_->archive_location);
        if(aside_->read_only_copy)add(aside_->read_only_source);
    }
    // Retirement cancels delivery, but an in-flight worker joins only in
    // the model's destructor. Every live child still owns its backing data.
    for(QObject* child:children())if(auto* held=qobject_cast<ProjectViewModel*>(child))
        if(held!=target)addProjectFiles(held,add);
    return closure;
}

void Session::releaseTemporaryRoots(const QStringList& candidates,const QString& openedFrom) noexcept {
    const QPointer<Session> receiver(this);const QPointer<ProjectViewModel> target(project_);  // NOLINT(clang-analyzer-core.NullDereference): this is live here.
    const auto binding=replacement_generation_;
    const auto current=[&]{return receiver && project_==target && replacement_generation_==binding;};
    try {
        retainTemporaryRoots(candidates);
        if(retained_temporary_roots_.isEmpty())return;
        const auto closure=pathsInUse(target,openedFrom);
        for(qsizetype i=0;i<retained_temporary_roots_.size();) {
            if(!current())return;
            const auto root=retained_temporary_roots_.at(i);
            if(folder_in_use(root,closure)){++i;continue;}
            if(!current())return;
            edi::remove_archive_directory(root.toStdString());
            retained_temporary_roots_.removeAt(i);
        }
    }catch(...) {} // Unproved independence keeps the existing registered owner.
}

bool Session::openProject(const QUrl& location) {
    LoadAttempt attempt(this);
    const QPointer<Session> receiver(this);
    const QPointer<ProjectViewModel> before(project_);
    const auto binding=replacement_generation_;
    QString source;
    if (location.isLocalFile()) {
        // A save stopped between its two moves left the folder absent with the project beside it: it comes back
        // before the folder is looked at (ADR-0137). One that cannot be settled is refused by the load, which says why.
        const QString path = QDir::cleanPath(location.toLocalFile());
        if (!QFileInfo::exists(path) && !QFileInfo(path).isSymLink()) {
            try {
                edi::recover_project_writes(path.toStdString());
            } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch): the load refuses it with its reason
            }
        }
        const QFileInfo given(QDir::cleanPath(location.toLocalFile()));
        source = given.isFile() && given.fileName() == QStringLiteral("project.edi")
            ? QFileInfo(given.absolutePath()).canonicalFilePath() : given.canonicalFilePath();
    }
    if (openProjectAt(location)) {
        opened_project_location_ = source;
        opened_location_generation_ = project_generation_;
        qCInfo(lcApp, "project opened");
        return true;
    }
#if EDI_APP_ASSISTANT
    if(receiver && assistant_->sessionProjectRestorePending())return false;
#endif
    // A stale outer Open neither reports its successor's error as its own nor
    // decorates that successor. False does not imply no partial adoption.
    if(!receiver || replacement_generation_!=binding || project_!=before)return false;
    auto message=last_error_.isEmpty()?tr("The project at %1 could not be opened").arg(location.toLocalFile().isEmpty()?location.toString():location.toLocalFile()):last_error_;
    // A data, structure or experiment file dropped on the window.
    if(QFileInfo(location.toLocalFile()).isFile())message=refusal_in_place(message,location.toLocalFile(),LoadPlace::Project);
    if(!receiver || replacement_generation_!=binding || project_!=before)return false;
    emit loadFailed(message, report(&attempt));
    return false;
}

bool Session::openProjectCopy(const QUrl& location) {
    const QPointer<Session> self(this);
    copy_folder_ = true;
    const auto done = qScopeGuard([self] { if (self) self->copy_folder_ = false; });
    return openProject(location);
}

QString Session::openedProjectLocation() const {
    return project_ != nullptr && project_generation_ == opened_location_generation_ ? opened_project_location_ : QString{};
}

QString Session::openedWebProjectName() const {
    return project_ != nullptr && project_generation_ == opened_web_generation_ ? opened_web_name_ : QString{};
}

QString Session::openedWebProjectFingerprint() const {
    return project_ != nullptr && project_generation_ == opened_web_generation_ ? opened_web_fingerprint_ : QString{};
}

bool Session::openExample(const QString& exampleId) {
    LoadAttempt attempt(this);
    const QPointer<Session> receiver(this);
    const QPointer<ProjectViewModel> before(project_);
    const auto binding=replacement_generation_;
    if (openExampleNamed(exampleId)) {
        qCInfo(lcApp, "example requested: %s", qPrintable(exampleId));
        return true;
    }
    // A stale outer Open neither reports its successor's error as its own nor
    // decorates that successor. False does not imply no partial adoption.
    if(!receiver || replacement_generation_!=binding || project_!=before)return false;
    const auto message=last_error_.isEmpty()?tr("The example %1 could not be opened").arg(exampleId):last_error_;
    if(!receiver || replacement_generation_!=binding || project_!=before)return false;
    emit loadFailed(message, report(&attempt));
    return false;
}

bool Session::isTemporaryPath(const QString& path) const {
    if (path.isEmpty()) return false;
    if (edi::in_archive_directories(path.toStdString())) return true;
    const QString clean = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    const QString temporary = QDir::cleanPath(QFileInfo(QDir::tempPath()).canonicalFilePath());
    const QString given = QDir::cleanPath(QDir::tempPath());
    for (const QString& root : {temporary, given}) {
        if (!root.isEmpty() && (clean == root || clean.startsWith(root + u'/'))) return true;
    }
    // macOS names its temporary folder through /private; a path may come either way.
    const QString canonical = QFileInfo(clean).canonicalFilePath();
    return !canonical.isEmpty() && !temporary.isEmpty() && canonical.startsWith(temporary + u'/');
}

bool Session::openProjectAt(const QUrl& location, const QString& example) {
    if (!location.isLocalFile()) {
        setLastError(QStringLiteral("cannot open %1: only local projects (file: URLs) can be opened")
                         .arg(location.toString()));
        return false;
    }
    // Without a trailing separator (a path from Recent projects may end in one): the copy target is the folder's name.
    QString source = QDir::cleanPath(location.toLocalFile());
    const PendingOpenSource pending(*this,source);
    // edi ADR-0052: a project record opens its folder; an archive is unpacked by the core into a temporary folder and
    // opens unsaved, so its first Save asks where to keep it.
    const QFileInfo given(source);
    if (given.isFile() && given.fileName() == QStringLiteral("project.edi")) {
        source = given.absolutePath();
    } else if (given.isFile() && edi::is_project_archive(source.toStdString())) {
        return open(source,example,[this,given] {
        const QPointer<Session> receiver(this);const QPointer<ProjectViewModel> target(project_);  // NOLINT(clang-analyzer-core.NullDereference): this is live here.
        const auto binding=replacement_generation_;auto pathBinding=path_generation_;
        const auto current=[&]{return receiver && target && project_==target && replacement_generation_==binding && pathBinding!=UINT64_MAX && path_generation_==pathBinding;};
        temporary_folder_ = QString::fromStdString(target->project().scan_data_root);
        // The archive is the project's location and Save rewrites it, unless it cannot be written back: a read-only
        // file or folder, or the browser's uploaded copy (owner, 2026-10-25).
        const QFileInfo folder(given.absolutePath());
        if (!WebFiles::available() && given.isWritable() && folder.isWritable()) {
            if(pathBinding==UINT64_MAX)return false;
            ++pathBinding; // This Open's actual workIn owns one path notification.
            target->workIn(QString::fromStdString(target->project().scan_data_root));
            if(!current())return false;
            archive_location_ = given.absoluteFilePath();
            if(!announcePlace(archive_location_,current))return false;
        } else {
            setOpenedArchive(given.fileName());
        }
        if(!current())return false;
        releaseTemporaryRoots({});
        return current();
        });
    }
    // A project in a folder this user may not write (a read-only tree) runs in a temporary copy, as an example does,
    // so a fit never writes into it; Save As writes the project where the user chooses.
    const QFileInfo folder(source), analysis(source + QStringLiteral("/analysis"));
    // A project in this build's own example folder opens as a copy, as a read-only one does: a run's results never
    // land in a committed example (the owner, 2026-11-16).
    bool sourceExample = false;
#if defined(EDI_CLI_PROJECTS_DIR)
    {
        const QString examples = QDir::cleanPath(QStringLiteral(EDI_CLI_PROJECTS_DIR)) + u'/';
        sourceExample = QDir::cleanPath(folder.absoluteFilePath()).startsWith(examples);
    }
#endif
    if (folder.isDir() && (copy_folder_ || sourceExample || !folder.isWritable() || (analysis.exists() && !analysis.isWritable()))) {
        QString copyRoot;
        try { copyRoot=prepareCopyRoot("read-only"); }
        catch(const std::exception& error) { setLastError(QString::fromUtf8(error.what()));return false; }
        const QPointer<Session> copyOwner(this);
        const auto cleanup=qScopeGuard([copyOwner,copyRoot]{if(copyOwner)copyOwner->releaseTemporaryRoots({copyRoot});});
        const QString target=QDir(copyRoot).filePath(folder.fileName());
        return openCopy(source,target,{},[this,folder] {
        const QPointer<Session> receiver(this);const QPointer<ProjectViewModel> openedOwner(project_);  // NOLINT(clang-analyzer-core.NullDereference): this is live here.
        const auto binding=replacement_generation_;const auto pathBinding=path_generation_;
        const auto current=[&]{return receiver && openedOwner && project_==openedOwner && replacement_generation_==binding && pathBinding!=UINT64_MAX && path_generation_==pathBinding;};
        read_only_copy_ = true;
        read_only_source_ = folder.absoluteFilePath();
        emit needsSaveAsChanged();if(!current())return false;
        emit locationTextChanged();if(!current())return false;
        emit projectDirectoryUsed(folder.absoluteFilePath());if(!current())return false;
        if(!current())return false;
        releaseTemporaryRoots({});
        return current();
        });
    }
    return open(source,{},[this,folder] {
        const QPointer<Session> receiver(this);const QPointer<ProjectViewModel> target(project_);  // NOLINT(clang-analyzer-core.NullDereference): this is live here.
        const auto binding=replacement_generation_;const auto pathBinding=path_generation_;
        emit projectDirectoryUsed(folder.absoluteFilePath());
        return receiver && target && project_==target && replacement_generation_==binding && pathBinding!=UINT64_MAX && path_generation_==pathBinding;
    });
}

bool Session::copyTree(const QString& source, const QString& target, const QString& linked) {
    const QString shared =
        linked.isEmpty() ? QString() : QDir::cleanPath(QFileInfo(linked).absoluteFilePath()) + u'/';
    QDirIterator files(source, QDir::Files, QDirIterator::Subdirectories);
    while (files.hasNext()) {
        const QString file = files.next();
        const QString destination = target + file.mid(source.size());
        QDir().mkpath(QFileInfo(destination).absolutePath());
        // A scan data file is only read: the copy links to it, and copies it only where linking is refused (another
        // file system). Its permissions are the original's, so they are left alone.
        if (!shared.isEmpty() && QDir::cleanPath(QFileInfo(file).absoluteFilePath()).startsWith(shared)) {
            std::error_code error;
            std::filesystem::create_hard_link(file.toStdString(), destination.toStdString(), error);
            if (!error) {
                continue;
            }
        }
        if (!QFile::copy(file, destination)) {
            return false;
        }
        QFile::setPermissions(destination, QFile::ReadOwner | QFile::WriteOwner);
    }
    return true;
}

QString Session::projectLocation() const {
    if (project_ == nullptr) {
        return {};
    }
    if (!archive_location_.isEmpty()) {
        return archive_location_;
    }
    QString location = project_->path();
    if (ApplicationInfo::demoIdentity() && !opened_example_.isEmpty()) {
        const auto root=QString::fromStdString(edi::detail::archive_directory_root(location.toStdString()));
        if(!root.isEmpty())location.replace(0,root.size(),QStringLiteral("<temporary>"));
    }
    return location;
}

bool Session::locationExists(const QString& path) const {
    if (path.isEmpty()) return false;
    const QFileInfo info(QDir::cleanPath(path));
    return info.exists() || info.isSymLink();
}

QString Session::existingParentFolder(const QString& path) const {
    if (path.isEmpty()) return {};
    const QFileInfo parent(QFileInfo(path).absolutePath());
    return parent.isDir() ? parent.absoluteFilePath() : QString{};
}

QString Session::locationText() const {
    if (project_ == nullptr) {
        return {};
    }
    // The web app (edi ADR-0052 §9): the disk's folder or .zip by its name, else the browser's own storage, or the tab
    // alone where the browser keeps nothing (a private window may not).
    if (WebFiles::available()) {
        if (!webPlaceInBrowser()) {
            return web_place_.name;
        }
        return WebStorage::instance()->usable() ? tr("In this browser only")
                                                : tr("Only in this tab: this browser keeps nothing, use Save project as…");
    }
    if (!archive_location_.isEmpty()) {
        return archive_location_;
    }
    if (!opened_example_.isEmpty()) {
        return tr("Not saved yet: example %1").arg(examples_->titleOf(opened_example_));
    }
    if (!opened_archive_.isEmpty()) {
        return tr("Not saved yet: opened from %1").arg(opened_archive_);
    }
    if (read_only_copy_) {
        return tr("Not saved yet: a copy of %1").arg(read_only_source_);
    }
    return project_->path();
}

bool Session::needsSaveAs() const {
    // Every project in the web app has its place, which Save writes, except an untitled one, which Create names first.
    return project_ != nullptr &&
           (untitled_ || (!WebFiles::available() &&
                          (project_->path().isEmpty() || !opened_example_.isEmpty() || read_only_copy_)));
}

bool Session::setUntitled(bool untitled) {
    if (untitled == untitled_) return true;
    const QPointer<Session> receiver(this);
    untitled_ = untitled;
    emit untitledChanged();
    // A listener may have closed the session or changed the value back: the second signal is not for that state.
    if (!receiver || untitled_ != untitled) return false;
    emit needsSaveAsChanged();
    return receiver && untitled_ == untitled;
}

bool Session::startUntitledProject(const QString& suRule, bool reportLibraries) {
    if (project_ != nullptr) return false;
#if EDI_APP_ASSISTANT
    // Navigation during the assistant's Create must keep its original owner until the popup's OK (ADR-0017 §13).
    if (assistant_->ordinaryProjectCreationPending()) return false;
#endif
    const QPointer<Session> receiver(this);
    QPointer<ProjectViewModel> draft;
    try {
        edi::Project work = edi::empty_project("untitled", {});
        if (suRule == QStringLiteral("iucr_19") || suRule == QStringLiteral("iucr_99")) work.su_rule = suRule.toStdString();
        work.report_html_offline = reportLibraries;
        draft = new ProjectViewModel(std::move(work), this, colour_scheme_);
    } catch (const std::exception& refusal) {
        if (receiver) setLastError(QString::fromUtf8(refusal.what()));
        return false;
    }
    if (!replaceProject(draft, {}, {}, false, nullptr, nullptr, true)) {
        if (receiver && draft && project_ != draft) draft->deleteLater();
        return false;
    }
    if (!receiver || !draft || project_ != draft) return false;
    if (!setUntitled(true) || project_ != draft) return false;
    // In the web app its recovery copy is marked untitled, so a recovered one is untitled again (setWebPlace).
    if (WebFiles::available()) setWebPlace({web_place_.key, QStringLiteral("untitled"), tr("Untitled project")});
    return true;
}

bool Session::follow(const std::function<bool()>& step) {
    // The assistant's save answers in its own call.
    if (following_ || assistant_save_origin_ != 0) return step();
    const QPointer<Session> receiver(this);
    following_ = true;
    save_continues_ = false;
    save_open_untitled_ = 0;
    bool saved = false;
    {
        const auto ended = qScopeGuard([&receiver] {
            if (receiver) receiver->following_ = false;
        });
        saved = step();
    }
    if (!receiver) return saved;
    if (!saved && save_continues_) {
        save_open_ = true;
        return false;
    }
    settleSave(saved);
    return saved;
}

void Session::settleSave(bool saved) {
    save_waits_ = 0;
    save_open_untitled_ = 0;
    if (std::exchange(save_open_, false)) emit deferredSaveSettled(saved);
}

// A row whose question opens now is answered first, and its question says so. One that was open before is refused by its
// title, further on.
bool Session::rowAsksFirst() {
    if (project_ == nullptr || !project_->questionRefusal().isEmpty() || project_->leaveEntries()) return false;
    if (assistant_save_origin_ != 0) return false;  // its answer says why
    setLastError({});
    return true;
}

bool Session::save() {
    if (rowAsksFirst()) return false;
    return follow([this] { return saveNow(); });
}

bool Session::leadsElsewhere() {
    try {
        edi::require_same_place(project_->project());
        return false;
    } catch (const std::exception& refusal) {
        setLastError({});  // said again at every press
        setLastError(QString::fromUtf8(refusal.what()));
        return true;
    }
}

QString Session::lossRefusal(const edi::Project& saved) const {
    try {
        edi::require_project_files(saved, project_->project());
        return {};
    } catch (const std::exception& refusal) {
        const QString text = QString::fromUtf8(refusal.what());
        return edi::lost_scan_results(edi::link_folder(project_->project())).empty()
                   ? text
                   : tr("%1 To go on without the lost results, choose Reset fits.").arg(text);
    }
}

bool Session::saveNow() {
    if (project_ == nullptr) return false;
    if (const QString waiting = project_->unappliedRefusal(); !waiting.isEmpty()) {
        setLastError(waiting);
        return false;
    }
    if (const QString open = project_->questionRefusal(); !open.isEmpty()) {
        setLastError({});  // said again at every press
        setLastError(open);
        return false;
    }
    const bool web = WebFiles::available();
    if (web) {
        // Where the browser keeps nothing, nothing is saved: the project stays unsaved and the window says why
        // (owner, 2026-10-25).
        if (webPlaceInBrowser() && !WebStorage::instance()->usable()) {
            setLastError({});
            emit webStorageUnavailable();
            return false;
        }
        if (web_writing_) {
            setLastError(tr("The project is still being saved: save again once it is written."));
            return false;
        }
    } else if (needsSaveAs()) {
        setLastError(QStringLiteral("this project has no directory of its own yet: save it as"));
        return false;
    }
    if (leadsElsewhere()) return false;
    if (const QString lost = lossRefusal(project_->savedModel()); !lost.isEmpty()) {
        setLastError({});  // said again at every press
        setLastError(lost);
        return false;
    }
    if (askAboutForeignFiles()) return false;
    // A Save into the project's folder writes its texts; a .zip or a browser place is written whole (edi ADR-0069).
    const auto operation = beginSave(web || !archive_location_.isEmpty(), web || !archive_location_.isEmpty(),
                                     [this](const SaveOperation& answered) {
                                         follow([this, &answered] { return saveWith(answered); });
                                     },
                                     [this] { return save(); });
    return operation && saveWith(*operation);
}

// The hold a browser write keeps until its answer. The answer ends it, once everyone has been told, however long the
// callback itself is kept: what waited for the save goes on then (edi ADR-0069).
static auto heldUntilAnswered(auto hold) {
    return [held = std::make_shared<decltype(hold)>(std::move(hold))] {
        return qScopeGuard([held] { held->reset(); });
    };
}

bool Session::saveWith(const SaveOperation& operation) {
    const auto logged = [](const char* line) {
        qCInfo(lcApp, "%s", line);
        return true;
    };
    if (!owns(operation)) return false;
    // A Save moves the open project to what it writes: changed since the plan, it is planned again (edi ADR-0069).
    if (!planned(operation)) return queueReplan(operation), false;
    if (const QString lost = lossRefusal(*operation.snapshot); !lost.isEmpty()) {
        setLastError(lost);
        return false;
    }
    if (WebFiles::available()) {
        if (web_writing_) {
            setLastError(tr("The project is still being saved: save again once it is written."));
            return false;
        }
        // What the Save writes is staged on a copy and written to the place; the open project takes that snapshot only
        // once the place holds it (webSaveFinished says when).
        const QString name = project_->path().isEmpty() ? folderNameFor(project_->name())
                                                        : QFileInfo(project_->path()).fileName();
        Staged staged;
        if (!stageCopy(operation, "web", name, staged) || !readyToWrite(operation, staged)) {
            return false;
        }
        const WebPlace place = web_place_;
        const QPointer<ProjectViewModel> saving = project_;
        const quint64 revision = project_->revision();
        const quint64 generation = project_generation_;
        web_writing_ = true;
        writeWebPlace(place, staged.folder, [this, saving, revision, generation, staged, place,
                                            answered = heldUntilAnswered(operation.hold)](bool written) {
            const auto ended = answered();
            web_writing_ = false;
            // A project set aside and shown again is the same object in a later generation: its earlier Save is over.
            if (saving.isNull() || saving != project_ || project_generation_ != generation) {
                QDir(staged.root).removeRecursively();
                return;
            }
            if (!written) {
                QDir(staged.root).removeRecursively();
                emit webSaveFinished(false);
                return;
            }
            const auto take = takeWebSave(staged, revision);
            if (take == WebTake::Lost) return;
            const bool saved = take == WebTake::Taken;
            if (!saved) {
                QDir(staged.root).removeRecursively();
            } else {
                // Saved, the changes kept for a reload are no longer needed.
                WebStorage::instance()->dropRecovery(place.key);
                emit webSaved(place.kind);
            }
            emit webSaveFinished(saved);
        });
        return logged("project saved");
    }
    if (needsSaveAs()) {
        setLastError(QStringLiteral("this project has no directory of its own yet: save it as"));
        return false;
    }
    if (!archive_location_.isEmpty()) {
        // The archive is written from a staged copy, and the open project then takes that snapshot and works in its
        // folder: a refused archive leaves the project as it was. Its lock keeps another save of it out meanwhile.
        std::shared_ptr<void> archive_lock;
        try {
            archive_lock = edi::lock_project(archive_location_.toStdString());
        } catch (const std::exception& refusal) {
            setLastError(tr("%1 could not be written: %2").arg(archive_location_, QString::fromUtf8(refusal.what())));
            return false;
        }
        if (askAboutForeignFiles(&operation)) return false;
        Staged staged;
        if (!stageCopy(operation, "saved", {}, staged) || !readyToWrite(operation, staged) ||
            !publishArchive(staged, archive_location_)) {
            return false;
        }
        emit projectDirectoryUsed(archive_location_);
        return logged("project saved");
    }
    // It is staged whole beside the folder, checked in full, and put in the folder's place, so a refusal leaves the
    // folder as it was (edi ADR-0069).
    return saveOwnFolder(operation, QUrl::fromLocalFile(project_->path()));
}

std::optional<Session::SaveOperation> Session::beginSave(bool wholeTree, bool stores, SaveContinuation again,
                                                        std::function<bool()> replan, quint64 untitled) {
    // Save as already answered for its linked data: an answer for this save alone, refused or planned again too.
    const QString answered = std::exchange(next_save_data_, QString());
    if (project_ == nullptr || leadsElsewhere()) return std::nullopt;
    if (!answered.isEmpty() && replan)
        replan = [this, answered, again = std::move(replan)] { return saveAnswered(answered, again); };
    if (const QString open = project_->questionRefusal(); !open.isEmpty()) {
        setLastError({});  // said again at every press
        setLastError(open);
        return std::nullopt;
    }
    // A change whose calculation is refused goes back, so what it made is not saved: the save goes on once that is
    // decided (edi ADR-0149).
    if (project_->editUndecided() && !project_->fit()->running()) {
        if (assistant_save_origin_ != 0 || project_->assistant_save_origin_ != 0) {
            setLastError(tr("The last change is still being calculated: save again once it is done."));
            return std::nullopt;
        }
        setLastError({});
        SaveOperation waiting;
        waiting.id = ++save_operations_;
        const bool followed = following_;
        (followed ? save_waits_ : other_save_waits_) = waiting.id;
        save_continues_ = true;
        waiting.project = project_;
        waiting.replacement = replacement_generation_;
        waiting.replan = std::move(replan);
        waiting.untitled = untitled;
        waiting.begun = replanning_;
        project_->whenEditsDecided([receiver = QPointer<Session>(this), waiting, followed] {
            Session* const session = receiver.data();
            if (session == nullptr) return;
            // A save asked for again meanwhile goes on in its place.
            const quint64 newest = followed ? session->save_waits_ : session->other_save_waits_;
            if (newest == waiting.id || waiting.untitled != 0) session->queueReplan(waiting);
        });
        return std::nullopt;
    }
    // A save starts only on a project nothing else is changing: no edit still publishing, no failed presentation and
    // no other save (edi ADR-0069). It then holds the project before reading anything from it.
    if (const QString refusal = project_->criticalEditRefusal(false, false, false, true); !refusal.isEmpty()) {
        setLastError(refusal);
        return std::nullopt;
    }
    // Nor while a fit runs or is still publishing its end: the save would plan from a project about to change.
    if (const QString refusal = project_->prepareSave(); !refusal.isEmpty()) {
        setLastError(refusal);
        return std::nullopt;
    }
    // Pending scan edits live in the running model only: the save says what it will not keep.
    if (!replanning_) project_->announceUnfittedEdits();
    if (!replanning_) folder_wait_left_ = folder_wait_per_save;
    SaveOperation operation;
    operation.id = ++save_operations_;
    operation.project = project_;
    operation.replacement = replacement_generation_;
    operation.hold = holdProject();
    // One snapshot the decision, the plan and the writer all read (edi ADR-0069): a drag held back is settled first,
    // the project kept alive through what that announces, and the save goes on only for the project it began for.
    {
        const ProjectViewModel::PublicationScope publication(*project_);
        project_->settleHeld();
    }
    if (!owns(operation) || operation.project->retired_) return std::nullopt;
    // What settleHeld announced may have ended the untitled operation this save plans for, or started another one.
    if (untitled != 0 && !untitledOwns(current_untitled_, untitled)) return std::nullopt;
    operation.untitled = untitled;
    operation.snapshot = std::make_shared<const edi::Project>(project_->savedModel());
    operation.revision = project_->revision();
    operation.wholeTree = wholeTree;
    operation.replan = std::move(replan);
    // Every save is staged whole and published by renaming the checked stage, the project's own folder included: its
    // plan counts every file it carries and its receipt covers each of them. Only a save that moves the project asks
    // for its size alone; one into the project's own folder asks when it would copy linked data (edi ADR-0069).
    operation.stores = stores;
    operation.plan = project_->saveDataPlan(wholeTree, true, stores);
    const SaveDataPlan& plan = operation.plan;
    const bool linked = plan.value(QStringLiteral("linked")).toBool();
    operation.treeReceipt = true;
    operation.inputs = project_->linkedInputsKey(operation.treeReceipt, &operation.frames);
    // Only a save that may copy a linked scan in looks at its files; none reads them before it copies them.
    if (linked && answered != QLatin1String("linked") &&
        (!answered.isEmpty() || plan.value(QStringLiteral("ask")).toBool() ||
         plan.value(QStringLiteral("mode")).toString() == QLatin1String("all")))
        project_->noteLinkedFrames(operation.frames);
    if (linked && (answered == QLatin1String("copy") || answered == QLatin1String("linked"))) {
        operation.include = answered == QLatin1String("copy");
        if (operation.include) {
            if (const QString why = project_->linkedDataUnavailable(); !why.isEmpty()) {
                setLastError(why);
                return std::nullopt;
            }
        }
        return operation;
    }
    if (plan.value(QStringLiteral("ask")).toBool()) {
        if (assistant_save_origin_ != 0 || project_->assistant_save_origin_ != 0) {
            // A question nobody answers would leave the assistant's save neither done nor refused.
            setLastError(tr("This save asks first what to do with the project's data: save from the window to answer."));
            return std::nullopt;
        }
        // The question replaces an earlier one, whose save ends unanswered.
        if (save_question_ && save_question_->followed && !following_)
            QMetaObject::invokeMethod(this, [this] { settleSave(false); }, Qt::QueuedConnection);
        save_question_ = SaveQuestion{++save_questions_, operation, std::move(again), operation.untitled, following_};
        save_continues_ = true;
        // The user may take their time: the answer holds it again. Nothing here holds it while asking either, so an
        // answer given at once, inside the signal, can.
        save_question_->operation.hold.reset();
        operation.hold.reset();
        const qint64 bytes = plan.value(QStringLiteral("bytes")).toLongLong();
        qCInfo(lcApp, "save asks first: %lld bytes in %d files, linked data %s", static_cast<long long>(bytes),
               plan.value(QStringLiteral("files")).toInt(), linked ? "yes" : "no");
        emit saveDataChoiceNeeded(save_question_->request, bytes, plan.value(QStringLiteral("files")).toInt(),
                                  plan.value(QStringLiteral("large")).toBool(), linked);
        return std::nullopt;  // asked, not refused: no message
    }
    operation.include = linked && plan.value(QStringLiteral("mode")).toString() == QLatin1String("all");
    // Including data that is not here cannot be done: refused before anything is written, never saved still linked.
    if (operation.include) {
        if (const QString why = project_->linkedDataUnavailable(); !why.isEmpty()) {
            setLastError(why);
            return std::nullopt;
        }
    }
    return operation;
}

void Session::setNextSaveData(const QString& choice) {
    next_save_data_ = choice == QLatin1String("copy") || choice == QLatin1String("linked") ? choice : QString();
}

bool Session::saveAnswered(const QString& choice, const std::function<bool()>& save) {
    next_save_data_ = choice;
    const bool saved = save();
    next_save_data_.clear();  // a save refused before it began leaves nothing for the next one
    return saved;
}

void Session::queueReplan(const SaveOperation& operation) {
    // Planned again once the current call has unwound, and only for the project and replacement it was planned for: a
    // project opened or created meanwhile is never saved under the earlier request.
    if (!operation.replan) return;
    save_continues_ = true;
    // The untitled operation it writes for waits for this replan, and only that operation is marked.
    if (operation.untitled != 0 && untitledOwns(current_untitled_, operation.untitled))
        current_untitled_->advance(UntitledOperation::State::Replanning);
    const auto queued = std::make_shared<std::function<bool()>>(
        [receiver = QPointer<Session>(this), project = operation.project, replacement = operation.replacement,
         replan = operation.replan, begun = operation.begun] {
            if (!receiver || project.isNull() || receiver->project_ != project || receiver->replacement_generation_ != replacement) return false;
            // The same save once it has begun: it warns once and waits for the report no longer in all.
            receiver->replanning_ = begun;
            const auto replanned = qScopeGuard([receiver] {
                if (receiver) receiver->replanning_ = false;
            });
            return replan();
        });
    if (operation.untitled == 0) queued_replan_ = queued;
    QMetaObject::invokeMethod(
        this,
        [queued] {
            if (const auto replan = std::exchange(*queued, nullptr)) replan();
        },
        Qt::QueuedConnection);
}

std::function<bool()> Session::takeReplan() {
    const auto queued = std::exchange(queued_replan_, nullptr);
    return queued ? std::exchange(*queued, nullptr) : nullptr;
}

bool Session::owns(const SaveOperation& operation) const {
    return !operation.project.isNull() && operation.project == project_ && operation.replacement == replacement_generation_;
}

std::shared_ptr<ProjectViewModel::OperationHold> Session::holdProject() {
    struct Held {
        std::unique_lock<std::recursive_timed_mutex> folder;
        ProjectViewModel::OperationHold project;
        Held(ProjectViewModel& model, std::chrono::milliseconds& left) : folder(lock_project_folder_for_save(left)), project(model) {}
    };
    const auto held = std::make_shared<Held>(*project_, folder_wait_left_);
    return {held, &held->project};
}

bool Session::hold(SaveOperation& operation) {
    if (!owns(operation)) {
        setLastError(tr("The project changed before the save could go on: nothing was saved."));
        return false;
    }
    if (operation.hold) return true;
    if (const QString refusal = project_->criticalEditRefusal(); !refusal.isEmpty()) {
        setLastError(refusal);
        return false;
    }
    operation.hold = holdProject();
    return true;
}

QString Session::replacementRefusal() const {
    if (project_ == nullptr) return {};
    if (const QString held = project_->operationRefusal(); !held.isEmpty() || !aside_next_) return held;
    // A tutorial keeps the project it sets aside: not one a shown fit or a trial has its own edits on.
    return project_->setAsideRefusal();
}

bool Session::sameInputs(const SaveOperation& operation) const {
    return owns(operation) && project_->linkedInputsKey(operation.treeReceipt) == operation.inputs;
}

bool Session::planned(const SaveOperation& operation) const {
    return sameInputs(operation) && project_->revision() == operation.revision;
}

void Session::answerSaveData(int request, const QString& choice) {
    // Only the question asked last is answered, and only for the project it was asked for: the answer completes that
    // question's own save operation, and no other save sees it.
    if (!save_question_ || save_question_->request != request) return;
    SaveQuestion question = std::move(*save_question_);
    save_question_.reset();
    // A question of an untitled operation (ADR-0100) answers that operation only: Cancel rejects it, and an answer for
    // an operation that gave way changes nothing, not even the session's message.
    std::shared_ptr<UntitledOperation> untitled;
    if (question.untitled != 0) {
        const auto op = current_untitled_;
        const bool own = op && op->id() == question.untitled && !op->settled();
        if (!own) return;
        if (choice != QLatin1String("copy") && choice != QLatin1String("linked")) {
            settleUntitled(op, UntitledOperation::State::Rejected);
            return;
        }
        if (!resumeUntitled(op, question.untitled)) return;
        untitled = op;
    }
    if (choice != QLatin1String("copy") && choice != QLatin1String("linked")) {  // cancelled: nothing is saved
        if (question.followed) {
            setLastError({});
            settleSave(false);
        }
        return;
    }
    // A refusal here ends the untitled operation too, refused, so what waits for it is abandoned.
    const QPointer<Session> receiver(this);
    const auto refuse = [&](const QString& why) {
        if (!why.isEmpty()) setLastError(why);
        if (receiver && untitled) settleUntitled(untitled, UntitledOperation::State::Refused);
        if (receiver && question.followed) settleSave(false);
    };
    if (!owns(question.operation))
        return refuse(tr("The project changed before the save could go on: nothing was saved."));
    if (!hold(question.operation)) return refuse({});  // hold said why
    if (!receiver) return;
    question.operation.include =
        question.operation.plan.value(QStringLiteral("linked")).toBool() && choice == QLatin1String("copy");
    if (question.operation.include) {
        if (const QString why = project_->linkedDataUnavailable(); !why.isEmpty()) return refuse(why);
    }
    if (untitled && !resumeUntitled(untitled, question.untitled)) return;
    if (question.again) question.again(question.operation);
}

QString Session::foreignFiles(std::shared_ptr<const edi::ProjectFiles>* seen) const {
    if (project_ == nullptr) return {};
    const bool web = WebFiles::available();
    QStringList found;
    // The browser compares the files of a place on the disk itself, as it writes them (edi ADR-0052 §9).
    if (!web && !needsSaveAs()) {
        const QString place = archive_location_.isEmpty() ? project_->path() : archive_location_;
        const auto changed = edi::files_changed_elsewhere(project_->project(), place.toStdString(), seen);
        if (!changed.empty()) {
            found << tr("Another program changed %1 since the project was opened or last saved.")
                         .arg(QString::fromStdString(edi::named_files(changed)));
        }
    }
    if (web ? web_place_.kind == QStringLiteral("zip") : !archive_location_.isEmpty()) {
        const std::string others = edi::files_beside_project(project_->path().toStdString());
        if (!others.empty()) {
            found << tr("%1 also holds files beside the project, which this would remove: %2.")
                         .arg(web ? web_place_.name : QFileInfo(archive_location_).fileName(),
                              QString::fromStdString(others));
        }
    }
    return found.join(QLatin1Char('\n'));
}

bool Session::askAboutForeignFiles(const SaveOperation* operation) {
    // A file where the project's folder was, or a folder where its archive was, can never be saved over: refused, not
    // asked about, as the answer could change nothing.
    if (project_ != nullptr && !WebFiles::available() && !needsSaveAs()) {
        const bool archive = !archive_location_.isEmpty();
        const QFileInfo place(archive ? archive_location_ : project_->path());
        if (place.exists() && place.isDir() == archive) {
            const QString why = archive ? tr("%1 is a folder; nothing was replaced.")
                                        : tr("%1 is not a folder; nothing was replaced.");
            setLastError(why.arg(place.absoluteFilePath()));
            return true;
        }
    }
    std::shared_ptr<const edi::ProjectFiles> seen;
    QString text;
    try {
        text = foreignFiles(&seen);
    } catch (const std::exception& refusal) {
        setLastError(QString::fromUtf8(refusal.what()));
        return true;
    }
    if (text.isEmpty()) return false;
    // Only the user answers, and a browser place has its own check, which would refuse the write.
    const bool assistant = assistant_save_origin_ != 0 || project_->assistant_save_origin_ != 0;
    if (assistant || WebFiles::available()) {
        setLastError(text + QLatin1Char('\n') +
                     (assistant ? tr("Save from the window to choose whether to save over them.")
                                : tr("Use Save project as… with another name: this archive then stays as it is.")));
        return true;
    }
    setLastError({});
    save_continues_ = true;
    QString data = std::exchange(next_save_data_, QString());
    if (operation != nullptr && operation->plan.value(QStringLiteral("linked")).toBool())
        data = operation->include ? QStringLiteral("copy") : QStringLiteral("linked");
    overwrite_question_ = OverwriteQuestion{++save_questions_, std::move(seen), data};
    const int request = overwrite_question_->request;
    // Once this save's call has ended, so that its answer starts a call of its own.
    QMetaObject::invokeMethod(
        this,
        [this, request, text] {
            if (overwrite_question_ && overwrite_question_->request == request) emit saveOverwriteNeeded(request, text);
        },
        Qt::QueuedConnection);
    return true;
}

void Session::answerSaveOverwrite(int request, bool overwrite) {
    if (!overwrite_question_ || overwrite_question_->request != request || project_ == nullptr) return;
    const OverwriteQuestion question = std::move(*overwrite_question_);
    overwrite_question_.reset();
    if (!overwrite) {
        setLastError({});
        settleSave(false);
        return;
    }
    edi::accept_project_files(project_->project(), question.seen);
    confirmed_file_ = question.seen && question.seen->one_file ? question.seen : nullptr;
    confirmed_for_ = replacement_generation_;
    edi::drop_files_beside_project(project_->path().toStdString());
    saveAnswered(question.data, [this] { return save(); });
}

QString Session::writeBackReports() {
    if (project_ == nullptr || archive_location_.isEmpty()) {
        return {};
    }
    const QString failed = tr("The reports were written, but %1 could not be rewritten: %2");
    // Rewriting the .zip is an operation like a save's (edi ADR-0069): not while a save waits for its answer or holds
    // the project, an edit is still being published or a fit is running or finishing. It holds the project, copies
    // its folder into a stage checked against a receipt of every file, stores what its links reach as a save to a
    // .zip does, and writes the .zip from that stage only.
    if (save_question_) return failed.arg(archive_location_, tr("a save is waiting for an answer"));
    if (const QString refusal = project_->criticalEditRefusal(); !refusal.isEmpty())
        return failed.arg(archive_location_, refusal);
    if (const QString refusal = project_->prepareSave(); !refusal.isEmpty()) return failed.arg(archive_location_, refusal);
    folder_wait_left_ = folder_wait_per_save;
    const auto hold = holdProject();
    if (const QString lost = lossRefusal(project_->savedModel()); !lost.isEmpty()) return failed.arg(archive_location_, lost);
    QJsonObject frames;
    const QString receipt = project_->linkedInputsKey(true, &frames);
    QString root;
    const auto release = qScopeGuard([&root] {
        if (!root.isEmpty()) remove_archive_directory_quietly(root);
    });
    try {
        const std::shared_ptr<void> archive_lock = edi::lock_project(archive_location_.toStdString());
        if (const QString foreign = foreignFiles(); !foreign.isEmpty()) return failed.arg(archive_location_, foreign);
        root = QString::fromStdString(edi::fresh_archive_directory("reports"));
        const QString folder = root + QStringLiteral("/project");
        if (const QString refused = project_->copyFolderAs(project_->path(), folder); !refused.isEmpty())
            return failed.arg(archive_location_, refused);
        if (const QString changed = project_->carriedBytesDiffer(receipt, folder, {}, true); !changed.isEmpty())
            return failed.arg(archive_location_, changed);
        if (const QString changed = project_->freezeCarriedFrames(frames, folder); !changed.isEmpty())
            return failed.arg(archive_location_, changed);
        if (const QString refused = project_->freezeLinks(receipt, folder); !refused.isEmpty())
            return failed.arg(archive_location_, refused);
        // The copy's links still read from the project's own folder; read from the copy, they lead to the same files.
        edi::relink_project_folder(folder.toStdString(), project_->path().toStdString());
        edi::write_project_archive(folder.toStdString(), archive_location_.toStdString(), project_->project());
        edi::remember_project_files(project_->project(), archive_location_.toStdString());
    } catch (const std::exception& refusal) {
        return failed.arg(archive_location_, QString::fromUtf8(refusal.what()));
    }
    return {};
}

bool Session::exportFullProf(const QUrl& parentDirectory, bool fixed) {
    if (!project_ || !parentDirectory.isLocalFile()) {
        return false;
    }
    if (const QString open = project_->questionRefusal(); !open.isEmpty()) {
        emit refused(open);
        return false;
    }
    const auto directory = QDir(parentDirectory.toLocalFile()).filePath(folderNameFor(project_->name()) +
                                                                        QStringLiteral("-fullprof"));
    try {
        const auto written = edi::export_project("FullProf", project_->project(), directory.toStdString(), fixed);
        qCInfo(lcApp, "FullProf project exported: %s", written.c_str());
    } catch (const std::exception& error) {
        emit refused(QString::fromUtf8(error.what()));
        return false;
    }
    return true;
}

namespace {
// An object-name key for a program: the built-in ones keep the names the menus have always had.
QString programKey(const std::string& program) {
    if (program == "FullProf") return QStringLiteral("fullProf");
    if (program == "GSAS-II") return QStringLiteral("gsas");
    if (program == "GSAS") return QStringLiteral("gsasExp");  // apart from GSAS-II's key
    QString key;
    for (const QChar c : QString::fromStdString(program)) {
        if (c.isLetterOrNumber()) key += c.toLower();
    }
    return key;
}
}  // namespace

QList<ProjectProgram> Session::projectImporters() const {
    QList<ProjectProgram> list;
    for (const auto& importer : edi::project_importers()) {
        QStringList patterns, suffixes;
        for (const auto& suffix : importer.suffixes) {
            const auto text = QString::fromStdString(suffix);
            // A browser matches the last extension only: .gsas.json is offered as .json.
            suffixes << text.mid(text.lastIndexOf(QLatin1Char('.')));
            patterns << QStringLiteral("*") + text << QStringLiteral("*") + text.toUpper();
        }
        const auto program = QString::fromStdString(importer.program);
        list.append({programKey(importer.program), program, QString::fromStdString(importer.suffixes.front()),
                     tr("%1 projects (%2)").arg(program, patterns.join(QLatin1Char(' '))),
                     importer.reads_neighbours ? QString() : suffixes.join(QLatin1Char(',')), importer.reads_neighbours});
    }
    return list;
}

void Session::expectImport(int request, const QString& program) {
    // A newer open than any still waited for, as openRequest.
    awaited_import_ = {request, program, ++open_request_, project_, project_ != nullptr ? project_->revision() : 0};
}

void Session::importUploaded(int request, const QList<QUrl>& files) {
    if (request == 0 || request != awaited_import_.request) return;
    const AwaitedImport import = std::exchange(awaited_import_, {});
    // An imported project holds its data: the uploaded copies go as this answer ends.
    if (import.open == open_request_ && import.project == project_) (void)openImport(import, files);
}

bool Session::openImport(const AwaitedImport& import, const QList<QUrl>& files) {
    const QPointer<Session> receiver(this);
    std::vector<std::string> paths;
    for (const QUrl& file : files) paths.push_back(file.toLocalFile().toStdString());
    QString project, refusal;
    try {
        project = QString::fromStdString(edi::imported_project_among(import.program.toStdString(), paths));
        if (project_ != nullptr && project_->modified() && project_->revision() != import.revision)
            refusal = tr("%1 was not opened: the open project was changed while it was read.\nOpen it again to replace the project.")
                          .arg(QFileInfo(project).fileName());
    } catch (const std::exception& error) {
        refusal = QString::fromUtf8(error.what());
    }
    if (refusal.isEmpty()) return openProject(QUrl::fromLocalFile(project));
    setLastError(refusal);
    if (receiver) emit loadFailed(refusal, report(nullptr));
    return false;
}

namespace {
// The folder an export is written to ends in the program's own name, in lower case: <project>-gsas-ii.
QString programFolder(const QString& program) {
    QString folder;
    for (const QChar c : program) folder += c.isLetterOrNumber() ? c.toLower() : QLatin1Char('-');
    return folder;
}
}  // namespace

QList<ProjectProgram> Session::projectExporters() const {
    QList<ProjectProgram> list;
    for (const auto& exporter : edi::project_exporters()) {
        QStringList files;
        for (const auto& kind : exporter.files) files.append(QString::fromStdString(kind));
        list.append({programKey(exporter.program), QString::fromStdString(exporter.program),
                     files.join(QLatin1Char(' ')), {}});
    }
    return list;
}

bool Session::exportProjectCopy(const QString& program, const QUrl& parentDirectory) {
    if (!project_ || !parentDirectory.isLocalFile()) {
        return false;
    }
    if (const QString open = project_->questionRefusal(); !open.isEmpty()) {
        emit refused(open);
        return false;
    }
    const auto directory = QDir(parentDirectory.toLocalFile())
                               .filePath(folderNameFor(project_->name()) + QLatin1Char('-') + programFolder(program));
    try {
        const auto written = edi::export_project(program.toStdString(), project_->project(), directory.toStdString());
        qCInfo(lcApp, "%s project exported: %s", qUtf8Printable(program), written.c_str());
    } catch (const std::exception& error) {
        emit refused(QString::fromUtf8(error.what()));
        return false;
    }
    return true;
}

bool Session::saveAs(const QUrl& directory) { return saveProjectAs(directory, false, false); }

namespace {
QString stopped_here() {
    return Session::tr("A save was stopped here. Open this project to get it back, or choose a new name.");
}
// Why a new project may not be saved at `path`: something is there already, or a stopped save keeps its project beside
// that name. Empty when neither is. It only looks (ADR-0052).
QString taken_place(const QString& path) {
    const QFileInfo place(path);
    if (place.isSymLink() || place.isJunction()) return Session::tr("This name belongs to a link. Choose a new name.");
    if (!place.exists()) {
        return edi::stopped_save_beside(path.toStdString())
                   ? stopped_here()
                   : QString();
    }
    return place.isDir() ? Session::tr("This folder already exists. Choose a new name.")
                         : Session::tr("This file already exists. Choose a new name.");
}
// What a write says when something took its name at the last step, also when that is gone again.
QString name_taken(const QString& path) {
    const QString there = taken_place(path);
    return there.isEmpty() ? Session::tr("Something else took this name. Choose a new name.") : there;
}
}  // namespace

// A free name beside a file that is replaced: "run (replaced 2026-12-29 22.40).zip".
static QString replaced_name(const QFileInfo& file) {
    const QString stem = file.dir().filePath(Session::tr("%1 (replaced %2)").arg(
        file.completeBaseName(), QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH.mm"))));
    const QString ending = QLatin1Char('.') + file.suffix();
    QString name = stem + ending;
    for (int next = 2; QFileInfo::exists(name); ++next) name = stem + QStringLiteral(" %1").arg(next) + ending;
    return name;
}

// The replaced file goes to the trash; where it is when it cannot, to be shown once the save has ended.
static QString trash_replaced(const QString& file) {
    if (Session::trashFile(file)) return {};
    return Session::tr("The replaced file could not go to the trash. It is still there as %1.").arg(QFileInfo(file).fileName());
}

bool Session::settleDestination(const QString& path) {
    try {
        if (project_) edi::require_same_place(project_->project());
        edi::recover_project_writes(path.toStdString());
        return true;
    } catch (const std::exception& refusal) {
        setLastError(tr("%1 could not be written: %2").arg(path, QString::fromUtf8(refusal.what())));
        return false;
    }
}

bool Session::saveOwnFolder(const SaveOperation& operation, const QUrl& directory) {
    if (!owns(operation)) return false;
    if(directory.isLocalFile()) {
        // A destination is fresh only once any stopped save of it is settled: that puts its earlier project back.
        if (!settleDestination(directory.toLocalFile())) return false;
        const QFileInfo target(directory.toLocalFile());
        if(!target.exists() && !target.isSymLink())return saveProjectAsFreshWith(operation,directory,false,false,true);
    }
    if (!directory.isLocalFile()) {
        setLastError(QStringLiteral("cannot save to %1: only local directories (file: URLs)").arg(directory.toString()));
        return false;
    }
    // The project's own folder: staged beside it, checked against the save's receipt, checked again right before it is
    // published, then put in the folder's place by renaming, so what was checked is what the folder holds; the project
    // then takes the staged snapshot (edi ADR-0069).
    QString folder = QFileInfo(directory.toLocalFile()).absoluteFilePath();
    if (const QString canonical = QFileInfo(folder).canonicalFilePath(); !canonical.isEmpty()) folder = canonical;
    // The save announces itself as an edit of the project, with the assistant's origin when it asked for it, as every
    // moving save does; nothing a listener does meanwhile can change the held project.
    {
        const QPointer<ProjectViewModel> target(project_);
        const auto origin = std::exchange(project_->assistant_save_origin_, 0);
        // cppcheck-suppress nullPointerRedundantCheck ; checked again below, after calls that can delete it
        target->notifyProjectEdited(origin);
        if (!target || !owns(operation)) return false;
    }
    if (!planned(operation)) return queueReplan(operation), false;
    // ADR-0137: the folder's lock is held from the copy to the swap, so no calc, fit or other writer changes the
    // folder between them and loses its work to the swap; the source's with it, in the one order every saver takes.
    std::shared_ptr<void> project_lock;
    try {
        project_lock = edi::lock_projects({folder.toStdString(), operation.snapshot->path});
    } catch (const std::exception& refusal) {
        setLastError(tr("%1 could not be written: %2").arg(folder, QString::fromUtf8(refusal.what())));
        return false;
    }
    // Looked at again under the lock: a fit or another save may have ended since the save began.
    if (askAboutForeignFiles(&operation)) return false;
    Staged staged;
    staged.replaces_project = true;
    if (!stageCopy(operation, "saved", {}, staged, QFileInfo(folder).absolutePath())) return false;
    const auto release = qScopeGuard([root = staged.root] { remove_archive_directory_quietly(root); });
    if (!readyToWrite(operation, staged) ||
        !publishStaged(staged.folder, folder, true, {}, nullptr, operation.inputs, staged.frames))
        return false;
    edi::remember_project_files(project_->project(), folder.toStdString());
    edi::Project published = *staged.project;
    edi::adopt_save_location(published, folder.toStdString());
    if (staged.scan.listing)
        staged.scan.listing->relocate(std::make_shared<const edi::Project>(published), staged.folder, folder);
    // Each publication can reenter: the rest goes on only for the project this save wrote (ADR-0100).
    const QPointer<Session> receiver(this);
    const QPointer<ProjectViewModel> saved(project_);
    const auto replacement = replacement_generation_;
    const auto current = [&] {
        return receiver && saved && project_ == saved && replacement_generation_ == replacement;
    };
    project_->takeStaged(folder, published, staged.scan);
    if (!current()) return false;
    archive_location_.clear();
    leaveTemporaryOrigin();
    if (!current()) return false;
    releaseTemporaryFolder();
    if (!announcePlace(folder, current)) return false;
    noteLocalProjectSaved(folder);
    if (!current()) return false;
    qCInfo(lcApp, "project saved");
    return true;
}

void Session::leaveTemporaryOrigin() {
    // Saved where the user chose, the project is no longer the example's, the archive's or the read-only tree's
    // temporary copy.
    read_only_copy_ = false;
    setOpenedArchive({});
    if (!opened_example_.isEmpty()) {
        opened_example_.clear();
        emit openedExampleChanged();
    }
}

// Same original staged native save/adopt owner; only fresh publication differs.
bool Session::saveProjectAsFresh(const QUrl& destination,bool zip,bool copy,bool notify,bool replace,
                                 const std::shared_ptr<const SaveAsRequest>& asked) {
    save_as_.reset();  // whichever dialog is still open belongs to an earlier Save as
    return follow([&] { return saveProjectAsNow(destination, zip, copy, notify, replace, asked); });
}

bool Session::saveProjectAsNow(const QUrl& destination,bool zip,bool copy,bool notify,bool replace,
                               const std::shared_ptr<const SaveAsRequest>& asked) {
    if (untitled_ && !copy) return saveUntitledAs(destination, zip, asked);
    if (asked) next_save_data_ = asked->data;
    const auto operation=beginSave(true,zip,[this,destination,zip,copy,notify,replace,asked](const SaveOperation& answered) {
        follow([&] { return saveProjectAsFreshWith(answered,destination,zip,copy,notify,nullptr,replace,asked); });},
        [this,destination,zip,copy,notify,replace,asked]{return saveProjectAsFresh(destination,zip,copy,notify,replace,asked);});
    return operation && saveProjectAsFreshWith(*operation,destination,zip,copy,notify,nullptr,replace,asked);
}

bool Session::linkedDataMoves(const Staged& staged, const QString& where) {
    // What the stage declares must read the same from the destination, before anything is published: nothing
    // is rewritten after the folder is in place.
    // Each declaration as staged must name the same file read from the destination. Compared as files, not
    // as text: untitled work has no folder of its own, so its declarations are absolute until written.
    const auto stage=staged.folder.toStdString(),placedAt=where.toStdString();
    // Data inside the stage (included) moves with the folder.
    const auto inside=QDir::cleanPath(staged.folder)+QLatin1Char('/');
    const auto differs=[&](const std::string& declared) {
        if(declared.empty())return false;
        const auto file=edi::linked_data_file(stage,declared);
        return !QDir::cleanPath(QString::fromStdString(file)).startsWith(inside) &&
            file!=edi::linked_data_file(placedAt,declared);
    };
    bool moved=differs(staged.project->sequential_fit.data_dir);
    for(const auto& experiment:staged.project->experiments)
        moved=moved || differs(experiment->data_path);
    return moved;
}

bool Session::announcePlace(const QString& where, const std::function<bool()>& current) {
    emit projectLocationChanged();if(!current())return false;
    emit needsSaveAsChanged();if(!current())return false;
    emit locationTextChanged();if(!current())return false;
    emit projectDirectoryUsed(where);if(!current())return false;
    return true;
}

bool Session::adoptFresh(ProjectViewModel* target, const Staged& staged, const QString& where, bool zip,
                         const std::function<bool()>& current) {
    target->takeStaged(zip?staged.folder:where,*staged.project,staged.scan);
    if(!current())return false;
    leaveTemporaryOrigin();if(!current())return false;
    if(zip) {
        releaseTemporaryFolder();if(!current())return false;
        temporary_folder_=staged.root;archive_location_=where;
    }else {
        archive_location_.clear();releaseTemporaryFolder();if(!current())return false;
    }
    return true;
}

bool Session::saveProjectAsFreshWith(const SaveOperation& operation,const QUrl& destination,bool zip,bool copy,
                                     bool notify,const std::shared_ptr<UntitledOperation>& untitled,bool replace,
                                     const std::shared_ptr<const SaveAsRequest>& asked) {
    if(!owns(operation))return false;
    // Changed since the plan, as while its question was open, a copy is planned again too (edi ADR-0069).
    if(!planned(operation))return queueReplan(operation),false;
    const QPointer<Session> receiver(this);
    const QPointer<ProjectViewModel> target(project_);
    const auto replacement=replacement_generation_;
    // An untitled operation's write goes on only while that operation is still the open one (ADR-0100).
    const auto current=[&]{return receiver && target && receiver->project_==target &&
        receiver->replacement_generation_==replacement && !target->retired_ &&
        (!untitled || (untitled==receiver->current_untitled_ && !untitled->settled() && !untitled->superseding()));};
    if(!current())return false;
    // A new project takes the files that are left, and says so before it is written.
    if(const auto missing=edi::missing_files_text(*operation.snapshot,target->project());!missing.empty() && !replanning_)
        emit target->information(tr("The new project is incomplete: %1 can no longer be found.").arg(QString::fromStdString(missing)));
    if(!current())return false;
    if(!destination.isLocalFile() || destination.toLocalFile().isEmpty()) {
        setLastError(tr("A fresh project destination must be a local file or folder."));return false;
    }
    const QFileInfo requested(QDir::cleanPath(destination.toLocalFile()));
    const auto seen=asked?asked->seen:nullptr;
    const bool replacing=(untitled && untitled->destination.replace) || (replace && !zip && !copy);
    if((seen || replacing) && target->readsDataAt(requested.absoluteFilePath())) {
        setLastError(tr("This project reads measured data from %1, which the save would replace. Choose a new name.")
                         .arg(QDir::toNativeSeparators(requested.absoluteFilePath())));
        return false;
    }
    if(replacing) {
        if(!settleDestination(requested.absoluteFilePath()))return false;
    } else if(const auto taken=seen?QString():taken_place(requested.absoluteFilePath());!taken.isEmpty()) {
        setLastError(taken);return false;
    }
    if(const auto refusal=target->criticalEditRefusal(false,false,true);!refusal.isEmpty()){setLastError(refusal);return false;}
    bool editingSet=false;
    const auto editing=qScopeGuard([target,&editingSet]{if(editingSet && target) {
        target->editing_=false;
        if(target->retired_ && !target->publication_depth_)target->deleteLater();
    }});
    if(!copy) {
        const auto origin=std::exchange(target->assistant_save_origin_,0);
        target->notifyProjectEdited(origin);if(!current())return false;
        if(const auto refusal=target->prepareSave();!refusal.isEmpty()){setLastError(refusal);return false;}
        target->editing_=true;editingSet=true;
        target->notifyProjectEdited(origin);
    }
    if(!editingSet) { target->editing_=true; editingSet=true; }
    if(!current())return false;
    // An edit made while the save notified (above) is not in its snapshot: the save is planned again once this one
    // has unwound, and the project adopts only what the snapshot's own revision wrote.
    if(!copy && !planned(operation)) {
        queueReplan(operation);
        return false;
    }
    const auto revision=operation.revision;
    Staged staged;
    // A temporary working folder goes with the save, so the results set aside in it go along (ADR-0137 point 5).
    staged.leaves_set_aside=copy || (temporary_folder_.isEmpty() && web_copy_.isEmpty() && !target->project().path.empty());
    // A folder is staged beside the destination at its own depth, so a linked folder declared relative to the stage is
    // declared the same for the destination; a .zip is archived from a folder inside its stage.
    if(!stageCopy(operation,copy?"copy":"saved",zip?QStringLiteral("project"):QString(),staged,requested.absolutePath(),true,zip))return false;
    const auto release=qScopeGuard([receiver,root=staged.root]{if(receiver)receiver->releaseTemporaryRoots({root});});
    if(!current() || target->revision()!=revision)return false;
    const auto parent=QDir(requested.absolutePath()).canonicalPath();
    if(parent.isEmpty() || requested.fileName().isEmpty()) {
        if(current()){setLastError(tr("The original fresh save parent is unavailable."));}return false;
    }
    const auto where=parent+QLatin1Char('/')+requested.fileName();
    const PendingOpenSource pendingOrigin(*this,where);
    std::shared_ptr<const edi::ProjectFiles> written;
    QString kept;  // says where the replaced file is, when not in the trash
    try {
        if(zip) {
            if(!readyToWrite(operation,staged))return false;
            const QString earlier=seen?replaced_name(QFileInfo(where)):QString();
            written=seen?edi::detail::write_project_archive_over(staged.folder.toStdString(),where.toStdString(),*staged.project,*seen,
                                                                 earlier.toStdString())
                        :edi::detail::write_project_archive_fresh(staged.folder.toStdString(),where.toStdString(),*staged.project,
                                                                  accessSource(true));
            if(seen)kept=trash_replaced(earlier);
            if(!copy)keepWorkFolder(staged);
        } else {
            if(linkedDataMoves(staged,where)) {
                setLastError(tr("The project's linked data could not be declared for %1: nothing was written").arg(where));
                return false;
            }
            if(!current() || target->revision()!=revision)return false;
            if(!readyToWrite(operation,staged) ||
               !publishStaged(staged.folder,where,replacing,accessSource(false),
                              untitled && replacing?&untitled->destination:nullptr))return false;
            staged.project->path=where.toStdString();staged.project->metadata.path=staged.project->path;
            if(staged.scan.listing)staged.scan.listing->relocate(staged.project,staged.folder,where);
        }
    }catch(const edi::detail::NameTakenError&) {
        if(current())setLastError(!seen?name_taken(where):edi::stopped_save_beside(where.toStdString())?stopped_here()
                                      :edi::stopped_save_beside(where.toStdString(),true)
                                          ?tr("The folder of %1 could not be checked; nothing was replaced.").arg(where)
                                      :tr("%1 changed after you chose to replace it; nothing was replaced.").arg(where));
        return false;
    }catch(const std::exception& refusal) {if(current())setLastError(QString::fromUtf8(refusal.what()));return false;}
    if(!current())return false; // The file commit is real; never decorate a successor.
    if(copy) {
        setLastError({});
        if(current() && !kept.isEmpty())emit target->message(kept);
        // The project takes nothing of a copy, so what the copy left out is said here.
        if(current() && !staged.scan.unsaved.isEmpty())emit target->message(staged.scan.unsaved);
        return current();
    }
    // An archive as it was written, not as another program may have left it since.
    confirmed_file_.reset();
    if(written)edi::accept_project_files(target->project(),written);
    else edi::remember_project_files(target->project(),where.toStdString());
    if(!adoptFresh(target.data(),staged,where,zip,current))return false;
    setLastError({});if(!current())return false;
    if(!kept.isEmpty())emit target->message(kept);
    if(!current())return false;
    // An untitled operation names the project itself once this returns (ADR-0100); untitled work reaches this only
    // through one (saveUntitledAs).
    if(untitled)return current();
    if(notify) {
        if(!announcePlace(where,current))return false;
        noteLocalProjectSaved(where);
    }
    return current();
}

// Save project as and Save a copy write to a new name, unless a person confirmed the file there (ADR-0052).
bool Session::saveProjectAs(const QUrl& target, bool zip, bool copy) {
    if (rowAsksFirst()) return false;
    return saveProjectAsFresh(target, zip, copy);
}

int Session::beginSaveAs(bool copy) {
    SaveAsRequest& asked = save_as_.emplace();
    asked.id = ++save_as_requests_;
    asked.generation = projectGeneration();
    asked.copy = copy;
    asked.data = std::exchange(next_save_data_, QString());
    return asked.id;
}

bool Session::saveAsCurrent(int request) const {
    return project_ && save_as_ && save_as_->id == request && save_as_->generation == projectGeneration();
}

bool Session::cancelSaveAs(int request) {
    const bool current = saveAsCurrent(request);
    if (current) save_as_.reset();
    return current;
}

QString Session::answerSaveAs(int request, const QUrl& target, bool zip, const QString& ending) {
    if (!saveAsCurrent(request) || !save_as_) return {};
    SaveAsRequest& asked = *save_as_;
    QFileInfo place(QDir::cleanPath(target.toLocalFile()));
    const bool added = zip && place.suffix().isEmpty();
    if (added) place.setFile(place.filePath() + QLatin1Char('.') + ending);
    asked.place = place.filePath();
    asked.zip = zip;
    if (place.isSymLink() || place.isJunction() || !place.exists()) return {};
    asked.own = !untitled_ && !needsSaveAs() &&
                place.canonicalFilePath() == QFileInfo(projectLocation()).canonicalFilePath();
    const QString kind = place.suffix().toLower();
    if (!zip || !place.isFile() || (kind != QLatin1String("zip") && kind != QLatin1String("h5"))) return {};
    const std::string file = place.absoluteFilePath().toStdString();
    try {
        if (!asked.own) asked.seen = edi::read_project_files(file);
        // A help against a slip, asked by content and after the stamp; the replaced file stays in any case.
        if (!edi::holds_project(file)) asked.refusal = tr("This file is not an edi project. Choose a new name.");
    } catch (const std::exception&) {
        asked.refusal = tr("This file could not be checked. Choose a new name.");
    }
    return added && !asked.own && asked.refusal.isEmpty() ? place.absoluteFilePath() : QString();
}

bool Session::finishSaveAs(int request) {
    if (!saveAsCurrent(request) || !save_as_) return false;
    const auto asked = std::make_shared<const SaveAsRequest>(std::move(*save_as_));
    save_as_.reset();
    if (!asked->refusal.isEmpty()) {
        setLastError(asked->refusal);
        return false;
    }
    if (asked->own && !asked->copy) {
        return saveAnswered(asked->data, [this] { return save(); });
    }
    if (rowAsksFirst()) return false;
    return saveProjectAsFresh(QUrl::fromLocalFile(asked->place), asked->zip, asked->copy, true, false, asked);
}

void Session::noteLocalProjectSaved(const QString& path) {
    const QString canonical = QFileInfo(path).canonicalFilePath();
    if (!canonical.isEmpty() && canonical == QFileInfo(projectLocation()).canonicalFilePath())
        emit localProjectSaved(canonical);
}

bool Session::publishArchive(Staged& staged, const QString& archive) {
    QString kept;
    try {
        if (confirmed_file_ && confirmed_for_ == replacement_generation_ && QFileInfo::exists(archive)) {
            const QString earlier = replaced_name(QFileInfo(QString::fromStdString(confirmed_file_->place)));
            edi::accept_project_files(project_->project(), edi::detail::write_project_archive_over(
                staged.folder.toStdString(), confirmed_file_->place, *staged.project, *confirmed_file_, earlier.toStdString()));
            confirmed_file_.reset();
            kept = trash_replaced(earlier);
        } else {
            edi::write_project_archive(staged.folder.toStdString(), archive.toStdString(), *staged.project);
            edi::remember_project_files(project_->project(), archive.toStdString());
        }
    } catch (const std::exception& refusal) {
        edi::remove_archive_directory(staged.root.toStdString());
        setLastError(QString::fromUtf8(refusal.what()));
        return false;
    }
    // The archive holds the staged snapshot: the open project takes it and works in its folder from now on.
    keepWorkFolder(staged);
    project_->takeStaged(staged.folder, *staged.project, staged.scan);
    releaseTemporaryFolder();
    temporary_folder_ = staged.root;
    if (!kept.isEmpty()) emit project_->message(kept);
    return true;
}

Session::WebTake Session::takeWebSave(const Staged& staged, quint64 revision) {
    // The place holds the staged snapshot. The open project takes it and works in its folder, unless it was edited
    // meanwhile (the newer edits stay unsaved) or a fit started (the fit owns where it works). What was written is
    // told of either way: here when it is not taken, else as the project takes it.
    const auto tellUnsaved = [saved = QPointer<ProjectViewModel>(project_), unsaved = staged.scan.unsaved] {
        if (saved && !unsaved.isEmpty()) emit saved->message(unsaved);
    };
    if (project_->revision() != revision) {
        emit webSaveFailed(tr("The project was written to its place, but it stays unsaved here: it changed while it was "
                              "written."),
                           tr("Save again to keep the changes."));
        tellUnsaved();
        return WebTake::Refused;
    }
    if (const QString refusal = project_->prepareSave(); !refusal.isEmpty()) {
        emit webSaveFailed(tr("The project was written to its place, but it stays unsaved here."), refusal);
        tellUnsaved();
        return WebTake::Refused;
    }
    const QPointer<Session> receiver(this);
    const QPointer<ProjectViewModel> taking(project_);
    const auto replacement = replacement_generation_;
    project_->takeStaged(staged.folder, *staged.project, staged.scan);
    // Taking it can reenter. A project that went meanwhile took the stage with it: the stage is released as any
    // retired root is, kept while something still reads it.
    if (!receiver) return WebTake::Lost;
    if (!taking || project_ != taking || replacement_generation_ != replacement) {
        releaseTemporaryRoots({staged.root});
        return WebTake::Lost;
    }
    releaseTemporaryFolder();
    const auto previousWeb=std::exchange(web_copy_,staged.root);
    web_source_path_=staged.folder;
    releaseTemporaryRoots({previousWeb});
    return WebTake::Taken;
}

bool Session::stageCopy(const SaveOperation& operation, const char* purpose, const QString& name, Staged& staged,
                        const QString& parent, bool admitted, bool archive) {
    if (!owns(operation)) return false;
    // The snapshot the save planned is what it writes; linked inputs changed since cannot be the ones it planned.
    if (!sameInputs(operation)) {
        setLastError(tr("The project's linked data changed while the save waited: save again."));
        return false;
    }
#if !EDI_WORKER_OWNER_THREAD
    const auto& demand = operation.snapshot->linked_scan_demand;
    if (operation.include && demand && demand->local_count() < demand->size()) {
        const QPointer<Session> receiver(this);
        const quint64 revision = project_->revision();
        QEventLoop wait;
        QFutureWatcher<QString> download;
        connect(&download, &QFutureWatcher<QString>::finished, &wait, &QEventLoop::quit);
        // The fetcher and the download counter both need the owner thread. Keep the save's project
        // hold while waiting.
        download.setFuture(QtConcurrent::run([snapshot = operation.snapshot] {
            try {
                for (const std::string& file : snapshot->linked_scan_demand->names()) {
                    // Every file, so one at a time in the read-ahead slot, never in a view's.
                    snapshot->linked_scan_demand->ensure(file, edi::ScanDemand::Slot::ahead);
                }
            } catch (const std::exception& refusal) {
                return tr("The scan data could not be downloaded for this save: %1.\nRetry the "
                          "save or keep the data linked.")
                    .arg(QString::fromUtf8(refusal.what()));
            }
            return QString();
        }));
        wait.exec(QEventLoop::ExcludeUserInputEvents);
        if (!receiver || !owns(operation) || !download.isFinished()) return false;
        if (const QString refusal = download.result(); !refusal.isEmpty()) {
            setLastError(refusal);
            return false;
        }
        if (project_->revision() != revision || !sameInputs(operation)) {
            setLastError(
                tr("The project changed while its data was being downloaded: save again."));
            return false;
        }
    }
#endif
    // What a Save writes (round, adopt, recalculate, write), done on a copy in a folder of its own, once the project
    // may be saved at all: the open project is left as it is.
    if (const QString refusal = project_->prepareSave(admitted); !refusal.isEmpty()) {
        setLastError(refusal);
        return false;
    }
    QString included;
    bool includedAny = false;
    std::vector<std::string> migratedResults;
    try {
        staged.root = QString::fromStdString(parent.isEmpty()?edi::fresh_archive_directory(purpose):
            edi::detail::fresh_archive_directory_at(purpose,parent.toStdString()));
        staged.folder = name.isEmpty() ? staged.root : staged.root + QLatin1Char('/') + name;
        auto copy = std::make_shared<edi::Project>(*operation.snapshot);
        QString copiedScratch;
        if(!parent.isEmpty() && !copy->path.empty()) {
            const auto source=QFileInfo(QString::fromStdString(copy->path)).canonicalFilePath();
            if(!source.isEmpty()) {
                copy->path=source.toStdString();copy->metadata.path=copy->path;
                const auto relative=QDir(source).relativeFilePath(staged.root);
                if(relative!=QStringLiteral("..") && !relative.startsWith(QStringLiteral("../")) && !QDir::isAbsolutePath(relative))
                    copiedScratch=QDir(staged.folder).filePath(relative);
            }
        }
        // An archive keeps the checksum of each outside file it links, here in the project too, so a later Save or
        // report written back keeps the file first written rather than what is there then (edi ADR-0069).
        if (archive) edi::record_linked_file_digests(*copy);
        const edi::UnsavedCorrelations unsaved;
        edi::save_project_as(*copy, staged.folder.toStdString(), migratedResults);
        if(!copiedScratch.isEmpty() && QFileInfo::exists(copiedScratch) && !QDir().rmdir(copiedScratch))
            throw edi::IoError("cannot remove the native save's copied empty staging directory");
        // Linked data the save includes goes into the staged copy only (edi ADR-0069).
        if (operation.include) {
            const QPointer<Session> receiver(this);
            const QPointer<ProjectViewModel> target(project_);
            const auto shown = qScopeGuard([&target] { if (target) target->endSaveCopy(); });
            const QString refusal = project_->includeDataInto(
                *copy, staged.folder, &included, &includedAny, &operation.frames,
                [&](qint64 done, qint64 total) { return target->showSaveCopy(done, total) && receiver && owns(operation); });
            if (!receiver) {
                edi::remove_archive_directory(staged.root.toStdString());
                return false;
            }
            if (!refusal.isEmpty()) throw edi::IoError(refusal.toStdString());
            // Rows of another folder keep its name: they are not of the copied files.
            const ScanSession* scan = project_->scanSession();
            if (!included.isEmpty() && scan != nullptr && scan->index().error.empty() &&
                scan->index().other_folder.empty()) {
                for (std::string& file :
                     edi::move_scan_results(staged.folder.toStdString(), copy->sequential_fit.data_dir))
                    if (std::ranges::find(migratedResults, file) == migratedResults.end())
                        migratedResults.push_back(std::move(file));
            }
            if (const QString changed = project_->seriesFileChanged(operation.inputs, false); !changed.isEmpty())
                throw edi::IoError(changed.toStdString());
        }
        if (staged.leaves_set_aside) ScanSession::leaveSetAsideOut(staged.folder.toStdString());
        edi::EngineWarningReading reading;  // said once the save is published, and never for one that failed
        edi::adopt_saved_project(*copy, staged.folder.toStdString(), &migratedResults);
        for (const std::string& warning : reading.take()) staged.scan.warnings << QString::fromStdString(warning);
        staged.scan.unsaved = QString::fromStdString(unsaved.note());
        staged.project = std::move(copy);
    } catch (const std::exception& refusal) {
        if (!staged.root.isEmpty()) {
            edi::remove_archive_directory(staged.root.toStdString());
        }
        setLastError(QString::fromUtf8(refusal.what()));
        return false;
    }
    // The carried files are the bytes the save planned (its receipt), checked in the staged copy before it is published.
    // What the save wrote itself (a linked scan copied into scans/<name>) is not a carried file.
    QStringList written;
    if (!migratedResults.empty() && !sameInputs(operation)) {
        edi::remove_archive_directory(staged.root.toStdString());
        setLastError(tr("The project's scan results changed while saving: save again."));
        return false;
    }
    for (const auto& file : migratedResults) written << QString::fromStdString(file);
    if (staged.leaves_set_aside) written << ScanSession::setAsidePlace();
    if (!included.isEmpty() && staged.project) written << QString::fromStdString(staged.project->sequential_fit.data_dir);
    // So is a linked HDF5 series' file, from the web or this computer, copied in where the series now reads it.
    if (includedAny && staged.project && operation.snapshot) {
        const auto& before = operation.snapshot->experiments;
        const auto& after = staged.project->experiments;
        for (std::size_t i = 0; i < before.size() && i < after.size(); ++i) {
            if (!after[i]->data_member.empty() && !after[i]->data_path.empty() && after[i]->data_path != before[i]->data_path)
                written << QString::fromStdString(after[i]->data_path);
        }
    }
    if (const QString changed = project_->carriedBytesDiffer(operation.inputs, staged.folder, written);
        !changed.isEmpty()) {
        edi::remove_archive_directory(staged.root.toStdString());
        setLastError(changed);
        return false;
    }
    // Everything that can refuse happens before the save is published: a scan's results and its listing too.
    if (const QString refusal = project_->stageScan(*staged.project, staged.scan, migratedResults.empty());
        !refusal.isEmpty()) {
        edi::remove_archive_directory(staged.root.toStdString());
        setLastError(refusal);
        return false;
    }
    if (staged.scan.wroteRun) written << QStringLiteral("analysis/scan-run.json");
    staged.scan.included = included;
    staged.scan.includedData = includedAny;
    staged.written = written;
    // A frame the writer linked into the stage is the same file as in the project: the stage gets a copy of its own,
    // checked against the frame as the save started, so nothing written to the project's frame later is published. A
    // save in the project's own place only checks it.
    staged.frames = operation.frames;
    if (const QString changed =
            project_->freezeCarriedFrames(operation.frames, staged.folder, staged.replaces_project, &staged.frames);
        !changed.isEmpty()) {
        edi::remove_archive_directory(staged.root.toStdString());
        setLastError(changed);
        return false;
    }
    return true;
}

void Session::keepWorkFolder(Staged& staged) {
    if (!staged.project) return;
    const QString folder = QString::fromStdString(edi::keep_working_folder(*staged.project, staged.folder.toStdString()));
    if (folder == staged.folder) return;
    if (staged.scan.listing) staged.scan.listing->relocate(staged.project, staged.folder, folder);
    staged.root = QString::fromStdString(edi::detail::archive_directory_root(folder.toStdString()));
    staged.folder = folder;
}

bool Session::sealed(const SaveOperation& operation, const Staged& staged) {
    if (const QString changed = project_ != nullptr && owns(operation)
                                    ? project_->carriedBytesDiffer(operation.inputs, staged.folder, staged.written)
                                    : tr("The project changed before the save could go on: nothing was saved.");
        !changed.isEmpty()) {
        edi::remove_archive_directory(staged.root.toStdString());
        setLastError(changed);
        return false;
    }
    return true;
}

bool Session::readyToWrite(const SaveOperation& operation, const Staged& staged) {
    if (!sealed(operation, staged)) return false;
    // A row may have asked its question while the save waited for its own answer.
    if (const QString open = project_->questionRefusal(); !open.isEmpty()) {
        edi::remove_archive_directory(staged.root.toStdString());
        setLastError(open);
        return false;
    }
    if (!operation.stores) return true;
    // A writer that stores what links reach reads only the stage's own bytes: each link is replaced by the bytes it
    // reaches, checked against the receipt as they are written.
    if (const QString refused = project_->freezeLinks(operation.inputs, staged.folder); !refused.isEmpty()) {
        edi::remove_archive_directory(staged.root.toStdString());
        setLastError(refused);
        return false;
    }
    return true;
}

std::string Session::accessSource(bool archive) const {
    if (archive && !archive_location_.isEmpty()) return archive_location_.toStdString();
    if (read_only_copy_) return read_only_source_.toStdString();
    // An untitled project, an example and an opened archive work in edi's own temporary folder, whose permissions say
    // nothing.
    if (needsSaveAs() || !temporary_folder_.isEmpty() || !web_copy_.isEmpty()) return {};
    return project_->path().toStdString();
}

bool Session::publishStaged(const QString& stage, const QString& destination, bool replace, const std::string& source,
                            const UntitledOperation::Destination* approved, const QString& receipt,
                            const QJsonObject& frames) {
    // Two of the callers have no try of their own, so a filesystem error is reported here as the save's refusal.
    try {
        return publishStagedOrThrow(stage, destination, replace, source, approved, receipt, frames);
    } catch (const edi::detail::NameTakenError&) {
        setLastError(name_taken(destination));
        return false;
    } catch (const std::exception& refusal) {
        setLastError(tr("%1 could not be written: %2").arg(destination, QString::fromUtf8(refusal.what())));
        return false;
    }
}

bool Session::publishStagedOrThrow(const QString& stage, const QString& destination, bool replace,
                                   const std::string& source, const UntitledOperation::Destination* approved,
                                   const QString& receipt, const QJsonObject& frames) {
    namespace fs = std::filesystem;
    std::error_code error;
    const fs::path to(destination.toStdString());
    // ADR-0137: the swap runs under the destination's lock, after any write left part way there is settled.
    // Settled whether or not the destination is there: a stopped swap leaves its path empty with the earlier
    // project kept beside it, and that project comes back before this one is placed. A new name settles nothing.
    const std::shared_ptr<void> project_lock = edi::lock_project(destination.toStdString());
    if (replace) {
        edi::recover_project_writes(destination.toStdString());
    } else if (const QString taken = taken_place(destination); !taken.isEmpty()) {
        setLastError(taken);
        return false;
    }
    const fs::file_status status = fs::symlink_status(to, error);
    // The folder keeps the permissions of the one it replaces, and a new one takes the project's, not the stage's
    // private ones.
    if (fs::is_directory(status))
        fs::permissions(stage.toStdString(), status.permissions(), fs::perm_options::replace, error);
    else
        edi::detail::set_new_folder_access(stage.toStdString(), source);
    const bool there = fs::exists(status) || fs::is_symlink(status);
    // An approved folder that is gone is not a fresh destination: what the user agreed to replace is no longer there.
    if (approved != nullptr && !there) {
        setLastError(tr("%1 changed after you chose to replace it; nothing was replaced.").arg(destination));
        return false;
    }
    if (!replace || !there) {
        // Refuses to replace what is there, so nothing made at the destination meanwhile is lost.
        edi::detail::rename_directory_no_replace(stage.toStdString(), to.string());
        return true;
    }
    if (!fs::is_directory(status)) {
        setLastError(tr("%1 is not a folder; nothing was replaced.").arg(destination));
        return false;
    }
    // Whether `path` holds the approved folder (always true without an approval).
    const auto isApproved = [approved](const QString& path) {
        if (approved == nullptr) return true;
        UntitledOperation::FileIdentity folder, file;
        return project_folder_identity(path, folder, file) && folder == approved->folder && file == approved->file;
    };
    if (!isApproved(destination)) {
        setLastError(tr("%1 changed after you chose to replace it; nothing was replaced.").arg(destination));
        return false;
    }
    // The old folder goes into the swap's own holder beside it, under its journal, until the stage is in its place
    // (ADR-0137): a stop at any point leaves the old folder where the next open or save puts it back. What was moved
    // aside must be the folder the user confirmed replacing, not one put there since.
    const QString changed = tr("%1 changed after you chose to replace it; nothing was replaced.").arg(destination);
    QString added;
    try {
        edi::publish_folder(stage.toStdString(), to.string(), [&](const std::string& previous) {
            if (!isApproved(QString::fromStdString(previous))) throw edi::IoError(changed.toStdString());
            // The last look at the project's own folder, which goes with the swap: a file put or changed there while the
            // copy was made would be lost with it.
            if (!receipt.isEmpty()) added = project_->changedSincePlanned(receipt, QString::fromStdString(previous), frames);
            if (!added.isEmpty()) throw edi::IoError(added.toStdString());
        });
    } catch (const std::exception& refusal) {
        const QString why = QString::fromUtf8(refusal.what());
        if (!added.isEmpty()) setLastError(added);
        else setLastError(why == changed ? changed : tr("%1 could not be replaced: %2").arg(destination, why));
        return false;
    }
    return true;
}

QString Session::examplesNotice() const { return collection_examples_->notice(); }

bool Session::openExampleNamed(const QString& exampleId) {
    // An example's project comes from the collections (ADR-0068): once the sources are read (again, after an
    // outage), its zip is downloaded, checked and opened as any archive. The request keeps what it was made
    // with: a tutorial's aside intent, and the project it was made against, so a later request, Close, Create
    // or Open makes an older reply inert. The outcome arrives through loadFailed and exampleOpenFinished.
    // An example is a catalogue case; a collection project the catalogue does not list is not one.
    if (!ExampleListModel::bundledIds().contains(exampleId)) {
        setLastError(QStringLiteral("no example named '%1'").arg(exampleId));
        return false;
    }
    const QPointer<Session> receiver(this);
    const bool aside = aside_next_;
    const quint64 request = ++example_request_;
    // In the one order of requests that replace the project: a later Open, import or example makes this one inert,
    // and this one makes any earlier one inert, whichever is read first.
    const quint64 open = ++open_request_;
    const auto binding = replacement_generation_;
    const QPointer<ProjectViewModel> before(project_);
    opening_example_ = true;
    example_download_received_ = 0;
    example_download_total_ = -1;
    emit openingExampleChanged();
    emit openingChanged();
    if (!receiver || receiver->example_request_ != request) return true;
    emit exampleDownloadReceivedChanged();
    if (!receiver || receiver->example_request_ != request) return true;
    emit exampleDownloadTotalChanged();
    if (!receiver || receiver->example_request_ != request) return true;
    emit exampleDownloadProgressChanged();
    if (!receiver || receiver->example_request_ != request) return true;
    const auto finish = [receiver, exampleId, request](bool opened, const QString& message, const QString& file = {}) {
        if (!receiver || receiver->example_request_ != request || !receiver->opening_example_) return;
        receiver->opening_example_ = false;
        emit receiver->openingExampleChanged();
        emit receiver->openingChanged();
        if (!receiver || receiver->example_request_ != request) return;
        if (!opened && !message.isEmpty()) {
            receiver->setLastError(message);
            if (!receiver || receiver->example_request_ != request) return;
            emit receiver->loadFailed(message, file.isEmpty() ? receiver->report(nullptr) : file);
            if (!receiver || receiver->example_request_ != request) return;
        }
        emit receiver->exampleOpenFinished(exampleId, opened);
    };
    // Still this request, against the project it was made for: a newer example request owns the outcome, and a
    // project replaced in between is not replaced again.
    const auto current = [receiver, request, open, binding, before] {
        return receiver && receiver->example_request_ == request && receiver->open_request_ == open &&
               receiver->replacement_generation_ == binding && receiver->project_ == before;
    };
    collection_examples_->whenRead(exampleId, [receiver, exampleId, aside, request, before, finish, current] {
        if (!receiver || receiver->example_request_ != request) return;
        if (!current()) {
            qCInfo(lcApp, "example %s not opened: the project changed meanwhile", qPrintable(exampleId));
            finish(false, {});
            return;
        }
        if (!receiver->collection_examples_->knows(exampleId)) {
            const QString notice = receiver->collection_examples_->notice();
            finish(false, !notice.isEmpty() ? notice : tr("No online source that answered holds the example '%1'").arg(exampleId));
            return;
        }
        receiver->collection_examples_->fetchProject(exampleId, [receiver, exampleId, aside, request, finish, current](const QUrl& archive, const QString& error) {
            if (!receiver || receiver->example_request_ != request) return;
            if (!current()) {
                qCInfo(lcApp, "example %s not opened: the project changed meanwhile", qPrintable(exampleId));
                finish(false, {});
                return;
            }
            if (!error.isEmpty()) {
                qCWarning(lcApp, "example %s not fetched: %s", qPrintable(exampleId), qPrintable(error));
                finish(false, error);
                return;
            }
            if (aside && receiver->aside_) {
                finish(false, QStringLiteral("a tutorial already holds a project aside"));
                return;
            }
            // receiver was checked above; the check after openProjectAt is for that call, which can end the session.
            // cppcheck-suppress nullPointerRedundantCheck
            receiver->aside_next_ = aside;
            // The downloaded project's read is this request's own attempt: only a file it failed on goes with it.
            QString failed;
            bool opened = false;
            {
                LoadAttempt attempt(receiver);
                // cppcheck-suppress nullPointerRedundantCheck
                opened = receiver->openProjectAt(archive, exampleId);
                if (!receiver) return;
                if (!opened) failed = receiver->report(&attempt);
            }
            receiver->aside_next_ = false;
            if (opened) qCInfo(lcApp, "example opened: %s", qPrintable(exampleId));
            else qCWarning(lcApp, "example %s: %s could not be opened: %s", qPrintable(exampleId), qPrintable(archive.toLocalFile()), qPrintable(receiver->last_error_));
            finish(opened, opened ? QString()
                   : tr("The example %1, downloaded to %2, could not be opened%3")
                         .arg(exampleId, archive.toLocalFile(), receiver->last_error_.isEmpty() ? QString() : QStringLiteral(": ") + receiver->last_error_), failed);
        }, [receiver, request, current](qint64 received, qint64 total) {
            if (!receiver || receiver->example_request_ != request || !current()) return;
            receiver->example_download_received_ = std::max<qint64>(0, received);
            receiver->example_download_total_ = total;
            emit receiver->exampleDownloadReceivedChanged();
            if (!receiver || receiver->example_request_ != request) return;
            emit receiver->exampleDownloadTotalChanged();
            if (!receiver || receiver->example_request_ != request) return;
            emit receiver->exampleDownloadProgressChanged();
        }, current);
    });
    return true;
}

namespace {
// The tutorials' inputs, by their ids in the collection and the names the tutorial text gives them. A tutorial asks
// for the ones it reads, so a lesson's own file never holds up another tutorial's download.
const QList<QPair<QString, QString>> kTutorialFiles{{QStringLiteral("tutorial-lbco"), QStringLiteral("lbco.cif")},
                                                    {QStringLiteral("tutorial-hrpt"), QStringLiteral("hrpt.xye")},
                                                    {QStringLiteral("pd-xray-cwl_ceo2-round-robin-lemans"), QStringLiteral("lemans.irf")}};
// What a request without names gets: the onboarding tutorials' structure and pattern.
const QStringList kOnboardingFiles{QStringLiteral("lbco.cif"), QStringLiteral("hrpt.xye")};
}  // namespace

// Downloads the named tutorial files one after the other; `done` gets every (name, bytes) pair or the first error.
void Session::fetchTutorialFiles(const QStringList& names,
                                 const std::function<void(const QList<QPair<QString, QByteArray>>&, const QString&)>& done) {
    auto wanted = std::make_shared<QList<QPair<QString, QString>>>();
    for (const QString& name : names.isEmpty() ? kOnboardingFiles : names) {
        const auto known = std::find_if(kTutorialFiles.begin(), kTutorialFiles.end(),
                                        [&name](const auto& file) { return file.second == name; });
        if (known == kTutorialFiles.end()) {
            done({}, tr("%1 is not a tutorial file").arg(name));
            return;
        }
        wanted->append(*known);
    }
    const QPointer<Session> receiver(this);
    auto fetched = std::make_shared<QList<QPair<QString, QByteArray>>>();
    // The step holds itself weakly: only a fetch under way keeps it, so it is freed once all ended.
    auto step = std::make_shared<std::function<void(int)>>();
    const std::weak_ptr<std::function<void(int)>> itself = step;
    *step = [receiver, wanted, fetched, itself, done](int index) {
        const std::shared_ptr<std::function<void(int)>> running = itself.lock();
        if (!receiver || !running) return;
        if (index == wanted->size()) {
            done(*fetched, {});
            return;
        }
        const QString id = (*wanted)[index].first, name = (*wanted)[index].second;
        receiver->collection_examples_->whenRead(id, [receiver, fetched, running, done, index, id, name] {
            if (!receiver) return;
            receiver->collection_examples_->fetchBytes(id, [receiver, fetched, running, done, index, name](const QByteArray& bytes, const QString& error) {
                if (!receiver) return;
                if (!error.isEmpty()) {
                    done({}, tr("%1 could not be fetched: %2").arg(name, error));
                    return;
                }
                fetched->append({name, bytes});
                (*running)(index + 1);
            });
        });
    };
    (*step)(0);
}

int Session::stageTutorialFiles(bool includeInputs, const QStringList& names) {
    // Each request stages into a folder of its own, written only while it is the current request: a late reply to an
    // earlier one can neither overwrite the files a newer one staged nor answer (edi ADR-0069 operations).
    auto operation = std::make_shared<TutorialFilesOperation>();
    operation->request = ++tutorial_files_request_;
    operation->folder = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                            .filePath(QStringLiteral("easydiffraction-tutorial-%1-%2")
                                          .arg(QCoreApplication::applicationPid())
                                          .arg(operation->request));
    tutorial_staging_ = operation;
    // The reply always arrives after this returns, so the caller holds the request before any answer naming it.
    const auto finish = [this, operation](const QList<QPair<QString, QByteArray>>& fetched, const QString& failure) {
        QMetaObject::invokeMethod(
            this,
            [this, operation, files = fetched, error = failure] {
                if (tutorial_staging_ != operation) return;  // cancelled or superseded: nothing written or said
                const int request = operation->request;
                const QString& folder = operation->folder;
                if (!error.isEmpty()) {
                    tutorial_staging_.reset();
                    emit tutorialFilesFailed(request, error);
                    return;
                }
                if (!QDir().mkpath(folder)) {
                    tutorial_staging_.reset();
                    emit tutorialFilesFailed(request, tr("The folder %1 could not be made").arg(folder));
                    return;
                }
                for (const auto& [name, bytes] : files) {
                    QFile written(QDir(folder).filePath(name));
                    if (!written.open(QIODevice::WriteOnly | QIODevice::Truncate) || written.write(bytes) != bytes.size()) {
                        tutorial_staging_.reset();
                        emit tutorialFilesFailed(request, tr("%1 could not be written").arg(written.fileName()));
                        return;
                    }
                }
                tutorial_staging_.reset();
                emit tutorialFilesStaged(request, QUrl::fromLocalFile(folder));
            },
            Qt::QueuedConnection);
    };
    if (includeInputs)
        fetchTutorialFiles(names, finish);
    else
        finish({}, {});
    return operation->request;
}

namespace {
// What a tutorial file finds at the place it is to be saved. A link or a folder of its name counts as taken.
enum class SavePlace { Free, Same, Taken };
SavePlace save_place(const Session& session, const QString& path, const QByteArray& bytes) {
    if (!session.locationExists(path)) return SavePlace::Free;
    const QFileInfo there(path);
    if (!there.isFile() || there.isSymLink() || there.size() != bytes.size()) return SavePlace::Taken;
    QFile file(path);
    return file.open(QIODevice::ReadOnly) && file.readAll() == bytes ? SavePlace::Same : SavePlace::Taken;
}
}  // namespace

int Session::saveTutorialFiles(const QUrl& folder, const QStringList& names) {
    auto operation = std::make_shared<TutorialFilesOperation>();
    operation->request = ++tutorial_files_request_;
    operation->folder = folder.toLocalFile();
    tutorial_saving_ = operation;
    const bool download = edi_app::WebFiles::available();
    fetchTutorialFiles(names, [this, download, operation](const QList<QPair<QString, QByteArray>>& fetched,
                                                          const QString& failure) {
        QMetaObject::invokeMethod(
            this,
            [this, download, operation, files = fetched, error = failure] {
                if (tutorial_saving_ != operation) return;  // cancelled or superseded: nothing written or said
                tutorial_saving_.reset();
                const int request = operation->request;
                const QString& target = operation->folder;
                if (!error.isEmpty()) {
                    emit tutorialFilesFailed(request, error);
                    return;
                }
                if (!download && !QDir().mkpath(target)) {
                    emit tutorialFilesFailed(request, tr("The folder %1 could not be made").arg(target));
                    return;
                }
                // A file already there may hold the user's changes: every name is looked at before anything is written.
                const auto taken = [](const QStringList& there) {
                    return tr("Already in this folder and not replaced: %1. Choose another folder.")
                        .arg(there.join(QStringLiteral(", ")));
                };
                if (!download) {
                    QStringList there;
                    for (const auto& [name, bytes] : files)
                        if (save_place(*this, QDir(target).filePath(name), bytes) == SavePlace::Taken) there << name;
                    if (!there.isEmpty()) {
                        emit tutorialFilesFailed(request, taken(there));
                        return;
                    }
                }
                // In the browser each file is saved once its chooser has it; a declined one saves none after it and
                // the tutorial step is not done.
                struct Handed {
                    qsizetype left = 0;
                    bool over = false;
                };
                const auto handed = std::make_shared<Handed>(Handed{files.size(), false});
                const QPointer<Session> self(this);
                for (const auto& [name, bytes] : files) {
                    if (download) {
                        const QString file = name;
                        if (!edi_app::WebFiles::download(
                                bytes, name,
                                [self, handed, request, file](bool given) {
                                    if (!self || handed->over) return;
                                    if (!given) {
                                        handed->over = true;
                                        emit self->tutorialFilesFailed(request, tr("%1 was not saved").arg(file));
                                    } else if (--handed->left == 0) {
                                        emit self->tutorialFilesSaved(request);
                                    }
                                },
                                [handed] { return !handed->over; })) {
                            handed->over = true;
                            emit tutorialFilesFailed(request, tr("%1 could not be downloaded").arg(name));
                            return;
                        }
                        continue;
                    }
                    QFile written(QDir(target).filePath(name));
                    if (save_place(*this, written.fileName(), bytes) == SavePlace::Same) continue;
                    // Only ever a new file, also when another one got the name since the look above.
                    if (!written.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
                        emit tutorialFilesFailed(request, save_place(*this, written.fileName(), bytes) == SavePlace::Free
                                                              ? tr("%1 could not be written").arg(written.fileName())
                                                              : taken({name}));
                        return;
                    }
                    const bool whole = written.write(bytes) == bytes.size();
                    written.close();  // a network drive may report a failed write only here
                    if (!whole || written.error() != QFileDevice::NoError) {
                        // Left there: by now the name may be another program's file.
                        emit tutorialFilesFailed(request, tr("%1 could not be saved completely. Choose another folder and try again.").arg(name));
                        return;
                    }
                }
                if (!download || files.isEmpty()) emit tutorialFilesSaved(request);
            },
            Qt::QueuedConnection);
    });
    return operation->request;
}

void Session::cancelTutorialFiles() {
    tutorial_staging_.reset();
    tutorial_saving_.reset();
}

struct Session::ProjectCreationOutcome {
    QPointer<ProjectViewModel> owner;
    quint64 replacement = 0;
    bool has_owner = false;
    QString error;
    bool saved = false;
    QString path;
};
bool Session::createProject(const QString& name, const QString& description, const QString& location,
                            const QString& suRule, const QString& title, const QString& authors,
                            bool reportLibraries, const QString& assistantIntent, bool replace) {
    return createProjectWithOutcome(name,description,location,suRule,title,authors,reportLibraries,assistantIntent,replace).success;
}
edi_app::ProjectCreationResult Session::createProjectWithOutcome(const QString& name, const QString& description, const QString& location,
                            const QString& suRule, const QString& title, const QString& authors,
                            bool reportLibraries, const QString& assistantIntent, bool replace, quint64 untitledId,
                            const QString& webFolder) {
    const QPointer<Session> receiver(this);
    ProjectCreationOutcome outcome;
    const bool success = createProjectImpl(name, description, location, suRule, title, authors,
                                          reportLibraries, assistantIntent, &outcome, replace, untitledId, webFolder);
    if (!receiver) return {};
    const bool current = (!outcome.has_owner || outcome.owner) && project_ == outcome.owner &&
        replacement_generation_ == outcome.replacement;
    edi_app::ProjectCreationResult result;
    result.success = success; result.current = current; result.error = outcome.error; result.saved = outcome.saved;
    result.path = outcome.path; result.owner = outcome.owner.data(); result.has_owner = outcome.has_owner;
    result.replacement = QString::number(outcome.replacement);
#if EDI_APP_ASSISTANT
    assistant_->finishOrdinaryProjectCreationOutcome(assistantIntent,result);
#endif
    return result;
}
bool Session::creationOutcomeCurrent(const edi_app::ProjectCreationResult& outcome) const {
    const auto* original = outcome.owner.data();
    return (!outcome.has_owner || original) && project_ == original &&
        outcome.replacement == QString::number(replacement_generation_);
}
quint64 Session::untitledOperationId() const {
    return current_untitled_ && !current_untitled_->settled() ? current_untitled_->id() : 0;
}

quint64 Session::askingUntitledId() const {
    return current_untitled_ && current_untitled_->state() == UntitledOperation::State::Asking ? current_untitled_->id()
                                                                                                : 0;
}

bool Session::untitledSaveCurrent(quint64 id) const {
    const auto& op = current_untitled_;
    return id != 0 && op && op->id() == id && op->state() == UntitledOperation::State::Saved &&
           op->owner() != nullptr && op->owner() == project_ && op->replacement() == replacement_generation_ &&
           !untitled_;
}

quint64 Session::beginUntitled(const QString& origin, const QString& action) {
    using Origin = UntitledOperation::Origin;
    Origin which;
    if (origin == QLatin1String("manual-create")) which = Origin::ManualCreate;
    else if (origin == QLatin1String("save")) which = Origin::Save;
    else if (origin == QLatin1String("guard-save")) which = Origin::GuardSave;
    else if (origin == QLatin1String("assistant-create")) which = Origin::AssistantCreate;
    else return 0;
    return beginUntitledWith(which, {}, action);
}

quint64 Session::beginUntitledWith(UntitledOperation::Origin origin, std::function<void()> continuation,
                                   const QString& action) {
    if (!untitled_ || project_ == nullptr) return 0;
    const auto& open = current_untitled_;
    // The same request again while its dialog asks (a double click) is that request.
    if (open && !open->settled() && open->state() == UntitledOperation::State::Asking && open->origin() == origin &&
        open->action == action && open->owner() == project_ && open->replacement() == replacement_generation_)
        return open->id();
    // Ids go to QML as numbers: none past what a double holds exactly.
    if (untitled_ids_ >= (quint64{1} << 53) - 1) return 0;
    // The new operation is the current one before the old one settles, so whatever a listener of that settlement
    // starts supersedes this one in turn, and nothing is ever replaced without being settled.
    const QPointer<Session> receiver(this);
    const auto previous = std::exchange(
        current_untitled_,
        std::make_shared<UntitledOperation>(++untitled_ids_, project_, replacement_generation_, origin,
                                            std::move(continuation)));
    const auto op = current_untitled_;
    op->action = action;
    qCInfo(lcApp, "untitled operation %llu: %s", static_cast<unsigned long long>(op->id()),
           qPrintable(UntitledOperation::name(origin)));
    supersedeUntitled(previous);
    if (!receiver || op != current_untitled_ || op->settled()) return 0;
    emit untitledOperationChanged();
    return receiver && op == current_untitled_ && !op->settled() ? op->id() : 0;
}

bool Session::untitledOwns(const std::shared_ptr<UntitledOperation>& op, quint64 id) const {
    return op && op->id() == id && !op->settled() && op == current_untitled_ && !op->superseding() &&
           op->owner() != nullptr && op->owner() == project_ && op->replacement() == replacement_generation_;
}

bool Session::resumeUntitled(const std::shared_ptr<UntitledOperation>& op, quint64 id) {
    if (!op || op->id() != id || op->settled()) return false;
    if (!untitledOwns(op, id)) {
        settleUntitled(op, UntitledOperation::State::Superseded);
        return false;
    }
    return true;
}

void Session::settleUntitled(const std::shared_ptr<UntitledOperation>& op, UntitledOperation::State state) {
    if (!op || !op->settle(state)) return;
    const QPointer<Session> receiver(this);
    qCInfo(lcApp, "untitled operation %llu %s", static_cast<unsigned long long>(op->id()),
           qPrintable(UntitledOperation::name(state)));
    emit untitledSettled(op->id(), UntitledOperation::name(state));
    if (receiver && op == current_untitled_) emit untitledOperationChanged();
    if (!receiver || save_open_untitled_ != op->id()) return;
    // A Cancel, or another request in its place, is no failure to report.
    if (state != UntitledOperation::State::Refused) setLastError({});
    if (receiver) settleSave(state == UntitledOperation::State::Saved);
}

void Session::supersedeUntitled() { supersedeUntitled(current_untitled_); }

void Session::supersedeUntitled(const std::shared_ptr<UntitledOperation>& op) {
    if (!op || op->settled()) return;
    op->markSuperseding();
    // A browser write in flight loses to the revoke if the revoke commits first; else its named place stays.
    if (op->state() == UntitledOperation::State::Writing && !op->destination.stage.isEmpty())
        WebStorage::instance()->revoke(op->untitledKey, op->id(), op->destination.stage);
    settleUntitled(op, UntitledOperation::State::Superseded);
}

void Session::rejectUntitled(quint64 id) {
    const auto op = current_untitled_;
    // Only the dialog's own request, while it still asks: a dialog that closes after its Accept leaves the write alone.
    if (!op || op->id() != id || op->settled() || op->state() != UntitledOperation::State::Asking) return;
    settleUntitled(op, UntitledOperation::State::Rejected);
}

bool Session::approveUntitledReplace(quint64 id, const QString& location) {
    const auto op = current_untitled_;
    if (!resumeUntitled(op, id) || op->state() != UntitledOperation::State::Asking) return false;
    op->destination = {};
    const QFileInfo existing(location);
    const QString path = existing.absoluteFilePath();
    // A project folder, read now, as the user saw it when they confirmed: a link or anything else is not one.
    UntitledOperation::FileIdentity folder, file;
    if (location.isEmpty() || !existing.isDir() || existing.isSymLink() ||
        !QFileInfo(path + QStringLiteral("/project.edi")).isFile() || !project_folder_identity(path, folder, file))
        return false;
    op->destination.path = path;
    op->destination.replace = true;
    op->destination.folder = folder;
    op->destination.file = file;
    return true;
}

bool Session::acceptUntitled(quint64 id, const QString& name, const QString& description, const QString& location,
                             const QString& title, const QString& authors, bool replace, const QString& webFolder) {
    return acceptUntitledAt(id, {name, description, title, authors, location, webFolder}, replace, false);
}

bool Session::acceptUntitledAt(quint64 id, const UntitledOperation::Form& form, bool replace, bool zip,
                               const std::shared_ptr<const SaveAsRequest>& asked) {
    const auto op = current_untitled_;
    if (!resumeUntitled(op, id) || op->state() != UntitledOperation::State::Asking) return false;
    op->form = form;
    const QString& name = form.name;
    const QString& location = form.location;
    const QPointer<Session> receiver(this);
    const auto refuse = [this, &op, &receiver](const QString& why) {
        setLastError(why);
        if (receiver) settleUntitled(op, UntitledOperation::State::Refused);
        return false;
    };
    try {
        (void)edi::validated_project_name(name.toStdString());
    } catch (const std::exception& refusal) {
        return refuse(QString::fromUtf8(refusal.what()));
    }
    if (location.isEmpty()) {
        // On the desktop only a folder saves it: without one nothing is written, so nothing is named either.
        if (!WebFiles::available()) return refuse(tr("Choose a folder to save the project in: nothing was saved."));
        if (!WebStorage::instance()->usable()) {
            setLastError({});
            if (!receiver) return false;
            emit webStorageUnavailable();
            if (receiver) settleUntitled(op, UntitledOperation::State::Refused);
            return false;
        }
        // A stage of its own, unique across tabs, never the untitled place's key.
        op->destination.stage = QStringLiteral("stage-%1-%2")
                                    .arg(id)
                                    .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
        op->untitledKey = web_place_.key;
    } else {
        const QFileInfo existing(location);
        const QString path = existing.absoluteFilePath();
        // A Replace replaces only the folder the user confirmed for this operation, and only while it is still that
        // folder; anything else at the path is refused.
        if (replace && !zip && op->destination.replace && op->destination.path == path) {
            UntitledOperation::FileIdentity folder, file;
            if (!project_folder_identity(path, folder, file) || folder != op->destination.folder ||
                file != op->destination.file)
                return refuse(tr("%1 changed after you chose to replace it; nothing was replaced.").arg(path));
        } else {
            const QString taken = asked && asked->seen ? QString() : taken_place(path);
            if (!taken.isEmpty() && (!replace || zip || !existing.exists())) return refuse(taken);
            if (!taken.isEmpty() && (!existing.isDir() || existing.isSymLink() ||
                          !QFileInfo::exists(path + QStringLiteral("/project.edi"))))
                return refuse(tr("%1 exists and is not a project folder; nothing was replaced.").arg(path));
            if (!taken.isEmpty()) return refuse(tr("Replacing %1 was not confirmed; nothing was replaced.").arg(path));
            op->destination = {};  // fresh, and it stays fresh across the question and any replan
            op->destination.path = path;
            op->destination.zip = zip;
            op->destination.asked = asked;
        }
    }
    untitledSave(op);
    using State = UntitledOperation::State;
    return receiver && op->state() != State::Refused && op->state() != State::Rejected &&
           op->state() != State::Superseded;
}

bool Session::saveUntitledAs(const QUrl& target, bool zip, const std::shared_ptr<const SaveAsRequest>& asked) {
    if (project_ == nullptr) return false;
    if (!target.isLocalFile() || target.toLocalFile().isEmpty()) {
        setLastError(tr("A fresh project destination must be a local file or folder."));
        return false;
    }
    const QPointer<Session> receiver(this);
    const quint64 id = beginUntitled(QStringLiteral("save"), QStringLiteral("save-as"));
    if (!receiver) return false;
    const auto op = current_untitled_;
    if (id == 0 || !untitledOwns(op, id)) {
        setLastError(tr("The untitled project could not be named: nothing was saved."));
        return false;
    }
    const UntitledOperation::Form form{project_->name(), project_->description(), project_->title(),
                                       project_->authors(),
                                       QFileInfo(QDir::cleanPath(target.toLocalFile())).absoluteFilePath(), {}};
    const bool accepted = acceptUntitledAt(id, form, false, zip, asked);
    if (!receiver) return false;
    if (!op->settled()) {  // it goes on, and what waits for this Save as hears of its end
        save_continues_ = true;
        save_open_untitled_ = id;
    }
    return accepted && op->state() == UntitledOperation::State::Saved;
}

void Session::untitledSave(const std::shared_ptr<UntitledOperation>& op) {
    const quint64 id = op->id();
    const std::weak_ptr<UntitledOperation> weak = op;
    const QPointer<Session> receiver(this);
    const bool browser = !op->destination.stage.isEmpty();
    // Planned again after an edit: until this plan goes on to write, a refusal of it settles the operation.
    if (op->state() == UntitledOperation::State::Writing) op->advance(UntitledOperation::State::Replanning);
    save_continues_ = false;
    const bool asks = rowAsksFirst();
    if (!receiver || !resumeUntitled(op, id)) return;
    if (asks) return settleUntitled(op, UntitledOperation::State::Rejected);  // named again once the row is answered
    if (op->destination.asked) next_save_data_ = op->destination.asked->data;
    const auto operation = beginSave(
        true, browser || op->destination.zip,
        [receiver, weak, id](const SaveOperation& answered) {
            if (receiver) receiver->untitledWrite(weak, id, answered);
        },
        [receiver, weak, id] {
            if (!receiver) return false;
            const auto again = weak.lock();
            if (!receiver->resumeUntitled(again, id)) return false;
            receiver->untitledSave(again);
            return true;
        },
        id);
    if (!receiver) return;
    if (operation) {
        untitledWrite(weak, id, *operation);
        return;
    }
    // An answer given inside the question already took the operation on, or it gave way.
    if (op->settled() || op->state() == UntitledOperation::State::Writing) return;
    if (!resumeUntitled(op, id)) return;
    if (save_continues_) {  // it asks about the data, or waits for the last change to be calculated
        op->advance(UntitledOperation::State::Replanning);
        return;
    }
    settleUntitled(op, UntitledOperation::State::Refused);  // beginSave said why
}

void Session::untitledWrite(const std::weak_ptr<UntitledOperation>& weak, quint64 id, const SaveOperation& operation) {
    const auto op = weak.lock();
    if (!resumeUntitled(op, id)) return;
    op->advance(UntitledOperation::State::Writing);
    const QPointer<Session> receiver(this);
    const auto refuse = [&](const QString& why) {
        if (!receiver) return;
        if (!why.isEmpty()) setLastError(why);
        if (receiver) settleUntitled(op, UntitledOperation::State::Refused);
    };
    // The dialog's names go into what is written; the open project takes them only once it is saved.
    SaveOperation named = operation;
    auto copy = std::make_shared<edi::Project>(*operation.snapshot);
    try {
        edi::Edit::project_name(*copy, op->form.name.toStdString())();
    } catch (const std::exception& refusal) {
        return refuse(QString::fromUtf8(refusal.what()));
    }
    copy->metadata.description = op->form.description.toStdString();
    copy->metadata.title = op->form.title.toStdString();
    copy->metadata.authors = op->form.authors.toStdString();
    named.snapshot = copy;
    if (op->destination.stage.isEmpty()) {
        const bool saved = saveProjectAsFreshWith(named, QUrl::fromLocalFile(op->destination.path),
                                                  op->destination.zip, false, false, op, false,
                                                  op->destination.asked);
        if (!receiver || op->settled()) return;
        if (!resumeUntitled(op, id)) return;
        if (saved) return untitledSaved(op);
        // The project changed while the save notified: queueReplan marked this operation, which is planned again
        // once this unwinds.
        if (op->state() == UntitledOperation::State::Replanning) return;
        return refuse({});
    }
    if (web_writing_) return refuse(tr("The project is still being saved: save again once it is written."));
    const QString folder = folderNameFor(op->form.name);
    Staged staged;
    if (!stageCopy(named, "web", folder, staged) || !readyToWrite(named, staged)) return refuse({});
    if (!receiver) return;
    const quint64 revision = project_->revision();
    web_writing_ = true;
    qCInfo(lcApp, "project save queued");
    if (!op->form.webFolder.isEmpty()) WebStorage::newFolderIn(op->form.webFolder, folder, op->destination.stage);
    // Asked inside the publishing transaction (ADR-0100): it publishes only while this operation is open and current,
    // and while what was staged is still the project's; otherwise nothing is published and the untitled place stays.
    const auto check = [receiver, weak, id, revision]() -> WebStorage::PublishVerdict {
        const auto live = weak.lock();
        if (!receiver || !live || live->id() != id || live->settled() || live->superseding() ||
            live != receiver->current_untitled_ || live->owner() == nullptr || live->owner() != receiver->project_ ||
            live->replacement() != receiver->replacement_generation_)
            return {QStringLiteral("lost"), {}};
        if (receiver->project_->revision() != revision)
            return {QStringLiteral("rejected"),
                    tr("The project changed while it was saved: nothing was saved.\nSave again to keep the changes.")};
        if (const QString refusal = receiver->project_->prepareSave(); !refusal.isEmpty())
            return {QStringLiteral("rejected"), tr("The project was not saved: %1").arg(refusal)};
        return {QStringLiteral("go"), {}};
    };
    WebStorage::instance()->publishUntitled(
        op->untitledKey, id, op->destination.stage, folder, staged.folder, check,
        [receiver, weak, id, staged, revision, folder, held = named.hold](const WebStorageAnswer& answer) {
            const auto drop = [&staged] { QDir(staged.root).removeRecursively(); };
            if (!receiver) return drop();
            receiver->web_writing_ = false;
            const auto live = weak.lock();
            // Each step below can reenter: the session may be gone, or the operation no longer this one's.
            const auto holds = [&] { return receiver && live && !live->settled() && receiver->resumeUntitled(live, id); };
            if (!answer.ok || answer.outcome != QLatin1String("published")) {
                // Nothing was published: the untitled place and its recovery copy are as they were.
                drop();
                // A save that gave way says only that it left a folder on the disk, whatever is open by now.
                if (answer.ok && answer.outcome == QLatin1String("lost") && !answer.message.isEmpty())
                    emit receiver->webSaveFailed(answer.message, answer.details);
                if (!holds()) return;
                if (answer.ok && answer.outcome == QLatin1String("lost")) {
                    receiver->settleUntitled(live, UntitledOperation::State::Superseded);  // a revoke or a tab won
                    return;
                }
                receiver->setLastError((answer.message + u' ' + answer.details).trimmed());
                if (!holds()) return;
                emit receiver->webSaveFailed(answer.message, answer.details);
                if (holds())
                    receiver->settleUntitled(live, UntitledOperation::State::Refused);
                return;
            }
            // Published: the named place is durable now. An operation that gave way since keeps it as a saved project.
            if (!holds()) return drop();
            const QString kind = live->form.webFolder.isEmpty() ? QStringLiteral("browser") : QStringLiteral("folder");
            receiver->setWebPlace({live->destination.stage, kind, folder});
            if (!holds()) return drop();
            // Changed after the check, the project keeps its newer edits unsaved (takeWebSave says so): it is named and
            // saved where it was published, but nothing that waited for the save runs on those edits.
            const auto take = receiver->takeWebSave(staged, revision);
            if (take == WebTake::Refused) drop();
            if (take == WebTake::Lost || !holds()) return;
            const bool adopted = take == WebTake::Taken;
            if (adopted) emit receiver->webSaved(kind);
            if (holds()) receiver->untitledSaved(live, adopted);
        });
}

void Session::untitledSaved(const std::shared_ptr<UntitledOperation>& op, bool adopted) {
    // The one place that names the untitled project: the write is done, so the name, the place and the log follow.
    const QPointer<Session> receiver(this);
    const QPointer<ProjectViewModel> owner(project_);
    const auto replacement = replacement_generation_;
    // Each step can reenter: the next goes on only for the same project and this operation, still open.
    const auto current = [&] {
        return receiver && owner && project_ == owner && replacement_generation_ == replacement &&
               op == current_untitled_ && !op->settled() && !op->superseding();
    };
    if (!setUntitled(false) || !current()) return;
    closeRecovery();  // named: the recovery copy has done its work
    setLastError({});
    if (!current()) return;
    if (!op->destination.path.isEmpty()) {
        if (!announcePlace(op->destination.path, current)) return;
        if (adopted) noteLocalProjectSaved(op->destination.path);
        if (!current()) return;
    }
    qCInfo(lcApp, "project saved");
    // Saved only if the project took what was written: named, but with newer edits unsaved, the request is refused, so
    // nothing that waited for it (a quit, an open, a close, the assistant's Create) runs on those edits.
    auto continuation = op->takeContinuation();
    if (!adopted) {
        settleUntitled(op, UntitledOperation::State::Refused);
        return;
    }
    settleUntitled(op, UntitledOperation::State::Saved);
    // A listener of the settlement may have started something else: what waited runs only while this one still holds.
    if (continuation && receiver && untitledSaveCurrent(op->id()) && project_ == owner &&
        replacement_generation_ == replacement)
        continuation();
}

bool Session::nameUntitledByCreate(const QString& name, const QString& description, const QString& location,
                                   const QString& title, const QString& authors, ProjectCreationOutcome* outcome,
                                   bool replace, quint64 untitledId, const QString& webFolder) {
    const QPointer<Session> receiver(this);
    // Through the untitled operation its dialog carries (ADR-0100), and only that one: an answer for an operation
    // that gave way does nothing. A Create that came without one (a script's) opens an operation of its own, never
    // takes over one another request opened, and its call is its own Replace confirmation.
    if (outcome) { outcome->owner = project_; outcome->has_owner = true; outcome->replacement = replacement_generation_; }
    quint64 id = untitledId;
    if (id == 0) {
        id = beginUntitled(QStringLiteral("manual-create"), QStringLiteral("direct"));
        if (receiver && id != 0 && replace) approveUntitledReplace(id, QFileInfo(location).absoluteFilePath());
        if (!receiver) return false;
    }
    const bool own = id != 0 && id == untitledOperationId();
    const QPointer<ProjectViewModel> project(project_);
    const bool accepted = own && acceptUntitled(id, name, description, location, title, authors, replace, webFolder);
    if (!receiver) return false;
    const bool saved = accepted && !untitled_;
    if (outcome) { outcome->error = accepted || !own ? QString{} : last_error_; outcome->saved = saved; outcome->path = project ? project->path() : QString{}; }
    return accepted;
}

ProjectViewModel* Session::buildEmptyProject(const QString& name, const QString& description, const QString& suRule,
                                             const QString& title, const QString& authors, bool reportLibraries,
                                             ProjectCreationOutcome* outcome) {
    const QPointer<Session> receiver(this);
    ProjectViewModel* created = nullptr;
    try {
        edi::Project project = edi::empty_project(name.toStdString(), description.toStdString());
        project.metadata.title = title.toStdString();
        project.metadata.authors = authors.toStdString();
        if (suRule == QStringLiteral("iucr_19") || suRule == QStringLiteral("iucr_99")) {
            project.su_rule = suRule.toStdString();
        }
        project.report_html_offline = reportLibraries;
        created = new ProjectViewModel(std::move(project), this, colour_scheme_);
    } catch (const std::exception& refusal) {
        const auto failure = QString::fromUtf8(refusal.what());
        if (outcome) outcome->error = failure;
        if (receiver) setLastError(failure);
        return nullptr;
    }
    return created;
}

bool Session::saveCreatedAt(const QString& location, bool replace, const std::function<bool()>& current) {
    const QFileInfo existing(location);
    const bool replacing = replace && (existing.exists() || existing.isSymLink());
    bool saved = false;
    if (!replacing) saved = saveProjectAsFresh(QUrl::fromLocalFile(location),false,false,false);
    else if (!existing.isDir() || !QFileInfo::exists(existing.absoluteFilePath() + QStringLiteral("/project.edi")))
        setLastError(tr("%1 exists and is not a project folder; nothing was replaced.").arg(existing.absoluteFilePath()));
    else {
        // Nothing of the old project survives (the owner, 2026-11-04): the new one is staged whole, then swapped for the
        // old folder under the folder-swap journal (ADR-0137, publishStaged), which removes the old one only once the
        // new one is in place. A refused save never touches it, and a stop at any point puts it back.
        saved = saveProjectAsFresh(QUrl::fromLocalFile(existing.absoluteFilePath()), false, false, false, true);
        if (!saved && current())
            setLastError(tr("The project %1 could not be replaced: %2").arg(existing.fileName(), last_error_));
    }
    return saved;
}

bool Session::createProjectImpl(const QString& name, const QString& description, const QString& location,
                            const QString& suRule, const QString& title, const QString& authors,
                            bool reportLibraries, const QString& assistantIntent, ProjectCreationOutcome* outcome, bool replace,
                            quint64 untitledId, const QString& webFolder) {
    const QPointer<Session> receiver(this);
    if (outcome) { outcome->owner = project_; outcome->has_owner = project_ != nullptr; outcome->replacement = replacement_generation_; }
    if (const QString refusal = replacementRefusal(); !refusal.isEmpty()) {
        setLastError(refusal);
        if (outcome) outcome->error = refusal;
        return false;
    }
    // Create while a project is untitled names and saves that project, the work in it kept (the owner, 2026-11-19).
    const bool naming = untitled_ && project_ != nullptr && assistantIntent.isEmpty();
    // An answer for an untitled operation is that operation's only: once the project is named (or another one is
    // open) it does nothing, never an ordinary Create in its place.
    if (untitledId != 0 && !naming) return false;
    if (naming)
        return nameUntitledByCreate(name, description, location, title, authors, outcome, replace, untitledId, webFolder);
    ProjectViewModel* created = buildEmptyProject(name, description, suRule, title, authors, reportLibraries, outcome);
    if (!created) return false;
    const QPointer<ProjectViewModel> originalCreated(created);
    const bool assistantCreation = !assistantIntent.isEmpty();
#if EDI_APP_ASSISTANT
    try {
        if (assistantCreation && !assistant_->prepareOrdinaryProjectCreation(created, assistantIntent, location)) {
            if (originalCreated) originalCreated->deleteLater();
            return false;
        }
    } catch (const std::exception& refusal) {
        // Retain this original preparation's factual reason in its local outcome,
        // never a replacement Session's mutable lastError.
        if (outcome) outcome->error=QString::fromUtf8(refusal.what());
        if (originalCreated) originalCreated->deleteLater();
        return false;
    }
#endif
    if (!receiver || !originalCreated) return false;
    bool committed = false;
    quint64 committedReplacement = 0;
    const bool presented = replaceProject(created, {}, {}, assistantCreation, &committed, &committedReplacement, !assistantCreation && project_==nullptr);
    if (outcome && committed) {
        outcome->owner = originalCreated; outcome->has_owner = true; outcome->replacement = committedReplacement;
    }
#if EDI_APP_ASSISTANT
    if (receiver && assistantCreation) assistant_->finishOrdinaryProjectCreation(originalCreated, assistantIntent, committed);
#endif
    const auto current = [&] { return receiver && originalCreated && project_ == originalCreated &&
        committed && replacement_generation_ == committedReplacement; };
    if (!presented || !current()) return false;
    qCInfo(lcApp, "%s", location.isEmpty() ? "project created, unsaved" : "project created");
    if (location.isEmpty()) {
        if (!webFolder.isEmpty()) saveNewWebProject(webFolder);
        return true;
    }
    // Over a project folder already at the location, once the user chose Replace: the ordinary save writes into
    // it, so a refused write leaves the old project as it was (the owner, 2026-11-04).
    if (replace && !settleDestination(location)) return false;
    const bool saved = saveCreatedAt(location, replace, current);
    const QString error=current()?(saved?QString{}:last_error_):QStringLiteral("The original Create save owner changed");
    if (outcome) { outcome->error = error; outcome->saved = error.isEmpty(); outcome->path = originalCreated ? originalCreated->path() : QString{}; }
    if (!current()) return false;
    setLastError(error);
    if (!current() || !error.isEmpty()) return false;
    emit projectLocationChanged();
    if (!current()) return false;
    emit needsSaveAsChanged();
    if (!current()) return false;
    // The Project tab's location line reads locationText: a project the assistant creates is shown before this save,
    // so without the signal the line kept the empty location it had then.
    emit locationTextChanged();
    if (!current()) return false;
    emit projectDirectoryUsed(QFileInfo(location).absoluteFilePath());
    return true;
}

void Session::closeProject() {
    if (const QString refusal = replacementRefusal(); !refusal.isEmpty()) {
        setLastError(refusal);
        return;
    }
    const QPointer<Session> receiver(this);const QPointer<ProjectViewModel> original(project_);
    const auto binding=replacement_generation_;
#if EDI_APP_ASSISTANT
    auto pending=assistant_->prepareProjectResetInputs();
    if(!receiver || !pending || project_!=original || replacement_generation_!=binding)return;
#else
    const std::shared_ptr<SessionResetInputs> pending;
    if(!receiver || project_!=original || replacement_generation_!=binding)return;
#endif
    replaceProject(nullptr, {}, {}, false, nullptr, nullptr, false, {}, pending);
}

bool Session::openExampleAside(const QString& exampleId) {
    if (aside_) {
        setLastError(QStringLiteral("a tutorial already holds a project aside"));
        return false;  // never a second one: the first would be lost
    }
    // Started, not done: the download lands later, and the project is set aside as the example's opens
    // (exampleOpenFinished tells, hasProjectSetAside then holds).
    aside_next_ = true;
    if (const QString refusal = replacementRefusal(); !refusal.isEmpty()) {
        aside_next_ = false;
        setLastError(refusal);
        return false;
    }
    const bool started = openExample(exampleId);
    aside_next_ = false;
    return started;
}

bool Session::createProjectAside(const QString& name, const QString& description) {
    if (aside_) {
        setLastError(QStringLiteral("a tutorial already holds a project aside"));
        return false;
    }
    aside_next_ = true;
    const bool created = createProject(name, description);
    aside_next_ = false;
    return created && aside_.has_value();
}

bool Session::setProjectAside() {
    if (aside_) {
        setLastError(QStringLiteral("a tutorial already holds a project aside"));
        return false;
    }
    aside_next_ = true;
    replaceProject(nullptr, {}, {});
    aside_next_ = false;
    return aside_.has_value();
}

bool Session::restoreProjectSetAside() {
    if (!aside_) {
        return false;
    }
    if (const QString refusal = replacementRefusal(); !refusal.isEmpty()) {
        setLastError(refusal);
        return false;
    }
    SetAside aside = *std::move(aside_);
    aside_.reset();
    const QPointer<Session> receiver(this);
    const QPointer<ProjectViewModel> wanted(aside.project);
    const bool replaced = replaceProject(aside.project.data(), {}, aside.example);
    if (!receiver) return false;
    if (!replaced) {
        // Refused before it took the project: it stays set aside, as it was.
        if ((wanted || aside.empty) && project_ != wanted && !aside_) aside_ = std::move(aside);
        return false;
    }
    // Every publication below can reenter: each goes on only while the restored project is still the open one
    // (ADR-0100), so a project opened meanwhile never takes the set-aside one's places.
    const QPointer<ProjectViewModel> restored(project_);
    const auto replacement = replacement_generation_;
    // The empty workspace is restored with no project open; a project that went meanwhile is not restored.
    const bool empty = aside.empty;
    const auto current = [&] {
        return receiver && (restored || empty) && project_ == restored && replacement_generation_ == replacement;
    };
    if (!current()) return false;
    temporary_folder_ = aside.temporary_folder;
    archive_location_ = aside.archive_location;
    setOpenedArchive(aside.opened_archive);
    if (!current()) return false;
    read_only_source_ = aside.read_only_source;
    read_only_copy_ = aside.read_only_copy;
    web_copy_ = aside.web_copy;
    web_from_file_ = aside.web_from_file;
    setWebPlace(aside.web_place);
    if (!current()) return false;
    recovery_ = std::move(aside.recovery);
    if (aside.untitled && !setUntitled(true)) return false;
    if (!current()) return false;
    emit projectLocationChanged();
    if (!current()) return false;
    emit locationTextChanged();
    if (!current()) return false;
    emit needsSaveAsChanged();
    if (!current()) return false;
    emit projectSetAsideChanged();
    if (!current()) return false;
    emit projectSetAsideNameChanged();
    if (!current()) return false;
    emit projectSetAsideModifiedChanged();
    return current();
}

void Session::dropProjectSetAside() {
    if (!aside_) {
        return;
    }
    SetAside aside = *std::move(aside_);
    aside_.reset();
    // Keep working closes the earlier project without saving it: its recovery copy is deleted as any such close's is.
    if (aside.recovery) (void)retireRecovery(std::move(aside.recovery));
    // Its folders go once the project itself is gone and nothing else uses them.
    retainTemporaryRoots({aside.temporary_folder, aside.web_copy});
    if (!aside.project.isNull()) {
        connect(aside.project, &QObject::destroyed, this, [this] { releaseTemporaryRoots({}); }, Qt::QueuedConnection);
        aside.project->retire();
        aside.project->deleteLater();
    } else {
        releaseTemporaryRoots({});
    }
    emit projectSetAsideChanged();
    emit projectSetAsideNameChanged();
    emit projectSetAsideModifiedChanged();
}

QString Session::projectSetAsideName() const {
    return aside_ && !aside_->project.isNull() ? aside_->project->name() : QString();
}

bool Session::projectSetAsideModified() const {
    return aside_ && !aside_->project.isNull() && aside_->project->modified();
}

// The finished fit's values that are not physical (edi ADR-0152): one line each, replaced by the next fit's.
void Session::syncFitMessages() {
    const QString prefix = QStringLiteral("fit-result:");
    for (const QString& key : warnings_->keys(prefix)) warnings_->withdraw(key);
    if (project_ == nullptr) return;
    int n = 0;
    for (const QString& text : project_->fitMessages())
        warnings_->post(prefix + QString::number(++n), text, QStringLiteral("warning"));
}

// A Text tab's refused edit, one line per file, while the edit stands (edi ADR-0017 §7).
void Session::syncTextMessages() {
    const QString prefix = QStringLiteral("text-refusal:");
    const QMap<QString, QString> refusals = project_ != nullptr ? project_->textRefusals() : QMap<QString, QString>{};
    for (const QString& key : warnings_->keys(prefix))
        if (!refusals.contains(key.mid(prefix.size()))) warnings_->withdraw(key);
    for (auto it = refusals.cbegin(); it != refusals.cend(); ++it)
        warnings_->post(prefix + it.key(), tr("The text of %1 was not applied. %2").arg(it.key(), it.value()), QStringLiteral("error"));
}

void Session::syncCalculationMessages() {
    if (project_ != nullptr) project_->tellCalculationWarnings();
    // One message per distinct refusal: a project-wide refusal reaches every experiment's pattern alike.
    QStringList refusals;
    if (project_ != nullptr) {
        for (ExperimentViewModel* experiment : project_->experimentModels()) {
            if (lacks_measured_data(project_->project(), *experiment->experiment())) continue;  // named once, below
            if (awaits_download(*experiment->experiment())) continue;  // its chart says so
            const QString error = experiment->pattern()->calculationError();
            if (!error.isEmpty() && !refusals.contains(error)) {
                refusals.append(error);
            }
        }
    }
    const QString prefix = QStringLiteral("calculation:");
    for (const QString& key : warnings_->keys(prefix)) {
        if (!refusals.contains(key.mid(prefix.size()))) {
            warnings_->withdraw(key);
        }
    }
    const QString waiting = project_ != nullptr ? uncalculated_notice(project_->project()) : QString();
    for (const QString& refusal : refusals) {
        if (refusal == waiting && unmeasured_experiments(project_->project()).isEmpty())
            continue;  // waits for a download, as the Datasets cell and the empty chart say
        if (refusal == waiting)
            warnings_->post(prefix + refusal, refusal, QStringLiteral("warning"));
        else
            warnings_->post(prefix + refusal, tr("Calculation refused: %1").arg(refusal), QStringLiteral("error"));
    }
    const QString unmeasured = QStringLiteral("unmeasured:");
    const QString notice = project_ != nullptr ? measured_data_notice(project_->project()) : QString();
    for (const QString& key : warnings_->keys(unmeasured))
        if (key != unmeasured + notice) warnings_->withdraw(key);
    if (!notice.isEmpty()) warnings_->post(unmeasured + notice, notice, QStringLiteral("warning"));
    // A point the 2θ offset moves below 0° or above 180° takes no part in the calculation or the fit (the owner,
    // 2026-11-19): said once per experiment and count, in plain words, and withdrawn when none is left out.
    const QString domain = QStringLiteral("domain:");
    QStringList left_out;
    if (project_ != nullptr) {
        for (ExperimentViewModel* model : project_->experimentModels()) {
            const edi::ExperimentBase& experiment = *model->experiment();
            if (experiment.effective_beam_mode() != edi::BeamModeEnum::CONSTANT_WAVELENGTH || !experiment.data) continue;
            const double offset = experiment.instrument.calib_twotheta_offset
                                      ? experiment.instrument.calib_twotheta_offset->value.get()
                                      : 0.0;
            int count = 0;
            for (const double angle : experiment.data->axis())
                if (outside_two_theta(experiment, angle)) ++count;
            if (count == 0) continue;
            const QString key = domain + QString::fromStdString(experiment.name) + u':' + QString::number(count);
            left_out.append(key);
            if (!warnings_->keys(domain).contains(key)) {
                warnings_->post(key,
                                tr("%1: %n point(s) fall outside 0° to 180° once the 2θ offset of %2° is applied; they "
                                   "take no part in the calculation or the fit.", nullptr, count)
                                    .arg(QString::fromStdString(experiment.name))
                                    .arg(offset, 0, 'g', 6),
                                QStringLiteral("information"));
            }
        }
    }
    for (const QString& key : warnings_->keys(domain)) {
        if (!left_out.contains(key)) warnings_->withdraw(key);
    }
}

bool Session::projectDirectoryExists(const QString& path) const {
    // A recent project is a folder or a .zip it was saved as (edi ADR-0052). A path the system cannot check is listed
    // as missing: this runs while the recent list is built at start, where a throw would end the app.
    try {
        const QFileInfo location(path);
        const auto source = path.toStdString();
        if (!path.isEmpty() && !location.exists() && !location.isSymLink()) {
            // A save stopped between its two moves leaves the folder absent and the project in its holder beside it
            // (ADR-0137), where opening it puts it back.
            return edi::stopped_save_beside(source);
        }
        return !path.isEmpty() && (location.isDir() || edi::is_project_archive(source) ||
                                   (location.isFile() && edi::is_imported_project_path(source)));
    } catch (...) {
        return false;
    }
}

QList<SavedInstrumentTerm> Session::savedInstrumentTerms(const QString& folder) const {
    QList<SavedInstrumentTerm> out;
    try {
        edi::Project saved = edi::load_project(folder.toStdString(), edi::ProjectLoadMode::Construction, [](const std::string&) {});
        for (const auto& experiment : saved.experiments) {
            const QString name = QString::fromStdString(experiment->name);
            for (const edi::InstrumentTerm& term : edi::instrument_terms(*experiment)) {
                out.append({name, QString::fromStdString(term.tag), term.value});
            }
        }
    } catch (const std::exception&) {
        return {};
    }
    return out;
}

QUrl Session::projectDirectoryUrl(const QString& path) const {
    return path.isEmpty() ? QUrl() : QUrl::fromLocalFile(path);
}

void Session::clearError() { setLastError({}); }

QUrl Session::suggestedSaveTarget(bool zip) const {
    if (project_ == nullptr) {
        return {};
    }
    // A place of the user's own: the .zip the project saves to, or its folder; never a temporary copy.
    QString place = archive_location_;
    if (place.isEmpty() && opened_example_.isEmpty() && !read_only_copy_ && temporary_folder_.isEmpty()) {
        place = project_->path();
    }
    if (place.isEmpty() && read_only_copy_) {
        place = read_only_source_;
    }
    // The chooser starts where the project is (the folder holding its .zip, or its folder) and suggests the project's
    // name, as it reads now (edi ADR-0052).
    const QFileInfo info(place);
    // An archive is the .zip the project saves to, or a file; a project folder may itself end in .zip.
    const bool archive = !place.isEmpty() && (place == archive_location_ || info.isFile());
    const QString folder = place.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
                           : archive       ? info.absolutePath()
                                           : info.absoluteFilePath();
    const QString name = folderNameFor(project_->name());
    return QUrl::fromLocalFile(QDir(folder).filePath(zip ? name + QStringLiteral(".zip") : name));
}

bool Session::open(const QString& directory,const QString& example,const std::function<bool()>& afterOpen,
                   const std::function<bool(const QString&)>& beforeAdoption) {
    const PendingOpenSource pending(*this,directory);
    const QPointer<Session> receiver(this);const QPointer<ProjectViewModel> before(project_);
    const auto binding=replacement_generation_;const auto pathBinding=path_generation_;
    const auto preparing=[&]{return receiver && project_==before && replacement_generation_==binding && pathBinding!=UINT64_MAX && path_generation_==pathBinding;};
    QStringList warnings;
    QStringList sources;  // each loader warning's project file, so a later Text-tab edit of that file can settle it
    QPointer<ProjectViewModel> opened;
    auto adopted=std::make_shared<bool>(false);
    try {
        edi::EngineWarningReading reading;  // what the engine warns of here is about this project alone
        edi::Project project = edi::load_project(directory.toStdString(), edi::ProjectLoadMode::Construction,
                                                 edi::SourcedWarningSink([&warnings, &sources](const std::string& file, const std::string& message) {
            warnings.append(QString::fromStdString(message));
            sources.append(QString::fromStdString(file));
        }));
        // A project loads with any value it holds; the warnings that hold for them post once, the loader's own range
        // warnings included (the owner, 2026-10-23).
        for (const std::string& warning : edi::standing_warnings(project, false)) {
            warnings.append(QString::fromStdString(warning));
        }
        for (const std::string& warning : reading.take()) {
            warnings.append(QString::fromStdString(warning));
        }
        if (beforeAdoption) {
            const bool archive = edi::is_project_archive(directory.toStdString());
            const auto folder = archive ? QString::fromStdString(project.scan_data_root) : directory;
            if (!preparing() || !beforeAdoption(folder) || !preparing()) {
                if (archive && !folder.isEmpty()) remove_archive_directory_quietly(folder);
                return false;
            }
        }
        opened = new ProjectViewModel(std::move(project), this, colour_scheme_);
        // A project whose relations do not hold opens; its calculation says why. Noted here so a later edit
        // announces the problem only when it changes.
        opened->noteOpenedRelations();
    } catch (const std::exception& refusal) {
        if(preparing()){if(auto* attempt=LoadAttempt::current(this))attempt->keep(); setLastError(QString::fromUtf8(refusal.what()));} // Never overwrite a successor's error.
        return false;
    }
    if(!preparing()) {
        if(receiver && opened && project_!=opened)opened->deleteLater();
        return false;
    }
    const auto cleanup=qScopeGuard([&] {
        if(!*adopted && receiver && opened && project_!=opened && !assistantRetainsProject(opened))opened->deleteLater();
    });
    retainTemporaryRoots({QString::fromStdString(opened->project().scan_data_root)});
    connect(opened,&QObject::destroyed,this,[this]{releaseTemporaryRoots({});},Qt::QueuedConnection);
    const auto commit=[receiver,before,binding,pathBinding,opened,warnings,sources,example,source=directory,afterOpen,adopted] {
        if(!receiver || !opened || receiver->project_!=before || receiver->replacement_generation_!=binding ||
            pathBinding==UINT64_MAX || receiver->path_generation_!=pathBinding)return false;
        const PendingOpenSource opening(*receiver,source);
        if(!receiver->replaceProject(opened,warnings,example,false,adopted.get(),nullptr,false,source,{},sources))return false;
        return !afterOpen || afterOpen();
    };
    if(!assistantPrepareRestore(opened,directory,commit))return false;
    return commit();
}

namespace {
// Refuses a copy target that exists already, or that is the source folder or lies in it.
void require_separate_copy_target(const QString& source,const QString& target) {
    if(QFileInfo::exists(target))throw std::runtime_error("The independent temporary copy target already exists");
    std::error_code pathError;
    auto cursor=std::filesystem::weakly_canonical(QFileInfo(target).filesystemFilePath(),pathError);
    if(pathError)throw std::runtime_error("The temporary copy target cannot be resolved independently");
    const auto original=QFileInfo(source).filesystemFilePath();
    for(;;) {
        if(std::filesystem::exists(cursor,pathError) && std::filesystem::equivalent(cursor,original,pathError))
            throw std::runtime_error("The temporary copy target must be outside its source folder");
        if(pathError)throw std::runtime_error("The temporary copy target independence cannot be proved");
        const auto parent=cursor.parent_path();if(parent.empty() || parent==cursor)break;cursor=parent;
    }
}

// The scan data directory, which a copy links to rather than copies; empty when everything is copied.
QString linked_scan_directory(const edi::Project& project) {
    QString data;
    if (project.sequential_fit.declared()) {
        try {
            data = QString::fromStdString(edi::scan_datasets(project).directory);
        } catch (const std::exception&) {
            data.clear();  // no scan directory resolves: everything is copied
            edi::take_failed_file();  // not this open's failure
        }
    }
    return data;
}
}  // namespace

QPointer<ProjectViewModel> Session::loadCopy(const QString& source,const QString& target,bool recovery,QStringList& warnings,QStringList& sources) {
    edi::EngineWarningReading reading;  // what the engine warns of here is about this project alone
    const edi::SourcedWarningSink told([&warnings, &sources](const std::string& file, const std::string& message) {
        warnings.append(QString::fromStdString(message));
        sources.append(QString::fromStdString(file));
    });
    edi::Project project = recovery ? edi::load_kept_copy(source.toStdString(), told)
                                    : edi::load_project(source.toStdString(), edi::ProjectLoadMode::Construction, told);
    const QString data = linked_scan_directory(project);
    require_separate_copy_target(source,target);
    if (!copyTree(source, target, data)) {
        throw std::runtime_error("cannot make a temporary copy of " + source.toStdString());
    }
    // Data linked by a relative path outside the folder is still found from the copy, its scan's results included.
    edi::adopt_save_location(project, target.toStdString());
    edi::relink_project_folder(target.toStdString(), source.toStdString());
    for (const std::string& warning : edi::standing_warnings(project, false)) {
        warnings.append(QString::fromStdString(warning));
    }
    for (const std::string& warning : reading.take()) {
        warnings.append(QString::fromStdString(warning));
    }
    const QPointer<ProjectViewModel> opened(new ProjectViewModel(std::move(project), this, colour_scheme_));
    if (recovery) {
        // A recovery copy is untitled, modified, has no history and owns its entry before anything hears of it.
        opened->forgetHistory();
        opened->markUnsaved();
    }
    // A project whose relations do not hold opens; its calculation says why. Noted here so a later edit
    // announces the problem only when it changes.
    opened->noteOpenedRelations();
    return opened;
}

bool Session::openCopy(const QString& source,const QString& target,const QString& example,const std::function<bool()>& afterOpen,const std::shared_ptr<RecoveryEntry>& recovery) {
    const PendingOpenSource pending(*this,source);
    const QPointer<Session> receiver(this);const QPointer<ProjectViewModel> before(project_);
    const auto binding=replacement_generation_;const auto pathBinding=path_generation_;
    const auto preparing=[&]{return receiver && project_==before && replacement_generation_==binding && pathBinding!=UINT64_MAX && path_generation_==pathBinding;};
    QStringList warnings;
    QStringList sources;  // each loader warning's project file, so a later Text-tab edit of that file can settle it
    QPointer<ProjectViewModel> opened;
    auto adopted=std::make_shared<bool>(false);
    try {
        opened = loadCopy(source, target, recovery != nullptr, warnings, sources);
    } catch (const std::exception& refusal) {
        if(preparing()){if(auto* attempt=LoadAttempt::current(this))attempt->keep(); setLastError(QString::fromUtf8(refusal.what()));} // Never overwrite a successor's error.
        return false;
    }
    if(!preparing()) {
        if(receiver && opened && project_!=opened)opened->deleteLater();
        return false;
    }
    const auto cleanup=qScopeGuard([&] {
        if(!*adopted && receiver && opened && project_!=opened && !assistantRetainsProject(opened))opened->deleteLater();
    });
    retainTemporaryRoots({QString::fromStdString(opened->project().scan_data_root)});
    connect(opened,&QObject::destroyed,this,[this]{releaseTemporaryRoots({});},Qt::QueuedConnection);
    const auto commit=[receiver,before,binding,pathBinding,opened,warnings,sources,example,source=source,afterOpen,adopted,recovery] {
        if(!receiver || !opened || receiver->project_!=before || receiver->replacement_generation_!=binding ||
            pathBinding==UINT64_MAX || receiver->path_generation_!=pathBinding)return false;
        const PendingOpenSource opening(*receiver,source);
        // A recovery copy's entry is claimed for this replacement only, and becomes the project's as it is published.
        if(recovery)receiver->opening_recovery_={opened,recovery};
        const auto unclaim=qScopeGuard([receiver]{if(receiver)receiver->opening_recovery_={};});
        if(!receiver->replaceProject(opened,warnings,example,false,adopted.get(),nullptr,false,source,{},sources))return false;
        return !afterOpen || afterOpen();
    };
    if(!assistantPrepareRestore(opened,source,commit))return false;
    return commit();
}

void Session::setColourScheme(const QString& scheme) {
    if (scheme != colour_scheme_) {
        colour_scheme_ = scheme;
        emit colourSchemeChanged();
    }
}

void Session::setOpenedArchive(const QString& name) {
    const QPointer<Session> receiver(this);const QPointer<ProjectViewModel> target(project_);  // NOLINT(clang-analyzer-core.NullDereference): this is live here.
    const auto binding=replacement_generation_;const auto pathBinding=path_generation_;
    if (name != opened_archive_) {
        opened_archive_ = name;
        emit openedArchiveChanged();
        if(!receiver || project_!=target || replacement_generation_!=binding || pathBinding==UINT64_MAX || path_generation_!=pathBinding)return;
        emit locationTextChanged();
    }
}

void Session::connectOpenProject() {
    if (project_ != nullptr) {
        // Collection-linked data is fetched through the collections the app reads (edi ADR-0069); data linked to a web
        // address from that address (ADR-0130). The project checks the bytes against the link's digest.
        project_->setCollectionFetcher([this, examples = QPointer<CollectionExamples>(collection_examples_)](
                                           const QString& id, const QString& member, std::uint64_t limit,
                                           const std::function<void(const QByteArray&, const QString&)>& done) {
            if (id.startsWith(QLatin1String("https://")) || id.startsWith(QLatin1String("http://"))) {
                edi_app::fetch_url(this, link_network_, QUrl(id), limit,
                                   [done](const QByteArray& bytes, const QString& error, bool) { done(bytes, error); });
                return;
            }
            if (examples.isNull()) {
                done({}, tr("The data collections are not available"));
                return;
            }
            examples->whenRead(id, [examples, id, member, limit, done] {
                if (examples.isNull()) return done({}, tr("The data collections are not available"));
                if (!examples->knows(id)) return done({}, tr("No data collection holds %1").arg(id));
                // The experiment's own file by its name, within what its link records.
                examples->fetchBytes(id, done, {}, CollectionExamples::Wanted{member, limit});
            });
        });
        // Where a collection file is read by range from (ADR-0130): its web address, or none for a folder source.
        project_->setCollectionAddresser([examples = QPointer<CollectionExamples>(collection_examples_)](
                                             const QString& id, const QString& member,
                                             const std::function<void(const QString&, const QString&)>& done) {
            if (examples.isNull()) return done({}, tr("The data collections are not available"));
            examples->whenRead(id, [examples, id, member, done] {
                if (examples.isNull()) return done({}, tr("The data collections are not available"));
                if (!examples->knows(id)) return done({}, tr("No data collection holds %1").arg(id));
                examples->addressOf(id, member, done);
            });
        });
        // A linked scan's files come from the same collections (ADR-0130).
        project_->setScanFilesFetcher([examples = QPointer<CollectionExamples>(collection_examples_)](
                                          const QString& id,
                                          const std::function<void(std::shared_ptr<const ScanFiles>, const QString&)>& done) {
            if (examples.isNull()) return done({}, tr("The data collections are not available"));
            // A folder linked by its web address is listed from there; a collection entry from the collections.
            if (id.startsWith(QStringLiteral("https://")) || id.startsWith(QStringLiteral("http://")))
                return examples->fetchWebFiles(id, done);
            examples->whenRead(id, [examples, id, done] {
                if (examples.isNull()) return done({}, tr("The data collections are not available"));
                if (!examples->knows(id)) return done({}, tr("No data collection holds %1").arg(id));
                examples->fetchFiles(id, done);
            });
        });
        // Read on demand: the list first, each file when it is needed (the owner, 2026-12-09).
        project_->setScanListFetcher([examples = QPointer<CollectionExamples>(collection_examples_)](
                                         const QString& id,
                                         const std::function<void(std::shared_ptr<const ScanFiles>, const QString&)>& done) {
            if (examples.isNull()) return done({}, tr("The data collections are not available"));
            // A folder at a web address lists only by reading it: its files come with the list.
            if (id.startsWith(QStringLiteral("https://")) || id.startsWith(QStringLiteral("http://")))
                return examples->fetchWebFiles(id, done);
            examples->whenRead(id, [examples, id, done] {
                if (examples.isNull()) return done({}, tr("The data collections are not available"));
                if (!examples->knows(id)) return done({}, tr("No data collection holds %1").arg(id));
                examples->listFiles(id, done);
            });
        });
        project_->setScanMemberFetcher([examples = QPointer<CollectionExamples>(collection_examples_)](
                                           const QString& id, const QString& name, const QString& sha256,
                                           const std::function<void(const QByteArray&, const QString&, bool)>& done) {
            if (examples.isNull()) return done({}, tr("The data collections are not available"), false);
            examples->fetchMember(id, name, sha256, done);
        });
        // A linked scan opens with its list and its template file, the rest downloaded as it is needed.
        project_->prepareLinkedScan();
        connect(project_, &ProjectViewModel::projectEdited, this, [this] {
            auto* source=qobject_cast<ProjectViewModel*>(sender());
            if(source!=project_ || assistantSaveNotified(source))return;
            retireAssistantIntent();
        });
        connect(project_, &ProjectViewModel::refused, this, &Session::setLastError);
        connect(project_, &ProjectViewModel::assistantRefused, this, [this](const QString& text) {
            warnings_->post(QStringLiteral("refusal:%1").arg(++project_messages_), text, QStringLiteral("error"));
            setLastError(text);
        });
        connect(project_, &ProjectViewModel::rowsLeftOut, this, [this] {
            // Unread again each time, also when it was read before.
            warnings_->withdraw(QStringLiteral("entries.leftOut"));
            warnings_->post(QStringLiteral("entries.leftOut"), tr("A waiting table row was left out: you can look at it in its table"), QStringLiteral("warning"));
        });
        connect(project_, &ProjectViewModel::recalculated, this, &Session::syncCalculationMessages);
        connect(project_, &ProjectViewModel::fitChecked, this, &Session::syncFitMessages);
        connect(project_, &ProjectViewModel::textRefusalsChanged, this, &Session::syncTextMessages);
        // A load's account: each one listed as its own message.
        connect(project_, &ProjectViewModel::message, this, [this](const QString& text) {
            warnings_->post(QStringLiteral("project:%1").arg(++project_messages_), text, QStringLiteral("warning"));
        });
        connect(project_, &ProjectViewModel::messageEnded, warnings_, &WarningListModel::withdrawText);
        connect(project_, &ProjectViewModel::information, this, [this](const QString& text) {
            warnings_->post(QStringLiteral("project:%1").arg(++project_messages_), text, QStringLiteral("information"));
        });
        // The file warnings of a Text-tab state the project took (an accepted apply, or its undo). The edited file was
        // read again, so its earlier warnings, from the open or an apply, give way to what this read reported. Another
        // file's warnings are listed once (not again when the open listed them) and leave when an apply no longer
        // reports them; another file's warnings from the open stay until that file is edited.
        connect(project_, &ProjectViewModel::fileWarnings, this,
                [this](const QString& edited, const QStringList& files, const QStringList& texts) {
                    const QString load = QStringLiteral("load-file:");
                    const QString prefix = QStringLiteral("text-apply:");
                    for (const QString& key : warnings_->keys(WarningListModel::fileKey(load, edited, {})))
                        warnings_->withdraw(key);
                    QStringList reported;
                    for (qsizetype i = 0; i < files.size() && i < texts.size(); ++i) {
                        const QString key = WarningListModel::fileKey(prefix, files[i], texts[i]);
                        reported.append(key);
                        if (!warnings_->lists(key) && !warnings_->lists(WarningListModel::fileKey(load, files[i], texts[i]))) {
                            warnings_->post(key, texts[i], QStringLiteral("warning"));
                        }
                    }
                    for (const QString& key : warnings_->keys(prefix)) {
                        if (!reported.contains(key)) warnings_->withdraw(key);
                    }
                });
    }
}

bool Session::replaceProject(ProjectViewModel* project, const QStringList& warnings, const QString& example, [[maybe_unused]] bool nativePrepared, bool* committed, quint64* committedReplacement, [[maybe_unused]] bool ordinaryEmptyCreate, const QString& openedFrom, [[maybe_unused]] const std::shared_ptr<SessionResetInputs>& resetInputs, const QStringList& warningSources) {
    // A save holding the open project finishes first (edi ADR-0069): nothing replaces or closes it meanwhile.
    if (const QString refusal = replacementRefusal(); !refusal.isEmpty()) {
        setLastError(refusal);
        return false;
    }
    // What Create experiment's dialog collected is for this project alone, one set aside included.
    if (project_ != nullptr) {
        const QPointer<Session> open(this);
        const QPointer<ProjectViewModel> leaving(project_);
        project_->forgetNewExperiment();
        if (!open) return false;
        if (!leaving || project_ != leaving) {
            aside_next_ = false;
            return false;
        }
    }
    // Before anything of the replacement shows (a new name included): what belongs to the open project's page closes
    // now, in the same frame, not once the new project is published.
    emit projectReplacing();
    const QPointer<Session> receiver(this); const QPointer<ProjectViewModel> target(project);
    const bool hasTarget=project!=nullptr;
    const QPointer<ProjectViewModel> previous(project_);
    const QString previous_example=opened_example_;
    const bool previous_idle=!previous || (previous->publication_depth_==0 && !previous->editing_);
    const auto retire_previous=qScopeGuard([receiver,previous] {
        if(receiver && previous && receiver->project_!=previous && previous->retired_ && previous->publication_depth_==0 && !previous->editing_)previous->deleteLater();
    });
    // Keep both original cleanup obligations before any publication can reenter.
    retainTemporaryRoots({temporary_folder_,web_copy_});
    if(replacement_generation_==UINT64_MAX)throw std::length_error("Session replacement identity is exhausted");
    const auto replacement=++replacement_generation_;
    const auto pathBinding=path_generation_;
    auto current=[&]{return receiver && replacement_generation_==replacement && pathBinding!=UINT64_MAX && path_generation_==pathBinding && (!hasTarget || target);};
    // The untitled project's naming gives way to whatever replaces it (ADR-0100), once this replacement holds its
    // generation: a replacement or an untitled request a listener of that settlement starts wins, and this one stops.
    supersedeUntitled(); if(!current() || (current_untitled_ && !current_untitled_->settled()))return false;
    retireAssistantIntent(); if(!current())return false;
    // A tutorial's project sets the open one aside instead of closing it (edi ADR-0064): kept alive and connected to
    // nothing here, with its own temporary folders, until it is restored or dropped.
    std::optional<SetAside> keep;
    if (std::exchange(aside_next_, false)) {
        keep = SetAside{project_,         opened_example_,  temporary_folder_, archive_location_,
                        opened_archive_,  read_only_source_, read_only_copy_,  web_copy_,
                        web_place_,       web_from_file_,   project_ == nullptr, false, nullptr};
    }
    // Nobody could answer a row's question of a project out of sight: it counts as cancelled.
    if (keep && project_ != nullptr) project_->cancelQuestions();
    if (!current()) return false;
    keep_timer_->stop();
    // The untitled project's recovery copy goes with it, now that it is certainly replaced; a tutorial keeps it with
    // the project it sets aside.
    recovery_timer_->stop();
    if (keep) {
        keep->untitled = untitled_;
        keep->recovery = std::exchange(recovery_, nullptr);
    } else {
        closeRecovery();
    }
    const std::shared_ptr<RecoveryEntry> recovered =
        project != nullptr && opening_recovery_.model == project ? opening_recovery_.entry : nullptr;
    const bool recovering = recovered != nullptr;
    recovery_discarded_ = false;
    // A web open still being read no longer replaces anything, and a save's question about the data is no longer
    // asked: its answer finds no question and changes nothing.
    ++open_request_;
    save_question_.reset();
    overwrite_question_.reset();
    // Nor does a save that waits go on for the project that comes: what waits for it is told once this unwinds.
    if (save_open_)
        QMetaObject::invokeMethod(this, [this] { setLastError({}); settleSave(false); }, Qt::QueuedConnection);
    const QString previous_web_copy = std::exchange(web_copy_, QString());
    // In the web app a project starts in the browser's own storage; an open from the disk or from a stored place
    // names its place once it is open.
    web_place_ = {};
    // A project replacing the untitled one is its own, unless it is a recovery copy; startUntitledProject marks a new
    // one.
    if(!setUntitled(recovering) || !current())return false;
    web_from_file_ = false;web_source_path_.clear();
    if (project != nullptr && WebFiles::available()) {
        web_place_ = {newWebKey(), QStringLiteral("browser"), folderNameFor(project->name())};
        connect(project, &ProjectViewModel::edited, keep_timer_, qOverload<>(&QTimer::start));
    }
    if (project != nullptr && !WebFiles::available()) {
        connect(project, &ProjectViewModel::edited, this, [this] {
            recovery_discarded_ = false;
            if (untitled_) recovery_timer_->start();
        });
    }
    read_only_copy_ = false;
    read_only_source_.clear();
    archive_location_.clear();
    setOpenedArchive({});
    if(!current())return false;
    // Every piece of the session's state — the project, its load warnings, the example it came from,
    // the cleared error — is in place before any consumer is told, so a handler of one signal reads
    // the new state of the others; then each property signals only if it changed.
    if(previous) {
        disconnect(previous,nullptr,this,nullptr);
        if(!keep) {
            connect(previous,&QObject::destroyed,this,[this]{releaseTemporaryRoots({});},Qt::QueuedConnection);
            previous->retire();
        }
    }
    if(!current())return false;
    // The engine this session belongs to (configure_engine). Its unfinished pages go also when a handler has started
    // another replacement; this one goes on only if it is still the current one after that.
    const QPointer<QObject> engine(parent());
    emit projectAboutToChange();
    leave_unfinished_pages(engine);
    if(!current())return false;
#if EDI_APP_ASSISTANT
    // The open project is retired by now, so there is no way back to it. No Stop comes in between: from its retirement
    // to here nothing returns to the event loop, which would deliver the press.
    if(nativePrepared && !assistant_->commitNativeProject(target))return false;
#endif
    if(target)connect(target,&ProjectViewModel::pathChanged,this,[this,target] {
        if(target && project_==target && path_generation_!=UINT64_MAX)++path_generation_;
    });
    // Before anything can read the next project: work queued for the replaced one sees a new generation.
    ++project_generation_;
    project_ = target;
    edi::start_engine_warnings(target ? target->project().message_scope : edi::next_message_scope());
    if (recovered) {
        recovery_ = recovered;
        recovery_offers_.erase(std::remove(recovery_offers_.begin(), recovery_offers_.end(), recovered),
                               recovery_offers_.end());
    }
    if(committed)*committed=true;
    if(committedReplacement)*committedReplacement=replacement;
#if EDI_APP_ASSISTANT
    if(!nativePrepared && !assistant_->attachProject(target,false,ordinaryEmptyCreate && previous==nullptr,resetInputs))return false;
#endif
    if(!current() || project_!=target)return false;
    opened_example_ = example;
    if (example.isEmpty() && opening_example_) {
        opening_example_ = false;
        emit openingExampleChanged();
        emit openingChanged();
        if (!current() || project_ != target) return false;
    }
    warnings_->setMessages(warnings, warningSources);
    if(!current() || project_!=target)return false;
    connectOpenProject();
    syncCalculationMessages();  // the new project calculated before it was connected
    syncFitMessages();  // the last project's fit messages leave with it
    syncTextMessages();
    if(!current() || project_!=target)return false;
    if (project_ != nullptr) project_->noteOpenedBackgrounds();
    if(!current() || project_!=target)return false;
    setLastError({});
    if(!current() || project_!=target)return false;
    if ((previous != nullptr) != (project_ != nullptr)) {
        emit hasProjectChanged();
    }
    if (previous_example != opened_example_) {
        emit openedExampleChanged();
    }
    emit projectChanged();
    if(!current() || project_!=target)return false;
    emit projectLocationChanged();
    if(!current() || project_!=target)return false;
    emit locationTextChanged();
    if(!current() || project_!=target)return false;
    emit needsSaveAsChanged();
    if(!current() || project_!=target)return false;
    // The replaced project's temporary folder goes with it, once it is gone.
    const QString previous_folder = std::exchange(temporary_folder_, QString());
    if (keep) {
        aside_ = std::move(keep);
        emit projectSetAsideChanged();
        emit projectSetAsideNameChanged();
        emit projectSetAsideModifiedChanged();
    } else if (previous != nullptr && previous_idle) {
        previous->deleteLater();
        // Release this retired model graph now; unrelated deferred objects may still be inside
        // their own callbacks and must wait for their event-loop turn (ADR-0052).
        QCoreApplication::sendPostedEvents(previous.data(), QEvent::DeferredDelete);
    }
    if(!current() || project_!=target)return false;
    releaseTemporaryRoots({previous_folder,previous_web_copy},openedFrom);
    return current() && project_==target;
}

// ---- The web app's places (edi ADR-0052 §9) ---------------------------------------------------------

void Session::setWebPlace(const WebPlace& place) {
    const QPointer<Session> receiver(this);const QPointer<ProjectViewModel> target(project_);  // NOLINT(clang-analyzer-core.NullDereference): this is live here.
    const auto binding=replacement_generation_;const auto pathBinding=path_generation_;
    web_place_ = place;
    if(!setUntitled(place.kind == QStringLiteral("untitled")) || project_!=target || replacement_generation_!=binding)return;
    emit locationTextChanged();
    if(!receiver || project_!=target || replacement_generation_!=binding || pathBinding==UINT64_MAX || path_generation_!=pathBinding)return;
    emit projectLocationChanged();
}

bool Session::openWebCopy(const QString& path, const WebPlace& place,
                          const std::function<bool(const QString&)>& beforeAdoption) {
    const PendingOpenSource pending(*this,path);
    const QPointer<Session> receiver(this);const QPointer<ProjectViewModel> before(project_);
    const auto initial=replacement_generation_;const auto initialPath=path_generation_;
    const auto preparing=[&]{return receiver && project_==before && replacement_generation_==initial && initialPath!=UINT64_MAX && path_generation_==initialPath;};
    const QFileInfo given(path);
    if (given.isFile() && edi::is_project_archive(path.toStdString())) {
        if (!open(path, {}, {}, beforeAdoption))return false;
        const QPointer<ProjectViewModel> target(project_);const auto binding=replacement_generation_;auto pathBinding=path_generation_;
        const auto current=[&]{return receiver && target && project_==target && replacement_generation_==binding && pathBinding!=UINT64_MAX && path_generation_==pathBinding;};
        const QString unpacked=QString::fromStdString(target->project().scan_data_root);
        if(pathBinding==UINT64_MAX)return false;
        ++pathBinding; // This Open's actual workIn owns one path notification.
        target->workIn(unpacked);
        if(!current())return false;
        temporary_folder_=unpacked;
        setWebPlace({place.key.isEmpty()?newWebKey():place.key,place.kind,place.name});
        return current();
    }
    QString error;
    const QString folder=WebFiles::projectIn(path,error);
    if(!preparing())return false;
    if(folder.isEmpty()) {
        setLastError(QStringLiteral("cannot open %1: %2").arg(given.fileName(),error));
        return false;
    }
    if(!open(folder,{}, {}, beforeAdoption))return false;
    const QPointer<ProjectViewModel> target(project_);const auto binding=replacement_generation_;const auto pathBinding=path_generation_;
    setWebPlace({place.key.isEmpty()?newWebKey():place.key,place.kind,place.name});
    return receiver && target && project_==target && replacement_generation_==binding && pathBinding!=UINT64_MAX && path_generation_==pathBinding;
}

void Session::openWebProject(const QString& kind, const QJSValue& tutorialOwnsChooser) {
    const QPointer<Session> receiver(this);const QPointer<ProjectViewModel> before(project_);
    const auto binding=replacement_generation_;
    const auto current=[&]{return receiver && project_==before && replacement_generation_==binding;};
    QString root;
    try {
        root = QString::fromStdString(edi::fresh_archive_directory("web"));
    } catch (const std::exception& refusal) {
        if(!current())return;
        setLastError(QString::fromUtf8(refusal.what()));
        if(current())emit loadFailed(last_error_, report(nullptr));
        return;
    }
    WebStorage::instance()->pickOpen(kind, root, webOpenAnswer(root, true, false, tutorialOwnsChooser));
}

void Session::pickWebProject(const QString& kind, const QJSValue& picked) {
    QString root;
    try {
        root = QString::fromStdString(edi::fresh_archive_directory("web"));
    } catch (const std::exception& refusal) {
        setLastError(QString::fromUtf8(refusal.what()));
        emit loadFailed(last_error_, report(nullptr));
        return;
    }
    if (picked_web_) dropPickedWebProject(picked_web_->pick);
    const int pick = ++web_picks_;
    // This Open is the newest from now on: one still being read gives way to it, and it to any that comes after.
    const PickedWebProject owned{pick, root, {}, ++open_request_, project_};
    const QPointer<Session> receiver(this);
    WebStorage::instance()->pickOpen(kind, root, [this, receiver, owned, picked](const WebStorageAnswer& answer) {
        if (!receiver) return;
        if (owned.pick != web_picks_ || !pickStands(owned)) return dropStaging(owned.root);
        // A cancel or a refusal goes the way of any Open's.
        if (!answer.ok) return webOpenAnswer(owned.root, true, false, {})(answer);
        picked_web_ = owned;
        picked_web_->answer = answer;
        if (picked.isCallable()) (void)picked.call({QJSValue(owned.pick)});
    });
}

bool Session::pickStands(const PickedWebProject& picked) const {
    return picked.request == open_request_ && picked.owner == project_;
}

void Session::dropStaging(const QString& root) {
    if (web_copy_ != root) QDir(root).removeRecursively();
    releaseTemporaryRoots({root});
}

void Session::openPickedWebProject(int pick) {
    if (!picked_web_ || picked_web_->pick != pick) return;
    const PickedWebProject held = std::move(*picked_web_);
    picked_web_.reset();
    if (!pickStands(held)) return dropStaging(held.root);
    webOpenAnswer(held.root, true, false, {})(held.answer);
}

void Session::dropPickedWebProject(int pick) {
    if (!picked_web_ || picked_web_->pick != pick) return;
    const QString root = picked_web_->root;
    picked_web_.reset();
    dropStaging(root);
}

std::function<bool(const WebStorageAnswer&)> Session::openRequest(const QString& root) {
    // A stale/duplicate answer does nothing here: webOpenAnswer frees its root unless a project works in it.
    const QPointer<Session> receiver(this);
    const quint64 request=++open_request_;
    const QPointer<ProjectViewModel> before=project_;
    const quint64 revision=project_!=nullptr?project_->revision():0;
    return [this,receiver,root,request,before,revision](const WebStorageAnswer& answer) {
        const auto current=[&]{return receiver && request==open_request_ && before==project_;};
        if(!current())return false;
        if(!answer.ok) {
            if(web_copy_!=root)QDir(root).removeRecursively();
            if(!current())return false;
            if(!answer.cancelled) {
                setLastError((answer.message + u' ' + answer.details).trimmed());
                if(current())emit loadFailed(last_error_, report(nullptr));
            }
            return false;
        }
        if(project_ && project_->modified() && project_->revision()!=revision) {
            if(web_copy_!=root)QDir(root).removeRecursively();
            if(!current())return false;
            const auto message=tr("%1 was not opened: the open project was changed while it was read.\nOpen it again to replace the project.").arg(answer.name);
            if(!current())return false;
            setLastError(message);
            if(current())emit loadFailed(last_error_, report(nullptr));
            return false;
        }
        return true;
    };
}

std::shared_ptr<void> Session::webOpening() {
    if (web_opens_++ == 0) emit openingChanged();
    const QPointer<Session> receiver(this);
    return std::shared_ptr<void>(nullptr, [receiver](void*) {
        if (receiver && --receiver->web_opens_ == 0) emit receiver->openingChanged();
    });
}

WebStorage::Answer Session::webOpenAnswer(const QString& root, bool fromFile, bool recovery,
                                           const QJSValue& tutorialOwnsChooser) {
    const QPointer<Session> receiver(this);
    return [this, receiver, root, fromFile, recovery, tutorialOwnsChooser, current=openRequest(root),
            opening=webOpening()](const WebStorageAnswer& answer) {
        if(!receiver)return;
        // The copy goes with its answer, however that ends: late for a newer open or import, refused, or failed. One
        // that a project works in by then stays.
        const auto staged=qScopeGuard([receiver,root]{if(receiver)receiver->releaseTemporaryRoots({root});});
        if (tutorialOwnsChooser.isCallable()) {
            const auto owned = tutorialOwnsChooser.call();
            // The JavaScript callback can destroy the session.
            // cppcheck-suppress identicalConditionAfterEarlyExit
            if (!receiver) return;
            if (!owned.isBool() || !owned.toBool()) return;
        }
        if(!current(answer))return;
        const PendingOpenSource pending(*this,answer.path);
        const QPointer<ProjectViewModel> before(project_);const auto beforeBinding=replacement_generation_;
        const auto originalProjectIsCurrent = [&] {
            return receiver && project_ == before && replacement_generation_ == beforeBinding;
        };
        const WebPlace place{answer.key,answer.kind,answer.name};
        LoadAttempt attempt(this);
        const auto name = QFileInfo(answer.name).fileName();
        QString fingerprint;
        std::function<bool(const QString&)> beforeAdoption;
        if (tutorialOwnsChooser.isCallable()) {
            beforeAdoption = [&](const QString& folder) {
                fingerprint = webProjectFingerprint(folder);
                const auto accepted = tutorialOwnsChooser.call({QJSValue(name), QJSValue(fingerprint)});
                if (!originalProjectIsCurrent()) return false;
                if (accepted.isBool() && accepted.toBool()) return true;
                setLastError(tr("%1 does not match the project expected by the tutorial.").arg(name));
                return false;
            };
        }
        if(!openWebCopy(answer.path,place,beforeAdoption)) {
            if (!originalProjectIsCurrent()) return;
            // A failed parse owns no replacement. A false publication after
            // adoption retains its original staging, never rolls back live data.
            if(web_copy_!=root)QDir(root).removeRecursively();
            if (!originalProjectIsCurrent()) return;
            const auto message=last_error_;
            emit loadFailed(message, report(&attempt));
            return;
        }
        const QPointer<ProjectViewModel> target(project_);const auto binding=replacement_generation_;const auto pathBinding=path_generation_;
        const auto owned=[&]{return receiver && target && project_==target && replacement_generation_==binding && pathBinding!=UINT64_MAX && path_generation_==pathBinding;};
        if (tutorialOwnsChooser.isCallable()) {
            opened_web_generation_ = project_generation_;
            opened_web_name_ = name;
            opened_web_fingerprint_ = fingerprint;
        }
        web_copy_=root;web_from_file_=fromFile;web_source_path_=answer.path;
        if(recovery) {
            target->markUnsaved();
            if(!owned())return;
        }
        releaseTemporaryRoots({});
        if(!owned())return;
        if(!fromFile)return; // Stored/recovery places already own their backing record.
        const bool persist=web_place_.kind==QStringLiteral("browser") && WebStorage::instance()->usable();
        if(!owned())return;
        if(persist)writeWebPlace(web_place_,target->path(),nullptr);
    };
}

void Session::openStoredProject(const QString& key, bool recovery) {
    const QPointer<Session> receiver(this);const QPointer<ProjectViewModel> before(project_);
    const auto binding=replacement_generation_;
    const auto current=[&]{return receiver && project_==before && replacement_generation_==binding;};
    QString root;
    try {
        root=QString::fromStdString(edi::fresh_archive_directory("web"));
    }catch(const std::exception& refusal) {
        if(!current())return;
        setLastError(QString::fromUtf8(refusal.what()));
        if(current())emit loadFailed(last_error_, report(nullptr));
        return;
    }
    WebStorage::instance()->load(key,recovery,root,webOpenAnswer(root,false,recovery));
}

bool Session::webPlaceInBrowser() const {
    return web_place_.kind != QStringLiteral("folder") && web_place_.kind != QStringLiteral("zip");
}

void Session::writeWebPlace(const WebPlace& place, const QString& folder, const std::function<void(bool)>& done) {
    keep_timer_->stop();
    // The page writes one place's jobs in the order they are sent, so a later keep or discard is never overtaken.
    const QPointer<ProjectViewModel> project = project_;
    WebStorage::instance()->write(
        // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks): the std::function owns the lambda; the analyzer does not follow libc++'s release of it
        place.key, place.kind, place.name, folder, false, [this, place, project, done](const WebStorageAnswer& answer) {
            if (!answer.ok) {
                // The browser's own words ("UnknownError", "QuotaExceededError") say nothing to the user: the place
                // is named instead.
                if (place.kind == QStringLiteral("browser")) {
                    WebStorage::instance()->markUnusable();
                    emit webSaveFailed(tr("This browser would not keep the project: its storage is not available here "
                                          "(a private window, for example) or is full."),
                                       tr("Use Save project as… to download it."));
                } else if (!answer.details.isEmpty()) {
                    emit webSaveFailed(answer.message, answer.details);
                } else {
                    emit webSaveFailed(
                        tr("The project could not be written to %1.").arg(place.name), answer.message);
                }
                if (!project.isNull() && project == project_) {
                    keepChanges();
                }
            }
            // A file another program changed was left as the disk has it: said once for the same files.
            if (answer.ok && !answer.message.isEmpty())
                warnings_->post(QStringLiteral("disk-kept:") + answer.message, answer.message, QStringLiteral("warning"));
            if (done) {
                done(answer.ok);
            }
        });
}

// A .zip, or a NeXus .h5 (ADR-0130), named as the place the project was opened from or saved to.
QString Session::downloadName(bool h5) const {
    QString name = web_place_.name.isEmpty() ? folderNameFor(project_->name()) : web_place_.name;
    for (const auto* suffix : {".zip", ".h5"}) {
        if (name.endsWith(QLatin1String(suffix), Qt::CaseInsensitive)) name.chop(static_cast<qsizetype>(qstrlen(suffix)));
    }
    return name + (h5 ? QStringLiteral(".h5") : QStringLiteral(".zip"));
}

void Session::pickWebFolder(const QJSValue& answered) {
    WebStorage::instance()->pickFolder({}, [receiver = QPointer<Session>(this), answered](const WebStorageAnswer& answer) {
        if (!receiver) return;
        if (!answer.ok && !answer.cancelled) emit receiver->webSaveFailed(answer.message, answer.details);
        if (receiver && answered.isCallable()) answered.call({answer.key, answer.name});
    });
}

Session::WebPlace Session::newWebFolder(const QString& parentKey, const QString& name) {
    const WebPlace place{QUuid::createUuid().toString(QUuid::WithoutBraces), QStringLiteral("folder"), name};
    WebStorage::newFolderIn(parentKey, name, place.key);
    return place;
}

void Session::saveWebProjectAs(const QString& kind, bool copy, const QJSValue& tutorialOwnsSave) {
    if (project_ == nullptr) {
        return;
    }
    // One browser write to a place at a time, a copy's too: a picked place may be the one the project works for, and
    // its new key proves nothing else. A second waits until the first is written.
    const QString busy = tr("The project is still being saved: save again once it is written.");
    if (web_writing_) {
        emit webSaveFailed(busy);
        return;
    }
    // Untitled work is named by Create (ADR-0100): a moving Save as would name it without its operation.
    if (untitled_ && !copy) {
        const QString why = tr("Create names the untitled project and saves it: nothing was saved.");
        setLastError(why);
        emit webSaveFailed(why);
        return;
    }
    if (rowAsksFirst()) return;
    // A running fit owns where the project works, which the picked place may name: refused before any picker.
    const QString open = project_->questionRefusal();
    if (const QString refusal = open.isEmpty() ? project_->prepareSave() : open; !refusal.isEmpty()) {
        setLastError(refusal);
        emit webSaveFailed(refusal);
        return;
    }
    // A file the user picks is emptied by the browser at once, so everything that can stop the save comes before: it is
    // picked in saveWebProjectInto. A NeXus file is one file like the .zip, told apart by its name.
    if (kind != QStringLiteral("folder")) {
        setLastError({});
        saveWebProjectTo({{}, QStringLiteral("zip"), downloadName(kind == QStringLiteral("h5"))}, copy, tutorialOwnsSave);
        return;
    }
    // The browser opens a picker only on the click itself, so the folder is picked first; the save then waits for a
    // change still being calculated, asks its question and is planned again as often as it must, all for that place.
    SaveOperation asked;
    asked.project = project_;
    asked.replacement = replacement_generation_;
    // A folder is made inside the folder the user picks, under the project's name (as the desktop's Save as does).
    QString suggested = downloadName(false);
    suggested.chop(4);  // the ".zip"
    const QString data = std::exchange(next_save_data_, QString());
    const auto picked = [this, asked, suggested, copy, tutorialOwnsSave, data](const WebStorageAnswer& answer) {
        if (!owns(asked)) return;
        if (!answer.ok) {
            if (!answer.cancelled) emit webSaveFailed(answer.message, answer.details);
            return;
        }
        next_save_data_ = data;
        setLastError({});
        saveWebProjectTo(newWebFolder(answer.key, suggested), copy, tutorialOwnsSave);
    };
    WebStorage::instance()->pickFolder(web_place_.key, picked);
}

void Session::saveWebProjectTo(const WebPlace& place, bool copy, const QJSValue& tutorialOwnsSave) {
    if (web_writing_) {
        emit webSaveFailed(tr("The project is still being saved: save again once it is written."));
        return;
    }
    const auto operation = beginSave(
        true, true, [this, place, copy, tutorialOwnsSave](const SaveOperation& answered) {
            saveWebProjectInto(answered, place, copy, tutorialOwnsSave);
        },
        [this, place, copy, tutorialOwnsSave] {
            saveWebProjectTo(place, copy, tutorialOwnsSave);
            return true;
        });
    if (!operation) {
        if (!last_error_.isEmpty()) emit webSaveFailed(last_error_);
        return;
    }
    saveWebProjectInto(*operation, place, copy, tutorialOwnsSave);
}

void Session::saveNewWebProject(const QString& webFolder) {
    const auto save = [this, webFolder](const SaveOperation& operation) {
        if (owns(operation)) saveWebProjectInto(operation, newWebFolder(webFolder, folderNameFor(project_->name())), false, {});
    };
    const auto operation = beginSave(true, true, save, [this, webFolder] {
        saveNewWebProject(webFolder);
        return true;
    });
    if (operation) save(*operation);
    else if (!last_error_.isEmpty()) emit webSaveFailed(last_error_);
}

void Session::saveWebProjectInto(const SaveOperation& operation, const WebPlace& place, bool copy,
                                 const QJSValue& tutorialOwnsSave) {
    if (!owns(operation)) return;
    if (!planned(operation)) {
        queueReplan(operation);  // the project changed while the question was open
        return;
    }
    if (web_writing_) {
        emit webSaveFailed(tr("The project is still being saved: save again once it is written."));
        return;
    }
    // What a Save writes, staged on a copy of the project in a memory folder of its own.
    Staged staged;
    if (!stageCopy(operation, copy ? "copy" : "web",
                   folderNameFor(place.kind == QStringLiteral("zip") ? project_->name() : place.name), staged) ||
        !readyToWrite(operation, staged)) {
        emit webSaveFailed(last_error_);
        return;
    }
    const QPointer<ProjectViewModel> saving = project_;
    const quint64 revision = project_->revision();
    const quint64 generation = project_generation_;
    const QString fingerprint = tutorialOwnsSave.isCallable() && hasProjectSetAside()
        ? webProjectFingerprint(staged.folder) : QString{};
    const QPointer<Session> receiver(this);
    const auto finished = [this, receiver, saving, revision, generation, fingerprint, staged, copy, tutorialOwnsSave,
                           answered = heldUntilAnswered(operation.hold)](const WebPlace& to, bool written) {
        const auto ended = answered();
        if (!receiver) return;
        const auto current = [&] {
            return receiver && saving && saving == project_ && project_generation_ == generation;
        };
        web_writing_ = false;
        if (!current()) {
            QDir(staged.root).removeRecursively();
            return;
        }
        // A copy leaves the project where it is; a moving Save as moves it only if it takes the written snapshot.
        const auto take = copy || !written ? WebTake::Refused : takeWebSave(staged, revision);
        if (take == WebTake::Lost) return;
        if (take == WebTake::Refused) {
            QDir(staged.root).removeRecursively();
            if (copy && written) {
                // The copy holds the snapshot taken before a fit that started meanwhile; the project stays
                // unsaved here either way, and says so while the fit runs.
                if (const QString refusal = project_->prepareSave(); !refusal.isEmpty()) {
                    emit webSaveFailed(
                        tr("The project was written to its place, but it stays unsaved here."), refusal);
                } else {
                    emit webSaved(to.kind);
                    if (current()) noteWebProjectSaved(to.name, fingerprint, generation, tutorialOwnsSave);
                }
                if (current() && !staged.scan.unsaved.isEmpty()) emit project_->message(staged.scan.unsaved);
            }
            if (!copy) {
                emit webSaveFinished(false);
            }
            return;
        }
        leaveTemporaryOrigin();
        if (!current()) return;
        setWebPlace(to);
        if (!current()) return;
        emit webSaved(to.kind);
        if (current()) noteWebProjectSaved(to.name, fingerprint, generation, tutorialOwnsSave);
        if (current()) emit webSaveFinished(true);
    };
    const auto write = [this, staged, finished](const WebPlace& to) {
        writeWebPlace(to, staged.folder, [finished, to](bool written) { finished(to, written); });
    };
    if (!place.key.isEmpty()) {
        web_writing_ = true;
        write(place);
        return;
    }
    // The file is still to be picked, under the name `place` suggests. Too large to be written is said before that.
    try {
        WebFiles::requireMembersBounded(staged.folder);
    } catch (const std::exception& refusal) {
        QDir(staged.root).removeRecursively();
        emit webSaveFailed(QString::fromUtf8(refusal.what()));
        return;
    }
    web_writing_ = true;
    WebStorage::instance()->pickFile(place.name, web_place_.key,
                                     [this, receiver, staged, write](const WebStorageAnswer& answer) {
        if (!receiver) return;
        // Once picked it is written, whatever happened to the project since: the file's old content is gone.
        if (answer.ok) return write({answer.key, QStringLiteral("zip"), answer.name});
        web_writing_ = false;
        QDir(staged.root).removeRecursively();
        if (!answer.cancelled) emit webSaveFailed(answer.message, answer.details);
    });
}

void Session::noteWebProjectSaved(const QString& name, const QString& fingerprint, quint64 generation,
                                  const QJSValue& tutorialOwnsSave) {
    if (fingerprint.isEmpty() || !tutorialOwnsSave.isCallable()) return;
    const QPointer<Session> receiver(this);
    const auto ownsSave = tutorialOwnsSave.call();
    if (receiver && project_generation_ == generation && ownsSave.isBool() && ownsSave.toBool())
        emit webProjectSaved(name, fingerprint, static_cast<double>(generation));
}

void Session::downloadWebProject(const QJSValue& tutorialOwnsSave, const QString& tutorialDownloadName, bool h5) {
    if (project_ == nullptr || rowAsksFirst()) {
        return;
    }
    // A copy, as a Save writes it, handed to the browser as a .zip: the project and the browser's storage are left as
    // they are (owner, 2026-10-25).
    const auto operation =
        beginSave(true, true, [this, tutorialOwnsSave, tutorialDownloadName, h5](const SaveOperation& answered) {
            downloadWebProjectWith(answered, tutorialOwnsSave, tutorialDownloadName, h5);
        }, [this, tutorialOwnsSave, tutorialDownloadName, h5] {
            downloadWebProject(tutorialOwnsSave, tutorialDownloadName, h5);
            return true;
        });
    if (!operation) {
        if (!last_error_.isEmpty()) emit webSaveFailed(last_error_);
        return;
    }
    downloadWebProjectWith(*operation, tutorialOwnsSave, tutorialDownloadName, h5);
}

void Session::downloadWebProjectWith(const SaveOperation& operation, const QJSValue& tutorialOwnsSave,
                                      const QString& tutorialDownloadName, bool h5) {
    if (!owns(operation)) return;
    if (!planned(operation)) return queueReplan(operation);
    // The copy a Save writes, staged and checked as a Save's stage is, checked once more as the archive is made.
    Staged staged;
    if (!stageCopy(operation, "download", {}, staged) || !readyToWrite(operation, staged)) {
        emit webSaveFailed(last_error_);
        return;
    }
    const std::string folder = staged.root.toStdString();
    const QString fingerprint = tutorialOwnsSave.isCallable() && hasProjectSetAside()
        ? webProjectFingerprint(staged.folder) : QString{};
    // What the download holds, for a tutorial that checks a later load against it.
    web_saved_terms_ = tutorialOwnsSave.isCallable() ? savedInstrumentTerms(staged.folder) : QList<SavedInstrumentTerm>{};
    const QString name = tutorialDownloadName.isEmpty() ? downloadName(h5) : folderNameFor(tutorialDownloadName);
    QByteArray archive;
    try {
        archive = WebFiles::packAs(staged.folder, name);
    } catch (const std::exception& refusal) {
        edi::remove_archive_directory(folder);
        emit webSaveFailed(QString::fromUtf8(refusal.what()));
        return;
    }
    edi::remove_archive_directory(folder);
    const QPointer<Session> receiver(this);
    const auto generation = project_generation_;
    // Said and recorded once the browser's save chooser has the archive: a declined click downloads nothing.
    const auto handed = [receiver, name, fingerprint, generation, tutorialOwnsSave,
                         unsaved = staged.scan.unsaved](bool given) {
        if (!given || !receiver) return;
        emit receiver->webDownloaded(name, receiver->web_from_file_);
        if (receiver && receiver->project_generation_ == generation)
            receiver->noteWebProjectSaved(name, fingerprint, generation, tutorialOwnsSave);
        if (receiver && receiver->project_generation_ == generation && receiver->project_ && !unsaved.isEmpty())
            emit receiver->project_->message(unsaved);
    };
    if (!WebFiles::download(archive, name, handed)) {
        emit webSaveFailed(tr("The browser could not download %1").arg(name));
        return;
    }
}

void Session::discardKeptChanges() {
    keep_timer_->stop();
    recovery_timer_->stop();
    recovery_discarded_ = true;
    if (WebFiles::available() && !web_place_.key.isEmpty()) {
        WebStorage::instance()->dropRecovery(web_place_.key);
    }
}

void Session::keepChanges() {
    if (!WebFiles::available() || project_ == nullptr || !project_->modified() || !WebStorage::instance()->usable()) {
        return;
    }
    // A fit changes the project on every step, a shown one between its presses too, and the assistant's trial may
    // still be taken back: the project is kept once they have ended.
    if (project_->fitHoldsProject()) {
        keep_timer_->start();
        return;
    }
    QString root;
    try {
        root = QString::fromStdString(edi::fresh_archive_directory("kept"));
        edi::Project kept = project_->recoveryModel();
        edi::save_project_copy(kept, root.toStdString());
    } catch (const std::exception&) {
        if (!root.isEmpty()) {
            QDir(root).removeRecursively();
        }
        return;  // nothing kept this time; the next edit tries again
    }
    const WebPlace place = web_place_;
    WebStorage::instance()->write(place.key, place.kind, place.name, root, true,
                                  [root](const WebStorageAnswer&) { QDir(root).removeRecursively(); });
}

void Session::keepRecoveryCopy() {
    if (WebFiles::available() || !untitled_ || recovery_discarded_ || project_ == nullptr || !project_->modified())
        return;
    // A fit changes the project on every step, a shown one between its presses too, and the assistant's trial may
    // still be taken back: the project is kept once they have ended.
    if (project_->fitHoldsProject()) {
        recovery_timer_->start();
        return;
    }
    if (!recovery_) recovery_ = RecoveryEntry::create();
    if (!recovery_) return;  // no data folder or no lock: nothing kept this time
    try {
        recovery_->write(project_->recoveryModel());  // written on the entry's own thread
    } catch (const std::exception& error) {
        qCWarning(lcApp, "recovery copy not taken: %s", error.what());
    }
}

void Session::closeRecovery() {
    recovery_timer_->stop();
    recovery_discarded_ = false;
    if (!recovery_) return;
    (void)retireRecovery(std::exchange(recovery_, nullptr));
}

bool Session::retireRecovery(std::shared_ptr<RecoveryEntry> entry) {
    const bool marked = entry->close();
    if (!marked)
        qCWarning(lcApp, "recovery copy in %s not marked deleted: a later start may offer it",
                  qUtf8Printable(QDir::toNativeSeparators(QFileInfo(entry->project()).absolutePath())));
    // Its thread deletes it, and letting go of it would wait for that thread: an entry is let go once its folder is
    // gone and the thread idle, and at the latest when the app quits.
    recovery_closed_.erase(std::remove_if(recovery_closed_.begin(), recovery_closed_.end(),
                                          [](const auto& closed) {
                                              return closed.use_count() == 1 && closed->removed() && closed->idle();
                                          }),
                           recovery_closed_.end());
    recovery_closed_.push_back(std::move(entry));
    return marked;
}

QList<RecoveryOffer> Session::recoveryOffers() const {
    QList<RecoveryOffer> offers;
    for (const auto& entry : recovery_offers_)
        offers.append({entry->id(), entry->written(),
                       QDir::toNativeSeparators(QFileInfo(entry->project()).absolutePath())});
    return offers;
}

bool Session::openRecovery(const QString& id) {
    std::shared_ptr<RecoveryEntry> entry;  // held here too: opening it takes it off the offers
    for (const auto& offer : recovery_offers_) {
        if (offer->id() == id) entry = offer;
    }
    if (!entry) return false;
    const QString source = entry->project();
    // Opened from a copy of its own, as a read-only project is, so its next recovery write never changes the folder the
    // open project reads.
    QString copyRoot;
    try {
        copyRoot = prepareCopyRoot("recovered");
    } catch (const std::exception& error) {
        setLastError(QString::fromUtf8(error.what()));
        return false;
    }
    const QPointer<Session> copyOwner(this);
    const auto cleanup = qScopeGuard([copyOwner, copyRoot] {
        if (copyOwner) copyOwner->releaseTemporaryRoots({copyRoot});
    });
    const bool opened = openCopy(source, QDir(copyRoot).filePath(QStringLiteral("project")), {}, [this, entry] {
        const QPointer<Session> receiver(this);
        const QPointer<ProjectViewModel> target(project_);
        const auto current = [&] { return receiver && target && project_ == target; };
        recovery_ = entry;
        recovery_offers_.erase(std::remove(recovery_offers_.begin(), recovery_offers_.end(), entry),
                               recovery_offers_.end());
        if (!setUntitled(true) || !current()) return false;
        target->markUnsaved();
        if (!current()) return false;
        emit recoveryOffersChanged();
        if (!current()) return false;
        releaseTemporaryRoots({});
        return current();
    }, entry);
    // The recovery question says so itself, naming the folder: no second message about the same open.
    if (!opened && copyOwner && recovery_ != entry)
        setLastError(
            tr("The recovery copy in %1 could not be opened: %2").arg(QDir::toNativeSeparators(source), last_error_));
    return opened;
}

bool Session::discardRecovery(const QString& id) {
    const auto found = std::find_if(recovery_offers_.begin(), recovery_offers_.end(),
                                    [&id](const auto& entry) { return entry->id() == id; });
    if (found == recovery_offers_.end()) return false;
    std::shared_ptr<RecoveryEntry> entry = *found;
    const QString folder = QDir::toNativeSeparators(QFileInfo(entry->project()).absolutePath());
    recovery_offers_.erase(found);
    const bool marked = retireRecovery(std::move(entry));
    if (!marked)
        setLastError(tr("The recovery copy in %1 could not be marked deleted: the next start may offer it again")
                         .arg(folder));
    emit recoveryOffersChanged();
    return marked;
}

void Session::keepRecoveryForLater(const QString& id) {
    const auto found = std::find_if(recovery_offers_.begin(), recovery_offers_.end(),
                                    [&id](const auto& entry) { return entry->id() == id; });
    if (found == recovery_offers_.end()) return;
    recovery_offers_.erase(found);  // its lock goes with it; the copy stays
    emit recoveryOffersChanged();
}

void Session::reportRefusal(const QString& message) {
    if (ProjectViewModel::notYetShown(message).isEmpty()) {
        return;
    }
    warnings_->post(QStringLiteral("refusal:%1").arg(++project_messages_), message, QStringLiteral("error"));
    qCInfo(lcApp, "refused: %s", qPrintable(message));
    if (project_ != nullptr) project_->forgetLastError();
    if (project_ != nullptr && project_->takenByAssistant(message)) return;  // no window: the assistant's answer says it
    emit refused(message);
}

void Session::setLastError(const QString& error) {
    if (error != last_error_) {
        last_error_ = error;
        emit lastErrorChanged();
    }
}

namespace {

// A bridge answer as text. A page asking for an item the dictionary lacks is a defect of the page: it is reported as
// a warning, which fails every warning-strict test, and shows nothing, or the stored token for a selector, rather than
// a plausible stand-in.
template <typename Call>
QString from_bridge(Call&& call, const QString& fallback = QString()) {
    try {
        return QString::fromStdString(call());
    } catch (const std::exception& error) {
        qCWarning(lcCrysta, "dictionary: %s", error.what());
        return fallback;
    }
}

}  // namespace

TagChip Session::tag(const QString& family, const QString& token) const {
    return tagChip(family, token, QString());
}

QString Session::label(const QString& uid, const QString& variant) const {
    return label_case(from_bridge([&] { return edi::shown_label(uid.toStdString(), variant.toStdString()); }));
}

QString Session::irrepLabel(const QString& irrep) const { return irrep_label(irrep); }

QString Session::units(const QString& uid, const QString& variant) const {
    return from_bridge([&] { return edi::units_label(uid.toStdString(), variant.toStdString()); });
}

QString Session::tooltip(const QString& uid, const QString& variant) const {
    if (const ParameterNames* names = find_parameter_names(uid, variant); names != nullptr) {
        return QString(names->full).replace(QLatin1String("%1"), label(uid, variant));
    }
    return from_bridge([&] { return edi::shown_label(uid.toStdString(), variant.toStdString()) + ": " + edi::edi_name(uid.toStdString()); });
}

QString Session::parameterTitle(const QString& uid, const QString& variant) const {
    const ParameterNames* names = find_parameter_names(uid, variant);
    return names != nullptr ? QString(names->sidebar).replace(QLatin1String("%1"), label(uid, variant)) : QString();
}

QString Session::description(const QString& uid) const {
    return from_bridge([&] { return edi::shown_description(uid.toStdString()); });
}

QString Session::optionLabel(const QString& uid, const QString& token) const {
    return from_bridge([&] { return edi::shown_option_label(uid.toStdString(), token.toStdString()); }, token);
}

QString Session::optionTooltip(const QString& uid, const QString& token) const {
    return from_bridge([&] { return edi::option_tooltip(uid.toStdString(), token.toStdString()); });
}

QUrl Session::documentationUrl(const QString& uid) const {
    // Only dictionary identities may become links; no user-provided URL or fragment.
    if (!edi::has_item(uid.toStdString())) return {};
    QString anchor = uid;
    anchor.replace('_', '-');
    anchor.replace('.', '-');
    return QUrl(QStringLiteral("https://easydiffraction.org/physics/parameters/#") + anchor);
}

QString Session::categoryTitle(const QString& id) const {
    return from_bridge([&] { return edi::category_label(id.toStdString()); });
}

QString Session::categoryIcon(const QString& id) const {
    return from_bridge([&] { return edi::category_icon(id.toStdString()); });
}

ShownLabel Session::labelForms(const QString& key, const QString& variant) const {
    const LabelForms* base = find_label_forms(key);
    const LabelForms* own = variant.isEmpty() ? base : find_label_forms(key + QLatin1Char('@') + variant);
    // The dictionary stays the source of an item's name (edi ADR-0051): the registry's copy only lists it.
    const qsizetype equals = key.indexOf(QLatin1Char('='));
    QString text;
    if (equals > 0 && edi::has_item(key.left(equals).toStdString())) {
        // Only a value the dictionary lists as one option has its label; a set of them (both stop rules, for
        // example) has none here, and its selector names it itself.
        const auto token = key.mid(equals + 1).toStdString();
        const auto listed = edi::options(key.left(equals).toStdString());
        if (std::any_of(listed.cbegin(), listed.cend(), [&](const auto& option) { return option.token == token; }))
            text = optionLabel(key.left(equals), key.mid(equals + 1));
    } else if (edi::has_item(key.toStdString())) {
        text = label(key, variant);
    } else if (!key.contains(QLatin1Char('.')) && !edi::category_label(key.toStdString()).empty()) {
        text = categoryTitle(key);
    } else if (own != nullptr) {
        text = own->long_text;
    }
    if (text.isEmpty()) return {};
    // A variant without a short form or icon of its own takes its item's.
    const auto pick = [&](QString LabelForms::* field) {
        if (own != nullptr && !(own->*field).isEmpty()) return own->*field;
        return base != nullptr ? base->*field : QString();
    };
    return {text, pick(&LabelForms::short_text), pick(&LabelForms::icon)};
}

// A number that is not finite (an excluded row's computed value, an empty range) has no spelling: it shows nothing.
QString Session::written(const QString& uid, double value, bool exact) const {
    if (!std::isfinite(value)) {
        return {};
    }
    return from_bridge([&] { return edi::file_text(uid.toStdString(), value, exact); });
}

QString Session::statisticText(const QString& uid, double value) const {
    const std::optional<double> defined = std::isfinite(value) ? std::optional<double>(value) : std::nullopt;
    return from_bridge([&] { return edi::statistic_text(uid.toStdString(), defined); });
}

QString Session::display(const QString& uid, double value, const QString& variant) const {
    if (!std::isfinite(value)) {
        return {};
    }
    return from_bridge([&] { return edi::shown_text(uid.toStdString(), value, variant.toStdString()); });
}

double Session::displayNumber(const QString& uid, double value) const {
    try {
        return edi::shown_number(uid.toStdString(), value);
    } catch (const std::exception& error) {
        qCWarning(lcCrysta, "dictionary: %s", error.what());
        return value;
    }
}

namespace {

// A value with an s.u., rounded by it under `rule`, as a fitted value shows (edi::fitted_text); empty for a bad item.
edi::FileText fitted(const QString& uid, double value, double su, const std::string& rule) {
    try {
        return edi::fitted_text(uid.toStdString(), value, su, rule);
    } catch (const std::exception& error) {
        qCWarning(lcCrysta, "dictionary: %s", error.what());
        return {};
    }
}

bool has_su(double value, double su) { return std::isfinite(su) && su > 0.0 && std::isfinite(value); }

}  // namespace

QString Session::valueText(const QString& uid, double value, double su) const {
    // Without an s.u., the value by its item's display format.
    if (!has_su(value, su)) {
        return display(uid, value);
    }
    const std::string rule = project_ != nullptr ? project_->suRule().toStdString() : std::string(edi::kDefaultSuRule);
    const edi::FileText text = fitted(uid, value, su, rule);
    return QString::fromStdString(edi::table_value_su(value, text.value, text.su, true, rule).first);
}

QString Session::suText(const QString& uid, double value, double su) const {
    if (!has_su(value, su)) {
        return {};
    }
    const std::string rule = project_ != nullptr ? project_->suRule().toStdString() : std::string(edi::kDefaultSuRule);
    const edi::FileText text = fitted(uid, value, su, rule);
    return QString::fromStdString(edi::table_value_su(value, text.value, text.su, true, rule).second);
}

}  // namespace edi_app

void edi_app::Session::retireAssistantIntent() noexcept {
    if(assistant_epoch_==UINT64_MAX)assistant_epoch_exhausted_=true;else ++assistant_epoch_;
    if(assistant_save_choice_){const auto token=assistant_save_choice_->token;try{cancelAssistantSaveAs(token);}catch(...) {}}
}
bool edi_app::Session::assistantOwner(quint64 epoch,ProjectViewModel* expected) const noexcept {
    return !assistant_epoch_exhausted_ && assistant_epoch_==epoch && project_==expected;
}
bool edi_app::Session::emptyAssistantOwner(quint64 epoch) const noexcept {
    return assistantOwner(epoch,nullptr);
}
namespace edi_app {
std::unique_ptr<ProjectViewModel> Session::prepareAssistantNativeModel(edi::Project project, quint64 epoch,
                                                               const std::function<bool()>& current) {
    if (!emptyAssistantOwner(epoch) || !current()) return {};
    project.path.clear(); project.metadata.path.clear();
    // Same semantic-definition boundary as captured result adoption: moving
    // ItemVec generations is initialization, changing science is not.
    const auto definition = result_definition(project);
    const auto source = edi::work_stamps(project);
    auto model = std::make_unique<ProjectViewModel>(std::move(project), this);
    const auto final = edi::work_stamps(*model->assistantProject());
    if (definition != result_definition(*model->assistantProject()) ||
        source.experiment_inputs != final.experiment_inputs || source.structure_inputs != final.structure_inputs ||
        source.experiments != final.experiments || source.structures != final.structures ||
        source.aliases != final.aliases || source.constraints != final.constraints || source.edits != final.edits || source.edits_at != final.edits_at)
        throw std::runtime_error("Native creation changed during host model preparation");
    if (!emptyAssistantOwner(epoch) || !current()) return {};
    model->setModified(true);
    return model;
}
bool Session::commitAssistantNativeModel(std::unique_ptr<ProjectViewModel> model, quint64 epoch,
                                        const std::function<bool()>& current, bool& presentationComplete) {
    presentationComplete = false;
    if (!model || !emptyAssistantOwner(epoch) || !current()) return false;
    const QPointer<ProjectViewModel> adopted(model.get());
    if (replacement_generation_ == UINT64_MAX) throw std::length_error("Session replacement identity is exhausted");
    const auto replacement = replacement_generation_ + 1;
    bool committed = false;
    try {
        const bool published = replaceProject(adopted, {}, {}, true, &committed);
        if (!committed) return false; // Still a genuinely local, unexposed candidate.
        static_cast<void>(model.release()); // NOLINT(bugprone-unused-return-value): may already have been retired/deleted by a later observer.
        presentationComplete = published && adopted && project_ == adopted && replacement_generation_ == replacement;
        return true; // Real adoption, independently of later presentation/current owner.
    } catch (...) {
        if (committed) {
            static_cast<void>(model.release());  // NOLINT(bugprone-unused-return-value): the adopted owner holds it.
            if (replacement_generation_ == replacement && adopted && project_ == adopted)
                try { setLastError(tr("The native project opened, but some presentation did not complete.")); } catch (...) {}
            return true;
        }
        throw;
    }
}

}

namespace edi_app {
bool Session::assistantSaveAsCurrent(const QString& token) const {
    const auto* choice=assistant_save_choice_.get();
    return choice && choice->token==token && choice->owner && choice->owner==project_ &&
        choice->epoch==assistant_epoch_ && !assistant_epoch_exhausted_ && choice->current && choice->current();
}
QUrl Session::assistantSaveAsTarget(const QString& token,bool zip) const {
    auto ordinary=suggestedSaveTarget(zip);
    if(!assistantSaveAsCurrent(token) || assistant_save_choice_->suggestion.isEmpty())return ordinary;
    return QUrl::fromLocalFile(QFileInfo(ordinary.toLocalFile()).dir().filePath(assistant_save_choice_->suggestion+(zip?QStringLiteral(".zip"):QString())));
}
bool Session::requestAssistantSaveAs(const QString& token,const QString& name,ProjectViewModel* owner,quint64 epoch,
    std::function<bool()> current,std::function<bool(const QUrl&,bool,bool)> accepted,std::function<void()> cancelled) {
    if(token.isEmpty() || assistant_save_choice_ || !owner || project_!=owner || assistant_epoch_exhausted_ || assistant_epoch_!=epoch || !current || !current())return false;
    auto choice=std::make_unique<AssistantSaveChoice>();choice->token=token;choice->suggestion=name;choice->owner=owner;choice->epoch=epoch;
    choice->current=std::move(current);choice->accepted=std::move(accepted);choice->cancelled=std::move(cancelled);assistant_save_choice_=std::move(choice);
    emit assistantSaveAsRequested(token);return true;
}
void Session::cancelAssistantSaveAs(const QString& token) {
    if(!assistant_save_choice_ || assistant_save_choice_->token!=token)return;
    auto choice=std::move(assistant_save_choice_);
    if(choice->cancelled)choice->cancelled();
}
bool Session::completeAssistantSaveAs(const QString& token,const QUrl& target,bool zip,bool copy) {
    if(!assistantSaveAsCurrent(token))return false;
    auto choice=std::move(assistant_save_choice_);
    return choice->accepted && choice->accepted(target,zip,copy);
}
}

// The file a reported failure carries: its own attempt's (none for a refusal that read no file). Its copy lasts as
// long as the session: another failure, even one reported while this one is still being announced, never removes
// a file a popup may attach. Each is one project member.
QString edi_app::Session::report(LoadAttempt* attempt) {
    std::unique_ptr<QTemporaryDir> copy;
    failed_file_ = attempt ? attempt->release(copy) : QString();
    if (copy) failed_copies_.push_back(std::move(copy));
    WebFiles::keepReported(failed_file_);
    return failed_file_;
}

QString edi_app::Session::takeFailedFile() {
    const QString path = std::exchange(failed_file_, {});
    return !path.isEmpty() && QFileInfo(path).isFile() ? path : QString();
}
