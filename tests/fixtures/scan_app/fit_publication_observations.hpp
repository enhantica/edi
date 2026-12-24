// The owner APIs below are exercised by the real app module on private scan projects.
QJsonObject cached_row_publication(const std::string& path) {
    auto project = edi::load_project(path);
    const auto listed = edi::scan_datasets(project);
    if (listed.files.size() < 2) throw std::runtime_error("two measured files are required");
    const QString file = QString::fromStdString(path + "/analysis/results.csv");
    const QByteArray header(
        "file_path,fit_result.reduced_chi_square,fit_result.success,fit_result.iterations\n");
    const auto cells = [&](std::size_t i, const char* reduced) {
        return std::vector<std::string>{listed.files.at(i), reduced, "True", "3"};
    };
    const auto line = [](const std::vector<std::string>& row) {
        QByteArray bytes;
        for (const auto& field : row) {
            if (!bytes.isEmpty()) bytes += ',';
            bytes += QByteArray::fromStdString(field);
        }
        return bytes + '\n';
    };
    const auto publish = [&](const QByteArray& bytes) {
        const auto destination = std::filesystem::path(file.toStdString());
        auto temporary = destination;
        temporary += ".next";
        std::ofstream output(temporary, std::ios::binary);
        output.write(bytes.constData(), bytes.size());
        output.close();
        if (!output) throw std::runtime_error("cannot write the fixture result set");
        std::filesystem::rename(temporary, destination);
    };
    const auto first = cells(0, "1.25");
    const auto replacement = cells(0, "2.75");
    const auto second = cells(1, "3.75");
    publish(header + line(first));
    edi_app::ScanSession scan(nullptr);
    if (const QString error = scan.load(project); !error.isEmpty())
        throw std::runtime_error(error.toStdString());
    const int a = scan.place(listed.files[0]);
    const bool original = scan.row(project, a) == first;
    publish(header + line(replacement));
    QString refusal;
    try {
        static_cast<void>(scan.row(project, a));
    } catch (const std::invalid_argument& failure) {
        refusal = QString::fromUtf8(failure.what());
    }
    if (const QString error = scan.reindex(project); !error.isEmpty())
        throw std::runtime_error(error.toStdString());
    const bool relisted = scan.row(project, a) == replacement;
    QFile output(file);
    if (!output.open(QIODevice::Append) || output.write(line(second)) != line(second).size())
        throw std::runtime_error("cannot append the second event's row");
    output.close();
    QString append_error;
    const int b = scan.addRow(project, second, "chi_converged", append_error);
    return {{"original", original},
            {"refusal", refusal},
            {"relisted", relisted},
            {"appendError", append_error},
            {"live", b >= 0 && scan.row(project, b) == second}};
}

QJsonObject scan_pass_undo(const std::string& path) {
    {
        auto view = load(path);
        const auto stopped = run(*view, "stopped-prefix", 1);
        if (stopped.value("completed").toInt() != 1)
            throw std::runtime_error("the app must leave exactly one fitted row for Continue");
    }
    auto view = load(path);
    const auto continued = run(*view, "continue-pass", 0);
    const QJsonObject prior = result_files(path);
    const auto refit = run(*view, "new-pass", 0);
    if (view->canUndo()) view->undo();
    return {{"continued", continued}, {"refit", refit}, {"restored", result_files(path) == prior}};
}

class BatchStarts {
   public:
    BatchStarts() { crysta::set_scan_file_start_observer(record); }
    ~BatchStarts() { crysta::set_scan_file_start_observer(nullptr); }

    QJsonObject take() {
        const std::lock_guard lock(mutex);
        QJsonObject result;
        result.swap(observed);
        return result;
    }

   private:
    static inline std::mutex mutex;
    static inline QJsonObject observed;

    static void record(const std::string& file,
                       const std::vector<std::pair<std::string, double>>& values) {
        const std::lock_guard lock(mutex);
        for (const auto& [name, value] : values) {
            if (name == "zeta.linked_structure.phase.scale") {
                const auto leaf = std::filesystem::path(file).filename().string();
                observed[QString::fromStdString(leaf)] = value;
            }
        }
    }
};

