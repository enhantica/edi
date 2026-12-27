// SPDX-License-Identifier: BSD-3-Clause
#include "edi/presentation.hpp"

#include <algorithm>
#include <array>
#include <numbers>
#include <cmath>
#include <functional>
#include <iomanip>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <tuple>
#include <utility>

#include "edi/data_load.hpp"
#include "edi/display.hpp"
#include "edi/magnetic_cell.hpp"
#include "edi/model.hpp"
#include "edi/symmetry.hpp"
#include "json.hpp"

namespace edi {
namespace {

const double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kBraggRowPx = 18.0;   // one Bragg row per structure (diffraction-lib's layout)
constexpr double kTickInset = 0.15;    // a tick spans the middle 70 % of its row
constexpr std::size_t kMeasuredRows = 3;     // the style table always lists this many measured rows
constexpr std::size_t kStructureRows = 5;   // and this many structure rows

// The x range a column index is taken over, and whether rows can be binned at all.
struct Columns {
    double x_min = 0.0, x_max = 0.0;
    int count = 0;  // 0: no decimation

    int of(double x) const {
        const double scaled = (x - x_min) / (x_max - x_min) * static_cast<double>(count);
        return std::min(count - 1, static_cast<int>(std::floor(scaled)));
    }
};

bool monotonic(std::span<const double> x) {
    // A row with no place on the axis (padding from before a time-of-flight offset has no d) changes no order.
    bool ascending = true, descending = true;
    double previous = kNaN;
    for (const double value : x) {
        if (std::isnan(value)) {
            continue;
        }
        ascending = ascending && !(value < previous);
        descending = descending && !(value > previous);
        previous = value;
    }
    return ascending || descending;
}

// The kept rows, ascending, and for each the number of its run (runs count from 0 in row order).
struct Kept {
    std::vector<std::size_t> rows;
    std::vector<std::size_t> runs;
};

// The visible rows, and on a monotonic axis one row beyond each edge: 0 for a row left out, 1 for a row in the view,
// 2 for an edge neighbour.
std::vector<char> visible_rows(std::span<const double> x, double x_min, double x_max) {
    const std::size_t n = x.size();
    const auto inside = [&](std::size_t i) { return x[i] >= x_min && x[i] <= x_max; };
    std::vector<char> visible(n, 0);
    for (std::size_t i = 0; i < n; ++i) {
        visible[i] = inside(i) ? 1 : 0;
    }
    if (monotonic(x)) {
        for (std::size_t i = 0; i < n; ++i) {
            if (!std::isnan(x[i]) && !inside(i) && ((i > 0 && inside(i - 1)) || (i + 1 < n && inside(i + 1)))) {
                visible[i] = 2;  // an edge neighbour: always kept, in a column of its own
            }
        }
        // A view that holds no row at all still has its two neighbours: the rows on either side of
        // it, so a line crosses the view.
        for (std::size_t i = 0; i + 1 < n; ++i) {
            const bool straddles = (x[i] < x_min && x[i + 1] > x_max) || (x[i] > x_max && x[i + 1] < x_min);
            if (straddles) {
                visible[i] = visible[i + 1] = 2;
            }
        }
    }
    return visible;
}

// One group: the rows of one run in one pixel column.
struct Group {
    std::size_t count = 0, first = 0, last = 0, least = 0, greatest = 0;
    std::size_t few[4] = {0, 0, 0, 0};
};

// Adds the rows a group keeps, at most four, and empties the group.
void close_group(Kept& kept, Group& group, std::size_t run) {
    if (group.count == 0) {
        return;
    }
    if (group.count <= 4) {
        for (std::size_t k = 0; k < group.count; ++k) {
            kept.rows.push_back(group.few[k]);
            kept.runs.push_back(run);
        }
    } else {
        std::size_t picks[4] = {group.first, group.least, group.greatest, group.last};
        std::sort(std::begin(picks), std::end(picks));
        std::size_t previous = kNoRow;
        for (const std::size_t pick : picks) {
            if (pick != previous) {
                kept.rows.push_back(pick);
                kept.runs.push_back(run);
                previous = pick;
            }
        }
    }
    group = Group{};
}

// Takes row `i` into the group.
void add_row(Group& group, std::size_t i, std::span<const double> low, std::span<const double> high) {
    if (group.count == 0) {
        group.first = group.least = group.greatest = i;
    }
    if (group.count < 4) {
        group.few[group.count] = i;
    }
    if (low[i] < low[group.least]) {
        group.least = i;
    }
    if (high[i] > high[group.greatest]) {
        group.greatest = i;
    }
    group.last = i;
    ++group.count;
}

// `breaks`, when given, marks the rows a run must not continue into from the row before (a segment crossing an
// excluded region with no sample inside it). `passed`, when given, marks the rows left out, which a run goes on past:
// only `breaks` ends it there.
Kept decimate(std::span<const double> x, std::span<const double> low, std::span<const double> high,
              double x_min, double x_max, int columns, std::span<const char> breaks = {},
              std::span<const char> passed = {}) {
    Kept kept;
    const std::size_t n = std::min({x.size(), low.size(), high.size()});
    if (n == 0) {
        return kept;
    }
    const auto valid = [&](std::size_t i) { return !std::isnan(low[i]) && !std::isnan(high[i]); };
    const bool binned = columns > 0 && x_max > x_min && monotonic(x.first(n));
    const Columns bins{x_min, x_max, binned ? columns : 0};

    const std::vector<char> visible = visible_rows(x.first(n), x_min, x_max);

    Group group;
    std::size_t run = 0;
    bool in_run = false;
    int column = 0;
    for (std::size_t i = 0; i < n; ++i) {
        if (i < passed.size() && passed[i] != 0) {
            continue;
        }
        if (in_run && i < breaks.size() && breaks[i] != 0) {
            close_group(kept, group, run);
            ++run;
            in_run = false;
        }
        if (visible[i] == 0 || !valid(i)) {
            if (in_run) {
                close_group(kept, group, run);
                ++run;
                in_run = false;
            }
            continue;
        }
        // Without bins every row is a group of its own; an edge neighbour is one too.
        const int here = !binned ? -1 : visible[i] == 2 ? -2 : bins.of(x[i]);
        if (in_run && (here < 0 || here != column)) {
            close_group(kept, group, run);
        }
        in_run = true;
        column = here;
        add_row(group, i, low, high);
    }
    close_group(kept, group, run);
    return kept;
}

std::pair<double, double> full_range(const std::vector<double>& x) {
    double lo = kNaN, hi = kNaN;
    for (const double value : x) {
        if (std::isnan(value)) {
            continue;
        }
        lo = std::isnan(lo) ? value : std::min(lo, value);
        hi = std::isnan(hi) ? value : std::max(hi, value);
    }
    return {std::isnan(lo) ? 0.0 : lo, std::isnan(hi) ? 0.0 : hi};
}

// Widens an axis to what a series presents.
void cover(AxisDescription& axis, bool& any, double value) {
    if (std::isnan(value)) {
        return;
    }
    axis.min = any ? std::min(axis.min, value) : value;
    axis.max = any ? std::max(axis.max, value) : value;
    any = true;
}

std::vector<double> displayed(const std::vector<double>& values, YScale scale) {
    std::vector<double> out(values.size());
    for (std::size_t i = 0; i < values.size(); ++i) {
        out[i] = to_display(values[i], scale);
    }
    return out;
}

// Two decimations of the same rows taken together, each row once, in row order: a band keeps the extremes of both its
// centre and its ends.
Kept union_of(const Kept& first, const Kept& second) {
    Kept merged;
    std::size_t a = 0, b = 0;
    while (a < first.rows.size() || b < second.rows.size()) {
        const bool take_a = b == second.rows.size() || (a < first.rows.size() && first.rows[a] <= second.rows[b]);
        // cppcheck-suppress containerOutOfBounds ; take_a is false only while b < second.rows.size()
        const std::size_t row = take_a ? first.rows[a] : second.rows[b];
        const std::size_t run = take_a ? first.runs[a] : second.runs[b];
        if (take_a && b < second.rows.size() && second.rows[b] == row) {
            ++b;
        }
        take_a ? ++a : ++b;
        merged.rows.push_back(row);
        merged.runs.push_back(run);
    }
    return merged;
}

// A line series from the kept rows, with one gap point between two runs.
void fill_points(PatternSeries& series, const Kept& kept, const std::vector<double>& x,
                 const std::vector<double>& display) {
    series.points.reserve(kept.rows.size() + 8);
    series.rows.reserve(kept.rows.size() + 8);
    for (std::size_t k = 0; k < kept.rows.size(); ++k) {
        if (k > 0 && kept.runs[k] != kept.runs[k - 1]) {
            series.points.push_back({kNaN, kNaN});
            series.rows.push_back(kNoRow);
        }
        const std::size_t row = kept.rows[k];
        series.points.push_back({x[row], display[row]});
        series.rows.push_back(row);
    }
}

// An axis title from its data item in the dictionary: `2θ (deg)`.
std::string axis_title(const char* uid) {
    const std::string units = units_label(uid);
    return units.empty() ? label(uid) : label(uid) + " (" + units + ")";
}

// An experiment's or a structure's style row is its place's.
std::string style_key(const char* base, std::size_t place) { return std::string(base) + "." + std::to_string(place); }

// Six significant digits, as `%.6g` spells them in the C locale, whatever the process's locale is (I21): a
// label has a decimal point, never a comma.
std::string number(double value) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(6) << value;
    return stream.str();
}

// A value of item `uid` as a point label or a read-out shows it: by the item's dictionary format (the residual, meas −
// calc, by the measured intensity's), with a comma between thousands in a read-out, as diffraction-lib's (`1,192.23`).
std::string item_number(const std::string& uid, double value) {
    return uid.empty() || !std::isfinite(value) ? number(value) : display_text(uid, value);
}

std::string readout_number(const std::string& uid, double value) {
    std::string text = item_number(uid, value);
    const std::size_t start = text.starts_with('-') ? 1 : 0;
    if (text.find_first_of("eEn", start) != std::string::npos) {
        return text;  // an exponent, inf or nan: no thousands to group
    }
    const std::size_t point = std::min(text.find('.'), text.size());
    for (std::size_t at = point; at > start + 3; at -= 3) {
        text.insert(at - 3, ",");
    }
    return text;
}

// The dictionary item a series' values are of.
const char* series_item(SeriesKind kind) {
    switch (kind) {
        case SeriesKind::Measured:
        case SeriesKind::Residual:
            return "data.intensity_meas";
        case SeriesKind::Calculated:
            return "data.intensity_calc";
        case SeriesKind::Background:
            return "data.intensity_bkg";
        case SeriesKind::StructureCurve:
            return "pd_calc.component_intensities_net";
        case SeriesKind::BraggTicks:
            break;
    }
    return "";
}

}  // namespace

