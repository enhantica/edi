QJsonArray experimentNames(const edi::Project& project) {
    QJsonArray names;
    for (const auto& experiment : project.experiments)
        names.append(QString::fromStdString(experiment->name.value()));
    return names;
}

QJsonObject draftRecovery(const QString& source, bool web, const QString& checkpointMode = {}) {
    QTemporaryDir temp;
    browser = false;
    if (!web && checkpointMode.isEmpty()) {
        auto seed = edi_app::RecoveryEntry::create();
        need(bool(seed), "The desktop can seed an untitled recovery entry");
        seed->write(edi::load_project(source.toStdString(), edi::ProjectLoadMode::Construction));
        seed->join();
    }

    browser = web;
    Session session(nullptr);
    if (web) {
        openBrowserInput(session, source, "folder");
    } else if (checkpointMode.isEmpty()) {
        const auto offers = session.recoveryOffers();
        need(offers.size() == 1 && session.openRecovery(offers.front().id),
             "The desktop opens the seeded untitled recovery");
        settle(session);
    } else {
        need(session.startUntitledProject(), "The desktop starts work before its first recovery write");
    }
    auto* project = session.project();
    project->setTitle(checkpointMode.isEmpty() ? "Work before Create" : "Older accepted title");
    settle(session);
    const auto timer = web ? session.keep_timer_ : session.recovery_timer_;
    const auto tick = [&] {
        timer->stop();
        need(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection),
             "The edit timer delivers its real recovery callback");
    };
    if (!web) need(session.untitled(), "The desktop recovery case is an untitled project");
    QString recovered;
    const auto checkpoint = [&]() {
        tick();
        if (web) {
            for (std::size_t i = 0; i < jobs.size(); ++i) {
                if (jobs[i].action != "write" || !jobs[i].recovery || !jobs[i].answer) continue;
                recovered = copy(jobs[i].root, temp.filePath(QStringLiteral("kept-%1").arg(qulonglong(i))));
                finish(i, true);
            }
        } else if (session.recovery_) {
            session.recovery_->join();
            recovered = session.recovery_->project();
        }
        if (recovered.isEmpty() || !QFileInfo::exists(recovered + "/project.edi")) return QJsonObject{};
        const auto reopened = edi::load_project(recovered.toStdString(), edi::ProjectLoadMode::Construction);
        return QJsonObject{{"names", experimentNames(reopened)},
                           {"title", QString::fromStdString(reopened.metadata.title)}};
    };

    if (!checkpointMode.isEmpty()) {
        const auto older = checkpointMode == "older" ? checkpoint() : QJsonObject{};
        need(checkpointMode != "first" || (!session.recovery_ && jobs.empty()),
             "The first-copy witness has published no recovery at intake");
        project->setTitle("Last edit before Create");
        need(timer->isActive(), "The last accepted edit still owes its recovery write");
        need(project->beginExperimentDraft() && project->draftExperiment(),
             "The chooser opens a draft before the accepted edit's timer fires");
        settle(session);
        const auto during = checkpoint();
        need(project->draftExperiment() != nullptr, "The checkpoint was taken while the draft was still open");
        return {{"older", older}, {"during", during}};
    }

    const auto before = checkpoint();
    need(project->beginExperimentDraft() && project->draftExperiment(), "Starting Create stages an experiment");
    settle(session);
    const auto afterChooser = checkpoint();
    const auto path = temp.filePath("draft-only.xye");
    QFile input(path);
    need(input.open(QIODevice::WriteOnly) && input.write("20 10 1\n30 12 1\n40 11 1\n50 10 1\n") > 0,
         "The draft-only input contains four authored measurements");
    input.close();
    need(project->loadDataStored(project->draftExperiment(), QUrl::fromLocalFile(path), {}, true),
         "The normal loader starts reading the draft's data");
    need(recoveryEvent([&] { return project->dataLoadQuestion().active || !project->loadingData(); }, 6000),
         "The draft data reaches its question or settles");
    if (project->dataLoadQuestion().active)
        need(project->applyDataLoadDefaults(), "The draft accepts the data question's defaults");
    need(recoveryEvent([&] { return !project->draftWaiting() && project->draftDataCount() == 1; }, 10000),
         "The draft really contains its applied measurement");
    const auto afterData = checkpoint();
    const auto destination = temp.filePath("explicit-save");
    const bool manualSave = session.saveProjectAs(QUrl::fromLocalFile(destination), false, false);
    need(project->finishExperimentDraft(false), "Cancel returns the project to its committed revision");
    project->setTitle("Work after Cancel");
    settle(session);
    const auto afterCancel = checkpoint();
    return {{"before", before},
            {"chooser", afterChooser},
            {"loaded", afterData},
            {"manualSave", manualSave || QFileInfo::exists(destination + "/project.edi")},
            {"cancelled", afterCancel}};
}

