void replaceProjectionFile(const QString& name, const QByteArray& bytes) {
    QSaveFile file(name);
    need(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit(),
         "The independent result generation is published as a whole file");
}

QByteArray projectionFixture(const QString& root, const QString& name) {
    QFile file(root + "/" + name);
    need(file.open(QIODevice::ReadOnly), "The authored result generation is readable");
    return file.readAll();
}

void waitProjection(ProjectViewModel& view) {
    pumpUntil([&] { return view.viewSettled() && !view.calculating(); },
              "The requested Analysis projection has settled");
}

int namedHistoryDataset(const ProjectViewModel& view) {
    const auto* scan = view.scanSession();
    return scan ? scan->place(scan->run().single_file) : -1;
}

QJsonObject runProjection(const QString& source, const QString& event) {
    QTemporaryDir temp;
    need(temp.isValid(), "The run publishes into a private fixture folder");
    const auto root = copy(source, temp.filePath("project"));
    Session session(nullptr);
    need(session.openProject(QUrl::fromLocalFile(root)),
         "The scan opens before its standalone fit");
    auto& view = *session.project();
    fitHistoryPoint(view, 1);
    const auto accepted = shownHistory(view);
    const auto table = root + "/analysis/results.csv";

    if (event == "legacy" || event == "legacy-single-record" || event == "unnamed-with-rows" ||
        event == "malformed" || event == "external-run-record") {
        need(session.save(), "The standalone fit publishes a saved template and run record");
        waitHistory(view, 1);
        const auto record = root + "/analysis/scan-run.json";
        need(QFileInfo::exists(record), "Normal Save publishes the named standalone fit");
        if (event == "external-run-record") {
            auto outside =
                QJsonDocument::fromJson(projectionFixture(root, "analysis/scan-run.json"))
                    .object();
            outside["last"] = "scan";
            outside.remove("single_file");
            outside.remove("first");
            replaceProjectionFile(record, QJsonDocument(outside).toJson());
            view.reloadScanResults();
            waitHistory(view, 1);
            return {{"accepted", accepted},
                    {"named", namedHistoryDataset(view)},
                    {"shown", shownHistory(view)}};
        }
        session.closeProject();
        if (event == "legacy" || event == "unnamed-with-rows") {
            need(QFile::remove(record), "The compatibility fixture opens without a run record");
        } else if (event == "legacy-single-record") {
            auto earlier =
                QJsonDocument::fromJson(projectionFixture(root, "analysis/scan-run.json"))
                    .object();
            earlier.remove("single_file");
            replaceProjectionFile(record, QJsonDocument(earlier).toJson());
        } else {
            replaceProjectionFile(record, "{");
        }
        if (event == "legacy" || event == "legacy-single-record")
            need(!QFileInfo::exists(table) || QFile::remove(table),
                 "The legacy standalone fixture has no scan table");
        need(session.openProject(QUrl::fromLocalFile(root)),
             "The historical fixture really reopens");
        auto& next = *session.project();
        selectHistory(next, 0);
        const auto onTemplate = shownHistory(next);
        selectHistory(next, 1);
        return {
            {"accepted", accepted}, {"templateView", onTemplate}, {"other", shownHistory(next)}};
    }

    view.analysis()->setFittingMode("sequential");
    waitHistory(view, 1);
    need(namedHistoryDataset(view) == 1, "Selecting a scan mode leaves the named fit in place");
    const bool continuing = event == "continue-widened";
    need(view.prepareScan(!continuing).isEmpty(),
         "The actual scan owner prepares the requested pass");
    need(view.scanAdmitted().isEmpty(),
         "The scan owner admits the pass before any result is published");
    view.fit()->setFollowing(false);
    if (event == "stopped-before-write") {
        need(!view.scanProcessed() && !QFileInfo::exists(table),
             "The cancelled worker has published no scan row");
        view.settleScan();
        (void)view.scanEnded(edi::FitStatus::CANCELLED, 0, {});
        turn();
        waitHistory(view, 1);
        return {{"accepted", accepted},
                {"shown", shownHistory(view)},
                {"named", namedHistoryDataset(view)},
                {"scanProcessed", view.scanProcessed()}};
    }

    const auto generation = projectionFixture(source, "published.csv");
    auto* scan = view.scanSession();
    const auto oldWidth = scan->index().header.size();
    replaceProjectionFile(table, generation);
    edi::ScanFileRecord eventRow;
    eventRow.file_name = "p1.xy";
    eventRow.converged = true;
    eventRow.reduced_chi_square = 1.7;
    eventRow.iterations = 1;
    eventRow.completed_at = std::chrono::steady_clock::now();
    for (const auto& cell : generation.trimmed().split('\n').last().split(','))
        eventRow.cells.push_back(cell.toStdString());
    need(!continuing || eventRow.cells.size() > oldWidth,
         "The Continue event widens the header while an older run record is still on disk");
    view.fit()->filesCompleted({eventRow});
    waitProjection(view);
    need(edi::scan_row_fitted(scan->index(), 1),
         "The production file completion admits the published row");
    const auto during = shownHistory(view);
    const int namedDuring = namedHistoryDataset(view);
    view.settleScan();
    (void)view.scanEnded(edi::FitStatus::CANCELLED, 0, {});
    turn();
    waitHistory(view, 1);
    const auto after = shownHistory(view);
    selectHistory(view, 0);
    return {{"accepted", accepted},
            {"during", during},
            {"after", after},
            {"namedDuring", namedDuring},
            {"namedAfter", namedHistoryDataset(view)},
            {"templateView", shownHistory(view)},
            {"template", historyCells(view.savedModel())},
            {"templateHasRow", edi::scan_row_fitted(scan->index(), 0)}};
}