double to_display(double value, YScale scale) {
    switch (scale) {
        case YScale::Linear:
            return value;
        case YScale::Sqrt:
            return std::isnan(value) ? value : std::copysign(std::sqrt(std::fabs(value)), value);
        case YScale::Log10:
            return value > 0.0 ? std::log10(value) : kNaN;
    }
    return value;
}

double from_display(double display, YScale scale) {
    switch (scale) {
        case YScale::Linear:
            return display;
        case YScale::Sqrt:
            return std::copysign(display * display, display);
        case YScale::Log10:
            return std::pow(10.0, display);
    }
    return display;
}

std::string axis_label(double display, YScale scale) {
    const double value = from_display(display, scale);
    return number(value == 0.0 ? 0.0 : value);  // never "-0"
}

int pixel_columns(double plot_width, double device_pixel_ratio) {
    const double columns = std::floor(plot_width * device_pixel_ratio);
    return columns >= 1.0 ? static_cast<int>(columns) : 1;
}

std::vector<std::size_t> decimate_min_max(std::span<const double> x, std::span<const double> low,
                                          std::span<const double> high, double x_min, double x_max,
                                          int columns) {
    return decimate(x, low, high, x_min, x_max, columns).rows;
}

std::vector<StructureMark> structure_marks(const Project& project) {
    std::vector<StructureMark> marks(project.structures.size());
    for (std::size_t child = 0; child < marks.size(); ++child) {
        const Structure& structure = *project.structures[child];
        marks[child].magnetic = structure_magnetic(structure);
        if (!marks[child].magnetic) continue;
        const auto first = [&](const auto& matches) -> std::optional<std::size_t> {
            for (std::size_t parent = 0; parent < marks.size(); ++parent) {
                if (parent != child && matches(*project.structures[parent])) return parent;
            }
            return std::nullopt;
        };
        marks[child].parent = first([&](const Structure& parent) {
            try {
                return magnetic_parent_match(structure, parent) == MagneticParentMatch::Exact;
            } catch (const std::invalid_argument&) {
                return false;  // a structure crysta refuses is no match
            }
        });
        // A parent fitted or edited since: the child's record still names it, also after a reopen.
        if (!marks[child].parent) {
            marks[child].parent = first([&](const Structure& parent) { return magnetic_parent_recorded(structure, parent); });
        }
    }
    return marks;
}

std::string_view structure_icon(bool magnetic) { return magnetic ? "ed:magnetic-form-factors" : "ed:structure"; }

std::vector<SeriesStyle> pattern_style_table(ColourScheme scheme, std::size_t experiments, std::size_t structures,
                                             std::span<const std::size_t> positions, bool pattern_set,
                                             std::optional<std::size_t> measured_place,
                                             std::span<const StructureMark> marks) {
    // edi ADR-0017 §15: easydiffractionbeta's chart widths (its QtCharts1dTab.qml; the residual's 1 px line and the
    // Bragg ticks' 1 px lines as it draws them, the owner, 2026-10-02). Every colour is the palette's (ADR-0038): an
    // experiment's and a structure's at its position, the calculated, background and residual colours its role colours.
    const std::size_t measured_rows = std::max(experiments, kMeasuredRows);
    // A row for every structure and, past them, one for each structure's magnetic part (edi ADR-0078).
    const std::size_t structure_rows = std::max(2 * structures, kStructureRows);
    // The items at their positions, as given (they never collide) or as a project with none held takes them; the rows
    // past them at the next free positions.
    const bool given = positions.size() == experiments + structures;
    const std::vector<std::size_t> allocated = given ? std::vector<std::size_t>{}
                                                     : colour_positions(scheme, experiments, structures);
    const std::span<const std::size_t> held = given ? positions : std::span<const std::size_t>(allocated);
    const std::vector<std::size_t> spare_measured =
        free_positions(scheme, FigureKind::Experiment, measured_rows - experiments, held);
    const std::span<const std::size_t> own = held.subspan(experiments);
    // The next free positions, for a crystal part without a parent and for the rows past the project's. A scan's
    // datasets can hold more positions than the palette has: only the structures' then count as taken.
    std::vector<std::size_t> spare_structure = free_positions(scheme, FigureKind::Structure, structure_rows, held);
    if (pattern_set && spare_structure.front() >= kPaletteColourCount) {
        spare_structure = free_positions(scheme, FigureKind::Structure, structure_rows, own);
    }
    // Each structure's crystal part (edi ADR-0084 §7).
    std::vector<std::size_t> crystal(own.begin(), own.end());
    std::size_t next_spare = 0;
    for (std::size_t place = 0; place < std::min(structures, marks.size()); ++place) {
        if (marks[place].magnetic) {
            const std::optional<std::size_t>& parent = marks[place].parent;
            crystal[place] = parent && *parent < structures ? own[*parent] : spare_structure[next_spare++];
        }
    }
    // Shades past the palette spread over the positions the project itself uses.
    const std::size_t count = held.empty() ? 0 : *std::max_element(held.begin(), held.end()) + 1;
    const auto colour = [&](std::size_t position, bool dark) { return figure_colour(scheme, position, count, dark); };
    const auto measured_at = [&](std::size_t place) {
        return place < experiments ? held[place] : spare_measured[place - experiments];
    };
    const auto structure_at = [&](std::size_t place) {
        if (place < structures) {
            return crystal[place];
        }
        return place < 2 * structures ? own[place - structures] : spare_structure[place - structures];
    };
    const std::vector<std::size_t> structure_positions(own.begin(), own.end());
    const auto measured = [&](std::size_t place, bool dark) {
        return pattern_set && place < experiments
                   ? pattern_set_colour(scheme, place, experiments, structure_positions, dark)
                   : colour(measured_at(place), dark);
    };
    std::vector<SeriesStyle> table;
    const std::size_t first_measured = measured_place ? std::min(*measured_place, measured_rows - 1) : 0;
    const std::size_t last_measured = measured_place ? first_measured + 1 : measured_rows;
    for (std::size_t place = first_measured; place < last_measured; ++place) {
        table.push_back({"meas." + std::to_string(place), measured(place, false), measured(place, true),
                         "line+markers+bars", 2.0, 1.0, 5.0});
    }
    const auto role = [scheme](ChartRole chart_role, bool dark) { return role_colour(scheme, chart_role, dark); };
    table.push_back({"calc", role(ChartRole::TotalCalculation, false), role(ChartRole::TotalCalculation, true), "line",
                     2.0, 1.0, 0.0});
    // The background dashed, as easyDiffraction drew it (the owner, 2026-10-22).
    table.push_back({"bkg", role(ChartRole::Background, false), role(ChartRole::Background, true), "line+dash", 1.0,
                     1.0, 0.0});
    table.push_back({"resid", role(ChartRole::Difference, false), role(ChartRole::Difference, true), "line", 1.0, 1.0,
                     0.0});
    // A structure's ticks and its curve (an outline over a soft fill) take the same colour.
    for (std::size_t place = 0; place < structure_rows; ++place) {
        table.push_back({"bragg." + std::to_string(place), colour(structure_at(place), false),
                         colour(structure_at(place), true), "ticks", 1.0, 1.0, 0.0});
    }
    for (std::size_t place = 0; place < structure_rows; ++place) {
        table.push_back({"structure." + std::to_string(place), colour(structure_at(place), false),
                         colour(structure_at(place), true), "line+fill", 1.5, 0.25, 0.0});
    }
    table.push_back({"excluded", "#8C8C8C", "#8C8C8C", "band", 0.0, 0.15, 0.0});
    return table;
}

