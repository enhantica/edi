// SPDX-License-Identifier: BSD-3-Clause
#include "edi/hdf5_blocks.hpp"
#include "edi/report_model.hpp"
#include "identity_bridge.hpp"
#include "utc_time.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <format>
#include <iomanip>
#include <limits>
#include <map>
#include <numeric>
#include <unordered_map>
#include <unordered_set>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <tuple>
#include <type_traits>
#include <utility>

#include "edi/categories.hpp"
#include "edi/correlation_matrix.hpp"
#include "edi/data_load.hpp"
#include "edi/selectors.hpp"
#include "edi/display.hpp"
#include "edi/duration_text.hpp"
#include "edi/edit.hpp"
#include "edi/fit_notes.hpp"
#include "edi/fit_reading.hpp"
#include "edi/fit_sequence.hpp"
#include "edi/pattern_export.hpp"
#include "edi/fittability.hpp"
#include "edi/io.hpp"
#include "edi/magnetic_cell.hpp"
#include "edi/model.hpp"
#include "edi/palette.hpp"
#include "edi/report.hpp"
#include "edi/parameter_spec.hpp"
#include "edi/parameter_walk.hpp"
#include "crysta/dictionary_items.hpp"
#include "edi/presentation.hpp"
#include "edi/pattern_export.hpp"
#include "edi/scan.hpp"
#include "edi/structure_scene.hpp"
#include "edi/su_text.hpp"
#include "edi/symmetry.hpp"
#include "edi/version.hpp"