QJsonObject sequential_batch_app(const std::string& path, const std::string& control,
                                 const std::string& chained) {
    // Main's run option governs its predecessor batches. The comparison input saves no width.
    edi::set_cores_for_fitting(8);
    BatchStarts starts;
    {
        const crysta::threading::ScopedScanWorkers batches(8);
        const crysta::threading::ScopedThreadCount threads(8);
        auto project = crysta::load_project(control);
        crysta::fit_project(project);
    }
    const auto batch_starts = starts.take();
    {
        const crysta::threading::ScopedScanWorkers one(1);
        const crysta::threading::ScopedThreadCount threads(8);
        auto project = crysta::load_project(chained);
        crysta::fit_project(project);
    }
    const auto chain_starts = starts.take();
    auto view = load(path);
    view->analysis()->setParallelFits(QStringLiteral("8"));
    settled(*view);
    const auto observed = run(*view, "app-batches", 0);
    return {{"run", observed},
            {"chosen", view->analysis()->parallelFits()},
            {"appStarts", starts.take()},
            {"batchStarts", batch_starts},
            {"chainStarts", chain_starts},
            {"app", QString::fromUtf8(contents(path, "analysis/results.csv"))},
            {"reference", QString::fromUtf8(contents(control, "analysis/results.csv"))},
            {"chain", QString::fromUtf8(contents(chained, "analysis/results.csv"))}};
}

QJsonObject joint_round_history(const std::string& path) {
    auto project = edi::load_project(path);
    edi::set_cores_for_fitting(1);
    QJsonArray emitted, saved, order;
    const auto outcome = project.fit_parametric(
        {}, {}, {}, [&](const edi::ScanFileRecord&) { order.append(QStringLiteral("row")); }, {},
        {},
        [&](const edi::ParametricIterate& accepted) {
            if (accepted.iteration > 0) {
                emitted.append(QJsonArray{accepted.iteration, accepted.reduced_chi_square});
                order.append(QStringLiteral("step"));
            }
        });
    for (const auto& value : outcome.iterations_history) {
        saved.append(QJsonArray{value.iteration, value.reduced_chi_square});
    }
    return {{"emitted", emitted},
            {"saved", saved},
            {"order", order},
            {"iterations", outcome.iterations}};
}

QJsonObject affinity_cores() {
    QQmlEngine engine;
    edi_app::configure_engine(engine);
    QQmlComponent component(&engine);
    component.setData(R"qml(import QtQml
import edi.app
QtObject {
    readonly property int cores: ApplicationInfo.engineThreadsMaximum
    readonly property int automatic: ApplicationInfo.engineThreadsAuto
    readonly property string choices: JSON.stringify(ApplicationInfo.engineThreadsChoices(cores, 0))
    readonly property string labels: JSON.stringify(ApplicationInfo.engineThreadsLabels(cores, automatic, 0))
})qml",
                      QUrl("qrc:/affinity-cores.qml"));
    const std::unique_ptr<QObject> observed(component.create());
    if (observed == nullptr) throw std::runtime_error(component.errorString().toStdString());
    return {
        {"count", observed->property("cores").toInt()},
        {"automatic", observed->property("automatic").toInt()},
        {"choices", QJsonDocument::fromJson(observed->property("choices").toByteArray()).array()},
        {"labels", QJsonDocument::fromJson(observed->property("labels").toByteArray()).array()}};
}