QJsonObject saveExperimentOrder(const QString& source) {
    Session session(nullptr);
    need(session.openProject(QUrl::fromLocalFile(source)), "The project opens with the authored experiment order");
    settle(session);
    QJsonArray saves;
    for (const QString& title : {QStringLiteral("First write"), QStringLiteral("Second write")}) {
        session.project()->setTitle(title);
        settle(session);
        need(session.save(), qPrintable(session.lastError()));
        need(recoveryEvent([&] { return !session.project()->modified(); }, 6000),
             "A successful save advances the saved mark");
        QFile record(source + "/project.edi");
        need(record.open(QIODevice::ReadOnly), "The saved project record is readable");
        const QByteArray text = record.readAll();
        const auto disk = edi::load_project(source.toStdString(), edi::ProjectLoadMode::Construction);
        saves.append(QJsonObject{{"names", experimentNames(disk)},
                                 {"title", QString::fromStdString(disk.metadata.title)},
                                 {"orderLoops", int(text.count("_project_experiment.id"))}});
    }
    session.closeProject();
    need(!session.hasProject(), "The saved project closes before reopening");
    need(session.openProject(QUrl::fromLocalFile(source)), "The twice-saved project reopens");
    settle(session);
    return {{"saves", saves}, {"reopenedNames", experimentNames(session.project()->project())}};
}

