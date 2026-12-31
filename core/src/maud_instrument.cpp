// SPDX-License-Identifier: BSD-3-Clause
// MAUD's "Caglioti PV" instrument broadening (ADR-0129). MAUD writes CIF-like text with `#subordinateObject_` markers;
// an instrument starts at `_diffrn_measurement_device` and holds its broadening loops, its radiation and its angular
// calibration. Each is written as `.edi` text and read by edi's own reader, as the other instrument files are.
#include "edi/maud_instrument.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <format>
#include <iterator>
#include <map>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "edi/io.hpp"
#include "identity_bridge.hpp"
#include "instrument_text.hpp"
#include "maud_objects.hpp"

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
    std::optional<std::size_t> dataset;
    bool marked = false;  // the instrument writes its subordinate objects between MAUD's object markers
    std::string error;  // a loop of the instrument whose last row is short, refused when the bank is chosen
    std::size_t error_line = 0;

    void add(const std::string& tag, const CifToken& value, std::size_t line) {
        values[tag].push_back(value);
        lines.emplace(tag, line);
    }
};

constexpr std::string_view instrument_object_name = "diffraction instrument";

struct MaudObject {
    std::string name;
    std::size_t first = 0, end = 0, first_instrument = 0;
    std::optional<std::size_t> device;
    bool instrument = false;
    std::optional<std::size_t> parent;  // the enclosing object, in the same block
    std::map<std::string, std::vector<detail::MaudItem>> items;  // the object's own items and loop values

    bool holds(std::size_t line) const { return first < line && line < end; }
};

struct MaudBlock {
    std::size_t begin = 0, end = 0;
    std::vector<MaudObject> objects;
    std::vector<Instrument> instruments;
    std::string error;
    std::size_t error_line = 0;
};

void bind_dataset_instruments(MaudBlock& block) {
    std::map<std::size_t, std::size_t> claims;
    for (std::size_t i = 0; i < block.instruments.size(); ++i) {
        Instrument& instrument = block.instruments[i];
        // The last enclosing object is the nearest. The Instrument child holds properties, not the dataset's assignment.
        for (std::size_t k = block.objects.size(); k-- > 0;) {
            const MaudObject& object = block.objects[k];
            if (object.instrument || !object.holds(instrument.start)) continue;
            instrument.dataset = k;
            const auto [claim, first] = claims.try_emplace(k, i);
            if (!first) {
                for (std::size_t duplicate : {claim->second, i}) {
                    Instrument& entry = block.instruments[duplicate];
                    if (!entry.error.empty()) continue;
                    entry.error = "the data set '" + object.name +
                                  "' already holds an Instrument; this is a second _diffrn_measurement_device";
                    entry.error_line = instrument.start;
                }
            }
            break;
        }
    }
}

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

std::string object_name(std::string name) {
    while (!name.empty() && std::isspace(static_cast<unsigned char>(name.back()))) name.pop_back();
    return lower(name);
}

std::string marker_rest(const Source& file, std::size_t i, std::string_view prefix) {
    const std::string& line = file.lines[i];
    return object_name(line.substr(line.find_first_not_of(" \t") + prefix.size()));
}

// The unquoted token `word` (a tag or keyword: a quoted value is never one).
// CIF names and reserved words are case-insensitive, so `_RIET_PAR_CAGLIOTI_VALUE` and `LOOP_` count.
bool is_word(const CifToken& token, std::string_view word) { return !token.quoted && lower(token.text) == word; }

// A `data_` token opens a block wherever it stands on its line.
bool opens_block(const CifToken& token) { return !token.quoted && lower(token.text).starts_with("data_"); }

// One walk over the lines and tokens of a MAUD file: its data blocks, their objects and their instruments.
struct MaudBlockReader {
    const Source& file;
    std::vector<MaudBlock> blocks;
    MaudBlock block;
    bool inside = false;
    std::vector<std::string> loop_tags;
    std::size_t loop_column = 0;
    bool in_loop = false, loop_values = false;
    std::string pending;  // an item tag whose value is on the next line
    std::size_t loop_line = 0;
    std::size_t pending_line = 0;
    std::vector<std::size_t> open;
    std::size_t instrument_depth = 0;
    bool rooted = false;
    // MAUD saves a data file's computed results (texture factors, structure factors) as custom objects, whose
    // per-phase tables open `data_phase_` lines inside the data set. Only the measured points are read from them.
    bool skipping = false;