QJsonObject shownRankCells(ProjectViewModel& view, const QString& name = scanHistoryFirst) {
    auto cells = shownHistory(view, name);
    cells["rankAdvice"] = historyParameter(view, name)
                              .suReason()
                              .contains("cannot be told apart", Qt::CaseInsensitive);
    return cells;
}

QJsonObject refreshedProjection(const QString& source, const QString& event) {
    QTemporaryDir temp;
    need(temp.isValid(), "The projection fixture has a writable project folder");
    const auto root = copy(source, temp.filePath("project"));
    Session session(nullptr);
    need(session.openProject(QUrl::fromLocalFile(root)), "The reader opens the stored scan");
    auto& view = *session.project();
    const bool bank = event == "bank-replaced";
    const int index = bank ? 2 : 1;
    selectHistory(view, index);
    const auto table = root + "/analysis/results.csv";
    const auto original = projectionFixture(root, "analysis/results.csv");
    const auto before = shownRankCells(view);
    QJsonObject observations{{"before", before}};
    if (event == "read-refused") {
        const auto measured = root + "/scan/p1.xy";
        const auto unavailable = temp.filePath("held.xy");
        need(QFile::rename(measured, unavailable),
             "The selected file goes missing only during the attempted read");
        replaceProjectionFile(table, projectionFixture(source, "published.csv"));
        need(view.scan_session_->reindex(view.project()).isEmpty(),
             "The replacement row itself passes the index");
        view.viewDatasetNow(index, true);
        waitProjection(view);
        need(!view.lastError().isEmpty(),
             "The requested replacement could not be read into Analysis");
        observations["interim"] = shownRankCells(view);
        need(QFile::rename(unavailable, measured),
             "The same requested dataset becomes readable again");
        view.reloadScanResults();
    } else if (event == "live-error") {
        need(view.prepareScan(false).isEmpty(), "The fitted row remains while the worker starts");
        QObject chart;
        auto& experiment = *view.currentExperiment();
        experiment.setChartShown(&chart, true);
        const auto closeChart = qScopeGuard([&] { experiment.setChartShown(&chart, false); });
        auto& fit = *view.fit();
        fit.setFollowing(false);
        fit.setRunning(true);
        fit.setScanning(true);
        edi::ParametricIterate iterate;
        iterate.iteration = 1;
        auto& point = iterate.points.emplace_back();
        point.name = "p1.xy";
        point.values.emplace("experiment.background.1.coef", 31.0);
        view.showParametricIterate(iterate);
        waitProjection(view);
        observations["interim"] = shownRankCells(view);
        FitViewModel::ScanEnding ending;
        ending.status = edi::FitStatus::ERROR;
        ending.refusal = "The fixture worker refused after a provisional iterate";
        fit.scanEnded(ending);
        observations["sameMain"] = projectionFixture(root, "analysis/results.csv") == original;
    } else if (bank) {
        const auto second = QStringLiteral("other.background.1.coef");
        observations["bankBefore"] = shownRankCells(view, second);
        replaceProjectionFile(root + "/analysis/results_experiments.csv",
                              projectionFixture(source, "published-banks.csv"));
        view.reloadScanResults();
        waitProjection(view);
        observations["sameMain"] = projectionFixture(root, "analysis/results.csv") == original;
        observations["bankAfter"] = shownRankCells(view, second);
    } else {
        view.setAdjusting(true);
        historyParameter(view, scanHistoryFirst).setValue(29.0);
        waitProjection(view);
        observations["interim"] = shownRankCells(view);
        replaceProjectionFile(table, projectionFixture(source, "published.csv"));
        view.reloadScanResults();
        waitProjection(view);
        observations["refreshed"] = shownRankCells(view);
        need(session.save(), "The actual Save is admitted while the dataset edit is held");
        waitProjection(view);
        observations["saved"] = shownRankCells(view);
        view.setAdjusting(false);
    }
    turn();
    waitHistory(view, index);
    observations["after"] = shownRankCells(view);
    return observations;
}