namespace {

// `values` in reverse order, or null for a null column.
PatternSource::Column reversed(const PatternSource::Column& values) {
    if (!values) {
        return nullptr;
    }
    return std::make_shared<const std::vector<double>>(values->rbegin(), values->rend());
}

// The d of a native x, linear between the data's rows; beyond the data the end rows' d, or with `extend` the end rows'
// line carried on.
double d_at(const std::vector<double>& native, const std::vector<double>& d, double x, bool extend = false) {
    const bool ascending = native.front() <= native.back();
    std::size_t upper = 0;
    if (ascending) {
        upper = static_cast<std::size_t>(std::lower_bound(native.begin(), native.end(), x) - native.begin());
    } else {
        upper = static_cast<std::size_t>(
            std::lower_bound(native.begin(), native.end(), x, std::greater<>()) - native.begin());
    }
    if (upper == 0) {
        if (!extend) {
            return d.front();
        }
        upper = 1;
    } else if (upper >= native.size()) {
        if (!extend) {
            return d.back();
        }
        upper = native.size() - 1;
    }
    const double x0 = native[upper - 1], x1 = native[upper];
    const double share = x1 != x0 ? (x - x0) / (x1 - x0) : 0.0;
    return d[upper - 1] + share * (d[upper] - d[upper - 1]);
}

// Whether d falls as the native axis rises, from the first and the last row that have one.
bool d_falls(const std::vector<double>& d) {
    const auto has = [](double value) { return std::isfinite(value); };
    const auto first = std::find_if(d.begin(), d.end(), has);
    return first != d.end() && *first > *std::find_if(d.rbegin(), d.rend(), has);
}

// The source on the d axis: x, the ticks and the excluded bands in d (capture_pattern's contract).
void to_d_axis(PatternSource& source, const PdDataBase& data, const PowderReflnDataBase& refln) {
    const std::vector<double>& d = data.d_spacing.values();
    const std::vector<double>& native = data.axis();
    if (!source.d_available) {
        return;
    }
    const auto [native_min, native_max] = full_range(native);
    std::vector<ExcludedBand> bands;
    for (const ExcludedBand& band : source.excluded) {
        if (band.x_max < native_min || band.x_min > native_max) {
            continue;  // beyond the data: its ends would fall on the end row, which it does not hold
        }
        double a = d_at(native, d, band.x_min), b = d_at(native, d, band.x_max);
        if (!std::isfinite(a) || !std::isfinite(b)) {
            // Padding from before a time-of-flight offset, where no d-spacing exists: the band's rows that have one.
            std::vector<double> inside;
            for (std::size_t row = 0; row < native.size(); ++row) {
                if (native[row] >= band.x_min && native[row] <= band.x_max && std::isfinite(d[row])) {
                    inside.push_back(d[row]);
                }
            }
            if (inside.empty()) {
                continue;
            }
            std::tie(a, b) = full_range(inside);
        }
        bands.push_back({std::min(a, b), std::max(a, b), band.unmeasured});
    }
    source.excluded = std::move(bands);
    source.x_title = axis_title("data.d_spacing");
    source.x_item = "data.d_spacing";
    source.x = data.d_spacing.buffer();
    if (d_falls(d)) {
        for (PatternSource::Column* column : {&source.x, &source.meas, &source.su, &source.bkg, &source.resid}) {
            *column = reversed(*column);
        }
        source.calc = source.calc.on(reversed(source.calc.samples()));
        for (PatternSource::Component& component : source.components) {
            component.net = reversed(component.net);
            component.base = reversed(component.base);
        }
    }
    // A tick is drawn where its peak is: its native position mapped as the points are, so the zero and line shifts
    // that move the peak off the reflection's d move the tick with it. Its readout keeps the reflection's d.
    const std::vector<double>& reflection_d = refln.d_spacing.values();
    for (PatternSource::Phase& phase : source.phases) {
        const std::size_t count = phase.position ? phase.position->size() : 0;
        std::vector<double> drawn(count), readout(count, kNaN);
        for (std::size_t index = 0; index < count; ++index) {
            drawn[index] = d_at(native, d, (*phase.position)[index], true);
            const std::size_t row = phase.rows.empty() ? index : phase.rows[index];
            if (row < reflection_d.size()) {
                readout[index] = reflection_d[row];
            }
        }
        phase.position = std::make_shared<const std::vector<double>>(std::move(drawn));
        phase.readout = std::make_shared<const std::vector<double>>(std::move(readout));
    }
}

// The source on the Q or sinθ/λ axis, from the source on the d axis: every x value, band end and tick converted,
// and the columns reversed, since both fall as d grows.
void to_reciprocal_axis(PatternSource& source, PatternAxis axis) {
    const auto converted = [axis](const PatternSource::Column& values) -> PatternSource::Column {
        if (!values) {
            return values;
        }
        std::vector<double> out(values->size());
        std::transform(values->begin(), values->end(), out.begin(), [axis](double d) { return d_on_axis(axis, d); });
        return std::make_shared<const std::vector<double>>(std::move(out));
    };
    for (ExcludedBand& band : source.excluded) {
        const double a = d_on_axis(axis, band.x_min), b = d_on_axis(axis, band.x_max);
        band = {std::min(a, b), std::max(a, b), band.unmeasured};
    }
    source.x = converted(source.x);
    for (PatternSource::Column* column : {&source.x, &source.meas, &source.su, &source.bkg, &source.resid}) {
        *column = reversed(*column);
    }
    source.calc = source.calc.on(reversed(source.calc.samples()));
    for (PatternSource::Component& component : source.components) {
        component.net = reversed(component.net);
        component.base = reversed(component.base);
    }
    for (PatternSource::Phase& phase : source.phases) {
        phase.position = converted(phase.position);
        phase.readout = converted(phase.readout);
    }
    source.x_title = pattern_axis_title(axis);
    // The dictionary has no Q item: Q's readouts take the plain number format.
    source.x_item = axis == PatternAxis::Q ? std::string() : std::string("refln.sin_theta_over_lambda");
}

}  // namespace

double d_on_axis(PatternAxis axis, double d) {
    if (!(d > 0.0)) {
        return kNaN;
    }
    switch (axis) {
        case PatternAxis::DSpacing:
            return d;
        case PatternAxis::Q:
            return 2.0 * std::numbers::pi / d;
        case PatternAxis::SinThetaOverLambda:
            return 0.5 / d;
        case PatternAxis::Native:
            break;
    }
    return kNaN;
}

namespace {
constexpr std::array<std::string_view, 4> kAxisTokens{"native", "d_spacing", "q", "sin_theta_over_lambda"};
}  // namespace

PatternAxis pattern_axis_from_token(std::string_view token) {
    for (std::size_t i = 0; i < kAxisTokens.size(); ++i) {
        if (token == kAxisTokens[i]) {
            return static_cast<PatternAxis>(i);
        }
    }
    return PatternAxis::Native;
}

std::string_view pattern_axis_token(PatternAxis axis) { return kAxisTokens[static_cast<std::size_t>(axis)]; }

std::string pattern_axis_title(PatternAxis axis) {
    switch (axis) {
        case PatternAxis::DSpacing:
            return axis_title("data.d_spacing");
        case PatternAxis::Q:
            return "Q (1/Å)";  // the dictionary has no Q item
        case PatternAxis::SinThetaOverLambda:
            return axis_title("refln.sin_theta_over_lambda");
        case PatternAxis::Native:
            break;
    }
    return {};
}

PatternSource pattern_on_axis(PatternSource on_d, PatternAxis axis) {
    if ((axis == PatternAxis::Q || axis == PatternAxis::SinThetaOverLambda) && on_d.d_available) {
        to_reciprocal_axis(on_d, axis);
    }
    return on_d;
}

PatternSource single_crystal_pattern(const Project& project, std::size_t experiment_index, PatternAxis axis,
                                     bool squared, std::span<const double> nuclear_share) {
    PatternSource source;
    const ExperimentBase& experiment = *project.experiments[experiment_index];
    source.experiment_place = experiment_index;
    source.single_crystal = true;
    if (!experiment.reflections.has_value() ||
        (axis != PatternAxis::Q && axis != PatternAxis::SinThetaOverLambda)) {
        return source;
    }
    source.current = experiment.computed_current();
    if (!source.current) {
        return source;
    }
    const ReflnDataBase& refln = *experiment.reflections;
    const std::vector<double>& s = refln.sin_theta_over_lambda.values();
    const std::vector<double>& calc = refln.intensity_calc.values();
    const std::size_t measured = refln.size();
    const std::size_t count = measured > 0 ? measured : refln.generated_index_h.size();
    if (count == 0 || s.size() != count) {
        return source;
    }
    std::vector<std::size_t> order(count);
    std::vector<double> x(count);
    for (std::size_t i = 0; i < count; ++i) {
        order[i] = i;
        x[i] = s[i] > 0.0 ? d_on_axis(axis, 0.5 / s[i]) : kNaN;
    }
    std::stable_sort(order.begin(), order.end(), [&x](std::size_t a, std::size_t b) { return x[a] < x[b]; });
    std::vector<double> xs(count), meas, su, calcs, resid;
    auto hkl = std::make_shared<std::vector<std::array<std::int32_t, 3>>>(count);
    const bool has_calc = calc.size() == count;
    if (has_calc) {
        calcs.resize(count);
    }
    if (measured > 0) {
        meas.resize(count);
        su.resize(count);
    }
    if (measured > 0 && has_calc) {
        resid.resize(count);
    }
    for (std::size_t k = 0; k < count; ++k) {
        const std::size_t i = order[k];
        xs[k] = x[i];
        (*hkl)[k] = measured > 0 ? std::array<std::int32_t, 3>{refln.index_h[i], refln.index_k[i], refln.index_l[i]}
                                 : std::array<std::int32_t, 3>{refln.generated_index_h[i], refln.generated_index_k[i],
                                                               refln.generated_index_l[i]};
        if (has_calc) {
            calcs[k] = squared ? calc[i] : std::sqrt(std::max(0.0, calc[i]));
        }
        if (measured > 0) {
            const double f2 = refln.intensity_meas[i], f2_su = refln.intensity_meas_su[i];
            if (squared) {
                meas[k] = f2;
                su[k] = f2_su;
            } else {
                const double f = f2 > 0.0 ? std::sqrt(f2) : kNaN;
                meas[k] = f;
                su[k] = f2 > 0.0 ? f2_su / (2.0 * f) : kNaN;
            }
            if (!resid.empty()) {
                resid[k] = meas[k] - calcs[k];
            }
        }
    }
    const auto column = [](std::vector<double> values) -> PatternSource::Column {
        return values.empty() ? nullptr : std::make_shared<const std::vector<double>>(std::move(values));
    };
    // The linked structure's ticks, in its colour and named by it, as a powder pattern's phase. With a magnetic part,
    // two rows and two components, as a powder pattern's magnetic structure has (edi ADR-0078): the nuclear reflections
    // and part, and the magnetic ones, their part stacked on the nuclear. A disabled
    // link gives no ticks.
    if (!experiment.linked_structures.empty() && experiment.linked_structures[0]->enabled.get()) {
        PatternSource::Phase phase;
        phase.structure_id = experiment.linked_structures[0]->structure_id;
        phase.label = phase.structure_id;
        for (std::size_t place = 0; place < project.structures.size(); ++place) {
            if (project.structures[place]->name.value() == phase.structure_id) {
                phase.place = place;
            }
        }
        const bool split = nuclear_share.size() == count && !calcs.empty() &&
                           std::any_of(nuclear_share.begin(), nuclear_share.end(), [](double v) { return v < 1.0; });
        if (!split) {
            phase.position = std::make_shared<const std::vector<double>>(xs);
            phase.hkl = std::move(hkl);
            source.phases.push_back(std::move(phase));
        } else {
            PatternSource::Phase magnetic = phase;
            magnetic.magnetic = true;
            magnetic.place = std::max<std::size_t>(project.structures.size(), 1) + phase.place;
            std::vector<double> nuclear_x, magnetic_x, nuclear_part(count), magnetic_part(count);
            std::vector<std::array<std::int32_t, 3>> nuclear_hkl, magnetic_hkl;
            for (std::size_t k = 0; k < count; ++k) {
                const double share = nuclear_share[order[k]];
                nuclear_part[k] = calcs[k] * share;
                magnetic_part[k] = calcs[k] - nuclear_part[k];
                if (share > 0.0) {
                    nuclear_x.push_back(xs[k]);
                    nuclear_hkl.push_back((*hkl)[k]);
                    phase.rows.push_back(k);
                }
                if (share < 1.0) {
                    magnetic_x.push_back(xs[k]);
                    magnetic_hkl.push_back((*hkl)[k]);
                    magnetic.rows.push_back(k);
                }
            }
            phase.position = std::make_shared<const std::vector<double>>(std::move(nuclear_x));
            phase.hkl = std::make_shared<const std::vector<std::array<std::int32_t, 3>>>(std::move(nuclear_hkl));
            magnetic.position = std::make_shared<const std::vector<double>>(std::move(magnetic_x));
            magnetic.hkl = std::make_shared<const std::vector<std::array<std::int32_t, 3>>>(std::move(magnetic_hkl));
            PatternSource::Component nuclear_component;
            nuclear_component.structure_id = phase.structure_id;
            nuclear_component.label = phase.label;
            nuclear_component.place = phase.place;
            nuclear_component.net = std::make_shared<const std::vector<double>>(std::move(nuclear_part));
            PatternSource::Component magnetic_component = nuclear_component;
            magnetic_component.magnetic = true;
            magnetic_component.place = magnetic.place;
            magnetic_component.base = nuclear_component.net;
            magnetic_component.net = std::make_shared<const std::vector<double>>(std::move(magnetic_part));
            source.components.push_back(std::move(nuclear_component));
            source.components.push_back(std::move(magnetic_component));
            source.phases.push_back(std::move(phase));
            source.phases.push_back(std::move(magnetic));
        }
    }
    if (measured > 0) source.reflections = std::move(order);
    source.x = column(std::move(xs));
    source.resid = column(std::move(resid));
    source.meas = column(std::move(meas));
    source.su = column(std::move(su));
    source.calc = {column(std::move(calcs)), false};  // a single crystal has no surface roughness
    source.x_title = pattern_axis_title(axis);
    source.x_item = axis == PatternAxis::Q ? std::string() : std::string("refln.sin_theta_over_lambda");
    source.d_available = true;
    return source;
}

