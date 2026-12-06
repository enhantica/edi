// SPDX-License-Identifier: BSD-3-Clause
// MAUD's "Caglioti PV" instrument broadening (ADR-0129). MAUD writes CIF-like text with `#subordinateObject_` markers;
// an instrument starts at `_diffrn_measurement_device` and holds its broadening loops, its radiation and its angular
// calibration. Each is written as `.edi` text and read by edi's own reader, as the other instrument files are.
#include "edi/maud_instrument.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <crysta/pattern.hpp>

#include "edi/io.hpp"
#include "instrument_text.hpp"

namespace edi {
namespace {

using namespace instrument_text;

// The items and loop values of one instrument, in file order, with the line each came from.
struct Instrument {
    std::map<std::string, std::vector<std::string>> values;
    std::map<std::string, std::size_t> lines;
    std::size_t start = 0;

    void add(const std::string& tag, const std::string& value, std::size_t line) {
        values[tag].push_back(value);
        lines.emplace(tag, line);
    }
};

// A line's CIF tokens: quoted strings kept whole, a `#` outside quotes ending the line.
std::vector<std::string> tokens(const std::string& line) {
    std::vector<std::string> out;
    std::size_t i = 0;
    while (i < line.size()) {
        const char c = line[i];
        if (c == ' ' || c == '\t') {
            ++i;
        } else if (c == '#') {
            break;
        } else if (c == '\'' || c == '"') {
            const auto end = line.find(c, i + 1);
            out.push_back(line.substr(i + 1, (end == std::string::npos ? line.size() : end) - i - 1));
            i = end == std::string::npos ? line.size() : end + 1;
        } else {
            const auto end = line.find_first_of(" \t", i);
            out.push_back(line.substr(i, (end == std::string::npos ? line.size() : end) - i));
            i = end == std::string::npos ? line.size() : end;
        }
    }
    return out;
}

std::vector<Instrument> instruments(const Source& file) {
    std::vector<Instrument> out;
    bool inside = false;
    std::vector<std::string> loop_tags;
    std::size_t loop_column = 0;
    bool in_loop = false, loop_values = false;
    std::string pending;  // an item tag whose value is on the next line
    for (std::size_t i = 0; i < file.lines.size(); ++i) {
        const std::string& line = file.lines[i];
        if (line.rfind("#end_subordinateObject_Diffraction Instrument", 0) == 0 || line.rfind("data_", 0) == 0) {
            inside = false;
            in_loop = false;
            continue;
        }
        for (const std::string& token : tokens(line)) {
            if (token == "loop_") {
                in_loop = true;
                loop_values = false;
                loop_tags.clear();
                loop_column = 0;
                pending.clear();
                continue;
            }
            if (token.front() == '_' && !(in_loop && loop_values && token.size() > 1 && std::isdigit(token[1]))) {
                if (in_loop && !loop_values) {
                    loop_tags.push_back(token);
                    continue;
                }
                in_loop = false;
                if (token == "_diffrn_measurement_device") {
                    out.push_back({});
                    out.back().start = i;
                    inside = true;
                }
                pending = token;
                continue;
            }
            if (in_loop) {
                loop_values = true;
                if (inside && !loop_tags.empty()) out.back().add(loop_tags[loop_column % loop_tags.size()], token, i);
                ++loop_column;
                continue;
            }
            if (!pending.empty()) {
                if (inside) out.back().add(pending, token, i);
                pending.clear();
            }
        }
    }
    return out;
}

// A MAUD number: a standard uncertainty in brackets is dropped.
double value_of(const Source& file, const std::string& text, std::size_t line) {
    const auto value = parse_number(text.substr(0, text.find('(')));
    if (!value) file.fail("'" + text + "' is not a number", line);
    return *value;
}

// MAUD's asymmetry: after the peaks are summed, each point becomes a weighted mean of itself and the points that
// follow it, weight exp(-a |Δ2θ|^p), stopping where a weight falls below 0.001 or the truncation angle is passed
// (InstrumentBroadeningPVCaglioti.computeAsymmetry and getInstrumentalAsymmetry, ported line by line). a is the
// coefficient polynomial in 2θ, times tan θ unless the file says otherwise, floored at 1 (MAUD's default preference);
// p is 1 plus the exponent polynomial. A positive truncation draws the tail toward low angle at every angle.
struct MaudAsymmetry {
    Row value, exponent;
    double truncation = 0.;
    bool tan_dep = true, reciprocal = false;

