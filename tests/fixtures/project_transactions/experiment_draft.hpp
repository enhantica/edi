QJsonArray experimentNames(const edi::Project& project) {
    QJsonArray names;
    for (const auto& experiment : project.experiments)
        names.append(QString::fromStdString(experiment->name.value()));
    return names;
}

// The production window with its real Create experiment dialog, whose choices stay outside the project until Create.
struct CreateWindow {
    QQmlEngine engine;
    Session* session = nullptr;
    std::unique_ptr<QObject> window;
    QObject* dialog = nullptr;

    CreateWindow() {
        edi_app::configure_engine(engine);
        session = engine.singletonInstance<Session*>("edi.app", "Session");
        need(session, "The window works on the ordinary Session singleton");
    }
    ~CreateWindow() { holdDraftBrowser = false; }

    static QVariant evaluate(QObject* scope, const QString& expression) {
        QQmlExpression command(qmlContext(scope), scope, expression);
        const auto value = command.evaluate();
        need(!command.hasError(), qPrintable(command.error().toString()));
        return value;
    }
    void show() {
        QQmlComponent component(&engine);
        component.loadFromModule("edi.app", "Main");
        window.reset(component.create());
        need(bool(window), qPrintable(component.errorString()));
        window->setProperty("visible", true);
        evaluate(window.get(), "AppState.open(AppState.Page.Experiment)");
        evaluate(window.get(), "Preferences.askDataLoadOptions = true");
    }
    void openCreate() {
        QObject* create = nullptr;
        need(recoveryEvent([&] {
            create = window->findChild<QObject*>("experiments.create");
            return create && create->property("enabled").toBool();
        }, 20000), "The Experiment page exposes its Create button");
        need(QMetaObject::invokeMethod(create, "clicked"), "The ordinary Create button opens its dialog");
        need(recoveryEvent([&] {
            dialog = window->findChild<QObject*>("experiments.createDialog");
            return dialog && dialog->property("opened").toBool();
        }, 20000), "The ordinary Create button has opened the real dialog");
    }
    void openChooser() {
        holdDraftBrowser = browser;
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
        if (browser)
            need(chooserRequest() == heldDraftChooser, "The browser has a real file request of the open dialog");
        else
            need(recoveryEvent([&] { return fileDialog() != nullptr; }, 6000), "The desktop opens the real file chooser");
    }
    int chooserRequest() const {
        const auto* group = window->findChild<QObject*>("group.experiments");
        need(group, "The Experiments group holds the browser's file request");
        return group->property("webRequest").toInt();
    }
    QObject* fileDialog() const {
        for (auto* object : window->findChildren<QObject*>())
            if (object->inherits("QQuickFileDialog") && object->property("visible").toBool()) return object;
        return nullptr;
    }
    void replyInBrowser(const QString& path) {
        auto* files = engine.singletonInstance<WebFiles*>("edi.app", "WebFiles");
        need(files, "The production experiment page is listening to browser file replies");
        emit files->filesOpened(heldDraftChooser, {QUrl::fromLocalFile(path)});
    }
    void chooseData(const QString& path) {
        openChooser();
        if (browser) {
            replyInBrowser(path);
        } else {
            auto* chooser = fileDialog();
            need(chooser && chooser->setProperty("selectedFile", QUrl::fromLocalFile(path)) &&
                     QMetaObject::invokeMethod(chooser, "accepted", Qt::DirectConnection),
                 "The real file chooser delivers the measured file");
            QMetaObject::invokeMethod(chooser, "close", Qt::DirectConnection);
        }
        auto* question = window->findChild<QObject*>("dataLoad.options");
        need(question && recoveryEvent([&] { return question->property("opened").toBool(); }, 10000),
             "The measured file reaches its real load question");
        for (const QString& name : {QStringLiteral("dataLoad.background"), QStringLiteral("dataLoad.scale")}) {
            auto* choice = question->findChild<QObject*>(name);
            need(choice && choice->setProperty("checked", false), "The tiny authored pattern needs no automatic estimates");
        }
        need(QMetaObject::invokeMethod(question, "accept"), "The user answers the real options dialog");
        const auto* shown = window->findChild<QObject*>("experiments.createDialog.dataPath");
        need(shown && recoveryEvent([&] { return shown->property("fullText").toString().endsWith(QFileInfo(path).fileName()); }, 10000),
             "Create experiment shows the chosen measured file");
    }
    void cancel() {
        need(QMetaObject::invokeMethod(dialog, "reject"), "The real Create dialog receives Cancel");
        need(recoveryEvent([&] { return !dialog->property("visible").toBool(); }, 6000), "Cancel closes Create experiment");
    }
};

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
    CreateWindow app;
    Session& session = *app.session;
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

    const auto path = temp.filePath("collected-only.xye");
    QFile input(path);
    need(input.open(QIODevice::WriteOnly) && input.write("20 10 1\n30 12 1\n40 11 1\n50 10 1\n") > 0,
         "The collected input contains four authored measurements");
    input.close();
    app.show();
    settle(session);
    need(session.project() == project, "Showing the window keeps the opened project");

    if (!checkpointMode.isEmpty()) {
        const auto older = checkpointMode == "older" ? checkpoint() : QJsonObject{};
        project->setTitle("Last edit before Create");
        app.openCreate();
        app.chooseData(path);
        settle(session);
        const auto during = checkpoint();
        need(app.dialog->property("opened").toBool(), "The checkpoint was taken while Create experiment was still open");
        return {{"older", older}, {"during", during}};
    }

    const auto before = checkpoint();
    app.openCreate();
    settle(session);
    const auto afterDialog = checkpoint();
    app.chooseData(path);
    const auto afterData = checkpoint();
    app.cancel();
    project->setTitle("Work after Cancel");
    settle(session);
    const auto afterCancel = checkpoint();
    QJsonObject saved;
    if (!web) {
        app.openCreate();
        app.chooseData(path);
        const auto destination = temp.filePath("explicit-save");
        need(session.saveProjectAs(QUrl::fromLocalFile(destination), false, false), qPrintable(session.lastError()));
        need(recoveryEvent([&] { return !project->modified(); }, 6000), "The save behind the open dialog ends");
        const auto disk = edi::load_project(destination.toStdString(), edi::ProjectLoadMode::Construction);
        saved = {{"names", experimentNames(disk)}, {"title", QString::fromStdString(disk.metadata.title)}};
        need(app.dialog->property("opened").toBool(), "Saving leaves Create experiment open");
    }
    return {{"before", before}, {"dialog", afterDialog}, {"loaded", afterData}, {"cancelled", afterCancel}, {"saved", saved}};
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