    explicit MaudBlockReader(const Source& source) : file(source) {}

    void record_error(const std::string& what, std::size_t line);
    void block_error(std::string what, std::size_t line);
    void close_loop();
    void close_item();
    MaudObject& top() { return block.objects[open.back()]; }
    void declare(const std::string& tag, std::size_t line);
    std::string owned(const std::string& tag);
    void finish_block(std::size_t end, std::string_view boundary);
    void close_object(std::size_t i);
    void open_object(std::size_t i);
    bool custom_object_marker(std::size_t i);
    void start_instrument(std::size_t i);
    void read_name(const std::string& token, std::size_t i);
    void read_value(const CifToken& cif, std::size_t i);
    std::vector<MaudBlock> read();
};

// A loop's values fill whole rows: a short last row gives no value to the columns it lacks.
// Each record of the instrument is whole, or the instrument is refused when chosen: never a value dropped.
void MaudBlockReader::record_error(const std::string& what, std::size_t line) {
    auto& out = block.instruments;
    if (inside && out.back().error.empty()) {
        out.back().error = what;
        out.back().error_line = line;
    }
}

void MaudBlockReader::close_loop() {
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
}

// An item tag followed by another tag, a loop or a block has no value.
void MaudBlockReader::close_item() {
    if (!pending.empty()) record_error(pending + " has no value", pending_line);
    pending.clear();
}

void MaudBlockReader::block_error(std::string what, std::size_t line) {
    if (!block.error.empty()) return;
    block.error = std::move(what);
    block.error_line = line;
}

// A name is declared once in an instrument, as an item or as one loop column: a second declaration (a column
// named twice, two loops of one name, an item and a loop of one name) is the source's error once the
// instrument reads that name. A column's rows are many values under one declaration, and the measured scans a
// data set may repeat are not the instrument's to read.
// MAUD writes each line of a tube's spectrum as its own subordinate object, so a wavelength item is declared
// once per object and the instrument collects one value from each.
void MaudBlockReader::declare(const std::string& tag, std::size_t line) {
    auto& out = block.instruments;
    const bool per_line = tag.starts_with("_diffrn_radiation_wavelength") && open.size() > instrument_depth + 1;
    const std::string once = per_line ? tag + "#" + std::to_string(open.back()) : tag;
    if (inside && !out.back().declared.insert(once).second) out.back().redeclared.emplace(tag, line);
}

// MAUD declares the 2θ offset on the Instrument and on its AngularDisalignment, and each angular calibration reads
// only its own (Instrument.getCorrectedCoordinate, AngularDisalignment.calibrateX): a name both may declare is
// kept with its owning object, `name@object`, when a subordinate object's markers enclose it.
std::string MaudBlockReader::owned(const std::string& tag) {
    if (!inside || open.size() <= instrument_depth) return tag;
    if (tag != "_riet_par_2-theta_offset" && tag != "_inst_ang_calibration_coeff") return tag;
    return tag + "@" + top().name;
}

void MaudBlockReader::finish_block(std::size_t end, std::string_view boundary) {
    auto& out = block.instruments;
    close_loop();
    close_item();
    const auto line = std::min(end, file.lines.empty() ? std::size_t{0} : file.lines.size() - 1);
    if (inside && open.size() > instrument_depth) {
        record_error("the object '" + top().name + "' is not closed before the instrument ends", line);
    }
    if (inside && rooted) {
        record_error("the Instrument's object is not closed before the " + std::string(boundary) + " ends", line);
    }
    if (!open.empty()) {
        const auto& outer = block.objects[open.front()];
        const std::string what = "the object '" + outer.name + "' is not closed before the " +
                                 std::string(boundary) + " ends";
        if (!inside && outer.first_instrument == out.size()) block_error(what, line);
        for (std::size_t k = outer.first_instrument; k < out.size(); ++k) {
            if (!out[k].error.empty()) continue;
            out[k].error = what;
            out[k].error_line = line;
        }
        for (std::size_t id : open) block.objects[id].end = end;
    }
    block.end = end;
    // A block without an instrument still holds objects: an analysis writes its phases after data_phase_ blocks.
    if (!out.empty() || !block.objects.empty()) {
        bind_dataset_instruments(block);
        blocks.push_back(std::move(block));
    }
    block = {};
    block.begin = end;
    open.clear();
    inside = false;
}