QJsonObject joint_live_slice(const std::string& path, bool d_spacing) {
    auto view = load(path);
    const auto listed = edi::scan_datasets(view->project());
    if (listed.files.empty()) throw std::runtime_error("the chart witness needs a Joint point");
    view->setCurrentExperimentIndex(0);
    view->setCurrentBank(1);
    QObject chart;
    auto* selected = view->currentExperiment();
    selected->showChart(&chart, true);
    const auto axis = d_spacing ? edi::PatternAxis::DSpacing : edi::PatternAxis::Native;
    if (d_spacing) selected->setChartAxis(&chart, axis);
    if (!settled(*view)) throw std::runtime_error("the selected bank must settle before Fit");
    const std::string bank = selected->name().toStdString();
    QJsonArray expected, actual;
    std::string shown_point;
    int iteration = 0, emitted = 0;
    bool shown_while_fitting = false;
    observe_live_frame = true;
    iterate_sink = [&](edi_app::ProjectViewModel& owner, const edi::ParametricIterate& frame) {
        if (&owner != view.get() || frame.iteration <= 0 || !expected.isEmpty()) return;
        const int shown = owner.currentExperimentIndex();
        if (shown < 0 || shown >= static_cast<int>(listed.files.size())) return;
        // The first Independent round can move Follow to another point before the coupled frame.
        // Hold the actual shown point of this accepted frame, as well as the selected bank.
        shown_point = listed.files.at(static_cast<std::size_t>(shown));
        for (const auto& point : frame.points) {
            if (point.name != shown_point || point.experiments.size() < 2 ||
                point.offsets.size() != point.experiments.size())
                continue;
            const auto found = std::find(point.experiments.begin(), point.experiments.end(), bank);
            if (found == point.experiments.end() || found == point.experiments.begin()) continue;
            const auto column = static_cast<std::size_t>(found - point.experiments.begin());
            const auto start = point.offsets[column];
            const auto stop =
                column + 1 == point.offsets.size() ? point.grid.size() : point.offsets[column + 1];
            for (auto i = start; i < stop; ++i) {
                // Alpha's authored wavelength is 1.27 Å. A two-theta grid
                // ascends as d decreases, so traverse it in reverse on d.
                const auto at = d_spacing ? stop - 1 - (i - start) : i;
                const double x = point.grid.at(at);
                constexpr double radians_per_half_degree = std::numbers::pi / 360.0;
                const double abscissa =
                    d_spacing ? 1.27 / (2 * std::sin(x * radians_per_half_degree)) : x;
                expected.append(QJsonArray{abscissa, point.calculated.at(at)});
            }
            iteration = frame.iteration;
            ++emitted;
            until(
                [&] {
                    if (!owner.fit()->running() || !owner.followReady() ||
                        owner.currentExperimentIndex() != shown ||
                        std::filesystem::exists(std::filesystem::path(path) /
                                                "analysis/results.csv"))
                        return false;
                    const auto& source = owner.currentExperiment()->patternSource(axis);
                    if (!source.x || !source.calc || source.x->size() != source.calc->size())
                        return false;
                    QJsonArray displayed;
                    for (std::size_t i = 0; i < source.x->size(); ++i) {
                        displayed.append(QJsonArray{source.x->at(i), source.calc->at(i)});
                    }
                    actual = displayed;
                    if (actual.size() != expected.size()) return false;
                    for (qsizetype i = 0; i < actual.size(); ++i) {
                        const auto shown = actual[i].toArray();
                        const auto wanted = expected[i].toArray();
                        if (std::abs(shown[0].toDouble() - wanted[0].toDouble()) > 1e-10 ||
                            shown[1].toDouble() != wanted[1].toDouble())
                            return false;
                    }
                    shown_while_fitting = true;
                    return true;
                },
                800);
            live_frame_rendered.release();
            return;
        }
    };
    const auto observed = run(*view, "live-joint-slice", 0);
    iterate_sink = {};
    observe_live_frame = false;
    return {{"entered", observed["entered"]}, {"bank", QString::fromStdString(bank)},
            {"iteration", iteration},         {"emitted", emitted},
            {"point", QString::fromStdString(shown_point)}, {"expected", expected},           {"actual", actual},
            {"live", shown_while_fitting}};
}


