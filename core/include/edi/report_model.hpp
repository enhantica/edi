// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "edi/fit_notes.hpp"
#include "edi/presentation.hpp"
#include "edi/structure_scene.hpp"

// The report model (edi ADR-0036): one versioned description of a project's report, free of Qt and HTML. Only
// build_report reads a project; the HTML writer, the Report page and the Python display read the model or its JSON.

namespace edi {

class Project;
struct Parameter;

/// The schema version every model carries; a reader refuses another.
inline constexpr int kReportSchemaVersion = 1;

/// The report's sections, in the order they appear (ADR-0036 §3; the owner's Contents tree, 2026-10-13).
enum class ReportSection : std::uint8_t { Summary, Analysis, Structures, Experiments, Correlations, Evolution };

/// Every section, in order.
const std::vector<ReportSection>& report_sections();
/// "summary", "analysis", "structures", "experiments", "correlations" or "evolution".
const char* report_section_name(ReportSection section);
std::optional<ReportSection> report_section_from_name(std::string_view name);

/// What a report holds. The app takes the correlation level and the x axis from the Analysis page; the CLI and Python
/// take them as options.
struct ReportOptions {
    /// The optional groups left out, by key: "charts", "correlations", "reflections", "data", "evolution". The data
    /// are left out unless asked for, as they are usually long (the owner, 2026-10-13); an empty list includes all.
    std::vector<std::string> hidden{"data"};
    std::optional<double> correlation_level;  ///< absent: the five most correlated parameters
    /// In a fit of several experiments, the one whose parameters the correlation chart shows, as the Correlations tab
    /// shows the experiment it is on: the app's shown experiment, else the first.
    std::size_t correlation_experiment = 0;
    PatternAxis x_axis = PatternAxis::Native;  ///< the charts' x axis: 2θ or TOF, d, Q or sinθ/λ
    bool residual = true;                     ///< the residual pane
    bool bragg_ticks = true;                  ///< the Bragg tick rows
    std::string generated;                    ///< the report's time; empty: now, in UTC
    ColourScheme colour_scheme = kDefaultColourScheme;  ///< the experiments' and structures' palette
    /// The experiments' positions in the palette, then the structures' (the app's, edi::colour_positions); empty, a
    /// project's with none held.
    std::vector<std::size_t> colour_positions;
    /// The structures' marks the app shows (structure_marks); empty, the project's.
    std::vector<StructureMark> structure_marks;
    ColorScheme element_colours = ColorScheme::Jmol;  ///< the structure figures' element colours, the app's view's
    /// The HTML writer's choice, not the model's: whether a saved file carries the chart libraries.
    bool embed_libraries = false;
};

/// One run's choices over a project's report settings (the CLI's flags, Python's keywords, the app's): an absent one
/// keeps the stored setting, a given one replaces it for the run. Nothing is written to the project. The colour scheme
/// and the correlations' experiment are the surface's choices, not project settings: the app gives its Preferences'
/// scheme and the experiment the Analysis page shows.
struct ReportOverrides {
    std::optional<bool> html_offline;
    std::optional<double> correlation_threshold;
    std::optional<std::string> x_axis;  ///< "native", "d_spacing", "q" or "sin_theta_over_lambda"
    std::optional<std::vector<std::string>> excluded;
    std::optional<std::string> colour_scheme;  ///< a token of colour_scheme_from_name; absent, the default scheme
    /// In a fit of several experiments, the name of the one whose parameters the correlation chart shows; absent, the
    /// first.
    std::optional<std::string> correlation_experiment;
};

/// The options a report of `project` is made with (ADR-0036 §7): its report settings (`reports/report.edi`) and the
/// correlation threshold and x axis (`analysis/analysis.edi`), each replaced by a given override, and the given colour
/// scheme and correlations' experiment. With no `excluded` the data are left out; with no threshold the correlations
/// follow diffraction-lib's automatic rule; with no x axis the charts are on their own. Throws std::invalid_argument
/// for an unknown scheme or experiment name.
ReportOptions effective_report_options(const Project& project, const ReportOverrides& overrides = {});

/// A number as the report shows it: its value, its s.u. when it has one, and its text (the project's s.u. rule).
struct ReportValue {
    double value = 0.0;
    std::optional<double> su;
    std::string text;
};

/// A labelled value, e.g. a cell length or a fit-result row.
struct ReportRow {
    std::string label;
    std::string text;
    std::string units;
};

/// A table of texts.
struct ReportTable {
    std::vector<std::string> columns;
    std::vector<std::vector<std::string>> rows;
    /// Per row, per cell, a web address the cell's text links to in the HTML report (empty: none); the PDF shows text.
    std::vector<std::vector<std::string>> links;
    /// The HTML report lets a text cell's long name wrap after an underscore, so a wide table fits its page.
    bool wrap_names = false;
};

/// One subsection of the report: an analysis category, or a structure's or an experiment's `.edi` category as its
/// page shows it (the reference report's subsections): its labelled values, then its table.
struct ReportCategory {
    std::string id;     ///< e.g. "software", "cell", "atom_site", "peak"
    std::string title;  ///< e.g. "Software", "Cell", "Atom sites", "Peak profile"
    std::vector<ReportRow> rows;
    ReportTable table;
};

/// One of the report's optional groups (the owner, 2026-10-13): the charts, the correlations, the reflections, the
/// data and, for a scan, the evolution; whether the report includes it. Everything else is always included.
struct ReportContentsItem {
    std::string key;  ///< "charts", "correlations", "reflections", "data" or "evolution"
    std::string title;
    bool included = true;
};

/// The correlation chart: the shown parameters and the lower triangle of their matrix, row by row (NaN above the
/// diagonal and on it), as the Correlations tab shows them.
struct ReportCorrelations {
    std::vector<std::string> labels;
    std::vector<double> values;
    double level = 0.0;     ///< the smallest strongest-correlation a shown parameter has
    int available = 0;      ///< the parameters the fit correlated
    std::string empty_text; ///< why nothing is shown; empty when the matrix is
};

/// A parameter of the project as the report's list holds it: its unique name, its label, its value and s.u. as stored
/// (a non-finite or absent s.u. is null), its text in the project's s.u. rule, its units, the value its last fit
/// started from, whether it is free, and whether a fit can free it (no fit blocker, edi ADR-0053; the JSON writes
/// `fittable` only when false).
struct ReportParameter {
    std::string unique_name;
    std::string label;
    double value = 0.0;
    std::optional<double> su;
    std::string text;
    std::string units;
    std::optional<double> start;
    bool free = false;
    bool fittable = true;
    /// Where it sits, as diffraction-lib's tables name it: its datablock, category, entry (an atom id or a row; empty
    /// for a single-row category) and item; its dictionary item (`category.name`, empty without one, for its docs link).
    std::string datablock{}, category{}, entry{}, name{}, uid{};
    /// Its value and s.u. apart as the app's Analysis table writes them (file_text), its start likewise, and its
    /// admissible range (`-inf` and `inf` when unbounded).
    std::string value_cell{}, su_cell{}, start_cell{}, min_cell{}, max_cell{};
    /// Whether the shown fit fitted it: what a scan dataset's stored fit says, else the list the fit wrote (marked_now).
    bool fitted = false;
    /// The marks its s.u. carries after a fit (su_marks).
    bool su_poor = false;
    /// Its s.u. is undetermined because the fit's rank names it (su_rank_undetermined), not only zero or missing.
    bool su_rank = false;
    std::string su_partner{};
    double su_correlation = 0.0;
};

/// One parameter's evolution over a scan (evolution_series): its points, each with the value's text in the project's
/// s.u. rule, as the Evolution tab draws them.
struct ReportEvolutionPoint {
    double x = 0.0;
    double y = 0.0;
    double su = 0.0;
    std::string text;
};
struct ReportEvolution {
    std::string name;     ///< the parameter's unique name, or its results column
    std::string x_title;  ///< the first extract rule's column heading, or "file index"
    std::vector<ReportEvolutionPoint> points;
    std::string units;  ///< the parameter's units as the report writes them; empty without
};

/// The viewport a report's structure drawing is prepared for (ADR-0036 §1), in logical pixels, with room at the sides
/// for the element legend.
inline constexpr Viewport kReportViewport{800.0, 600.0, 0.0, 120.0};

struct ReportStructure {
    std::string id;
    std::vector<ReportCategory> categories;
    // The structure view (ADR-0022): present_structure's scene with the default options, its default_view, and
    // scene_drawing for kReportViewport. A renderer with another viewport runs scene_drawing on `scene` again.
    StructureScene scene;
    SceneView view;
    SceneDrawing drawing;
    // For a renderer's buttons, as the Structure page has them: the views along a, b and c (view_along), and the atom
    // labels the view shows when they are asked for (present_structure's, with labels on).
    std::vector<SceneView> along;
    std::vector<SceneLabel> labels;
    /// For the browser's toolbar, as the app's Structure view offers them: the scene and drawing for each colour
    /// scheme and each choice of atoms (all, the asymmetric unit, and for a magnetic structure its magnetic atoms
    /// and their asymmetric unit, or none), in the app's order.
    struct Variant {
        ColorScheme colours = ColorScheme::Jmol;
        AtomSubset atoms = AtomSubset::All;
        StructureScene scene;
        SceneDrawing drawing;
    };
    std::vector<Variant> variants{};
};

/// An experiment's pattern chart (ADR-0021): present_pattern's output over the full range with no decimation and a
/// linear y scale, each structure's curve, and the app's hover read-out of each measured point and tick.
struct ReportPattern {
    PatternPresentation presentation;
    /// Per series, per point: the app's hover read-out (hover_readout) of a measured or Bragg tick point, its lines
    /// joined by '\n', each line's coloured pieces by '\x1e', each piece `<style key>\t<text>` (an empty key for the
    /// theme's text colour); empty for every other series.
    std::vector<std::vector<std::string>> hover;
    /// The chart's title: the experiment's reliability text (reliability_text), none with no fit, and that its
    /// calculated curve is not physical when it is not.
    std::string title;
    /// Whether the chart opens with its legend box; by default it does not, its y titles naming the series in their
    /// colours.
    bool legend = false;
};

/// A single crystal's chart (edi ADR-0049), as the app draws it: per reflection its Miller indices, its measured F²
/// and s.u., and its calculated F², which is empty before a calculation; F²meas against F²calc with the y = x line.
/// Which of a single crystal's reflections its fit uses, as crysta's admission counts them (edi's reflection
/// admission): the counts, the merge mode's token and Rint and R-sigma, none when undefined.
struct ReportAdmission {
    std::size_t measured = 0, unique = 0, used = 0, excluded = 0, absent = 0;
    std::string merge;
    std::optional<double> r_int, r_sigma;
};

struct ReportSingleCrystal {
    std::vector<int> h, k, l;
    std::vector<double> meas, su, calc;
    /// The experiment's reliability text (reliability_text); empty with no fit.
    std::string title;
    /// The points' series name and the axes' titles, and each point's hover text, by the dictionary (edi ADR-0051).
    std::string name, x_title, y_title;
    std::vector<std::string> hover;
    /// Why each reflection is left out of the fit: empty when it is used, else `cutoff`, `indices`, `range` or
    /// `absent`. Empty without an admission (a report written before it, or no measured reflections): every
    /// reflection is used.
    std::vector<std::string> reason;
    /// The admission's counts and agreement, and the same as one line for the chart's caption.
    std::optional<ReportAdmission> admission;
    std::string statistics;
};

/// The admission line a single crystal's chart shows under its title: the counts, the merge mode and Rint and
/// R-sigma with their units (edi::statistic_text: a dash when undefined, never 0).
std::string admission_statistics(const ReportAdmission& admission);
/// The hover line naming why a reflection is left out (`reason` as in ReportSingleCrystal); empty when used.
std::string left_out_text(const std::string& reason);

/// Gives a single crystal's chart its series name and axis titles from the dictionary and each point's hover from its
/// numbers, measured values by `su_rule` (edi ADR-0051); the numbers stay as they are. A report written before the
/// chart carried these gets them so.
void label_single_crystal(ReportSingleCrystal& crystal, const std::string& su_rule);

struct ReportExperiment {
    std::string id;
    std::vector<ReportCategory> categories;
    /// A powder experiment's chart; empty for a single crystal, whose chart is `single_crystal`.
    ReportPattern pattern;
    std::optional<ReportSingleCrystal> single_crystal;
};

/// A project's report (ADR-0036).
struct ReportModel {
    int schema_version = kReportSchemaVersion;
    std::string generated;
    std::vector<ReportSection> sections;
    std::vector<ReportContentsItem> contents;
    // Project summary
    std::string name, title, authors, description;
    std::vector<std::string> structure_ids, experiment_ids;
    // Analysis: software, minimizer, fitting mode and fit result (the JSON's `analysis_categories`); the correlation
    // chart and, for a scan, the parameters' evolution.
    std::vector<ReportCategory> analysis;
    /// The project's aliases and constraints, each a category with a table; empty when it has none (the JSON's
    /// `relations`, written only when there are some; edi ADR-0079).
    std::vector<ReportCategory> relations;
    std::vector<ReportParameter> parameters;
    /// How many of the parameters the fit's rank names must be fixed (FitResultRecord::rank_deficiency).
    std::optional<std::size_t> rank_deficiency;
    /// What to do about them, in sentences that name them (edi::rank_notes; the JSON's `rank_notes`, written only when
    /// there are some).
    std::vector<std::string> rank_notes;
    bool fitted = false;
    std::optional<ReportCorrelations> correlations;
    std::optional<std::vector<ReportEvolution>> evolution;
    // Structures and experiments
    std::vector<ReportStructure> structures;
    std::vector<ReportExperiment> experiments;
    // The core's style tables, which the charts' and scenes' style keys name (I5).
    std::vector<SeriesStyle> pattern_styles;
    std::vector<SceneStyle> structure_styles;
};

/// The reliability of the experiment at `experiment` in the project's last fit, as every pattern plot shows it:
/// "Rwp 16.35 % · reduced χ² 75.62", the weighted-profile R factor in per cent and the reduced χ², both by their
/// dictionary labels, units and formats, as the fit results show them. A joint fit gives each bank its own Rwp. Empty when the project holds no fit.
/// A single crystal's fit is over F²: "R(F²) 5.12 % · wR(F²) 4.25 % · χ² 9.78".
std::string reliability_text(const Project& project, std::size_t experiment);

/// The two reasons a free parameter's s.u. is shown red after a fit (owner record 2026-11-11 and its amendment, edi
/// ADR-0085): poorly determined, |s.u.| > |value| for an item crysta's dictionary does not mark `near_zero`; and a
/// strong correlation, the strongest partner with |r| >= kStrongCorrelation, named for a reader. One red, the
/// tooltip names each reason that applies. The app's Analysis table, the report and notebook tables and the CLI table
/// show the same marks.
inline constexpr double kStrongCorrelation = 0.95;
struct SuMarks {
    bool poorly_determined = false;
    std::string partner;  ///< the strongest partner's name, "Ba B iso (lbco)"; empty for none
    double correlation = 0.0;
};
std::unordered_map<const Parameter*, SuMarks> su_marks(const Project& project);
/// The parameters of the fit's list that have another value now (changed_since_fit) named for a reader as the marks
/// name a partner: "length a (lbco)", then the experiments whose fitted points are others now (fit_points_changed), and
/// a last entry where the model lost something the fit used (fit_lost_part). Not
/// empty, the fit's result is from before a change (edi ADR-0152): Fit Results, the reports and the assistant ask here.
std::vector<std::string> changed_since_fit_names(const Project& project);
/// A parameter in a list of names: the short name a surface shows, and its row, label and datablock.
struct ListedName {
    std::string shown;
    std::string row, label, block;
};
/// The names of a list, as many as it has entries: a short name that occurs once, and one that repeats as the marks
/// name a partner, "2 coefficient (hrpt)".
std::vector<std::string> told_apart(const std::vector<ListedName>& list);
/// A size or strain coefficient by its basis label: "strain S400". Any other category gives `basis` as it is.
std::string coefficient_name(const std::string& category, const std::string& basis);
/// The undetermined parameters of the shown fit, told apart among all of them: those its rank names
/// (su_rank_undetermined) and the others. Each is named with its row: "atom O B iso", "background point at 165°",
/// "peak broadening U". `short_name` gives a parameter's short name.
struct UndeterminedNames {
    std::vector<std::string> ranked, others;
    /// Of those the rank names, the background points near which the fit used no data and which stand where they stood
    /// then; not in `ranked`.
    std::vector<std::string> without_data;
    bool kept_value = true;  ///< and each of these has the value it had before the fit
    /// The name of each parameter of the project, as in the lists above.
    std::unordered_map<const Parameter*, std::string> name_of;
};
UndeterminedNames undetermined_names(const Project& project, const std::function<std::string(const Parameter&)>& short_name);
/// One parameter of such a list, where it comes from a fit's result or a saved report.
struct UndeterminedParameter {
    FitTerm term;
    const Parameter* parameter = nullptr;  ///< the project's, when there is one
    std::string dataset{};                 ///< the dataset of a series whose own value it is
    bool by_rank = false;                  ///< the fit's rank names it
    bool without_data = false;             ///< its derivative was zero at every used data point
    bool kept_value = false;
};
/// The same for these. A repeated name has its structure or experiment, and a value of one dataset its dataset.
UndeterminedNames undetermined_names(const std::vector<UndeterminedParameter>& list);
/// The parameters of `project` as terms, "B iso" by the type of its atom.
std::unordered_map<const Parameter*, FitTerm> placed_terms(const Project& project, const ShortName& short_name = {});
/// What a surface says of the parameters the rank names, a sentence or more for each kind: "background point at 165°. No
/// data near it is used, so it kept its value. Untick Free or remove the point.", then rank_text of the others.
std::vector<std::string> rank_notes(const UndeterminedNames& names, std::optional<std::size_t> directions);
/// The same for one of them, at its own value: "peak broadening U. It is one of 3 parameters: …".
std::string rank_note_of(const UndeterminedNames& names, const Parameter& parameter, std::optional<std::size_t> directions);
/// "peak broadening U, phase lbco Size G. The data cannot separate them, so 1 of them must be fixed": the names, a long
/// list cut, with rank_advice.
std::string rank_text(const std::vector<std::string>& names, std::optional<std::size_t> directions);
/// One plain line for each reason, as every form's tooltip or note says it.
std::string su_poor_text();
std::string su_correlated_text(const SuMarks& marks);

/// The report of `project` as `options` ask: the only function that reads a project (ADR-0036 §2).
/// With `progress`, a page can show the report as it is made: it gets the report so far, first with its analysis and
/// every structure and experiment by name (without categories until it is made), then after each one, and stops the
/// build by answering false.
/// `in_view` names the part a page shows now, asked before each one is made, so that one is made next: a structure's
/// place in the report, or the number of structures and then an experiment's place. Any other number, and none, keep
/// the report's order.
using ReportProgress = std::function<bool(const ReportModel&)>;
using ReportInView = std::function<std::size_t()>;
ReportModel build_report(const Project& project, const ReportOptions& options, const ReportProgress& progress = {},
                         const ReportInView& in_view = {});

/// The report's title block and summary alone, from what `project` states: nothing is calculated, so a page shows them
/// while the rest is built.
ReportModel report_header(const Project& project, const ReportOptions& options);
/// The title block with the report's sections, contents, structures and experiments by name: its layout, from what
/// `project` states, before anything is calculated.
ReportModel report_layout(const Project& project, const ReportOptions& options);

/// The model as JSON (ADR-0036 §1): every field, doubles in their shortest round-trip form, a non-finite one as null.
/// This public machine-model representation contains no renderer projections; HTML derives those internally.
/// The text has no literal <, > or &, so it can sit inside an HTML <script> element.
std::string report_to_json(const ReportModel& model);
/// A model from its JSON; throws std::invalid_argument for malformed JSON, a missing field or another schema version.
ReportModel report_from_json(const std::string& json);

}  // namespace edi
