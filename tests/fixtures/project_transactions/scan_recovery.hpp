constexpr auto scanRecoveryFirst = "experiment.background.1.coef";
constexpr auto scanRecoverySecond = "experiment.background.2.coef";

ParameterItem& recoveryParameter(ProjectViewModel& view, const QString& name) {
    auto* item = view.parameterNamed(name);
    need(item, "The shown experiment exposes the authored coefficient in Analysis");
    return *item;
}

QJsonObject shownRecoveryCells(ProjectViewModel& view) {
    auto& item = recoveryParameter(view, scanRecoveryFirst);
    bool numeric = false;
    const auto start = item.startText().toDouble(&numeric);
    return {{"index", view.currentDatasetIndex()},
            {"value", item.value()},
            {"start", numeric ? QJsonValue(start) : QJsonValue()},
            {"su", item.hasUncertainty() ? QJsonValue(item.uncertainty()) : QJsonValue()}};
}

QJsonObject recoveredScanCells(const edi::Project& recovered) {
    need(recovered.experiment().background_terms.size() == 2,
         "The recovered project has both authored coefficients");
    const auto& coefficient = recovered.experiment().background_terms[0]->coef;
    const auto& start = coefficient.start_value.get();
    const auto& su = coefficient.uncertainty.get();
    return {{"value", coefficient.value.get()},
            {"start", start ? QJsonValue(*start) : QJsonValue()},
            {"su", su ? QJsonValue(*su) : QJsonValue()}};
}

void waitRecoveryPoint(ProjectViewModel& view) {
    pumpUntil(
        [&] {
            return view.currentDatasetIndex() == 1 && view.readyForEdit() && !view.calculating();
        },
        "The non-template dataset and its calculation settle before recovery writes");
}

QJsonObject recoverScanTemplate(const QString& source, const QString& route) {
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
    view.setCurrentExperimentIndex(1);
    waitRecoveryPoint(view);
    need(view.scanTemplate() && view.templateIndex() == 0,
         "Recovery is requested while a different dataset from the template is shown");
    view.setTitle("Kept from the selected point");
    recoveryParameter(view, scanRecoverySecond).setValue(9.5);
    waitRecoveryPoint(view);
    need(view.modified(), "The open project has unsaved work for the recovery writer");
    const auto shown = shownRecoveryCells(view);
    const double pending = recoveryParameter(view, scanRecoverySecond).value();
    const auto originalRows = image(root).value("analysis/results.csv");
    need(!originalRows.isEmpty(), "The input has a separately inspectable result table");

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
    return {{"shown", shown},
            {"pending", pending},
            {"recovered", recoveredScanCells(recovered)},
            {"recoveredSecond", recovered.experiment().background_terms[1]->coef.value.get()},
            {"title", QString::fromStdString(recovered.metadata.title)},
            {"scanRowsRetained", image(snapshot).value("analysis/results.csv") == originalRows}};
}

QJsonObject recoverFitScopeTwice(const QString& source) {
    QTemporaryDir temp;
    need(temp.isValid(), "The fit-scope recovery probe has an isolated data directory");
    browser = false;
    WebStorage::instance()->usable_ = false;
    QString input = copy(source, temp.filePath("input"));
    QJsonArray witnesses;
    for (int generation = 1; generation <= 2; ++generation) {
        const auto label = QString::number(generation);
        qputenv("EDI_APP_DATA_DIR", temp.filePath("settings-" + label).toUtf8());
        Session session(nullptr);
        need(session.openProject(QUrl::fromLocalFile(input)),
             "The desktop opens the saved ownership transition before recovery");
        need(session.setUntitled(true), "The recovered project is eligible for the recovery writer");
        auto& view = *session.project();
        pumpUntil([&] { return view.readyForEdit() && !view.calculating(); },
                  "The loaded project settles before editing its title");
        view.setTitle("Recovery ownership " + label);
        need(view.modified(), "The real recovery timer has unsaved work to preserve");
        need(QMetaObject::invokeMethod(session.recovery_timer_, "timeout", Qt::DirectConnection),
             "The desktop recovery timer dispatches the existing writer");
        pumpUntil(
            [&] {
                return session.recovery_ && session.recovery_->idle() &&
                       QFileInfo::exists(session.recovery_->project() + "/project.edi");
            },
            "The recovery writer publishes a complete project");
        input = copy(session.recovery_->project(), temp.filePath("saved-" + label));
        auto reopened = edi::load_project(input.toStdString());
        reopened.refresh_calculated_pattern();
        QString refusal;
        try {
            (void)edi::experiment_csv(reopened, 0);
        } catch (const std::exception& error) {
            refusal = QString::fromStdString(error.what());
        }
        const auto& outcome = reopened.fit_result;
        witnesses.append(QJsonObject{
            {"scanDeclared", reopened.sequential_fit.declared()},
            {"exit", QString::fromStdString(outcome.exit_reason)},
            {"rwp", outcome.prof_wr_factor ? QJsonValue(*outcome.prof_wr_factor) : QJsonValue()},
            {"refusal", refusal},
        });
    }
    return {{"opened", witnesses}};
}