QJsonObject scan_result_publication(const std::string& path, const std::string& action) {
    auto project = edi::load_project(path);
    edi_app::ScanSession session(nullptr);
    const auto analysis = std::filesystem::path(path) / "analysis";
    std::string error;
    bool reached = false;
    if (action == "restore-run") {
        const auto kept = analysis / ".edi-set-aside" / "earlier-run";
        reached = std::filesystem::is_regular_file(kept / "scan-run.json");
        error = session.restoreRunFile(project, kept.string()).toStdString();
    } else {
        edi_app::ScanSession::Cleared taken;
        error = session.clearFiles(project, taken).toStdString();
        reached = error.empty() &&
                  std::ranges::any_of(taken.files, [](const auto& file) {
                      return std::filesystem::path(file.first).filename() == "results.csv";
                  }) &&
                  !std::filesystem::exists(analysis / "results.csv");
        if (reached && action == "undo-reset") {
            error = session.putBack(project, taken).toStdString();
            reached = error.empty();
        }
        if (reached && action == "reset") {
            reached = std::filesystem::exists(std::filesystem::path(taken.aside) / "results.csv");
        }
    }
    return {{"reached", reached}, {"error", QString::fromStdString(error)},
            {"results", QString::fromUtf8(contents(path, "analysis/results.csv"))},
            {"run", QString::fromUtf8(contents(path, "analysis/scan-run.json"))}};
}

void replace_scan_state(const std::string& path, const char* file) {
    const auto source = std::filesystem::path(path) / "analysis" / file;
    auto temporary = source;
    temporary += ".replacement";
    const auto relative = std::string("analysis/") + file;
    const auto original = contents(path, relative.c_str()).toStdString();
    std::string bytes = original;
    if (std::string_view(file) == "scan-notes.csv") {
        bytes = "file_path,negative_points,skipped_dataset,refusal\n"
                "scan/T050K_b5.xy,1,False,\n";
    } else if (std::string_view(file) == "scan-run.json") {
        auto record = QJsonDocument::fromJson(QByteArray::fromStdString(original)).object();
        if (!record.contains("seconds"))
            throw std::runtime_error("the run-record witness needs completed fit provenance");
        record["seconds"] = 12345.6789;
        bytes = QJsonDocument(record).toJson(QJsonDocument::Compact).toStdString();
    } else {
        // Keep the table valid. Change the first row's last agreement value.
        const auto header_end = bytes.find('\n');
        const auto row_end = bytes.find('\n', header_end + 1);
        const auto column = bytes.rfind(',', row_end);
        if (header_end == std::string::npos || row_end == std::string::npos ||
            column <= header_end || column == std::string::npos)
            throw std::runtime_error("the replacement needs a completed bank row");
        bytes.replace(column + 1, row_end - column - 1, "0.12345678901234567");
    }
    if (bytes == original) throw std::runtime_error("the new generation must change");
    std::ofstream next(temporary, std::ios::binary);
    next << bytes;
    next.close();
    if (!next) throw std::runtime_error("cannot stage the replacement scan generation");
    std::filesystem::rename(temporary, source);
}

QJsonObject save_generation(const std::string& path, const std::string& scenario) {
    edi_app::Session session(nullptr);
    auto* view = loadOwned(session, path);
    const auto first = run(*view, "fit-to-index", 0);
    const auto point_table = std::filesystem::path(path) / "analysis/results.csv";
    const auto previous = contents(path, "analysis/results.csv");
    if (!first.value("entered").toBool() || !first.value("ended").toBool() || previous.isEmpty())
        throw std::runtime_error("the generation witness needs indexed fitted results");
    const auto first_publication = std::filesystem::last_write_time(point_table);
    bool replaced = false;
    const auto change = [&](const char* file) {
        replace_scan_state(path, file);
        replaced = true;
    };
    QJsonObject second;
    if (scenario == "identical") {
        second = run(*view, "repeat-identical-fit", 0);
    } else if (scenario == "bank") {
        change("results_experiments.csv");
    } else if (scenario == "notes") {
        change("scan-notes.csv");
    } else if (scenario == "staging") {
        stage_copy_action = [&] { change("results_experiments.csv"); };
    }
    const bool republished = std::filesystem::last_write_time(point_table) != first_publication;
    const std::string destination = path + "-saved";
    const auto error = saveOwned(session, destination);
    stage_copy_action = {};
    const auto datasets = [](const QString& table) {
        QStringList names;
        for (const QString& line : table.split('\n')) names.append(line.section(',', 0, 0));
        return names;
    };
    return {{"error", error},
            {"republished", republished},
            {"replaced", replaced},
            {"sameDatasets",
             datasets(contents(path, "analysis/results.csv")) == datasets(previous)},
            {"sameRows", contents(path, "analysis/results.csv") == previous},
            {"written", std::filesystem::exists(destination + "/analysis/results.csv")},
            {"second", second}};
}


