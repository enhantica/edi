// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_PRESENTATION_HPP
#define EDI_PRESENTATION_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "edi/palette.hpp"

// ADR-0021: the pattern presentation — the one description every renderer
// draws (the app's chart now).
// crysta computes every number; this file selects, decimates for the screen and maps to a display
// scale, and computes nothing else. `present_pattern` is a pure function of its two arguments.
// Qt-free, and no crysta type.

namespace edi {

struct ExperimentBase;
class Project;

enum class YScale : std::uint8_t { Linear, Sqrt, Log10 };
enum class Pane : std::uint8_t { Main, Bragg, Residual };
enum class SeriesKind : std::uint8_t { Measured, Calculated, Background, Residual, BraggTicks, StructureCurve };

// One excluded region of the experiment, as [min, max] on the x axis. Never decimated.
struct ExcludedBand {
    double x_min = 0.0, x_max = 0.0;
    bool unmeasured = false;  // a run of points that were not measured, not a region of the user's
};

// The immutable buffers of one experiment, captured on the model's owner thread. Plain data: a
// renderer, or a test, may build one by hand.
struct PatternSource {
    using Column = std::shared_ptr<const std::vector<double>>;
    // A calculated curve with its mark: a painted reflection has a negative surface roughness factor, so the curve is
    // no specimen's pattern and no file takes it. One object, made only from both, so no copy of the samples loses it.
    // It reads as its samples, null for no curve.
    class Curve {
       public:
        Curve() = default;
        Curve(Column samples, bool negative_roughness)
            : samples_(std::move(samples)), negative_roughness_(negative_roughness) {}
        const Column& samples() const { return samples_; }
        bool negative_roughness() const { return negative_roughness_; }
        // The same curve on other samples: reversed, or less its background.
        Curve on(Column samples) const { return {std::move(samples), negative_roughness_}; }
        explicit operator bool() const { return samples_ != nullptr; }
        const std::vector<double>& operator*() const { return *samples_; }
        const std::vector<double>* operator->() const { return samples_.get(); }