namespace edi {

namespace {


std::string shortest(double value) {
    char buffer[64];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    return std::string(buffer, result.ptr);
}

// The time the report is made, in the reader's local time with its offset from UTC (the owner, 2026-12-08).
std::string local_now() {
    const std::time_t now = std::time(nullptr);
    std::tm parts{};
#ifdef _WIN32
    localtime_s(&parts, &now);
#else
    localtime_r(&now, &parts);
#endif
    char stamp[32];
    char offset[16];
    std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M", &parts);
    std::strftime(offset, sizeof(offset), "%z", &parts);
    // "+0100" written as "UTC+01:00".
    std::string zone = "UTC";
    if (std::strlen(offset) == 5) zone += std::string(offset, 3) + ":" + std::string(offset + 3, 2);
    return std::string(stamp) + " " + zone;
}

// A parameter's number as every surface shows it (the dictionary bridge): a value the space group fixes as its
// fraction, one with an s.u. in the project's spelling, any other by its dictionary format. `su` is the one shown for it
// (table_uncertainty).
ReportValue value_of(const Parameter& parameter, const crysta::Uncertainty& su, const std::string& rule,
                     std::string_view variant = {}) {
    ReportValue out;
    out.value = parameter.value.get();
    if (su.is_known() && *su != 0.0 && std::isfinite(out.value) &&
        parameter.dependence != Dependence::SymmetryFixed) {
        out.su.emplace(*su);
    }
    out.text = parameter.spec != nullptr ? display_text(parameter, su, rule, variant) : shortest(out.value);
    // Very large or small numbers in scientific notation, as the parameter tables write them (owner record
    // 2026-11-09).
    out.text = table_text(out.value, out.text, true);
    return out;
}

// The value cells of the tables with no s.u. column of their own: the value, with "(undetermined)" after it when its
// s.u. reads undetermined (su_undetermined), so every table of the report says what its parameter table says.
struct ValueCells {
    std::string rule;
    std::unordered_set<const Parameter*> undetermined;
    std::unordered_map<const Parameter*, crysta::Uncertainty> listed;  // fixed since its fit: the s.u. the fit's list has
    std::string operator()(const Parameter& parameter, std::string_view variant = {}) const {
        if (!undetermined.contains(&parameter)) {
            const auto found = listed.find(&parameter);
            return value_of(parameter, found != listed.end() ? found->second : parameter.uncertainty.get(), rule, variant).text;
        }
        const double value = parameter.value.get();
        return table_text(value, undetermined_text(value), true) + " (" + std::string(kUndefinedSu) + ")";
    }
};

ValueCells value_cells(const Project& project, const std::string& rule, bool marked) {
    ValueCells out{rule, {}, {}};
    if (!marked) return out;
    std::optional<std::set<std::string>> varied;
    const auto marks = [&]() -> const auto& {
        if (!varied) varied = marked_now(const_cast<Project&>(project));  // only read
        return *varied;
    };
    for (const NamedParameter& named : named_parameters(project)) {
        if (su_undetermined(*named.parameter)) {
            out.undetermined.insert(named.parameter);
        } else if (named.parameter->uncertainty.get().is_none() && !named.parameter->free.get()) {
            const crysta::Uncertainty su = table_uncertainty(project, *named.parameter, named.unique_name, marks);
            if (su.is_known() && *su != 0.0) out.listed.emplace(named.parameter, su);
        }
    }
    return out;
}

// A parameter's label and units, from the dictionary, for its variant (an atom site's ADP type).
std::string label_of(const Parameter& parameter, const std::string& fallback, std::string_view variant = {}) {
    return parameter.spec != nullptr ? label(uid_of(*parameter.spec), variant) : fallback;
}

std::string units_of(const Parameter& parameter, std::string_view variant = {}) {
    return parameter.spec != nullptr ? units_label(uid_of(*parameter.spec), variant) : std::string();
}

// The variant every row of a table column shares, for its header; the base item's when the rows differ.
std::string shared_variant(const std::vector<std::string>& variants) {
    if (variants.empty() || std::any_of(variants.begin(), variants.end(),
                                        [&variants](const std::string& v) { return v != variants.front(); })) {
        return {};
    }
    return variants.front();
}

// An atom site's ADP type as a table names it: the file's word, but the β tensor by its sign.
std::string adp_type_text(const std::string& type) {
    return type == "beta" ? option_label("atom_site.adp_type", type) : type;
}

// A table's column header for item `uid`: its dictionary label, with its units in brackets.
std::string header(std::string_view uid, std::string_view variant = {}) {
    const std::string units = units_label(uid, variant);
    return units.empty() ? shown_label(uid, variant) : shown_label(uid, variant) + " (" + units + ")";
}

// A number of item `uid`, by its dictionary format for `variant` and the rule for numbers (shown_text); an empty cell
// for one that is not finite.
std::string formatted(std::string_view uid, double value, std::string_view variant = {}) {
    return std::isfinite(value) ? shown_text(uid, value, variant) : std::string();
}

void add_fields(std::vector<ReportRow>& rows, const std::vector<CategoryField>& fields, const ValueCells& cells) {
    for (const CategoryField& field : fields) {
        if (field.parameter == nullptr || (!field.used_by_profile && !field.parameter->free.get())) {
            continue;
        }
        rows.push_back({label_of(*field.parameter, field.name), cells(*field.parameter),
                        units_of(*field.parameter)});
    }
}

std::string status_word(const FitResultRecord& result) {
    if (result.stopping_rule == "best_state") {
        return "Best state kept";
    }
    if (result.exit_reason == "done") {
        return "Success";
    }
    if (result.exit_reason == "max_iter") {
        return "Max iterations";
    }
    if (result.exit_reason == "no_step") {
        return "No step";
    }
    if (result.exit_reason == "not_physical") {
        return "Not physical";
    }
    if (result.exit_reason == "cancelled") {
        return "Stopped";
    }
    return result.success ? "Success" : "Failed";
}

// A dataset's status by the reason its row holds; "Failed" where it holds none.
std::string status_word(const ScanResultIndex::Row& row) {
    if (row.converged) return "Success";
    if (row.termination == "max_iter_exhausted") return "Max iterations";
    if (row.termination == "no_accepted_step") return "No step";
    if (row.termination == "not_physical") return "Not physical";
    return "Failed";
}

std::string fitting_mode_name(const std::string& mode) {
    return option_label("fitting_mode.type", mode.empty() ? "single" : mode);
}

// The pairs of correlation rows over their parameters, in the order the rows first name them: the names and the full
// matrix, NaN for a pair no row gives.
// The rows' parameters in the fit's order and their matrix, leaving out the parameters named with any of `hidden`.
void matrix_of_rows(const std::vector<const FitParameterCorrelation*>& rows, const std::vector<std::string>& hidden,
                    std::vector<std::string>& names, std::vector<double>& matrix) {
    const auto shown = [&hidden](const std::string& name) {
        return std::none_of(hidden.begin(), hidden.end(),
                            [&name](const std::string& prefix) { return name.starts_with(prefix); });
    };
    std::map<std::string, std::size_t> index;
    for (const FitParameterCorrelation* row : rows) {
        for (const std::string* name : {&row->parameter_unique_name_i.value(), &row->parameter_unique_name_j.value()}) {
            if (shown(*name) && !index.contains(*name)) {
                index.emplace(*name, names.size());
                names.push_back(*name);
            }
        }
    }
    const std::size_t n = names.size();
    matrix.assign(n * n, std::numeric_limits<double>::quiet_NaN());
    for (const FitParameterCorrelation* row : rows) {
        const auto i = index.find(row->parameter_unique_name_i.value());
        const auto j = index.find(row->parameter_unique_name_j.value());
        if (i != index.end() && j != index.end()) {
            const double value = row->correlation.get();
            matrix[i->second * n + j->second] = value;
            matrix[j->second * n + i->second] = value;
        }
    }
}

// The correlation chart as the Correlations tab draws it: the fit's pairs, the parameters whose strongest correlation
// reaches the level, at most as many as asked, in the fit's order. A scan's are its template file's (`scan_file`), as
// the tab shows a dataset's: the table its fit made (edi ADR-0034), else the rows read with it, else the saved rows
// that name it. Without a fit and without pairs there is no chart.
std::optional<ReportCorrelations> correlations_of(const Project& project, const ReportOptions& options,
                                                  const std::string* scan_file, bool fitted) {
    const std::optional<double>& level = options.correlation_level;
    std::vector<std::string> names;
    std::vector<double> matrix;
    std::vector<const FitParameterCorrelation*> rows;
    const auto& results = project.fit_result.scan_results;
    const auto found = scan_file != nullptr ? results.find(*scan_file) : results.end();
    if (found != results.end() && found->second && found->second->correlations &&
        found->second->correlations->names && found->second->correlations->values) {
        // The table's pairs i < j, row by row.
        names = *found->second->correlations->names;
        const std::vector<double>& pairs = *found->second->correlations->values;
        const std::size_t n = names.size();
        matrix.assign(n * n, std::numeric_limits<double>::quiet_NaN());
        std::size_t at = 0;
        for (std::size_t i = 0; i < n; ++i) {
            for (std::size_t j = i + 1; j < n && at < pairs.size(); ++j, ++at) {
                matrix[i * n + j] = pairs[at];
                matrix[j * n + i] = pairs[at];
            }
        }
    } else {
        if (found != results.end() && found->second) {
            for (const auto& row : found->second->read_rows) {
                rows.push_back(row.get());
            }
        } else {
            for (const auto& row : project.fit_result.correlations) {
                if (scan_file != nullptr ? row->file_path.value() == *scan_file : row->file_path.empty()) {
                    rows.push_back(row.get());
                }
            }
        }
        // In a fit of several experiments, the chart of one, as the Correlations tab shows it.
        std::vector<std::string> experiments;
        for (const auto& experiment : project.experiments) {
            experiments.push_back(experiment->name.value());
        }
        const std::size_t shown = options.correlation_experiment < experiments.size() ? options.correlation_experiment : 0;
        matrix_of_rows(rows, other_experiment_prefixes(experiments, shown), names, matrix);
    }
    // A disabled linked structure's or link's parameter is in no chart, a file's saved pairs included, and the shown
    // bank's disabled phases are not in its chart (reviews 23 and 24).
    {
        const std::size_t bank = options.correlation_experiment < project.experiments.size() ? options.correlation_experiment : 0;
        drop_correlation_names(names, matrix,
                               correlation_hidden_names(const_cast<Project&>(project),
                                                        project.experiments.empty() ? std::nullopt
                                                                                    : std::optional<std::size_t>(bank)));
    }
    if (!fitted && names.empty()) {
        return std::nullopt;
    }
    ReportCorrelations out;
    const std::size_t n = names.size();
    out.available = static_cast<int>(n);
    if (n < 2) {
        out.empty_text = "No correlations yet";
        return out;
    }
    const CorrelationMatrix full{names, matrix};
    const std::vector<double> strengths = correlation_strengths(full);
    // A level keeps every parameter reaching it, as the Correlations tab does; with none, diffraction-lib's automatic
    // rule, and the five strongest when a tie keeps more at every level.
    std::size_t count = n;
    if (level.has_value()) {
        out.level = *level;
    } else if (const std::optional<double> automatic = correlation_default_level(strengths)) {
        out.level = *automatic;
    } else {
        count = kDefaultCorrelatedParameters;
        out.level = correlation_level_for_count(strengths, count);
    }
    CorrelationSelection shown = correlation_matrix(full, out.level, count);
    if (shown.labels.empty()) {
        out.empty_text = "No pairs at this level";
        return out;
    }
    out.labels = std::move(shown.labels);
    out.values = std::move(shown.values);
    return out;
}

// A scan's template dataset as the app shows it (edi ADR-0036 §3): the declared template file, else the first file,
// as the app opens a scan; the dataset's model comes from the reader the app and the pattern export use
// (scan_point_model), so the report shows what they show. Its pattern is calculated, so the report draws the structure
// and the calculated pattern of the dataset it reports. Also the scan's counts.
struct ScanTemplate {
    Project project;
    std::string file;
    std::optional<ScanResultIndex::Row> row;  ///< its stored attempt, a refusal included
    bool values = false;                      ///< that attempt produced values (scan_row_fitted)
    // Files attempted, fitted (with values, as scan_row_fitted decides), converged.
    std::size_t files = 0, attempted = 0, fitted = 0, converged = 0;
    std::size_t changed = 0;  ///< files whose data changed since their fit, in none of the counts
    std::optional<std::size_t> place{};  ///< the template dataset's place among the scan's datasets
};

ScanTemplate scan_template_of(const Project& scan) {
    const ScanDatasets datasets = scan_datasets(scan);
    ScanTemplate out{scan, effective_scan_template_file(scan, datasets), std::nullopt};
    const std::string& file = out.file;
    if (file.empty()) {
        return out;
    }
    const ScanPlaces places = scan_places(datasets);
    ScanResultIndex index = index_scan_results(scan, datasets, places);
    // From what the app has found: a report reads no scan file for this (ADR-0026).
    const ScanFileMemory memory(datasets);
    std::vector<bool> changed(index.rows.size(), false);
    for (std::size_t place = 0; place < changed.size(); ++place) {
        const std::string& fitted = index.rows[place].file_digest;
        if (fitted.empty()) continue;
        const std::string now = memory.remembered(datasets, place);
        changed[place] = !now.empty() && now != fitted;
    }
    (void)mark_changed_rows(scan, index, std::move(changed));
    out.changed = index.changed;
    out.files = datasets.files.size();
    if (const auto found = places.find(file); found != places.end()) {
        out.place = found->second;
    }
    if (!index.error.empty()) throw std::invalid_argument(index.error);
    for (std::size_t place = 0; place < index.rows.size(); ++place) {
        if (index.rows[place].offset < 0 || index.rows[place].changed) continue;
        ++out.attempted;
        if (scan_row_fitted(index, place)) ++out.fitted;
        if (index.rows[place].converged) ++out.converged;
    }
    if (!out.place) return out;
    if (index.rows[*out.place].offset >= 0) out.row = index.rows[*out.place];
    out.values = scan_row_fitted(index, *out.place);
    // The dataset's saved results as the pattern export writes them, from the same reader: a refusal keeps the
    // template's values.
    out.project = scan_point_model(scan, datasets, index, datasets.joint() ? SeriesBankRule(scan) : SeriesBankRule(),
                                   *out.place);
    return out;
}

// The structure view as the app's opens: the default scene options in the view's element colours, the home view, the
// report's viewport.
void add_scene(ReportStructure& out, const Structure& structure, ColorScheme colours) {
    const SceneSource source = capture_scene(structure);
    SceneOptions options;
    options.colors = colours;
    // The element legend is drawn flat on the report's white paper, so its colours are made readable there
    // (ADR-0047); the spheres keep the scheme's.
    const auto readable_legend = [](StructureScene& scene) {
        for (SceneLegendEntry& entry : scene.legend) {
            char hex[8];
            std::snprintf(hex, sizeof(hex), "#%02X%02X%02X", entry.color.r, entry.color.g, entry.color.b);
            const std::string readable = readable_colour(hex, "#FFFFFF");
            entry.color = {static_cast<std::uint8_t>(std::stoi(readable.substr(1, 2), nullptr, 16)),
                           static_cast<std::uint8_t>(std::stoi(readable.substr(3, 2), nullptr, 16)),
                           static_cast<std::uint8_t>(std::stoi(readable.substr(5, 2), nullptr, 16))};
        }
    };
    out.scene = present_structure(source, options);
    readable_legend(out.scene);
    out.view = default_view(out.scene);
    out.drawing = scene_drawing(out.scene, kReportViewport);
    for (int axis = 0; axis != 3; ++axis) {
        out.along.push_back(view_along(out.scene, axis));
    }
    SceneOptions labelled = options;
    labelled.labels = true;
    out.labels = present_structure(source, labelled).labels;
    const bool magnetic = !out.scene.moments.empty() || !source.magnetic_sites.empty();
    std::vector<AtomSubset> choices{AtomSubset::All, AtomSubset::AsymmetricUnit};
    if (magnetic) {
        choices.push_back(AtomSubset::AsymmetricMagnetic);
        choices.push_back(AtomSubset::MagneticAtoms);
    }
    choices.push_back(AtomSubset::None);
    for (const ColorScheme scheme : {ColorScheme::Jmol, ColorScheme::Vesta}) {
        for (const AtomSubset atoms : choices) {
            SceneOptions chosen = options;
            chosen.colors = scheme;
            chosen.atoms = atoms;
            ReportStructure::Variant variant{scheme, atoms, present_structure(source, chosen), {}};
            variant.drawing = scene_drawing(variant.scene, kReportViewport);
            readable_legend(variant.scene);
            out.variants.push_back(std::move(variant));
        }
    }
}

// The pattern chart over the full range, undecimated and linear. The Charts options act on the source, so the panes
// stay present_pattern's: no residual column without the residual, no phases without the ticks. The measured series
// takes the style row of `place`, the experiment's place, or a scan's template dataset's among its datasets.
ReportPattern pattern_of(const Project& project, std::size_t index, const ReportOptions& options, std::size_t place) {
    PatternSource source =
        capture_pattern(project, index, options.x_axis);
    source.experiment_place = place;
    const bool not_physical = source.calc_not_physical().value_or(false);
    if (!options.residual) {
        source.resid = nullptr;
    }
    if (!options.bragg_ticks) {
        source.phases.clear();
    }
    ReportPattern out;
    // Every reader of the report shows the title: the page, the PDF, the notebook and the app.
    out.title = reliability_text(project, index);
    if (not_physical) {
        out.title += out.title.empty() ? "" : " \xC2\xB7 ";
        out.title += "Not physical: negative surface roughness factor";
    }
    // Each structure's curve is presented too: a browser shows or hides it from its toolbar, as the app's Analysis chart
    // does; the app's Report figure leaves it out.
    PatternView view;
    view.structure_curves = true;
    out.presentation = present_pattern(source, view);
    // The app's read-out of each measured point and each tick: lines joined by '\n', each line's coloured pieces by
    // '\x1e', each piece `<style key>\t<text>`.
    for (const PatternSeries& series : out.presentation.series) {
        std::vector<std::string> texts;
        if (series.kind == SeriesKind::Measured || series.kind == SeriesKind::BraggTicks) {
            texts.reserve(series.points.size());
            for (std::size_t point = 0; point < series.points.size(); ++point) {
                std::string text;
                for (const HoverLine& line : hover_readout(source, series, point)) {
                    if (!text.empty()) text += '\n';
                    if (line.segments.empty()) {
                        text += line.style + '\t' + line.text;
                        continue;
                    }
                    for (std::size_t piece = 0; piece < line.segments.size(); ++piece) {
                        if (piece > 0) text += '\x1e';
                        text += line.segments[piece].style + '\t' + line.segments[piece].text;
                    }
                }
                texts.push_back(std::move(text));
            }
        }
        out.hover.push_back(std::move(texts));
    }
    return out;
}

// A single crystal's chart: its reflections' measured F² and s.u., and their calculated F² once calculated, with
// the axes' titles and each point's hover by the dictionary, as the app's chart shows them (edi ADR-0051).
ReportSingleCrystal single_crystal_of(const Project& project, std::size_t index, const std::string& su_rule) {
    const BraggPdExperiment& experiment = *project.experiments[index];
    if (!experiment.reflections.has_value()) {
        throw std::logic_error("a single crystal's chart needs its reflections");
    }
    const ReflnDataBase& reflections = *experiment.reflections;
    ReportSingleCrystal out;
    if (!reflections.rectangular()) {
        label_single_crystal(out, su_rule);
        return out;
    }
    out.h.assign(reflections.index_h.begin(), reflections.index_h.end());
    out.k.assign(reflections.index_k.begin(), reflections.index_k.end());
    out.l.assign(reflections.index_l.begin(), reflections.index_l.end());
    out.meas = reflections.intensity_meas;
    out.su = reflections.intensity_meas_su;
    const std::vector<double>& calc = reflections.intensity_calc.values();
    if (experiment.computed_current() && calc.size() == reflections.size()) {
        out.calc = calc;
    }
    // Which reflections the recorded fit used and why (the next fit's admission when none is held); a project crysta
    // cannot take reports every reflection as used.
    std::optional<ReflectionAdmission> admitted;
    try {
        admitted = fitted_reflection_admission(project, index);
    } catch (const std::exception&) {
        admitted.reset();
    }
    if (admitted && admitted->status.size() == reflections.size()) {
        out.reason.reserve(admitted->status.size());
        for (std::size_t row = 0; row < admitted->status.size(); ++row) {
            const char code = admitted->status[row];
            const bool by_indices = row < admitted->excluded_by_indices.size() && admitted->excluded_by_indices[row];
            out.reason.emplace_back(code == 'o'   ? ""
                                    : code == '<' ? "cutoff"
                                    : code == '-' ? "absent"
                                    : by_indices  ? "indices"
                                                  : "range");
        }
        out.admission = ReportAdmission{admitted->measured,
                                        admitted->unique,
                                        admitted->used,
                                        admitted->excluded,
                                        admitted->absent,
                                        experiment.reflns_merge.value_or("none"),
                                        admitted->r_int,
                                        admitted->r_sigma};
        out.statistics = admission_statistics(*out.admission);
    }
    label_single_crystal(out, su_rule);
    return out;
}

}  // namespace

std::string admission_statistics(const ReportAdmission& admission) {
    const auto ratio = [](const char* uid, const std::optional<double>& value) { return statistic_text(uid, value); };
    return "Measured " + std::to_string(admission.measured) + ", unique " + std::to_string(admission.unique) +
           ", used " + std::to_string(admission.used) + ", excluded " + std::to_string(admission.excluded) +
           ", absent " + std::to_string(admission.absent) + "; merge " +
           option_label("reflns.merge", admission.merge) + "; Rint " + ratio("fit_result_bank.r_int", admission.r_int) + ", R-sigma " +
           ratio("fit_result_bank.r_sigma", admission.r_sigma);
}

std::string left_out_text(const std::string& reason) {
    if (reason == "cutoff") return "Left out of the fit: at or below its cutoff";
    if (reason == "indices") return "Left out of the fit: excluded by its indices";
    if (reason == "range") return "Left out of the fit: in an excluded range";
    if (reason == "absent") return "Left out of the fit: a systematic absence";
    return {};
}

void label_single_crystal(ReportSingleCrystal& crystal, const std::string& su_rule) {
    crystal.name = category_label("refln");
    crystal.x_title = label("refln.intensity_calc");
    crystal.y_title = label("refln.intensity_meas");
    crystal.hover.clear();
    const std::size_t rows = std::min({crystal.h.size(), crystal.k.size(), crystal.l.size(), crystal.meas.size(),
                                       crystal.su.size()});
    for (std::size_t row = 0; row < rows; ++row) {
        const double calc = row < crystal.calc.size() ? crystal.calc[row] : std::nan("");
        std::string text;
        for (const std::string& line : reflection_hover_lines(crystal.h[row], crystal.k[row], crystal.l[row],
                                                              crystal.meas[row], crystal.su[row], calc, true, su_rule)) {
            text += (text.empty() ? "" : "<br>") + line;
        }
        if (row < crystal.reason.size() && !crystal.reason[row].empty()) {
            text += "<br>" + left_out_text(crystal.reason[row]);
        }
        crystal.hover.push_back(std::move(text));
    }
}

namespace {

// A subsection of the report: a category and the title its page shows.
ReportCategory category(const std::string& id) { return {id, category_label(id), {}, {}}; }

// Where an experiment's data lie on its own axis, as a row label and units from the dictionary.
std::pair<std::string, std::string> axis_of(const PdDataBase& data) {
    const char* uid = data.two_theta.has_value() ? "data.two_theta" : "data.time_of_flight";
    return {shown_label(uid), units_label(uid)};
}

// The moment of each site: its components, and for one given by its modulus and two angles those too.
void add_moments(ReportCategory& next, const Structure& structure, const ValueCells& value_cell) {
    const auto& moments = structure.atom_site_moment;
    const bool spherical = std::any_of(moments.begin(), moments.end(), [](const auto& row) { return row->spherical_form.get(); });
    next.table.columns = {header("atom_site_moment.label"), header("atom_site_moment.crystalaxis_x"),
                          header("atom_site_moment.crystalaxis_y"), header("atom_site_moment.crystalaxis_z")};
    if (spherical) {
        for (const char* uid : {"atom_site_moment.spherical_modulus", "atom_site_moment.spherical_polar",
                                "atom_site_moment.spherical_azimuthal"})
            next.table.columns.push_back(header(uid));
    }
    for (const auto& row : moments) {
        std::vector<std::string> cells{row->id.value()};
        for (const Parameter* component : row->parameters()) cells.push_back(value_cell(*component));
        if (spherical) {
            for (const Parameter* input : row->spherical_parameters())
                cells.push_back(row->spherical_form.get() ? value_cell(*input) : std::string());
        }
        next.table.rows.push_back(std::move(cells));
    }
}

// The magnetic form factor of each atom type, with the coefficients its approximation uses.
void add_form_factors(ReportCategory& next, const Structure& structure, const ValueCells& value_cell) {
    next.table.columns = {header("magnetic_form_factor.type_symbol"), header("magnetic_form_factor.ion"),
                          header("magnetic_form_factor.approximation"), header("magnetic_form_factor.j2_coefficient"),
                          header("magnetic_form_factor.j4_coefficient"), header("magnetic_form_factor.j6_coefficient")};
    for (const auto& row : structure.magnetic_form_factors) {
        const std::string& approximation = row->approximation.value();
        std::size_t used = 3;
        std::string shown = approximation;
        try {
            used = detail::magnetic_coefficients_used(approximation);
            shown = option_label("magnetic_form_factor.approximation", approximation);
        } catch (const std::invalid_argument&) {  // NOLINT(bugprone-empty-catch): a word crysta refuses is shown as it is
        }
        std::vector<std::string> cells{row->id.value(), row->ion.value(), shown};
        for (const Parameter* coefficient : row->parameters())
            cells.push_back(cells.size() - 3 < used ? value_cell(*coefficient) : std::string());
        next.table.rows.push_back(std::move(cells));
    }
}

// The amplitudes of one type of symmetry mode, each with its number and the label the file gives it.
void add_modes(ReportCategory& next, const std::string& id, const Structure& structure, const ValueCells& value_cell) {
    std::map<std::string, std::string> labels;
    if (id == "iso_magneticmode") {
        for (const MagneticModeLabel& mode : magnetic_mode_labels(structure)) labels.emplace(mode.number, mode.label);
    } else {
        try {
            for (const DistortionModeRow& mode : distortion_mode_rows(structure))
                if ("iso_" + mode.type + "mode" == id) labels.emplace(mode.number, mode.label);
        } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch): the amplitudes stay, by their numbers
        }
    }
    next.table.columns = {header(id + ".id"), header(id + ".label"), header(id + ".value")};
    for (const auto& row : structure.mode_amplitudes) {
        if ("iso_" + row->type() + "mode" != id) continue;
        const auto found = labels.find(row->number());
        next.table.rows.push_back({row->number(), found != labels.end() ? found->second : std::string(), value_cell(row->value)});
    }
}