QJsonObject foreignRankProjection(const QString& source, const QString& cell) {
    QTemporaryDir temp;
    need(temp.isValid(), "The rank scope fixture has an isolated project");
    Session session(nullptr);
    need(session.openProject(QUrl::fromLocalFile(copy(source, temp.filePath("project")))),
         "The scan opens with its own results");
    auto& view = *session.project();
    fitHistoryPoint(view, 1);
    const auto owning = shownRankCells(view);
    selectHistory(view, 0);
    const auto before = shownRankCells(view);
    if (cell == "pending") {
        historyParameter(view, scanHistoryFirst).setValue(29.0);
        waitHistory(view, 0);
        view.viewDataset(0, true);
        waitHistory(view, 0);
    }
    return {{"owning", owning}, {"before", before}, {"shown", shownRankCells(view)}};
}

QJsonObject pendingScanHistory(const QString& source, const QString& kind) {
    QTemporaryDir temp;
    need(temp.isValid(), "Pending history has an isolated project folder");
    Session session(nullptr);
    need(session.openProject(QUrl::fromLocalFile(copy(source, temp.filePath("project")))),
         "The scan opens before editing its shown result");
    auto& view = *session.project();
    const bool shared = kind == "shared";
    const auto name =
        shared ? QStringLiteral("structure.cell.length_a") : QString::fromLatin1(scanHistoryFirst);
    if (shared) {
        selectHistory(view, 1);
        need(historyParameter(view, name).isShared(),
             "The fitted cell is the authored shared parameter");
    } else {
        fitHistoryPoint(view, 1);
    }

    QJsonObject observations{{"before", shownRankCells(view, name)}};
    historyParameter(view, name).setValue(shared ? 4.23 : 29.0);
    // Sample the publisher's cells in this turn, before even pumping events.
    observations["immediate"] = shownRankCells(view, name);
    waitHistory(view, 1);
    observations["settled"] = shownRankCells(view, name);
    need(view.canUndo(), "The point-start edit is admitted as an ordinary history step");
    view.undo();
    waitHistory(view, 1);
    observations["undo"] = shownRankCells(view, name);
    need(view.canRedo(), "Undo exposes the same point-start edit to Redo");
    view.redo();
    waitHistory(view, 1);
    observations["redo"] = shownRankCells(view, name);
    if (shared) {
        selectHistory(view, 0);
        observations["otherPoint"] = shownRankCells(view, name);
    }
    return observations;
}