// An `#end_subordinateObject_` line.
void MaudBlockReader::close_object(std::size_t i) {
    close_loop();
    close_item();
    const std::string name = marker_rest(file, i, "#end_subordinateObject_");
    // Legacy instrument records can end with an Instrument close after a flat device.
    if (inside && !rooted && open.size() == instrument_depth && name == instrument_object_name) {
        inside = false;
        return;
    }
    if (open.empty() || top().name != name || name.empty()) {
        const std::string wanted = name == instrument_object_name ? "Instrument" : "object";
        block_error("#end_subordinateObject_" + name +
                        (open.empty() ? " closes no open " + wanted
                                      : " closes while the object '" + top().name + "' is open"),
                    i);
        return;
    }
    if (inside && open.size() <= instrument_depth) inside = false;
    top().end = i;
    open.pop_back();
}

// A `#subordinateObject_` line.
void MaudBlockReader::open_object(std::size_t i) {
    auto& out = block.instruments;
    close_loop();
    close_item();
    std::string name = marker_rest(file, i, "#subordinateObject_");
    if (name.empty()) block_error("#subordinateObject_ has no object name", i);
    const auto parent = open.empty() ? std::nullopt : std::optional<std::size_t>(open.back());
    open.push_back(block.objects.size());
    block.objects.push_back({std::move(name), i, i, out.size(), std::nullopt, false, parent, {}});
    if (inside) out.back().marked = true;
}

// Whether the line opens or closes a custom object, which sets what is skipped.
bool MaudBlockReader::custom_object_marker(std::size_t i) {
    if (line_starts(file, i, "#custom_object_")) {
        close_loop();
        close_item();
        skipping = marker_rest(file, i, "#custom_object_") != "intensity_data";
        return true;
    }
    if (line_starts(file, i, "#end_custom_object_")) {
        if (!skipping) {
            close_loop();
            close_item();
        }
        skipping = false;
        return true;
    }
    return false;
}

void MaudBlockReader::start_instrument(std::size_t i) {
    auto& out = block.instruments;
    // A legacy flat close ends property collection. Only the matching object close releases its device.
    const auto occupied = std::find_if(open.rbegin(), open.rend(), [&](std::size_t id) {
        return block.objects[id].device.has_value();
    });
    Instrument instrument;
    instrument.start = i;
    if (occupied != open.rend()) {
        const MaudObject& owner = block.objects[*occupied];
        instrument.error = "the object '" + owner.name +
                           "' already holds an instrument; this is a second _diffrn_measurement_device";
        instrument.error_line = i;
        auto& first = out[*owner.device];  // NOLINT(bugprone-unchecked-optional-access): found by its device
        if (first.error.empty()) {
            first.error = instrument.error;
            first.error_line = i;
        }
    } else if (!open.empty()) {
        top().device = out.size();
    }
    out.push_back(std::move(instrument));
    inside = true;
    instrument_depth = open.size();
    rooted = !open.empty() && (top().instrument || top().name == instrument_object_name);
}

// A name, in lower case: a column of the loop that is open, else an item.
void MaudBlockReader::read_name(const std::string& token, std::size_t i) {
    if (in_loop && !loop_values) {
        declare(owned(token), i);
        loop_tags.push_back(owned(token));
        return;
    }
    close_loop();
    close_item();
    if (token == "_diffrn_measurement_device") start_instrument(i);
    declare(owned(token), i);
    pending = owned(token);
    pending_line = i;
}

// A value: of the loop that is open, else of the item before it.
void MaudBlockReader::read_value(const CifToken& cif, std::size_t i) {
    auto& out = block.instruments;
    if (in_loop) {
        loop_values = true;
        if (inside && !loop_tags.empty()) out.back().add(loop_tags[loop_column % loop_tags.size()], cif, i);
        if (!open.empty() && !loop_tags.empty()) {
            top().items[loop_tags[loop_column % loop_tags.size()]].push_back({cif, i});
        }
        ++loop_column;
        return;
    }
    if (!pending.empty()) {
        if (inside) {
            if (pending == "_diffrn_measurement_device" && !open.empty() && top().device == out.size() - 1) {
                // XRDcat writes the device label as both the item value and the enclosing marker's name.
                top().instrument = rooted || top().name == object_name(cif.text);
                rooted = top().instrument;
            }
            out.back().add(pending, cif, i);
            out.back().scalars.insert(pending);
        }
        if (!open.empty()) top().items[pending].push_back({cif, i});
        pending.clear();
    } else {
        // A second value after an item's one, or a value before any name: no name holds it.
        record_error("a value stands without a name", i);
    }
}