// A structure's categories in its page's order, filled as the page shows them; a loop without rows is left out. The
// category walk takes a structure that can be edited; the builder only reads through it.
ReportStructure structure_of(const Structure& structure, const ValueCells& value_cell) {
    auto& walked = const_cast<Structure&>(structure);  // NOLINT(cppcoreguidelines-pro-type-const-cast)
    ReportStructure out;
    out.id = structure.name.value();
    for (const Category& listed : structure_categories(walked)) {
        ReportCategory next = category(listed.id);
        if (listed.id == "space_group") {
            next.rows.push_back({label("space_group.name_h_m"), structure.space_group.name_h_m.value(), ""});
            try {
                next.rows.push_back({label("space_group.it_number"),
                                     std::to_string(space_group_it_number(structure.space_group)), ""});
                next.rows.push_back({"Crystal system", crystal_system_name(structure.space_group), ""});
            } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — an unknown setting names no number or system
            }
        } else if (listed.id == "cell") {
            const Cell& cell = structure.cell;
            for (const Parameter* parameter : {&cell.length_a, &cell.length_b, &cell.length_c, &cell.angle_alpha,
                                               &cell.angle_beta, &cell.angle_gamma}) {
                next.rows.push_back(
                    {label_of(*parameter, ""), value_cell(*parameter), units_of(*parameter)});
            }
        } else if (listed.id == "atom_site") {
            std::map<std::string, int> multiplicity;
            try {
                for (const WyckoffOption& option : wyckoff_positions(structure)) {
                    multiplicity.emplace(option.letter, option.multiplicity);
                }
            } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — no positions: the column stays empty
            }
            // The Wyckoff position as the International Tables write it, the multiplicity then the letter (`1a`).
            // An ADP is labelled and rounded by its site's type: the column by the type every site shares.
            std::vector<std::string> types;
            for (const auto& site : structure.atom_sites) {
                types.push_back(site->adp_type.value());
            }
            next.table.columns = {header("atom_site.id"),          header("atom_site.type_symbol"),
                                  header("atom_site.fract_x"),     header("atom_site.fract_y"),
                                  header("atom_site.fract_z"),     header("atom_site.wyckoff_letter"),
                                  header("atom_site.occupancy"),   header("atom_site.adp_iso", shared_variant(types)),
                                  header("atom_site.adp_type")};
            for (const auto& site : structure.atom_sites) {
                const std::string& letter = site->wyckoff_letter.value();
                const auto found = multiplicity.find(letter);
                next.table.rows.push_back({site->id.value(), site->type_symbol.value(), value_cell(site->fract_x),
                                           value_cell(site->fract_y), value_cell(site->fract_z),
                                           found != multiplicity.end() ? std::to_string(found->second) + letter : letter,
                                           value_cell(site->occupancy),
                                           value_cell(site->adp_iso, site->adp_type.value()),
                                           adp_type_text(site->adp_type.value())});
            }
        } else if (listed.id == "atom_site_aniso") {
            // A tensor is labelled and rounded by its site's type (Uani, Bani or beta).
            std::map<std::string, std::string> type_of;
            for (const auto& site : structure.atom_sites) {
                type_of.emplace(site->id.value(), site->adp_type.value());
            }
            std::vector<std::string> types;
            for (const auto& row : structure.atom_site_aniso) {
                types.push_back(type_of[row->id.value()]);
            }
            // Rows of several types (beta beside U or B) are different quantities: each row then names its type,
            // which gives its units, and no component column claims one.
            const std::string shared = shared_variant(types);
            const bool mixed = !types.empty() && shared.empty();
            static const std::array<const char*, 6> kComponents{
                "atom_site_aniso.adp_11", "atom_site_aniso.adp_22", "atom_site_aniso.adp_33",
                "atom_site_aniso.adp_12", "atom_site_aniso.adp_13", "atom_site_aniso.adp_23"};
            next.table.columns = {header("atom_site_aniso.id")};
            if (mixed) {
                next.table.columns.push_back(header("atom_site.adp_type"));
            }
            for (const char* component : kComponents) {
                next.table.columns.push_back(mixed ? label(component) : header(component, shared));
            }
            for (const auto& row : structure.atom_site_aniso) {
                const std::string& type = type_of[row->id.value()];
                std::vector<std::string> cells{row->id.value()};
                if (mixed) {
                    cells.push_back(adp_type_text(type));
                }
                for (const Parameter* component : {&row->adp_11, &row->adp_22, &row->adp_33, &row->adp_12,
                                                   &row->adp_13, &row->adp_23}) {
                    cells.push_back(value_cell(*component, type));
                }
                next.table.rows.push_back(std::move(cells));
            }
        } else if (listed.id == "scattering_length") {
            next.table.columns = {header("scattering_length.type_symbol"), header("scattering_length.length_fm")};
            for (const auto& [type, length] : structure.scattering_lengths_fm.get()) {
                next.table.rows.push_back({type, formatted("scattering_length.length_fm", length)});
            }
        } else if (listed.id == "atom_site_moment") {
            add_moments(next, structure, value_cell);
        } else if (listed.id == "magnetic_form_factor") {
            add_form_factors(next, structure, value_cell);
        } else if (listed.id.starts_with("iso_") && listed.id.ends_with("mode")) {
            add_modes(next, listed.id, structure, value_cell);
        }
        if (!next.rows.empty() || !next.table.rows.empty()) {
            out.categories.push_back(std::move(next));
        }
    }
    return out;
}

constexpr const char* kNotPhysicalColumn = ", not physical: negative surface roughness factor";

// The measured points, as the Experiment page's points table lists them: the axis value, the measured intensity and
// its s.u., and the calculated intensity and the background when they describe the model, each column to fixed decimals
// (the axis as the reflections' positions, the intensities enough to give the largest measured one four digits, at
// least one). An excluded point is marked, not dropped: by crysta's status when the calculation is current, else by the
// excluded regions.
ReportTable data_table(const BraggPdExperiment& experiment) {
    if (!experiment.data.has_value()) {
        throw std::logic_error("a points table needs measured data");
    }
    const PdDataBase& data = *experiment.data;
    const std::vector<double>& axis = data.axis();
    const std::vector<double>& measured = data.intensity_meas;
    const char* axis_uid = data.two_theta.has_value() ? "data.two_theta" : "data.time_of_flight";
    const bool computed = experiment.computed_current() && data.intensity_calc.size() == axis.size() &&
                          data.intensity_bkg.size() == axis.size();
    const bool status = computed && data.calc_status.size() == axis.size();
    std::vector<bool> excluded(axis.size(), false);
    const std::vector<PointExclusion> rows = point_exclusions(experiment);
    for (std::size_t row = 0; row < axis.size(); ++row) {
        excluded[row] = (status && data.calc_status[row] == "excl") || rows[row].out();
    }
    const bool any_excluded = std::find(excluded.begin(), excluded.end(), true) != excluded.end();
    // Every intensity column keeps one number of decimals for all its rows, chosen from the largest measured value
    // (owner, 2026-10-13): about three significant digits there, one to six decimals. An excluded row's computed
    // values are NaN; its cell stays empty.
    double largest = 0.0;
    for (const double value : measured) {
        if (std::isfinite(value)) {
            largest = std::max(largest, std::abs(value));
        }
    }
    const int decimals = largest > 0.0 ? std::clamp(3 - static_cast<int>(std::floor(std::log10(largest))), 1, 6) : 1;
    const auto cell = [decimals](const std::vector<double>& column, std::size_t row) {
        return row < column.size() && std::isfinite(column[row]) ? fixed_text(column[row], decimals) : std::string();
    };
    ReportTable table;
    table.columns = {header(axis_uid), header("data.intensity_meas"), header("data.intensity_meas_su")};
    if (computed) {
        table.columns.insert(table.columns.end(), {header("data.intensity_calc") + (data.negative_roughness ? kNotPhysicalColumn : ""), header("data.intensity_bkg")});
    }
    if (any_excluded) {
        table.columns.push_back(header("data.calc_status"));
    }
    table.rows.reserve(axis.size());
    for (std::size_t row = 0; row < axis.size(); ++row) {
        std::vector<std::string> cells{formatted(axis_uid, axis[row]), cell(measured, row),
                                       cell(data.intensity_meas_su, row)};
        if (computed) {
            cells.push_back(cell(data.intensity_calc.values(), row));
            cells.push_back(cell(data.intensity_bkg.values(), row));
        }
        if (any_excluded) {
            cells.emplace_back(excluded[row] ? "excluded" : "");
        }
        table.rows.push_back(std::move(cells));
    }
    return table;
}

// The project's file that holds the experiment, as a save names it: the banks of a dataset share one. Its name alone
// when a save would refuse it.
std::string own_file(const Project& project, const BraggPdExperiment& experiment) {
    try {
        return experiment_file(project, experiment.name.value());
    } catch (const std::exception&) {
        return experiment.name.value();
    }
}

// The experiment type: sample, beam, probe and scattering, each by its label.
void add_experiment_type(ReportCategory& next, const BraggPdExperiment& experiment) {
    const ExperimentType& type = experiment.experiment_type;
    const auto row = [](const char* uid, const char* value) {
        return ReportRow{label(uid), option_label(uid, value), ""};
    };
    next.rows = {row("experiment_type.sample_form", token(type.effective_sample_form())),
                 row("experiment_type.beam_mode", token(experiment.effective_beam_mode())),
                 row("experiment_type.radiation_probe", token(type.effective_radiation_probe())),
                 row("experiment_type.scattering_type", token(type.effective_scattering_type()))};
}

// The measured data, or the declared range of a calculation: the points and the ends of their axis, and the points
// table of measured data.
void add_data(ReportCategory& next, const Category& listed, const Project& project,
              const BraggPdExperiment& experiment, const PdDataBase& data) {
    const std::vector<double>& axis = data.axis();
    const auto [name, units] = axis_of(data);
    // Where the observations are: their data file, or the experiment's own file that holds them.
    if (listed.id == "data") {
        next.rows.push_back(
            {"File", experiment.data_file.empty() ? own_file(project, experiment) : experiment.data_file, ""});
    }
    next.rows.push_back({"Points", std::to_string(axis.size()), ""});
    if (!axis.empty()) {
        // Each end and the step by the dictionary format of the axis they belong to.
        const std::string axis_uid = std::string(listed.id) + (data.two_theta.has_value() ? ".two_theta" : ".time_of_flight");
        const auto [low, high] = std::minmax_element(axis.begin(), axis.end());
        next.rows.push_back({name + " min", formatted(axis_uid, *low), units});
        next.rows.push_back({name + " max", formatted(axis_uid, *high), units});
        if (listed.id == "data_range" && axis.size() > 1) {
            next.rows.push_back({name + " step", formatted(axis_uid, std::abs(axis[1] - axis[0])), units});
        }
    }
    if (listed.id == "data") {
        // The report's block holds the calculated columns too, so it is the Data block, not the page's
        // Measured data.
        next.title = "Data";
        next.table = data_table(experiment);
    }
}