QJsonObject bounded_scan_save(const std::string& path, const std::string& route,
                              const char* file) {
    edi_app::Session session(nullptr);
    auto* view = loadOwned(session, path);
    const auto fitted = run(*view, "fit-before-bounded-save", 0);
    if (!fitted.value("entered").toBool() || !fitted.value("ended").toBool() ||
        contents(path, "analysis/results.csv").isEmpty())
        throw std::runtime_error("the bounded save witness needs the app's own fitted generation");
    // The first save, and in the adoption route an immediate second save, must accept edi's writes.
    const auto owned = saveOwned(session, path, true);
    const std::string destination = path + "-saved";
    const bool adopt = route == "save-after-save-as";
    QString adopted, clean;
    if (adopt) {
        adopted = saveOwned(session, destination);
        if (adopted.isEmpty()) clean = saveOwned(session, destination, true);
    }
    if (!owned.isEmpty() || !adopted.isEmpty() || !clean.isEmpty()) {
        return {{"ownSaveError", owned}, {"adoptionError", adopted}, {"cleanSaveError", clean}};
    }
    const std::string active_path = adopt ? destination : path;
    const std::string relative = std::string("analysis/") + file;
    replace_scan_state(active_path, file);
    const auto changed = contents(active_path, relative.c_str());
    const auto refusal = saveOwned(session, destination, adopt);
    return {{"ownSaveError", owned}, {"adoptionError", adopted}, {"cleanSaveError", clean},
            {"refusal", refusal},
            {"unchanged", contents(active_path, relative.c_str()) == changed},
            {"hasSaveAsOutput", std::filesystem::exists(destination)}};
}

QJsonObject scan_terminal_transfer(const std::string& path, bool fail) {
    auto project = edi::load_project(path);
    const auto tables = [&] {
        return std::array{contents(path, "analysis/results.csv"),
                          contents(path, "analysis/results_experiments.csv")};
    };
    const auto initial = tables();
    if (!initial.front().isEmpty())
        throw std::runtime_error("a terminal-transfer run starts before any result is published");
    auto at_transfer = initial;
    int transfers = 0;
    transfer_action = [&] {
        ++transfers;
        at_transfer = tables();
        if (fail) throw std::runtime_error("fixture transfer failure");
    };
    std::ostringstream diagnostics;
    struct RestoreDiagnostics {
        std::streambuf* saved;
        ~RestoreDiagnostics() { std::cerr.rdbuf(saved); }
    } restore{std::cerr.rdbuf(diagnostics.rdbuf())};
    QJsonObject observed;
    try {
        const auto outcome = [&]() -> edi::FitResultBase {
            if (project.fitting_mode == "joint") return project.fit_parametric();
            if (project.fitting_mode == "independent") return project.fit_independent();
            return project.fit_sequential();
        }();
        observed["outcome"] = QJsonObject{
            {"status", static_cast<int>(outcome.status)}, {"converged", outcome.converged},
            {"mode", QString::fromStdString(outcome.mode)}, {"iterations", outcome.iterations},
            {"chi", outcome.reduced_chi_square}, {"rwp", outcome.rwp},
            {"descent", QString::fromStdString(outcome.descent)},
            {"history", static_cast<int>(outcome.iterations_history.size())},
            {"historyUnavailable", [](const auto& result) {
                 if constexpr (requires { result.history_unavailable; })
                     return result.history_unavailable;
                 return false;  // The reviewed baseline predates the explicit flag.
             }(outcome)}};
    } catch (const std::exception& error) {
        observed["threw"] = error.what();
    }
    transfer_action = {};
    observed["warning"] = QString::fromStdString(diagnostics.str());
    observed["transfers"] = transfers;
    observed["pointTablePublished"] = !at_transfer.front().isEmpty();
    observed["bankTablePublished"] = !at_transfer.back().isEmpty();
    observed["keptPublication"] = at_transfer == tables();
    return observed;
}


