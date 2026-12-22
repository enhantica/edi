// Display state and saved state are observed separately because the same point can mask a changed
// template.
constexpr auto scanHistoryFirst = "experiment.background.1.coef";
constexpr auto scanHistorySecond = "experiment.background.2.coef";

QJsonValue historyNumber(const std::optional<double>& value) {
    if (!value) return QJsonValue::Null;
    return std::isnan(*value) ? QJsonValue("nan") : QJsonValue(*value);
}

QJsonObject historyCells(const edi::Project& model) {
    need(model.experiment().background_terms.size() == 2,
         "The model has both authored polynomial terms");
    const auto& coefficient = model.experiment().background_terms[0]->coef;
    return {{"value", coefficient.value.get()},
            {"start", historyNumber(coefficient.start_value.get())},
            {"su", historyNumber(coefficient.uncertainty.get())}};
}

ParameterItem& historyParameter(ProjectViewModel& view, const QString& name) {
    auto* item = view.parameterNamed(name);
    need(item, "The shown experiment's authored background coefficient is exposed in Analysis");
    return *item;
}

QJsonObject shownHistory(ProjectViewModel& view, const QString& name = scanHistoryFirst) {
    auto& item = historyParameter(view, name);
    bool numeric = false;
    const auto displayedSeed = item.startText().toDouble(&numeric);
    return {{"index", view.currentDatasetIndex()},
            {"value", item.value()},
            {"start", numeric ? QJsonValue(displayedSeed) : QJsonValue(QJsonValue::Null)},
            {"su", historyNumber(item.hasUncertainty() ? std::optional<double>(item.uncertainty())
                                                       : std::nullopt)},
            {"undefined", item.suUndefined()}};
}

void waitHistory(ProjectViewModel& view, int index) {
    pumpUntil(
        [&] {
            return view.currentDatasetIndex() == index && view.readyForEdit() &&
                   !view.calculating() && !view.fit()->running();
        },
        "The selected dataset and its calculation must settle");
}

void selectHistory(ProjectViewModel& view, int index) {
    view.setCurrentExperimentIndex(index);
    waitHistory(view, index);
}

void fitHistoryPoint(ProjectViewModel& view, int fitted) {
    selectHistory(view, fitted);
    bool finished = false, adopted = false;
    view.fit()->startNative([&](const edi::FitReport& report, bool presented) {
        adopted = !report.scan && report.adopted() && presented;
        finished = true;
    });
    pumpUntil([&] { return finished; }, "The real standalone fit must finish");
    need(adopted, "The real standalone fit of the chosen dataset must be adopted");
    waitHistory(view, fitted);
    const auto* scan = view.scanSession();
    need(scan && scan->run().last_single && scan->place(scan->run().single_file) == fitted,
         "The scan run record names the actual standalone fit's file");
}