void add_extinction(ReportCategory& next, const Category& listed, const BraggPdExperiment& experiment,
                    const ValueCells& value_cell) {
    // The type's label, then its mosaic distribution and items (edi ADR-0049).
    const std::string type = experiment.extinction.type.value_or("none");
    next.rows.push_back({label("extinction.type"), option_label("extinction.type", type), ""});
    if (experiment.extinction.mosaic_distribution) {
        next.rows.push_back({label("extinction.mosaic_distribution"),
                             option_label("extinction.mosaic_distribution",
                                          *experiment.extinction.mosaic_distribution),
                             ""});
    }
    add_fields(next.rows, listed.fields, value_cell);
}

// The background: its type, then its points or its terms.
void add_background(ReportCategory& next, const BraggPdExperiment& experiment, const ValueCells& value_cell) {
    next.rows.push_back(
        {label("background.type"), option_label("background.type", experiment.background_type), ""});
    if (experiment.background_type == "line-segment") {
        const char* axis = experiment.effective_beam_mode() == BeamModeEnum::CONSTANT_WAVELENGTH
                               ? "data.two_theta"
                               : "data.time_of_flight";
        next.table.columns = {header(axis), header("background.intensity")};
        for (const auto& point : experiment.background) {
            next.table.rows.push_back(
                {formatted("background.position", point->position.get()), value_cell(point->intensity)});
        }
    } else {
        next.table.columns = {header("background.order"), header("background.coef")};
        for (const auto& term : experiment.background_terms) {
            next.table.rows.push_back({std::to_string(term->order.get()), value_cell(term->coef)});
        }
    }
}

void add_excluded_regions(ReportCategory& next, const BraggPdExperiment& experiment) {
    // A time-of-flight region by its own variant: its units and format.
    const char* variant = experiment.data.has_value() && experiment.data->time_of_flight.has_value()
                              ? "time-of-flight"
                              : "";
    next.table.columns = {header("excluded_region.start", variant), header("excluded_region.end", variant)};
    const auto add = [&](double start, double end) {
        next.table.rows.push_back({display_text("excluded_region.start", start, variant),
                                   display_text("excluded_region.end", end, variant)});
    };
    const auto regions = excluded_region_ranges(experiment.excluded_regions);
    for (const auto& [start, end] : regions) add(start, end);
    // The points that were not measured too, after the user's regions; many places in one row with their count.
    const auto lines = unmeasured_lines(experiment, regions);
    const bool counted = std::any_of(lines.begin(), lines.end(), [](const auto& line) { return line.places > 1; });
    for (const auto& line : lines) add(line.start, line.end);
    if (counted) {
        next.table.columns.emplace_back("Not measured");
        for (auto& row : next.table.rows) row.emplace_back();
        next.table.rows.back().back() = lines.back().count_text();
    }
}

void add_preferred_orientation(ReportCategory& next, const BraggPdExperiment& experiment, const ValueCells& value_cell) {
    next.table.columns = {header("preferred_orientation.structure_id"), header("preferred_orientation.march_r"),
                          header("preferred_orientation.march_random_fract")};
    for (const auto& row : experiment.preferred_orientation) {
        // A disabled link's texture is in no report table.
        if (!ActiveView::links_of(experiment, row->structure_id.value())) continue;
        next.table.rows.push_back({row->structure_id.value(), value_cell(row->march_r),
                                   value_cell(row->march_random_fract)});
    }
}

void add_microstructure(ReportCategory& next, const Category& listed, const Project& project,
                        const BraggPdExperiment& experiment, const ValueCells& value_cell) {
    // ADR-0129: one row per field a structure's models read, or a free one, as the page shows them.
    namespace names = edi::microstructure;
    const std::string category_id(listed.id);
    const bool shape = listed.id == names::kShapeCategory;
    next.table.columns = {header(category_id + ".structure_id"), "Parameter", "Value"};
    // A disabled phase takes no part, so its sizes and strain are in no report table.
    const auto shown = [&experiment](const auto& row) {
        return ActiveView::links_of(experiment, row->structure_id.value());
    };
    const auto token = [&](const std::string& structure, const char* item, const std::string& value) {
        const std::string uid = names::label(item);
        next.table.rows.push_back({structure, label(uid), option_label(uid, value)});
    };
    const auto fields = [&](const auto& rows) {
        for (const auto& row : rows) {
            if (!shown(row)) continue;
            if constexpr (std::is_same_v<std::decay_t<decltype(*row)>, MicrostructureShape>) {
                token(row->structure_id.value(), "shape", row->shape.value());
            } else {
                token(row->structure_id.value(), "size_model", row->size_model.value());
                token(row->structure_id.value(), "strain_model", row->strain_model.value());
            }
        }
        for (const CategoryField& field : listed.fields) {
            if (field.parameter == nullptr || (!field.used_by_profile && !field.parameter->free.get())) continue;
            for (const auto& row : rows) {
                if (!shown(row)) continue;
                const std::vector<Parameter*> owned = row->parameters();
                if (std::find(owned.begin(), owned.end(), field.parameter) == owned.end()) continue;
                next.table.rows.push_back({row->structure_id.value(), header(names::label(field.name)),
                                           value_cell(*field.parameter)});
            }
        }
    };
    if (shape) {
        fields(experiment.microstructure_shape);
        // What the shape's lengths give: the crystallite's volume, diameter and sizes along each axis.
        for (const auto& row : experiment.microstructure_shape) {
            if (!shown(row)) continue;
            const std::string& structure = row->structure_id.value();
            for (const CrystalliteQuantity& quantity : crystallite_values(project, experiment, structure)) {
                next.table.rows.push_back(
                    {structure, header(names::label(quantity.item)),
                     table_text(quantity.value, crystallite_text(quantity, value_cell.rule), true)});
            }
        }
    } else {
        fields(experiment.sample_broadening);
    }
}

// The coefficients of the structures' size or strain models.
void add_microstructure_coefficients(ReportCategory& next, const Category& listed, const BraggPdExperiment& experiment,
                                     const ValueCells& value_cell) {
    const std::string category_id(listed.id);
    next.table.columns = {header(category_id + ".structure_id"), header(category_id + ".basis_label"),
                          header(category_id + ".value")};
    const auto rows = [&](const auto& loop) {
        for (const auto& row : loop) {
            if (!ActiveView::links_of(experiment, row->structure_id.value())) continue;  // as its sizes and strain
            // The unit goes with the coefficient, as an ellipsoid's and a harmonic's differ in one table.
            const std::string units = units_of(row->value, row->label.value());
            next.table.rows.push_back({row->structure_id.value(),
                                       row->label.value() + (units.empty() ? std::string() : " (" + units + ")"),
                                       value_cell(row->value)});
        }
    };
    if (listed.id == edi::microstructure::kSizeCoefficientCategory) rows(experiment.size_coefficients);
    else rows(experiment.strain_coefficients);
}

// The scattering tables the experiment names.
void add_scattering_source(ReportCategory& next, const BraggPdExperiment& experiment) {
    const std::pair<const char*, const std::optional<std::string>*> sources[] = {
        {"scattering_source.xray_form_factor", &experiment.xray_form_factor},
        {"scattering_source.xray_dispersion", &experiment.xray_dispersion},
        {"scattering_source.neutron_scattering_length", &experiment.neutron_scattering_length}};
    for (const auto& [uid, value] : sources) {
        if (value->has_value() && !value->value().empty()) {
            next.rows.push_back({label(uid), option_label(uid, value->value()), ""});
        }
    }
}

// The time-of-flight calibration's term in 1/d: its row says that the calculation leaves it out.
void mark_reciprocal_not_used(std::vector<ReportRow>& rows, const BraggPdExperiment& experiment, const ValueCells& cells) {
    if (experiment.reflections || experiment.effective_beam_mode() != BeamModeEnum::TIME_OF_FLIGHT) return;
    const Parameter& term = experiment.instrument.calib_d_to_tof_reciprocal;
    if (term.value.get() == 0.0) return;
    const std::string name = label_of(term, "calib_d_to_tof_reciprocal");
    auto row = std::ranges::find(rows, name, &ReportRow::label);
    if (row == rows.end()) row = rows.insert(rows.end(), {name, cells(term), units_of(term)});
    row->label += ", not used";
}

// The atoms whose neutron scattering length is calculated with its real part only, where that matters.
void add_incomplete_lengths(ReportExperiment& out, const Project& project, const BraggPdExperiment& experiment) {
    std::string atoms;
    for (const auto& [type, share] : incomplete_neutron_lengths(project, &experiment))
        atoms += (atoms.empty() ? "" : ", ") + type + " (" + std::to_string(share) + " % of |b|²)";
    if (atoms.empty()) return;
    auto at = std::ranges::find(out.categories, "scattering_source", &ReportCategory::id);
    if (at == out.categories.end()) at = out.categories.insert(out.categories.end(), category("scattering_source"));
    at->rows.push_back({"Imaginary part of the scattering length, not used", atoms, ""});
}

// A single crystal's measured reflections: where they were read from and how many, after the experiment type;
// then each reflection with its calculated F² and normalised residual, as the app's reflection group writes them
// (edi ADR-0049). `reflections_shown`: whether Contents shows the long table; one it leaves out is not made.
void add_measured_reflections(ReportExperiment& out, const Project& project, const BraggPdExperiment& experiment,
                              const ReflnDataBase& reflections, bool reflections_shown) {
    ReportCategory measured{"measured_reflections", "Measured reflections", {}, {}};
    measured.rows = {{"File", experiment.data_file.empty() ? own_file(project, experiment) : experiment.data_file, ""},
                     {category_label("refln"), std::to_string(reflections.size()), ""}};
    out.categories.insert(out.categories.empty() ? out.categories.end() : out.categories.begin() + 1,
                          std::move(measured));
    if (!reflections_shown) return;
    const std::vector<double>& calc = reflections.intensity_calc.values();
    const bool current = experiment.computed_current() && calc.size() == reflections.size();
    ReportCategory next = category("refln");
    next.table.columns = {header("refln.index_h"),        header("refln.index_k"),
                          header("refln.index_l"),        header("refln.intensity_meas"),
                          header("refln.intensity_meas_su"), header("refln.intensity_calc"),
                          "(F² meas \xE2\x88\x92 F² calc)/s.u."};
    for (std::size_t row = 0; reflections.rectangular() && row < reflections.size(); ++row) {
        const double meas = reflections.intensity_meas[row];
        const double su = reflections.intensity_meas_su[row];
        next.table.rows.push_back(
            {std::to_string(reflections.index_h[row]), std::to_string(reflections.index_k[row]),
             std::to_string(reflections.index_l[row]), formatted("refln.intensity_meas", meas),
             formatted("refln.intensity_meas_su", su),
             current ? formatted("refln.intensity_calc", calc[row]) : std::string(),
             current && su > 0.0 ? fixed_text((meas - calc[row]) / su, 2) : std::string()});
    }
    out.categories.push_back(std::move(next));
}

// The reflections the calculation made, as the reference report lists them, each column by its dictionary format.
void add_calculated_reflections(ReportExperiment& out, const BraggPdExperiment& experiment) {
    const PowderReflnDataBase& refln = experiment.refln;
    if (experiment.computed_current() && refln.size() > 0 && experiment.data.has_value()) {
        ReportCategory next = category("refln");
        const char* position_uid = experiment.data->two_theta.has_value() ? "refln.two_theta" : "refln.time_of_flight";
        // A magnetic structure's |F_M⊥|² and total F² + |F_M⊥|² after F² calc, as the app's Reflections table shows
        // them: crysta gives both only when some structure is magnetic (edi ADR-0078).
        const bool magnetic =
            refln.f_m_perp_squared_calc.size() == refln.size() && refln.f_squared_total_calc.size() == refln.size();
        next.table.columns = {header("refln.structure_id"),   header("refln.d_spacing"),
                              header("refln.sin_theta_over_lambda"), header("refln.index_h"),
                              header("refln.index_k"),        header("refln.index_l"),
                              header("refln.f_calc"),         header("refln.f_squared_calc")};
        if (magnetic) {
            next.table.columns.push_back(header("refln.f_m_perp_squared_calc"));
            next.table.columns.push_back(header("refln.f_squared_total_calc"));
        }
        next.table.columns.push_back(header(position_uid));
        // ADR-0129: a phase's apparent sizes and strain after the position, when some phase models them.
        const bool sized = refln.size_lvol.size() == refln.size() && refln.size_larea.size() == refln.size() &&
                           refln.strain.size() == refln.size();
        if (sized) {
            next.table.columns.push_back(header("refln.size_lvol"));
            next.table.columns.push_back(header("refln.size_larea"));
            next.table.columns.push_back(header("refln.strain"));
        }
        for (std::size_t row = 0; row < refln.size(); ++row) {
            std::vector<std::string> cells{refln.structure_id[row],
                                           formatted("refln.d_spacing", refln.d_spacing[row]),
                                           formatted("refln.sin_theta_over_lambda", refln.sin_theta_over_lambda[row]),
                                           formatted("refln.index_h", refln.index_h[row]),
                                           formatted("refln.index_k", refln.index_k[row]),
                                           formatted("refln.index_l", refln.index_l[row]),
                                           formatted("refln.f_calc", refln.f_calc[row]),
                                           formatted("refln.f_squared_calc", refln.f_squared_calc[row])};
            if (magnetic) {
                cells.push_back(formatted("refln.f_m_perp_squared_calc", refln.f_m_perp_squared_calc[row]));
                cells.push_back(formatted("refln.f_squared_total_calc", refln.f_squared_total_calc[row]));
            }
            cells.push_back(formatted(position_uid, refln.position[row]));
            if (sized) {
                cells.push_back(formatted("refln.size_lvol", refln.size_lvol[row]));
                cells.push_back(formatted("refln.size_larea", refln.size_larea[row]));
                cells.push_back(formatted("refln.strain", refln.strain[row]));
            }
            next.table.rows.push_back(std::move(cells));
        }
        out.categories.push_back(std::move(next));
    }
}