bool d_projection_reversed(const Project& project, std::size_t experiment_index) {
    if (experiment_index >= project.experiments.size()) return false;
    const ExperimentBase& experiment = *project.experiments[experiment_index];
    if (!experiment.data.has_value()) return false;
    const std::vector<double>& d = experiment.data->d_spacing.values();
    return d_falls(d);  // to_d_axis's own rule
}

PatternSource capture_pattern(const Project& project, std::size_t experiment_index, PatternAxis axis) {
    PatternSource source;
    const ExperimentBase& experiment = *project.experiments[experiment_index];
    source.experiment_place = experiment_index;
    const auto regions = excluded_region_ranges(experiment.excluded_regions);
    for (const auto& [start, end] : regions) source.excluded.push_back({std::min(start, end), std::max(start, end)});
    for (const auto& [start, end] : unmeasured_runs(experiment, regions)) source.excluded.push_back({start, end, true});
    if (experiment.reflections.has_value()) {  // a single crystal: its calculated F², by reflection
        source.current = experiment.computed_current();
        const ComputedColumn<double>& calc = experiment.reflections->intensity_calc;
        if (source.current && !calc.empty()) {
            source.refln_calc = calc.buffer();
        }
        return source;
    }
    if (!experiment.data.has_value()) {
        return source;
    }
    const PdDataBase& data = *experiment.data;
    if (data.two_theta.has_value() == data.time_of_flight.has_value()) {
        return source;  // no single engaged axis: nothing to present
    }
    source.x_item = data.two_theta.has_value() ? "data.two_theta" : "data.time_of_flight";
    source.x_title = axis_title(source.x_item.c_str());
    const auto copy = [](const std::vector<double>& values) -> PatternSource::Column {
        return values.empty() ? nullptr : std::make_shared<const std::vector<double>>(values);
    };
    source.x = copy(data.axis());
    source.meas = copy(data.intensity_meas);
    source.su = copy(data.intensity_meas_su);
    source.current = experiment.computed_current();
    if (!source.current) {
        return source;
    }
    source.d_available = data.d_spacing.values().size() == data.axis().size() && data.axis().size() >= 2;
    const auto shared = [](const ComputedColumn<double>& column) -> PatternSource::Column {
        return column.empty() ? nullptr : column.buffer();
    };
    source.calc = {shared(data.intensity_calc), data.negative_roughness};
    source.bkg = shared(data.intensity_bkg);
    source.resid = shared(data.residual);

    const PowderReflnDataBase& refln = experiment.refln;
    std::vector<std::string> names;
    names.reserve(project.structures.size());
    for (const auto& structure : project.structures) {
        names.push_back(structure->name);
    }
    source.phases = group_reflections(refln.structure_id.values(), refln.position.values(),
                                      refln.index_h.values(), refln.index_k.values(),
                                      refln.index_l.values(), names, refln.f_squared_calc.values(),
                                      refln.f_m_perp_squared_calc.values());
    source.components = structure_components(data.component_order.values(), data.component_intensities_net.values(),
                                              data.axis().size(), names, data.component_intensities_magnetic.values(),
                                              data.component_intensities_nuclear.values());
    mark_undivided_magnetic(source, project);
    if (axis == PatternAxis::Native) {
        source.contributions = pattern_contributions(
            project, experiment, data.component_order.values(), data.component_intensities_net.values(),
            data.component_intensities_magnetic.values(), data.component_intensities_nuclear.values(),
            source.calc.samples(),
            source.bkg);
    }
    // Computed rows cached before a link was disabled still name its structure: a disabled link shows no ticks or
    // component.
    const auto disabled = [&experiment](const std::string& key) {
        // A magnetic structure's magnetic rows are keyed `<id>/magnetic`: they belong to <id>.
        constexpr std::string_view kMagnetic = "/magnetic";
        const std::string structure = key.ends_with(kMagnetic) ? key.substr(0, key.size() - kMagnetic.size()) : key;
        return std::none_of(experiment.linked_structures.begin(), experiment.linked_structures.end(),
                            [&structure, &experiment](const auto& link) {
                                return link->enabled.get() && links_structure(experiment, *link, structure);
                            });
    };
    std::erase_if(source.phases, [&](const PatternSource::Phase& phase) { return disabled(phase.structure_id); });
    std::erase_if(source.components, [&](const PatternSource::Component& part) { return disabled(part.structure_id); });
    if (axis != PatternAxis::Native) {
        to_d_axis(source, data, refln);
        return pattern_on_axis(std::move(source), axis);
    }
    return source;
}

void mark_undivided_magnetic(PatternSource& source, const Project& project) {
    const auto mark = [&project](auto& part) {
        const std::size_t count = project.structures.size();
        if (part.place < count && !part.magnetic && structure_magnetic(*project.structures[part.place]) &&
            !project.structures[part.place]->calc_method.empty()) {
            part.magnetic = true;
            part.place += count;
        }
    };
    std::for_each(source.phases.begin(), source.phases.end(), mark);
    std::for_each(source.components.begin(), source.components.end(), mark);
}

std::vector<PatternSource::Component> structure_components(std::span<const std::string> order,
                                                           std::span<const double> net, std::size_t points,
                                                           std::span<const std::string> structure_names,
                                                           std::span<const double> magnetic,
                                                           std::span<const double> nuclear) {
    std::vector<PatternSource::Component> components;
    if (order.empty() || net.size() != points * order.size()) {
        return components;
    }
    const bool split = magnetic.size() == net.size() && nuclear.size() == net.size();
    const auto column = [&](std::span<const double> table, std::size_t k) {
        std::vector<double> values(points);
        for (std::size_t row = 0; row < points; ++row) {
            values[row] = table[row * order.size() + k];
        }
        return values;
    };
    std::vector<PatternSource::Component> magnetic_parts;
    for (std::size_t k = 0; k < order.size(); ++k) {
        PatternSource::Component component;
        component.structure_id = order[k];
        component.label = order[k];
        component.place = k;
        for (std::size_t place = 0; place < structure_names.size(); ++place) {
            if (structure_names[place] == order[k]) {
                component.place = place;
            }
        }
        std::vector<double> magnetic_values = split ? column(magnetic, k) : std::vector<double>();
        const bool has_magnetic = std::any_of(magnetic_values.begin(), magnetic_values.end(),
                                              [](double value) { return value != 0.0 && !std::isnan(value); });
        if (has_magnetic) {
            PatternSource::Component part = component;
            part.magnetic = true;
            part.place = std::max(structure_names.size(), component.place + 1) + component.place;
            part.net = std::make_shared<const std::vector<double>>(std::move(magnetic_values));
            magnetic_parts.push_back(std::move(part));
            component.net = std::make_shared<const std::vector<double>>(column(nuclear, k));
        } else {
            component.net = std::make_shared<const std::vector<double>>(column(net, k));
        }
        components.push_back(std::move(component));
    }
    components.insert(components.end(), std::make_move_iterator(magnetic_parts.begin()),
                      std::make_move_iterator(magnetic_parts.end()));
    return components;
}

