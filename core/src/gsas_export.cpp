// SPDX-License-Identifier: BSD-3-Clause
#include "gsas_export.hpp"

#include "edi/instrument_file.hpp"
#include "edi/io.hpp"
#include "gpx_writer.hpp"
#include "json.hpp"
#include "program_export.hpp"
#include "crysta/cell_symmetry.hpp"
#include "crysta/symmetry.hpp"
#include "crysta/tokens.hpp"
#include "miniz.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace edi {
namespace detail {
extern const char* const kGsasIiTables;
extern const std::size_t kGsasIiTablesSize;
}  // namespace detail

namespace {

namespace fs = std::filesystem;
using gpx::out::Array;
using gpx::out::Dict;
using gpx::out::List;
using gpx::out::Object;
using gpx::out::TreeItem;
using gpx::out::Tuple;

[[noreturn]] void unsupported(const std::string& message) { throw IoError("GSAS-II export: " + message); }

double value(const OptionalParameter& field) { return field ? field->value.get() : 0.; }
bool is_free(const OptionalParameter& field) { return field && field->free.get(); }

double radians(double degrees) { return degrees * std::numbers::pi / 180.; }

std::string ion_name(const std::string& symbol);

// The table of what GSAS-II works out from a phase's symmetry and elements and then reads back as stored
// (data/gsas-ii, made from GSAS-II itself by tools/gsas_ii/gpx_tables.py), so a file holds GSAS-II's own values.
const json::Value& gsas_ii_tables() {
    static const json::Value tables = [] {
        const auto* bytes = reinterpret_cast<const unsigned char*>(detail::kGsasIiTables);
        const std::size_t size = detail::kGsasIiTablesSize;
        if (size < 18 || bytes[0] != 0x1f || bytes[1] != 0x8b || bytes[2] != 8 || bytes[3] != 0) {
            unsupported("the GSAS-II table is not a plain gzip stream");
        }
        std::size_t length = 0;
        void* inflated = tinfl_decompress_mem_to_heap(bytes + 10, size - 18, &length, 0);
        if (inflated == nullptr) unsupported("the GSAS-II table does not inflate");
        std::string text(static_cast<const char*>(inflated), length);
        mz_free(inflated);
        const auto word = [&](std::size_t at) {
            return static_cast<std::uint32_t>(bytes[at]) | static_cast<std::uint32_t>(bytes[at + 1]) << 8 |
                   static_cast<std::uint32_t>(bytes[at + 2]) << 16 | static_cast<std::uint32_t>(bytes[at + 3]) << 24;
        };
        const auto crc = static_cast<std::uint32_t>(
            mz_crc32(MZ_CRC32_INIT, reinterpret_cast<const unsigned char*>(text.data()), text.size()));
        if (crc != word(size - 8) || static_cast<std::uint32_t>(text.size()) != word(size - 4)) {
            unsupported("the GSAS-II table fails its checksum");
        }
        return json::parse(text);
    }();
    return tables;
}

// A table value as a pickled one. JSON has one number type: whole numbers go back to Python integers, which is
// what GSAS-II holds there (operator counts, spin flags, atomic numbers, colours).
Object pickled(const json::Value& value) {
    if (value.is_null()) return nullptr;
    if (const auto* flag = std::get_if<bool>(&value.data)) return *flag;
    if (const auto* number = std::get_if<double>(&value.data)) {
        if (std::nearbyint(*number) == *number && std::abs(*number) < 9.0e15) {
            return static_cast<long long>(*number);
        }
        return *number;
    }
    if (const auto* text = std::get_if<std::string>(&value.data)) return *text;
    if (const auto* items = std::get_if<json::Array>(&value.data)) {
        List out;
        for (const auto& item : *items) out.items.push_back(pickled(item));
        return out;
    }
    Dict out;
    for (const auto& [key, item] : value.object("GSAS-II table entry")) out.items.emplace_back(key, pickled(item));
    return out;
}

Array float_array(const json::Value& value, std::vector<std::size_t> shape) {
    Array out{"f8", shape, {}, std::nullopt};
    const auto add = [&](const json::Value& row) {
        for (const auto& v : row.array("GSAS-II table row")) out.values.push_back(v.number("GSAS-II table value"));
    };
    if (shape.size() == 2) {
        for (const auto& row : value.array("GSAS-II table matrix")) add(row);
    } else {
        add(value);
    }
    std::size_t count = 1;
    for (const auto n : shape) count *= n;
    if (out.values.size() != count) unsupported("a GSAS-II table array has the wrong shape");
    return out;
}

// A space group's GSAS-II record. Its operators (SGOps) and centring vectors (SGCen) are NumPy arrays there, as
// GSAS-II adds and multiplies them.
Object space_group_record(const json::Value& data) {
    Dict out;
    for (const auto& [key, item] : data.object("GSAS-II space group")) {
        if (key == "SGOps") {
            List operators;
            for (const auto& op : item.array("SGOps")) {
                const auto& parts = op.array("SGOps entry");
                if (parts.size() != 2) unsupported("a GSAS-II operator is not a matrix and a shift");
                operators.items.emplace_back(List{{float_array(parts[0], {3, 3}), float_array(parts[1], {3})}});
            }
            out.items.emplace_back(key, std::move(operators));
        } else if (key == "SGCen") {
            out.items.emplace_back(key, float_array(item, {item.array("SGCen").size(), 3}));
        } else {
            out.items.emplace_back(key, pickled(item));
        }
    }
    return out;
}

// A setting's operators as the table keys them: rotation rows and the shift in 24ths, sorted, as
// tools/gsas_ii/gpx_tables.py writes them.
std::string operator_signature(const crysta::SpaceGroup& group) {
    std::vector<std::pair<std::array<int, 9>, std::array<int, 3>>> ops;
    for (const auto& op : crysta::symmetry_operations(group)) {
        std::array<int, 3> shift{};
        for (std::size_t i = 0; i < 3; ++i) {
            const double t = op.translation[i] - std::floor(op.translation[i]);
            shift[i] = static_cast<int>(std::lround(t * 24.)) % 24;
        }
        ops.emplace_back(op.rotation, shift);
    }
    std::sort(ops.begin(), ops.end());
    ops.erase(std::unique(ops.begin(), ops.end()), ops.end());
    std::string out;
    for (const auto& [rotation, shift] : ops) {
        if (!out.empty()) out += ';';
        for (std::size_t i = 0; i < 9; ++i) out += (i ? "," : "") + std::to_string(rotation[i]);
        out += ':';
        for (std::size_t i = 0; i < 3; ++i) out += (i ? "," : "") + std::to_string(shift[i]);
    }
    return out;
}

// One site's symmetry code and multiplicity as GSAS-II's SytSym gives them, step by step, and how many coordinate
// directions the site leaves free.
struct Site {
    std::string code;
    int multiplicity = 1;
    int free_directions = 3;
};

double python_mod(double x) { return x - std::floor(x); }

Site site_symmetry(const json::Value& data, std::array<double, 3> xyz, const json::Value& tables) {
    const auto& operators = data.at("SGOps").array("SGOps");
    const auto& centres = data.at("SGCen").array("SGCen");
    const std::string laue = data.at("SGLaue").string("SGLaue");
    const bool inversion = data.at("SGInv").boolean("SGInv");
    const bool fixed = data.get("SGFixed").is_null() ? false : data.at("SGFixed").boolean("SGFixed");
    const bool gray = data.get("SGGray").is_null() ? false : data.at("SGGray").boolean("SGGray");
    using Matrix = std::array<std::array<double, 3>, 3>;
    std::vector<std::pair<Matrix, std::array<double, 3>>> ops;
    for (const auto& op : operators) {
        const auto& parts = op.array("SGOps entry");
        Matrix m{};
        std::array<double, 3> t{};
        for (std::size_t i = 0; i < 3; ++i) {
            const auto& row = parts[0].array("SGOps matrix").at(i).array("SGOps row");
            for (std::size_t j = 0; j < 3; ++j) m[i][j] = row.at(j).number("SGOps value");
            t[i] = parts[1].array("SGOps shift").at(i).number("SGOps shift");
        }
        ops.emplace_back(m, t);
    }
    Site site;
    std::vector<Matrix> stabilizer;
    if (data.at("SpGrp").string("SpGrp") == "P 1") {
        site.code = "1";
        return site;
    }
    std::int64_t symmetry = 0;
    const std::int64_t hexagonal = 1073741824;
    if (laue == "3" || laue == "3m1" || laue == "31m" || laue == "6/m" || laue == "6/mmm") symmetry = hexagonal;
    const int inversions = fixed ? 1 : (inversion ? 2 : 1);
    std::size_t used_centres = centres.size();
    if (gray && used_centres > 1) used_centres /= 2;
    std::array<double, 3> x{python_mod(xyz[0]), python_mod(xyz[1]), python_mod(xyz[2])};
    if (laue[0] == '3' || laue[0] == '6') {
        // GSAS-II snaps x, y near 1/3, 2/3 or 2/3, 1/3 onto them.
        const double ix = std::nearbyint(x[0] * 3.), iy = std::nearbyint(x[1] * 3.);
        const auto close = [](double a, double b) { return std::abs(a - b) <= 2.e-4 + 1.e-5 * std::abs(b); };
        if (((ix == 1. && iy == 2.) || (ix == 2. && iy == 1.)) && close(ix / 3., x[0]) && close(iy / 3., x[1])) {
            x[0] = ix / 3.;
            x[1] = iy / 3.;
        }
    }
    const auto& names = tables.at("operator_names");
    int duplicates = 0;
    for (std::size_t c = 0; c < used_centres; ++c) {
        const auto& centre = centres[c].array("SGCen row");
        for (int invert = 0; invert < inversions; ++invert) {
            const double sign = invert ? -1. : 1.;
            for (const auto& [m, t] : ops) {
                bool same = true;
                for (std::size_t i = 0; i < 3; ++i) {
                    double v = m[i][0] * x[0] + m[i][1] * x[1] + m[i][2] * x[2] + t[i];
                    v = python_mod(sign * v + centre[i].number("SGCen value"));
                    if (std::abs(v - x[i]) > 2.e-4 + 1.e-5 * std::abs(x[i])) same = false;
                }
                if (!same) continue;
                ++duplicates;
                long long packed = 0;
                // GSASIIspc.PackRot: the matrix read column by column from the last, in base 3.
                for (std::size_t j = 3; j-- > 0;) {
                    for (std::size_t k = 3; k-- > 0;) packed = packed * 3 + std::lround(m[k][j]);
                }
                packed *= invert ? -1 : 1;
                const auto& name = names.get(std::to_string(packed));
                if (name.is_null()) unsupported("an operator GSAS-II has no name for");
                const auto number = static_cast<int>(name.array("operator name")[1].number("operator number"));
                if (number < 39) symmetry += std::int64_t{1} << (number - 1);
                Matrix r = m;
                for (auto& row : r) {
                    for (auto& v : row) v *= sign;
                }
                stabilizer.push_back(r);
            }
        }
    }
    if (symmetry == hexagonal) symmetry = 0;
    if (duplicates == 0) unsupported("a site with no identity operator");
    site.multiplicity = static_cast<int>(ops.size() * used_centres * static_cast<std::size_t>(inversions)) / duplicates;
    const auto& code = tables.at("site_symmetries").get(std::to_string(symmetry));
    site.code = code.is_null() ? "sp" : code.string("site symmetry");
    // The directions every stabilizing rotation keeps: three less the rank of the stacked R - 1.
    std::vector<std::array<double, 3>> rows;
    for (const auto& r : stabilizer) {
        for (std::size_t i = 0; i < 3; ++i) {
            rows.push_back({r[i][0] - (i == 0 ? 1. : 0.), r[i][1] - (i == 1 ? 1. : 0.), r[i][2] - (i == 2 ? 1. : 0.)});
        }
    }
    int rank = 0;
    for (std::size_t col = 0; col < 3 && static_cast<std::size_t>(rank) < rows.size(); ++col) {
        auto pivot = static_cast<std::size_t>(rank);
        for (std::size_t i = pivot; i < rows.size(); ++i) {
            if (std::abs(rows[i][col]) > std::abs(rows[pivot][col])) pivot = i;
        }
        if (std::abs(rows[pivot][col]) < 1.e-9) continue;
        std::swap(rows[pivot], rows[static_cast<std::size_t>(rank)]);
        const auto& lead = rows[static_cast<std::size_t>(rank)];
        for (std::size_t i = 0; i < rows.size(); ++i) {
            if (i == static_cast<std::size_t>(rank)) continue;
            const double f = rows[i][col] / lead[col];
            for (std::size_t k = 0; k < 3; ++k) rows[i][k] -= f * lead[k];
        }
        ++rank;
    }
    site.free_directions = 3 - rank;
    return site;
}

// What the phase needs from the table: GSAS-II's record of its space group, each site's symmetry, multiplicity
// and element name, the number of strain terms, and the element records.
struct PhaseTables {
    Object space_group;
    std::vector<Site> sites;           // in atom_sites order
    std::vector<std::string> symbols;  // GSAS-II's element name per site
    std::size_t mustrain_terms = 0;
    std::size_t hstrain_terms = 0;
    crysta::CellFreedom cell;
};

PhaseTables gsas_tables(const Structure& structure) {
    const auto name = structure.name.value() + ": ";
    if (!structure.atom_site_moment.empty()) {
        unsupported(name + "a magnetic structure is not written to GSAS-II yet");
    }
    crysta::SpaceGroup group;
    try {
        const std::string& code = structure.space_group.coord_system_code;
        group = crysta::space_group_from_file(structure.space_group.name_h_m,
                                              code.empty() ? std::nullopt : std::optional<std::string>(code));
    } catch (const std::exception& error) {
        unsupported(name + "space group: " + error.what());
    }
    const auto& tables = gsas_ii_tables();
    static const std::map<std::string, std::size_t> by_signature = [&] {
        std::map<std::string, std::size_t> index;
        const auto& groups = tables.at("space_groups").array("space_groups");
        for (std::size_t i = 0; i < groups.size(); ++i) {
            index.emplace(groups[i].at("signature").string("signature"), i);
        }
        return index;
    }();
    const auto found = by_signature.find(operator_signature(group));
    if (found == by_signature.end()) {
        unsupported(name + "GSAS-II has no setting with the operators of " + structure.space_group.name_h_m.value() +
                    (structure.space_group.coord_system_code.value().empty()
                         ? std::string()
                         : " (" + structure.space_group.coord_system_code.value() + ")"));
    }
    const auto& entry = tables.at("space_groups").array("space_groups")[found->second];
    const auto& data = entry.at("sgdata");
    PhaseTables out;
    out.space_group = space_group_record(data);
    out.mustrain_terms = entry.at("mustrain_names").array("mustrain_names").size();
    out.hstrain_terms = entry.at("hstrain_names").array("hstrain_names").size();
    out.cell = crysta::cell_freedom(group);
    const auto& elements = tables.at("elements");
    for (const auto& site : structure.atom_sites) {
        out.sites.push_back(site_symmetry(
            data, {site->fract_x.value.get(), site->fract_y.value.get(), site->fract_z.value.get()}, tables));
        // GSAS-II writes "Pb2+" as "Pb+2" and capitalises the element; one its table lacks is refused, not made
        // neutral.
        std::string symbol = ion_name(site->type_symbol.value());
        for (std::size_t i = 0; i < symbol.size(); ++i) {
            symbol[i] = static_cast<char>(i == 0 ? std::toupper(static_cast<unsigned char>(symbol[i]))
                                                 : std::tolower(static_cast<unsigned char>(symbol[i])));
        }
        const auto& info = elements.get(symbol);
        if (info.is_null()) unsupported(name + site->id.value() + ": GSAS-II has no element " + symbol);
        out.symbols.push_back(info.at("Symbol").string("element symbol"));
    }
    return out;
}

// Random ids tie phases, histograms and atoms together in GSAS-II. Any distinct numbers serve, so they are counted,
// which keeps the file the same from one export to the next.
struct Ids {
    std::int64_t next = 1'000'001;
    std::int64_t take() { return next++; }
};

List triple(double v, bool refine) { return List{{v, v, refine}}; }
List pair(double v, bool refine) { return List{{v, refine}}; }

double cell_volume(const Cell& cell) {
    const double a = std::cos(radians(cell.angle_alpha.value.get()));
    const double b = std::cos(radians(cell.angle_beta.value.get()));
    const double c = std::cos(radians(cell.angle_gamma.value.get()));
    return cell.length_a.value.get() * cell.length_b.value.get() * cell.length_c.value.get() *
           std::sqrt(1 - a * a - b * b - c * c + 2 * a * b * c);
}

bool cell_free(const Cell& cell) {
    return cell.length_a.free.get() || cell.length_b.free.get() || cell.length_c.free.get() ||
           cell.angle_alpha.free.get() || cell.angle_beta.free.get() || cell.angle_gamma.free.get();
}

// "Pb2+" is "Pb+2" to GSAS-II.
std::string ion_name(const std::string& symbol) {
    const auto charge = symbol.find_first_of("0123456789+-");
    if (charge == std::string::npos) return symbol;
    const auto digits = symbol.substr(charge);
    if (digits.empty() || (digits.back() != '+' && digits.back() != '-')) return symbol;
    return symbol.substr(0, charge) + digits.back() + digits.substr(0, digits.size() - 1);
}

// The points of one pattern and its fitted range, excluded runs written with ends halfway to the kept points next
// to them, so whether GSAS-II keeps or drops an end cannot matter.
struct Range {
    double low = 0.;
    double high = 0.;
    std::size_t first = 0;  // first and last kept point
    std::size_t last = 0;
    std::vector<std::pair<double, double>> excluded;
};

Range fitted_range(const std::vector<double>& x, const BraggPdExperiment& experiment) {
    std::vector<bool> out(x.size(), false);
    for (const auto& region : experiment.excluded_regions) {
        const double a = std::min(region->first.get(), region->second.get());
        const double b = std::max(region->first.get(), region->second.get());
        for (std::size_t i = 0; i < x.size(); ++i) {
            if (x[i] >= a && x[i] <= b) out[i] = true;
        }
    }
    const auto kept = std::find(out.begin(), out.end(), false);
    if (kept == out.end()) unsupported(experiment.name.value() + ": every point is excluded");
    Range range;
    range.first = static_cast<std::size_t>(kept - out.begin());
    range.last = x.size() - 1 - static_cast<std::size_t>(std::find(out.rbegin(), out.rend(), false) - out.rbegin());
    range.low = range.first == 0 ? x.front() : 0.5 * (x[range.first - 1] + x[range.first]);
    range.high = range.last + 1 == x.size() ? x.back() : 0.5 * (x[range.last] + x[range.last + 1]);
    for (std::size_t i = range.first; i <= range.last; ++i) {
        if (!out[i]) continue;
        std::size_t j = i;
        while (j + 1 <= range.last && out[j + 1]) ++j;
        range.excluded.emplace_back(0.5 * (x[i - 1] + x[i]), 0.5 * (x[j] + x[j + 1]));
        i = j;
    }
    return range;
}

// A polynomial in t on [-1, 1] as Chebyshev coefficients, and back: both through the power basis, which is exact at
// the low degrees a background has.
std::vector<double> chebyshev_to_power(const std::vector<double>& c) {
    std::vector<double> power(c.size(), 0.);
    std::vector<double> previous{1.};
    std::vector<double> current{0., 1.};
    for (std::size_t k = 0; k < c.size(); ++k) {
        const auto& term = k == 0 ? previous : current;
        for (std::size_t j = 0; j < term.size() && j < power.size(); ++j) power[j] += c[k] * term[j];
        if (k >= 1) {
            std::vector<double> next(current.size() + 1, 0.);
            for (std::size_t j = 0; j < current.size(); ++j) next[j + 1] += 2 * current[j];
            for (std::size_t j = 0; j < previous.size(); ++j) next[j] -= previous[j];
            previous = std::move(current);
            current = std::move(next);
        }
    }
    return power;
}

std::vector<double> power_to_chebyshev(std::vector<double> power) {
    std::vector<double> c(power.size(), 0.);
    for (std::size_t k = power.size(); k-- > 0;) {
        std::vector<double> unit(k + 1, 0.);
        unit[k] = 1.;
        const auto basis = chebyshev_to_power(unit);
        c[k] = power[k] / basis[k];
        for (std::size_t j = 0; j <= k; ++j) power[j] -= c[k] * basis[j];
    }
    return c;
}

// A power series in u expressed in t, where u = alpha t + beta.
std::vector<double> substitute(const std::vector<double>& power, double alpha, double beta) {
    std::vector<double> out(power.size(), 0.);
    std::vector<double> term{1.};  // (alpha t + beta)^k
    for (std::size_t k = 0; k < power.size(); ++k) {
        for (std::size_t j = 0; j < term.size(); ++j) out[j] += power[k] * term[j];
        std::vector<double> next(term.size() + 1, 0.);
        for (std::size_t j = 0; j < term.size(); ++j) {
            next[j] += beta * term[j];
            next[j + 1] += alpha * term[j];
        }
        term = std::move(next);
    }
    return out;
}

// GSAS-II's chebyschev-1 background, which runs from the first to the last fitted point. Edi's Chebyshev series on
// its own interval and its polynomial about an origin are the same polynomial in another basis, so the change is
// exact and keeps the free directions when every term is free.
Object background(const BraggPdExperiment& experiment, const std::vector<double>& x, const Range& range) {
    const auto name = experiment.name.value() + ": ";
    if (experiment.background_type == "line-segment") {
        unsupported(name + "a line-segment background is not written to GSAS-II yet");
    }
    if (experiment.background_terms.empty()) unsupported(name + "the background has no terms");
    int top = 0;
    std::size_t free_terms = 0;
    for (const auto& term : experiment.background_terms) {
        top = std::max(top, term->order.get());
        if (term->order.get() < 0) unsupported(name + "a background term has a negative order");
        if (term->coef.free.get()) ++free_terms;
    }
    std::vector<double> coefficients(static_cast<std::size_t>(top) + 1, 0.);
    for (const auto& term : experiment.background_terms) {
        coefficients[static_cast<std::size_t>(term->order.get())] += term->coef.value.get();
    }
    if (free_terms != 0 && free_terms != coefficients.size()) {
        unsupported(name + "GSAS-II refines every background term or none; free all of them, orders 0 to " +
                    std::to_string(top) + ", or none");
    }
    // GSAS-II's series runs over the points it slices for the fit, from the first at or above the lower limit to
    // the first at or above the upper one (GSASIIstrMath.errRefine). With the limit halfway past the last kept point
    // that is the next point, which the limit then masks out of the fit.
    const double a = x[range.first];
    const auto past = std::lower_bound(x.begin(), x.end(), range.high);
    const double b = past == x.end() ? x.back() : *past;
    if (!(b > a)) unsupported(name + "the fitted range holds one point");
    std::vector<double> power;  // in x, as a series in t with x = (a + b)/2 + (b - a) t/2
    if (experiment.background_type == "chebyshev") {
        const double low = experiment.background_x_min.value_or(a);
        const double high = experiment.background_x_max.value_or(b);
        if (!(high > low)) unsupported(name + "the Chebyshev interval is empty");
        // u = (2x - low - high)/(high - low)
        const double alpha = (b - a) / (high - low);
        const double beta = (a + b - low - high) / (high - low);
        power = substitute(chebyshev_to_power(coefficients), alpha, beta);
    } else if (experiment.background_type == "polynomial") {
        const double origin = experiment.background_origin.value_or(0.);
        if (origin == 0.) unsupported(name + "the polynomial background has no origin");
        // u = x/origin - 1
        const double alpha = (b - a) / (2 * origin);
        const double beta = (a + b) / (2 * origin) - 1;
        power = substitute(coefficients, alpha, beta);
    } else {
        unsupported(name + "background " + experiment.background_type);
    }
    const auto chebyshev = power_to_chebyshev(power);
    List terms{{"chebyschev-1", free_terms != 0, static_cast<int>(chebyshev.size())}};
    for (const double c : chebyshev) terms.items.emplace_back(c);
    Dict extra{{{"nDebye", 0},
                {"debyeTerms", List{}},
                {"nPeaks", 0},
                {"peaksList", List{}},
                {"background PWDR", List{{"", 1.0, false}}}}};
    return List{{std::move(terms), std::move(extra)}};
}

struct Pattern {
    const BraggPdExperiment* model = nullptr;
    std::string name;  // "PWDR <name>"
    std::int64_t id = 0;
    bool tof = false;
    bool xray = false;
    double polarization_factor = 1.;  // n of the X-ray polarisation, carried by the scale
};

Dict instrument_cw(const BraggPdExperiment& experiment, Pattern& pattern) {
    const auto name = experiment.name.value() + ": ";
    const auto& peak = experiment.peak;
    const auto& instrument = experiment.instrument;
    const auto type = peak.type.value_or("cwl_tch_pseudo_voigt");
    if (type != "cwl_tch_pseudo_voigt" && type != "cwl_tch_pseudo_voigt_fcj") {
        unsupported(name + "GSAS-II's constant-wavelength profile is the TCH pseudo-Voigt, not " + type);
    }
    if (peak.resolution_kind == "table" || peak.gauss_law == "two_theta" || peak.lorentz_law == "two_theta") {
        unsupported(name + "GSAS-II has no width table or width law in 2θ");
    }
    // FWHM² in deg² to GSAS-II's variance in centidegrees².
    const double gauss = 10'000. / (8 * std::numbers::ln2);
    const auto gaussian = [&](const OptionalParameter& p) { return triple(value(p) * gauss, is_free(p)); };
    const auto lorentzian = [&](const OptionalParameter& p) { return triple(value(p) * 100., is_free(p)); };

    // GSAS-II has one aperture sum, S/L + D/L.
    const double s = value(peak.asym_fcj_1), d = value(peak.asym_fcj_2);
    const bool s_free = is_free(peak.asym_fcj_1), d_free = is_free(peak.asym_fcj_2);
    if (s_free != d_free || (s_free && s != d) || (!s_free && s != d)) {
        unsupported(name + "GSAS-II has one axial aperture: S/L and D/L must be equal, and both fixed or both free");
    }
    if (s_free && s + d < 0.002) unsupported(name + "a free S/L + D/L below GSAS-II's floor of 0.002");

    const std::string mode = pattern.xray ? "PXC" : "PNC";
    Dict out{{{"Type", List{{mode, mode, false}}}, {"Bank", triple(1., false)}}};
    const double first = value(instrument.setup_wavelength);
    const double second = value(instrument.setup_wavelength_2);
    const double ratio = value(instrument.setup_wavelength_2_to_1_ratio);
    if (!(first > 0.)) unsupported(name + "the wavelength must be positive");
    if (second != 0. && ratio != 0.) {
        if (!pattern.xray) unsupported(name + "a neutron pattern has one wavelength");
        out.items.emplace_back("Lam1", triple(first, is_free(instrument.setup_wavelength)));
        out.items.emplace_back("Lam2", triple(second, is_free(instrument.setup_wavelength_2)));
        out.items.emplace_back("I(L2)/I(L1)", triple(ratio, is_free(instrument.setup_wavelength_2_to_1_ratio)));
    } else {
        out.items.emplace_back("Lam", triple(first, is_free(instrument.setup_wavelength)));
    }
    const auto& zero = instrument.calib_twotheta_offset;
    out.items.emplace_back("Zero", triple(value(zero), is_free(zero)));
    if (pattern.xray) {
        // P = 1 - K + K cos²2θm cos²2θ is n (p + (1 - p) cos²2θ) with GSAS-II's p at azimuth 0.
        const double k = value(instrument.setup_polarization_coefficient);
        const double c = std::pow(std::cos(radians(value(instrument.setup_monochromator_twotheta))), 2);
        if (is_free(instrument.setup_monochromator_twotheta)) {
            unsupported(name + "GSAS-II has no monochromator angle to refine");
        }
        if (is_free(instrument.setup_polarization_coefficient) && c != 1.) {
            unsupported(name + "a free polarisation needs a monochromator angle of 0 in GSAS-II");
        }
        const double n = 1 - k + k * c;
        if (!(n > 0.)) unsupported(name + "the polarisation leaves no intensity");
        pattern.polarization_factor = n;
        out.items.emplace_back("Polariz.", triple((1 - k) / n, is_free(instrument.setup_polarization_coefficient)));
        out.items.emplace_back("Azimuth", triple(0., false));
    }
    out.items.emplace_back("U", gaussian(peak.broad_gauss_u));
    out.items.emplace_back("V", gaussian(peak.broad_gauss_v));
    out.items.emplace_back("W", gaussian(peak.broad_gauss_w));
    // GSAS-II's X goes with 1/cos θ and its Y with tan θ: edi's y and x.
    out.items.emplace_back("X", lorentzian(peak.broad_lorentz_y));
    out.items.emplace_back("Y", lorentzian(peak.broad_lorentz_x));
    out.items.emplace_back("Z", lorentzian(peak.broad_lorentz_z));
    out.items.emplace_back("SH/L", triple(s + d, s_free));
    return out;
}

Dict instrument_tof(const BraggPdExperiment& experiment, std::size_t bank) {
    const auto name = experiment.name.value() + ": ";
    const auto& peak = experiment.peak;
    const auto& instrument = experiment.instrument;
    const auto type = peak.type.value_or("tof_jorgensen");
    if (type != "tof_jorgensen_von_dreele") {
        unsupported(name + "GSAS-II's time-of-flight profile is Jorgensen-Von Dreele, not " + type);
    }
    if (instrument.calib_d_to_tof_law == "crossover") unsupported(name + "GSAS-II has no crossover calibration");
    if (peak.resolution_kind == "table") unsupported(name + "GSAS-II has no width table");
    if (instrument.calib_d_to_tof_reciprocal.value.get() != 0. || instrument.calib_d_to_tof_reciprocal.free.get()) {
        unsupported(name + "GSAS-II's reciprocal term difB is not written");
    }
    if (peak.rise_alpha_0.value.get() != 0. || peak.rise_alpha_0.free.get()) {
        unsupported(name + "GSAS-II's rise has no constant term alpha_0");
    }
    const auto one = [](const Parameter& p) { return triple(p.value.get(), p.free.get()); };
    const double difc = instrument.calib_d_to_tof_linear.value.get();
    const double angle = std::abs(instrument.setup_twotheta_bank.value.get());
    if (!(difc > 0.) || !(angle > 0.)) unsupported(name + "the bank needs a positive difC and angle");
    // L = difC/(505.632 sin θ) in metres, GSAS-II's own relation.
    const double path = difc / (505.632 * std::sin(radians(angle / 2)));
    return Dict{{{"Type", List{{"PNT", "PNT", false}}},
                 {"Bank", triple(static_cast<double>(bank), false)},
                 {"fltPath", triple(path, false)},
                 {"2-theta", triple(angle, false)},
                 {"Zero", one(instrument.calib_d_to_tof_offset)},
                 {"difC", one(instrument.calib_d_to_tof_linear)},
                 {"difA", one(instrument.calib_d_to_tof_quadratic)},
                 {"difB", triple(0., false)},
                 {"alpha", one(peak.rise_alpha_1)},
                 {"beta-0", one(peak.decay_beta_0)},
                 {"beta-1", one(peak.decay_beta_1)},
                 {"beta-q", triple(0., false)},
                 {"sig-0", one(peak.broad_gauss_sigma_0)},
                 {"sig-1", one(peak.broad_gauss_sigma_1)},
                 {"sig-2", one(peak.broad_gauss_sigma_2)},
                 {"sig-q", triple(0., false)},
                 {"Z", one(peak.broad_lorentz_gamma_0)},
                 {"X", one(peak.broad_lorentz_gamma_1)},
                 {"Y", one(peak.broad_lorentz_gamma_2)},
                 {"Azimuth", triple(0., false)}}};
}

// GSAS-II's default goniometer radius; the displacements are written in µm at this radius.
constexpr double kRadius = 200.;

Dict sample(const BraggPdExperiment& experiment, const Pattern& pattern, double scale, bool scale_free) {
    const auto& instrument = experiment.instrument;
    // edi's shifts are in degrees at 2θ = 0 of cos θ and sin 2θ; GSAS-II's in µm: µm = -deg π R / 0.18.
    const auto shift = [&](const OptionalParameter& p) {
        return pair(-value(p) * std::numbers::pi * kRadius / 0.18, is_free(p));
    };
    return Dict{{{"InstrName", ""},
                 {"ranId", pattern.id},
                 {"Scale", pair(scale, scale_free)},
                 {"Type", "Debye-Scherrer"},
                 {"Absorption", pair(0., false)},
                 {"DisplaceX", pattern.tof ? pair(0., false) : shift(instrument.calib_sample_displacement)},
                 {"DisplaceY", pattern.tof ? pair(0., false) : shift(instrument.calib_sample_transparency)},
                 {"Temperature", 300.},
                 {"Pressure", 0.1},
                 {"Time", 0.},
                 {"FreePrm1", 0.},
                 {"FreePrm2", 0.},
                 {"FreePrm3", 0.},
                 {"Gonio. radius", kRadius},
                 {"Omega", 0.},
                 {"Chi", 0.},
                 {"Phi", 0.},
                 {"Azimuth", 0.}}};
}

Array column(const std::vector<double>& values) { return Array{"f8", {values.size()}, values, std::nullopt}; }

const LinkedStructure* link_for(const BraggPdExperiment& experiment, const Structure& structure) {
    for (const auto& link : experiment.linked_structures) {
        if (link->enabled.get() && link->structure_id.value() == structure.name.value()) return link.get();
    }
    return nullptr;
}

void require_unbroadened(const BraggPdExperiment& experiment, const Structure& structure) {
    for (const auto& broadening : experiment.sample_broadening) {
        if (broadening->structure_id.value() != structure.name.value()) continue;
        for (const Parameter* p : broadening->parameters()) {
            if (p == &broadening->size_mixing || p == &broadening->strain_mixing) continue;
            if (p->value.get() != 0. || p->free.get()) {
                unsupported(experiment.name.value() + ": " + structure.name.value() +
                            ": size and strain broadening are not written to GSAS-II yet");
            }
        }
    }
}

// GSAS-II's per phase and histogram record, with the size and strain of a phase without sample broadening: a size
// of 10⁶ µm, which leaves a width far below GSAS-II's own floor, and no strain.
Dict phase_histogram(const Pattern& pattern, const PhaseTables& tables, double scale, bool scale_free) {
    List mustrain_values, mustrain_flags, strain_values, strain_flags;
    for (std::size_t i = 0; i < tables.mustrain_terms; ++i) {
        mustrain_values.items.emplace_back(0.01);
        mustrain_flags.items.emplace_back(false);
    }
    for (std::size_t i = 0; i < tables.hstrain_terms; ++i) {
        strain_values.items.emplace_back(0.);
        strain_flags.items.emplace_back(false);
    }
    const auto falses = [](int n) {
        List out;
        for (int i = 0; i < n; ++i) out.items.emplace_back(false);
        return out;
    };
    const std::string mode = pattern.tof ? "PNT" : pattern.xray ? "PXC" : "PNC";
    return Dict{{{"Histogram", pattern.name},
                 {"Show", false},
                 {"Scale", pair(scale, scale_free)},
                 {"Type", mode},
                 {"Pref.Ori.", List{{"MD", 1.0, false, List{{0, 0, 1}}, 0, Dict{}, List{}, 0.1}}},
                 {"Size", List{{"isotropic", List{{1.e6, 1.e6, 1.}}, falses(3), List{{0, 0, 1}},
                                List{{1., 1., 1., 0., 0., 0.}}, falses(6)}}},
                 {"Mustrain", List{{"isotropic", List{{0., 0., 1.}}, falses(3), List{{0, 0, 1}},
                                    std::move(mustrain_values), std::move(mustrain_flags)}}},
                 {"HStrain", List{{std::move(strain_values), std::move(strain_flags)}}},
                 {"Extinction", pair(0., false)},
                 {"Babinet", Dict{{{"BabA", pair(0., false)}, {"BabU", pair(0., false)}}}},
                 {"Use", true},
                 {"LeBail", false},
                 {"hId", pattern.id}}};
}

// One site as GSAS-II's atom row: name, type, refine flags, x y z, occupancy, site symmetry, multiplicity, I or A,
// Uiso, U11 U22 U33 U12 U13 U23 and the random id. Displacements are U in Å².
List atom_row(const Structure& structure, const AtomSite& site, const Site& symmetry, const std::string& symbol,
              std::int64_t id) {
    const auto name = structure.name.value() + ": " + site.id.value() + ": ";
    const std::string kind = site.adp_type.value();
    const double to_u = kind.front() == 'B' ? 1. / (8 * std::numbers::pi * std::numbers::pi) : 1.;
    const AtomSiteAniso* tensor = nullptr;
    for (const auto& row : structure.atom_site_aniso) {
        if (row->id.value() == site.id.value()) tensor = row.get();
    }
    const bool anisotropic = kind == "Uani" || kind == "Bani";
    if (kind != "Uiso" && kind != "Biso" && !anisotropic) unsupported(name + "displacement type " + kind);
    if (anisotropic && tensor == nullptr) unsupported(name + "the anisotropic displacements are missing");

    // GSAS-II's X refines every direction the site symmetry leaves free, so edi's free coordinates must be all of
    // them or none.
    const int moving = int{site.fract_x.free.get()} + int{site.fract_y.free.get()} + int{site.fract_z.free.get()};
    if (moving != 0 && moving != symmetry.free_directions) {
        unsupported(name + "GSAS-II refines all " + std::to_string(symmetry.free_directions) +
                    " free coordinates of this site or none; free them all or fix them");
    }
    std::string flags;
    if (site.occupancy.free.get()) flags += 'F';
    if (moving != 0) flags += 'X';
    bool u = !anisotropic && site.adp_iso.free.get();
    std::vector<double> uij(6, 0.);
    if (anisotropic) {
        auto& t = const_cast<AtomSiteAniso&>(*tensor);
        const auto components = t.parameters();
        for (std::size_t i = 0; i < 6; ++i) {
            uij[i] = components[i]->value.get() * to_u;
            if (components[i]->free.get()) u = true;
        }
    }
    if (u) flags += 'U';
    List row{{site.id.value(), symbol, flags, site.fract_x.value.get(), site.fract_y.value.get(),
              site.fract_z.value.get(), site.occupancy.value.get(), symmetry.code, symmetry.multiplicity,
              anisotropic ? "A" : "I", anisotropic ? 0. : site.adp_iso.value.get() * to_u}};
    for (const double v : uij) row.items.emplace_back(v);
    row.items.emplace_back(id);
    return row;
}

// The entries GSAS-II's SetupGeneral adds to a phase's General record from its atoms and the element table, in its
// order and with its sums (F000X uses the atomic number of the last new element, as GSAS-II does).
void add_element_records(Dict& general, const Structure& structure, const PhaseTables& tables) {
    const auto& elements = gsas_ii_tables().at("elements");
    List types, bond, angle, vdw, mass, colour;
    Dict isotopes, isotope;
    std::vector<std::string> order;
    std::map<std::string, double> counts;
    double z = 0.;
    for (std::size_t i = 0; i < structure.atom_sites.size(); ++i) {
        const auto& symbol = tables.symbols[i];
        const double n = structure.atom_sites[i]->occupancy.value.get() * tables.sites[i].multiplicity;
        if (counts.contains(symbol)) {
            counts[symbol] += n;
            continue;
        }
        const auto& info = elements.at(symbol);
        order.push_back(symbol);
        counts[symbol] = n;
        types.items.emplace_back(symbol);
        z = info.at("Z").number("Z");
        isotopes.items.emplace_back(symbol, pickled(info.at("Isotopes")));
        const auto& known = info.at("Isotopes").object("Isotopes");
        const bool natural =
            std::any_of(known.begin(), known.end(), [](const auto& k) { return k.first == "Nat. Abund."; });
        if (known.empty()) unsupported(structure.name.value() + ": GSAS-II lists no isotope of " + symbol);
        isotope.items.emplace_back(symbol, natural ? std::string("Nat. Abund.") : known.back().first);
        bond.items.emplace_back(pickled(info.at("Drad")));
        angle.items.emplace_back(pickled(info.at("Arad")));
        vdw.items.emplace_back(pickled(info.at("Vdrad")));
        mass.items.emplace_back(pickled(info.at("Mass")));
        colour.items.emplace_back(Tuple{std::get<List>(pickled(info.at("Color")).value).items});
    }
    double f000x = 0., f000n = 0., f000e = 0., total = 0.;
    Dict atoms;
    for (std::size_t i = 0; i < order.size(); ++i) {
        const auto& symbol = order[i];
        const auto& info = elements.at(symbol);
        const auto& chosen = std::get<std::string>(isotope.items[i].second.value);
        const double n = counts[symbol];
        atoms.items.emplace_back(symbol, n);
        f000x += n * z;
        f000n += n * info.at("Isotopes").at(chosen).at("SL").array("SL").at(0).number("SL");
        const auto& light = symbol == "D" || symbol == "T" ? elements.at("H") : info;
        f000e += n * light.at("f_e0").number("f_e0");
        total += n * info.at("Mass").number("Mass");
    }
    const auto add = [&](const char* key, Object item) { general.items.emplace_back(key, std::move(item)); };
    add("AtomTypes", std::move(types));
    add("Isotopes", std::move(isotopes));
    add("Isotope", std::move(isotope));
    add("POhkl", List{{0, 0, 1}});
    add("Map", Dict{{{"MapType", ""},
                     {"RefList", ""},
                     {"GridStep", 0.25},
                     {"Show bonds", true},
                     {"rho", List{}},
                     {"rhoMax", 0.},
                     {"mapSize", 4.0},
                     {"cutOff", 50.},
                     {"Flip", false}}});
    add("Flip", Dict{{{"RefList", ""},
                      {"GridStep", 0.25},
                      {"Norm element", "None"},
                      {"k-factor", 0.1},
                      {"k-Max", 20.},
                      {"testHKL", List{{List{{0, 0, 2}}, List{{2, 0, 0}}, List{{1, 1, 1}}, List{{0, 2, 0}},
                                        List{{1, 2, 3}}}}}}});
    add("doPawley", false);
    add("Pawley dmax", 100.0);
    add("Pawley neg wt", 0.0);
    add("3Dproj", "");
    add("doDysnomia", false);
    add("MCSA controls", Dict{{{"Data source", ""},
                               {"Annealing", List{{0.7, 0.1, 250}}},
                               {"dmin", 2.8},
                               {"Algorithm", "log"},
                               {"fast parms", List{{0.8, 0.6}}},
                               {"log slope", 0.9},
                               {"Cycles", 1},
                               {"Results", List{}},
                               {"newDmin", true}}});
    add("Super", 0);
    add("HydIds", Dict{});
    add("Compare", Dict{{{"Oatoms", ""},
                         {"Tatoms", ""},
                         {"Tilts", Dict{{{"Otilts", List{}}, {"Ttilts", List{}}}}},
                         {"Bonds", Dict{{{"Obonds", List{}}, {"Tbonds", List{}}}}},
                         {"Vects", Dict{{{"Ovec", List{}}, {"Tvec", List{}}}}},
                         {"dVects", Dict{{{"Ovec", List{}}, {"Tvec", List{}}}}},
                         {"Sampling", 1.0}}});
    add("SpnIds", Dict{});
    add("NoAtoms", std::move(atoms));
    add("BondRadii", std::move(bond));
    add("AngleRadii", std::move(angle));
    add("vdWRadii", std::move(vdw));
    add("AtomMass", std::move(mass));
    add("Color", std::move(colour));
    add("Mydir", nullptr);
    if (!order.empty()) add("Z", static_cast<long long>(z));
    add("F000X", f000x);
    add("F000N", f000n);
    add("F000E", f000e);
    add("Mass", std::max(total, 1.0));
}

// GSAS-II refines the cell with one flag, every value its symmetry leaves free, so edi's free cell values must be all
// of the independent ones or none.
bool cell_refined(const Structure& structure, const PhaseTables& tables) {
    const auto& cell = structure.cell;
    const std::array<const Parameter*, 6> values{&cell.length_a, &cell.length_b, &cell.length_c,
                                                 &cell.angle_alpha, &cell.angle_beta, &cell.angle_gamma};
    std::size_t independent = 0, moving = 0;
    for (std::size_t i = 0; i < 6; ++i) {
        if (!tables.cell.is_independent(i)) continue;
        ++independent;
        if (values[i]->free.get()) ++moving;
    }
    if (moving != 0 && moving != independent) {
        unsupported(structure.name.value() + ": GSAS-II refines all " + std::to_string(independent) +
                    " independent cell values or none; free them all or fix them");
    }
    return moving != 0;
}

Dict phase_record(const Structure& structure, const PhaseTables& tables, Dict histograms, std::int64_t id,
                  Ids& ids) {
    const auto& cell = structure.cell;
    List atoms;
    for (std::size_t i = 0; i < structure.atom_sites.size(); ++i) {
        atoms.items.emplace_back(
            atom_row(structure, *structure.atom_sites[i], tables.sites.at(i), tables.symbols.at(i), ids.take()));
    }
    Dict general{{{"Name", structure.name.value()},
                  {"Type", "nuclear"},
                  {"Modulated", false},
                  {"AtomPtrs", List{{3, 1, 7, 9}}},
                  {"SGData", tables.space_group},
                  {"Cell", List{{cell_refined(structure, tables), cell.length_a.value.get(), cell.length_b.value.get(),
                                 cell.length_c.value.get(), cell.angle_alpha.value.get(), cell.angle_beta.value.get(),
                                 cell.angle_gamma.value.get(), cell_volume(cell)}}},
                  {"Pawley dmin", 1.0},
                  {"Data plot type", "None"},
                  {"SH Texture", Dict{{{"Order", 0},
                                       {"Model", "cylindrical"},
                                       {"Sample omega", pair(0., false)},
                                       {"Sample chi", pair(0., false)},
                                       {"Sample phi", pair(0., false)},
                                       {"SH Coeff", List{{false, Dict{}}}},
                                       {"SHShow", false},
                                       {"PFhkl", List{{0, 0, 1}}},
                                       {"PFxyz", List{{0, 0, 1}}},
                                       {"PlotType", "Pole figure"},
                                       {"Penalty", List{{List{{""}}, 0.1, false, 1.0}}}}}}}};
    add_element_records(general, structure, tables);
    return Dict{{{"ranId", id},
                 {"General", std::move(general)},
                 {"Atoms", std::move(atoms)},
                 {"Drawing", Dict{}},
                 {"Histograms", std::move(histograms)},
                 {"Pawley ref", List{}},
                 {"RBModels", Dict{}}}};
}

std::vector<TreeItem> project_tree(const Project& project, program_export::Notes& notes) {
    if (project.experiments.empty() || project.structures.empty() || project.sequential_fit.declared()) {
        unsupported("expected a project with measured powder patterns and at least one structure");
    }
    Ids ids;
    std::vector<TreeItem> tree;
    tree.push_back({"Notebook", List{{""}}, {}});
    tree.push_back({"Controls",
                    Dict{{{"deriv type", "analytic Hessian"},
                          {"min dM/M", 0.001},
                          {"shift factor", 1.},
                          {"max cyc", 3},
                          {"F**2", false},
                          {"SVDtol", 1.e-6},
                          {"UsrReject", Dict{{{"minF/sig", 0.},
                                              {"MinExt", 0.01},
                                              {"MaxDF/F", 100.},
                                              {"MaxD", 500.},
                                              {"MinD", 0.05}}}},
                          {"Copy2Next", false},
                          {"Reverse Seq", false},
                          {"HatomFix", false},
                          {"Author", "no name"},
                          {"newLeBail", false},
                          {"FreePrm1", "Sample humidity (%)"},
                          {"FreePrm2", "Sample voltage (V)"},
                          {"FreePrm3", "Applied load (MN)"},
                          {"ShowCell", false}}},
                    {}});
    tree.push_back({"Covariance", Dict{}, {}});
    tree.push_back({"Constraints",
                    Dict{{{"Hist", List{}},
                          {"HAP", List{}},
                          {"Phase", List{}},
                          {"Global", List{}},
                          {"_seqmode", "auto-wildcard"},
                          {"_seqhist", 0}}},
                    {}});
    tree.push_back({"Restraints", Dict{}, {}});
    tree.push_back({"Rigid bodies",
                    Dict{{{"Vector", Dict{{{"AtInfo", Dict{}}}}},
                          {"Residue", Dict{{{"AtInfo", Dict{}}}}},
                          {"Spin", Dict{}},
                          {"RBIds", Dict{{{"Vector", List{}}, {"Residue", List{}}, {"Spin", List{}}}}}}},
                    {}});

    std::vector<Pattern> patterns;
    for (const auto& experiment : project.experiments) {
        const auto name = experiment->name.value() + ": ";
        if (experiment->experiment_type.effective_sample_form() != SampleFormEnum::POWDER ||
            experiment->experiment_type.effective_scattering_type() != ScatteringTypeEnum::BRAGG ||
            !experiment->data || experiment->calculation_only) {
            unsupported(name + "GSAS-II takes measured powder diffraction patterns");
        }
        Pattern pattern{experiment.get(), "PWDR " + experiment->name.value(), ids.take(),
                        experiment->effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT,
                        experiment->experiment_type.effective_radiation_probe() == RadiationProbeEnum::XRAY};
        if (pattern.tof && pattern.xray) unsupported(name + "GSAS-II has no time-of-flight X-ray pattern");
        if (experiment->absorption.type.value_or("none") != "none") {
            unsupported(name + "absorption is not written to GSAS-II");
        }
        for (const OptionalParameter* correction : instrument_corrections(*experiment)) {
            if (value(*correction) != 0. || is_free(*correction)) {
                unsupported(name + "GSAS-II has no place for the instrument's correction terms");
            }
        }
        if (!experiment->preferred_orientation.empty()) {
            unsupported(name + "preferred orientation is not written to GSAS-II");
        }
        patterns.push_back(pattern);
    }

    std::vector<PhaseTables> tables;
    const bool neutrons = std::any_of(patterns.begin(), patterns.end(), [](const Pattern& p) { return !p.xray; });
    for (const auto& structure : project.structures) {
        // GSAS-II calculates with its own scattering tables; a length the project sets itself has no place there.
        if (neutrons && !structure->scattering_lengths_fm.empty()) {
            unsupported(structure->name.value() + ": GSAS-II uses its own neutron scattering lengths; remove the "
                        "structure's own lengths to export it");
        }
        tables.push_back(gsas_tables(*structure));
    }

    std::vector<Dict> phase_histograms(project.structures.size());
    for (std::size_t n = 0; n < patterns.size(); ++n) {
        auto& pattern = patterns[n];
        const auto& experiment = *pattern.model;
        const auto name = experiment.name.value() + ": ";
        const auto& data = *experiment.data;
        const auto& x = data.axis();
        const auto& y = data.intensity_meas.get();
        const auto& sigma = data.intensity_meas_su.get();
        if (x.size() < 2 || y.size() != x.size() || sigma.size() != x.size()) {
            unsupported(name + "the pattern needs points with intensities and their s.u.s");
        }
        std::vector<double> weight(x.size()), zeros(x.size(), 0.);
        for (std::size_t i = 0; i < x.size(); ++i) {
            if (!std::isfinite(x[i]) || (i > 0 && x[i] <= x[i - 1]) || !std::isfinite(y[i]) ||
                !std::isfinite(sigma[i]) || sigma[i] <= 0.) {
                unsupported(name + "the points must increase and every s.u. be positive");
            }
            weight[i] = 1. / (sigma[i] * sigma[i]);
        }
        const auto instrument = pattern.tof ? instrument_tof(experiment, n + 1) : instrument_cw(experiment, pattern);
        const auto range = fitted_range(x, experiment);

        // The scale: one phase keeps the histogram's, several phases each their own. GSAS-II divides by the cell
        // volume, and by 100 at constant wavelength.
        std::vector<std::pair<std::size_t, const LinkedStructure*>> links;
        for (std::size_t p = 0; p < project.structures.size(); ++p) {
            if (const auto* link = link_for(experiment, *project.structures[p])) links.emplace_back(p, link);
        }
        if (links.empty()) unsupported(name + "no enabled phase");
        double histogram_scale = 1.;
        bool histogram_free = false;
        for (const auto& [p, link] : links) {
            const auto& structure = *project.structures[p];
            require_unbroadened(experiment, structure);
            if (link->has_extinction()) unsupported(name + structure.name.value() + ": extinction");
            if (!link->scale.free.get() && cell_free(structure.cell)) {
                unsupported(name + structure.name.value() +
                            ": GSAS-II's scale carries the cell volume, so a fixed scale needs a fixed cell");
            }
            const double scale = link->scale.value.get() * cell_volume(structure.cell) * (pattern.tof ? 1. : 100.) *
                                 pattern.polarization_factor;
            double phase_scale = 1.;
            bool phase_free = false;
            if (links.size() == 1) {
                histogram_scale = scale;
                histogram_free = link->scale.free.get();
            } else {
                phase_scale = scale;
                phase_free = link->scale.free.get();
            }
            phase_histograms[p].items.emplace_back(pattern.name,
                                                   phase_histogram(pattern, tables[p], phase_scale, phase_free));
        }

        List limits{{List{{x.front(), x.back()}}, List{{range.low, range.high}}}};
        for (const auto& [a, b] : range.excluded) limits.items.emplace_back(List{{a, b}});
        Dict reflections;
        for (const auto& [p, link] : links) reflections.items.emplace_back(project.structures[p]->name.value(), Dict{});
        const double ymin = *std::min_element(y.begin(), y.end());
        const double ymax = *std::max_element(y.begin(), y.end());
        Dict values{{{"wtFactor", experiment.dataset_weight},
                     {"Dummy", false},
                     {"ranId", pattern.id},
                     {"Offset", List{{0., 0.}}},
                     {"delOffset", 0.02 * ymax},
                     {"refOffset", -0.1 * ymax},
                     {"refDelt", 0.1 * ymax},
                     {"Yminmax", List{{ymin, ymax}}}}};
        List points{{column(x), column(y), column(weight), column(zeros), column(zeros), column(zeros)}};
        tree.push_back({pattern.name,
                        List{{std::move(values), std::move(points), pattern.name}},
                        {{"Comments", List{}},
                         {"Limits", std::move(limits)},
                         {"Background", background(experiment, x, range)},
                         {"Instrument Parameters", List{{instrument, Dict{}}}},
                         {"Sample Parameters", sample(experiment, pattern, histogram_scale, histogram_free)},
                         {"Peak List", Dict{{{"peaks", List{}}, {"sigDict", Dict{}}}}},
                         {"Index Peak List", List{{List{}, List{}}}},
                         {"Unit Cells List", List{}},
                         {"Reflection Lists", std::move(reflections)}}});
    }

    TreeItem phases{"Phases", Object{}, {}};
    for (std::size_t p = 0; p < project.structures.size(); ++p) {
        const auto& structure = *project.structures[p];
        phases.children.emplace_back(structure.name.value(), phase_record(structure, tables[p],
                                                                          std::move(phase_histograms[p]), ids.take(),
                                                                          ids));
    }
    tree.push_back(std::move(phases));
    notes.converted.push_back("The background is GSAS-II's Chebyshev series over the fitted range, the same curve "
                              "in GSAS-II's basis.");
    notes.converted.push_back("Displacements are written as U in Å², widths in GSAS-II's centidegree units and the "
                              "scale with the cell volume GSAS-II divides by.");
    return tree;
}

}  // namespace

std::string export_gsas_ii_project(const Project& source, const std::string& directory, bool fixed) {
    const Project project = fixed ? program_export::all_fixed(source) : source;
    program_export::Notes notes;
    const auto tree = project_tree(project, notes);
    return program_export::publish("gsas-ii", directory, "project.gpx", [&](const fs::path& folder) {
        std::ofstream out(folder / "project.gpx", std::ios::binary);
        out << gpx::out::project_file(tree);
        out.close();
        if (!out) unsupported("could not write project.gpx");
        notes.write(folder, "GSAS-II", project);
        program_export::write_fit_results(project, folder, "project.gpx", "GSAS-II");
    });
}

}  // namespace edi