// The reflections with a width and a position of their own. They have no group on the page; their values are in Analysis.
void add_special_reflections(ReportExperiment& out, const BraggPdExperiment& experiment, const ValueCells& value_cell) {
    ReportCategory next = category("special_reflection");
    for (const char* item : {"structure_id", "index_h", "index_k", "index_l", "broad_gauss_sigma_0", "broad_lorentz_gamma_0",
                             "calib_d_to_tof_offset"})
        next.table.columns.push_back(header(std::string("special_reflection.") + item));
    for (const auto& row : experiment.special_reflections) {
        if (!ActiveView::links_of(experiment, row->structure_id.value())) continue;
        std::vector<std::string> cells{row->structure_id.value()};
        for (const int index : {row->index_h.get(), row->index_k.get(), row->index_l.get()}) cells.push_back(std::to_string(index));
        for (const Parameter* value : row->parameters()) cells.push_back(value_cell(*value));
        next.table.rows.push_back(std::move(cells));
    }
    if (!next.table.rows.empty()) out.categories.push_back(std::move(next));
}

// An experiment's categories in its page's order, filled as the page shows them, and its calculated reflections when
// they describe the model; a loop without rows is left out.
// The two flags say whether Contents shows the two long tables: one it leaves out is not made.
ReportExperiment experiment_of(const Project& project, const BraggPdExperiment& experiment, const ValueCells& value_cell,
                               bool reflections_shown, bool data_shown) {
    auto& walked = const_cast<BraggPdExperiment&>(experiment);  // NOLINT(cppcoreguidelines-pro-type-const-cast)
    ReportExperiment out;
    out.id = experiment.name.value();
    for (const Category& listed : experiment_categories(walked, true)) {
        if (listed.id == "instrument" && listed.fields.empty()) {
            continue;  // a time-of-flight single crystal's: no instrument parameter to report
        }
        if (listed.id == "data" && !data_shown) continue;
        ReportCategory next = category(listed.id);
        if (listed.id == "experiment_type") {
            add_experiment_type(next, experiment);
        } else if ((listed.id == "data" || listed.id == "data_range") && experiment.data.has_value()) {
            add_data(next, listed, project, experiment, *experiment.data);
        } else if (listed.id == "instrument" || listed.id == "absorption") {
            add_fields(next.rows, listed.fields, value_cell);
            if (listed.id == "instrument") mark_reciprocal_not_used(next.rows, experiment, value_cell);
        } else if (listed.id == "surface_roughness") {
            if (experiment.surface_roughness.declared()) {
                next.rows.push_back({label("surface_roughness.type"),
                                     option_label("surface_roughness.type", experiment.surface_roughness.type.value_or("none")), ""});
                add_fields(next.rows, listed.fields, value_cell);
            }
        } else if (listed.id == "extinction") {
            add_extinction(next, listed, experiment, value_cell);
        } else if (listed.id == "peak_profile") {
            next.rows.push_back({label("peak_profile.function"), option_label("peak_profile.function", effective_peak_type(experiment)), ""});
            add_fields(next.rows, listed.fields, value_cell);
        } else if (listed.id == "instrument_profile") {
            add_fields(next.rows, listed.fields, value_cell);
            add_fields(next.rows, listed.asymmetry, value_cell);
        } else if (listed.id == "background") {
            add_background(next, experiment, value_cell);
        } else if (listed.id == "linked_structure") {
            // A disabled link is in no report table: the view's links.
            const auto links = ActiveView::links_of(experiment);
            const bool extinction = std::any_of(links.begin(), links.end(), [](const auto* link) { return link->has_extinction(); });
            next.table.columns = {header("linked_structure.structure_id"), header("linked_structure.scale")};
            if (extinction) next.table.columns.push_back(header("linked_structure.extinction"));
            for (const LinkedStructure* link : links) {
                std::vector<std::string> cells{link->structure_id.value(), value_cell(link->scale)};
                if (extinction) cells.push_back(link->has_extinction() ? value_cell(link->extinction) : std::string());
                next.table.rows.push_back(std::move(cells));
            }
        } else if (listed.id == "excluded_region") {
            add_excluded_regions(next, experiment);
        } else if (listed.id == "preferred_orientation") {
            add_preferred_orientation(next, experiment, value_cell);
        } else if (listed.id == edi::microstructure::kCategory || listed.id == edi::microstructure::kShapeCategory) {
            add_microstructure(next, listed, project, experiment, value_cell);
        } else if (listed.id == edi::microstructure::kSizeCoefficientCategory ||
                   listed.id == edi::microstructure::kStrainCoefficientCategory) {
            add_microstructure_coefficients(next, listed, experiment, value_cell);
        } else if (listed.id == "scattering_source") {
            add_scattering_source(next, experiment);
        }
        if (!next.rows.empty() || !next.table.rows.empty()) {
            out.categories.push_back(std::move(next));
        }
    }
    add_incomplete_lengths(out, project, experiment);
    add_special_reflections(out, experiment, value_cell);
    if (experiment.reflections.has_value()) {
        add_measured_reflections(out, project, experiment, *experiment.reflections, reflections_shown);
        return out;
    }
    if (reflections_shown) add_calculated_reflections(out, experiment);
    return out;
}

// The stop a fit result names, in words, with its value where it has one.
std::string stopping_text(const FitResultRecord& record) {
    const std::string& rule = record.stopping_rule;
    std::string text = stopping_rule_text(rule);
    if (record.stopping_value && rule != "max_iterations" && rule != "polish_resumes" && rule != "best_state") {
        text += " (" + std::format("{:.3g}", *record.stopping_value) + ")";
    }
    return text;
}

// The minimizer's rows: its type, its iteration limit, its stop rules with their tolerances and its rule for moments.
void add_minimizer(ReportCategory& minimizer, const Project& project) {
    const std::string descent = current_descent_id(project.descent);
    // "Type" under the Minimizer heading: the item's label repeats the heading.
    minimizer.rows = {{"Type", descent.empty() ? "crysta" : "crysta (" + descent + ")", ""},
                      {label("minimizer.max_iterations"),
                       std::to_string(project.minimizer_max_iterations > 0 ? project.minimizer_max_iterations : 50), ""}};
    // The stop rules, declared or crysta's default set (both), and the tolerance each selected rule reads: the declared
    // one, else the value the linked crysta uses (the owner, 2026-12-08).
    const std::string rules =
        project.minimizer_stop_rules.empty() ? "chi_square_change shift_su" : project.minimizer_stop_rules;
    const bool chi = rules.find("chi_square_change") != std::string::npos;
    const bool shift = rules.find("shift_su") != std::string::npos;
    minimizer.rows.push_back({label("minimizer.stop_rules"),
                              chi && shift ? "χ² change or Shift/s.u." : chi ? "χ² change" : "Shift/s.u.", ""});
    if (chi) {
        minimizer.rows.push_back({label("minimizer.chi_square_tolerance"),
                                  formatted("minimizer.chi_square_tolerance",
                                            project.minimizer_chi_square_tolerance > 0.0
                                                ? project.minimizer_chi_square_tolerance
                                                : default_chi_square_tolerance()),
                                  ""});
    }
    if (shift) {
        minimizer.rows.push_back({label("minimizer.shift_tolerance"),
                                  formatted("minimizer.shift_tolerance", project.minimizer_shift_tolerance > 0.0
                                                                             ? project.minimizer_shift_tolerance
                                                                             : default_shift_tolerance()),
                                  ""});
    }
    if (!project.minimizer_moments_near_zero.empty()) {
        minimizer.rows.push_back(
            {label("minimizer.moments_near_zero"),
             option_label("minimizer.moments_near_zero", project.minimizer_moments_near_zero), ""});
    }
}

// The fit result of a scan: its template dataset's row, then the scan's counts. The chart and the values are the start
// dataset's. The scan as a whole is judged by its record, which names the dataset that decided it.
void add_scan_result(ReportCategory& result, const ScanTemplate& scan, const ScanResultIndex::Row& row) {
    result.rows = {{"Dataset", scan.file, ""},
                   {"Dataset status", row.changed ? "Outdated" : status_word(row), ""},
                   {label("fit_result.iterations"), std::to_string(row.iterations), ""},
                   {label("fit_result.reduced_chi_square"),
                    formatted("fit_result.reduced_chi_square", row.reduced_chi_square), ""},
                   {"Files fitted", std::to_string(scan.fitted) + "/" + std::to_string(scan.files), ""},
                   {"Converged", std::to_string(scan.converged), ""},
                   // A refusal is a failed attempt, though it produced no values.
                   {"Failed", std::to_string(scan.attempted - scan.converged), ""}};
    if (scan.changed > 0)
        result.rows.push_back({"Outdated", scan.changed == 1 ? "1 dataset changed since its fit"
                                                             : std::to_string(scan.changed) + " datasets changed since their fit", ""});
}

// The status of a project without a fit result to show.
void add_missing_result(ReportCategory& result, const Project& project, bool scan_fit) {
    // A scan's saved run cannot be shown without its files, but it was fitted.
    const std::string missing = missing_scan_folder(project);
    std::error_code error;
    const bool saved = !missing.empty() && std::filesystem::exists(
                           std::filesystem::path(project.scan_data_root.empty() ? project.path : project.scan_data_root) /
                               "analysis" / "results.csv", error);
    if (saved || !scan_fit) {
        result.rows = {{scan_fit ? "Datasets" : "Overall status",
                        saved ? "Data not found: " + missing : std::string("Not fitted yet"), ""}};
    }
}

// The R factors of a fit, then each powder experiment's own.
void add_r_factors(ReportCategory& result, const Project& project, const FitResultRecord& record) {
    // A single crystal's fit is over F²: crysta records its R(F²) and wR(F²) as the profile pair, which the
    // dictionary names by the sample form.
    const bool single_crystal =
        !project.experiments.empty() &&
        std::all_of(project.experiments.begin(), project.experiments.end(),
                    [](const auto& experiment) { return experiment->reflections.has_value(); });
    const std::string form = single_crystal ? token(SampleFormEnum::SINGLE_CRYSTAL) : std::string();
    if (single_crystal && record.prof_r_factor) {
        result.rows.push_back({label("fit_result.prof_r_factor", form),
                               formatted("fit_result.prof_r_factor", *record.prof_r_factor, form),
                               units_label("fit_result.prof_r_factor", form)});
    }
    if (record.prof_wr_factor) {
        result.rows.push_back({label("fit_result.prof_wr_factor", form),
                               formatted("fit_result.prof_wr_factor", *record.prof_wr_factor, form),
                               units_label("fit_result.prof_wr_factor", form)});
    }
    for (std::size_t i = 0; i < project.experiments.size(); ++i) {
        const FitReading bank = recorded_share(project, i);
        // With no factors of its own an experiment has the whole fit's, which the row above gives.
        if (!single_crystal && bank.of_experiment && bank.prof_wr_factor) {
            result.rows.push_back(
                {label("fit_result_bank.prof_wr_factor") + ", " + project.experiments[i]->name.value(),
                 formatted("fit_result_bank.prof_wr_factor", *bank.prof_wr_factor),
                 units_label("fit_result_bank.prof_wr_factor")});
        }
    }
}

// The fit result of a single or joint fit: its status, its course and its agreement factors.
void add_fit_result(ReportCategory& result, const Project& project, const FitResultRecord& record) {
    result.rows = {{"Overall status", status_word(record), ""},
                   {label("fit_result.fitting_time"), duration_text(record.fitting_time),
                    units_label("fit_result.fitting_time")},
                   {label("fit_result.iterations"), std::to_string(record.iterations), ""}};
    // The result is from before a change of a value it fitted (ADR-0152).
    if (const std::vector<std::string> changed = changed_since_fit_names(project); !changed.empty()) {
        std::string joined;
        for (const std::string& name : changed) joined += (joined.empty() ? "" : ", ") + name;
        result.rows.push_back({"Changed since the fit", joined, ""});
    }
    // What stopped the fit, with its value, and the last step's largest shift/s.u..
    if (!record.stopping_rule.empty()) {
        result.rows.push_back({label("fit_result.stopping_rule"), stopping_text(record), ""});
    }
    if (record.last_shift_su) {
        result.rows.push_back({label("fit_result.last_shift_su"),
                               formatted("fit_result.last_shift_su", *record.last_shift_su), ""});
    }
    // The starting values the fit moved off zero, in one line instead of console notices (owner record
    // 2026-11-08).
    if (!record.start_adjustments.empty()) {
        std::string joined;
        for (const std::string& item : record.start_adjustments) joined += (joined.empty() ? "" : "; ") + item;
        result.rows.push_back({"Starting values adjusted", joined, ""});
    }
    // An agreement factor that was not a number is none, and has no row.
    if (record.reduced_chi_square) {
        result.rows.push_back({label("fit_result.reduced_chi_square"),
                               formatted("fit_result.reduced_chi_square", *record.reduced_chi_square), ""});
    }
    add_r_factors(result, project, record);
}

