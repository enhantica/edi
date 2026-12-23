QJsonArray experimentNames(const edi::Project& project) {
    QJsonArray names;
    for (const auto& experiment : project.experiments)
        names.append(QString::fromStdString(experiment->name.value()));
    return names;
}

QJsonObject draftRecovery(const QString& source, bool web) {
    QTemporaryDir temp;
    browser = false;
    if (!web) {
        auto seed = edi_app::RecoveryEntry::create();
        need(bool(seed), "The desktop can seed an untitled recovery entry");
        seed->write(edi::load_project(source.toStdString(), edi::ProjectLoadMode::Construction));
        seed->join();
    }

    browser = web;
    Session session(nullptr);
    if (web) {
        openBrowserInput(session, source, "folder");
    } else {
        const auto offers = session.recoveryOffers();
        need(offers.size() == 1 && session.openRecovery(offers.front().id),
             "The desktop opens the seeded untitled recovery");
        settle(session);
    }
    auto* project = session.project();
    project->setTitle("Work before Create");
    settle(session);
    const auto timer = web ? session.keep_timer_ : session.recovery_timer_;
    const auto tick = [&] {
        timer->stop();
        need(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection),
             "The edit timer delivers its real recovery callback");
    };
    if (!web)
        need(session.untitled() && session.recovery_, "The untitled project has a desktop recovery entry");
    QString recovered;
    const auto checkpoint = [&]() {
        tick();
        if (web) {
            for (std::size_t i = 0; i < jobs.size(); ++i) {
                if (jobs[i].action != "write" || !jobs[i].recovery || !jobs[i].answer) continue;
                recovered = copy(jobs[i].root, temp.filePath(QStringLiteral("kept-%1").arg(qulonglong(i))));
                finish(i, true);
            }
        } else {
            session.recovery_->join();
            recovered = session.recovery_->project();
        }
        const auto reopened = edi::load_project(recovered.toStdString(), edi::ProjectLoadMode::Construction);
        return QJsonObject{{"names", experimentNames(reopened)},
                           {"title", QString::fromStdString(reopened.metadata.title)}};
    };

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
