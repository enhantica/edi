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
#include <set>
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
    std::map<std::string, std::vector<CifToken>> values;  // each value as the lexer read it, its quote bit kept
    std::map<std::string, std::size_t> lines;
    std::set<std::string> scalars;                  // each name given as an item, not a loop column
    std::set<std::string> declared;                 // each name declared in the instrument's scope
    std::map<std::string, std::size_t> redeclared;  // a name declared again, with the line of its second declaration
    std::size_t start = 0;
    bool marked = false;  // the instrument writes its subordinate objects between MAUD's object markers
    std::string error;  // a loop of the instrument whose last row is short, refused when the bank is chosen
    std::size_t error_line = 0;

    void add(const std::string& tag, const CifToken& value, std::size_t line) {
        values[tag].push_back(value);
        lines.emplace(tag, line);
    }
};

// Whether a line is an object marker or starts a data block, as MAUD writes them; never a line inside a text field.
// MAUD's tokenizer lowercases a marker's keyword (CIFtoken), so the prefix matches without regard to case.
// It skips the line's leading white space first, as MAUD's tokenizer does (CIFtoken).
bool line_starts(const Source& file, std::size_t i, std::string_view prefix) {
    if (file.in_text[i]) return false;
    const std::string& line = file.lines[i];
    const std::size_t from = line.find_first_not_of(" \t");
    if (from == std::string::npos || line.size() - from < prefix.size()) return false;
    return lower(line.substr(from, prefix.size())) == lower(std::string(prefix));
}

// The object name after a marker's prefix (`line_starts` holds), its trailing white space dropped.
std::string marker_rest(const Source& file, std::size_t i, std::string_view prefix) {
    const std::string& line = file.lines[i];
    std::string name = line.substr(line.find_first_not_of(" \t") + prefix.size());
    while (!name.empty() && std::isspace(static_cast<unsigned char>(name.back()))) name.pop_back();
    return name;
}

// The unquoted token `word` (a tag or keyword: a quoted value is never one).
// CIF names and reserved words are case-insensitive, so `_RIET_PAR_CAGLIOTI_VALUE` and `LOOP_` count.
bool is_word(const CifToken& token, std::string_view word) { return !token.quoted && lower(token.text) == word; }

// A `data_` token opens a block wherever it stands on its line.
bool opens_block(const CifToken& token) { return !token.quoted && lower(token.text).starts_with("data_"); }
bool opens_block(const Source& file, std::size_t line) {
    return std::any_of(file.line_tokens[line].begin(), file.line_tokens[line].end(),
                       [](const CifToken& token) { return opens_block(token); });
}