       private:
        Column samples_;
        bool negative_roughness_ = false;
    };
    struct Phase {
        std::string structure_id, label;
        std::size_t place = 0;  // the structure's place in the project's list: its row and colour
        Column position;        // `_refln` positions, on the experiment's x axis
        Column readout;         // what a tick's readout shows when not its position: the reflection's d on the d axis
        std::shared_ptr<const std::vector<std::array<std::int32_t, 3>>> hkl;
        // The `_refln` row of each position; empty when they are rows 0, 1, 2, …
        std::vector<std::size_t> rows;
        bool magnetic = false;  // a magnetic structure's magnetic reflections (edi ADR-0078)
    };
    std::string x_title;                   // `2θ (deg)` or `TOF (µs)`
    std::string x_item;                    // the dictionary item of x, whose format its readouts take
    Column x, meas, su, bkg, resid;  // null: the column is absent
    Curve calc;
    std::vector<Phase> phases;
    // Each linked structure's calculated curve above the background (crysta's component_intensities_net), in the
    // order the experiment links them; captured with the calculated columns.
    struct Component {
        std::string structure_id, label;
        std::size_t place = 0;  // the structure's place in the project's list: its colour
        Column net;
        // A magnetic structure's magnetic part, placed as its magnetic reflections are; its
        // other component is then its nuclear part (edi ADR-0078).
        bool magnetic = false;
        // What it stands on instead of the background: a single crystal's magnetic part stands on its nuclear part.
        Column base;
    };
    std::vector<Component> components;
    // What a CSV and an .edi file write for each enabled linked structure, in link order (ADR-0145): its nuclear part,
    // and its magnetic part when it has one (a magnetic Rietveld structure seen by neutrons). A structure without one,
    // a Le Bail or Pawley one included, has its whole curve as the nuclear part. The chart's `components` mark
    // structures for display and are not this. Native axis only.
    struct Contributions {
        std::vector<std::string> structures;
        std::vector<Column> nuclear;
        std::vector<Column> magnetic;  // null: the structure has no magnetic part
    };
    Contributions contributions;
    std::vector<ExcludedBand> excluded;
    // A single crystal's calculated F², one per measured reflection in its order (it has no pattern).
    Column refln_calc;
    // Which measured reflection each row is, when the rows are a single crystal's.
    std::vector<std::size_t> reflections;
    // Whether the calculated curve is no specimen's pattern; nothing where there is no calculated curve.
    std::optional<bool> calc_not_physical() const {
        return calc ? std::optional<bool>(calc.negative_roughness()) : std::nullopt;
    }
    std::size_t experiment_place = 0;  // the experiment's place in the project's list: its colour
    bool current = false;              // the computed columns describe the model now
    bool d_available = false;          // a current d column, so the pattern can be shown on the d axis
    bool single_crystal = false;       // reflections, not a powder pattern: the error bars count in the main y range
};

// The x axis a pattern is captured on: the experiment's own (2θ or TOF), d-spacing, Q or sinθ/λ.
enum class PatternAxis : std::uint8_t { Native, DSpacing, Q, SinThetaOverLambda };

// A d-spacing on another axis, the one conversion every pattern chart and export uses: d itself, Q = 2π/d or
// sinθ/λ = 1/(2d), all in Å or 1/Å. The native axis and a d of 0 or less give NaN.
double d_on_axis(PatternAxis axis, double d);
// An axis by its token, as the app and the report name it: "native", "d_spacing", "q" or "sin_theta_over_lambda";
// an unknown token is the native axis.
PatternAxis pattern_axis_from_token(std::string_view token);
std::string_view pattern_axis_token(PatternAxis axis);
// The title of the d, Q or sinθ/λ axis, with its units: `d (Å)`, `Q (1/Å)`, `sin θ/λ (1/Å)`; empty for the native one.
std::string pattern_axis_title(PatternAxis axis);
// A pattern captured on the d axis, shown on `axis`: unchanged on the d axis, converted by d_on_axis onto the Q or
// sinθ/λ axis (capture_pattern's contract); a source without a current d column is returned as it is.
PatternSource pattern_on_axis(PatternSource on_d, PatternAxis axis);

// Owner thread. The computed columns and the reflections are taken only when the experiment's
// computed categories are current; otherwise they are absent and `current` is false.
// On the d axis x is `_pd_data.d_spacing`, titled `d (Å)`; every column is reversed when d descends (constant
// wavelength), so x ascends (a presented point's row then counts from the last `_data` row), and each excluded band's
// ends and each tick's `_refln.position` are mapped to d along the data, so a tick meets its peak; a tick's readout is
// its `_refln.d_spacing`. On the Q and sinθ/λ axes every value placed on the d axis is converted by d_on_axis and
// the columns are reversed again, so x still ascends. Without a current d column the pattern stays on its own axis.
PatternSource capture_pattern(const Project& project, std::size_t experiment_index,
                              PatternAxis axis = PatternAxis::Native);
// Residual windows over included samples, quiet background and the largest measured peak discrepancies.
std::string pattern_misfit_json(const PatternSource& source, const std::string& dataset_id,
                                std::size_t regions, std::size_t peaks, const char* coverage);
// Whether the d projection of an experiment's pattern reverses its samples (its d falls as its native axis rises): the
// order capture_pattern takes, so a caller placing native samples on d puts each where the projection does.
bool d_projection_reversed(const Project& project, std::size_t experiment_index);

// Owner thread. A single crystal's reflections as a pattern on the Q or sinθ/λ axis (the owner, 2026-11-16): each
// reflection one point at its sinθ/λ converted by d_on_axis (d = 1/(2 sinθ/λ)), the points sorted by x; `meas` and
// `su` the measured F² and its s.u., `calc` the calculated F², or F, sqrt(F²meas) with s.u. su / (2 F) and Fcalc when
// `squared` is false (NaN where F²meas is 0 or less), and `resid` meas − calc; one phase, the linked structure, with
// a tick at every reflection and its h k l, laid out as a powder pattern's (the owner, 2026-11-16). Without measured
// reflections, the reflections a calculation generated, calculated only. Empty, with `current` false, until the
// experiment's computed columns are current, and for any other axis or experiment.
// With `nuclear_share` (single_crystal_nuclear_share, one per reflection in its order) the bars split into the linked
// structure's nuclear part and its magnetic part stacked on it, each a component, and its ticks into two rows, nuclear
// and magnetic, as a powder pattern's (the owner, 2026-11-16); on F the bar splits in the F² proportion.
PatternSource single_crystal_pattern(const Project& project, std::size_t experiment_index, PatternAxis axis,
                                     bool squared, std::span<const double> nuclear_share = {});

// Owner thread. Each reflection's nuclear share of its calculated F², |F_N|² / (|F_N|² + |M⊥|²), for a single crystal
// whose linked structure has moments: crysta reports only the sum, so it is calculated once more with every moment at
// zero, which leaves |F_N|². Empty for any other experiment, when a calculation refuses, or when no moment is set.
std::vector<double> single_crystal_nuclear_share(const Project& project, std::size_t experiment_index);

// One experiment's `_refln` rows grouped into phases, one per structure id in the order the ids first
// appear. A phase's place is its structure's place in `structure_names` (its first place when there
// is no such name). capture_pattern groups this way, and so does a scan's fitted file. With the
// rows' |M⊥|² (edi ADR-0078) a magnetic structure gets two phases, as two structures would: its
// nuclear reflections (F² above zero) and its magnetic ones (|M⊥|² above zero), the magnetic phase
// marked `magnetic` and placed after every structure, at its structure's place among them. A row whose F² and |M⊥|² are
// both not a number (a Le Bail or Pawley structure, which calculates neither part) is one tick of its structure.
// The contributions of one powder experiment, from its computed component columns (structure_components' inputs). A
// structure has a magnetic part when the split columns are there and it is a magnetic Rietveld structure of
// `project`. Without component columns, a single enabled linked structure's curve is `calc` less `bkg`.
PatternSource::Contributions pattern_contributions(const Project& project, const ExperimentBase& experiment,
                                                   std::span<const std::string> order, std::span<const double> net,
                                                   std::span<const double> magnetic, std::span<const double> nuclear,
                                                   const PatternSource::Column& calc, const PatternSource::Column& bkg);

std::vector<PatternSource::Phase> group_reflections(std::span<const std::string> structure_id,
                                                    std::span<const double> position,
                                                    std::span<const std::int32_t> index_h,
                                                    std::span<const std::int32_t> index_k,
                                                    std::span<const std::int32_t> index_l,
                                                    std::span<const std::string> structure_names,
                                                    std::span<const double> f_squared = {},
                                                    std::span<const double> m_perp_squared = {});

// Each structure's curve above the background out of crysta's row-major table (`net`, one value per point and
// structure in `order`), one component per structure, placed as group_reflections places phases. None when the
// table does not hold one value per point and structure. With crysta's magnetic and nuclear tables of the same
// layout (edi ADR-0078), a structure whose magnetic part is not zero gives two components, as two structures would:
// its nuclear part, in its own place, and its magnetic part, marked `magnetic` and placed after every structure as its
// magnetic reflections are; a structure without moments draws as before.
std::vector<PatternSource::Component> structure_components(std::span<const std::string> order,
                                                           std::span<const double> net, std::size_t points,
                                                           std::span<const std::string> structure_names,
                                                           std::span<const double> magnetic = {},
                                                           std::span<const double> nuclear = {});
// A magnetic Le Bail or Pawley structure has one undivided row and curve: they are its magnetic ones, with the magnet and
// its own colour (edi ADR-0084 §7).
void mark_undivided_magnetic(PatternSource& source, const Project& project);
// A tick row's series id: `bragg/<structure id>`, and `bragg/<structure id>/magnetic` for a structure's magnetic
// reflections, so each row is shown and hidden on its own, as a phase is.
std::string bragg_series_id(const PatternSource::Phase& phase);

// What the renderer asks for.
struct PatternView {
    std::optional<double> x_min, x_max;  // absent: the data's full range (the included range when included_only)
    int columns = 0;                     // plot width in device pixels (pixel_columns); 0: no decimation
    YScale y_scale = YScale::Linear;
    bool structure_curves = false;  // each structure's curve over the background (edi ADR-0017 §15)
    // The residual drawn as a band, (meas − calc) ± s.u. (edi ADR-0017 §15): its band's ends count in its pane's range.
    bool residual_band = false;
    // Only the included range (ADR-0044): the default x range runs from the first to the last included point, and
    // no measured point is drawn inside an excluded region. Reflection ticks are hidden there in both states.
    bool included_only = false;
    // Series (by id) still presented whose points do not count in the main pane's range: curves hidden from the
    // chart when the range is to fit the visible ones (edi ADR-0017 §15).
    std::vector<std::string> uncounted;
    // Series (by id) hidden from the chart: a part that stands on another stands on zero while that one is hidden.
    std::vector<std::string> hidden;
    // Every curve with the background subtracted (edi ADR-0017 §15): the measured and calculated values less the
    // calculated background at each point, the background drawn at zero and each structure's curve rising from zero;
    // the residual is unchanged. A pattern with no current background column is drawn as it is.
    bool subtract_background = false;
};

// y is in the pane's display scale. (NaN, NaN) is a gap.
struct PresentedPoint {
    double x = 0.0, y = 0.0;
};

inline constexpr std::size_t kNoRow = std::numeric_limits<std::size_t>::max();

struct PatternSeries {
    SeriesKind kind{};
    Pane pane{};
    std::string id;     // "meas", "calc", "bkg", "resid", "bragg/<structure id>", "structure/<structure id>"
    std::string label;  // the legend text
    std::string style;  // a key of pattern_style_table(): `meas.<experiment place>`, `bragg.<structure place>`
    std::vector<PresentedPoint> points;
    // Per point: its `_data` row, or its `_refln` row; kNoRow for a gap or a tick's end.
    std::vector<std::size_t> rows;
    // Measured, per point: the error bar's ends in the display scale. A NaN lower end is
    // drawn to the bottom of the pane. A structure curve: bar_low is the background its fill starts from. The
    // residual, when the view asks for its band: (meas − calc) ∓ the measured s.u.
    std::vector<double> bar_low, bar_high;
};

// A piece of an axis title in a series' colour: `style` names its style row; empty, it is plain (a separator).
struct TitleSegment {
    std::string text, style;
};

struct AxisDescription {
    std::string title;
    // The title as coloured pieces, each series' word in its colour: the main pane's "meas, calc, bkg" and the
    // residual's "meas − calc", of the series presented. Empty for the x axis.
    std::vector<TitleSegment> segments;
    double min = 0.0, max = 0.0;  // of what is presented, in the display scale
    YScale scale = YScale::Linear;
};

// A pane's share of the height: `fixed_px` when set, else `stretch` of what the fixed panes leave.
struct PaneLayout {
    Pane pane{};
    double stretch = 0.0;
    double fixed_px = 0.0;
};

// A Bragg tick row's label, drawn at the row's left in its colour: the structure's name, its style row and the
// row's centre in the Bragg pane's units (row k from the bottom spans k to k + 1).
struct BraggRowLabel {
    std::string text, style;
    double centre = 0.0;
    bool magnetic = false;  // drawn with the magnet icon rather than the structure's
};

struct PatternPresentation {
    bool current = false;  // the calculated series describe the model now
    AxisDescription x, y_main, y_residual;
    std::vector<PatternSeries> series;
    std::vector<BraggRowLabel> bragg_labels;
    std::vector<ExcludedBand> excluded;
    std::vector<PaneLayout> layout;  // top to bottom
};

PatternPresentation present_pattern(const PatternSource& source, const PatternView& view);

// Whether the experiment declares a background: line-segment points, or polynomial or Chebyshev terms, fitted or not.
// One that declares none has nothing to subtract (PatternView::subtract_background).
bool has_background(const ExperimentBase& experiment);

// How a structure is marked wherever it is shown (edi ADR-0084 §7): its icon, and the structure whose colour draws its
// crystal part. `parent` is set for a magnetic structure whose crystal parent (magnetic_parent_match) is in the project.
struct StructureMark {
    bool magnetic = false;
    std::optional<std::size_t> parent;
    bool operator==(const StructureMark&) const = default;
};
// One mark per structure, in the project's order; of several matching parents, the first.
std::vector<StructureMark> structure_marks(const Project& project);
// The icon of a structure or of one part of its pattern: the magnet for a magnetic one, else the gem.
std::string_view structure_icon(bool magnetic);

// One row of the style table: every colour, width and mark a pattern renderer uses, light and dark.
struct SeriesStyle {
    std::string key, light, dark, mark;
    double width_px = 0.0;
    double opacity = 1.0;
    double marker_px = 0.0;
};
// The style table of a project of `experiments` experiments and `structures` structures in `scheme`: a
// `meas.<place>` row per experiment (at least three), and a `bragg.<place>` and a `structure.<place>` row per
// structure (at least five), each in the palette's colour at the item's position (edi::figure_colour); and the role
// rows: the calculated, background and residual styles in the palette's role colours (edi::role_colour) and the
// excluded-region style. `positions` holds the experiments' positions, then the structures'; empty, or of another
// length, they are colour_positions' for a project with none held. Rows beyond the items take the next free positions.
// With `pattern_set`, the `experiments` are one view's patterns (a scan's datasets) and take pattern_set_colour beside
// the structures' positions, as the Stacked view colours them. With measured_place, only that measured row is
// built; the role and structure rows are unchanged, so a scan's Pattern view need not build every dataset's style.
// The rows of place k are structure k's, its crystal part's when it is magnetic; those of place `structures` + k are its
// magnetic part's. `marks` (structure_marks) says which are magnetic: a magnetic part takes its structure's own colour,
// and the crystal part its parent's, or the next free colour when the project has no parent.
std::vector<SeriesStyle> pattern_style_table(ColourScheme scheme = kDefaultColourScheme, std::size_t experiments = 3,
                                             std::size_t structures = 0, std::span<const std::size_t> positions = {},
                                             bool pattern_set = false,
                                             std::optional<std::size_t> measured_place = std::nullopt,
                                             std::span<const StructureMark> marks = {});

// The display scales. Linear: the value. Sqrt: sign(y) × sqrt(|y|). Log10: log10(y) for y > 0,
// NaN otherwise.
double to_display(double value, YScale scale);
double from_display(double display, YScale scale);
// The original value of a display value, as an axis shows it: `%.6g`, C locale.
std::string axis_label(double display, YScale scale);
// The plot's width in device pixels: max(1, floor(plot_width × device_pixel_ratio)).
int pixel_columns(double plot_width, double device_pixel_ratio);
// The source a view draws from: `source` with its background subtracted when the view asks for that
// (PatternView::subtract_background), else `source` itself. A hover read-out takes the same source as the drawing, so
// it reports the values it points at.
PatternSource presented_source(const PatternSource& source, const PatternView& view);
// What a renderer shows for one presented point: x and the original value, or a tick's `h k l`.
// Empty for a gap or a tick's end.
std::string hover_text(const PatternSource& source, const PatternSeries& series, std::size_t point);

// A series' legend label as coloured pieces: its label in its own style, except the residual's, "Residual (meas −
// calc)", whose `meas − calc` is coloured as the residual pane's title colours it.
std::vector<TitleSegment> legend_label(const PatternPresentation& presentation, const PatternSeries& series);

// One line of a hover read-out: its text and the style key whose colour draws it (empty: the theme's
// text colour), or, when `segments` is not empty, the same text as pieces each in its own style's colour.
struct HoverLine {
    std::string text, style;
    std::vector<TitleSegment> segments;
};
// Diffraction-lib's read-out of one presented point, named as the y titles name the series. A data or residual
// point: `x`, then `meas`, `bkg`, `calc` and `meas − calc` at its `_data` row, each present column in its series'
// colour, `meas − calc` coloured as the residual pane's title with its value in the residual's colour. A Bragg tick:
// the structure's name, `x` and `Miller indices: (h k l)` of its `_refln` row, the Miller indices alone in the
// tick's colour. Numbers with two decimals and a thousands separator. Empty for a gap or a tick's end.
std::vector<HoverLine> hover_readout(const PatternSource& source, const PatternSeries& series, std::size_t point);

// A measured intensity as the read-out writes it: `meas: 1,192.23`.
std::string measured_readout(double value);

// The decimator. A row is visible when its x lies in [x_min, x_max]; one row beyond each edge is
// kept too. The pixel column of a row is min(columns − 1, floor((x − x_min) / (x_max − x_min) ×
// columns)). A run is a stretch of consecutive visible rows whose `low` and `high` are numbers.
// Per run and per column: at most 4 rows are all kept; otherwise the first, the last, the row of
// the least `low` and the row of the greatest `high`. With `columns` <= 0, or an axis that is not
// monotonic, every visible row of a run is kept. Returns the kept rows, ascending.
std::vector<std::size_t> decimate_min_max(std::span<const double> x, std::span<const double> low,
                                          std::span<const double> high, double x_min, double x_max,
                                          int columns);

}  // namespace edi

#endif  // EDI_PRESENTATION_HPP
