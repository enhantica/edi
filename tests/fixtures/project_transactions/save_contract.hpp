// Save policy and request ownership through the real Session, with only I/O held.
#include <QCryptographicHash>
#include <QtTest/QSignalSpy>
namespace {
struct PolicyQuestions {
    Session& session;
    QMetaMethod signal;
    std::unique_ptr<QSignalSpy> events;
    explicit PolicyQuestions(Session& owner) : session(owner) {
        const auto* meta = owner.metaObject();
        for (int index = 0; index < meta->methodCount(); ++index)
            if (meta->method(index).name() == "saveDataChoiceNeeded") signal = meta->method(index);
        need(signal.isValid(), "The real save policy exposes its actual deferred question");
        events = std::make_unique<QSignalSpy>(&owner, signal);
        need(events->isValid(), "The fixture observes the real question without replacing it");
    }
    int count() const { return static_cast<int>(events->size()); }
    bool tagged() const { return signal.parameterNames().contains("request"); }
    QVariant request() const {
        return tagged() && !events->isEmpty() ? events->last()[0] : QVariant();
    }
    qint64 bytes() const {
        return events->isEmpty() ? 0 : events->last()[tagged() ? 1 : 0].toLongLong();
    }
    bool large() const { return !events->isEmpty() && events->last()[tagged() ? 3 : 2].toBool(); }
    void answer(const QVariant& request, const QString& choice) {
        const auto* meta = session.metaObject();
        for (int index = 0; index < meta->methodCount(); ++index) {
            const auto method = meta->method(index);
            if (method.name() != "answerSaveData") continue;
            bool invoked = false;
            if (method.parameterCount() == 2) {
                QVariant token = request;
                const QByteArray type = method.parameterTypes().front();
                need(token.convert(QMetaType::fromName(type)),
                     "The question identity fits its actual answer receiver");
                invoked = method.invoke(&session, Qt::DirectConnection,
                                        QGenericArgument(type.constData(), token.constData()),
                                        QGenericArgument("QString", &choice));
            } else
                invoked = method.invoke(&session, Qt::DirectConnection,
                                        QGenericArgument("QString", &choice));
            need(invoked, "The injected reply reaches the real current or legacy answer receiver");
            return;
        }
        need(false, "A save question has its actual answer receiver");
    }
};
thread_local bool observeSavePolicy = false;
QJsonArray savePolicySnapshots;
QJsonObject dataHashes(const QString& folder) {
    QJsonObject hashes;
    for (const QString& name : QDir(folder).entryList({"*.dat"}, QDir::Files, QDir::Name)) {
        QFile file(QDir(folder).filePath(name));
        need(file.open(QIODevice::ReadOnly), "Independent scan input bytes remain readable");
        QCryptographicHash digest(QCryptographicHash::Sha256);
        need(digest.addData(&file), "Every saved scan file is hashed from its actual bytes");
        hashes.insert(name, QString::fromLatin1(digest.result().toHex()));
    }
    return hashes;
}
QJsonObject savePolicyRecord(const QString& folder) {
    const auto saved = edi::load_project(folder.toStdString());
    const QString declared = QString::fromStdString(saved.sequential_fit.data_dir);
    const QString source =
        QFileInfo(QFileInfo(declared).isAbsolute() ? declared : QDir(folder).filePath(declared))
            .canonicalFilePath();
    need(!source.isEmpty(), qPrintable("The saved declaration resolves to its existing measured "
                                       "input source: " + declared));
    const QString root = QFileInfo(folder).canonicalFilePath();
    const QString relative = QDir(root).relativeFilePath(source);
    return {{"description", QString::fromStdString(saved.metadata.description)},
        {"lengthA",
         saved.structures.empty() ? 0.0 : saved.structures.front()->cell.length_a.value.get()},
        {"source", source},
        {"external",
         relative == ".." || relative.startsWith("../") || QFileInfo(relative).isAbsolute()},
        {"hashes", dataHashes(source)}};
}
void captureSavePolicy(const QString& folder) {
    if (observeSavePolicy) savePolicySnapshots.append(savePolicyRecord(folder));
}
QString publishedLinkedFolder(Session&, const QString&, const QString&, QTemporaryDir&);

// What the save handed over: the folder or archive on disk, or the files given to the browser.
QJsonObject publishedRecord(Session& session, const QString& route, const QString& destination,
                            QTemporaryDir& temp) {
    const auto published = publishedLinkedFolder(session, route, destination, temp);
    if (published.isEmpty()) return {};
    if (route.startsWith("web-") && !savePolicySnapshots.isEmpty()) {
        // A browser place has no path on the disk, so linked data are found from where the save
        // was made up, just before its files were handed over.
        const auto saved = edi::load_project(published.toStdString());
        if (saved.sequential_fit.data_dir.starts_with(".."))
            return savePolicySnapshots.last().toObject();
    }
    return savePolicyRecord(published);
}
// An unsaved scan project as the program holds one: no place of its own, its files still found.
void clearProjectPlace(Session& session) {
    auto& project = *session.project()->project_;
    project.scan_data_root = project.path;
    project.path.clear();
    project.metadata.path.clear();
}

struct SavePolicyInput {
    QTemporaryDir temp;
    Session session;
    QString input, external, data;
    qint64 bytes = 0;
    QJsonObject hashes;
    SavePolicyInput(const QString& source, const QString& storage) : session(nullptr) {
        browser = false;
        input = copy(source, temp.filePath("input"));
        data = input + "/experiments/d20_scan";
        if (storage.endsWith("large")) {
            const auto names = QDir(data).entryList({"*.dat"}, QDir::Files, QDir::Name);
            need(!names.isEmpty(), "The large-save witness retains independent scan files");
            QFile padded(QDir(data).filePath(names.back()));
            need(padded.open(QIODevice::Append), "A measured input accepts valid comment padding");
            padded.write("\n#");
            const QByteArray comment(1024 * 1024, ' ');
            for (int block = 0; block < 101; ++block) padded.write(comment);
            padded.write("\n");
        }
        if (storage.startsWith("linked")) {
            external = temp.filePath("external");
            need(QDir().rename(data, external),
                 "The scan source is deliberately outside the project");
            data = external;
            QFile analysis(input + "/analysis/analysis.edi");
            need(analysis.open(QIODevice::ReadOnly),
                 "The saved analysis declares its scan source");
            auto text = analysis.readAll();
            analysis.close();
            need(text.contains("experiments/d20_scan"),
                 "The reference project has its declared scan folder");
            text.replace("experiments/d20_scan", external.toUtf8());
            need(analysis.open(QIODevice::WriteOnly | QIODevice::Truncate),
                 "The linked input declaration is writable");
            analysis.write(text);
        }
        for (const QString& name : QDir(data).entryList({"*.dat"}, QDir::Files))
            bytes += QFileInfo(QDir(data).filePath(name)).size();
        if (storage.endsWith("large"))
            need(bytes > 100LL * 1024 * 1024,
                 "The independent large input exceeds the owner warning threshold");
        hashes = dataHashes(data);
        need(!hashes.isEmpty(), "The save-policy oracle inventories independent measured files");
        need(session.openProject(QUrl::fromLocalFile(input)),
             "The real Session opens the linked or copied scan input");
        settle(session);
    }
};
bool requestPolicySave(Session& session, const QString& route, const QString& destination) {
    if (route == "save" || route == "web-save")
        return session.save();
    else if (route == "save-as")
        return session.saveAs(QUrl::fromLocalFile(destination));
    else if (route == "web-folder") {
        session.saveWebProjectAs("folder", false);
        return true;  // This public browser entry reports refusal asynchronously.
    } else if (route == "web-zip") {
        session.saveWebProjectAs("zip", false);
        return true;  // This public browser entry reports refusal asynchronously.
    } else if (route == "web-copy") {
        session.saveWebProjectAs("folder", true);
        return true;  // This public browser entry reports refusal asynchronously.
    } else if (route == "web-download") {
        session.downloadWebProject();
        return true;  // This public browser entry reports refusal asynchronously.
    } else
        return session.saveProjectAs(QUrl::fromLocalFile(destination), route.contains("zip"),
                                     route.contains("copy"));
}
struct PolicyDestination {
    QString path;
    QString occupied;
    Image original;