PatternSource::Contributions pattern_contributions(const Project& project, const ExperimentBase& experiment,
                                                   std::span<const std::string> order, std::span<const double> net,
                                                   std::span<const double> magnetic, std::span<const double> nuclear,
                                                   const PatternSource::Column& calc, const PatternSource::Column& bkg) {
    PatternSource::Contributions out;
    const auto enabled = [&experiment](const std::string& id) {
        return std::any_of(experiment.linked_structures.begin(), experiment.linked_structures.end(), [&](const auto& link) {
            return link->enabled.get() && links_structure(experiment, *link, id);
        });
    };
    if (order.empty() || net.empty()) {
        // An .edi file holds no lists for a single structure without a magnetic part: its curve is calc less bkg.
        const auto link = std::find_if(experiment.linked_structures.begin(), experiment.linked_structures.end(),
                                       [](const auto& candidate) { return candidate->enabled.get(); });
        const std::size_t links = static_cast<std::size_t>(std::count_if(
            experiment.linked_structures.begin(), experiment.linked_structures.end(),
            [](const auto& candidate) { return candidate->enabled.get(); }));
        if (links != 1 || !calc || !bkg || calc->size() != bkg->size()) return out;
        std::vector<double> curve(calc->size());
        for (std::size_t i = 0; i < curve.size(); ++i) curve[i] = (*calc)[i] - (*bkg)[i];
        out.structures.push_back((*link)->structure_id.value());
        out.nuclear.push_back(std::make_shared<const std::vector<double>>(std::move(curve)));
        out.magnetic.emplace_back();
        return out;
    }
    if (net.size() % order.size() != 0) return out;
    const std::size_t points = net.size() / order.size();
    const bool split = magnetic.size() == net.size() && nuclear.size() == net.size();
    const auto column = [&](std::span<const double> table, std::size_t k) {
        std::vector<double> values(points);
        for (std::size_t row = 0; row < points; ++row) values[row] = table[row * order.size() + k];
        return std::make_shared<const std::vector<double>>(std::move(values));
    };
    for (std::size_t k = 0; k < order.size(); ++k) {
        if (!enabled(order[k])) continue;
        bool magnetic_part = false;
        if (split) {
            for (const auto& structure : project.structures) {
                if (structure->name.value() == order[k]) {
                    magnetic_part = structure_magnetic(*structure) && structure->calc_method.empty();
                    break;
                }
            }
        }
        out.structures.push_back(order[k]);
        out.nuclear.push_back(column(magnetic_part ? nuclear : net, k));
        out.magnetic.push_back(magnetic_part ? column(magnetic, k) : nullptr);
    }
    return out;
}

std::string bragg_series_id(const PatternSource::Phase& phase) {
    // A magnetic phase's key already ends in "/magnetic" (group_reflections): suffixed again, its legend entry named a
    // series no curve has, and hiding it left the magnetic contribution drawn (the owner, 2026-11-23).
    const bool suffixed = phase.structure_id.ends_with("/magnetic");
    return "bragg/" + phase.structure_id + (phase.magnetic && !suffixed ? "/magnetic" : "");
}

std::vector<PatternSource::Phase> group_reflections(std::span<const std::string> structure_id,
                                                    std::span<const double> position,
                                                    std::span<const std::int32_t> index_h,
                                                    std::span<const std::int32_t> index_k,
                                                    std::span<const std::int32_t> index_l,
                                                    std::span<const std::string> structure_names,
                                                    std::span<const double> f_squared,
                                                    std::span<const double> m_perp_squared) {
    struct Building {
        PatternSource::Phase phase;
        std::vector<double> position;
        std::vector<std::array<std::int32_t, 3>> hkl;
    };
    std::vector<Building> building;
    const std::size_t rows = std::min({structure_id.size(), position.size(), index_h.size(),
                                       index_k.size(), index_l.size()});
    const bool magnetic = m_perp_squared.size() >= rows && f_squared.size() >= rows && rows > 0;
    const auto phase_of = [&](const std::string& key, const std::string& id, bool magnetic_phase) {
        auto found = std::find_if(building.begin(), building.end(),
                                  [&](const Building& b) { return b.phase.structure_id == key; });
        if (found == building.end()) {
            Building next;
            next.phase.structure_id = key;
            next.phase.label = id;
            next.phase.magnetic = magnetic_phase;
            next.phase.place = building.size();
            for (std::size_t place = 0; place < structure_names.size(); ++place) {
                if (structure_names[place] == id) {
                    next.phase.place = place;
                }
            }
            if (magnetic_phase) {
                next.phase.place += std::max(structure_names.size(), next.phase.place + 1);
            }
            building.push_back(std::move(next));
            found = building.end() - 1;
        }
        return found;
    };
    for (std::size_t row = 0; row < rows; ++row) {
        const std::string& id = structure_id[row];
        // A Le Bail or Pawley structure's row holds nuclear and magnetic intensity as one value and calculates neither
        // part (both not a number, edi ADR-0114): one tick on the structure's own row.
        const bool parted = magnetic && (std::isfinite(f_squared[row]) || std::isfinite(m_perp_squared[row]));
        const bool nuclear = !parted || f_squared[row] > 0.0;
        if (nuclear) {
            auto found = phase_of(id, id, false);
            found->position.push_back(position[row]);
            found->hkl.push_back({index_h[row], index_k[row], index_l[row]});
            found->phase.rows.push_back(row);
        }
        if (parted && m_perp_squared[row] > 0.0) {
            auto found = phase_of(id + "/magnetic", id, true);
            found->position.push_back(position[row]);
            found->hkl.push_back({index_h[row], index_k[row], index_l[row]});
            found->phase.rows.push_back(row);
        }
    }
    std::vector<PatternSource::Phase> phases;
    phases.reserve(building.size());
    for (Building& b : building) {
        b.phase.position = std::make_shared<const std::vector<double>>(std::move(b.position));
        b.phase.hkl =
            std::make_shared<const std::vector<std::array<std::int32_t, 3>>>(std::move(b.hkl));
        if (building.size() == 1 && b.phase.rows.size() == rows) {
            b.phase.rows.clear();  // rows 0, 1, 2, …
        }
        phases.push_back(std::move(b.phase));
    }
    return phases;
}