std::vector<Instrument> instruments(const Source& file) {
    std::vector<Instrument> out;
    bool inside = false;
    std::vector<std::string> loop_tags;
    std::size_t loop_column = 0;
    bool in_loop = false, loop_values = false;
    std::string pending;  // an item tag whose value is on the next line
    std::size_t loop_line = 0;
    // A loop's values fill whole rows: a short last row gives no value to the columns it lacks.
    // Each record of the instrument is whole, or the instrument is refused when chosen: never a value dropped.
    const auto record_error = [&](const std::string& what, std::size_t line) {
        if (inside && out.back().error.empty()) {
            out.back().error = what;
            out.back().error_line = line;
        }
    };
    const auto close_loop = [&]() {
        if (in_loop && loop_tags.empty() && loop_column > 0) {
            record_error("a loop has values and no column names", loop_line);
        } else if (in_loop && loop_tags.empty()) {
            record_error("a loop names no columns", loop_line);
        } else if (in_loop && !loop_tags.empty() && loop_column == 0) {
            record_error("the loop of " + loop_tags.front() + " has no values", loop_line);
        } else if (in_loop && !loop_tags.empty() && loop_column % loop_tags.size() != 0) {
            record_error("the loop of " + loop_tags.front() + " has " + std::to_string(loop_column) +
                             " values, which do not fill its " + std::to_string(loop_tags.size()) + " columns",
                         loop_line);
        }
        in_loop = false;
    };
    std::size_t pending_line = 0;
    // An item tag followed by another tag, a loop or a block has no value.
    const auto close_item = [&]() {
        if (!pending.empty()) record_error(pending + " has no value", pending_line);
        pending.clear();
    };
    // A name is declared once in an instrument, as an item or as one loop column: a second declaration (a column
    // named twice, two loops of one name, an item and a loop of one name) is the source's error once the
    // instrument reads that name. A column's rows are many values under one declaration, and the measured scans a
    // data set may repeat are not the instrument's to read.
    const auto declare = [&](const std::string& tag, std::size_t line) {
        if (inside && !out.back().declared.insert(tag).second) out.back().redeclared.emplace(tag, line);
    };
    // MAUD declares the 2θ offset on the Instrument and on its AngularDisalignment, and each angular calibration reads
    // only its own (Instrument.getCorrectedCoordinate, AngularDisalignment.calibrateX): a name both may declare is
    // kept with its owning object, `name@object`, when a subordinate object's markers enclose it.
    struct OpenObject {
        std::string name;
        std::size_t first_instrument;
    };
    std::vector<OpenObject> objects;
    std::size_t instrument_depth = 0;
    const auto owned = [&](const std::string& tag) {
        if (!inside || objects.size() <= instrument_depth) return tag;
        if (tag != "_riet_par_2-theta_offset" && tag != "_inst_ang_calibration_coeff") return tag;
        return tag + "@" + objects.back().name;
    };
    // MAUD brackets each object separately (XRDcat): an object closes before its parent does, under its own name.
    const auto marker_name = [&](std::size_t i, std::string_view prefix) { return lower(marker_rest(file, i, prefix)); };
    // An Instrument opened by its own marker (rooted) must close by its own marker; a flat one ends at its close, or
    // at the close of the data set holding it. A second Instrument close after the first closes nothing.
    bool rooted = false, ended_by_close = false;
    const auto instrument_error = [&](const std::string& what, std::size_t line) {
        if (!out.empty() && out.back().error.empty()) {
            out.back().error = what;
            out.back().error_line = line;
        }
    };
    const auto object_error = [&](const OpenObject& object, const std::string& what, std::size_t line) {
        for (std::size_t k = object.first_instrument; k < out.size(); ++k) {
            if (!out[k].error.empty()) continue;
            out[k].error = what;
            out[k].error_line = line;
        }
    };
    const auto check_open_objects = [&](std::size_t line, std::string_view boundary) {
        if (inside && objects.size() > instrument_depth) {
            record_error("the object '" + objects.back().name + "' is not closed before the instrument ends", line);
        }
        if (inside && rooted) {
            record_error("the Instrument's object is not closed before the " + std::string(boundary) + " ends", line);
        }
        if (!objects.empty()) {
            const auto& outer = objects.front();
            object_error(outer, "the object '" + outer.name + "' is not closed before the " + std::string(boundary) + " ends",
                         line);
        }
    };
    for (std::size_t i = 0; i < file.lines.size(); ++i) {
        if (line_starts(file, i, "#end_subordinateObject_")) {
            close_loop();
            close_item();
            // The Instrument's close ends it, its open marker written or not, once every object of its own is
            // closed. Otherwise the close of the object holding the instrument (the data set an unmarked instrument
            // stands in) ends it, and any other close names the innermost open object.
            const std::string name = marker_name(i, "#end_subordinateObject_");
            const auto out_of_order = [&] {
                const auto& open = objects.back();
                const std::string what = "#end_subordinateObject_" + name + " closes while the object '" + open.name +
                                         "' is open";
                if (inside && objects.size() > instrument_depth) record_error(what, i);
                object_error(open, what, i);
            };
            if (inside && name == "diffraction instrument") {
                if (objects.size() > instrument_depth) {
                    out_of_order();
                    continue;
                }
                if (!objects.empty() && objects.back().name == name) objects.pop_back();
                inside = false;
                ended_by_close = true;
                continue;
            }
            if (!inside && name == "diffraction instrument" && ended_by_close &&
                (objects.empty() || objects.back().name != name)) {
                instrument_error("#end_subordinateObject_Diffraction Instrument closes no open Instrument", i);
                continue;
            }
            if (objects.empty()) {
                record_error("#end_subordinateObject_" + name + " closes no open object", i);
                continue;
            }
            if (objects.back().name != name) {
                out_of_order();
                continue;
            }
            if (inside && objects.size() <= instrument_depth) inside = false;
            objects.pop_back();
            continue;
        }
        if (line_starts(file, i, "#subordinateObject_")) {
            close_loop();
            close_item();
            objects.push_back({marker_name(i, "#subordinateObject_"), out.size()});
            if (inside) out.back().marked = true;
            continue;
        }
        for (const CifToken& cif : file.line_tokens[i]) {
            const std::string token = cif.quoted ? cif.text : lower(cif.text);
            if (opens_block(cif)) {
                close_loop();
                close_item();
                check_open_objects(i, "block");
                inside = false;
                ended_by_close = false;
                objects.clear();
                continue;
            }
            if (is_word(cif, "loop_")) {
                close_loop();
                close_item();
                loop_line = i;
                in_loop = true;
                loop_values = false;
                loop_tags.clear();
                loop_column = 0;
                pending.clear();
                continue;
            }
            if (!cif.quoted && token.front() == '_' &&
                !(in_loop && loop_values && token.size() > 1 && std::isdigit(token[1]))) {
                if (in_loop && !loop_values) {
                    declare(owned(token), i);
                    loop_tags.push_back(owned(token));
                    continue;
                }
                close_loop();
                close_item();
                if (token == "_diffrn_measurement_device") {
                    // An object holds one instrument (XRDcat writes one device per object): a second device inside
                    // the object the open instrument stands in, before it closes, makes both instruments its error.
                    // Flat instruments, in no object, still follow one another.
                    const bool same_object = inside && instrument_depth > 0 && objects.size() >= instrument_depth;
                    if (same_object) {
                        record_error("a second _diffrn_measurement_device is declared before the object '" +
                                         objects[instrument_depth - 1].name + "' holding this instrument closes",
                                     i);
                    }
                    out.push_back({});
                    if (same_object) {
                        out.back().error = "the object '" + objects[instrument_depth - 1].name +
                                           "' already holds an instrument; this is a second _diffrn_measurement_device";
                        out.back().error_line = i;
                    }
                    out.back().start = i;
                    inside = true;
                    instrument_depth = objects.size();
                    rooted = !objects.empty() && objects.back().name == "diffraction instrument";
                    ended_by_close = false;
                }
                declare(owned(token), i);
                pending = owned(token);
                pending_line = i;
                continue;
            }
            if (in_loop) {
                loop_values = true;
                if (inside && !loop_tags.empty()) out.back().add(loop_tags[loop_column % loop_tags.size()], cif, i);
                ++loop_column;
                continue;
            }
            if (!pending.empty()) {
                if (inside) {
                    out.back().add(pending, cif, i);
                    out.back().scalars.insert(pending);
                }
                pending.clear();
            } else {
                // A second value after an item's one, or a value before any name: no name holds it.
                record_error("a value stands without a name", i);
            }
        }
    }
    close_loop();
    close_item();
    const std::size_t last = file.lines.empty() ? 0 : file.lines.size() - 1;
    check_open_objects(last, "file");
    return out;
}

