#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QUrl>
#include <QtQml>
#include <filesystem>
#include <array>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>

#include "analysis_view_model.hpp"
#include "correlation_view_model.hpp"
#include "edi/io.hpp"
#include "experiment_view_model.hpp"
#include "fit_view_model.hpp"
#include "load_wait.hpp"
#include "project_view_model.hpp"
#include "session.hpp"
#include "neutral_formats.hpp"
#include "structure_view_model.hpp"
Q_IMPORT_QML_PLUGIN(edi_appPlugin)

namespace {
QJsonObject frozen_generated_output(const QString& fixture, const QString& work,
                                    const std::string& kind) {
    const std::filesystem::path source(fixture.toStdString());
    std::ifstream input(source / (kind + "-numeric.table"));
    std::size_t count = 0;
    input >> count;
    if (!input.good() || count < 2 || count > 512)
        throw std::runtime_error("frozen numeric input must name its bounded fitted column count");
    std::vector<std::string> names(count);
    for (auto& name : names) input >> name;
    input >> count;
    if (count != names.size() * (names.size() - 1) / 2)
        throw std::runtime_error("frozen numeric input must retain its complete packed triangle");
    std::vector<double> values;
    for (std::size_t k = 0; k < count; ++k) {
        std::string bits;
        input >> bits;
        values.push_back(std::stod(bits));
    }
    if (!input.good()) throw std::runtime_error("frozen numeric input must supply every fitted double");
    auto table = std::make_shared<edi::CorrelationTable>();
    table->names = std::make_shared<const std::vector<std::string>>(std::move(names));
    table->values = std::make_shared<const std::vector<double>>(std::move(values));
    auto project = edi::load_project((source / (kind + "-input")).string());
    QJsonObject result{{"loadedPairs", static_cast<int>(project.fit_result.correlations.size())}};
    if (kind == "single") {
        for (const auto& row : edi::correlation_rows(*table, ""))
            project.fit_result.correlations.push_back(row);
    } else {
        auto bundle = std::make_shared<edi::ScanFileResult>();
        bundle->correlations = table;
        edi::adopt_scan_file_result(project.fit_result, "all594687.dat", bundle,
                                    project.sequential_fit.template_file);
        result["otherPairs"] = static_cast<int>(project.fit_result.correlations.size());
        edi::adopt_scan_file_result(project.fit_result, project.sequential_fit.template_file,
                                    bundle, project.sequential_fit.template_file);
    }
    result["generatedPairs"] = static_cast<int>(project.fit_result.correlations.size());
    result["numericPairs"] = static_cast<int>(table->values->size());
    edi::save_project_as(project, work.toStdString());
    result["analysis"] = work + "/analysis/analysis.edi";
    return result;
}

template <typename Record>
QJsonObject shared_record_state(const Record& record) {
    if constexpr (requires { record.scan_results; }) {
        QJsonObject files;
        for (const auto& [file, bundle] : record.scan_results) {
            if (!bundle || !bundle->correlations)
                throw std::runtime_error("completed covariance missing");
            const auto table = bundle->correlations;
            QJsonArray labels, coefficients;
            for (const auto& name : *table->names) labels.append(QString::fromStdString(name));
            for (const auto value : *table->values) coefficients.append(value);
            const auto address = [](const auto& pointer) {
                return QString::number(reinterpret_cast<std::uintptr_t>(pointer.get()));
            };
            files[QString::fromStdString(file)] = QJsonObject{{"bundle", address(bundle)},
                                                              {"table", address(table)},
                                                              {"names", address(table->names)},
                                                              {"values", address(table->values)},
                                                              {"labels", labels},
                                                              {"coefficients", coefficients}};
        }
        return {{"compact", true}, {"files", files}};
    } else {
        return {{"compact", false}};
    }
}
QJsonObject shared_order_lifecycle(const QString& fixture, const QString& work) {
    const auto input = std::filesystem::path(work.toStdString()) / "input";
    std::filesystem::copy(fixture.toStdString(), input, std::filesystem::copy_options::recursive);
    auto core = edi::load_project(input.string());
    core.fit_sequential();
    const auto retained = core.fit_result;
    QJsonObject result{{"first", shared_record_state(retained)}};
    auto& terms = core.experiment().background_terms;
    using Rows = std::remove_reference_t<decltype(terms)>;
    std::vector<typename Rows::Ptr> reordered{terms[1], terms[0], terms[2]};
    terms.assign(std::move(reordered));
    for (const auto* file : {"results.csv", "results-provenance.csv", "scan-notes.csv"})
        std::filesystem::remove(input / "analysis" / file);
    core.fit_sequential();
    result["second"] = shared_record_state(core.fit_result);
    result["retained"] = shared_record_state(retained);
    return result;
}
QJsonArray correlation_pairs(const edi::Project& project) {
    QJsonArray result;
    for (const auto& pair : project.fit_result.correlations)
        result.append(
            QJsonObject{{"i", QString::fromStdString(pair->parameter_unique_name_i.value())},
                        {"j", QString::fromStdString(pair->parameter_unique_name_j.value())},
                        {"coefficient", pair->correlation.get()},
                        {"file", QString::fromStdString(pair->file_path.value())}});
    return result;
}
QJsonObject reference_state(const edi::Project& project) {
    QJsonArray aliases, links, textures;
    for (const auto& alias : project.aliases)
        aliases.append(QString::fromStdString(alias->parameter_unique_name.value()));
    for (const auto& bank : project.experiments) {
        for (const auto& row : bank->linked_structures)
            links.append(QString::fromStdString(row->structure_id.value()));
        for (const auto& row : bank->preferred_orientation)
            textures.append(QString::fromStdString(row->structure_id.value()));
    }
    return {{"aliases", aliases},
            {"pairs", correlation_pairs(project)},
            {"links", links},
            {"textures", textures}};
}
void settle_projection(edi_app::ProjectViewModel& view);
// Save as, waited for to its end: one asked for while the last change is still calculated goes on
// after it and tells its end by a signal. Empty for a saved project, else the app's reason.
QString save_refusal(edi_app::Session& session, const QString& folder) {
    std::optional<bool> ended;
    const auto connection = QObject::connect(&session, &edi_app::Session::deferredSaveSettled,
                                             [&](bool done) { ended = done; });
    bool saved = session.saveAs(QUrl::fromLocalFile(folder));
    if (!saved) {
        QElapsedTimer timer;
        timer.start();
        while (!ended && session.saveGoesOn() && timer.elapsed() < 20000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        saved = ended.value_or(false);
    }
    QObject::disconnect(connection);
    if (saved) return {};
    if (!ended && session.saveGoesOn()) return "the save did not end within 20 seconds";
    const QString reason = session.lastError();
    return reason.isEmpty() ? "the save ended without saving and gave no reason" : reason;
}
void save_as(edi_app::Session& session, const QString& folder) {
    if (const QString refusal = save_refusal(session, folder); !refusal.isEmpty())
        throw std::runtime_error("save as " + folder.toStdString() + ": " + refusal.toStdString());
}
QJsonObject template_reference(edi_app::ProjectViewModel& view) {
    return reference_state(view.scanTemplate() ? *view.scanTemplate() : view.project());
}
void rename_action(edi_app::ProjectViewModel& view, const std::string& kind, const QString& name) {
    if (kind == "structure")
        view.structureModels()[0]->setName(name);
    else if (kind == "experiment")
        view.experimentModels()[0]->setName(name);
    else if (kind == "site") {
        if (!view.structureModels()[0]->atomSites()->setText(0, "label", name))
            throw std::runtime_error("the actual app site rename was refused");
    } else if (!view.experimentModels()[0]->background()->setId(0, name))
        throw std::runtime_error("the actual app point rename was refused");
}
QString block_name(edi_app::ProjectViewModel& view, const std::string& kind) {
    return kind == "structure" ? view.structureModels()[0]->name()
                               : view.experimentModels()[0]->name();
}
QJsonObject rename_lifecycle(const QString& fixture, const QString& work, const std::string& kind,
                             bool undo_rename = false, bool scan = false, bool refused = false,
                             bool historical = false) {
    const auto input = std::filesystem::path(work.toStdString()) / "input";
    std::filesystem::copy(fixture.toStdString(), input, std::filesystem::copy_options::recursive);
    auto core = edi::load_project(input.string());
    auto& target_structure = *core.structures[0];
    if (scan) {
        std::filesystem::create_directories(input / "experiments/scan");
        for (const char* file : {"01.xy", "02.xy"})
            if (!std::filesystem::exists(input / "experiments/scan" / file))
                std::ofstream(input / "experiments/scan" / file) << "40 5.125 1\n44 6.375 1\n";
        core.fitting_mode = "sequential";
        core.sequential_fit.data_dir = "experiments/scan";
        core.sequential_fit.file_pattern = "*.xy";
        core.sequential_fit.template_file = "02.xy";
    }
    if (refused) {
        if (kind == "structure") {
            edi::Structure occupied = target_structure;
            occupied.name = "taken";
            core.structures.push_back(occupied);
        } else {
            edi::BraggPdExperiment occupied = core.experiment();
            occupied.name = "taken";
            core.experiments.push_back(occupied);
            core.fitting_mode = "joint";
        }
    }
    if (historical) {
        if (scan)
            core.fit_sequential();
        else
            core.fit();
        if (core.fit_result.correlations.empty())
            throw std::runtime_error("a real fit must produce history before the row disappears");
        std::vector<edi::FitParameterCorrelation> reverse;
        for (const auto& row : core.fit_result.correlations) {
            edi::FitParameterCorrelation pair = *row;
            pair.id = pair.id.value() + "_reverse";
            const std::string first = pair.parameter_unique_name_i;
            pair.parameter_unique_name_i = pair.parameter_unique_name_j.value();
            pair.parameter_unique_name_j = first;
            reverse.push_back(pair);
        }
        for (const auto& pair : reverse) core.fit_result.correlations.push_back(pair);
        std::vector<std::shared_ptr<edi::PolynomialTerm>> kept;
        for (const auto& term : core.experiment().background_terms)
            if (term->id.value() != "curve") kept.push_back(term);
        core.experiment().background_terms.assign(std::move(kept));
    }
    if (target_structure.name.value() == "structure") {
        auto& cell = target_structure.cell;
        for (auto* parameter : {&cell.length_a, &cell.length_b, &cell.length_c, &cell.angle_alpha,
                                &cell.angle_beta, &cell.angle_gamma}) {
            parameter->start_value = parameter->value.get() + .125;
            parameter->start_uncertainty = .03125;
        }
    }
    std::vector<std::string> names;
    if (kind == "structure" || kind == "experiment") {
        const std::string structure_name = target_structure.name.value();
        const std::string experiment_name = core.experiment().name.value();
        for (const std::string field :
             {"length_a", "length_b", "length_c", "angle_alpha", "angle_beta", "angle_gamma"})
            names.push_back(structure_name + ".cell." + field);
        names.push_back(experiment_name + ".instrument.setup_wavelength");
        names.push_back(experiment_name + ".linked_structure." + structure_name + ".scale");
        if (core.experiment().preferred_orientation.empty()) {
            edi::PrefOrient texture;
            texture.structure_id = structure_name;
            texture.march_r = .73;
            texture.march_random_fract = .2;
            texture.index_l = 1;
            core.experiment().preferred_orientation.push_back(texture);
        }
        names.push_back(experiment_name + ".preferred_orientation." + structure_name + ".march_r");
        names.push_back(experiment_name + ".preferred_orientation." + structure_name +
                        ".march_random_fract");
    } else if (kind == "site")
        for (const std::string field : {"fract_x", "fract_y", "fract_z", "occupancy", "adp_iso"})
            names.push_back("phase.atom_site.A." + field);
    else
        names = {"bank.background.pA.intensity"};
    int ordinal = 0;
    for (const auto& name : names) {
        edi::ParameterAlias alias;
        alias.id = "ref" + std::to_string(ordinal);
        alias.parameter_unique_name = name;
        core.aliases.push_back(alias);
        for (bool first : {true, false}) {
            edi::FitParameterCorrelation pair;
            pair.id = "pair" + std::to_string(ordinal) + (first ? "i" : "j");
            pair.source_kind = "deterministic";
            pair.parameter_unique_name_i =
                first ? name : target_structure.name.value() + ".cell.length_b";
            pair.parameter_unique_name_j =
                first ? target_structure.name.value() + ".cell.length_b" : name;
            pair.correlation = -0.625;
            if (scan) pair.file_path = "02.xy";
            core.fit_result.correlations.push_back(pair);
        }
        ++ordinal;
    }
    edi::save_project(core, input.string());
    edi_app::Session session(nullptr);
    if (!session.openProject(QUrl::fromLocalFile(QString::fromStdString(input.string()))))
        throw std::runtime_error(session.lastError().toStdString());
    auto& view = *session.project();
    settle_projection(view);
    if (scan) {
        view.setCurrentExperimentIndex(0);
        settle_projection(view);
    }
    QJsonObject result{{"before", reference_state(view.project())},
                       {"beforeTemplate", template_reference(view)},
                       {"beforeCanUndo", view.canUndo()}};
    if (undo_rename) {
        result["nameBefore"] = block_name(view, kind);
        result["templateBefore"] =
            QString::fromStdString((view.scanTemplate() ? *view.scanTemplate() : view.project())
                                       .sequential_fit.template_file);
    }
    const QString wanted = refused                ? "taken"
                           : kind == "structure"  ? "new_phase"
                           : kind == "experiment" ? "new_bank"
                           : kind == "site"       ? "new_site"
                                                  : "new_point";
    rename_action(view, kind, wanted);
    settle_projection(view);
    result["renamed"] = reference_state(view.project());
    result["renamedTemplate"] = template_reference(view);
    result["renameCanUndo"] = view.canUndo();
    if (undo_rename) result["nameRenamed"] = block_name(view, kind);
    const QString saved = work + "/saved";
    save_as(session, saved);
    if (undo_rename)
        view.undo();
    else {
        view.removeStructure(0);
        result["removalRefusal"] = view.lastError();
        if (!view.lastError().isEmpty()) {
            // The app names the alias to remove first: every one that reads the texture row.
            result["refused"] = reference_state(view.project());
            for (int i = static_cast<int>(view.project().aliases.size()) - 1; i >= 0; --i)
                if (view.project()
                        .aliases[static_cast<std::size_t>(i)]
                        ->parameter_unique_name.value()
                        .find(".preferred_orientation.") != std::string::npos)
                    view.analysis()->aliases()->remove(i);
            settle_projection(view);
            result["beforeRemoval"] = reference_state(view.project());
            view.removeStructure(0);
            result["secondRefusal"] = view.lastError();
        }
        result["removed"] = reference_state(view.project());
        result["structuresLeft"] = static_cast<int>(view.project().structures.size());
        view.undo();
    }
    settle_projection(view);
    result["undone"] = reference_state(view.project());
    result["undoneTemplate"] = template_reference(view);
    if (undo_rename) {
        result["nameUndone"] = block_name(view, kind);
        result["undoCanUndo"] = view.canUndo();
        result["templateUndone"] =
            QString::fromStdString((view.scanTemplate() ? *view.scanTemplate() : view.project())
                                       .sequential_fit.template_file);
        save_as(session, work + "/undone-saved");
    }
    session.closeProject();
    if (!session.openProject(QUrl::fromLocalFile(saved)))
        throw std::runtime_error(session.lastError().toStdString());
    settle_projection(*session.project());
    result["reopened"] = reference_state(session.project()->project());
    if (undo_rename) {
        result["nameReopened"] = block_name(*session.project(), kind);
        if (!refused) {
            const auto before_second = reference_state(session.project()->project());
            rename_action(*session.project(), kind, "another_name");
            session.project()->undo();
            settle_projection(*session.project());
            result["afterReloadBefore"] = before_second;
            result["afterReloadUndo"] = reference_state(session.project()->project());
        }
        session.closeProject();
        if (!session.openProject(QUrl::fromLocalFile(work + "/undone-saved")))
            throw std::runtime_error(session.lastError().toStdString());
        settle_projection(*session.project());
        if (scan) {
            session.project()->setCurrentExperimentIndex(0);
            settle_projection(*session.project());
        }
        result["undoReopened"] = reference_state(session.project()->project());
        result["undoReopenedTemplate"] = template_reference(*session.project());
    }
    return result;
}
QJsonObject matrix(const edi_app::ProjectViewModel& view) {
    const auto& correlations = *view.correlations();
    QJsonArray labels, values;
    for (const auto& label : correlations.labels()) labels.append(label);
    for (const auto value : correlations.values()) values.append(value);
    return {
        {"labels", labels},
        {"values", values},
        {"available", correlations.available()},
        {"emptyText", correlations.emptyText()},
        {"pairs", correlation_pairs(view.scanTemplate() ? *view.scanTemplate() : view.project())}};
}
void settle_projection(edi_app::ProjectViewModel& view) {
    QElapsedTimer timer;
    timer.start();
    do {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    } while (!view.pendingRefusal().isEmpty() && timer.elapsed() < 10000);
    if (!view.pendingRefusal().isEmpty())
        throw std::runtime_error(view.pendingRefusal().toStdString());
}
// Reset fits, asked again until the app takes it: it refuses while the last change is calculated.
// The app's reason ends the run after 10 seconds.
void reset_fits(edi_app::ProjectViewModel& view) {
    QString refusal;
    const auto connection = QObject::connect(view.fit(), &edi_app::FitViewModel::refused,
                                             [&](const QString& reason) { refusal = reason; });
    QElapsedTimer timer;
    timer.start();
    bool asked = false;
    do {
        refusal.clear();
        asked = view.fit()->canReset();
        if (asked) view.fit()->reset();
        if (asked && refusal.isEmpty()) break;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    } while (timer.elapsed() < 10000);
    QObject::disconnect(connection);
    if (!asked) throw std::runtime_error("Reset fits is not offered");
    if (!refusal.isEmpty()) throw std::runtime_error("Reset fits: " + refusal.toStdString());
    settle_projection(view);
}
QJsonObject loaded_cache_lifecycle(const QString& fixture, const QString& work) {
    const auto input = std::filesystem::path(work.toStdString()) / "input";
    std::filesystem::create_directories(input.parent_path());
    std::filesystem::copy(fixture.toStdString(), input, std::filesystem::copy_options::recursive);
    auto project = edi::load_project(input.string());
    project.sequential_fit.template_file = "02.xy";
    project.fit_result.result_kind = "deterministic";
    project.fit_result.success = true;
    project.fit_result.scope = "scan";  // its rows name their files
    auto owner = std::make_shared<std::array<edi::FitParameterCorrelation, 2>>();
    const char* right[] = {"bank.background.ramp.coef", "bank.background.curve.coef"};
    const double coefficients[] = {.50, -.25};
    for (std::size_t i = 0; i < owner->size(); ++i) {
        auto& row = owner->at(i);
        row.id = i == 0 ? "keptA" : "keptB";
        row.source_kind = "deterministic";
        row.parameter_unique_name_i = "bank.background.base.coef";
        row.parameter_unique_name_j = right[i];
        row.correlation = coefficients[i];
        row.file_path = "02.xy";
        project.fit_result.correlations.push_back(
            std::shared_ptr<edi::FitParameterCorrelation>(owner, &row));
    }
    edi_app::ProjectViewModel view(std::move(project), nullptr);
    view.setCurrentExperimentIndex(1);
    settle_projection(view);
    QJsonObject result{{"original", matrix(view)},
                       {"movedHandle", view.project().fit_result.correlations[0].get() == &owner->at(0)}};
    if (view.scanTemplate() == nullptr || view.scanTemplate()->fit_result.correlations.empty())
        throw std::runtime_error("the loaded dataset must expose its actual persisted row handle");
    // ItemVec's const read gives a shared handle to a mutable native row; no const-cast.
    const auto shown = view.scanTemplate()->fit_result.correlations[0];
    owner->at(0).correlation = -0.875;
    shown->correlation = -0.875;
    view.setCurrentExperimentIndex(0);
    view.setCurrentExperimentIndex(1);
    settle_projection(view);
    result["afterWrite"] = matrix(view);
    view.experimentModels()[0]->setName("renamed_bank");
    view.setCurrentExperimentIndex(0);
    view.setCurrentExperimentIndex(1);
    settle_projection(view);
    result["renamed"] = matrix(view);
    view.undo();
    settle_projection(view);
    result["renameUndo"] = matrix(view);
    if (const QString error = view.resetScan(); !error.isEmpty())
        throw std::runtime_error(error.toStdString());
    result["reset"] = matrix(view);
    result["resetUndoAvailable"] = view.canUndo();
    view.undo();
    settle_projection(view);
    result["resetUndo"] = matrix(view);
    return result;
}
void fit_and_wait(edi_app::ProjectViewModel& view) {
    bool finished = false;
    const auto connection =
        QObject::connect(view.fit(), &edi_app::FitViewModel::finished, [&] { finished = true; });
    view.fit()->start();
    QElapsedTimer timer;
    timer.start();
    while (!finished && timer.elapsed() < 20000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    QObject::disconnect(connection);
    if (!finished || view.fit()->running() || view.fit()->outcome() != "success")
        throw std::runtime_error("the actual Single fit did not complete successfully");
}
QJsonObject correlation_lifecycle(const std::string& action, const QString& fixture,
                                  const QString& work, const QString& mode, bool history,
                                  bool declared) {
    const auto input = std::filesystem::path(work.toStdString()) / "input";
    std::filesystem::copy(fixture.toStdString(), input, std::filesystem::copy_options::recursive);
    auto core = edi::load_project(input.string());
    const auto fit = [&](const edi::FileCompleteCallback& completed,
                         const edi::CancelCallback& cancelled) {
        return mode == "sequential" ? core.fit_sequential({}, {}, {}, completed, cancelled)
                                    : core.fit_independent({}, {}, {}, completed, cancelled);
    };
    QJsonObject result;
    if (action == "correlation-cancel") {
        core.sequential_fit.template_file = "01.xy";
        if (history) {
            edi::FitParameterCorrelation stale;
            stale.id = "previous";
            stale.source_kind = "deterministic";
            stale.parameter_unique_name_i = "bank.background.base.coef";
            stale.parameter_unique_name_j = "bank.background.ramp.coef";
            stale.correlation = -0.125;
            stale.file_path = "01.xy";
            core.fit_result.correlations.push_back(stale);
        }
        int completed = 0;
        result["before"] = correlation_pairs(core);
        result["beforeCompact"] = shared_record_state(core.fit_result);
        fit({}, [] { return true; });
        result["cancelBeforeAny"] = correlation_pairs(core);
        result["cancelBeforeAnyCompact"] = shared_record_state(core.fit_result);
        fit([&](const edi::ScanFileRecord&) { ++completed; }, [&] { return completed == 1; });
        result["completed"] = completed;
        result["cancelled"] = correlation_pairs(core);
        result["cancelledCompact"] = shared_record_state(core.fit_result);
        edi::save_project_as(core, (std::filesystem::path(work.toStdString()) / "saved").string());
        const auto reloaded_input = std::filesystem::path(work.toStdString()) / "reload-resume";
        std::filesystem::copy(std::filesystem::path(work.toStdString()) / "saved", reloaded_input,
                              std::filesystem::copy_options::recursive);
        auto reopened = edi::load_project(reloaded_input.string());
        result["reopened"] = correlation_pairs(reopened);
        result["reopenedCompact"] = shared_record_state(reopened.fit_result);
        QJsonArray resumed;
        fit(
            [&](const edi::ScanFileRecord& row) {
                resumed.append(QString::fromStdString(row.file_name));
            },
            {});
        result["resumedFiles"] = resumed;
        result["resumed"] = correlation_pairs(core);
        result["resumedCompact"] = shared_record_state(core.fit_result);
        QJsonArray again;
        fit(
            [&](const edi::ScanFileRecord& row) {
                again.append(QString::fromStdString(row.file_name));
            },
            {});
        result["againFiles"] = again;
        result["again"] = correlation_pairs(core);
        result["againCompact"] = shared_record_state(core.fit_result);
        edi::save_project_as(
            core, (std::filesystem::path(work.toStdString()) / "completed-saved").string());
        result["memoryAfterSave"] = correlation_pairs(core);
        result["memoryAfterSaveCompact"] = shared_record_state(core.fit_result);
        const auto saved_core = edi::load_project(
            (std::filesystem::path(work.toStdString()) / "completed-saved").string());
        result["completedReopened"] = correlation_pairs(saved_core);
        result["completedReopenedCompact"] = shared_record_state(saved_core.fit_result);
        // Replay resume after reload too: only the template's literal rows cross a save.
        core = std::move(reopened);
        QJsonArray reloaded_files;
        fit([&](const edi::ScanFileRecord& row) {
                reloaded_files.append(QString::fromStdString(row.file_name));
            }, {});
        result["reloadedResumeFiles"] = reloaded_files;
        result["reloadedResumed"] = correlation_pairs(core);
        result["reloadedResumedCompact"] = shared_record_state(core.fit_result);
        return result;
    }
    if (declared) {
        core.sequential_fit.template_file = "02.xy";
        edi::save_project(core, input.string());
    }
    if (history) {
        core.sequential_fit.template_file = "02.xy";
        fit({}, {});
        // An independently assigned stale matrix makes replacement observable even
        // when Single and the preceding scan fit the same design matrix.
        for (const auto& pair : core.fit_result.correlations)
            if (pair->file_path.value() == "02.xy") pair->correlation = -0.125;
        edi::save_project(core, input.string());
    }
    edi_app::Session session(nullptr);
    if (!session.openProject(QUrl::fromLocalFile(QString::fromStdString(input.string()))))
        throw std::runtime_error(session.lastError().toStdString());
    auto& view = *session.project();
    settle_projection(view);
    view.setCurrentExperimentIndex(0);
    settle_projection(view);
    result["otherBefore"] = matrix(view);
    view.setCurrentExperimentIndex(1);
    settle_projection(view);
    result["before"] = matrix(view);
    view.analysis()->setFittingMode("single");
    settle_projection(view);
    if (view.analysis()->fittingMode() != "single")
        throw std::runtime_error("the admitted Single-mode edit did not take effect");
    fit_and_wait(view);
    result["fitted"] = matrix(view);
    view.setCurrentExperimentIndex(0);
    settle_projection(view);
    result["otherAfter"] = matrix(view);
    view.setCurrentExperimentIndex(1);
    settle_projection(view);
    result["selectedAgain"] = matrix(view);
    const QString saved = work + "/saved";
    save_as(session, saved);
    view.undo();
    result["undone"] = matrix(view);
    session.closeProject();
    if (!session.openProject(QUrl::fromLocalFile(saved)))
        throw std::runtime_error(session.lastError().toStdString());
    session.project()->setCurrentExperimentIndex(1);
    settle_projection(*session.project());
    result["reopened"] = matrix(*session.project());
    if (history) {
        session.project()->analysis()->setFittingMode(mode);
        settle_projection(*session.project());
        reset_fits(*session.project());
        result["reset"] = matrix(*session.project());
        // The steps left are the change of the fitting mode above and the saved fit's own.
        result["modeAfterReset"] = session.project()->analysis()->fittingMode();
        session.project()->undo();
        settle_projection(*session.project());
        result["undoReset"] = matrix(*session.project());
        result["modeAfterUndo"] = session.project()->analysis()->fittingMode();
        for (int left = 0; left < 5 && session.project()->canUndo(); ++left) {
            session.project()->undo();
            settle_projection(*session.project());
        }
        result["undoLeft"] = session.project()->canUndo();
        result["undoAll"] = matrix(*session.project());
    }
    return result;
}
QJsonObject loaded_correlation_save(const QString& fixture, const QString& work,
                                    const QString& mode, bool later) {
    const auto input = std::filesystem::path(work.toStdString()) / "input";
    std::filesystem::copy(fixture.toStdString(), input, std::filesystem::copy_options::recursive);
    auto core = edi::load_project(input.string());
    const std::string dataset = later ? "02.xy" : "01.xy";
    core.sequential_fit.template_file = dataset;
    const std::vector<std::string> terms{"base", "ramp", "curve"};
    // Independently authored storage identities and coefficient text, not fitted physics.
    for (std::size_t index = 0; index < terms.size(); ++index) {
        edi::FitParameterCorrelation pair;
        pair.id = "pair" + std::to_string(17 + index);
        pair.source_kind = "deterministic";
        pair.parameter_unique_name_i = "bank.background." + terms[index] + ".coef";
        pair.parameter_unique_name_j =
            "bank.background." + terms[(index + 1) % terms.size()] + ".coef";
        pair.correlation = -0.250000;
        pair.file_path = dataset;
        core.fit_result.correlations.push_back(pair);
    }
    edi::save_project(core, input.string());
    auto native = edi::load_project(input.string());
    edi::save_project_as(native, (work + "/core-copy").toStdString());
    edi_app::Session session(nullptr);
    if (!session.openProject(QUrl::fromLocalFile(QString::fromStdString(input.string()))))
        throw std::runtime_error(session.lastError().toStdString());
    session.project()->analysis()->setFittingMode(mode);
    QJsonObject result;
    session.project()->setCurrentExperimentIndex(later ? 1 : 0);
    settle_projection(*session.project());
    result["loaded"] = matrix(*session.project());
    for (const QString destination : {"saved", "saved-again", "saved-third"}) {
        save_as(session, work + "/" + destination);
        session.closeProject();
        if (!session.openProject(QUrl::fromLocalFile(work + "/" + destination)))
            throw std::runtime_error(session.lastError().toStdString());
    }
    return result;
}
QJsonObject correlation_save_stability(const QString& fixture, const QString& work,
                                       const QString& mode, const std::string& scenario,
                                       bool later) {
    if (scenario == "loaded-id") return loaded_correlation_save(fixture, work, mode, later);
    const auto input = std::filesystem::path(work.toStdString()) / "input";
    std::filesystem::copy(fixture.toStdString(), input, std::filesystem::copy_options::recursive);
    std::filesystem::copy_file(input / "experiments/scan/02.xy", input / "experiments/scan/03.xy");
    if (scenario == "partial") {
        // A larger third input lets the actual UI stop after the first two completion events.
        std::ofstream third(input / "experiments/scan/03.xy");
        for (int index = 0; index < 100000; ++index) {
            const double x = 40.0 + 12.0 * index / 99999.0;
            const double offset = x - 40.0;
            third << x << ' ' << 4.125 + .75 * offset + .125 * offset * offset << " 1\n";
        }
    }
    auto core = edi::load_project(input.string());
    core.sequential_fit.template_file = later ? "02.xy" : "01.xy";
    edi::save_project(core, input.string());
    edi_app::Session session(nullptr);
    if (!session.openProject(QUrl::fromLocalFile(QString::fromStdString(input.string()))))
        throw std::runtime_error(session.lastError().toStdString());
    auto& view = *session.project();
    view.analysis()->setFittingMode(mode);
    const auto stop = QObject::connect(view.fit(), &edi_app::FitViewModel::scanFittedChanged, [&] {
        if (scenario == "partial" && view.fit()->scanFitted() >= 2) view.fit()->cancel();
    });
    bool finished = false;
    const auto finish = QObject::connect(view.fit(), &edi_app::FitViewModel::scanFinished,
                                         [&] { finished = true; });
    view.fit()->start();
    QElapsedTimer timer;
    timer.start();
    while (!finished && timer.elapsed() < 20000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    QObject::disconnect(stop);
    QObject::disconnect(finish);
    if (!finished || view.fit()->running() || view.fit()->scanFitted() < 2)
        throw std::runtime_error(
            "the real scan must complete enough datasets to reach a later template");
    QJsonObject result{{"fitted", view.fit()->scanFitted()},
                       {"outcome", view.fit()->outcome()},
                       {"template", later ? "02.xy" : "01.xy"}};
    for (int index : {0, 1}) {
        view.setCurrentExperimentIndex(index);
        settle_projection(view);
        result[index == 0 ? "firstLive" : "laterLive"] = matrix(view);
    }
    if (scenario == "single-undo") {
        view.setCurrentExperimentIndex(later ? 1 : 0);
        settle_projection(view);
        view.analysis()->setFittingMode("single");
        fit_and_wait(view);
        view.undo();
        settle_projection(view);
    } else if (scenario == "reset-undo") {
        reset_fits(view);
        result["reset"] = matrix(view);
        result["resetUndoAvailable"] = view.canUndo();
        view.undo();
        settle_projection(view);
        result["resetUndo"] = matrix(view);
    }
    if (scenario == "shared-undo") {
        const auto snapshot = view.project().fit_result;
        result["original"] = shared_record_state(snapshot);
        view.setCurrentExperimentIndex(0);
        settle_projection(view);
        view.setCurrentExperimentIndex(2);
        settle_projection(view);
        result["refreshed"] = shared_record_state(view.project().fit_result);
        view.experimentModels()[0]->setName("renamed_bank");
        settle_projection(view);
        result["renamed"] = shared_record_state(view.project().fit_result);
        result["originalAfterRename"] = shared_record_state(snapshot);
        view.undo();
        settle_projection(view);
        result["renameUndo"] = shared_record_state(view.project().fit_result);
        view.fit()->reset();
        settle_projection(view);
        result["reset"] = shared_record_state(view.project().fit_result);
        result["originalAfterReset"] = shared_record_state(snapshot);
        result["resetMatrix"] = matrix(view);
        result["resetUndoAvailable"] = view.canUndo();
        view.undo();
        settle_projection(view);
        result["resetUndo"] = shared_record_state(view.project().fit_result);
        result["originalAfterResetUndo"] = shared_record_state(snapshot);
    }
    const QString saved = work + "/saved";
    save_as(session, saved);
    result["savedPairs"] = correlation_pairs(edi::load_project(saved.toStdString()));
    result["otherAfterSave"] = matrix(view);
    // Core's unchanged save is a control for the app's cache aggregation.
    auto restored_core = edi::load_project(saved.toStdString());
    edi::save_project_as(restored_core, (work + "/core-copy").toStdString());
    session.closeProject();
    if (!session.openProject(QUrl::fromLocalFile(saved)))
        throw std::runtime_error(session.lastError().toStdString());
    for (int index : {0, 1}) {
        session.project()->setCurrentExperimentIndex(index);
        settle_projection(*session.project());
        result[index == 0 ? "firstReopened" : "laterReopened"] = matrix(*session.project());
    }
    save_as(session, work + "/saved-again");
    session.closeProject();
    if (!session.openProject(QUrl::fromLocalFile(work + "/saved-again")))
        throw std::runtime_error(session.lastError().toStdString());
    save_as(session, work + "/saved-third");
    return result;
}
QJsonObject template_persistence(const QString& fixture, const QString& work) {
    const auto input = std::filesystem::path(work.toStdString()) / "input";
    std::filesystem::copy(fixture.toStdString(), input, std::filesystem::copy_options::recursive);
    auto core = edi::load_project(input.string());
    core.sequential_fit.template_file = "01.xy";
    edi::save_project(core, input.string());
    edi_app::Session session(nullptr);
    if (!session.openProject(QUrl::fromLocalFile(QString::fromStdString(input.string()))))
        throw std::runtime_error(session.lastError().toStdString());
    auto& view = *session.project();
    settle_projection(view);
    bool entered = false;
    const auto connection = QObject::connect(view.fit(), &edi_app::FitViewModel::runningChanged,
                                             [&] { entered = entered || view.fit()->running(); });
    view.fit()->start();
    QElapsedTimer timer;
    timer.start();
    while (view.fit()->running() && timer.elapsed() < 20000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    QObject::disconnect(connection);
    if (!entered || view.fit()->running())
        throw std::runtime_error("the actual scan did not enter and complete on its worker");
    QJsonObject result;
    for (int index : {0, 1}) {
        view.setCurrentExperimentIndex(index);
        settle_projection(view);
        result[index == 0 ? "templateLive" : "otherLive"] = matrix(view);
    }
    const QString saved = work + "/saved";
    save_as(session, saved);
    result["savedPairs"] = correlation_pairs(edi::load_project(saved.toStdString()));
    result["otherAfterSave"] = matrix(view);
    session.closeProject();
    if (!session.openProject(QUrl::fromLocalFile(saved)))
        throw std::runtime_error(session.lastError().toStdString());
    for (int index : {0, 1}) {
        session.project()->setCurrentExperimentIndex(index);
        settle_projection(*session.project());
        result[index == 0 ? "templateReopened" : "otherReopened"] = matrix(*session.project());
    }
    return result;
}
QJsonArray numbers(const std::vector<double>& values) {
    QJsonArray result;
    for (double v : values) result.append(v);
    return result;
}
QJsonArray links(const edi::ExperimentBase& experiment) {
    QJsonArray result;
    for (const auto& link : experiment.linked_structures)
        result.append(QString::fromStdString(link->structure_id.value()));
    return result;
}
QJsonArray parameter_state(const std::vector<edi::Parameter*>& values) {
    QJsonArray result;
    for (const auto* parameter : values)
        result.append(QJsonArray{parameter->value.get(), parameter->free.get()});
    return result;
}
QJsonObject state(edi_app::ProjectViewModel& view) {
    const auto& p = view.project();
    QJsonArray experiments, structures, parameters;
    for (auto* parameter : const_cast<edi::Project&>(p).parameters())
        parameters.append(QJsonArray{parameter->value.get(), parameter->free.get()});
    for (int i = 0; i < static_cast<int>(p.experiments.size()); ++i) {
        const auto& e = *p.experiments[static_cast<std::size_t>(i)];
        auto* vm = view.experimentModels()[i];
        QJsonArray excluded;
        for (const auto& region : e.excluded_regions)
            excluded.append(QJsonArray{region->first.get(), region->second.get()});
        QJsonObject row{
            {"excluded", excluded},
            {"name", QString::fromStdString(e.name.value())},
            {"simulation", e.calculation_only},
            {"links", links(e)},
            {"weight", vm->datasetWeight()},
            {"canLoadData", vm->canLoadData()},
            {"beam", vm->beamModeToken()},
            {"file", view.experiments()->get(i, "file").toString()},
            {"range", QJsonArray{vm->measuredRange()->minimum(), vm->measuredRange()->maximum(),
                                 vm->measuredRange()->step()}}};
        auto& mutable_e = *const_cast<edi::BraggPdExperiment*>(&e);
        row["instrument"] = parameter_state(mutable_e.instrument.parameters());
        const auto& instrument = mutable_e.instrument;
        if (e.effective_beam_mode() == edi::BeamModeEnum::CONSTANT_WAVELENGTH)
            row["essentials"] = QJsonObject{{"Wavelength", instrument.setup_wavelength->value.get()}};
        else
            row["essentials"] =
                QJsonObject{{"TOF offset", instrument.calib_d_to_tof_offset.value.get()},
                            {"TOF linear", instrument.calib_d_to_tof_linear.value.get()},
                            {"TOF quadratic", instrument.calib_d_to_tof_quadratic.value.get()}};
        if (!mutable_e.linked_structures.empty())
            row["scale"] = mutable_e.linked_structures[0]->scale.value.get();
        row["peak"] = parameter_state(mutable_e.peak.parameters());
        QJsonArray background;
        for (const auto& point : e.background)
            background.append(QJsonArray{point->position.get(), point->intensity.value.get(),
                                         point->intensity.free.get()});
        row["background"] = background;
        if (e.data.has_value()) {
            const auto& d = *e.data;
            const auto axis = e.effective_beam_mode() == edi::BeamModeEnum::CONSTANT_WAVELENGTH
                                  ? d.two_theta.get()
                                  : d.time_of_flight.get();
            row["x"] = axis ? numbers(*axis) : QJsonArray{};
            row["y"] = numbers(d.intensity_meas.get());
            row["sigma"] = numbers(d.intensity_meas_su.get());
        }
        experiments.append(row);
    }
    for (const auto& s : p.structures) {
        QJsonArray sites;
        for (const auto& site : s->atom_sites) {
            sites.append(QJsonObject{
                {"id", QString::fromStdString(site->id.value())},
                {"type", QString::fromStdString(site->type_symbol.value())},
                {"xyz", QJsonArray{site->fract_x.value.get(), site->fract_y.value.get(),
                                   site->fract_z.value.get()}},
                {"occupancy", site->occupancy.value.get()},
                {"biso", site->adp_iso.value.get()}});
        }
        structures.append(QJsonObject{
            {"name", QString::fromStdString(s->name.value())},
            {"group", QString::fromStdString(s->space_group.name_h_m.value())},
            {"cell", QJsonArray{s->cell.length_a.value.get(), s->cell.length_b.value.get(),
                                s->cell.length_c.value.get(), s->cell.angle_alpha.value.get(),
                                s->cell.angle_beta.value.get(), s->cell.angle_gamma.value.get()}},
            {"sites", sites}});
    }
    return {{"experiments", experiments},
            {"fittingMode",
             QString::fromStdString(p.fitting_mode.empty() ? "single" : p.fitting_mode)},
            {"structures", structures},
            {"parameters", parameters},
            {"canCreate", view.canCreateExperiment()},
            {"canUndo", view.canUndo()}};
}
bool create(edi_app::ProjectViewModel& view) {
    bool result = false;
    return QMetaObject::invokeMethod(&view, "createStructure", Q_RETURN_ARG(bool, result)) &&
           result;
}
bool load(edi_app::ProjectViewModel& view, int index, const QString& file) {
    bool result = false;
    if (!QMetaObject::invokeMethod(&view, "loadData", Q_RETURN_ARG(bool, result),
                                   Q_ARG(int, index), Q_ARG(QUrl, QUrl::fromLocalFile(file))))
        return false;
    return edi_app::wait_for_load_answered(view, result);
}
QJsonArray messages(edi_app::Session& session) {
    QJsonArray result;
    auto* model = session.loadWarnings();
    for (int i = 0; i < model->count(); ++i) result.append(model->get(i, "message").toString());
    return result;
}
void configure(edi_app::ProjectViewModel& view, const QString& beam, bool renamed) {
    if (!create(view) || !view.createExperiment())
        throw std::runtime_error("lifecycle setup refused");
    if (beam == "tof" && !view.setExperimentType(0, "beamMode", "time-of-flight"))
        throw std::runtime_error("TOF lifecycle setup refused");
    auto* vm = view.currentExperiment();
    vm->setRange(beam == "tof" ? 2400 : 14, beam == "tof" ? 2412 : 16, beam == "tof" ? 3 : 0.5);
    if (renamed) {
        vm->setName("User_name");
        if (vm->name() != "User_name")
            throw std::runtime_error("renamed lifecycle setup did not retain its valid user name");
    }
    vm->setDatasetWeight(2.5);
    auto& experiment = *const_cast<edi::Project&>(view.project()).experiments[0];
    if (beam == "tof") {
        experiment.instrument.calib_d_to_tof_offset.value = 7.0;
        experiment.peak.broad_gauss_sigma_0.value = 0.0625;
    } else {
        if (!experiment.instrument.calib_twotheta_offset || !experiment.peak.broad_gauss_w)
            throw std::runtime_error("CWL lifecycle settings unavailable");
        experiment.instrument.calib_twotheta_offset->value = 0.125;
        experiment.peak.broad_gauss_w->value = 0.0625;
    }
    if (experiment.background.empty()) {
        edi::LineSegment point;
        point.position = beam == "tof" ? 2400 : 14;
        point.intensity.value = 4.25;
        experiment.background.push_back(point);
    } else {
        experiment.background[0]->intensity.value = 4.25;
    }
    experiment.excluded_regions =
        edi::excluded_region_rows({{beam == "tof" ? 9000 : 60, beam == "tof" ? 9100 : 61}});
}
}  // namespace
int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    edi_app::use_neutral_formats();
    if (argc < 2) return 2;
    const std::string mode = argv[1];
    if (argc != (mode == "identity" ? 8 : 7)) return 2;
    const std::string escape = argv[5];
    const QString fixture = QString::fromLocal8Bit(argv[2]);
    const QString work = QString::fromLocal8Bit(argv[3]);
    const QString beam = QString::fromLocal8Bit(argv[4]);
    QJsonObject result;
    try {
        if (mode == "loaded-cache-lifecycle") {
            result = loaded_cache_lifecycle(fixture, work);
            std::cout << QJsonDocument(result).toJson(QJsonDocument::Compact).constData() << '\n';
            return 0;
        }
        if (mode == "frozen-generated") {
            result = frozen_generated_output(fixture, work, beam.toStdString());
            std::cout << QJsonDocument(result).toJson(QJsonDocument::Compact).constData() << '\n';
            return 0;
        }
        if (mode == "correlation-historical-rename") {
            result = rename_lifecycle(fixture, work, escape, true, beam == "scan", false, true);
            std::cout << QJsonDocument(result).toJson(QJsonDocument::Compact).constData() << '\n';
            return 0;
        }
        if (mode == "correlation-default-rename") {
            result = rename_lifecycle(fixture, work, "structure", true, beam == "scan");
            std::cout << QJsonDocument(result).toJson(QJsonDocument::Compact).constData() << '\n';
            return 0;
        }
        if (mode == "correlation-rename-undo") {
            result = rename_lifecycle(fixture, work, escape, true, beam == "scan",
                                      std::string(argv[6]) == "refusal");
            std::cout << QJsonDocument(result).toJson(QJsonDocument::Compact).constData() << '\n';
            return 0;
        }
        if (mode == "shared-order") {
            result = shared_order_lifecycle(fixture, work);
            std::cout << QJsonDocument(result).toJson(QJsonDocument::Compact).constData() << '\n';
            return 0;
        }
        if (mode == "correlation-save-stability") {
            result = correlation_save_stability(fixture, work, beam, escape,
                                                std::string(argv[6]) == "later");
            std::cout << QJsonDocument(result).toJson(QJsonDocument::Compact).constData() << '\n';
            return 0;
        }
        if (mode == "correlation-template") {
            result = template_persistence(fixture, work);
            std::cout << QJsonDocument(result).toJson(QJsonDocument::Compact).constData() << '\n';
            return 0;
        }
        if (mode == "correlation-rename") {
            result = rename_lifecycle(fixture, work, escape);
            std::cout << QJsonDocument(result).toJson(QJsonDocument::Compact).constData() << '\n';
            return 0;
        }
        if (mode == "correlation-single" || mode == "correlation-cancel") {
            result = correlation_lifecycle(mode, fixture, work, beam, escape == "history",
                                           escape == "template");
            std::cout << QJsonDocument(result).toJson(QJsonDocument::Compact).constData() << '\n';
            return 0;
        }
        edi_app::Session session(nullptr);
        if (!session.createProject("Scratch", ""))
            throw std::runtime_error("create project refused");
        auto& view = *session.project();
        if (mode == "identity") {
            configure(view, beam, false);
            const bool experiments = escape == "experiment";
            const std::string spelling = argv[6];
            const int occupied = argc > 7 ? std::stoi(argv[7]) : 1;
            for (int i = 1; i < occupied; ++i) {
                if (!(experiments ? view.createExperiment() : view.createStructure()))
                    throw std::runtime_error("identity setup creation refused");
            }
            for (int i = 0; i < occupied; ++i) {
                const auto name = spelling + std::to_string(i + 1);
                if (experiments)
                    view.experimentModels()[i]->setName(QString::fromStdString(name));
                else {
                    const auto old_name = view.project().structures[static_cast<std::size_t>(i)]->name.value();
                    view.structureModels()[i]->setName(QString::fromStdString(name));
                    // Fixture setup: retain the loaded link identities when choosing user
                    // spellings.
                    auto& project = const_cast<edi::Project&>(view.project());
                    for (auto& experiment : project.experiments)
                        for (auto& link : experiment->linked_structures)
                            if (link->structure_id.value() == old_name) link->structure_id = name;
                }
            }
            result["before"] = state(view);
            const QString before_refusal = save_refusal(session, work + "/before-saved");
            result["beforeSaved"] = before_refusal.isEmpty();
            result["beforeSaveError"] = before_refusal;
            result["created"] = experiments ? view.createExperiment() : view.createStructure();
            result["after"] = state(view);
            view.undo();
            result["undone"] = state(view);
            result["recreated"] = experiments ? view.createExperiment() : view.createStructure();
            const auto saved = work + "/saved";
            const QString refusal = save_refusal(session, saved);
            result["saved"] = refusal.isEmpty();
            result["saveError"] = refusal;
            if (result["saved"].toBool()) {
                session.closeProject();
                result["opened"] = session.openProject(QUrl::fromLocalFile(saved));
                if (result["opened"].toBool()) result["reopened"] = state(*session.project());
            }
        } else if (mode == "structure") {
            result["created"] = create(view);
            result["first"] = state(view);
            result["createdSecond"] = create(view);
            result["second"] = state(view);
            view.undo();
            result["undo"] = state(view);
        } else if (mode == "links") {
            if (!create(view) || !create(view))
                throw std::runtime_error("Create structure unavailable");
            view.createExperiment();
            result["newExperiment"] = state(view);
            if (!create(view)) throw std::runtime_error("third structure creation refused");
            if (escape == "link-new") {
                auto& p = const_cast<edi::Project&>(view.project());
                edi::LinkedStructure link;
                link.structure_id = p.structures.back()->name.value();
                p.experiments[0]->linked_structures.push_back(link);
            }
            result["newStructure"] = state(view);
            view.removeStructure(0);
            result["removed"] = state(view);
            result["messages"] = messages(session);
            view.undo();
            result["undo"] = state(view);
        } else {
            configure(view, beam, mode == "renamed");
            result["before"] = state(view);
            const QString input = fixture + "/" + QString::fromLocal8Bit(argv[6]);
            const QString source = work + "/" + QFileInfo(input).fileName();
            std::filesystem::copy_file(input.toStdString(), source.toStdString(),
                                       std::filesystem::copy_options::overwrite_existing);
            const int previous_messages = session.loadWarnings()->count();
            result["loaded"] = load(view, 0, source);
            if (escape == "retain-nonpositive" && result["loaded"].toBool()) {
                auto& p = const_cast<edi::Project&>(view.project());
                auto& d = *p.experiments[0]->data;
                auto axis = d.two_theta.get();
                axis->push_back(18.0);
                d.two_theta = axis;
                auto intensity = d.intensity_meas.get();
                intensity.push_back(0.0);
                d.intensity_meas = intensity;
                auto sigma = d.intensity_meas_su.get();
                sigma.push_back(1.0);
                d.intensity_meas_su = sigma;
            }
            result["after"] = state(view);
            QJsonArray import_messages;
            const auto all_messages = messages(session);
            for (int i = previous_messages; i < all_messages.size(); ++i)
                import_messages.append(all_messages[i]);
            result["messages"] = import_messages;
            result["typeRefused"] = !view.setExperimentType(
                0, "beamMode", beam == "tof" ? "constant wavelength" : "time-of-flight");
            result["afterTypeAttempt"] = state(view);
            view.currentExperiment()->setRange(25, 28, 0.75);
            result["rangeRefused"] = !view.currentExperiment()->lastError().isEmpty();
            result["afterRangeAttempt"] = state(view);
            if (mode == "mixed") {
                result["createdExtra"] = view.createExperiment();
                result["mixed"] = state(view);
                auto& p = const_cast<edi::Project&>(view.project());
                p.experiments[0]->linked_structures[0]->scale.free = true;
                p.calculate();
                QJsonArray counts;
                for (const auto& e : p.experiments)
                    counts.append(static_cast<int>(e->data->intensity_calc.values().size()));
                result["calculated"] = counts;
                // The new experiment is the one shown, and a Single fit takes no other in its place.
                result["shown"] = view.currentExperiment()->name();
                try {
                    p.fit();
                } catch (const std::exception& refusal) {
                    result["shownFitRefusal"] = refusal.what();
                }
                view.setCurrentExperimentIndex(0);
                const auto fit = p.fit();
                result["fitPoints"] = static_cast<int>(fit.n_points_loaded);
                result["afterFit"] = state(view);
            } else if (mode != "counts") {
                const QString saved = work + "/saved";
                save_as(session, saved);
                result["saved"] = true;
                session.closeProject();
                std::filesystem::remove(source.toStdString());
                if (escape == "source-reopen") {
                    std::ifstream reopened(source.toStdString());
                    if (!reopened) throw std::runtime_error("external data required on reopen");
                }
                result["opened"] = session.openProject(QUrl::fromLocalFile(saved));
                if (!result["opened"].toBool())
                    throw std::runtime_error("saved project did not reopen: " +
                                             session.lastError().toStdString());
                result["reopened"] = state(*session.project());
                result["reopenedTypeRefused"] = !session.project()->setExperimentType(
                    0, "beamMode", beam == "tof" ? "constant wavelength" : "time-of-flight");
                result["afterReopenedTypeAttempt"] = state(*session.project());
                session.project()->currentExperiment()->setRange(25, 28, 0.75);
                result["reopenedRangeRefused"] =
                    !session.project()->currentExperiment()->lastError().isEmpty();
                result["afterReopenedRangeAttempt"] = state(*session.project());
                edi_app::Session imported(nullptr);
                imported.createProject("Imported", "");
                auto& opened = *imported.project();
                for (const auto& entry :
                     std::filesystem::directory_iterator(saved.toStdString() + "/structures")) {
                    if (!opened.loadStructure(
                            QUrl::fromLocalFile(QString::fromStdString(entry.path().string()))))
                        throw std::runtime_error("saved structure import refused");
                }
                QList<QUrl> experimentFiles;
                for (const auto& entry :
                     std::filesystem::directory_iterator(saved.toStdString() + "/experiments")) {
                    experimentFiles.append(
                        QUrl::fromLocalFile(QString::fromStdString(entry.path().string())));
                }
                if (!opened.loadExperiments(experimentFiles))
                    throw std::runtime_error("saved experiment import refused");
                result["ediImported"] = state(opened);
                result["ediLoadSucceeded"] =
                    load(opened, 0, fixture + "/" + beam + "/three_columns/pattern.xye");
                result["afterEdiLoadAttempt"] = state(opened);
                edi_app::Session live(nullptr);
                live.createProject("Live", "");
                auto& v = *live.project();
                configure(v, beam, mode == "renamed");
                result["beforeLive"] = state(v);
                result["firstLoad"] = load(v, 0, input);
                result["firstData"] = state(v);
                v.undo();
                result["undoFirst"] = state(v);
                result["undoTypeEditable"] = v.setExperimentType(
                    0, "beamMode", beam == "tof" ? "constant wavelength" : "time-of-flight");
                result["afterUndoTypeEdit"] = state(v);
                v.currentExperiment()->setRange(31, 34, 0.75);
                result["undoRangeEditable"] = v.currentExperiment()->lastError().isEmpty();
                result["afterUndoRangeEdit"] = state(v);
                edi_app::Session replaced(nullptr);
                replaced.createProject("Replaced", "");
                auto& r = *replaced.project();
                configure(r, beam, mode == "renamed");
                result["loadBeforeReplacement"] = load(r, 0, input);
                result["dataBeforeReplacement"] = state(r);
                const QString replacement = work + "/replacement.xye";
                std::filesystem::copy_file(
                    (fixture + "/" + beam + "/three_columns/pattern.xye").toStdString(),
                    replacement.toStdString());
                result["secondLoad"] = load(r, 0, replacement);
                result["secondData"] = state(r);
                r.undo();
                result["undoSecond"] = state(r);
                r.undo();
                result["undoEarlier"] = state(r);
                result["replacedTypeRefused"] = !r.setExperimentType(
                    0, "beamMode", beam == "tof" ? "constant wavelength" : "time-of-flight");
                r.currentExperiment()->setRange(31, 34, 0.75);
                result["replacedRangeRefused"] = !r.currentExperiment()->lastError().isEmpty();
                result["afterReplacedEdits"] = state(r);
            }
        }
    } catch (const std::exception& error) {
        result["error"] = error.what();
    }
    std::cout << QJsonDocument(result).toJson(QJsonDocument::Compact).constData() << '\n';
}