namespace {

// `source` with its calculated background subtracted from the measured and calculated columns and the background
// column at zero; unchanged without a current background column of the data's length.
PatternSource background_subtracted(const PatternSource& source) {
    if (!source.current || !source.x || !source.bkg || source.bkg->size() != source.x->size()) {
        return source;
    }
    const std::vector<double>& bkg = *source.bkg;
    const auto less_bkg = [&bkg](const PatternSource::Column& column) -> PatternSource::Column {
        if (!column || column->size() != bkg.size()) {
            return column;
        }
        auto out = std::make_shared<std::vector<double>>(*column);
        for (std::size_t i = 0; i < out->size(); ++i) {
            (*out)[i] -= bkg[i];
        }
        return out;
    };
    PatternSource out = source;
    out.meas = less_bkg(source.meas);
    out.calc = source.calc.on(less_bkg(source.calc.samples()));
    out.bkg = std::make_shared<const std::vector<double>>(bkg.size(), 0.0);
    return out;
}

// The y titles as coloured pieces, from the series already presented.
void fill_y_titles(PatternPresentation& out, bool has_residual) {
    std::string measured_style, calculated_style;
    for (const PatternSeries& series : out.series) {
        if (series.kind == SeriesKind::Measured) {
            measured_style = series.style;
        } else if (series.kind == SeriesKind::Calculated) {
            calculated_style = series.style;
        }
    }
    for (const PatternSeries& series : out.series) {
        const char* word = series.kind == SeriesKind::Measured     ? "meas"
                           : series.kind == SeriesKind::Calculated ? "calc"
                           : series.kind == SeriesKind::Background ? "bkg"
                                                                   : nullptr;
        if (word == nullptr || series.pane != Pane::Main) {
            continue;
        }
        if (!out.y_main.segments.empty()) {
            out.y_main.segments.push_back({", ", ""});
        }
        out.y_main.segments.push_back({word, series.style});
    }
    if (has_residual && !measured_style.empty() && !calculated_style.empty()) {
        out.y_residual.segments = {{"meas", measured_style}, {" \xE2\x88\x92 ", ""}, {"calc", calculated_style}};
    }
}

// Whether an x value lies inside an excluded region.
bool in_excluded(const PatternSource& source, double value) {
    return std::any_of(source.excluded.begin(), source.excluded.end(),
                       [value](const ExcludedBand& band) { return value >= band.x_min && value <= band.x_max; });
}

// Each row's own exclusion. A row that was not measured is out by its own uncertainty: no band holds one at a measured
// row's x.
std::vector<PointExclusion> row_exclusions(const PatternSource& source, const std::vector<double>& x) {
    return source.su && source.su->size() == x.size() ? point_exclusions(x, *source.su)
                                                      : std::vector<PointExclusion>(x.size());
}

// `values` with a gap at every row that was not measured or lies inside an excluded region.
std::vector<double> masked_rows(std::vector<double> values, const std::vector<double>& x,
                                const PatternSource& source) {
    const std::vector<PointExclusion> points = row_exclusions(source, x);
    for (std::size_t i = 0; i < values.size() && i < x.size(); ++i) {
        if (points[i].unmeasured || in_excluded(source, x[i])) {
            values[i] = kNaN;
        }
    }
    return values;
}

// Whether a series' points count in the main pane's range.
bool counted_series(const PatternView& view, const std::string& id) {
    return std::find(view.uncounted.begin(), view.uncounted.end(), id) == view.uncounted.end();
}

// The column's values when it has one per row of x, else null.
const std::vector<double>* sized_column(const PatternSource::Column& column, const std::vector<double>& x) {
    return column && column->size() == x.size() && !x.empty() ? column.get() : nullptr;
}

// The Bragg ticks, one series per structure and at most one tick per pixel column; returns the number of rows.
std::size_t add_bragg_ticks(PatternPresentation& out, const PatternSource& source, const PatternView& view) {
    std::vector<const PatternSource::Phase*> phases;
    if (source.current) {
        for (const PatternSource::Phase& phase : source.phases) {
            if (phase.position) {
                phases.push_back(&phase);
            }
        }
    }
    std::stable_sort(phases.begin(), phases.end(),
                     [](const auto* a, const auto* b) { return a->place < b->place; });
    const bool binned = view.columns > 0 && out.x.max > out.x.min;
    const Columns bins{out.x.min, out.x.max, binned ? view.columns : 0};
    for (std::size_t k = 0; k < phases.size(); ++k) {
        const PatternSource::Phase& phase = *phases[k];
        PatternSeries series;
        series.kind = SeriesKind::BraggTicks;
        series.pane = Pane::Bragg;
        series.id = bragg_series_id(phase);
        series.label = phase.label;
        series.style = style_key("bragg", phase.place);
        const double row_bottom = static_cast<double>(phases.size() - k - 1);
        out.bragg_labels.push_back({phase.label, series.style, row_bottom + 0.5, phase.magnetic});
        std::vector<char> taken(binned ? static_cast<std::size_t>(view.columns) : 0, 0);
        for (std::size_t r = 0; r < phase.position->size(); ++r) {
            const double position = (*phase.position)[r];
            // A tick is drawn inside the view's x range or not at all, and never inside an excluded region; the
            // reflection stays in the calculation, since its tails reach included points (edi ADR-0044).
            if (std::isnan(position) || position < out.x.min || position > out.x.max || in_excluded(source, position)) {
                continue;
            }
            if (binned) {
                char& slot = taken[static_cast<std::size_t>(std::max(0, bins.of(position)))];
                if (slot != 0) {
                    continue;
                }
                slot = 1;
            }
            series.points.push_back({position, row_bottom + kTickInset});
            series.points.push_back({position, row_bottom + 1.0 - kTickInset});
            series.points.push_back({kNaN, kNaN});
            series.rows.push_back(r < phase.rows.size() ? phase.rows[r] : r);
            series.rows.push_back(kNoRow);
            series.rows.push_back(kNoRow);
        }
        out.series.push_back(std::move(series));
    }
    return phases.size();
}

// Turns the residual, the last series added, into its band when the view asks for one.
void add_residual_band(PatternPresentation& out, bool& any_residual, const PatternSource& source,
                       const PatternView& view, const std::vector<double>& x, const std::vector<char>& crossing,
                       const std::vector<char>& passed) {
    const std::vector<double>* resid = sized_column(source.resid, x);
    const std::vector<double>* su = sized_column(source.su, x);
    if (view.residual_band && resid != nullptr && !out.series.empty() &&
        out.series.back().kind == SeriesKind::Residual) {
        PatternSeries& series = out.series.back();
        const std::vector<double> centre = masked_rows(displayed(*resid, YScale::Linear), x, source);
        std::vector<double> low(x.size()), high(x.size());
        for (std::size_t i = 0; i < x.size(); ++i) {
            const double half = su != nullptr && std::isfinite((*su)[i]) ? (*su)[i] : 0.0;
            low[i] = centre[i] - half;
            high[i] = centre[i] + half;
        }
        const Kept kept = union_of(decimate(x, centre, centre, out.x.min, out.x.max, view.columns, crossing, passed),
                                   decimate(x, low, high, out.x.min, out.x.max, view.columns, crossing, passed));
        series.points.clear();
        series.rows.clear();
        fill_points(series, kept, x, centre);
        series.bar_low.reserve(series.rows.size());
        series.bar_high.reserve(series.rows.size());
        for (const std::size_t row : series.rows) {
            series.bar_low.push_back(row == kNoRow ? kNaN : low[row]);
            series.bar_high.push_back(row == kNoRow ? kNaN : high[row]);
        }
        for (std::size_t k = 0; k < series.points.size(); ++k) {
            cover(out.y_residual, any_residual, series.points[k].y);
            cover(out.y_residual, any_residual, series.bar_low[k]);
            cover(out.y_residual, any_residual, series.bar_high[k]);
        }
    }
}

// The measured series with its bars.
void add_measured(PatternPresentation& out, bool& any_main, const PatternSource& source, const PatternView& view,
                  const std::vector<double>& x, const std::vector<char>& crossing, const std::vector<char>& passed,
                  const std::vector<double>* meas) {
    PatternSeries series;
    series.kind = SeriesKind::Measured;
    series.pane = Pane::Main;
    series.id = "meas";
    series.label = "Measured (meas)";
    series.style = style_key("meas", source.experiment_place);
    const std::vector<double> display =
        view.included_only ? masked_rows(displayed(*meas, view.y_scale), x, source) : displayed(*meas, view.y_scale);
    const std::vector<double>* su = sized_column(source.su, x);
    std::vector<double> bar_low(x.size()), bar_high(x.size());
    for (std::size_t i = 0; i < x.size(); ++i) {
        // A point without a finite s.u. has a bar (and a band) of no width, never one to the pane's floor.
        const double half = su != nullptr && std::isfinite((*su)[i]) ? (*su)[i] : 0.0;
        bar_low[i] = std::isnan(display[i]) ? kNaN : to_display((*meas)[i] - half, view.y_scale);
        bar_high[i] = std::isnan(display[i]) ? kNaN : to_display((*meas)[i] + half, view.y_scale);
    }
    // The measured line keeps the full range unless only the included range is shown.
    const std::span<const char> measured_breaks =
        view.included_only ? std::span<const char>(crossing) : std::span<const char>();
    const std::span<const char> measured_passed =
        view.included_only ? std::span<const char>(passed) : std::span<const char>();
    Kept kept = decimate(x, display, display, out.x.min, out.x.max, view.columns, measured_breaks, measured_passed);
    if (su != nullptr) {
        // A bar end that cannot be drawn stands in as the measured value, so both passes see
        // the same runs.
        std::vector<double> low(x.size()), high(x.size());
        for (std::size_t i = 0; i < x.size(); ++i) {
            low[i] = std::isnan(bar_low[i]) ? display[i] : bar_low[i];
            high[i] = std::isnan(bar_high[i]) ? display[i] : bar_high[i];
        }
        kept = union_of(kept, decimate(x, low, high, out.x.min, out.x.max, view.columns, measured_breaks, measured_passed));
    }
    fill_points(series, kept, x, display);
    series.bar_low.reserve(series.rows.size());
    series.bar_high.reserve(series.rows.size());
    for (const std::size_t row : series.rows) {
        series.bar_low.push_back(row == kNoRow ? kNaN : bar_low[row]);
        series.bar_high.push_back(row == kNoRow ? kNaN : bar_high[row]);
    }
    for (std::size_t k = 0; k < series.points.size() && counted_series(view, series.id); ++k) {
        cover(out.y_main, any_main, series.points[k].y);
        // A powder pattern's range is its values' alone, so a few large uncertainties do not stretch it.
        if (!source.single_crystal) continue;
        cover(out.y_main, any_main, series.bar_low[k]);
        cover(out.y_main, any_main, series.bar_high[k]);
    }
    out.series.push_back(std::move(series));
}

// One structure's curve, its fill down to the background or to the part it stands on.
void add_structure_curve(PatternPresentation& out, bool& any_main, const PatternSource& source,
                         const PatternView& view, const std::vector<double>& x, const std::vector<char>& crossing,
                         const std::vector<char>& passed, const std::vector<double>* bkg, const PatternSource::Component& component) {
    const std::vector<double>* net = sized_column(component.net, x);
    // A single crystal has no background: its parts stand on zero, or on another part.
    // A part stacks only on a part that is shown: with the nuclear part hidden, the magnetic bars rise from zero.
    const bool base_hidden =
        component.base && std::find(view.hidden.begin(), view.hidden.end(), "structure/" + component.structure_id) !=
                              view.hidden.end();
    const std::vector<double>* stands_on = component.base && !base_hidden ? sized_column(component.base, x)
                                           : component.base                ? nullptr
                                                                           : bkg;
    if (!view.structure_curves || net == nullptr || (stands_on != nullptr && stands_on->size() != net->size())) {
        return;
    }
    const std::vector<double> zeros(stands_on == nullptr ? net->size() : 0, 0.0);
    const std::vector<double>& under = stands_on == nullptr ? zeros : *stands_on;
    std::vector<double> upper(net->size());
    for (std::size_t row = 0; row < upper.size(); ++row) {
        upper[row] = under[row] + (*net)[row];
    }
    const std::vector<double> display = masked_rows(displayed(upper, view.y_scale), x, source);
    const std::vector<double> base = masked_rows(displayed(under, view.y_scale), x, source);
    // A background the log scale cannot show still leaves the curve drawn: its rows are kept by the curve.
    std::vector<double> kept_low(base.size());
    for (std::size_t row = 0; row < base.size(); ++row) {
        kept_low[row] = std::isnan(base[row]) ? display[row] : base[row];
    }
    PatternSeries series;
    series.kind = SeriesKind::StructureCurve;
    series.pane = Pane::Main;
    series.id = "structure/" + component.structure_id + (component.magnetic ? "/magnetic" : "");
    series.label = component.label;
    series.style = style_key("structure", component.place);
    fill_points(series, decimate(x, kept_low, display, out.x.min, out.x.max, view.columns, crossing, passed), x,
                display);
    series.bar_low.reserve(series.rows.size());
    for (const std::size_t row : series.rows) {
        series.bar_low.push_back(row == kNoRow ? kNaN : base[row]);
    }
    for (const PresentedPoint& point : series.points) {
        if (counted_series(view, series.id)) {
            cover(out.y_main, any_main, point.y);
        }
    }
    out.series.push_back(std::move(series));
}

}  // namespace

bool has_background(const ExperimentBase& experiment) {
    return experiment.background_type == "line-segment" ? !experiment.background.empty()
                                                        : !experiment.background_terms.empty();
}

PatternSource presented_source(const PatternSource& source, const PatternView& view) {
    return view.subtract_background ? background_subtracted(source) : source;
}