QJsonObject scan_save_after_staging(const std::string& path, const std::string& route) {
    edi_app::Session session(nullptr);
    auto* view = loadOwned(session, path);
    const auto fitted = run(*view, "fit-before-staging", 0);
    if (!fitted.value("entered").toBool() || !fitted.value("ended").toBool() ||
        contents(path, "analysis/scan-run.json").isEmpty())
        throw std::runtime_error("the staged Save witness requires an app-owned run summary");
    if (route == "browser") {
        const auto first = edi_app::scan_contract_browser_save(session);
        return {{"browser", first}, {"secondBrowser", edi_app::scan_contract_browser_save(session)}};
    }
    if (route == "changed-run") {
        replace_scan_state(path, "scan-run.json");
        const auto at_replacement = contents(path, "analysis/scan-run.json");
        const auto first = saveOwned(session, path, true);
        const bool preserved = contents(path, "analysis/scan-run.json") == at_replacement;
        const auto second = saveOwned(session, path, true);
        const auto saved = QJsonDocument::fromJson(contents(path, "analysis/scan-run.json"));
        return {{"first", first}, {"preserved", preserved}, {"repeat", second},
                {"seconds", saved.object().value("seconds")}};
    }
    const bool fail = route == "failed-stage";
    const std::string destination = path + (fail ? "-blocked.zip" : "-copy");
    bool entered_staging = false;
    if (fail) {
        stage_copy_action = [&] {
            entered_staging = true;
            // An archive cannot replace a directory. Create it only after
            // the real Save Copy has already admitted staging.
            std::filesystem::create_directory(destination);
            std::ofstream(std::filesystem::path(destination) / "blocker") << "foreign";
        };
    }
    const bool copied = session.saveProjectAs(
        QUrl::fromLocalFile(QString::fromStdString(destination)), fail, true);
    stage_copy_action = {};
    const auto first_error = session.lastError();
    const bool source_still_open = session.project()->path() == QString::fromStdString(path);
    const bool copy_has_summary =
        std::filesystem::is_regular_file(destination + "/analysis/scan-run.json");
    return {{"copied", copied}, {"error", first_error}, {"enteredStaging", entered_staging},
            {"copyHasSummary", copy_has_summary}, {"sourceStillOpen", source_still_open},
            {"repeat", saveOwned(session, path, true)}};
}

QJsonObject scan_same_value_reedit(const std::string& path) {
    auto project = edi::load_project(path);
    edi::set_cores_for_fitting(1);
    constexpr auto coordinate = "zeta.linked_structure.phase.scale";
    constexpr double edit = 0.95;
    const auto listed = edi::scan_datasets(project);
    if (listed.files.size() != 2)
        throw std::runtime_error("the edit removal witness needs exactly two measured files");
    auto& pending = project.sequential_fit.starts;
    for (const auto& file : listed.files) {
        edi::ParametricFitStart start;
        start.point = file;
        start.parameter_unique_name = coordinate;
        start.value = edit;
        pending.push_back(std::move(start));
    }
    const auto old = pending[1]->serial;
    std::uint64_t replacement = 0;
    BatchStarts observed;
    project.fit_sequential({}, {}, {}, [&](const auto&) {
        if (replacement != 0) return;
        replacement = edi::next_fit_start_serial();
        pending[1]->serial = replacement;  // same point, label and numeric value, new edit
    });
    const auto initial = observed.take();
    const auto prior = contents(path, "analysis/results.csv");
    const bool kept_newer = std::any_of(pending.begin(), pending.end(), [&](const auto& row) {
        return row->serial == replacement && row->value.get() == edit;
    });
    project.fit_sequential();
    return {{"newer", replacement != 0 && replacement != old && kept_newer},
            {"before", initial}, {"results", QString::fromUtf8(prior)},
            {"next", observed.take()},
            {"afterResults", QString::fromUtf8(contents(path, "analysis/results.csv"))}};
}