// A browser may answer a file request after Create experiment was cancelled.
QJsonObject lateBrowserReply(const QString& source) {
    QTemporaryDir temp;
    browser = true;
    jobs.clear();
    CreateWindow app;
    need(app.session->openProject(QUrl::fromLocalFile(copy(source, temp.filePath("input")))),
         "The late reply starts with a real, saved project");
    settle(*app.session);
    auto* owner = app.session->project();
    owner->setTitle("Accepted work before Create");
    app.show();
    settle(*app.session);
    app.openCreate();
    app.openChooser();
    app.cancel();
    const auto late = temp.filePath("late.edi");
    QFile input(source + "/experiments/bank.edi");
    QFile reply(late);
    need(input.open(QIODevice::ReadOnly) && reply.open(QIODevice::WriteOnly),
         "The delayed reply is an independently identifiable experiment file");
    need(reply.write(input.readAll().replace("data_bank\n", "data_late\n")) > 0,
         "A reply misrouted to experiment import would add the late experiment");
    reply.close();
    app.replyInBrowser(late);
    turn();
    settle(*app.session);
    auto* open = app.session->project();
    return {{"sameProject", open == owner},
            {"names", open ? experimentNames(open->project()) : QJsonArray{}},
            {"title", open ? open->title() : QString{}},
            {"dialogClosed", !app.dialog->property("visible").toBool()},
            {"requestCleared", app.chooserRequest() == 0}};
}