// A MAUD number, decoded as every reader decodes one, its quote bit kept: a quoted `'?'` is no number.
double value_of(const Source& file, const CifToken& token, std::size_t line) {
    const auto value = decode(token);
    if (!value || !value->known()) {
        file.fail((token.quoted ? "'" + token.text + "'" : token.text) + " is not a number", line);
    }
    return value->number;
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
        if (!opens_block(file, i)) continue;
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
        if (line_starts(file, i, begin)) {
            open.push_back({marker_rest(file, i, begin), i, i, false});
        } else if (line_starts(file, i, end) && !open.empty() &&
                   lower(open.back().name) == lower(marker_rest(file, i, end))) {
            open.back().last = i;
            open.back().closed = true;
            objects.push_back(open.back());
            open.pop_back();
        }
    }
    // The instruments as the bank enumeration finds them (a device tag heading a loop column names none).
    for (const Instrument& found : instruments(file)) {
        if (found.start >= scope.from && found.start < scope.to) devices.push_back(found.start);
    }
    for (Object& object : open) {
        object.last = scope.to - 1;
        objects.push_back(object);
    }
    const auto holds = [](const Object& object, std::size_t line) { return line > object.first && line < object.last + 1; };
    const Object* owner = nullptr;
    for (const Object& object : objects) {
        if (!holds(object, start) || lower(object.name).rfind("diffraction instrument", 0) == 0) continue;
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
    // Each end of the data set's range on its own: the nearest before the instrument (a MAUD analysis lists the range
    // there), else the first after it (an instrument file of its own lists it after).
    {
        std::optional<double> low_after, high_after;
        int seen_min = 0, seen_max = 0;
        // The data set's tokens in order, so a bound's value may sit on the next line, as an item's may.
        // The instrument's own line is read too: a bound written after the device name is the data set's.
        std::vector<std::pair<const CifToken*, std::size_t>> stream;
        std::size_t device = 0;
        for (const CifToken& token : file.line_tokens[start]) {
            if (is_word(token, "_diffrn_measurement_device")) {
                device = token.offset;
                break;
            }
        }
        for (std::size_t i = scope_from; i < scope_to && i < file.lines.size(); ++i) {
            if (scope.skips(i)) continue;
            for (const CifToken& token : file.line_tokens[i]) stream.emplace_back(&token, i);
        }
        // The stream framed into its declarations first: an item and its one value, or a loop column and its rows.
        // A bound is a data set's scalar, so one written as a loop column, of any number of rows, is no range.
        struct Declared {
            const CifToken* name;
            std::size_t line;
            bool column = false;
            std::vector<const CifToken*> values;
        };
        std::vector<Declared> declared;
        {
            const auto keyword = [](const CifToken& token) {
                if (token.quoted) return false;
                const std::string word = lower(token.text);
                return word.starts_with('_') || word == "loop_" || word.starts_with("data_") || word.starts_with("save_");
            };
            std::vector<std::size_t> columns;  // the open loop's declarations
            bool loop = false, rows = false;
            std::size_t next = 0;
            for (const auto& [token, line] : stream) {
                if (is_word(*token, "loop_")) {
                    loop = true;
                    rows = false;
                    columns.clear();
                    next = 0;
                    continue;
                }
                if (keyword(*token)) {
                    if (loop && !rows) {
                        columns.push_back(declared.size());
                        declared.push_back({token, line, true, {}});
                        continue;
                    }
                    loop = false;
                    declared.push_back({token, line, false, {}});
                    continue;
                }
                if (loop) {
                    rows = true;
                    if (!columns.empty()) declared[columns[next++ % columns.size()]].values.push_back(token);
                } else if (!declared.empty() && !declared.back().column) {
                    // Every value up to the next name is the item's, so a second one is seen, never dropped.
                    declared.back().values.push_back(token);
                }
            }
        }
        for (const Declared& entry : declared) {
            const bool min = is_word(*entry.name, "_pd_proc_2theta_range_min");
            if (!min && !is_word(*entry.name, "_pd_proc_2theta_range_max")) continue;
            const std::size_t i = entry.line;
            // The data set declares each bound once: of two, neither is its range.
            if (++(min ? seen_min : seen_max) > 1) file.fail(entry.name->text + " is declared twice in the data set", i);
            if (entry.column) file.fail(entry.name->text + " is a loop column: a range bound is one value", i);
            if (entry.values.empty()) file.fail(entry.name->text + " has no value", i);
            if (entry.values.size() > 1) {
                file.fail(entry.name->text + " is one value; the data set gives " + std::to_string(entry.values.size()), i);
            }
            const CifToken* given = entry.values.front();
            const auto value = decode(*given);
            if (!value) file.fail((given->quoted ? "'" + given->text + "'" : given->text) + " is not a number", i);
            if (!value->known()) continue;
            if (i < start || (i == start && entry.name->offset < device)) (min ? low : high) = value->number;
            else if (!(min ? low_after : high_after)) (min ? low_after : high_after) = value->number;
        }
        if (!low) low = low_after;
        if (!high) high = high_after;
    }
    // The data set's first measured loop, its positions read from their own column, wherever the loop lies in the
    // data set. Its header is the tags after `loop_`, its values every token after them, on the same line or the
    // next ones, up to the next tag, loop or block. An object marker ends it: MAUD writes one as a comment, and the
    // lines after it are another object's.
    const auto keyword = [](const CifToken& token) {
        if (token.quoted) return false;
        const std::string word = lower(token.text);
        return word.front() == '_' || word == "loop_" || word.starts_with("data_") || word.starts_with("save_");
    };
    const auto marker = [&](std::size_t line) {
        return scope.skips(line) || line_starts(file, line, "#subordinateObject_") ||
               line_starts(file, line, "#end_subordinateObject_");
    };
    for (std::size_t i = scope_from; i < scope_to; ++i) {
        if (scope.skips(i)) continue;
        const auto& head = file.line_tokens[i];
        const auto opening = std::find_if(head.begin(), head.end(), [&](const CifToken& token) {
            return !token.quoted && lower(token.text) == "loop_";
        });
        if (opening == head.end()) continue;
        // The tokens after `loop_`, each with its line, as far as the data set goes.
        std::vector<std::pair<const CifToken*, std::size_t>> after;
        for (auto it = opening + 1; it != head.end(); ++it) after.emplace_back(&*it, i);
        for (std::size_t k = i + 1; k < scope_to && !marker(k); ++k) {
            for (const CifToken& token : file.line_tokens[k]) after.emplace_back(&token, k);
        }
        std::vector<std::string> tags;
        std::size_t n = 0;
        while (n < after.size() && !after[n].first->quoted && after[n].first->text.starts_with('_')) {
            tags.push_back(lower(after[n++].first->text));
        }
        // A measured loop names each column once: of two position columns neither is the scan.
        for (std::size_t c = 0; c < tags.size(); ++c) {
            if (std::find(tags.begin() + static_cast<std::ptrdiff_t>(c) + 1, tags.end(), tags[c]) != tags.end()) {
                file.fail("the measured loop names " + tags[c] + " twice", after.front().second);
            }
        }
        const auto found = std::find(tags.begin(), tags.end(), "_pd_meas_position");
        if (found == tags.end()) continue;
        const std::size_t column = static_cast<std::size_t>(found - tags.begin());
        std::vector<std::pair<const CifToken*, std::size_t>> values;
        for (; n < after.size() && !keyword(*after[n].first); ++n) values.emplace_back(after[n].first, after[n].second);
        if (values.size() % tags.size() != 0)
            file.fail("the measured loop's values do not fill its " + std::to_string(tags.size()) + " columns", i);
        Row positions;
        for (std::size_t v = column; v < values.size(); v += tags.size()) {
            const auto value = decode(*values[v].first);
            if (!value || !value->known())
                file.fail("'" + values[v].first->text + "' is not a measured 2θ position", values[v].second);
            positions.push_back(value->number);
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
    const auto& named = file.line_tokens[instrument.start];
    if (std::count_if(named.begin(), named.end(), [](const CifToken& token) {
            return is_word(token, "_diffrn_measurement_device");
        }) > 1) {
        file.fail("this instrument shares its data set with another instrument named on its line, so which items, "
                  "range or scan are its own is not stated",
                  instrument.start);
    }
    if (!instrument.error.empty()) file.fail(instrument.error, instrument.error_line);
    const auto tokens = [&](const std::string& tag) {
        if (const auto twice = instrument.redeclared.find(tag); twice != instrument.redeclared.end()) {
            file.fail(tag + " is declared twice", twice->second);
        }
        const auto found = instrument.values.find(tag);
        return found == instrument.values.end() ? std::vector<CifToken>{} : found->second;
    };
    const auto line_of = [&](const std::string& tag) {
        const auto found = instrument.lines.find(tag);
        return found == instrument.lines.end() ? instrument.start : found->second;
    };
    // A property MAUD holds as one value (a flag, a model, an angle): a loop giving it several states two values.
    // It is an item, never a loop column, even one of one row (MAUD writes it as an item).
    const auto single = [&](const std::string& tag) {
        const auto found = tokens(tag);
        if (found.size() > 1) {
            file.fail(tag + " is one value; the file gives " + std::to_string(found.size()), line_of(tag));
        }
        if (!found.empty() && !instrument.scalars.contains(tag)) {
            file.fail(tag + " is one value, written as an item, not a loop column", line_of(tag));
        }
        return found;
    };
    const auto all = [&](const std::string& tag) {
        std::vector<std::string> out;
        for (const CifToken& token : single(tag)) out.push_back(token.text);
        return out;
    };
    const auto numbers = [&](const std::string& tag) {
        Row out;
        for (const CifToken& token : tokens(tag)) out.push_back(value_of(file, token, line_of(tag)));
        return out;
    };
    // Coefficients past `keep` must be zero.
    const auto beyond = [&](const std::string& tag, const Row& row, std::size_t keep, const std::string& what) {
        for (std::size_t k = keep; k < row.size(); ++k) {
            if (row[k] != 0.) file.fail(what, line_of(tag));
        }
    };
    // MAUD's angular calibration corrects the measured axis, and each one reads its own coefficients:
    //  - 'no ang' (AngularCalibration) the Instrument's: 2θ' = 2θ − Σ pᵢ 2θⁱ;
    //  - 'Instrument disalignment' (AngularDisalignment, MAUD's default) its own: 2θ' = 2θ + Σ cⱼ 2θʲ;
    //  - 'Polynomial Angular' (AngularPolCalibration) its own: 2θ' = Σ cⱼ 2θʲ.
    // edi holds a constant shift: a correction 2θ' = 2θ + k puts a peak at 2θ_B − k, edi's zero −k. A coefficient
    // of another calibration object is refused when it is not zero, never applied by another's rule.
    // Without object markers a name is the selected calibration's when that calibration declares it, else the
    // Instrument's (MAUD's default when none is selected).
    const auto selectors = all("_inst_angular_calibration");
    if (selectors.size() > 1) file.fail("the instrument selects two angular calibrations", line_of("_inst_angular_calibration"));
    const std::string selected = selectors.empty() ? std::string("instrument disalignment") : lower(selectors.front());
    const auto declares = [&](const std::string& tag) {
        return (selected == "instrument disalignment" && tag == "_riet_par_2-theta_offset") ||
               (selected == "polynomial angular" && tag == "_inst_ang_calibration_coeff");
    };
    // The calibration's own coefficients and the Instrument's, `?` alone stating none.
    const auto stated = [&](const std::string& key) {
        const auto given = tokens(key);
        const bool unknown = given.size() == 1 && decode(given.front()) && decode(given.front())->kind == Decoded::Kind::unknown;
        return given.empty() || unknown ? Row{} : numbers(key);
    };
    const auto own = [&](const std::string& tag) {
        if (instrument.marked) return stated(tag + "@" + selected);
        return declares(tag) ? stated(tag) : Row{};
    };
    const auto parents = [&](const std::string& tag) {
        if (instrument.marked || !declares(tag)) return stated(tag);
        return Row{};
    };
    const auto key_of = [&](const std::string& tag) {
        if (instrument.marked) return tokens(tag + "@" + selected).empty() ? tag : tag + "@" + selected;
        return tag;
    };
    const auto unread = [&](const std::string& key, const Row& row, const std::string& owner) {
        for (double c : row) {
            if (c != 0.) {
                file.fail(key.substr(0, key.find('@')) + " of " + owner + " is not read by the selected angular calibration '" +
                              (selectors.empty() ? std::string("Instrument disalignment") : selectors.front()) + "'",
                          line_of(key));
            }
        }
    };
    // Every owned coefficient outside the selected calibration is unread.
    for (const auto& [key, values] : instrument.values) {
        const auto at = key.find('@');
        if (at == std::string::npos || key.substr(at + 1) == selected) continue;
        unread(key, stated(key), "'" + key.substr(at + 1) + "'");
    }
    // The Instrument's offset list is declared whatever the calibration (MAUD writes it before its subordinates), and
    // only 'no ang' reads it: under another calibration it is inert, as in MAUD. The Instrument declares no polynomial
    // coefficient, so one outside the polynomial object belongs to nothing and is refused.
    std::optional<double> shift;  // edi's zero; none when nothing states it
    if (selected == "instrument disalignment") {
        const Row c = own("_riet_par_2-theta_offset");
        beyond(key_of("_riet_par_2-theta_offset"), c, 1, "a 2θ-dependent MAUD offset is not read");
        if (!c.empty()) shift = -c[0];
        unread("_inst_ang_calibration_coeff", parents("_inst_ang_calibration_coeff"), "the Instrument");
    } else if (selected == "no ang") {
        const Row p = parents("_riet_par_2-theta_offset");
        beyond("_riet_par_2-theta_offset", p, 1, "a 2θ-dependent MAUD offset is not read");
        if (!p.empty()) shift = p[0];
        unread("_inst_ang_calibration_coeff", parents("_inst_ang_calibration_coeff"), "the Instrument");
    } else if (selected == "polynomial angular") {
        const Row c = own("_inst_ang_calibration_coeff");
        bool constant = c.size() >= 2 && c[1] == 1.;
        for (std::size_t k = 2; k < c.size(); ++k) constant = constant && c[k] == 0.;
        if (!constant) {
            file.fail("MAUD's polynomial angular calibration is read only as 2θ + c₀ (coefficients c₀, 1, 0…)",
                      line_of(key_of("_inst_ang_calibration_coeff")));
        }
        shift = -c[0];
    } else {
        file.fail("MAUD angular calibration '" + selectors.front() +
                      "' is not read ('Instrument disalignment', 'no ang' and 'Polynomial Angular' are)",
                  line_of("_inst_angular_calibration"));
    }
    // An intensity calibration scales each point; edi reads none ('none cal').
    for (const auto& kind : all("_inst_intensity_calibration")) {
        const std::string name = lower(kind);
        if (name != "none cal" && name != "none") {
            file.fail("MAUD intensity calibration '" + kind + "' is not read ('none cal' is)",
                      line_of("_inst_intensity_calibration"));
        }
    }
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
    // MAUD writes its broadening and asymmetry coefficients as vectors, each a loop column
    // (InstrumentBroadeningPVCaglioti): one written as an item is not MAUD's record.
    for (const char* vector : {"_riet_par_caglioti_value", "_riet_par_gaussian_value", "_riet_par_asymmetry_value",
                               "_riet_par_asymmetry_exp"}) {
        if (instrument.scalars.contains(vector)) {
            file.fail(std::string(vector) + " is a coefficient vector, written as a loop column, not an item",
                      line_of(vector));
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
    const auto truncation = single("_riet_par_asymmetry_truncation");
    asymmetry.truncation =
        truncation.empty() ? 0.4 : value_of(file, truncation.front(), line_of("_riet_par_asymmetry_truncation"));
    asymmetry.value = numbers("_riet_par_asymmetry_value");
    asymmetry.exponent = numbers("_riet_par_asymmetry_exp");
    // A MAUD flag is `true` or `false` (any case); `?` or `.` leaves MAUD's default, and anything else is refused.
    const auto flag = [&](const std::string& tag, bool fallback) {
        const auto found = single(tag);
        if (found.empty() || (!found.front().quoted && (found.front().text == "?" || found.front().text == "."))) {
            return fallback;
        }
        const std::string text = lower(found.front().text);
        if (text != "true" && text != "false") file.fail(tag + " '" + found.front().text + "' is not true or false", line_of(tag));
        return text == "true";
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
    const Row wavelengths = numbers("_diffrn_radiation_wavelength");
    const Row weights = numbers("_diffrn_radiation_wavelength_wt");
    if (wavelengths.size() > 2) file.fail("more than two wavelengths are not read", line_of("_diffrn_radiation_wavelength"));
    const bool tan_law = flag("_riet_caglioti_d_dep", true);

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
    // A term the file's loop does not reach is MAUD's zero: held, never counted as given.
    bank.item("_peak.broad_gauss_u", term(2), caglioti.size() > 2);
    bank.item("_peak.broad_gauss_v", term(1), caglioti.size() > 1);
    bank.item("_peak.broad_gauss_w", term(0));
    bank.item("_peak.mixing_eta_0", eta_0, !mixing.empty());
    bank.item("_peak.mixing_eta_1", eta_1, mixing.size() > 1);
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
        single("_pd_instr_2theta_monochr_pre");
        single("_pd_instr_2theta_monochr_post");
        single("_diffrn_radiation_polarisn_ratio");
        const Row pre = numbers("_pd_instr_2theta_monochr_pre"), post = numbers("_pd_instr_2theta_monochr_post");
        const double before = pre.empty() ? 0. : pre[0], after = post.empty() ? 0. : post[0];
        if (before != 0. && after != 0.) {
            file.fail("monochromators before and after the sample are not read", line_of("_pd_instr_2theta_monochr_pre"));
        }
        // MAUD's tube is unpolarised unless its polarisation ratio says otherwise (GeometryDiffractometer, ratio 0 by
        // default); a stated ratio is a correction edi does not read, so it is refused, never replaced.
        const Row ratio = numbers("_diffrn_radiation_polarisn_ratio");
        if (!ratio.empty() && ratio[0] != 0.) {
            file.fail("a polarised MAUD tube (_diffrn_radiation_polarisn_ratio " + number(ratio[0]) + ") is not read",
                      line_of("_diffrn_radiation_polarisn_ratio"));
        }
        bank.item("_instrument.setup_polarization_coefficient", 0.5);
        // An angle the file does not give stays the experiment's own; a stated one, zero included, is taken.
        if (!pre.empty() || !post.empty()) {
            bank.item("_instrument.setup_monochromator_twotheta", before != 0. ? before : after);
        }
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
    // The selected angular calibration's shift (above); `?`, or no coefficient, states none. edi's zero moves a peak
    // to 2θ_B + zero (crysta, FullProf).
    if (!shift) {
        bank.line("_instrument.calib_twotheta_offset 0");
    } else {
        bank.item("_instrument.calib_twotheta_offset", *shift);
    }
    return bank;
}

}  // namespace

// A MAUD instrument names `_riet_par_caglioti_value` as an item, read with the CIF tokenizer every instrument reader
// uses: not inside a comment, a quoted value or a text field.
bool is_maud_instrument(const std::string& text) {
    const auto tokens = cif_tokens(text, "a MAUD instrument");
    return std::any_of(tokens.begin(), tokens.end(),
                       [](const CifToken& token) { return is_word(token, "_riet_par_caglioti_value"); });
}

namespace {
InstrumentFile maud_file(Source& file);
}  // namespace

InstrumentFile read_maud(const std::string& path) {
    Source file(path);
    return maud_file(file);
}

InstrumentFile read_maud_text(const std::string& path, const std::string& text) {
    Source file(path, text);
    return maud_file(file);
}

namespace {
InstrumentFile maud_file(Source& file) {
    const std::string& path = file.path;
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
    file.tokenize();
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
}  // namespace

}  // namespace edi
