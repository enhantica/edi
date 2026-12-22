QJsonObject shownFitRecovery(const QString& source, bool web) {
    QTemporaryDir temp;
    browser = false;
    QString initialCopy;
    if (!web) {
        auto seed = edi_app::RecoveryEntry::create();
        need(bool(seed), "The desktop can create a recovery entry in isolated storage");
        seed->write(edi::load_project(source.toStdString(), edi::ProjectLoadMode::Construction));
        seed->join();
        initialCopy = seed->project();
    }

    std::atomic<int> desktopWrites = 0;
    bool stageEnded = false;
    Session session(nullptr);
    if (web) {
        openBrowserInput(session, source, "folder");
    } else {
        const auto offers = session.recoveryOffers();
        need(offers.size() == 1 && session.openRecovery(offers.front().id),
             "The desktop opens the seeded measurement as an untitled recovered project");
        settle(session);
        need(session.untitled() && session.recovery_,
             "The desktop timer owns the actual untitled recovery entry");
    }
    auto* project = session.project();
    need(project, "The recovery boundary is exercised with a real measured project");
    project->setTitle("Work before the shown fit");
    settle(session);

    QTimer* timer = web ? session.keep_timer_ : session.recovery_timer_;
    need(timer, "The existing edit timer is available for the selected recovery route");
    const auto browserWriteCount = [] {
        return std::count_if(jobs.cbegin(), jobs.cend(), [](const auto& job) {
            return job.action == "write" && job.recovery;
        });
    };
    if (!web)
        session.recovery_->before_put_for_test = [&] { ++desktopWrites; };
    const auto writes = [&]() -> int {
        if (web) return static_cast<int>(browserWriteCount());
        session.recovery_->join();
        return desktopWrites.load();
    };
    const auto tick = [&] {
        timer->stop();
        need(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection),
             "Deliver the actual edit timer at the selected point in the fit");
    };
    const auto releaseBrowser = [&] {
        if (!web) return;
        for (std::size_t i = 0; i < jobs.size(); ++i)
            if (jobs[i].action == "write" && jobs[i].recovery && jobs[i].answer)
                finish(i, true);
    };

    auto* fit = project->fit();
    edi::FitSequenceOptions options;
    options.shown = true;
    options.subset = {"experiment.linked_structures[lbco].scale",
                      "experiment.background[3].intensity"};
    const auto beforeFit = state(session).value("parameters");
    // The actor supplies the shown presentation's hold and controls when to press the next Fit.
    // The Session, timer, fit stages and storage requests below are the app's own.
    project->staged_fit_hold_ = true;
    need(fit->beginStagedSequence(options, 0, [&](const auto&) { stageEnded = true; }),
         "Open the actual staged run before delivering any Fit press");
    need(fit->stagedSequenceOpen() && !fit->running(), "The run is open before the first press");
    const int starting = writes();
    tick();
    const int beforeFirst = writes();
    releaseBrowser();

    bool runningReached = false;
    int duringFirst = -1;
    QObject::connect(fit, &FitViewModel::runningChanged, &session, [&] {
        if (!fit->running() || runningReached) return;
        runningReached = true;
        tick();
        duringFirst = writes();
    });
    need(fit->startStagedFit(0), "Request the first stage's fit");
    need(recoveryEvent([&] { return stageEnded && !fit->running(); }, 12000),
         "The first real fit must end before testing the pause");
    need(runningReached && fit->stagedSequenceOpen() && !fit->stagedSequenceFinished() &&
             fit->stagedInputs().has_value(),
         "The pause is between real stages of a run that still owns the project");
    settle(session);
    need(state(session).value("parameters") != beforeFit,
         "The shown stage leaves a transient candidate in the live project");
    releaseBrowser();
    tick();
    const int between = writes();
    releaseBrowser();

    need(fit->abandonStagedSequence(), "Stop the staged run during its inter-press pause");
    project->staged_fit_hold_ = false;
    settle(session);
    need(!fit->running() && !fit->stagedSequenceOpen(), "Recovery resumes after fitting ends");
    const QString finalTitle = project->title();
    tick();
    const int after = writes();
    QString kept = initialCopy;
    if (web && after > between) {
        for (const auto& job : jobs)
            if (job.action == "write" && job.recovery && job.answer)
                kept = job.root;
    }
    QString recoveredTitle;
    bool sameScience = false;
    if (QFileInfo::exists(kept + "/project.edi")) {
        auto recovered = edi::load_project(kept.toStdString(), edi::ProjectLoadMode::Construction);
        recoveredTitle = QString::fromStdString(recovered.metadata.title);
        auto finalModel = project->project();
        const auto actual = edi::parameter_entries(recovered);
        const auto expected = edi::parameter_entries(finalModel);
        sameScience = actual.size() == expected.size() &&
                      std::equal(actual.begin(), actual.end(), expected.begin(),
                                 [](const auto& a, const auto& b) {
                                     return a.path == b.path &&
                                            static_cast<bool>(a.parameter->free) ==
                                                static_cast<bool>(b.parameter->free) &&
                                            static_cast<double>(a.parameter->value) ==
                                                static_cast<double>(b.parameter->value);
                                 });
    }
    releaseBrowser();
    if (!web)
        session.recovery_->before_put_for_test = {};
    return {{"beforePress", beforeFirst - starting},
            {"duringPress", duringFirst - beforeFirst},
            {"betweenPresses", between - duringFirst},
            {"afterStop", after - between},
            {"finalTitle", finalTitle},
            {"recoveredTitle", recoveredTitle},
            {"sameScience", sameScience}};
}