namespace {
// The ranges a line of the pattern breaks at (line_gaps), from its bands.
std::vector<std::pair<double, double>> gaps_of(const PatternSource& source) {
    std::vector<std::pair<double, double>> regions, runs;
    for (const ExcludedBand& band : source.excluded) (band.unmeasured ? runs : regions).emplace_back(band.x_min, band.x_max);
    static const std::vector<double> kNone;
    return line_gaps(source.x ? *source.x : kNone, std::move(regions), runs);
}
}  // namespace

PatternPresentation present_pattern(const PatternSource& given, const PatternView& view) {
    const PatternSource subtracted = view.subtract_background ? background_subtracted(given) : PatternSource{};
    const PatternSource& source = view.subtract_background ? subtracted : given;
    PatternPresentation out;
    out.current = source.current;
    out.excluded = source.excluded;
    out.x.title = source.x_title;
    out.y_main.title = "Intensity";
    out.y_main.scale = view.y_scale;
    out.y_residual.title = "Residual";  // the owner, 2026-10-02
    static const std::vector<double> kNone;
    const std::vector<double>& x = source.x ? *source.x : kNone;
    const auto excluded = [&](double value) { return in_excluded(source, value); };
    const std::vector<PointExclusion> points = row_exclusions(source, x);
    const auto left_out = [&](std::size_t row) { return points[row].unmeasured || excluded(x[row]); };
    std::pair<double, double> range = full_range(x);
    if (view.included_only) {
        std::vector<double> included;
        for (std::size_t row = 0; row < x.size(); ++row) {
            if (!left_out(row)) {
                included.push_back(x[row]);
            }
        }
        if (!included.empty()) {
            range = full_range(included);
        }
    }
    out.x.min = view.x_min.value_or(range.first);
    out.x.max = view.x_max.value_or(range.second);
    // The curves never cross an excluded region, even with no row inside it, nor do the measured points when only the
    // included range is shown. They go on past a few unmeasured points (line_gaps).
    std::vector<char> passed(x.size(), 0);
    for (std::size_t row = 0; row < x.size(); ++row) passed[row] = left_out(row) ? 1 : 0;
    const std::vector<char> crossing = line_breaks(x, passed, gaps_of(source));
    const auto masked = [&](std::vector<double> values) { return masked_rows(std::move(values), x, source); };
    bool any_main = false, any_residual = false;
    const auto counted = [&view](const std::string& id) { return counted_series(view, id); };

    const auto column_for = [&](const PatternSource::Column& column) { return sized_column(column, x); };

    // --- measured: the union of two passes, over the values and over the bar ends ---------------
    if (const std::vector<double>* meas = column_for(source.meas)) {
        add_measured(out, any_main, source, view, x, crossing, passed, meas);
    }

    // --- the lines -------------------------------------------------------------------------------
    const auto line = [&](const PatternSource::Column& column, SeriesKind kind, Pane pane,
                          const char* id, const char* label, const char* style, YScale scale) {
        const std::vector<double>* values = column_for(column);
        if (values == nullptr) {
            return;
        }
        PatternSeries series;
        series.kind = kind;
        series.pane = pane;
        series.id = id;
        series.label = label;
        series.style = style;
        const std::vector<double> display = masked(displayed(*values, scale));
        fill_points(series, decimate(x, display, display, out.x.min, out.x.max, view.columns, crossing, passed), x,
                    display);
        for (const PresentedPoint& point : series.points) {
            if (pane == Pane::Residual) {
                cover(out.y_residual, any_residual, point.y);
            } else if (counted(series.id)) {
                cover(out.y_main, any_main, point.y);
            }
        }
        out.series.push_back(std::move(series));
    };
    if (source.current) {
        line(source.calc.samples(), SeriesKind::Calculated, Pane::Main, "calc", "Total calculated (calc)", "calc",
             view.y_scale);
        line(source.bkg, SeriesKind::Background, Pane::Main, "bkg", "Background (bkg)", "bkg",
             view.y_scale);
        // Each structure's curve over the background, its fill down to the background (bar_low); not stacked.
        const std::vector<double>* bkg = column_for(source.bkg);
        for (const PatternSource::Component& component : source.components) {
            add_structure_curve(out, any_main, source, view, x, crossing, passed, bkg, component);
        }
        line(source.resid, SeriesKind::Residual, Pane::Residual, "resid", "Residual (meas − calc)", "resid",
             YScale::Linear);
        // In band style, the residual's band, ± the measured s.u. (none where it has none): its rows are taken, as the
        // measured band's, from both the centre values and the band's ends, so a narrow s.u. peak between flat
        // residuals is kept.
        add_residual_band(out, any_residual, source, view, x, crossing, passed);
    }
    const bool has_residual = std::any_of(out.series.begin(), out.series.end(), [](const auto& s) {
        return s.kind == SeriesKind::Residual;
    });

    // --- the Bragg ticks: one series per structure, at most one tick per pixel column -------------
    const std::size_t phase_rows = add_bragg_ticks(out, source, view);

    // --- the layout, top to bottom ------------------------------------------------------------------
    out.layout.push_back({Pane::Main, has_residual ? 0.7 : 1.0, 0.0});
    if (phase_rows != 0) {
        out.layout.push_back({Pane::Bragg, 0.0, kBraggRowPx * static_cast<double>(phase_rows)});
    }
    if (has_residual) {
        out.layout.push_back({Pane::Residual, 0.3, 0.0});
    }

    // --- the y titles as coloured pieces: each presented series' word in its colour, plain separators --------------
    fill_y_titles(out, has_residual);
    return out;
}

std::vector<TitleSegment> legend_label(const PatternPresentation& presentation, const PatternSeries& series) {
    if (series.kind == SeriesKind::Residual && !presentation.y_residual.segments.empty()) {
        std::vector<TitleSegment> label{{"Residual (", series.style}};
        label.insert(label.end(), presentation.y_residual.segments.begin(), presentation.y_residual.segments.end());
        label.push_back({")", series.style});
        return label;
    }
    return {{series.label, series.style}};
}

std::string hover_text(const PatternSource& source, const PatternSeries& series, std::size_t point) {
    if (point >= series.rows.size() || series.rows[point] == kNoRow) {
        return {};
    }
    const std::size_t row = series.rows[point];
    if (series.kind == SeriesKind::BraggTicks) {
        for (const PatternSource::Phase& phase : source.phases) {
            if (bragg_series_id(phase) != series.id || !phase.hkl) {
                continue;
            }
            // The tick's place among this phase's reflections.
            std::size_t index = row;
            if (!phase.rows.empty()) {
                const auto found = std::find(phase.rows.begin(), phase.rows.end(), row);
                if (found == phase.rows.end()) {
                    return {};
                }
                index = static_cast<std::size_t>(found - phase.rows.begin());
            }
            if (index >= phase.hkl->size()) {
                return {};
            }
            const auto& hkl = (*phase.hkl)[index];
            return std::to_string(hkl[0]) + " " + std::to_string(hkl[1]) + " " +
                   std::to_string(hkl[2]);
        }
        return {};
    }
    const PatternSource::Column& column = series.kind == SeriesKind::Measured     ? source.meas
                                          : series.kind == SeriesKind::Calculated ? source.calc.samples()
                                          : series.kind == SeriesKind::Background ? source.bkg
                                                                                  : source.resid;
    if (!source.x || !column || row >= source.x->size() || row >= column->size()) {
        return {};
    }
    return item_number(source.x_item, (*source.x)[row]) + ", " + item_number(series_item(series.kind), (*column)[row]);
}

std::string measured_readout(double value) {
    return "meas: " + readout_number(series_item(SeriesKind::Measured), value);
}

std::vector<HoverLine> hover_readout(const PatternSource& source, const PatternSeries& series, std::size_t point) {
    if (point >= series.rows.size() || series.rows[point] == kNoRow) {
        return {};
    }
    const std::size_t row = series.rows[point];
    if (series.kind == SeriesKind::BraggTicks) {
        for (const PatternSource::Phase& phase : source.phases) {
            if (bragg_series_id(phase) != series.id || !phase.hkl || !phase.position) {
                continue;
            }
            std::size_t index = row;
            if (!phase.rows.empty()) {
                const auto found = std::find(phase.rows.begin(), phase.rows.end(), row);
                if (found == phase.rows.end()) {
                    return {};
                }
                index = static_cast<std::size_t>(found - phase.rows.begin());
            }
            const PatternSource::Column& read = phase.readout ? phase.readout : phase.position;
            if (index >= phase.hkl->size() || index >= read->size()) {
                return {};
            }
            const auto& hkl = (*phase.hkl)[index];
            // Only the Miller indices take the tick's colour (the owner, 2026-10-03).
            return {{phase.structure_id, "", {}},
                    {"x: " + readout_number(source.x_item, (*read)[index]), "", {}},
                    {"Miller indices: (" + std::to_string(hkl[0]) + " " + std::to_string(hkl[1]) + " " +
                         std::to_string(hkl[2]) + ")",
                     series.style,
                     {}}};
        }
        return {};
    }
    if (!source.x || row >= source.x->size()) {
        return {};
    }
    std::vector<HoverLine> lines{{"x: " + readout_number(source.x_item, (*source.x)[row]), "", {}}};
    const auto line = [&lines, row](const char* name, const PatternSource::Column& column, SeriesKind kind,
                                    std::string style) {
        if (column && row < column->size()) {
            lines.push_back(
                {std::string(name) + ": " + readout_number(series_item(kind), (*column)[row]), std::move(style), {}});
        }
    };
    const std::string measured_style = style_key("meas", source.experiment_place);
    line("meas", source.meas, SeriesKind::Measured, measured_style);
    line("bkg", source.bkg, SeriesKind::Background, "bkg");
    line("calc", source.calc.samples(), SeriesKind::Calculated, "calc");
    // Named and coloured as the residual pane's title (edi ADR-0017 §15), its value in the residual's colour.
    if (source.resid && row < source.resid->size()) {
        const std::string value = ": " + readout_number(series_item(SeriesKind::Residual), (*source.resid)[row]);
        lines.push_back({"meas \xE2\x88\x92 calc" + value,
                         "resid",
                         {{"meas", measured_style}, {" \xE2\x88\x92 ", ""}, {"calc", "calc"}, {value, "resid"}}});
    }
    return lines;
}