QJsonObject standaloneScanHistory(const QString& source, const QString& operation) {
    QTemporaryDir temp;
    need(temp.isValid(), "The scan history fixture has an isolated project folder");
    const auto root = copy(source, temp.filePath("project"));
    QQmlEngine engine;
    edi_app::configure_engine(engine);
    Session session(nullptr);
    need(session.openProject(QUrl::fromLocalFile(root)),
         "The scan project opens before the separate fit");
    auto& view = *session.project();
    const int fitted = operation == "other-file" ? 0 : 1;
    selectHistory(view, fitted);
    const auto before = shownHistory(view);
    const auto priorRows = image(root).value("analysis/results.csv");
    fitHistoryPoint(view, fitted);
    QJsonObject states{
        {"before", before},
        {"accepted", shownHistory(view)},
        {"owned", historyCells(view.savedModel())},
        {"scanRowsRetained", image(root).value("analysis/results.csv") == priorRows}};
    if (operation == "undo" || operation == "redo") {
        const auto secondFree = [&] { return historyParameter(view, scanHistorySecond).isFree(); };
        need(secondFree(), "The other coefficient starts free");
        historyParameter(view, scanHistorySecond).setFree(false);
        waitHistory(view, fitted);
        need(view.canUndo() && !secondFree(),
             "The ordinary template Free edit is the latest history step");
        view.undo();
        waitHistory(view, fitted);
        need(secondFree() && view.canRedo(), "Undo takes back the Free edit");
        if (operation == "redo") {
            view.redo();
            waitHistory(view, fitted);
            need(!secondFree(), "Redo reapplies the Free edit");
        }
    } else if (operation == "trial") {
        view.fit()->setAssistantBusy(true);
        // Keep the accepted state and trial local to this observer's assistant owner.
        QObject::disconnect(&view, &ProjectViewModel::projectEdited, nullptr, nullptr);
        need(view.fit()->admitAssistantFit(11),
             "The assistant opens a real trial over the accepted standalone fit");
        {
            ProjectViewModel::AssistantEditScope action(&view, 11);
            auto& second = view.assistantProject()->experiment().background_terms[1]->coef;
            need(view.applyRecordedEdit(view.valueEdit(second, 9.5), false).applied,
                 "The assistant's trial changes a different coefficient");
        }
        pumpUntil([&] { return !view.calculating(); }, "The assistant trial's preview completes");
        need(historyParameter(view, scanHistorySecond).value() == 9.5,
             "The attempted value is visible in the open trial");
        need(view.fit()->restoreAccepted(11),
             "Reject restores the accepted fit and its scan run record");
        view.fit()->setAssistantBusy(false);
        waitHistory(view, fitted);
        need(!view.history_.trial_open() &&
                 historyParameter(view, scanHistorySecond).value() != 9.5,
             "The trial is closed and its edit has been discarded");
    } else if (operation == "reopen" || operation == "only-result") {
        need(session.save(), "The standalone fit is saved through the normal project save");
        waitHistory(view, fitted);
        states["saved"] = shownHistory(view);
        session.closeProject();
        need(session.openProject(QUrl::fromLocalFile(root)),
             "The same project reopens after its standalone fit");
        waitHistory(*session.project(), fitted);
    } else {
        selectHistory(view, 1 - fitted);
        if (operation == "reselect") selectHistory(view, fitted);
    }
    states["shown"] = shownHistory(*session.project());
    return states;
}

QJsonObject recoverScanTemplate(const QString& source, const QString& route,
                                bool namedFit = false) {
    QTemporaryDir temp;
    need(temp.isValid(), "The scan recovery fixture has isolated working and recovery folders");
    qputenv("EDI_APP_DATA_DIR", temp.filePath("data").toUtf8());
    browser = route == "browser";
    WebStorage::instance()->usable_ = browser;
    jobs.clear();
    const auto root = copy(source, temp.filePath("project"));
    Session session(nullptr);
    if (browser) {
        session.openWebProject("folder");
        need(jobs.size() == 1, "The browser open reaches the folder chooser");
        finish(0, true, root);
        pumpUntil([&] { return session.hasProject(); },
                  "The browser opens the chosen scan project");
        jobs.clear();
    } else {
        need(session.openProject(QUrl::fromLocalFile(root)), "The desktop opens the scan project");
        need(session.setUntitled(true) && session.untitled(),
             "The desktop project is untitled for its recovery timer");
    }
    auto& view = *session.project();
    selectHistory(view, 1);
    view.setTitle("Kept from the selected point");
    if (namedFit) {
        fitHistoryPoint(view, 1);
        need(!view.scanProcessed(), "No scan row can supply the standalone result in recovery");
    } else {
        historyParameter(view, scanHistorySecond).setValue(9.5);
        waitHistory(view, 1);
    }
    need(view.modified(), "The open project has unsaved work for the recovery writer");
    const auto shown = shownHistory(view);
    const double pending = historyParameter(view, scanHistorySecond).value();
    const auto originalRows = image(root).value("analysis/results.csv");
    need(namedFit || !originalRows.isEmpty(),
         "The input has a separately inspectable result table");

    QString snapshot;
    if (browser) {
        need(QMetaObject::invokeMethod(session.keep_timer_, "timeout", Qt::DirectConnection),
             "The browser recovery timer dispatches the existing writer");
        const auto job = std::find_if(jobs.rbegin(), jobs.rend(), [](const Job& value) {
            return value.action == "write" && value.recovery;
        });
        need(job != jobs.rend() && !job->key.isEmpty(),
             "The browser recovery write reaches the chosen place's storage boundary");
        snapshot = copy(job->root, temp.filePath("recovered"));
        finish(static_cast<std::size_t>(job.base() - jobs.begin() - 1), true);
    } else {
        need(QMetaObject::invokeMethod(session.recovery_timer_, "timeout", Qt::DirectConnection),
             "The desktop recovery timer dispatches the existing writer");
        pumpUntil(
            [&] {
                return session.recovery_ && session.recovery_->idle() &&
                       QFileInfo::exists(session.recovery_->project() + "/project.edi");
            },
            "The desktop recovery writer must publish a complete snapshot");
        snapshot = session.recovery_->project();
    }
    const auto recovered =
        edi::load_project(snapshot.toStdString(), edi::ProjectLoadMode::Construction);
    if (namedFit) {
        const auto run =
            QJsonDocument::fromJson(image(snapshot).value("analysis/scan-run.json")).object();
        const auto reopened = copy(snapshot, temp.filePath("reopened"));
        session.closeProject();
        need(session.openProject(QUrl::fromLocalFile(reopened)),
             "The recovered files open without an additional Save");
        auto& next = *session.project();
        selectHistory(next, 0);
        const auto other = shownHistory(next);
        selectHistory(next, 1);
        return {{"shown", shown},
                {"recovered", historyCells(recovered)},
                {"run", run},
                {"other", other},
                {"reopened", shownHistory(next)},
                {"scanProcessed", next.scanProcessed()}};
    }
    return {{"shown", shown},
            {"pending", pending},
            {"recovered", historyCells(recovered)},
            {"recoveredSecond", recovered.experiment().background_terms[1]->coef.value.get()},
            {"title", QString::fromStdString(recovered.metadata.title)},
            {"scanRowsRetained", image(snapshot).value("analysis/results.csv") == originalRows}};
}