// The analysis categories: the software, the minimizer, the fitting mode and the fit result (the reference report's
// subsections). A scan's fit result is its dataset's, with the scan's counts.
//
// What was fitted is what the record says, not what the fitting mode and the scan settings, which can change after a fit,
// would fit now.
std::vector<ReportCategory> analysis_of(const Project& project, const std::optional<ScanTemplate>& scan, bool scan_mode) {
    ReportCategory software{"software", "Software", {}, {}};
    software.rows = {{"Framework", "edi " + core_version(), ""}, {category_label("calculator"), "crysta", ""}};
    ReportCategory minimizer = category("minimizer");
    add_minimizer(minimizer, project);
    ReportCategory mode = category("fitting_mode");
    mode.rows = {{label("fitting_mode.type"), fitting_mode_name(project.fitting_mode), ""}};
    ReportCategory result = category("fit_result");
    const FitResultRecord& record = project.fit_result;  // the stopping details beside what the reading gives
    const FitReading recorded = recorded_fit(project);
    const bool own_fit = recorded.of == FitReading::Of::own_values;
    const bool other_fit = recorded.of == FitReading::Of::dataset;
    const bool scan_fit = recorded.held() && !own_fit && !other_fit;
    if (scan && scan->row) {
        add_scan_result(result, *scan, *scan->row);
        if (own_fit) {
            result.rows.push_back({"Last fit", "The project's own data, not this scan: " + status_word(record), ""});
        }
    } else if (own_fit) {
        add_fit_result(result, project, record);
        if (scan_mode) {
            result.rows.push_back({"Last fit", "The project's own data, not this scan", ""});
        }
    } else if (!scan_fit || scan_mode) {
        add_missing_result(result, project, scan_fit);
    }
    if (other_fit) {
        std::string text = recorded.where + ": " + status_word(record);
        if (recorded.reduced_chi_square)
            text += ", " + label("fit_result.reduced_chi_square") + " " +
                    formatted("fit_result.reduced_chi_square", *recorded.reduced_chi_square);
        result.rows.push_back({"Last fit", text + "; as fitted, not checked on the saved values", ""});
    }
    if (scan_fit) {
        std::vector<ReportRow> whole{
            {"Overall status", status_word(record) + (recorded.where.empty() ? "" : " (" + recorded.where + ")"), ""}};
        // A parametric series is one fit of every point, with numbers of its own beside the shown dataset's.
        const auto of_series = [&whole](const char* uid, const std::string& value) {
            whole.push_back({label(uid) + ", whole series", value, units_label(uid)});
        };
        if (recorded.iterations) of_series("fit_result.iterations", std::to_string(*recorded.iterations));
        if (recorded.n_data_points) of_series("fit_result.n_data_points", std::to_string(*recorded.n_data_points));
        if (recorded.n_free_parameters)
            of_series("fit_result.n_free_parameters", std::to_string(*recorded.n_free_parameters));
        if (recorded.reduced_chi_square)
            of_series("fit_result.reduced_chi_square",
                      formatted("fit_result.reduced_chi_square", *recorded.reduced_chi_square));
        result.rows.insert(result.rows.begin(), whole.begin(), whole.end());
        if (!scan || !scan->row) {
            result.rows.push_back({"Last fit", "A scan; the values here are its start values", ""});
        }
    }
    // Every key starts with a capital, as every label does: the minimizer's type read "minimizer".
    for (ReportCategory* each : {&software, &minimizer, &mode, &result})
        for (ReportRow& row : each->rows)
            if (!row.label.empty() && row.label[0] >= 'a' && row.label[0] <= 'z') row.label[0] = static_cast<char>(row.label[0] - 'a' + 'A');
    return {software, minimizer, mode, result};
}

// Whether a fit can free each parameter, by crysta's rule (edi ADR-0053), keyed by unique name. Judged on a copy, so
// the report does not depend on when the project's own marks were last refreshed.
std::unordered_map<std::string, bool> fittable_of(const Project& project) {
    Project copy = project;
    refresh_fittability(copy);
    std::unordered_map<std::string, bool> out;
    for (const NamedParameter& named : named_parameters(copy)) {
        out.emplace(named.unique_name, named.parameter->fit_blocker == FitBlocker::None);
    }
    return out;
}

// The aliases and constraints, as the Analysis page's tables list them; a category for each kind the project holds
// (edi ADR-0079).
std::vector<ReportCategory> relations_of(const Project& project) {
    std::vector<ReportCategory> out;
    const ActiveView view(project);  // the one view of what a disabled link hides (reviews 31 and 32)
    const std::vector<const ParameterAlias*> shown_aliases = view.aliases();
    const std::vector<const ParameterConstraint*> shown_constraints = view.constraints();
    if (!shown_aliases.empty()) {
        ReportCategory aliases = category("alias");
        aliases.table.columns = {label("alias.id"), label("alias.parameter_unique_name")};
        for (const ParameterAlias* alias : shown_aliases) {
            aliases.table.rows.push_back({alias->id.value(), alias->parameter_unique_name.value()});
        }
        out.push_back(std::move(aliases));
    }
    if (!shown_constraints.empty()) {
        ReportCategory constraints = category("constraint");
        constraints.table.columns = {label("constraint.id"), label("constraint.expression"),
                                     label("constraint.enabled")};
        for (const ParameterConstraint* constraint : shown_constraints) {
            constraints.table.rows.push_back(
                {constraint->id.value(), constraint->expression.value(), constraint->enabled.get() ? "Yes" : "No"});
        }
        out.push_back(std::move(constraints));
    }
    return out;
}

}  // namespace

const std::vector<ReportSection>& report_sections() {
    static const std::vector<ReportSection> all = {ReportSection::Summary,     ReportSection::Analysis,
                                                   ReportSection::Structures,  ReportSection::Experiments,
                                                   ReportSection::Correlations, ReportSection::Evolution};
    return all;
}

const char* report_section_name(ReportSection section) {
    switch (section) {
        case ReportSection::Summary:
            return "summary";
        case ReportSection::Analysis:
            return "analysis";
        case ReportSection::Structures:
            return "structures";
        case ReportSection::Experiments:
            return "experiments";
        case ReportSection::Correlations:
            return "correlations";
        case ReportSection::Evolution:
            return "evolution";
    }
    return "summary";
}

std::optional<ReportSection> report_section_from_name(std::string_view name) {
    for (ReportSection section : report_sections()) {
        if (name == report_section_name(section)) {
            return section;
        }
    }
    return std::nullopt;
}

ReportOptions effective_report_options(const Project& project, const ReportOverrides& overrides) {
    ReportOptions options;
    if (overrides.excluded) {
        options.hidden = *overrides.excluded;
    } else if (project.report_excluded) {
        options.hidden.clear();
        std::istringstream keys(*project.report_excluded);
        for (std::string key; keys >> key;) {
            options.hidden.push_back(key);
        }
    }
    options.correlation_level =
        overrides.correlation_threshold ? overrides.correlation_threshold : project.correlation_threshold;
    options.x_axis = pattern_axis_from_token(overrides.x_axis.value_or(project.pattern_x_axis.value_or("native")));
    options.embed_libraries = overrides.html_offline.value_or(project.report_html_offline.value_or(false));
    const auto scheme_named = [](const std::string& name) {
        const std::optional<ColourScheme> scheme = colour_scheme_from_name(name);
        if (!scheme) {
            std::string known;
            for (const std::string_view each : colour_scheme_names()) {
                known += (known.empty() ? "" : ", ") + std::string(each);
            }
            throw std::invalid_argument("unknown colour scheme '" + name + "': one of " + known);
        }
        return *scheme;
    };
    if (overrides.colour_scheme) {
        options.colour_scheme = scheme_named(*overrides.colour_scheme);
    }
    if (overrides.correlation_experiment) {
        const auto& experiments = project.experiments;
        const auto found = std::find_if(experiments.begin(), experiments.end(), [&overrides](const auto& experiment) {
            return experiment->name.value() == *overrides.correlation_experiment;
        });
        if (found == experiments.end()) {
            throw std::invalid_argument("the project has no experiment '" + *overrides.correlation_experiment + "'");
        }
        options.correlation_experiment = static_cast<std::size_t>(found - experiments.begin());
    }
    return options;
}

std::string reliability_text(const Project& project, std::size_t experiment) {
    // A scan's record holds no agreement of the values here, and one of other experiments none for this one.
    const FitReading fit = experiment_fit(project, experiment);
    if (!fit.held()) {
        return {};
    }
    std::vector<std::string> parts;
    const auto factor = [&parts](const char* uid, const std::optional<double>& value, const std::string& form) {
        if (value) {
            parts.push_back(label(uid, form) + " " + formatted(uid, *value, form) + " " + units_label(uid, form));
        }
    };
    // crysta records a single crystal's R(F²) and wR(F²) as the profile pair, which the dictionary names by the
    // sample form.
    if (experiment < project.experiments.size() && project.experiments[experiment]->reflections.has_value()) {
        const ExperimentBase& crystal = *project.experiments[experiment];
        const std::string form = token(crystal.experiment_type.effective_sample_form());
        factor("fit_result.prof_r_factor", fit.prof_r_factor, form);
        factor("fit_result.prof_wr_factor", fit.prof_wr_factor, form);
    } else {
        factor("fit_result.prof_wr_factor", fit.prof_wr_factor, std::string());
    }
    // The global χ² is shown beside each dataset's own agreement factors.
    if (fit.reduced_chi_square) {
        parts.push_back((fit.chi_square_over.empty() ? "" : fit.chi_square_over + " ") +
                        label("fit_result.reduced_chi_square") + " " +
                        formatted("fit_result.reduced_chi_square", *fit.reduced_chi_square));
    }
    std::string text;
    for (const std::string& part : parts) {
        text += (text.empty() ? "" : " \xC2\xB7 ") + part;
    }
    return text;
}