QJsonObject draftExit(const QString& source, const QString& route) {
    browser = route == "late-browser";
    holdDraftBrowser = browser;
    const auto releaseChooser = qScopeGuard([] { holdDraftBrowser = false; });
    jobs.clear();
    QTemporaryDir temp;
    QQmlEngine engine;
    edi_app::configure_engine(engine);
    QQmlComponent component(&engine);
    component.loadFromModule("edi.app", "Main");
    std::unique_ptr<QObject> window(component.create());
    need(bool(window), qPrintable(component.errorString()));
    window->setProperty("visible", true);
    auto* session = engine.singletonInstance<Session*>("edi.app", "Session");
    need(session && session->openProject(QUrl::fromLocalFile(copy(source, temp.filePath("input")))),
         "The exit witness starts with a real, saved project");
    settle(*session);
    auto* owner = session->project();
    auto* changes = window->findChild<QObject*>("unsavedChanges");
    need(changes, "The real window owns the unsaved-changes question");
    const auto evaluate = [](QObject* scope, const QString& expression) {
        QQmlExpression command(qmlContext(scope), scope, expression);
        const auto value = command.evaluate();
        need(!command.hasError(), qPrintable(command.error().toString()));
        return value;
    };

    owner->setTitle("Accepted work before the draft");
    if (browser) {
        evaluate(window.get(), "AppState.open(AppState.Page.Experiment)");
        QObject* create = nullptr;
        need(recoveryEvent([&] {
            create = window->findChild<QObject*>("experiments.create");
            return create && create->property("enabled").toBool();
        }, 6000), "The Experiment page exposes its Create button");
        need(QMetaObject::invokeMethod(create, "clicked"), "The ordinary Create button opens its dialog");
        auto* button = window->findChild<QObject*>("experiments.createDialog.loadData");
        need(button && QMetaObject::invokeMethod(button, "clicked"), "Create opens its own data source menu");
        auto* menu = window->findChild<QObject*>("experiments.load.dataMenu");
        need(menu, "The live Create menu routes data files");
        evaluate(menu, "filesChosen(families)");
        const QPointer<QObject> group(window->findChild<QObject*>("group.experiments"));
        need(group && group->property("webRequest").toInt() == heldDraftChooser && owner->draftExperiment(),
             "The browser boundary has a real file request for the live draft");
        evaluate(window.get(), "AppState.afterChanges(function() { Session.closeProject(); })");
        need(recoveryEvent([&] { return changes->property("opened").toBool(); }, 6000),
             "The attempted close asks about earlier accepted work");
        need(QMetaObject::invokeMethod(changes, "reject"), "The user abandons the close question");
        const auto late = temp.filePath("late.edi");
        QFile input(source + "/experiments/bank.edi");
        QFile reply(late);
        need(input.open(QIODevice::ReadOnly) && reply.open(QIODevice::WriteOnly),
             "The delayed reply is an independently identifiable experiment file");
        need(reply.write(input.readAll().replace("data_bank\n", "data_late\n")) > 0,
             "A reply misrouted to experiment import would add the late experiment");
        reply.close();
        auto* chooser = engine.singletonInstance<WebFiles*>("edi.app", "WebFiles");
        need(chooser, "The production experiment page is listening to browser file replies");
        emit chooser->filesOpened(heldDraftChooser, {QUrl::fromLocalFile(late)});
        turn();
        settle(*session);
        auto* open = session->project();
        return {{"sameProject", open == owner},
                {"names", open ? experimentNames(open->project()) : QJsonArray{}},
                {"title", open ? open->title() : QString{}},
                {"requestCleared", group && group->property("webRequest").toInt() == 0},
                {"draftCleared", open && !open->draftExperiment()}};
    }

    need(owner->beginExperimentDraft(), "The exit request owns an open Create draft");
    settle(*session);
    const auto draftName = owner->draftExperiment()->name();
    // At the result-record boundary, Undo can be unable to restore a step until its readback is repaired.
    const QString reason = "The draft result record cannot be read back";
    owner->record_unsettled_ = reason;
    QStringList refusals;
    QObject::connect(owner, &ProjectViewModel::refused, window.get(),
                     [&](const QString& message) { refusals.append(message); });
    bool replaced = false;
    if (route == "quit") {
        need(QMetaObject::invokeMethod(window.get(), "close"), "The real window receives the quit request");
    } else if (route == "replace") {
        replaced = session->openProject(QUrl::fromLocalFile(copy(source, temp.filePath("replacement"))));
    } else {
        evaluate(window.get(), "AppState.afterChanges(function() { Session.closeProject(); })");
    }
    turn();
    if (changes->property("visible").toBool())
        need(QMetaObject::invokeMethod(changes, "discarded"), "An offered Discard cannot override a refused rollback");
    turn();
    const bool same = session->project() == owner;
    const auto* draft = same ? owner->draftExperiment() : nullptr;
    if (same) owner->record_unsettled_.clear();
    return {{"sameProject", same},
            {"visible", window->property("visible").toBool()},
            {"quitting", window->property("quitting").toBool()},
            {"replaced", replaced},
            {"keptDraft", draft && draft->name() == draftName},
            {"explained", refusals.join(" ").contains(reason) || session->lastError().contains(reason)}};
}