QJsonObject intensityScanPreflight(const QString& source, const QStringList& route) {
    QTemporaryDir temp;
    need(temp.isValid(), "The preflight exercise has an isolated project folder");
    const auto root = copy(source, temp.filePath("project"));
    Session session(nullptr);
    need(session.openProject(QUrl::fromLocalFile(root)), "The partial scan opens for Continue");
    auto& view = *session.project();
    selectHistory(view, 2);
    const auto& intensities = view.project().experiment().extracted_intensities;
    need(intensities.size() == 1 && intensities[0]->f_squared.value.get() == 8.0,
         "The shown point initially holds its own extracted value");
    auto& fit = *view.fit();
    if (route[1] == "fit")
        need(fit.available() && !fit.replacesResults(),
             "Continue is ready and does not ask to replace existing rows");
    const auto before = image(root);
    const bool counts = route[2] == "counts";
    const auto file = counts ? QStringLiteral("results_intensity_counts.csv")
                             : QStringLiteral("results_intensities.csv");
    const auto name = "analysis/" + file;
    const auto path = root + "/" + name;
    if (route[3] == "removed")
        need(QFile::remove(path), "Only the selected extraction file is removed");
    else {
        auto bytes = projectionFixture(root, name);
        if (counts)
            bytes.replace("p2,experiment,structure,1\n", "p2,experiment,structure,2\n");
        else
            bytes.replace(",8,0.3\n", ",800,0.3\n");
        need(bytes != before.value(name), "The replacement differs from the indexed file");
        replaceProjectionFile(path, bytes);
    }
    auto unchanged = before;
    auto published = image(root);
    unchanged.remove(name);
    published.remove(name);
    need(unchanged == published, "The external writer only changes the selected extraction file");
    const auto externallyPublished = image(root);

    QString refusal;
    bool admitted = false;
    if (route[1] == "save") {
        admitted = session.save();
        refusal = session.lastError();
    } else {
        const auto connection = QObject::connect(&fit, &FitViewModel::refused, &session,
                                                 [&](const QString& error) { refusal = error; });
        fit.start();
        admitted = fit.running();
        QObject::disconnect(connection);
    }
    if (fit.running()) fit.cancel();
    if (!admitted) waitProjection(view);
    const auto& shown = view.project().experiment().extracted_intensities;
    return {
        {"file", file},
        {"refusal", refusal},
        {"admitted", admitted},
        {"bytesKept", image(root) == externallyPublished},
        {"selected", view.currentDatasetIndex()},
        {"shown", shown.size() == 1 ? QJsonValue(shown[0]->f_squared.value.get()) : QJsonValue()}};
}

QJsonObject externalStandaloneWriter(const QString& root) {
    Session session(nullptr);
    need(session.openProject(QUrl::fromLocalFile(root)),
         "The separate app opens the same saved project");
    auto& view = *session.project();
    fitHistoryPoint(view, 1);
    return shownHistory(view);
}

QJsonObject externalStandaloneReader(const QString& source) {
    QTemporaryDir temp;
    need(temp.isValid(), "Both processes use the same isolated project folder");
    const auto root = copy(source, temp.filePath("project"));
    Session session(nullptr);
    need(session.openProject(QUrl::fromLocalFile(root)), "The first app opens the scan");
    fitHistoryPoint(*session.project(), 0);
    need(session.save(), "The first app saves the fitted inputs paired with file A");
    session.closeProject();
    need(session.openProject(QUrl::fromLocalFile(root)),
         "The first app opens the paired saved result before the other app starts");
    auto& view = *session.project();
    selectHistory(view, 0);
    const auto owner = shownHistory(view);
    const auto prior = image(root);

    // Give each app its own Session singleton and event loop; only the folder is shared.
    QProcess writer;
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("XDG_CONFIG_HOME", temp.filePath("writer-config"));
    environment.insert("EDI_APP_DATA_DIR", temp.filePath("writer-data"));
    writer.setProcessEnvironment(environment);
    writer.start(QCoreApplication::applicationFilePath(),
                 {root, "standalone-fit-external-writer"});
    pumpUntil([&] { return writer.state() == QProcess::NotRunning; },
              "The separate app finishes fitting file B");
    need(writer.error() != QProcess::FailedToStart &&
             writer.exitStatus() == QProcess::NormalExit && writer.exitCode() == 0,
         qPrintable(QString::fromUtf8(writer.readAllStandardError())));
    const auto rows = QJsonDocument::fromJson(writer.readAllStandardOutput()).array();
    need(rows.size() == 1 && rows[0].isObject(), "The other app reports its fitted file");
    const auto afterWriter = image(root);
    const bool templateKept =
        afterWriter.value("analysis/analysis.edi") == prior.value("analysis/analysis.edi") &&
        afterWriter.value("experiments/experiment.edi") ==
            prior.value("experiments/experiment.edi");
    const auto saveRefusal = view.prepareSave();
    waitProjection(view);
    const auto after = shownHistory(view);
    selectHistory(view, 1);
    return {{"owner", owner},
            {"writer", rows[0]},
            {"ownerAfter", after},
            {"otherAfter", shownHistory(view)},
            {"refusal", saveRefusal},
            {"runChanged",
             prior.value("analysis/scan-run.json") != afterWriter.value("analysis/scan-run.json")},
            {"templateKept", templateKept},
            {"scanRowsKept",
             prior.value("analysis/results.csv") == afterWriter.value("analysis/results.csv")}};
}