namespace {

// A scan's parameters across its datasets, as the Evolution tab draws them (evolution_series): each listed
// parameter's points at the first extract rule's value, else at the file's place, each value's text by
// `rule`. No series when the scan's datasets or results cannot be read.
std::vector<ReportEvolution> evolution_of(const Project& scan, const std::string& rule) {
    std::vector<ReportEvolution> out;
    try {
        const ScanDatasets datasets = scan_datasets(scan);
        const ScanPlaces places = scan_places(datasets);
        const ScanResultIndex index = index_scan_results(scan, datasets, places);
        std::string x_title = "file index";
        for (const auto& extract : scan.sequential_fit.extract) {
            const std::string unit = scan_target_unit(extract->target);
            x_title = unit.empty() ? extract->id.value() : extract->id.value() + " (" + unit + ")";
            break;
        }
        // Each parameter's units, dictionary item and variant (an ADP's site type) by its unique name or its results
        // column.
        const std::unordered_map<const Parameter*, std::string> variants = parameter_variants(scan);
        std::map<std::string, std::string> units;
        std::map<std::string, std::pair<std::string, std::string>> uids;
        for (const NamedParameter& named : named_parameters(scan)) {
            const auto variant = variants.find(named.parameter);
            const std::string type = variant != variants.end() ? variant->second : std::string();
            units.emplace(named.unique_name, units_of(*named.parameter, type));
            units.emplace(scan_results_column(named.unique_name), units_of(*named.parameter, type));
            if (named.parameter->spec != nullptr) {
                uids.emplace(named.unique_name, std::pair{uid_of(*named.parameter->spec), type});
                uids.emplace(scan_results_column(named.unique_name), std::pair{uid_of(*named.parameter->spec), type});
            }
        }
        const std::vector<std::string> names = evolution_parameters(scan, index);
        for (const std::string& name : names) {
            const auto found = units.find(name);
            const std::string column_units =
                found != units.end() ? found->second : scan_column_units(name);
            out.push_back({name, x_title, {}, column_units});
        }
        // Every series from one read of the results.
        evolution_series(scan, places, index, names, true,
                         [&out, &rule, &uids, &names](std::size_t i, const EvolutionPoint& point) {
                             const auto uid = uids.find(names[i]);
                             const std::string text =
                                 point.su > 0.0      ? value_su_text(point.y, point.su, rule)
                                 : uid != uids.end() ? formatted(uid->second.first, point.y, uid->second.second)
                                                     : shortest(point.y);
                             out[i].points.push_back({point.x, point.y, point.su, text});
                         });
    } catch (const std::exception&) {
        out.clear();
    }
    return out;
}

// A parameter's bound as the tables write it: `-inf` or `inf` when there is none.
std::string bound_text(const std::string& uid, double bound) {
    if (std::isinf(bound)) return std::string(bound < 0 ? "-inf" : "inf");
    try {
        return file_text(uid, bound);
    } catch (const std::invalid_argument&) {
        return shortest(bound);
    }
}

// A parameter's dictionary item and its numbers as the parameter table writes them.
void add_cells(ReportParameter& row, const Parameter& parameter, const std::string& rule, const std::string& type) {
    if (parameter.spec != nullptr) {
        row.uid = std::string(parameter.spec->category) + "." + parameter.spec->name;
        if (row.name.empty()) row.name = parameter.spec->name;
        if (row.category.empty()) row.category = parameter.spec->category;
        // Each number in its shorter form (table_value_su, table_number).
        const FileText text = table_spelling(parameter, row.su.value_or(0.0), rule);
        // A value with an s.u. keeps the rounding the s.u. gives it; one without has three significant digits.
        if (row.su && *row.su != 0.0 && std::isfinite(*row.su)) {
            std::tie(row.value_cell, row.su_cell) = table_value_su(row.value, text.value, text.su, true, rule);
        } else {
            row.value_cell = table_number(row.value, text.value, true);
            row.su_cell = text.su;
        }
        // The start in the item's display format, as the CLI table writes it (one rule for every form).
        if (row.start) row.start_cell = table_number(*row.start, display_text(row.uid, *row.start, type), true);
        row.min_cell = bound_text(row.uid, parameter.spec->range.min);
        row.max_cell = bound_text(row.uid, parameter.spec->range.max);
    } else {
        row.value_cell = table_number(row.value, shortest(row.value), true);
        if (row.su) row.su_cell = table_number(*row.su, shortest(*row.su), true);
    }
}

// Every parameter the view shows, in the order of the project's names.
void add_parameters(ReportModel& model, const Project& project, const ActiveView& view, const std::string& rule,
                    bool marked, bool dataset_fit) {
    const std::unordered_map<const Parameter*, std::string> variants = parameter_variants(project);
    const std::unordered_map<std::string, bool> fittable = fittable_of(project);
    // Each parameter's place (datablock, category, entry), as the app's Analysis table walks them.
    std::unordered_map<const Parameter*, ParameterEntry> places;
    for (ParameterEntry& entry : parameter_entries(const_cast<Project&>(project))) {
        places.emplace(entry.parameter, std::move(entry));
    }
    const std::unordered_map<const Parameter*, SuMarks> marks =
        marked ? su_marks(project) : std::unordered_map<const Parameter*, SuMarks>();
    // What the fit varied, as the app's table marks it: a Free mark changed since the fit is the next one's.
    const std::set<std::string> varied =
        dataset_fit ? std::set<std::string>() : marked_now(const_cast<Project&>(project));  // only read
    for (const NamedParameter& named : named_parameters(project)) {
        if (!view.shown(named.parameter)) continue;
        const Parameter& parameter = *named.parameter;
        const crysta::Uncertainty su =
            marked ? table_uncertainty(project, parameter, named.unique_name, [&varied]() -> const auto& { return varied; })
                   : parameter.uncertainty.get();
        const auto variant = variants.find(&parameter);
        const std::string type = variant != variants.end() ? variant->second : std::string();
        model.parameters.push_back({named.unique_name, label_of(parameter, named.unique_name, type),
                                    parameter.value.get(), su.number(),
                                    value_of(parameter, su, rule, type).text, units_of(parameter, type),
                                    marked || project.fit_result.member(named.unique_name) == nullptr ? parameter.start_value.get() : std::nullopt,
                                    parameter.free.get(),
                                    !fittable.contains(named.unique_name) || fittable.at(named.unique_name)});
        ReportParameter& row = model.parameters.back();
        row.fitted = dataset_fit ? shown_fitted(project.fit_result, named.unique_name)
                                 : varied.contains(named.unique_name);
        if (const auto mark = marks.find(&parameter); mark != marks.end()) {
            row.su_poor = mark->second.poorly_determined;
            row.su_partner = mark->second.partner;
            row.su_correlation = mark->second.correlation;
        }
        if (const auto place = places.find(&parameter); place != places.end()) {
            row.datablock = place->second.block_name;
            row.category = place->second.category;
            row.entry = place->second.row_label;
            row.name = place->second.name;
            if (!place->second.coefficient_label.empty()) row.label = place->second.coefficient_label;
        }
        add_cells(row, parameter, rule, type);
        // An s.u. the fit could not compute, and that of what follows from such a value, reads "undetermined", with one
        // note under the table.
        if (marked && su_undetermined(parameter)) {
            row.su_cell = std::string(kUndefinedSu);
            row.su_rank = su_rank_undetermined(project.fit_result, named.unique_name);
            if (row.su_rank) model.rank_deficiency = project.fit_result.rank_deficiency;
        }
    }
    if (std::ranges::any_of(model.parameters, &ReportParameter::su_rank))
        model.rank_notes = rank_notes(undetermined_names(project, {}), project.fit_result.rank_deficiency);
}

// The project's name, title, authors and description.
void add_heading(ReportModel& model, const Project& project) {
    model.name = project.metadata.name;
    // A title never set is the placeholder a new project gets: the report heads with the project's name instead.
    model.title = project.metadata.title == ProjectMetadata().title ? std::string() : project.metadata.title;
    // "." and "?" are CIF's empty values: a project that names no authors shows none.
    const std::string& authors = project.metadata.authors;
    model.authors = authors == "." || authors == "?" ? std::string() : authors;
    model.description = project.metadata.description;
}

}  // namespace

ReportModel report_header(const Project& project, const ReportOptions& options) {
    ReportModel model;
    model.generated = options.generated.empty() ? local_now() : options.generated;
    add_heading(model, project);
    // A disabled linked structure appears nowhere in the report. What a disabled link hides is decided by the
    // one view every consumer reads (edi::ActiveView).
    const ActiveView view(project);
    for (const Structure* structure : view.structures()) {
        model.structure_ids.push_back(structure->name.value());
    }
    for (const auto& experiment : project.experiments) {
        model.experiment_ids.push_back(experiment->name.value());
    }
    model.sections = {ReportSection::Summary};
    return model;
}

namespace {

// `scan_mode`: whether what is reported is a scan's, whose template dataset `project` may be.
ReportModel layout_of(const Project& project, const ReportOptions& options, bool scan_mode) {
    ReportModel model = report_header(project, options);
    // The optional groups (the owner, 2026-10-13): each in the contents, marked whether the options leave it out.
    // Everything else is always in the report.
    const auto group = [&model, &options](const std::string& key, const std::string& title) {
        const bool included = std::find(options.hidden.begin(), options.hidden.end(), key) == options.hidden.end();
        model.contents.push_back({key, title, included});
        return included;
    };
    group("charts", "Charts");
    const bool correlations = group("correlations", category_label("fit_parameter_correlation"));
    group("reflections", category_label("refln"));
    group("data", "Data");
    // A scan's parameters across its datasets.
    const bool evolution = scan_mode && group("evolution", "Evolution");
    model.sections = {ReportSection::Summary, ReportSection::Analysis, ReportSection::Structures,
                      ReportSection::Experiments};
    if (correlations) model.sections.push_back(ReportSection::Correlations);
    if (evolution) model.sections.push_back(ReportSection::Evolution);
    for (const std::string& id : model.structure_ids) model.structures.emplace_back().id = id;
    for (const std::string& id : model.experiment_ids) model.experiments.emplace_back().id = id;
    return model;
}

}  // namespace

ReportModel report_layout(const Project& project, const ReportOptions& options) {
    return layout_of(project, options, fits_a_scan(project));
}

ReportModel build_report(const Project& input, const ReportOptions& options, const ReportProgress& progress,
                         const ReportInView& in_view) {
    // A scan's report is its template dataset's, fitted (ADR-0036 §3); one whose datasets or results cannot be read
    // reports the template's values. Both start from one copy without the last fit's marks: which dataset that fit was
    // of is not known here.
    const bool scan_mode = fits_a_scan(input);
    // A series whose outside file is no longer the recorded one is not found, as every other read of it (ADR-0069):
    // the template as it is would show the replaced data's fit.
    require_recorded_series_file(input);
    std::optional<Project> alone;
    std::optional<ScanTemplate> scan;
    if (scan_mode) {
        alone.emplace(input);
        show_template_alone(*alone);
        try {
            scan = scan_template_of(*alone);
        } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — the template's values, below
        }
        // Calculated where it stays: a project's computed state does not survive a copy or a move.
        Project& dataset = scan ? scan->project : *alone;
        apply_relations(dataset);
        try {
            // A report shows the values it is given: a due background estimate would replace them.
            dataset.calculate(DueEstimates::Defer);
        } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) — a refused calculation leaves the pattern not current
        }
    }
    const Project& project = scan ? scan->project : alone ? *alone : input;
    // A report and its CIF round by the IUCr rule whatever the project's own setting (the owner, 2026-10-24).
    const std::string rule = kReportSuRule;
    ReportModel model = layout_of(project, options, scan_mode);
    const auto included = [&model](const std::string& key) {
        return std::any_of(model.contents.begin(), model.contents.end(),
                           [&key](const ReportContentsItem& item) { return item.key == key && item.included; });
    };
    const bool charts = included("charts");
    const bool correlations = included("correlations");
    const bool reflections = included("reflections");
    const bool data = included("data");
    const bool evolution = included("evolution");
    const auto wanted = [&] { return !progress || progress(model); };
    const ActiveView view(project);
    // A scan's dataset is fitted only where its stored fit produced values; a refusal keeps its Failed status above.
    const bool dataset_fit = scan && scan->row.has_value();
    const bool own_fit = !dataset_fit && recorded_fit(project).of == FitReading::Of::own_values;
    model.fitted = (dataset_fit && scan->values) || own_fit;
    model.analysis = analysis_of(project, scan, scan_mode);
    // The marks and starts of a fit of data the project does not hold are not the shown values' (ADR 0154).
    const bool marked = scan_mode || recorded_fit(project).of != FitReading::Of::dataset;
    add_parameters(model, project, view, rule, marked, dataset_fit);
    model.relations = relations_of(project);
    const ValueCells cells = value_cells(project, rule, marked);
    // Every item at its position in the palette, the app's when it gives them. A scan reports its template dataset at
    // its place among the scan's datasets, in the colour the app's pages give it there; the table has a measured row
    // for each dataset.
    const std::size_t experiments = project.experiments.size();
    const std::size_t structures = project.structures.size();
    std::vector<std::size_t> positions = options.colour_positions.size() == experiments + structures
                                             ? options.colour_positions
                                             : colour_positions(options.colour_scheme, experiments, structures);
    if (scan && scan->place) {
        // The datasets at the positions the structures leave free (ADR-0038 §4).
        const std::vector<std::size_t> held(positions.begin() + static_cast<std::ptrdiff_t>(experiments),
                                            positions.end());
        positions = free_positions(options.colour_scheme, FigureKind::Experiment, scan->files, held);
        positions.insert(positions.end(), held.begin(), held.end());
    }
    const std::vector<StructureMark> figure_marks =
        options.structure_marks.size() == structures ? options.structure_marks : structure_marks(project);
    model.pattern_styles = pattern_style_table(options.colour_scheme, scan && scan->place ? scan->files : experiments,
                                               // cppcheck-suppress invalidLifetime ; positions holds copies, not references
                                               structures, positions, scan && scan->place, std::nullopt, figure_marks);
    model.structure_styles = structure_style_table();
    if (!wanted()) return model;
    // A structure or an experiment at a time, in the report's order but for the one a page shows now, which comes first.
    std::vector<const Structure*> shown;
    for (const Structure* structure : view.structures()) shown.push_back(structure);
    const auto make_structure = [&](std::size_t place) {
        ReportStructure built = structure_of(*shown[place], cells);
        if (charts) {
            add_scene(built, *shown[place], options.element_colours);
        }
        model.structures[place] = std::move(built);
    };
    const auto make_experiment = [&](std::size_t index) {
        ReportExperiment built = experiment_of(project, *project.experiments[index], cells, reflections, data);
        if (charts && project.experiments[index]->reflections.has_value()) {
            built.single_crystal = single_crystal_of(project, index, rule);
            built.single_crystal->title = reliability_text(project, index);
        } else if (charts) {
            built.pattern = pattern_of(project, index, options, scan && scan->place ? *scan->place : index);
        }
        model.experiments[index] = std::move(built);
    };
    std::vector<std::size_t> left(shown.size() + project.experiments.size());
    std::iota(left.begin(), left.end(), std::size_t{0});
    while (!left.empty()) {
        auto next = in_view ? std::find(left.begin(), left.end(), in_view()) : left.begin();
        if (next == left.end()) next = left.begin();
        const std::size_t part = *next;
        left.erase(next);
        if (part < shown.size()) make_structure(part);
        else make_experiment(part - shown.size());
        if (!wanted()) return model;
    }
    if (correlations) {
        // A scan whose template could not be made still reports its template dataset's pairs.
        const std::string template_file = scan_mode && !scan ? effective_scan_template_file(input) : std::string();
        model.correlations =
            correlations_of(project, options,
                            own_fit ? nullptr : scan ? &scan->file : scan_mode ? &template_file : nullptr,
                            model.fitted);
    }
    if (evolution) {
        model.evolution = evolution_of(input, rule);
    }
    return model;
}