    bool on() const {
        return truncation != 0. && std::any_of(value.begin(), value.end(), [](double v) { return v != 0.; });
    }
    double a(double x) const {
        double out = 0.;
        for (std::size_t i = 0; i < value.size(); ++i) out += value[i] * std::pow(x, double(i));
        if (tan_dep) out *= std::tan(x * M_PI / 360.);
        if (reciprocal && out != 0.) out = 1. / out;
        if ((out < 1. || std::isnan(out)) && out != 0.) out = 1.;
        return out;
    }
    double p(double x) const {
        double out = 1.;
        for (std::size_t i = 0; i < exponent.size(); ++i) out += exponent[i] * std::pow(x, double(i));
        return out;
    }
    // `f` on the increasing grid `x`; `increasing` is the measured data's own direction.
    Row apply(const Row& x, const Row& f, bool increasing) const {
        const long direction = (increasing ? 1 : -1) * (truncation > 0. ? 1 : -1);
        const double cut = std::abs(truncation);
        const long n = long(x.size());
        Row out = f;
        for (long j = 0; j < n; ++j) {
            const double weight_of = a(x[j]), power = p(x[j]);
            if (weight_of == 0.) continue;
            double sum = f[j], norm = 1.;
            long ij = j + direction;
            if (ij >= 0 && ij < n) {
                double difference = std::abs(x[ij] - x[j]), weight = 1.;
                for (; weight > 0.001 && difference < cut && ij >= 0 && ij < n; ij += direction) {
                    difference = std::abs(x[ij] - x[j]);
                    weight = std::exp(-std::pow(difference, power) * weight_of);
                    sum += f[ij] * weight;
                    norm += weight;
                }
            }
            out[j] = sum / norm;
        }
        return out;
    }
};

// The FCJ S/L and D/L that best draw MAUD's asymmetry (edi ADR-0129 item 9): ten lines at the middles of ten equal parts of the
// data's 2θ range, each with the file's own width and mixing, tailed by MAUD's routine on the data's own step (MAUD's
// discrete tail depends on it) over the truncation and twenty widths either side. S/L and D/L are fitted to the lines
// below 90° at once (a simplex from four starts, both kept in [0, 0.5]). The residual is the root mean square of each
// line's relative L2 difference over all lines, and separately above 90°, where MAUD's tail stays on the low-angle
// side and FCJ's turns to the high-angle side.
struct FcjConversion {
    double s_l = 0., d_l = 0., residual = 0.;
    std::optional<double> high_residual;
};

// The neighbour sums the conversion can afford on the import path: MAUD's tail visits, for each point, the points
// within its truncation.
constexpr double kMaxConversionWork = 2e8;

FcjConversion convert_to_fcj(const MaudAsymmetry& asymmetry, const std::function<std::pair<double, double>(double)>& width,
                             double low, double high, double step, bool increasing) {
    struct Peak {
        double centre, h, eta;
        Row x, tailed;
        double norm;
    };
    if (!(std::isfinite(low) && std::isfinite(high) && low > 0. && high > low && high < 180.)) {
        throw std::invalid_argument("MAUD's asymmetry cannot be converted over 2θ " + number(low) + "–" + number(high) + "°");
    }
    if (!(std::isfinite(step) && step > 0.)) {
        throw std::invalid_argument("MAUD's asymmetry cannot be converted at a 2θ step of " + number(step) + "°");
    }
    const double cut = std::abs(asymmetry.truncation);
    std::vector<std::array<double, 3>> lines;
    double work = 0.;
    for (int k = 0; k < 10; ++k) {
        const double centre = low + (k + 0.5) * (high - low) / 10.;
        const auto [h, eta] = width(centre);
        if (!(h > 0.) || !std::isfinite(h) || !std::isfinite(eta)) continue;
        const double reach = cut + 20. * h;
        lines.push_back({centre, h, reach});
        const double points = std::floor(2. * reach / step) + 1.;
        work += points * std::min(points, cut / step + 1.);
    }
    if (lines.empty()) {
        throw std::invalid_argument("MAUD's asymmetry cannot be converted: the Caglioti width is not positive at any of "
                                    "the ten lines over 2θ " + number(low) + "–" + number(high) + "°");
    }
    if (work > kMaxConversionWork) {
        throw std::invalid_argument("MAUD's asymmetry cannot be converted at a 2θ step of " + number(step) +
                                    "° with a truncation of " + number(asymmetry.truncation) + "°: it would need more than " +
                                    number(kMaxConversionWork) + " neighbour sums");
    }
    std::vector<Peak> peaks;
    for (const auto& [centre, h, reach] : lines) {
        Peak peak{centre, h, width(centre).second, {}, {}, 0.};
        const auto count = static_cast<long>(std::floor(2. * reach / step));
        for (long i = 0; i <= count; ++i) peak.x.push_back(centre - reach + double(i) * step);
        peak.tailed =
            asymmetry.apply(peak.x, crysta::cwl_pseudo_voigt_fcj_peak(peak.x, centre, h, peak.eta, 0., 0.), increasing);
        for (double v : peak.tailed) peak.norm += v * v;
        if (peak.norm > 0.) peaks.push_back(std::move(peak));
    }
    if (peaks.empty()) {
        throw std::invalid_argument("MAUD's asymmetry cannot be converted: no line over 2θ " + number(low) + "–" +
                                    number(high) + "° has an intensity");
    }
    const auto misfit = [&](const Peak& peak, double s, double d) {
        const Row fcj = crysta::cwl_pseudo_voigt_fcj_peak(peak.x, peak.centre, peak.h, peak.eta, s, d);
        double sum = 0.;
        for (std::size_t i = 0; i < fcj.size(); ++i) sum += (fcj[i] - peak.tailed[i]) * (fcj[i] - peak.tailed[i]);
        return sum / peak.norm;
    };
    const auto clamp = [](double v) { return std::clamp(v, 0., 0.5); };
    // Above 90° FCJ's tail turns to the high-angle side while MAUD's stays low, so no S/L, D/L draws those peaks:
    // the fit takes the peaks below 90° and a range without one has nothing to fit; the residual above 90° is reported.
    if (std::none_of(peaks.begin(), peaks.end(), [](const Peak& p) { return p.centre < 90.; })) {
        throw std::invalid_argument("the asymmetry cannot be converted: the range has no peak below 90°, where FCJ can "
                                    "draw MAUD's profile");
    }
    const auto cost = [&](std::array<double, 2> v) {
        double sum = 0.;
        for (const Peak& peak : peaks) {
            if (peak.centre < 90.) sum += misfit(peak, clamp(v[0]), clamp(v[1]));
        }
        return sum;
    };
    std::array<double, 2> best{0., 0.};
    double best_cost = cost(best);
    for (const auto& start : {std::array{0.005, 0.03}, std::array{0.03, 0.005}, std::array{0.02, 0.02}, std::array{0.05, 0.01}}) {
        std::array<std::array<double, 2>, 3> simplex{start, start, start};
        simplex[1][0] += 0.01;
        simplex[2][1] += 0.01;
        std::array<double, 3> value{};
        for (int i = 0; i < 3; ++i) value[i] = cost(simplex[i]);
        for (int iteration = 0; iteration < 300; ++iteration) {
            std::array<int, 3> order{0, 1, 2};
            std::sort(order.begin(), order.end(), [&](int a, int b) { return value[a] < value[b]; });
            const int lo = order[0], mid = order[1], hi = order[2];
            if (std::abs(simplex[hi][0] - simplex[lo][0]) + std::abs(simplex[hi][1] - simplex[lo][1]) < 1e-7) break;
            const std::array<double, 2> centroid{(simplex[lo][0] + simplex[mid][0]) / 2, (simplex[lo][1] + simplex[mid][1]) / 2};
            const auto along = [&](double t) {
                return std::array<double, 2>{centroid[0] + t * (simplex[hi][0] - centroid[0]),
                                             centroid[1] + t * (simplex[hi][1] - centroid[1])};
            };
            const auto reflected = along(-1.);
            const double reflected_value = cost(reflected);
            if (reflected_value < value[lo]) {
                const auto expanded = along(-2.);
                const double expanded_value = cost(expanded);
                simplex[hi] = expanded_value < reflected_value ? expanded : reflected;
                value[hi] = std::min(expanded_value, reflected_value);
            } else if (reflected_value < value[mid]) {
                simplex[hi] = reflected;
                value[hi] = reflected_value;
            } else {
                const auto contracted = along(0.5);
                const double contracted_value = cost(contracted);
                if (contracted_value < value[hi]) {
                    simplex[hi] = contracted;
                    value[hi] = contracted_value;
                } else {
                    for (const int i : {mid, hi}) {
                        simplex[i] = {(simplex[i][0] + simplex[lo][0]) / 2, (simplex[i][1] + simplex[lo][1]) / 2};
                        value[i] = cost(simplex[i]);
                    }
                }
            }
        }
        for (int i = 0; i < 3; ++i) {
            if (value[i] < best_cost) {
                best_cost = value[i];
                best = {clamp(simplex[i][0]), clamp(simplex[i][1])};
            }
        }
    }
    FcjConversion out;
    // Starting values, to be refined on a standard. They are written as fitted, so the residual is theirs.
    out.s_l = best[0];
    out.d_l = best[1];
    double all = 0., above = 0.;
    int high_count = 0;
    for (const Peak& peak : peaks) {
        const double m = misfit(peak, out.s_l, out.d_l);
        all += m;
        if (peak.centre > 90.) {
            above += m;
            ++high_count;
        }
    }
    out.residual = std::sqrt(all / double(peaks.size()));
    if (high_count > 0) out.high_residual = std::sqrt(above / high_count);
    return out;
}

std::string fixed(double value, int digits) {
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%.*f", digits, value);
    return buffer;
}

// The 2θ range and step of the data the instrument was used with: the processing range the file sets before the
// instrument, else the first measured pattern after it; without either, 10° to 150° in steps of 0.02°.
struct Span {
    double low = 10., high = 150., step = 0.02;
    bool increasing = true;
    bool from_file = false;
};

// The lines of the data set an instrument belongs to (edi ADR-0129 item 9): the innermost MAUD object enclosing it
// (`#subordinateObject_<name>` … `#end_subordinateObject_<name>`) other than its own instrument object, within its data
// block; an instrument with no enclosing object owns its data block. Inside that, the objects holding another
// instrument are another data set's and are skipped. An owner whose end marker is missing is refused rather than
// guessed at, and so is a range or scan in a data set two instruments share, as nothing says whose it is.
struct Scope {
    std::size_t from = 0, to = 0;
    std::size_t sharing = 0;  // the other instruments in the same data set, outside any object of their own
    std::vector<std::pair<std::size_t, std::size_t>> foreign;  // [begin, end] of another instrument's objects
    bool skips(std::size_t line) const {
        return std::any_of(foreign.begin(), foreign.end(),
                           [&](const auto& object) { return line >= object.first && line <= object.second; });
    }
};

Scope owner_scope(const Source& file, std::size_t start) {
    constexpr std::string_view begin = "#subordinateObject_", end = "#end_subordinateObject_";
    Scope scope;
    scope.to = file.lines.size();
    for (std::size_t i = 0; i < file.lines.size(); ++i) {
        if (file.lines[i].rfind("data_", 0) != 0) continue;
        if (i <= start) scope.from = i;
        else if (scope.to == file.lines.size()) scope.to = i;
    }
    struct Object {
        std::string name;
        std::size_t first, last;
        bool closed;
    };
    std::vector<Object> objects, open;
    std::vector<std::size_t> devices;  // the lines naming an instrument
    for (std::size_t i = scope.from; i < scope.to; ++i) {
        const std::string& line = file.lines[i];
        if (line.rfind(begin, 0) == 0) {
            open.push_back({line.substr(begin.size()), i, i, false});
        } else if (line.rfind(end, 0) == 0 && !open.empty() && open.back().name == line.substr(end.size())) {
            open.back().last = i;
            open.back().closed = true;
            objects.push_back(open.back());
            open.pop_back();
        } else {
            // The same token the bank enumeration counts (instruments()), wherever it sits on the line.
            // Each token is an instrument, as the bank enumeration counts them (instruments()), two on a line included.
            for (const auto& field : tokens(line)) {
                if (field == "_diffrn_measurement_device") devices.push_back(i);
            }
        }
    }
    for (Object& object : open) {
        object.last = scope.to - 1;
        objects.push_back(object);
    }
    const auto holds = [](const Object& object, std::size_t line) { return line > object.first && line < object.last + 1; };
    const Object* owner = nullptr;
    for (const Object& object : objects) {
        if (!holds(object, start) || object.name.rfind("Diffraction Instrument", 0) == 0) continue;
        if (owner == nullptr || object.first > owner->first) owner = &object;
    }
    if (owner != nullptr) {
        if (!owner->closed)
            file.fail("the data set '" + owner->name + "' holding this instrument has no #end_subordinateObject_" +
                          owner->name,
                      owner->first);
        scope.from = owner->first;
        scope.to = owner->last;
    }
    for (const Object& object : objects) {
        if (holds(object, start) || object.last < scope.from || object.first > scope.to) continue;
        if (std::any_of(devices.begin(), devices.end(), [&](std::size_t line) { return holds(object, line); }))
            scope.foreign.emplace_back(object.first, object.last);
    }
    // Another instrument shares the data set unless a data-set object of its own holds it: its instrument object
    // alone does not say which scan is whose.
    bool own_token = false;  // the selected instrument's own token on its line; any other there shares
    for (std::size_t line : devices) {
        if (line == start && !own_token) {
            own_token = true;
            continue;
        }
        if (line < scope.from || line > scope.to) continue;
        const bool own_set = std::any_of(objects.begin(), objects.end(), [&](const Object& object) {
            return holds(object, line) && !holds(object, start) && object.name.rfind("Diffraction Instrument", 0) != 0 &&
                   object.first >= scope.from && object.last <= scope.to;
        });
        if (line == start || !own_set) ++scope.sharing;
    }
    return scope;
}

Span data_span(const Source& file, std::size_t start) {
    Span out;
    std::optional<double> low, high;
    // Only the instrument's own data set: another's range or scan is not this instrument's grid.
    const Scope scope = owner_scope(file, start);
    const std::size_t scope_from = scope.from, scope_to = scope.to;
    // The data set's range precedes its instrument in a MAUD analysis; an instrument file of its own lists it after.
    const auto read_range = [&](std::size_t from, std::size_t to, bool nearest_last) {
        for (std::size_t i = from; i < to && i < file.lines.size(); ++i) {
            if (scope.skips(i)) continue;
            const auto fields = tokens(file.lines[i]);
            if (fields.size() < 2) continue;
            const auto value = parse_number(fields[1]);
            if (fields[0] == "_pd_proc_2theta_range_min" && (nearest_last || !low)) low = value;
            if (fields[0] == "_pd_proc_2theta_range_max" && (nearest_last || !high)) high = value;
        }
    };
    read_range(scope_from, start, true);
    if (!low && !high) read_range(start, scope_to, false);
    // The data set's first measured loop, its positions read from their own column. A loop's values may
    // wrap lines and share them with comments; the loop ends at the next tag, loop or block.
    const auto lower = [](std::string text) {
        for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return text;
    };
    const auto ends_loop = [&](const std::string& token) {
        const auto word = lower(token);
        return token.front() == '_' || word == "loop_" || word.rfind("data_", 0) == 0 || word.rfind("save_", 0) == 0;
    };
    // The data set's scan wherever it lies in the data set, before the instrument or after it.
    for (std::size_t i = scope_from; i < scope_to; ++i) {
        if (scope.skips(i)) continue;
        const auto head = tokens(file.lines[i]);
        if (head.empty() || lower(head[0]) != "loop_") continue;
        std::vector<std::string> tags(head.begin() + 1, head.end());
        std::size_t k = i + 1;
        // An object marker ends the loop: MAUD writes it as a comment, but the next lines are another object's.
        const auto marker = [&](std::size_t line) {
            return scope.skips(line) || file.lines[line].rfind("#subordinateObject_", 0) == 0 ||
                   file.lines[line].rfind("#end_subordinateObject_", 0) == 0;
        };
        for (; k < scope_to && !marker(k); ++k) {
            const auto fields = tokens(file.lines[k]);
            if (fields.empty()) continue;
            if (fields[0].front() != '_') break;
            for (const auto& tag : fields) tags.push_back(lower(tag));
        }
        const auto found = std::find(tags.begin(), tags.end(), "_pd_meas_position");
        if (found == tags.end()) continue;
        const std::size_t column = static_cast<std::size_t>(found - tags.begin());
        std::vector<std::pair<std::string, std::size_t>> values;
        for (; k < scope_to && !marker(k); ++k) {
            const auto fields = tokens(file.lines[k]);
            if (!fields.empty() && ends_loop(fields[0])) break;
            for (const auto& field : fields) values.emplace_back(field, k);
        }
        if (values.size() % tags.size() != 0)
            file.fail("the measured loop's values do not fill its " + std::to_string(tags.size()) + " columns", i);
        Row positions;
        for (std::size_t v = column; v < values.size(); v += tags.size()) {
            const auto value = parse_number(values[v].first);
            if (!value || !std::isfinite(*value))
                file.fail("'" + values[v].first + "' is not a measured 2θ position", values[v].second);
            positions.push_back(*value);
        }
        if (positions.size() < 2) file.fail("the measured loop needs two positions to give its 2θ step", i);
        // The step as the file means it: the difference of two printed positions carries rounding noise. Every
        // step must agree with it, within that noise, in one direction.
        const double first = positions[1] - positions[0];
        const double step = std::abs(first);
        if (step == 0.) file.fail("the first two measured 2θ positions are equal", values[column].second);
        for (std::size_t n = 1; n < positions.size(); ++n) {
            const double d = positions[n] - positions[n - 1];
            if ((d > 0.) != (first > 0.) || std::abs(std::abs(d) - step) > 0.01 * step + 1e-9)
                file.fail("the measured 2θ positions are not evenly spaced: " + fixed(positions[n - 1], 6) + "° to " +
                              fixed(positions[n], 6) + "° after a step of " + fixed(step, 6) + "°",
                          values[column + n * tags.size()].second);
        }
        const double rounded = std::round(step * 1e6) / 1e6;
        out.step = rounded > 0. ? rounded : step;
        out.increasing = first > 0.;
        out.low = std::min(positions.front(), positions.back());
        out.high = std::max(positions.front(), positions.back());
        out.from_file = true;
        break;
    }
    if (scope.sharing > 0 && (low || high || out.from_file)) {
        file.fail("this instrument shares its data set with " + std::to_string(scope.sharing) +
                      " other instrument(s), so which range or scan is its own is not stated",
                  start);
    }
    if (low && high && *low > 0. && *high > *low) {
        out.low = *low;
        out.high = *high;
    }
    return out;
}

std::string listed(const Row& row) {
    std::string out;
    for (const double value : row) out += (out.empty() ? "" : ", ") + number(value);
    return out;
}

Bank maud_bank(const Source& file, const Instrument& instrument) {
    // Two instruments named on one line share their data set and every item after it: nothing says whose they are.
    const auto named = tokens(file.lines[instrument.start]);
    if (std::count(named.begin(), named.end(), std::string("_diffrn_measurement_device")) > 1) {
        file.fail("this instrument shares its data set with another instrument named on its line, so which items, "
                  "range or scan are its own is not stated",
                  instrument.start);
    }
    const auto all = [&](const std::string& tag) {
        const auto found = instrument.values.find(tag);
        return found == instrument.values.end() ? std::vector<std::string>{} : found->second;
    };
    const auto line_of = [&](const std::string& tag) {
        const auto found = instrument.lines.find(tag);
        return found == instrument.lines.end() ? instrument.start : found->second;
    };
    const auto numbers = [&](const std::string& tag) {
        Row out;
        for (const auto& text : all(tag)) out.push_back(value_of(file, text, line_of(tag)));
        return out;
    };
    // Coefficients past `keep` must be zero.
    const auto beyond = [&](const std::string& tag, const Row& row, std::size_t keep, const std::string& what) {
        for (std::size_t k = keep; k < row.size(); ++k) {
            if (row[k] != 0.) file.fail(what, line_of(tag));
        }
    };
    for (const auto& model : all("_diffrn_inst_broadening")) {
        if (model != "Caglioti PV") {
            file.fail("MAUD instrument broadening '" + model + "' is not read (Caglioti PV is)",
                      line_of("_diffrn_inst_broadening"));
        }
    }
    std::string probe;
    bool tube = false;
    for (const std::string& tag : {"_diffrn_radiation_type", "_pd_instr_geometry", "_diffrn_measurement_method"}) {
        for (const auto& kind : all(tag)) {
            const std::string text = lower(kind);
            if (text.find("tof") != std::string::npos || text.find("time of flight") != std::string::npos) {
                file.fail("a time-of-flight MAUD instrument is not read (Caglioti PV is constant wavelength)",
                          line_of(tag));
            }
            if (tag != "_diffrn_radiation_type") continue;
            if (text.find("neutron") != std::string::npos) probe = "neutron";
            if (text.find("tube") != std::string::npos) tube = true;
            if (text.find("x-ray") != std::string::npos || text.find("xray") != std::string::npos ||
                text.find("synchrotron") != std::string::npos) {
                probe = "xray";
            }
        }
    }
    const Row caglioti = numbers("_riet_par_caglioti_value");
    if (caglioti.empty()) file.fail("the instrument has no Caglioti loop", instrument.start);
    beyond("_riet_par_caglioti_value", caglioti, 3, "a Caglioti term above the second power is not read");
    const Row mixing = numbers("_riet_par_gaussian_value");
    beyond("_riet_par_gaussian_value", mixing, 2, "a mixing polynomial above degree 1 is not read");
    // MAUD's asymmetry is an exponential tail drawn over the pattern's own points after the peaks are summed; it is
    // off when every coefficient or the truncation angle is zero. edi converts it once, here, to FCJ S/L and D/L.
    MaudAsymmetry asymmetry;
    const auto truncation = all("_riet_par_asymmetry_truncation");
    asymmetry.truncation =
        truncation.empty() ? 0.4 : value_of(file, truncation.front(), line_of("_riet_par_asymmetry_truncation"));
    asymmetry.value = numbers("_riet_par_asymmetry_value");
    asymmetry.exponent = numbers("_riet_par_asymmetry_exp");
    const auto flag = [&](const std::string& tag, bool fallback) {
        const auto found = all(tag);
        if (found.empty() || found.front() == "?") return fallback;
        return lower(found.front()) == "true";
    };
    asymmetry.tan_dep = flag("_riet_asymmetry_tan_dep", true);
    asymmetry.reciprocal = flag("_riet_par_asymmetry_reciprocal", false);
    for (const auto& [tag, what] : std::vector<std::pair<std::string, std::string>>{
             {"_riet_par_broadening_omega", "ω broadening"},
             {"_riet_par_broadening_chi", "χ broadening"},
             {"_riet_par_broadening_eta", "η (azimuth) broadening"},
             {"_riet_par_broadening_cos_sin_eta", "cos/sin η broadening"},
             {"_riet_par_broadening_cos_sin_eta_theta", "θ cos/sin η broadening"},
             {"_riet_par_broadening_omega_theta", "sin(θ−ω) broadening"},
             {"_riet_par_broadening_texture", "texture broadening"}}) {
        beyond(tag, numbers(tag), 0, "MAUD's " + what + " is not read");
    }
    const Row offset = numbers("_riet_par_2-theta_offset");
    beyond("_riet_par_2-theta_offset", offset, 1, "a 2θ-dependent MAUD offset is not read");
    const Row wavelengths = numbers("_diffrn_radiation_wavelength");
    const Row weights = numbers("_diffrn_radiation_wavelength_wt");
    if (wavelengths.size() > 2) file.fail("more than two wavelengths are not read", line_of("_diffrn_radiation_wavelength"));
    const auto tan = all("_riet_caglioti_d_dep");
    const bool tan_law = tan.empty() || lower(tan.front()) == "true";

    Bank bank;
    bank.line("_experiment_type.sample_form powder");
    bank.line("_experiment_type.beam_mode 'constant wavelength'");
    if (!probe.empty()) bank.line("_experiment_type.radiation_probe " + probe);
    bank.line("_experiment_type.scattering_type bragg");
    bank.line(std::string("_peak.type ") + (asymmetry.on() ? "cwl-pseudo-voigt-fcj" : "cwl-pseudo-voigt"));
    bank.line(std::string("_peak.gauss_law ") + (tan_law ? "tan" : "two_theta"));
    // FWHM² = W + V t + U t² with t = tan θ or 2θ (MAUD: HWHM = √(c₀ + c₁t + c₂t²)/2).
    const auto term = [&](std::size_t k) { return k < caglioti.size() ? caglioti[k] : 0.; };
    const double eta_0 = mixing.empty() ? 0. : mixing[0], eta_1 = mixing.size() > 1 ? mixing[1] : 0.;
    bank.item("_peak.broad_gauss_u", term(2));
    bank.item("_peak.broad_gauss_v", term(1));
    bank.item("_peak.broad_gauss_w", term(0));
    bank.item("_peak.mixing_eta_0", eta_0);
    bank.item("_peak.mixing_eta_1", eta_1);
    if (asymmetry.on()) {
        const Span span = data_span(file, instrument.start);
        const auto width = [&](double two_theta) {
            const double t = tan_law ? std::tan(two_theta * M_PI / 360.) : two_theta;
            // MAUD keeps the mixing within [0, 1] at every angle.
            return std::pair{std::sqrt(term(0) + term(1) * t + term(2) * t * t),
                             std::clamp(eta_0 + eta_1 * two_theta, 0., 1.)};
        };
        FcjConversion fcj;
        try {
            fcj = convert_to_fcj(asymmetry, width, span.low, span.high, span.step, span.increasing);
        } catch (const std::invalid_argument& error) {
            file.fail(error.what(), line_of("_riet_par_asymmetry_value"));
        }
        const double s_l = fcj.s_l, d_l = fcj.d_l;
        bank.item("_peak.asym_fcj_1", s_l);
        bank.item("_peak.asym_fcj_2", d_l);
        std::string note = "MAUD asymmetry (coefficients " + listed(asymmetry.value);
        if (!asymmetry.exponent.empty()) note += ", exponent " + listed(asymmetry.exponent);
        note += std::string(asymmetry.tan_dep ? ", times tan θ" : "") + (asymmetry.reciprocal ? ", reciprocal" : "") +
                ", truncation " + number(asymmetry.truncation) + "°) converted to FCJ S/L " + fixed(s_l, 4) + ", D/L " +
                fixed(d_l, 4) + " over 2θ " + fixed(span.low, 1) + "–" + fixed(span.high, 1) + "°" +
                " in steps of " + number(span.step) + "°" +
                (span.from_file ? "" : " (no pattern in the file: edi's default)") + "; residual " +
                fixed(100. * fcj.residual, 1) + " %";
        if (fcj.high_residual) {
            note += ", " + fixed(100. * *fcj.high_residual, 1) +
                    " % above 90°, where MAUD's tail stays on the low-angle side and FCJ's turns to the high-angle side";
        }
        bank.note = note + ". Refine S/L and D/L on a standard.";
    }
    // An unpolarised tube with an analyser crystal: MAUD's (1 + Pm cos²2θ)/2 with Pm = cos²2θm is edi's K = 1/2
    // (GeometryDiffractometer.polarization at η = 0).
    if (tube) {
        const Row pre = numbers("_pd_instr_2theta_monochr_pre"), post = numbers("_pd_instr_2theta_monochr_post");
        const double before = pre.empty() ? 0. : pre[0], after = post.empty() ? 0. : post[0];
        if (before != 0. && after != 0.) {
            file.fail("monochromators before and after the sample are not read", line_of("_pd_instr_2theta_monochr_pre"));
        }
        bank.item("_instrument.setup_polarization_coefficient", 0.5);
        bank.item("_instrument.setup_monochromator_twotheta", before != 0. ? before : after);
    }
    if (wavelengths.empty()) {
        bank.line("_instrument.setup_wavelength ?");
    } else {
        bank.item("_instrument.setup_wavelength", wavelengths[0]);
        if (wavelengths.size() == 2) {
            if (probe == "neutron") file.fail("a neutron instrument has one wavelength", line_of("_diffrn_radiation_wavelength"));
            const double w1 = weights.size() > 0 ? weights[0] : 1., w2 = weights.size() > 1 ? weights[1] : 0.;
            if (w1 <= 0. || w2 <= 0.) file.fail("the wavelengths need positive weights", line_of("_diffrn_radiation_wavelength_wt"));
            bank.item("_instrument.setup_wavelength_2", wavelengths[1]);
            bank.item("_instrument.setup_wavelength_2_to_1_ratio", w2 / w1);
        }
    }
    // MAUD corrects the measured axis (2θ + c₀, AngularDisalignment.calibrateX), so a peak lies at 2θ_B − c₀; edi's
    // zero moves it to 2θ_B + zero (crysta, FullProf).
    if (offset.empty()) {
        bank.line("_instrument.calib_twotheta_offset 0");
    } else {
        bank.item("_instrument.calib_twotheta_offset", -offset[0]);
    }
    return bank;
}

}  // namespace

// A MAUD instrument names `_riet_par_caglioti_value` as an item: not inside a comment, a quoted value or a semicolon
// text field. MAUD's database writes old Mac line ends, so both break a line.
bool is_maud_instrument(const std::string& text) {
    bool in_text = false;
    std::size_t from = 0;
    while (from <= text.size()) {
        std::size_t end = text.find_first_of("\r\n", from);
        if (end == std::string::npos) end = text.size();
        const std::string line = text.substr(from, end - from);
        from = end + 1;
        if (!line.empty() && line.front() == ';') {
            in_text = !in_text;
            continue;
        }
        if (in_text) continue;
        for (std::size_t i = 0; i < line.size();) {
            const char c = line[i];
            if (c == ' ' || c == '\t') {
                ++i;
            } else if (c == '#') {
                break;
            } else if (c == '\'' || c == '"') {
                const auto close = line.find(c, i + 1);
                i = close == std::string::npos ? line.size() : close + 1;
            } else {
                const auto stop = std::min(line.find_first_of(" \t", i), line.size());
                if (line.compare(i, stop - i, "_riet_par_caglioti_value") == 0) return true;
                i = stop;
            }
        }
    }
    return false;
}

InstrumentFile read_maud(const std::string& path) {
    Source file(path);
    // MAUD's instrument database writes old Mac line ends.
    std::vector<std::string> lines;
    for (const auto& line : file.lines) {
        std::size_t from = 0;
        for (std::size_t at; (at = line.find('\r', from)) != std::string::npos; from = at + 1) {
            lines.push_back(line.substr(from, at - from));
        }
        lines.push_back(line.substr(from));
    }
    file.lines = std::move(lines);
    std::vector<Instrument> found = instruments(file);
    if (found.empty()) file.fail("no MAUD instrument (_diffrn_measurement_device) in the file", 0);
    std::vector<Bank> banks;
    for (std::size_t k = 0; k < found.size(); ++k) {
        Bank bank;
        // One instrument's data set that does not convert leaves the others of the file usable.
        try {
            bank = maud_bank(file, found[k]);
        } catch (const IoError& error) {
            if (found.size() == 1) throw;
            bank.refusal = error.what();
        }
        bank.name = found.size() > 1 ? std::to_string(k + 1) : std::string();
        banks.push_back(std::move(bank));
    }
    return instrument_file(path, "maud", banks);
}

}  // namespace edi
