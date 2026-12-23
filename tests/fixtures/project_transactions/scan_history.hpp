// Display state and saved state are observed separately because the same point can mask a changed
// template.
constexpr auto scanHistoryFirst = "experiment.background.1.coef";

QJsonValue historyNumber(const std::optional<double>& value) {
    if (!value) return QJsonValue::Null;
    return std::isnan(*value) ? QJsonValue("nan") : QJsonValue(*value);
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
}

QJsonObject standaloneScanHistory(const QString& source) {
    QTemporaryDir temp;
    need(temp.isValid(), "The scan history fixture has an isolated project folder");
    const auto root = copy(source, temp.filePath("project"));
    Session session(nullptr);
    need(session.openProject(QUrl::fromLocalFile(root)),
         "The scan project opens before the separate fit");
    auto& view = *session.project();
    const auto priorRows = image(root).value("analysis/results.csv");
    fitHistoryPoint(view, 0);
    selectHistory(view, 1);
    return {{"shown", shownHistory(view)},
            {"scanRowsRetained", image(root).value("analysis/results.csv") == priorRows}};
}