namespace {
std::string reader_name(const std::string& row, const std::string& label, const std::string& block) {
    return (row.empty() ? "" : row + " ") + label + " (" + block + ")";
}
// Each parameter's name for a reader: its row (an atom id) and label, then its datablock.
std::unordered_map<const Parameter*, std::string> reader_names(const Project& project) {
    const std::unordered_map<const Parameter*, std::string> variants = parameter_variants(project);
    std::unordered_map<const Parameter*, std::string> names;
    for (const ParameterEntry& entry : parameter_entries(const_cast<Project&>(project))) {
        std::string shown;
        if (!entry.coefficient_label.empty()) {
            shown = coefficient_name(entry.category, entry.coefficient_label);
        } else if (entry.parameter->spec != nullptr) {
            const auto variant = variants.find(entry.parameter);
            shown = label(std::string(entry.parameter->spec->category) + "." + entry.parameter->spec->name,
                          variant != variants.end() ? variant->second : std::string());
        } else {
            shown = entry.name;
        }
        names[entry.parameter] = reader_name(entry.row_label, shown, entry.block_name);
    }
    return names;
}
}  // namespace

std::string coefficient_name(const std::string& category, const std::string& basis) {
    if (category == microstructure::kSizeCoefficientCategory) return "size " + basis;
    return category == microstructure::kStrainCoefficientCategory ? "strain " + basis : basis;
}

std::vector<std::string> told_apart(const std::vector<ListedName>& list) {
    std::vector<std::string> names;
    for (const ListedName& one : list) {
        const auto same = std::ranges::count(list, one.shown, &ListedName::shown);
        names.push_back(same > 1 ? reader_name(one.row, one.label, one.block) : one.shown);
    }
    return names;
}

namespace {
// A parameter with its place, for a list that has no icons: "atom O B iso", "phase lbco scale", "peak broadening U".
std::string placed_name(const FitTerm& term) {
    if (!term.place.empty()) return term.place;
    if (term.category == "cell") return "cell " + term.shown;
    if (term.row.empty()) {
        const std::string grouped = term.experiment ? FitWords({term}).group({term.path}, false) : std::string();
        return grouped.find(term.shown) == std::string::npos ? term.shown : grouped;
    }
    // Without its project a point has no position.
    if (term.category == "background") return (term.name == "coef" ? "background term " : "background point ") + term.row;
    std::string kind = category_label(term.category);
    if (term.category.starts_with("atom_site")) kind = "atom";
    else if (term.category == "linked_structure" || term.category.starts_with(microstructure::kCategory)) kind = "phase";
    else if (kind.size() > 1 && kind[0] >= 'A' && kind[0] <= 'Z' && kind[1] >= 'a' && kind[1] <= 'z') kind[0] = static_cast<char>(kind[0] - 'A' + 'a');
    return kind + " " + term.row + " " + coefficient_name(term.category, term.shown);
}
// The names of a list, a long one cut: "a, b, c, d, e and 7 more".
std::string cut_list(const std::vector<std::string>& names) {
    constexpr std::size_t kShown = 5;
    const std::size_t shown = names.size() <= kShown + 1 ? names.size() : kShown;
    std::string text;
    for (std::size_t k = 0; k < shown; ++k) text.append(k == 0 ? "" : ", ").append(names[k]);
    return shown == names.size() ? text : text + " and " + std::to_string(names.size() - shown) + " more";
}
// All the names, since each point is to be found and removed, more than six in one group: "background points at 110°, 115°".
std::string every_name(const std::vector<std::string>& names) {
    if (names.size() <= 6) return cut_list(names);
    std::string lead = "background point at ";
    if (!std::ranges::all_of(names, [&lead](const std::string& name) { return name.starts_with(lead); })) lead = "background point ";
    std::string text = lead;
    text.insert(text.find(" point") + 6, "s");
    for (std::size_t k = 0; k < names.size(); ++k) text.append(k == 0 ? "" : ", ").append(names[k], lead.size());
    return text;
}
// How many combinations the parameters with data leave open: each point without data is one of the fit's.
std::optional<std::size_t> directions_left(const UndeterminedNames& names, std::optional<std::size_t> directions) {
    if (!directions || *directions <= names.without_data.size()) return std::nullopt;
    return *directions - names.without_data.size();
}
// "No data near it is used, so it kept its value. Untick Free or remove the point."
std::string without_data_advice(std::size_t names, bool kept_value) {
    const bool one = names == 1;
    std::string text = one ? "No data near it is used" : "No data near them is used";
    if (kept_value) text += one ? ", so it kept its value" : ", so they kept their values";
    return text + (one ? ". Untick Free or remove the point." : ". Untick Free or remove the points.");
}
}  // namespace

std::unordered_map<const Parameter*, FitTerm> placed_terms(const Project& project, const ShortName& short_name) {
    const std::unordered_map<const Parameter*, std::string> variants = parameter_variants(project);
    std::unordered_map<std::string, FitTerm> by_path;
    for (FitTerm& term : fit_terms(project, short_name)) {
        std::string path = term.path;
        by_path.emplace(std::move(path), std::move(term));
    }
    std::unordered_map<const Parameter*, FitTerm> terms;
    for (const ParameterEntry& entry : parameter_entries(const_cast<Project&>(project))) {  // only read
        const auto found = by_path.find(entry.path);
        if (!entry.parameter || found == by_path.end()) continue;
        FitTerm term = found->second;
        if (entry.coefficient_label.empty() && (!short_name || short_name(*entry.parameter).empty())) {
            const auto variant = variants.find(entry.parameter);
            term.shown = label_of(*entry.parameter, entry.name, variant != variants.end() ? variant->second : std::string());
        }
        terms.emplace(entry.parameter, std::move(term));
    }
    return terms;
}

UndeterminedNames undetermined_names(const Project& project, const std::function<std::string(const Parameter&)>& short_name) {
    std::vector<UndeterminedParameter> list;
    std::unordered_map<const Parameter*, FitTerm> terms;
    const FitResultRecord& record = project.fit_result;
    for (const NamedParameter& named : named_parameters(project)) {
        const Parameter& parameter = *named.parameter;
        if (parameter.dependence != Dependence::Independent || !su_undetermined(parameter)) continue;
        if (list.empty()) terms = placed_terms(project, short_name);
        UndeterminedParameter one;
        if (const auto term = terms.find(&parameter); term != terms.end()) one.term = term->second;
        else one.term.shown = label_of(parameter, "parameter");
        one.parameter = &parameter;
        one.by_rank = su_rank_undetermined(record, named.unique_name);
        // The point there is now had data or not, for all the fit says of the place it was moved from.
        const auto without = std::ranges::find(record.rank_without_data, named.unique_name, [](const auto& each) { return each.first; });
        one.without_data = without != record.rank_without_data.end() && without->second && without->second == one.term.position;
        const std::optional<double> before = parameter.start_value.get();
        one.kept_value = before && *before == parameter.value.get();
        list.push_back(std::move(one));
    }
    return undetermined_names(list);
}

UndeterminedNames undetermined_names(const std::vector<UndeterminedParameter>& list) {
    UndeterminedNames names;
    std::vector<std::string> placed;
    placed.reserve(list.size());
    for (const UndeterminedParameter& one : list) placed.push_back(placed_name(one.term));
    for (std::size_t k = 0; k < list.size(); ++k) {
        const UndeterminedParameter& one = list[k];
        std::string of;
        for (std::size_t j = 0; j < list.size(); ++j)
            if (placed[j] == placed[k] && list[j].term.block != one.term.block) of = one.term.block;
        if (!one.dataset.empty()) of += (of.empty() ? "" : ", ") + one.dataset;
        const std::string name = of.empty() ? placed[k] : placed[k] + " (" + of + ")";
        if (one.parameter != nullptr) names.name_of.emplace(one.parameter, name);
        if (!one.by_rank) {
            names.others.push_back(name);
        } else if (one.without_data && one.term.category == "background" && one.term.name == "intensity") {
            names.without_data.push_back(name);
            names.kept_value = names.kept_value && one.kept_value;
        } else {
            names.ranked.push_back(name);
        }
    }
    return names;
}

std::vector<std::string> rank_notes(const UndeterminedNames& names, std::optional<std::size_t> directions) {
    std::vector<std::string> notes;
    if (!names.without_data.empty())
        notes.push_back(every_name(names.without_data) + ". " + without_data_advice(names.without_data.size(), names.kept_value));
    if (!names.ranked.empty()) notes.push_back(rank_text(names.ranked, directions_left(names, directions)) + ".");
    return notes;
}

std::string rank_note_of(const UndeterminedNames& names, const Parameter& parameter, std::optional<std::size_t> directions) {
    const auto found = names.name_of.find(&parameter);
    if (found == names.name_of.end()) return {};
    const std::string& name = found->second;
    if (std::ranges::find(names.without_data, name) != names.without_data.end())
        return name + ". " + without_data_advice(1, names.kept_value);
    if (std::ranges::find(names.ranked, name) == names.ranked.end()) return {};
    if (names.ranked.size() == 1) return rank_text({name}, {}) + ".";
    return name + ". It is one of " + std::to_string(names.ranked.size()) + " parameters: " +
           rank_text(names.ranked, directions_left(names, directions)) + ".";
}

std::string rank_text(const std::vector<std::string>& names, std::optional<std::size_t> directions) {
    std::string advice = rank_advice(names.size(), directions);
    advice[0] = 'T';
    return cut_list(names) + ". " + advice;
}

std::vector<std::string> changed_since_fit_names(const Project& project) {
    if (!fit_outdated(project)) return {};
    std::vector<std::string> changed = changed_since_fit(project);
    const FitInputsChanged inputs = fit_inputs_changed(project);
    std::ranges::copy(inputs.values, std::back_inserter(changed));
    const bool lost = fit_lost_part(project);
    const std::vector<std::size_t> points = fit_points_changed(project);
    const std::unordered_map<const Parameter*, std::string> readers = reader_names(project);
    std::vector<std::string> names;
    for (const NamedSlot& slot : named_slots(const_cast<Project&>(project))) {  // only read
        if (std::ranges::find(changed, slot.unique_name) == changed.end()) continue;
        const auto reader = readers.find(slot.parameter);
        names.push_back(reader != readers.end() ? reader->second : slot.unique_name);
    }
    for (const std::size_t index : points)
        names.push_back(project.experiments.size() > 1 ? "the fitted data points of " + project.experiments[index]->name.value()
                                                       : "the fitted data points");
    for (const std::size_t index : fit_weights_changed(project))
        names.push_back("the weight of " + project.experiments[index]->name.value());
    if (lost) names.emplace_back("a part the fit used was removed");
    else if (inputs.model) names.emplace_back("the model");
    return names;
}

std::unordered_map<const Parameter*, SuMarks> su_marks(const Project& project) {
    std::unordered_map<const Parameter*, SuMarks> marks;
    std::unordered_map<std::string, const Parameter*> by_name;
    // A hidden parameter is no partner and gets no mark, by the one view. The marks belong to what the fit varied,
    // whatever is free for the next one.
    const std::set<std::string> varied = marked_now(const_cast<Project&>(project));
    const ActiveView view(project);
    for (const NamedParameter& named : named_parameters(project)) {
        if (!view.shown(named.parameter)) continue;
        by_name.emplace(named.unique_name, named.parameter);
        const Parameter& parameter = *named.parameter;
        const Uncertainty& su = parameter.uncertainty.get();
        if (parameter.dependence != Dependence::Independent || !varied.contains(named.unique_name) || !su.is_known() ||
            *su == 0.0 || parameter.spec == nullptr) {
            continue;
        }
        const std::string uid = std::string(parameter.spec->category) + "." + parameter.spec->name;
        const crysta::DictionaryItem* item = crysta::find_dictionary_item(uid);
        if (item != nullptr && !item->near_zero && std::fabs(*su) > std::fabs(parameter.value.get())) {
            marks[&parameter].poorly_determined = true;
        }
    }
    const std::unordered_map<const Parameter*, std::string> names = reader_names(project);
    // The single or joint fit's correlations (a scan's files keep their own).
    for (const auto& row : project.fit_result.correlations) {
        if (!row->file_path.empty()) continue;
        const double r = row->correlation.get();
        if (!(std::fabs(r) >= kStrongCorrelation)) continue;
        const auto i = by_name.find(row->parameter_unique_name_i.value());
        const auto j = by_name.find(row->parameter_unique_name_j.value());
        if (i == by_name.end() || j == by_name.end()) continue;
        if (!varied.contains(i->first) || !varied.contains(j->first)) continue;
        for (const auto& [self, other] : {std::pair{i->second, j->second}, std::pair{j->second, i->second}}) {
            SuMarks& mark = marks[self];
            if (std::fabs(r) > std::fabs(mark.correlation)) {
                mark.correlation = r;
                const auto name = names.find(other);
                mark.partner = name != names.end() ? name->second : row->parameter_unique_name_j.value();
            }
        }
    }
    return marks;
}

std::string su_poor_text() { return "s.u. larger than the value"; }

std::string su_correlated_text(const SuMarks& marks) {
    return "strongly correlated with " + marks.partner + " (r = " + std::format("{:.2f}", marks.correlation) + ")";
}

}  // namespace edi
