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
    const bool preserve = route.startsWith("preserve-");
    browser = route == "late-browser" || route == "preserve-browser";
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
    if (browser || preserve) {
        evaluate(window.get(), "AppState.open(AppState.Page.Experiment)");
        QObject* create = nullptr;
        need(recoveryEvent([&] {
            create = window->findChild<QObject*>("experiments.create");
            return create && create->property("enabled").toBool();
        }, 20000), "The Experiment page exposes its Create button");
        need(QMetaObject::invokeMethod(create, "clicked"), "The ordinary Create button opens its dialog");
        QObject* dialog = nullptr;
        need(recoveryEvent([&] {
            dialog = window->findChild<QObject*>("experiments.createDialog");
            return dialog != nullptr;
        }, 20000), "The ordinary Create button has opened the real dialog");
        const QPointer<QObject> group(window->findChild<QObject*>("group.experiments"));
        if (browser) {
            // The dialog's contents are built after the dialog itself.
            QObject* button = nullptr;
            need(recoveryEvent([&] {
                button = window->findChild<QObject*>("experiments.createDialog.loadData");
                return button != nullptr;
            }, 10000) && QMetaObject::invokeMethod(button, "clicked"), "Create opens its own data source menu");
            QObject* menu = nullptr;
            need(recoveryEvent([&] {
                menu = window->findChild<QObject*>("experiments.load.dataMenu");
                return menu != nullptr;
            }, 10000), "The live Create menu routes data files");
            evaluate(menu, "filesChosen(families)");
            need(group && group->property("webRequest").toInt() == heldDraftChooser && owner->draftExperiment(),
                 "The browser boundary has a real file request for the live draft");
        }
        if (preserve) {
            const bool reading = route == "preserve-read";
            const auto path = QUrl::fromLocalFile(temp.filePath("draft-observations.xye"));
            QFile input(path.toLocalFile());
            const QByteArray points = "40 17 1\n44 19 1\n48 23 1\n52 31 1\n";
            need(input.open(QIODevice::WriteOnly) && input.write(points) == points.size(),
                 "The chooser reply contains four independently authored powder observations");
            input.close();
            evaluate(window.get(), "Preferences.askDataLoadOptions = true");
            auto* question = window->findChild<QObject*>("dataLoad.options");
            need(question, "The real window owns the data load options dialog");
            const ReadReleaseGuard releaseWorker;
            int request = 0;
            if (!browser) {
                need(owner->beginExperimentDraft(), "The real Create dialog starts its working draft");
                settle(*session);
                if (reading) {
                    std::lock_guard lock(readMutex);
                    holdRead = true;
                    readEntered = false;
                    readReleased = false;
                }
                need(owner->loadDataStored(owner->draftExperiment(), path, {}, true),
                     "The local measurement starts through the actual draft loader");
                request = owner->startedDataLoad();
                need(request > 0, "The actual loader assigned a request identity");
                if (reading) {
                    pumpUntil([] {
                        std::lock_guard lock(readMutex);
                        return readEntered;
                    }, "The worker reaches the real measurement reader before Cancel");
                } else {
                    need(recoveryEvent([&] {
                        return owner->dataLoadQuestion().active && question->property("opened").toBool();
                    }, 6000), "The actual data options dialog is open before Cancel");
                }
            }

            const QString wavelength = "instrument.setup_wavelength";
            const auto supplyWavelength = [&] {
                evaluate(question, "checkEssential('instrument.setup_wavelength', '1.54')");
                need(question->property("acceptable").toBool(),
                     "The authored wavelength answers the draft's real data question");
            };
            if (!browser && !reading) supplyWavelength();
            const auto originalQuestion = owner->dataLoadQuestion();
            const QPointer<ExperimentViewModel> draft(owner->draftExperiment());
            need(draft, "The file operation belongs to the shown draft");
            const auto draftPlace = owner->draft_->first;
            QSignalSpy settled(owner, &ProjectViewModel::dataLoadSettled);
            const QString reason = "The draft result record cannot be read back";
            owner->record_unsettled_ = reason;
            need(QMetaObject::invokeMethod(dialog, "reject"), "The real Create dialog receives Cancel");
            need(recoveryEvent([&] { return dialog->property("opened").toBool(); }, 6000),
                 "Create stays available when its rollback is refused");
            need(session->project() == owner && draft && owner->draftExperiment() == draft.data(),
                 "The refused rollback must keep the original project's exact draft object");
            need(owner->lastError().contains(reason), "The failed rollback surfaces its authored refusal");
            need(settled.isEmpty(), "Cancel cannot settle or replace the live request on a refused rollback");
            if (browser) {
                need(group && group->property("webRequest").toInt() == heldDraftChooser,
                     "Cancel keeps the browser chooser's original request and draft purpose");
            } else {
                need(owner->loadingData() && owner->startedDataLoad() == request,
                     "Cancel keeps the original local load live");
                need(owner->dataLoadQuestion() == originalQuestion &&
                         question->property("opened").toBool() == originalQuestion.active,
                     "Cancel keeps the exact current question and whether its dialog is open");
            }

            owner->record_unsettled_.clear();
            if (reading) releaseRead();
            if (browser) {
                auto* chooser = engine.singletonInstance<WebFiles*>("edi.app", "WebFiles");
                need(chooser, "The actual browser file boundary can deliver its held reply");
                emit chooser->filesOpened(heldDraftChooser, {path});
                need(recoveryEvent([&] { return owner->startedDataLoad() > 0; }, 6000),
                     "The original browser reply starts a measurement load on the surviving draft");
                request = owner->startedDataLoad();
            }
            need(recoveryEvent([&] {
                return owner->dataLoadQuestion().active && question->property("opened").toBool();
            }, 6000), "The same load reaches or retains its open options question");
            if (browser || reading) {
                supplyWavelength();
            } else {
                need(evaluate(question, "essentialTexts['" + wavelength + "']").toString() == "1.54",
                     "The same options dialog keeps the user's wavelength through the refused rollback");
            }
            for (const QString& name : {QStringLiteral("dataLoad.background"), QStringLiteral("dataLoad.scale")}) {
                auto* choice = question->findChild<QObject*>(name);
                need(choice && choice->setProperty("checked", false), "The tiny authored pattern needs no automatic estimates");
            }
            need(QMetaObject::invokeMethod(question, "accept"), "The user answers the real options dialog");
            need(recoveryEvent([&] { return !settled.isEmpty(); }, 10000),
                 "The original load reports its actual terminal outcome");
            need(settled.size() == 1 && settled.first().at(0).toInt() == request &&
                     settled.first().at(1).toBool(),
                 "The original load completes exactly once and applies the data");
            // Loading gives the project a new experiment object in the draft's place, so the place is compared.
            need(owner->draftExperiment() && owner->draft_->first == draftPlace &&
                     owner->project_->experiments.size() == draftPlace + 1,
                 "The measured file lands in the open draft, and no other experiment is added");
            need(owner->draftExperiment()->experiment() == owner->project_->experiments[draftPlace].get(),
                 "The project shows the experiment the file was loaded into as the draft");
            need(owner->draftDataCount() == 1,
                 qPrintable(QStringLiteral("The draft lists its one measured file, not %1").arg(owner->draftDataCount())));
            return {{"draftFile", QFileInfo(owner->draftDataFile()).fileName()},
                    {"draftCount", owner->draftDataCount()}, {"completed", int(settled.size())}};
        }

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