QJsonObject refusedLinkedDraft(const QString& source, const QString& mode) {
    QTemporaryDir temp;
    Session session(nullptr);
    need(session.openProject(QUrl::fromLocalFile(source)), "The project opens with an unrelated linked bank");
    settle(session);
    auto* project = session.project();
    const auto write = [&](const QString& name, const QByteArray& bytes) {
        const auto path = temp.filePath(name);
        QFile file(path);
        need(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(),
             "The authored fixture file is complete");
        return path;
    };
    const auto load = [&](ExperimentViewModel* experiment, const QString& path, bool shouldLoad) {
        int loadId = 0;
        bool ended = false, accepted = false;
        const auto connection = QObject::connect(project, &ProjectViewModel::dataLoadSettled, project,
            [&](int id, bool loaded) {
                if (id == loadId && id != 0) {
                    accepted = loaded;
                    ended = true;
                }
            });
        const auto disconnect = qScopeGuard([&] { QObject::disconnect(connection); });
        need(project->loadDataStored(experiment, QUrl::fromLocalFile(path), {}, false),
             "The actual linked-data loader starts");
        loadId = project->startedDataLoad();
        need(recoveryEvent([&] { return ended || project->dataLoadQuestion().active; }, 6000),
             "The linked-data load reaches its options or actual outcome");
        if (project->dataLoadQuestion().active)
            need(project->applyDataLoad({}, false, false, false, false),
                 "The data question selects a link without estimating background or scale");
        need(recoveryEvent([&] { return ended; }, 10000) && accepted == shouldLoad,
             "The real linked data load reaches the expected calculation outcome");
        settle(session);
    };
    if (mode == "explicit") {
        project->setIncludeDataOnSave("linked");
        project->setIncludeDataOnSave("all");
    } else if (mode == "earlier-link") {
        const auto earlier = write("earlier.xye", "40 601 1\n44 602 1\n48 603 1\n52 604 1\n");
        load(project->currentExperiment(), earlier, true);
    }
    const auto before = project->includeDataOnSave();
    const auto first = project->project().experiments.front()->data_path;
    need(!first.empty(), "The unrelated bank is actually backed by a link");
    need(project->beginExperimentDraft() && project->draftExperiment(), "The refused load is attempted in Create");
    settle(session);
    const auto instrument = write("offset.prm",
        "INS   BANK  1\nINS   HTYPE   PNCR\nINS  1 ICONS    1.0100    0.0000  500.0000\n"
        "INS  1PRCF      2    5   0.001000\nINS  1PRCF 1   120.0   10.0   280.0    1.4\nINS  1PRCF 2     2.0\n");
    const auto plan = project->planInstrumentLoad(instrument, {1});
    need(plan.error.isEmpty() && plan.sources.size() == 1 &&
             project->loadInstrumentBanks(instrument, {1}, {plan.sources.front().bank}),
         "The valid five-degree offset is installed before the refused linked load");
    settle(session);
    const auto invalid = write("refused.xye", "1.5 31 1\n2.75 32 1\n4.125 33 1\n");
    bool applied = false;
    const auto observation = QObject::connect(project, &ProjectViewModel::draftDataFileChanged, project,
        [&] { applied |= project->draftDataFile() == invalid; });
    load(project->draftExperiment(), invalid, false);
    QObject::disconnect(observation);
    need(applied, "The refused link was briefly installed before calculation refused it");
    const auto afterRefusal = project->includeDataOnSave();
    need(project->finishExperimentDraft(true), "Create keeps the earlier instrument after refusing the link");
    settle(session);
    const auto savedMode = project->includeDataOnSave();
    const auto archive = temp.filePath("saved.zip");
    need(session.saveProjectAs(QUrl::fromLocalFile(archive), true, true), qPrintable(session.lastError()));
    const auto unpack = edi::unpack_project_file(archive.toStdString(), temp.filePath("unpacked").toStdString());
    QFile bank(QString::fromStdString(unpack) + "/experiments/bank.edi");
    need(bank.open(QIODevice::ReadOnly), "The saved archive contains the unrelated bank");
    const auto bytes = bank.readAll();
    QFile created(QString::fromStdString(unpack) + "/experiments/experiment1.edi");
    need(created.open(QIODevice::ReadOnly), "The saved archive contains the experiment kept after refusal");
    const auto createdBytes = created.readAll();
    const bool linked = bytes.contains("_data_source.path");
    bool hasOriginalCounts = false;
    if (!linked) {
        const auto written = edi::load_project(unpack, edi::ProjectLoadMode::Construction);
        const auto& pattern = written.experiments.front()->data;
        if (pattern) {
            const auto& intensities = pattern->intensity_meas.get();
            hasOriginalCounts = intensities.size() == 4 && intensities.front() == 501 && intensities.back() == 504;
        }
    }
    return {{"before", before}, {"afterRefusal", afterRefusal}, {"savedMode", savedMode},
            {"otherLinkRetained", project->project().experiments.front()->data_path == first},
            {"archiveLink", linked},
            {"hasOriginalCounts", hasOriginalCounts},
            {"hasAcceptedLink", bytes.contains("earlier.xye")},
            {"hasRefusedLink", bytes.contains("refused.xye") || createdBytes.contains("refused.xye")}};
}