    void verifyOccupied() const {
        if (occupied.isEmpty()) return;
        need(QFileInfo::exists(occupied) && image(occupied, true) == original,
             "Writing to a new name preserves every byte at the occupied name beside it");
    }
};

PolicyDestination policyDestination(const QString& route, const QString& destination,
                                    const QString& source, bool filledFolder = false) {
    const bool existing = route.startsWith("existing-");
    const bool archive = existing && route.contains("zip");
    const bool occupiedFolder = filledFolder && (existing || route == "save-as") && !archive;
    if (!existing && !occupiedFolder) return {destination, {}, {}};
    if (archive)
        edi::write_project_archive(source.toStdString(), destination.toStdString());
    else if (occupiedFolder) {
        copy(source, destination);
        QFile old(destination + "/previous-destination.bin");
        need(old.open(QIODevice::WriteOnly), "The occupied folder contains independent user bytes");
        old.write("previous user state Z\n");
    } else {
        need(QDir().mkpath(destination), "The occupied name holds an actual empty folder");
    }
    const auto fresh = QDir(QFileInfo(destination).absolutePath())
                           .filePath(archive ? "different.zip" : "different-folder");
    return {fresh, destination, image(destination, true)};
}
void finishPolicyIo() {
    // Deliver actual picker/write callbacks, never reimplement the save decision.
    for (int pass = 0; pass < 8; ++pass) {
        bool delivered = false;
        for (std::size_t index = 0; index < jobs.size(); ++index) {
            if (!jobs[index].answer || jobs[index].recovery) continue;
            need(jobs[index].action == "pickSave" || jobs[index].action == "write",
                 "Only save-request I/O is completed by this fixture");
            finish(index, true);
            delivered = true;
            break;
        }
        if (!delivered) return;
    }
    need(false, "A single save finishes its bounded picker/write chain");
}
QJsonObject savePolicy(const QString& source, const QStringList& spec) {
    need(spec.size() == 5, "A policy case declares route, data storage, mode and answer");
    const QString route = spec[1], storage = spec[2], mode = spec[3], answer = spec[4];
    SavePolicyInput input(source, storage);
    Session& session = input.session;
    if (route.startsWith("web-")) openBrowserInput(session, input.input, "folder");
    if (route == "unsaved-folder") clearProjectPlace(session);
    session.project()->setIncludeDataOnSave(mode);
    const auto before = state(session);
    const auto originalBytes = image(input.input);
    const auto plan = session.project()->saveDataPlan();
    const auto choice = policyDestination(
        route, input.temp.filePath(route.contains("zip") ? "destination.zip" : "destination"),
        input.input);
    const auto& destination = choice.path;
    const auto destinationBefore = image(destination, true);
    PolicyQuestions questions(session);
    jobs.clear();
    downloadedArchive.clear();
    stageKinds.clear();
    savePolicySnapshots = {};
    observeSavePolicy = true;
    requestPolicySave(session, route, destination);
    turn();
    // Asking after a real picker is valid too; no durable write may precede the decision.
    for (std::size_t index = 0; questions.count() == 0 && index < jobs.size(); ++index)
        if (jobs[index].answer && jobs[index].action == "pickSave") finish(index, true);
    const bool wroteBeforeAnswer =
        image(input.input) != originalBytes || image(destination, true) != destinationBefore ||
        std::any_of(jobs.begin(), jobs.end(),
                    [](const Job& job) { return job.action == "write" && !job.recovery; });
    if (questions.count()) questions.answer(questions.request(), answer);
    if (answer != "cancel") finishPolicyIo();
    turn();
    observeSavePolicy = false;
    choice.verifyOccupied();
    QJsonObject written;
    if (answer != "cancel" && !savePolicySnapshots.isEmpty()) {
        written = publishedRecord(session, route, destination, input.temp);
    }
    return {{"questions", questions.count()},
            {"askedBytes", static_cast<double>(questions.bytes())},
            {"large", questions.large()},
            {"expectedSource", QFileInfo(input.data).canonicalFilePath()},
            {"sourceBytesUnchanged", dataHashes(input.data) == input.hashes},
            {"inputBytes", static_cast<double>(input.bytes)},
            {"planBytes", plan.value("bytes").toDouble()},
            {"wroteBeforeAnswer", wroteBeforeAnswer},
            {"before", before},
            {"after", state(session)},
            {"inputUnchanged", image(input.input) == originalBytes},
            {"destinationUnchanged", image(destination, true) == destinationBefore},
            {"expectedHashes", input.hashes},
            {"snapshots", savePolicySnapshots},
            {"written", written},
            {"error", session.lastError()}};
}
constexpr auto pendingSaveDescription = "Newer Save As while the older reply is pending";

QJsonObject answerWhileNewSaveIsStaged(SavePolicyInput& input, PolicyQuestions& questions,
                                      const QVariant& oldRequest, const QString& staleChoice,
                                      const QString& oldDestination, const QString& newer) {
    Session& session = input.session;
    const QPointer<ProjectViewModel> owner(session.project());
    const QString origin = QFileInfo(input.input).canonicalFilePath();
    const QString requested = QFileInfo(input.temp.path()).canonicalFilePath() + "/new-destination";
    const auto original = image(input.input, true);
    QSignalSpy settled(&session, &Session::deferredSaveSettled);
    QSignalSpy published(&session, &Session::localProjectSaved);
    const auto stillPending = [&] {
        return owner && session.project() == owner.data() && owner->saving() &&
               QFileInfo(session.projectLocation()).canonicalFilePath() == origin &&
               !QFileInfo::exists(newer) && settled.isEmpty() && published.isEmpty();
    };
    int moves = 0;
    bool reached = false, stable = false;
    beforeSaveMove = [&](const QString& stage, const QString& destination) {
        if (destination != requested || ++moves != 1) return;
        reached = QFileInfo(stage + "/project.edi").isFile() && stillPending();
        if (!reached) return;
        // ADR-0069: the real save is stopped at the move of its completed stage.
        const auto staged = image(stage, true);
        const auto error = session.lastError();
        questions.answer(oldRequest, staleChoice);
        turn();
        stable = stillPending() && session.lastError() == error &&
                 !QFileInfo::exists(oldDestination) && image(input.input, true) == original &&
                 image(stage, true) == staged;
    };
    const auto stopObserving = qScopeGuard([] { beforeSaveMove = nullptr; });
    questions.answer(questions.request(), "linked");
    turn();
    const bool newPublished = QFileInfo(newer + "/project.edi").isFile();
    const bool current = owner && session.project() == owner.data() && !owner->saving() &&
                         QFileInfo(session.projectLocation()).canonicalFilePath() == requested;
    return {{"reachedPending", reached},
            {"preservedWhilePending", stable},
            {"newPublished", newPublished},
            {"finished", settled.size() == 1 && settled.first().first().toBool() && moves == 1},
            {"newLocation", current && published.size() == 1 &&
                                published.first().first().toString() == requested},
            {"oldUnchanged", !QFileInfo::exists(oldDestination) && image(input.input, true) == original},
            {"questions", questions.count()},
            {"written", newPublished ? savePolicyRecord(newer) : QJsonObject{}},
            {"expectedSource", QFileInfo(input.data).canonicalFilePath()},
            {"expectedHashes", input.hashes},
            {"error", session.lastError()}};
}

QJsonObject saveContinuation(const QString& source, const QStringList& spec) {
    const QString accident = spec.value(1);
    const bool overlap = accident == "new-first-pending";
    need(spec.size() == (overlap ? 3 : 2), "A save continuation declares its owner-lifetime accident");
    SavePolicyInput input(source, "linked");
    Session& session = input.session;
    session.project()->setIncludeDataOnSave("ask");
    PolicyQuestions questions(session);
    if (accident == "stray") {
        questions.answer(1701, "copy");
        session.save();
        return {{"questions", questions.count()}};
    }
    const QString destination = input.temp.filePath("old-destination");
    session.saveProjectAs(QUrl::fromLocalFile(destination), false, false);
    need(questions.count() == 1, "The original save reaches its actual deferred policy question");
    if (accident == "valid") {
        questions.answer(questions.request(), "linked");
        return {{"published", QFileInfo(destination + "/project.edi").isFile()},
                {"questions", questions.count()}};
    }
    const auto oldRequest = questions.request();
    if (accident == "old-first" || accident == "new-first" || overlap) {
        const QString newer = input.temp.filePath("new-destination");
        if (overlap) {
            session.project()->setDescription(pendingSaveDescription);
            settle(session);
        }
        const bool newerAccepted = session.saveProjectAs(QUrl::fromLocalFile(newer), false, false);
        if (overlap) {
            need(questions.count() == 2 && questions.tagged() && oldRequest != questions.request(),
                 "The overlap requires two separately identified save questions");
            const QString staleChoice = spec[2];
            need(staleChoice == "copy" || staleChoice == "cancel",
                 "The stale reply is a Copy or a Cancel answer");
            return answerWhileNewSaveIsStaged(input, questions, oldRequest, staleChoice,
                                             destination, newer);
        }
        if (questions.count() == 1) {
            const bool refused = !newerAccepted && image(newer).isEmpty();
            questions.answer(oldRequest, "linked");
            return {{"serialized", true},
                    {"refusedNew", refused},
                    {"oldPublished", QFileInfo(destination + "/project.edi").isFile()},
                    {"newUnchanged", image(newer).isEmpty()}};
        }
        need(questions.count() == 2, "Both accepted save questions remain separately observable");
        const auto beforeAnswer = state(session);
        if (accident == "old-first") {
            questions.answer(oldRequest, "copy");
            turn();
            const bool preserved = state(session) == beforeAnswer &&
                                   image(destination).isEmpty() && image(newer).isEmpty();
            questions.answer(questions.request(), "linked");
            return {{"serialized", false},
                    {"preserved", preserved},
                    {"newPublished", QFileInfo(newer + "/project.edi").isFile()},
                    {"oldUnchanged", image(destination).isEmpty()}};
        }
        questions.answer(questions.request(), "linked");
        const auto settledProject = [&] {
            const auto* project = session.project();
            return project && !project->saving() && !project->calculating() &&
                   project->viewSettled();
        };
        pumpUntil([&] {
            return settledProject() && QFileInfo(newer + "/project.edi").isFile() &&
                   QFileInfo(session.projectLocation()).canonicalFilePath() ==
                       QFileInfo(newer).canonicalFilePath();
        }, "The newer Save As publishes and settles its adopted project before the old reply");
        const QPointer<ProjectViewModel> afterNewOwner(session.project());
        const auto afterNew = state(session);
        const auto afterNewMode = afterNewOwner->includeDataOnSave();
        const auto afterNewError = session.lastError();
        const auto newBytes = image(newer);
        QSignalSpy published(&session, &Session::localProjectSaved);
        QSignalSpy settled(&session, &Session::deferredSaveSettled);
        const auto sameOwner = [&] {
            return afterNewOwner && session.project() == afterNewOwner.data() &&
                   settledProject() && afterNewOwner->includeDataOnSave() == afterNewMode &&
                   session.lastError() == afterNewError;
        };

        // Let the newer save's ordinary view refresh run on the same live project with no reply.
        turn();
        pumpUntil(settledProject, "The adopted project settles after an event turn without a reply");
        const auto beforeReply = state(session);
        auto expectedWithoutReply = afterNew;
        expectedWithoutReply.insert("shown", beforeReply.value("shown"));
        need(sameOwner() && beforeReply == expectedWithoutReply &&
                 published.isEmpty() && settled.isEmpty() && image(newer) == newBytes &&
                 image(destination).isEmpty(),
             "The no-reply turn can refresh the display but leaves the newer project intact");
        turn();
        need(sameOwner() && state(session) == beforeReply &&
                 published.isEmpty() && settled.isEmpty() && image(newer) == newBytes &&
                 image(destination).isEmpty(),
             "The full live state is stable for an event turn without a reply");

        questions.answer(oldRequest, "copy");
        const bool keptState = sameOwner() && state(session) == beforeReply;
        turn();
        const bool unchanged = keptState && sameOwner() && state(session) == beforeReply &&
                               published.isEmpty() && settled.isEmpty() && image(newer) == newBytes;
        return {{"serialized", false},
                {"preserved", unchanged},
                {"newPublished", QFileInfo(newer + "/project.edi").isFile()},
                {"oldUnchanged", image(destination).isEmpty()}};
    }
    const auto beforeOperation = state(session);
    bool admitted = true;
    if (accident == "close") {
        session.closeProject();
        admitted = session.project() == nullptr;
    } else if (accident == "create") {
        admitted = session.createProject("successor", "Successor project",
                                         input.temp.filePath("successor"));
        settle(session);
    } else if (accident == "open") {
        const auto other = copy(input.input, input.temp.filePath("successor"));
        admitted = session.openProject(QUrl::fromLocalFile(other));
        settle(session);
    } else if (accident == "source") {
        const auto names = QDir(input.data).entryList({"*.dat"}, QDir::Files, QDir::Name);
        // A folder of their own: linked files are refused beside others that are not chosen.
        const QDir other(input.temp.filePath("successor-data"));
        need(QDir().mkpath(other.path()), "The replacement data have a folder of their own");
        QList<QUrl> files;
        for (int index = 0; index < 2; ++index) {
            const auto file = other.filePath(names[index]);
            need(QFile::copy(QDir(input.data).filePath(names[index]), file),
                 "The replacement data are measured files too");
            files.append(QUrl::fromLocalFile(file));
        }
        auto* project = session.project();
        QSignalSpy settled(project, &ProjectViewModel::dataLoadSettled);
        const bool started = project->loadDatasets(project->currentExperiment(), files, true, false);
        if (edi_app::wait_for_load_question(*project, started) == edi_app::LoadWait::asking)
            project->applyDataLoadDefaults(false);
        if (started && settled.isEmpty()) settled.wait(10000);
        admitted = !settled.isEmpty() && settled.last().at(1).toBool();
        settle(session);
    } else
        need(false, "The save owner accident is explicitly enumerated");
    if (!admitted) {
        const bool preserved = state(session) == beforeOperation && image(destination).isEmpty();
        questions.answer(oldRequest, "linked");
        return {{"closedByRefusal", true}, {"preserved", preserved}};
    }
    const auto successor = state(session);
    const auto destinationBytes = image(destination);
    questions.answer(oldRequest, "copy");
    turn();
    const bool nothingWritten = image(destination) == destinationBytes;
    const bool preserved = state(session) == successor && nothingWritten;
    if (!session.project()) {
        need(session.openProject(QUrl::fromLocalFile(input.input)),
             "A new owner opens after the close reply was rejected");
        settle(session);
    }
    if (session.project()) {
        session.project()->setIncludeDataOnSave("ask");
        session.saveProjectAs(QUrl::fromLocalFile(destination), false, false);
    }
    return {{"preserved", preserved},
            {"nothingWritten", nothingWritten},
            {"questions", questions.count()}};
}
}  // namespace