// The same residual windows serve fit-stage reports and the desktop's pattern inspection.
std::string pattern_misfit_json(const PatternSource& source, const std::string& dataset_id,
                                std::size_t regions, std::size_t peaks, const char* coverage) {
    const auto json_number = [](double value) { return std::isfinite(value) ? json::Value(value) : json::Value(nullptr); };
    json::Object out{{"dataset_id",dataset_id},{"axis_kind",source.x_item},
        {"axis_unit",has_item(source.x_item) ? units_label(source.x_item) : std::string{}},{"current",source.current},{"coverage",coverage},
        {"calculated_not_physical",source.calc_not_physical() ? json::Value(*source.calc_not_physical()) : json::Value(nullptr)}};
    const auto total=source.x?source.x->size():std::size_t{};
    const auto sized=[total](const PatternSource::Column& c){return c && c->size()==total;};
    if(!total || !sized(source.meas) || !sized(source.calc.samples())) {
        out.emplace_back("points", 0);out.emplace_back("available", false);out.emplace_back("reason", "no_measured_or_calculated_column");return json::write(out);
    }
    const auto& x=*source.x;const auto& m=*source.meas;const auto& c=*source.calc;
    const bool has_bkg=sized(source.bkg),has_su=sized(source.su);
    std::vector<std::size_t> used;used.reserve(total);
    std::vector<double> sigma(total,0.0);
    for(std::size_t i=0;i<total;++i) {
        if(!std::isfinite(x[i]) || !std::isfinite(m[i]) || !std::isfinite(c[i]))continue;
        bool excluded=false;
        for(const auto& band:source.excluded)excluded=excluded || (x[i]>=band.x_min && x[i]<=band.x_max);
        if(excluded)continue;
        // A supplied sigma that is not a positive number leaves its row out; a Poisson weight would be invented.
        const double s=has_su?(*source.su)[i]:m[i]>0?std::sqrt(m[i]):0.0;
        if(!std::isfinite(s) || s<=0)continue;
        sigma[i]=s;used.push_back(i);
    }
    out.emplace_back("points", static_cast<double>(used.size()));
    out.emplace_back("available", !used.empty());
    if(used.empty()){out.emplace_back("reason", "no_usable_points");return json::write(out);}
    const auto weighted=[&](std::size_t i){return (m[i]-c[i])/sigma[i];};
    double square=0;for(const auto i:used)square+=weighted(i)*weighted(i);
    out.emplace_back("x_min", json_number(x[used.front()]));out.emplace_back("x_max", json_number(x[used.back()]));
    out.emplace_back("weighted_rms", json_number(std::sqrt(square/static_cast<double>(used.size()))));
    json::Array parts;
    const auto count=std::min(regions,used.size());
    for(std::size_t r=0;r<count;++r) {
        const auto first=used.size()*r/count,end=used.size()*(r+1)/count;
        double sum=0,sq=0;
        for(auto k=first;k<end;++k){const auto w=weighted(used[k]);sum+=w;sq+=w*w;}
        const auto n=static_cast<double>(end-first);
        parts.emplace_back(json::Object{{"x_from",json_number(x[used[first]])},{"x_to",json_number(x[used[end-1]])},{"points",static_cast<double>(end-first)},
            {"weighted_rms",json_number(std::sqrt(sq/n))},{"weighted_mean",json_number(sum/n)}});
    }
    out.emplace_back("regions", parts);
    if(has_bkg) {
        const auto& b=*source.bkg;double sum=0,sq=0;std::size_t quiet=0;
        for(const auto i:used) {
            if(!std::isfinite(b[i]) || !(c[i]-b[i]<0.5*sigma[i]))continue;  // strictly below half a sigma
            const auto w=(m[i]-b[i])/sigma[i];sum+=w;sq+=w*w;++quiet;
        }
        json::Object background{{"quiet_points",static_cast<double>(quiet)}};
        if(quiet){background.emplace_back("weighted_mean", json_number(sum/static_cast<double>(quiet)));background.emplace_back("weighted_rms", json_number(std::sqrt(sq/static_cast<double>(quiet))));}
        out.emplace_back("background", background);
        // Each reflection's peak: the run of included points around it where the calculated peak stands above a
        // tenth of its height. An excluded or unusable point ends the run, and a reflection whose nearest point is not
        // included has no peak to measure. Overlapping runs are one combined peak: its numbers belong to all of its
        // reflections together, never to one of them.
        struct Support {std::size_t lo=0,hi=0;double position=0;std::string phase;};
        std::vector<Support> supports;
        std::vector<std::size_t> place(total,used.size());
        for(std::size_t k=0;k<used.size();++k)place[used[k]]=k;
        // Rows k and k+1 are one run: adjacent native rows, or a few unmeasured points apart (line_gaps), with no
        // excluded region anywhere between them, so a region lying wholly between two samples ends a peak as well as
        // one covering a sample.
        const std::vector<std::pair<double,double>> gaps=gaps_of(source);
        const std::vector<PointExclusion> rows=has_su?point_exclusions(x,*source.su):std::vector<PointExclusion>(total);
        const auto parted=[&gaps](double from,double to) {
            const auto lo=std::min(from,to),hi=std::max(from,to);
            return std::any_of(gaps.begin(),gaps.end(),[lo,hi](const auto& gap){return gap.second>=lo && gap.first<=hi;});
        };
        const auto joined=[&](std::size_t k) {
            for(std::size_t i=used[k]+1;i<used[k+1];++i)if(!rows[i].unmeasured)return false;
            return !parted(x[used[k]],x[used[k+1]]);
        };
        for(const auto& phase:source.phases) {
            if(!phase.position)continue;
            for(const double p:*phase.position) {
                if(!std::isfinite(p) || p<x[used.front()] || p>x[used.back()])continue;
                // A center inside an excluded region has no peak, wherever the region's edges fall between samples.
                if(parted(p,p))continue;
                // The seed is the nearest row on the center's own side of every excluded region. If that row is not
                // usable (no valid weight, a non-finite value) the reflection has no peak: a neighbor beyond it is
                // another peak's support, not this one's.
                std::size_t near=total;double best=std::numeric_limits<double>::infinity();
                for(std::size_t i=0;i<total;++i) {
                    const auto d=std::abs(x[i]-p);
                    if(!std::isfinite(d) || d>=best || rows[i].unmeasured || parted(x[i],p))continue;
                    best=d;near=i;
                }
                if(near==total || place[near]==used.size())continue;
                const auto at=place[near];
                const double top=c[near]-b[near];
                if(!(top>0))continue;
                auto lo=at,hi=at;
                while(lo>0 && joined(lo-1) && c[used[lo-1]]-b[used[lo-1]]>0.1*top)--lo;
                while(hi+1<used.size() && joined(hi) && c[used[hi+1]]-b[used[hi+1]]>0.1*top)++hi;
                supports.push_back({lo,hi,p,phase.structure_id});
            }
        }
        std::sort(supports.begin(),supports.end(),[](const Support& l,const Support& r){return l.lo<r.lo || (l.lo==r.lo && l.hi<r.hi);});
        struct Peak {std::size_t lo=0,hi=0;std::vector<double> positions;std::vector<std::string> phases;double chi=0;
            std::optional<double> ratio{},shift{},width{};};
        std::vector<Peak> found;
        for(const auto& support:supports) {
            if(!found.empty() && support.lo<=found.back().hi) {
                auto& last=found.back();last.hi=std::max(last.hi,support.hi);
                last.positions.push_back(support.position);last.phases.push_back(support.phase);continue;
            }
            found.push_back({support.lo,support.hi,{support.position},{support.phase}});
        }
        for(auto& peak:found) {
            double on=0,cn=0,om=0,cm=0;
            for(auto k=peak.lo;k<=peak.hi;++k) {
                const auto i=used[k];const auto w=weighted(i);peak.chi+=w*w;
                const auto o=std::max(0.0,m[i]-b[i]),q=std::max(0.0,c[i]-b[i]);on+=o;cn+=q;om+=o*x[i];cm+=q*x[i];
            }
            if(cn>0)peak.ratio=on/cn;
            // Without measured intensity above the background there is no observed centroid, so no shift or width.
            if(on>0 && cn>0) {
                const auto oc=om/on,cc=cm/cn;double ov=0,cv=0;
                for(auto k=peak.lo;k<=peak.hi;++k){const auto i=used[k];
                    ov+=std::max(0.0,m[i]-b[i])*(x[i]-oc)*(x[i]-oc);cv+=std::max(0.0,c[i]-b[i])*(x[i]-cc)*(x[i]-cc);}
                peak.shift=oc-cc;
                if(cv>0)peak.width=std::sqrt((ov/on)/(cv/cn));
            }
        }
        std::sort(found.begin(),found.end(),[](const Peak& l,const Peak& r){return l.chi>r.chi;});
        json::Array worst;
        for(std::size_t k=0;k<found.size() && k<peaks;++k) {
            const auto& f=found[k];
            json::Object peak{{"weighted_square_sum",json_number(f.chi)}};
            if(f.positions.size()==1) {
                peak.emplace_back("position", json_number(f.positions.front()));peak.emplace_back("phase_id", f.phases.front());
            } else {
                json::Array positions,phases;
                for(std::size_t r=0;r<f.positions.size();++r){
                    positions.emplace_back(json_number(f.positions[r]));phases.emplace_back(f.phases[r]);}
                peak.emplace_back("combined", true);peak.emplace_back("positions", positions);peak.emplace_back("phase_ids", phases);
            }
            if(f.ratio)peak.emplace_back("intensity_ratio", json_number(*f.ratio));
            if(f.shift)peak.emplace_back("centroid_shift", json_number(*f.shift));
            if(f.width)peak.emplace_back("width_ratio", json_number(*f.width));
            worst.emplace_back(peak);
        }
        out.emplace_back("worst_peaks", worst);
    }
    return json::write(out);
}

}  // namespace edi