std::vector<MaudBlock> MaudBlockReader::read() {
    for (std::size_t i = 0; i < file.lines.size(); ++i) {
        if (custom_object_marker(i) || skipping) continue;
        if (line_starts(file, i, "#end_subordinateObject_")) {
            close_object(i);
            continue;
        }
        if (line_starts(file, i, "#subordinateObject_")) {
            open_object(i);
            continue;
        }
        for (const CifToken& cif : file.line_tokens[i]) {
            const std::string token = cif.quoted ? cif.text : lower(cif.text);
            if (opens_block(cif)) {
                finish_block(i, "block");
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
                read_name(token, i);
                continue;
            }
            read_value(cif, i);
        }
    }
    finish_block(file.lines.size(), "file");
    return std::move(blocks);
}

std::vector<MaudBlock> read_maud_blocks(const Source& file) { return MaudBlockReader(file).read(); }

// A MAUD number, decoded as every reader decodes one, its quote bit kept: a quoted `'?'` is no number.
double value_of(const Source& file, const CifToken& token, std::size_t line) {
    // A refined value carries its uncertainty as a whole number in parentheses, `0.48(0.0029)` (MAUD Parameter).
    if (const auto open = token.text.find('('); !token.quoted && open != std::string::npos && token.text.ends_with(')')) {
        const std::string su = token.text.substr(open + 1, token.text.size() - open - 2);
        if (su.find('.') != std::string::npos && parse_number(su, Grammar::cif)) {
            CifToken bare = token;
            bare.text = token.text.substr(0, open);
            return value_of(file, bare, line);
        }
    }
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
        if (tan_dep) out *= std::tan(x * std::numbers::pi / 360.);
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
        const std::ptrdiff_t direction = static_cast<std::ptrdiff_t>(increasing ? 1 : -1) * (truncation > 0. ? 1 : -1);
        const double cut = std::abs(truncation);
        const auto n = std::ssize(x);
        Row out = f;
        for (std::size_t j = 0; j < x.size(); ++j) {
            const double weight_of = a(x[j]), power = p(x[j]);
            if (weight_of == 0.) continue;
            double sum = f[j], norm = 1.;
            auto ij = static_cast<std::ptrdiff_t>(j) + direction;
            if (ij >= 0 && ij < n) {
                double difference = std::abs(x[static_cast<std::size_t>(ij)] - x[j]), weight = 1.;
                for (; weight > 0.001 && difference < cut && ij >= 0 && ij < n; ij += direction) {
                    const auto neighbour = static_cast<std::size_t>(ij);
                    difference = std::abs(x[neighbour] - x[j]);
                    weight = std::exp(-std::pow(difference, power) * weight_of);
                    sum += f[neighbour] * weight;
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
        double centre = 0., h = 0., eta = 0.;
        Row x, tailed;
        double norm = 0.;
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
            asymmetry.apply(peak.x, detail::cwl_pseudo_voigt_fcj_peak(peak.x, centre, h, peak.eta, 0., 0.), increasing);
        for (double v : peak.tailed) peak.norm += v * v;
        if (peak.norm > 0.) peaks.push_back(std::move(peak));
    }
    if (peaks.empty()) {
        throw std::invalid_argument("MAUD's asymmetry cannot be converted: no line over 2θ " + number(low) + "–" +
                                    number(high) + "° has an intensity");
    }
    const auto misfit = [&](const Peak& peak, double s, double d) {
        const Row fcj = detail::cwl_pseudo_voigt_fcj_peak(peak.x, peak.centre, peak.h, peak.eta, s, d);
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
        for (std::size_t i = 0; i < value.size(); ++i) value[i] = cost(simplex[i]);
        for (int iteration = 0; iteration < 300; ++iteration) {
            std::array<std::size_t, 3> order{0, 1, 2};
            std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return value[a] < value[b]; });
            const auto [lo, mid, hi] = order;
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
                    for (const auto i : {mid, hi}) {
                        simplex[i] = {(simplex[i][0] + simplex[lo][0]) / 2, (simplex[i][1] + simplex[lo][1]) / 2};
                        value[i] = cost(simplex[i]);
                    }
                }
            }
        }
        for (std::size_t i = 0; i < value.size(); ++i) {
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
    return std::format("{:.{}f}", value, digits);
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

Scope owner_scope(const MaudBlock& block, const Instrument& selected) {
    const auto* owner = selected.dataset ? &block.objects[*selected.dataset] : nullptr;
    Scope scope;
    scope.from = owner ? owner->first : block.begin;
    scope.to = owner ? owner->end : block.end;
    for (const Instrument& other : block.instruments) {
        if (&other != &selected && other.dataset == selected.dataset) ++scope.sharing;
    }
    for (const MaudObject& object : block.objects) {
        if (object.holds(selected.start) || object.end < scope.from || object.first > scope.to) continue;
        if (std::any_of(block.instruments.begin(), block.instruments.end(),
                        [&](const Instrument& other) { return object.holds(other.start); })) {
            scope.foreign.emplace_back(object.first, object.end);
        }
    }
    return scope;
}

// The stream framed into its declarations first: an item and its one value, or a loop column and its rows.
// A bound is a data set's scalar, so one written as a loop column, of any number of rows, is no range.
struct Declared {
    const CifToken* name = nullptr;
    std::size_t line = 0;
    bool column = false;
    std::vector<const CifToken*> values;
};

std::vector<Declared> declared_items(const std::vector<std::pair<const CifToken*, std::size_t>>& stream) {
    std::vector<Declared> declared;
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
    return declared;
}

// The one number a range bound declares.
Decoded bound_value(const Source& file, const Declared& entry) {
    const std::size_t i = entry.line;
    if (entry.column) file.fail(entry.name->text + " is a loop column: a range bound is one value", i);
    if (entry.values.empty()) file.fail(entry.name->text + " has no value", i);
    if (entry.values.size() > 1) {
        file.fail(entry.name->text + " is one value; the data set gives " + std::to_string(entry.values.size()), i);
    }
    const CifToken* given = entry.values.front();
    const auto value = decode(*given);
    if (!value) file.fail((given->quoted ? "'" + given->text + "'" : given->text) + " is not a number", i);
    return *value;
}

// The data set's tokens in order, so a bound's value may sit on the next line, as an item's may.
std::vector<std::pair<const CifToken*, std::size_t>> scope_tokens(const Source& file, const Scope& scope) {
    std::vector<std::pair<const CifToken*, std::size_t>> stream;
    for (std::size_t i = scope.from; i < scope.to && i < file.lines.size(); ++i) {
        if (scope.skips(i)) continue;
        for (const CifToken& token : file.line_tokens[i]) stream.emplace_back(&token, i);
    }
    return stream;
}

// Each end of the data set's range on its own: the nearest before the instrument (a MAUD analysis lists the range
// there), else the first after it (an instrument file of its own lists it after).
std::pair<std::optional<double>, std::optional<double>> declared_range(const Source& file, const Scope& scope,
                                                                       std::size_t start) {
    std::optional<double> low, high;
    std::optional<double> low_after, high_after;
    int seen_min = 0, seen_max = 0;
    // The instrument's own line is read too: a bound written after the device name is the data set's.
    std::size_t device = 0;
    for (const CifToken& token : file.line_tokens[start]) {
        if (is_word(token, "_diffrn_measurement_device")) {
            device = token.offset;
            break;
        }
    }
    const auto stream = scope_tokens(file, scope);
    const std::vector<Declared> declared = declared_items(stream);
    for (const Declared& entry : declared) {
        const bool min = is_word(*entry.name, "_pd_proc_2theta_range_min");
        if (!min && !is_word(*entry.name, "_pd_proc_2theta_range_max")) continue;
        const std::size_t i = entry.line;
        // The data set declares each bound once: of two, neither is its range.
        if (++(min ? seen_min : seen_max) > 1) file.fail(entry.name->text + " is declared twice in the data set", i);
        const Decoded value = bound_value(file, entry);
        if (!value.known()) continue;
        if (i < start || (i == start && entry.name->offset < device)) (min ? low : high) = value.number;
        else if (!(min ? low_after : high_after)) (min ? low_after : high_after) = value.number;
    }
    if (!low) low = low_after;
    if (!high) high = high_after;
    return {low, high};
}

// The step as the file means it: the difference of two printed positions carries rounding noise. Every
// step must agree with it, within that noise, in one direction.
void set_scan(const Source& file, const Row& positions,
              const std::vector<std::pair<const CifToken*, std::size_t>>& values, std::size_t column,
              std::size_t columns, Span& out) {
    const double first = positions[1] - positions[0];
    const double step = std::abs(first);
    if (step == 0.) file.fail("the first two measured 2θ positions are equal", values[column].second);
    for (std::size_t point = 1; point < positions.size(); ++point) {
        const double d = positions[point] - positions[point - 1];
        if ((d > 0.) != (first > 0.) || std::abs(std::abs(d) - step) > 0.01 * step + 1e-9)
            file.fail("the measured 2θ positions are not evenly spaced: " + fixed(positions[point - 1], 6) + "° to " +
                          fixed(positions[point], 6) + "° after a step of " + fixed(step, 6) + "°",
                      values[column + point * columns].second);
    }
    const double rounded = std::round(step * 1e6) / 1e6;
    out.step = rounded > 0. ? rounded : step;
    out.increasing = first > 0.;
    out.low = std::min(positions.front(), positions.back());
    out.high = std::max(positions.front(), positions.back());
}

// The positions of a measured loop that opens on line `i`: its rows whole, two of them at least.
Row scan_positions(const Source& file, const std::vector<std::pair<const CifToken*, std::size_t>>& values,
                   std::size_t column, std::size_t columns, std::size_t i) {
    if (values.size() % columns != 0)
        file.fail("the measured loop's values do not fill its " + std::to_string(columns) + " columns", i);
    Row positions;
    for (std::size_t v = column; v < values.size(); v += columns) {
        const auto value = decode(*values[v].first);
        if (!value || !value->known())
            file.fail("'" + values[v].first->text + "' is not a measured 2θ position", values[v].second);
        positions.push_back(value->number);
    }
    if (positions.size() < 2) file.fail("the measured loop needs two positions to give its 2θ step", i);
    return positions;
}

// The tokens after `loop_`, each with its line, as far as the data set goes.
std::vector<std::pair<const CifToken*, std::size_t>> loop_tokens(const Source& file, const Scope& scope, std::size_t i,
                                                                 std::vector<CifToken>::const_iterator opening) {
    const auto& head = file.line_tokens[i];
    const auto marker = [&](std::size_t line) {
        return scope.skips(line) || line_starts(file, line, "#subordinateObject_") ||
               line_starts(file, line, "#end_subordinateObject_");
    };
    std::vector<std::pair<const CifToken*, std::size_t>> after;
    for (auto it = opening + 1; it != head.end(); ++it) after.emplace_back(&*it, i);
    for (std::size_t k = i + 1; k < scope.to && !marker(k); ++k) {
        for (const CifToken& token : file.line_tokens[k]) after.emplace_back(&token, k);
    }
    return after;
}

// Reads the measured loop that opens on line `i`; false when the line opens none.
bool read_scan(const Source& file, const Scope& scope, std::size_t i, Span& out) {
    const auto keyword = [](const CifToken& token) {
        if (token.quoted) return false;
        const std::string word = lower(token.text);
        return word.front() == '_' || word == "loop_" || word.starts_with("data_") || word.starts_with("save_");
    };
    const auto& head = file.line_tokens[i];
    const auto opening = std::find_if(head.begin(), head.end(), [&](const CifToken& token) {
        return !token.quoted && lower(token.text) == "loop_";
    });
    if (opening == head.end()) return false;
    const auto after = loop_tokens(file, scope, i, opening);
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
    if (found == tags.end()) return false;
    const std::size_t column = static_cast<std::size_t>(found - tags.begin());
    std::vector<std::pair<const CifToken*, std::size_t>> values;
    for (; n < after.size() && !keyword(*after[n].first); ++n) values.emplace_back(after[n].first, after[n].second);
    const Row positions = scan_positions(file, values, column, tags.size(), i);
    set_scan(file, positions, values, column, tags.size(), out);
    out.from_file = true;
    return true;
}

Span data_span(const Source& file, const MaudBlock& block, const Instrument& instrument) {
    Span out;
    const auto start = instrument.start;
    const Scope scope = owner_scope(block, instrument);
    const auto [low, high] = declared_range(file, scope, start);
    // The data set's first measured loop, its positions read from their own column, wherever the loop lies in the
    // data set. Its header is the tags after `loop_`, its values every token after them, on the same line or the
    // next ones, up to the next tag, loop or block. An object marker ends it: MAUD writes one as a comment, and the
    // lines after it are another object's.
    for (std::size_t i = scope.from; i < scope.to; ++i) {
        if (scope.skips(i)) continue;
        if (read_scan(file, scope, i, out)) break;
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

// The items of one instrument as maud_bank reads them; each read refuses what the file may not hold.
struct BankReader {
    const Source& file;
    const Instrument& instrument;

    std::vector<CifToken> tokens(const std::string& tag) const {
        if (const auto twice = instrument.redeclared.find(tag); twice != instrument.redeclared.end()) {
            file.fail(tag + " is declared twice", twice->second);
        }
        const auto found = instrument.values.find(tag);
        return found == instrument.values.end() ? std::vector<CifToken>{} : found->second;
    }
    std::size_t line_of(const std::string& tag) const {
        const auto found = instrument.lines.find(tag);
        return found == instrument.lines.end() ? instrument.start : found->second;
    }
    // A property MAUD holds as one value (a flag, a model, an angle): a loop giving it several states two values.
    // It is an item, never a loop column, even one of one row (MAUD writes it as an item).
    std::vector<CifToken> single(const std::string& tag) const {
        const auto found = tokens(tag);
        if (found.size() > 1) {
            file.fail(tag + " is one value; the file gives " + std::to_string(found.size()), line_of(tag));
        }
        if (!found.empty() && !instrument.scalars.contains(tag)) {
            file.fail(tag + " is one value, written as an item, not a loop column", line_of(tag));
        }
        return found;
    }
    std::vector<std::string> all(const std::string& tag) const {
        std::vector<std::string> out;
        for (const CifToken& token : single(tag)) out.push_back(token.text);
        return out;
    }
    Row numbers(const std::string& tag) const {
        Row out;
        for (const CifToken& token : tokens(tag)) out.push_back(value_of(file, token, line_of(tag)));
        return out;
    }
    // Coefficients past `keep` must be zero.
    void beyond(const std::string& tag, const Row& row, std::size_t keep, const std::string& what) const {
        for (std::size_t k = keep; k < row.size(); ++k) {
            if (row[k] != 0.) file.fail(what, line_of(tag));
        }
    }
    // A MAUD flag is `true` or `false` (any case); `?` or `.` leaves MAUD's default, and anything else is refused.
    bool flag(const std::string& tag, bool fallback) const {
        const auto found = single(tag);
        if (found.empty() || (!found.front().quoted && (found.front().text == "?" || found.front().text == "."))) {
            return fallback;
        }
        const std::string text = lower(found.front().text);
        if (text != "true" && text != "false") file.fail(tag + " '" + found.front().text + "' is not true or false", line_of(tag));
        return text == "true";
    }

    std::optional<double> angular_shift() const {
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
        return shift;
    }

    void radiation(std::string& probe, bool& tube) const {
        for (const std::string tag : {"_diffrn_radiation_type", "_pd_instr_geometry", "_diffrn_measurement_method"}) {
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
    }

    void fcj_items(const MaudBlock& block, const MaudAsymmetry& asymmetry, const Row& caglioti, double eta_0, double eta_1,
                   bool tan_law, Bank& bank) const {
        const auto term = [&](std::size_t k) { return k < caglioti.size() ? caglioti[k] : 0.; };
        const Span span = data_span(file, block, instrument);
        const auto width = [&](double two_theta) {
            const double t = tan_law ? std::tan(two_theta * std::numbers::pi / 360.) : two_theta;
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
        bank.item("_instrument_profile.asym_fcj_sl", s_l);
        bank.item("_instrument_profile.asym_fcj_dl", d_l);
        bank.computed({"_instrument_profile.asym_fcj_sl", "_instrument_profile.asym_fcj_dl"});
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

    void polarization(Bank& bank) const {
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

    void wavelength_items(const Row& wavelengths, const Row& weights, const std::string& probe, Bank& bank) const {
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
                if (w1 != 1.) bank.computed({"_instrument.setup_wavelength_2_to_1_ratio"});
            }
        }
    }

    void refuse_unread_models() const {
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
    }
};

Bank maud_bank(const Source& file, const MaudBlock& block, const Instrument& instrument) {
    if (!block.error.empty()) file.fail(block.error, block.error_line);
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
    const BankReader reader{file, instrument};
    const auto line_of = [&](const std::string& tag) { return reader.line_of(tag); };
    const auto single = [&](const std::string& tag) { return reader.single(tag); };
    const auto numbers = [&](const std::string& tag) { return reader.numbers(tag); };
    const auto beyond = [&](const std::string& tag, const Row& row, std::size_t keep, const std::string& what) {
        reader.beyond(tag, row, keep, what);
    };
    const std::optional<double> shift = reader.angular_shift();  // edi's zero; none when nothing states it
    reader.refuse_unread_models();
    std::string probe;
    bool tube = false;
    reader.radiation(probe, tube);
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
    const auto flag = [&](const std::string& tag, bool fallback) { return reader.flag(tag, fallback); };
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
    bank.line(std::string("_peak_profile.function ") + (asymmetry.on() ? "cwl_pseudo_voigt_fcj" : "cwl_pseudo_voigt"));
    bank.line(std::string("_instrument_profile.broad_gauss_law ") + (tan_law ? "tan_theta" : "two_theta"));
    // FWHM² = W + V t + U t² with t = tan θ or 2θ (MAUD: HWHM = √(c₀ + c₁t + c₂t²)/2).
    const auto term = [&](std::size_t k) { return k < caglioti.size() ? caglioti[k] : 0.; };
    const double eta_0 = mixing.empty() ? 0. : mixing[0], eta_1 = mixing.size() > 1 ? mixing[1] : 0.;
    // A term the file's loop does not reach is MAUD's zero: held, never counted as given.
    bank.item("_instrument_profile.broad_gauss_u", term(2), caglioti.size() > 2);
    bank.item("_instrument_profile.broad_gauss_v", term(1), caglioti.size() > 1);
    bank.item("_instrument_profile.broad_gauss_w", term(0));
    bank.item("_peak_profile.mixing_eta_0", eta_0, !mixing.empty());
    bank.item("_peak_profile.mixing_eta_1", eta_1, mixing.size() > 1);
    if (asymmetry.on()) reader.fcj_items(block, asymmetry, caglioti, eta_0, eta_1, tan_law, bank);
    // An unpolarised tube with an analyser crystal: MAUD's (1 + Pm cos²2θ)/2 with Pm = cos²2θm is edi's K = 1/2
    // (GeometryDiffractometer.polarization at η = 0).
    if (tube) reader.polarization(bank);
    reader.wavelength_items(wavelengths, weights, probe, bank);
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
// MAUD's instrument database writes old Mac line ends.
std::vector<MaudBlock> maud_blocks(Source& file) {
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
    return read_maud_blocks(file);
}

// Each instrument a bank, in file order, with the block and the data set object that hold it.
struct BankOf {
    std::size_t block = 0;
    std::optional<std::size_t> dataset;
};
InstrumentFile maud_banks(const Source& file, const std::vector<MaudBlock>& blocks, std::vector<BankOf>* owners) {
    std::size_t count = 0;
    for (const MaudBlock& block : blocks) count += block.instruments.size();
    if (count == 0) file.fail("no MAUD instrument (_diffrn_measurement_device) in the file", 0);
    std::vector<Bank> banks;
    for (std::size_t b = 0; b < blocks.size(); ++b) {
        const MaudBlock& block = blocks[b];
        for (const Instrument& instrument : block.instruments) {
            Bank bank;
            try {
                bank = maud_bank(file, block, instrument);
            } catch (const IoError& error) {
                if (count == 1) throw;
                bank.refusal = error.what();
            }
            if (count > 1) bank.name = std::to_string(banks.size() + 1);
            banks.push_back(std::move(bank));
            if (owners != nullptr) owners->push_back({b, instrument.dataset});
        }
    }
    return instrument_file(file.path, "maud", banks);
}

InstrumentFile maud_file(Source& file) {
    const auto blocks = maud_blocks(file);
    return maud_banks(file, blocks, nullptr);
}
}  // namespace

namespace detail {
MaudAnalysis read_maud_analysis(Source& file) {
    const auto blocks = maud_blocks(file);
    std::vector<BankOf> owners;
    MaudAnalysis analysis;
    analysis.instruments = maud_banks(file, blocks, &owners);
    std::vector<std::size_t> offsets;
    for (const MaudBlock& block : blocks) {
        offsets.push_back(analysis.objects.size());
        for (const MaudObject& object : block.objects) {
            MaudNode node;
            node.name = object.name;
            node.first = object.first;
            node.end = object.end;
            if (object.parent) node.parent = offsets.back() + *object.parent;
            node.items = object.items;
            analysis.objects.push_back(std::move(node));
        }
    }
    for (std::size_t k = 0; k < owners.size(); ++k) {
        const auto& dataset = owners[k].dataset;
        if (!dataset) continue;
        auto& node = analysis.objects[offsets[owners[k].block] + *dataset];
        node.bank = analysis.instruments.banks[k].name;
    }
    return analysis;
}
}  // namespace detail

}  // namespace edi
