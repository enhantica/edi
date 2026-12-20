bool recoveryEvent(const std::function<bool()>& ready, int timeout) {
    if (ready()) return true;
    QEventLoop loop;
    QTimer check;
    QObject::connect(&check, &QTimer::timeout, &loop, [&] {
        if (ready()) loop.quit();
    });
    check.start(20);
    QTimer::singleShot(timeout, &loop, &QEventLoop::quit);
    loop.exec();
    return ready();
}

QString completeRecoveryProject() {
    const QDir recovery(edi_app::app_local_data_location() + QStringLiteral("/recovery"));
    for (const auto& entry : recovery.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const auto project = recovery.filePath(entry + QStringLiteral("/project"));
        if (QFileInfo::exists(project + QStringLiteral("/project.edi"))) return project;
    }
    return {};
}

QObject* recoveryChoice(QObject& window, const QString& text) {
    for (auto* popup : window.findChildren<QObject*>()) {
        if (!popup->property("opened").toBool()) continue;
        QMap<QString, QObject*> choices;
        for (auto* control : popup->findChildren<QObject*>()) {
            if (control->property("visible").toBool())
                choices[control->property("text").toString()] = control;
        }
        if (choices.contains("Open") && choices.contains("Discard") && choices.contains("Not now"))
            return choices.value(text);
    }
    return nullptr;
}

void desktopRecovery(const QString& mode, const QString& root) {
    QQmlEngine engine;
    edi_app::configure_engine(engine);
    QQmlComponent component(&engine);
    component.loadFromModule("edi.app", "Main");
    std::unique_ptr<QObject> window(component.create());
    need(bool(window), qPrintable(component.errorString()));
    window->setProperty("visible", true);
    auto* session = engine.singletonInstance<Session*>("edi.app", "Session");
    need(bool(session), "The desktop recovery case uses the ordinary Session singleton");
    if (mode == "write") {
        need(session->startUntitledProject(), "The desktop Session starts an untitled project");
        need(session->project()->createStructure(), "The untitled project receives a real structure");
        session->project()->currentStructure()->cell()->lengthA()->setValue(7.125);
        session->project()->setTitle("Recovered neutron work");
        settle(*session);
        need(session->keep_timer_ &&
                 QMetaObject::invokeMethod(session->keep_timer_, "timeout", Qt::DirectConnection),
             "The desktop edit reaches the actual autosave timer");
        need(recoveryEvent([] { return !completeRecoveryProject().isEmpty(); }, 6000),
             "Desktop autosave must publish a complete project folder");
        std::cout << "DESKTOP_RECOVERY " << completeRecoveryProject().toStdString() << std::endl;
        QEventLoop hold;
        QTimer::singleShot(15000, &hold, &QEventLoop::quit);
        hold.exec();
    } else {
        const auto button = [&] { return recoveryChoice(*window, mode == "discard" ? "Discard" : "Open"); };
        const bool offered = recoveryEvent([&] { return button() != nullptr; }, 2500);
        std::cout << "DESKTOP_OFFER " << (offered ? "yes" : "no") << std::endl;
        if (mode == "locked") {
            need(!offered, "A second desktop process cannot offer a recovery copy held by its owner");
        } else {
            need(offered && QMetaObject::invokeMethod(button(), "clicked"),
                 "The desktop startup dialog must offer its recovery copy and execute the chosen action");
            if (mode == "discard") {
                need(recoveryEvent([] { return completeRecoveryProject().isEmpty(); }, 4000),
                     "Discard removes the published recovery project");
            } else {
                need(recoveryEvent([&] { return session->hasProject() && session->untitled(); }, 4000),
                     "Open recovers a genuine untitled project");
                settle(*session);
                const auto& project = session->project()->project();
                need(session->project()->modified() && !session->project()->canUndo(),
                     "The recovered project is modified and opens with empty history");
                need(project.structures.size() == 1 && project.structure().cell.length_a.value.get() == 7.125,
                     "Reopening a desktop recovery preserves its complete authored model");
                need(session->project()->title() == "Recovered neutron work",
                     "Reopening a desktop recovery preserves the authored title");
                if (mode == "save") {
                    const QString destination = QDir(root).filePath(QStringLiteral("named"));
                    const auto id = session->beginUntitled(QStringLiteral("save"));
                    need(id > 0 && session->acceptUntitled(id, "named", "", destination,
                                                          "Recovered neutron work", "", false),
                         "The recovered project takes its first named Save");
                    need(recoveryEvent([&] {
                             return !session->untitled() && completeRecoveryProject().isEmpty() &&
                                    QFileInfo::exists(destination + QStringLiteral("/project.edi"));
                         }, 4000), "A published named Save removes its recovery entry");
                }
            }
        }
    }
    window->setProperty("quitting", true);
    window->setProperty("visible", false);
}