QJsonObject returnScanHistory(const QString& source, const QString& route) {
    QTemporaryDir temp;
    need(temp.isValid(), "Both scan sessions share an isolated project folder");
    const auto root = copy(source, temp.filePath("project"));
    const auto table = root + "/analysis/results.csv";
    const auto staged = temp.filePath("results.csv");
    const auto original = image(root).value("analysis/results.csv");
    need(!original.isEmpty() && QFile::rename(table, staged),
         "The selected dataset can open before the separate scan publishes its results");
    Session session(nullptr);
    need(session.openProject(QUrl::fromLocalFile(root)),
         "The reader opens while the result table is absent");
    auto& view = *session.project();
    selectHistory(view, 1);
    need(view.projected_dataset_ == 1,
         "The reader has actually projected the selected template fallback");
    const auto before = shownHistory(view);

    // Publish and set aside the other writer's results before the reader checks for that
    // generation.
    need(QFile::rename(staged, table), "The separate scan's result bytes are published");
    const auto model = edi::load_project(root.toStdString());
    ScanSession writer(nullptr);
    need(writer.load(model).isEmpty(),
         "The other session reads the results before setting them aside");
    ScanSession::Cleared taken;
    need(writer.clearFiles(model, taken).isEmpty() && taken.held && !taken.files.empty(),
         "The other session holds the real set-aside result files");
    view.takeSetAside();
    need(!view.results_missing_.isEmpty() && view.projected_dataset_ == 1,
         "The ordinary set-aside retry is armed while the same fallback remains projected");
    int reselections = 0;
    const auto watch =
        QObject::connect(&view, &ProjectViewModel::currentDatasetIndexChanged, &view, [&] {
            if (view.currentDatasetIndex() != 1) ++reselections;
        });
    const auto disconnectWatch = qScopeGuard([&] { QObject::disconnect(watch); });
    if (route == "writer")
        need(writer.putBack(model, taken).isEmpty(),
             "The first session aborts and returns the original files");
    taken.held.reset();
    pumpUntil([&] { return view.readyForEdit() && view.fit()->scanFitted() == 2; },
              "The reader's scheduled retry sees both returned fits");
    turn();
    waitHistory(view, 1);
    return {{"template", historyCells(model)},
            {"before", before},
            {"after", shownHistory(view)},
            {"reselections", reselections},
            {"scanRowsRetained", image(root).value("analysis/results.csv") == original}};
}
