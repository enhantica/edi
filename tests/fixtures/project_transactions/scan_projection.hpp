QJsonObject shownRankCells(ProjectViewModel& view, const QString& name = scanHistoryFirst) {
    auto cells = shownHistory(view, name);
    cells["rankAdvice"] = historyParameter(view, name)
                              .suReason()
                              .contains("cannot be told apart", Qt::CaseInsensitive);
    return cells;
}

QJsonObject heldScanEdit(const QString& source) {
    QTemporaryDir temp;
    need(temp.isValid(), "The projection fixture has a writable project folder");
    const auto root = copy(source, temp.filePath("project"));
    Session session(nullptr);
    need(session.openProject(QUrl::fromLocalFile(root)), "The reader opens the stored scan");
    auto& view = *session.project();
    selectHistory(view, 1);
    const auto before = shownRankCells(view);
    view.setAdjusting(true);
    historyParameter(view, scanHistoryFirst).setValue(29.0);
    pumpUntil([&] { return view.viewSettled() && !view.calculating(); },
              "The requested Analysis projection has settled");
    const auto held = shownRankCells(view);
    view.setAdjusting(false);
    waitHistory(view, 1);
    return {{"before", before}, {"held", held}, {"released", shownRankCells(view)}};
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
    view.setLastError({});
    view.redo();
    observations["redoRefusal"] = view.lastError();
    waitHistory(view, 1);
    observations["undoableAfterRedo"] = view.canUndo();
    observations["redoableAfterRedo"] = view.canRedo();
    observations["redo"] = shownRankCells(view, name);
    if (shared) {
        selectHistory(view, 0);
        observations["otherPoint"] = shownRankCells(view, name);
    }
    return observations;
}

QJsonObject liveIterateCells(const QString& source, bool followed) {
    QTemporaryDir temp;
    need(temp.isValid(), "The live iterate fixture has a writable project folder");
    Session session(nullptr);
    need(session.openProject(QUrl::fromLocalFile(copy(source, temp.filePath("project")))),
         "The project opens with its authored bank rows");
    auto& view = *session.project();
    selectHistory(view, 0);
    const auto observeCells = [&] {
        return QJsonArray{shownRankCells(view), shownRankCells(view, "other.background.1.coef")};
    };
    const auto before = observeCells();
    need(view.prepareScan(false).isEmpty(), "The worker can start over its saved result rows");
    auto& fit = *view.fit();
    fit.setFollowing(false);
    fit.setRunning(true);
    fit.setScanning(true);
    const auto stop = qScopeGuard([&] {
        fit.setScanning(false);
        fit.setRunning(false);
    });
    edi::ParametricIterate iterate;
    iterate.iteration = 1;
    auto& point = iterate.points.emplace_back();
    point.name = view.scanSession()->datasets().files.at(0);
    point.values = {{"experiment.background.1.coef", 31.0}, {"other.background.1.coef", 37.0}};
    view.showParametricIterate(iterate);
    if (followed) {
        // A delivered frame selects the native synchronous projection path.
        view.follow_frame_.emplace(0, edi::FitFrame{});
    }
    view.follow_issuing_ = followed;
    view.viewDataset(0, true);
    view.follow_issuing_ = false;
    const bool synchronous = view.viewSettled();
    pumpUntil([&] { return view.viewSettled() && !view.calculating(); },
              "The iterate's dataset projection settles");
    return {{"before", before}, {"shown", observeCells()}, {"synchronous", synchronous}};
}
