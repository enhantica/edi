// SPDX-License-Identifier: BSD-3-Clause
#include "gsas_export.hpp"

#include "edi/instrument_file.hpp"
#include "edi/io.hpp"
#include "edi/symmetry.hpp"
#include "fullprof_project_io.hpp"
#include "gpx_writer.hpp"
#include "identity_bridge.hpp"
#include "json.hpp"
#include "program_export.hpp"
#include "crysta/broadening_bases.hpp"
#include "crysta/cell_symmetry.hpp"
#include "crysta/magnetic.hpp"
#include "crysta/symmetry.hpp"
#include "crysta/tokens.hpp"
#include "miniz.h"
#include "joined_text.hpp"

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
#include <set>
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

}  // namespace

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

namespace {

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

Array float_array(const json::Value& value, const std::vector<std::size_t>& shape) {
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

using Matrix = std::array<std::array<double, 3>, 3>;

// The table's operators as rotation matrices and shifts.
std::vector<std::pair<Matrix, std::array<double, 3>>> operator_list(const json::Array& operators) {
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
    return ops;
}

// GSAS-II snaps x, y near 1/3, 2/3 or 2/3, 1/3 onto them in the trigonal and hexagonal groups.
void snap_to_thirds(const std::string& laue, std::array<double, 3>& x) {
    if (laue[0] == '3' || laue[0] == '6') {
        const double ix = std::nearbyint(x[0] * 3.), iy = std::nearbyint(x[1] * 3.);
        const auto close = [](double a, double b) { return std::abs(a - b) <= 2.e-4 + 1.e-5 * std::abs(b); };
        if (((ix == 1. && iy == 2.) || (ix == 2. && iy == 1.)) && close(ix / 3., x[0]) && close(iy / 3., x[1])) {
            x[0] = ix / 3.;
            x[1] = iy / 3.;
        }
    }
}

// GSAS-II's number of an operator, looked up by its packed matrix.
int operator_number(const json::Value& names, const Matrix& m, bool invert) {
    long long packed = 0;
    // GSASIIspc.PackRot: the matrix read column by column from the last, in base 3.
    for (std::size_t j = 3; j-- > 0;) {
        for (std::size_t k = 3; k-- > 0;) packed = packed * 3 + std::lround(m[k][j]);
    }
    packed *= invert ? -1 : 1;
    const auto& name = names.get(std::to_string(packed));
    if (name.is_null()) unsupported("an operator GSAS-II has no name for");
    return static_cast<int>(name.array("operator name")[1].number("operator number"));
}

// The number of directions every stabilizing rotation keeps: three less the rank of the stacked R - 1.
int kept_directions(const std::vector<Matrix>& stabilizer) {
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
    return 3 - rank;
}

Site site_symmetry(const json::Value& data, const std::array<double, 3>& xyz, const json::Value& tables) {
    const auto& operators = data.at("SGOps").array("SGOps");
    const auto& centres = data.at("SGCen").array("SGCen");
    const std::string laue = data.at("SGLaue").string("SGLaue");
    const bool inversion = data.at("SGInv").boolean("SGInv");
    const bool fixed = data.get("SGFixed").is_null() ? false : data.at("SGFixed").boolean("SGFixed");
    const bool gray = data.get("SGGray").is_null() ? false : data.at("SGGray").boolean("SGGray");
    const auto ops = operator_list(operators);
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
    snap_to_thirds(laue, x);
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
                const int number = operator_number(names, m, invert != 0);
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
    site.free_directions = kept_directions(stabilizer);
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
    const json::Value* entry = nullptr;  // the setting's table entry
    std::int64_t id = 0;                 // the phase's random id
    std::vector<std::int64_t> atom_ids;  // each site's random id
};

crysta::SpaceGroup resolved_group(const Structure& structure) {
    const std::string& code = structure.space_group.coord_system_code;
    return crysta::space_group_from_file(structure.space_group.name_h_m,
                                         code.empty() ? std::nullopt : std::optional<std::string>(code));
}

// GSAS-II's table entry of the setting with these operators, or null.
const json::Value* setting_entry(const crysta::SpaceGroup& group) {
    const auto& groups = gsas_ii_tables().at("space_groups").array("space_groups");
    static const std::map<std::string, std::size_t> by_signature = [&] {
        std::map<std::string, std::size_t> index;
        for (std::size_t i = 0; i < groups.size(); ++i) {
            index.emplace(groups[i].at("signature").string("signature"), i);
        }
        return index;
    }();
    const auto found = by_signature.find(operator_signature(group));
    return found == by_signature.end() ? nullptr : &groups[found->second];
}

PhaseTables gsas_tables(const Structure& structure) {
    const auto name = structure.name.value() + ": ";
    crysta::SpaceGroup group;
    try {
        group = resolved_group(structure);
    } catch (const std::exception& error) {
        unsupported(name + "space group: " + error.what());
    }
    const auto& tables = gsas_ii_tables();
    const json::Value* held = setting_entry(group);
    if (held == nullptr) {
        unsupported(name + "GSAS-II has no setting with the operators of " + structure.space_group.name_h_m.value() +
                    (structure.space_group.coord_system_code.value().empty()
                         ? std::string()
                         : " (" + structure.space_group.coord_system_code.value() + ")"));
    }
    const auto& entry = *held;
    const auto& data = entry.at("sgdata");
    PhaseTables out;
    out.entry = &entry;
    out.space_group = space_group_record(data);
    out.mustrain_terms = entry.at("mustrain_names").array("mustrain_names").size();
    out.hstrain_terms = entry.at("hstrain_names").array("hstrain_names").size();
    out.cell = crysta::cell_freedom(group);
    const auto& elements = tables.at("elements");
    for (const auto& site : structure.atom_sites) {
        out.sites.push_back(site_symmetry(
            data, {site->fract_x.value.get(), site->fract_y.value.get(), site->fract_z.value.get()}, tables));
        program_export::require_site_count(structure, *site, out.sites.back().multiplicity, "GSAS-II");
        // GSAS-II writes "Pb2+" as "Pb+2" and capitalises the element; one its table lacks is refused, not made
        // neutral.
        std::string symbol = program_export::ion_name(site->type_symbol.value());
        for (std::size_t i = 0; i < symbol.size(); ++i) {
            symbol[i] = static_cast<char>(i == 0 ? std::toupper(static_cast<unsigned char>(symbol[i]))
                                                 : std::tolower(static_cast<unsigned char>(symbol[i])));
        }
        const auto& info = elements.get(symbol);
        if (info.is_null()) unsupported(detail::joined({name, site->id.value(), ": GSAS-II has no element ", symbol}));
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

// GSAS-II's name for one of the project's values: its variable, the factor from EasyDiffraction's units, whether
// GSAS-II ties it by its shift (positions, dAx), so that a tie's offset stays in the start values, and the constraint
// group it belongs to.
struct Variable {
    Object phase;
    Object histogram;
    std::string name;
    Object atom;
    double factor = 1.;
    bool shift = false;
    std::string group;
};

Variable pattern_variable(std::int64_t histogram, std::string name, double factor = 1.) {
    return {nullptr, histogram, std::move(name), nullptr, factor, false, "Hist"};
}

// The project's ties: which values follow another, and GSAS-II's names for the values the file holds.
class Relations : public program_export::Ties {
public:
    // The file holds every structure, so every structure's ties count.
    explicit Relations(Project& project) : Ties(project, "GSAS-II", false, false) {}

    void name(const Parameter& p, Variable v) { names_.insert_or_assign(&p, std::move(v)); }
    void name(const OptionalParameter& p, Variable v) {
        if (p) name(*p, std::move(v));
    }
    // A value GSAS-II holds divided by a cell volume that moves: its GSAS-II value changes with the cell, so no
    // constant factor ties it to another.
    void on_moving_cell(const Parameter& p) { moving_cell_.insert(&p); }
    // A tie held inside one GSAS-II value, as SH/L holds S/L = D/L.
    void held(const Parameter& target) { held_.insert(&target); }
    void add(const std::string& group, List row) { rows_[group].items.emplace_back(std::move(row)); }
    // Two values GSAS-II keeps apart and edi holds as one: an equivalence with factor 1.
    void same(const std::string& group, Object phase_a, Object phase_b, const Object& histogram, const std::string& name,
              Object atom_a, Object atom_b) {
        add(group, List{{List{{1., variable_of({std::move(phase_a), histogram, name, std::move(atom_a), 1., false, ""})}},
                         List{{1., variable_of({std::move(phase_b), histogram, name, std::move(atom_b), 1., false, ""})}}, nullptr, nullptr,
                         "e"}});
    }
    // A second GSAS-II value for `p`, in phase `phase` on atom `atom`, as a magnetic phase repeats a nuclear site's
    // values: it follows what `p` follows, or `p` itself.
    void copy(const Parameter& p, Object phase, Object atom) {
        copies_.push_back({&p, std::move(phase), std::move(atom)});
    }
    // A value GSAS-II would refine and edi holds fixed.
    void hold(Object phase, const std::string& name, Object atom) {
        add("Phase",
            List{{List{{1., variable_of({std::move(phase), nullptr, name, std::move(atom), 1., false, ""})}}, nullptr, nullptr, "h"}});
    }

    // GSAS-II's Constraints record. A tie is an equivalence, which sets the follower from its source without an
    // offset (GSASIImapvars.Dict2Map); on positions it ties the shifts, so the start values keep the offset.
    Dict constraints() {
        for (const auto& relation : relations_) {
            if (held_.contains(relation.target)) continue;
            const auto target = names_.find(relation.target);
            const auto source = names_.find(relation.source);
            if (target == names_.end() || source == names_.end()) {
                unsupported(relation.name + " follows another value, and GSAS-II has no single value to tie it to; "
                                            "fix it, or remove the constraint, to export");
            }
            if (target->second.group != source->second.group) {
                unsupported(relation.name + " follows a value of another kind; GSAS-II ties a phase's values, a "
                                            "pattern's or a phase's in one pattern among themselves only");
            }
            if (moving_cell_.contains(relation.source) || moving_cell_.contains(relation.target)) {
                unsupported(relation.name + " is tied to a scale whose phase cell moves; GSAS-II's scale carries "
                                            "the cell volume, so the tie would change as the cell does");
            }
            if (target->second.shift != source->second.shift) {
                unsupported(relation.name + " ties a position to a value that is not a position; GSAS-II refines "
                                            "a position's shift, so the tie would not hold");
            }
            if (!target->second.shift && offset(relation) != 0.) {
                unsupported(relation.name + " follows its source with an offset, which a GSAS-II equivalence does "
                                            "not hold; fix it, or remove the offset, to export");
            }
            const double factor = relation.slope * target->second.factor / source->second.factor;
            const auto& group = target->second.group;
            rows_of_[relation.target] = {group, rows_[group].items.size(), 1.};
            rows_of_.try_emplace(relation.source, RowOf{group, rows_[group].items.size(), factor});
            add(group, List{{List{{factor, variable_of(source->second)}}, List{{1., variable_of(target->second)}},
                             nullptr, nullptr, "e"}});
        }
        // A magnetic copy joins the equivalence of its own nuclear value, with that value's multiplier, so one
        // equivalence names both (a follower in the same row as its source would be the copy of the source instead).
        // A nuclear value in no equivalence gets one with its copy.
        for (const auto& [p, phase, atom] : copies_) {
            const auto original = names_.find(p);
            if (original == names_.end()) unsupported("a repeated value has no GSAS-II name");
            Variable copied = original->second;
            copied.phase = phase;
            copied.atom = atom;
            const auto row = rows_of_.find(p);
            if (row == rows_of_.end()) {
                add(copied.group, List{{List{{1., variable_of(original->second)}}, List{{1., variable_of(copied)}},
                                        nullptr, nullptr, "e"}});
                continue;
            }
            auto& items = std::get<List>(rows_[row->second.group].items.at(row->second.index).value).items;
            items.insert(items.end() - 3, List{{row->second.multiplier, variable_of(copied)}});
        }
        Dict out;
        for (const char* group : {"Hist", "HAP", "Phase", "Global"}) out.items.emplace_back(group, rows_[group]);
        out.items.emplace_back("_seqmode", "auto-wildcard");
        out.items.emplace_back("_seqhist", 0);
        return out;
    }

    static Object variable_of(const Variable& v) { return gpx::out::variable(v.phase, v.histogram, v.name, v.atom); }

private:
    std::map<const Parameter*, Variable> names_;
    std::set<const Parameter*> held_;
    std::set<const Parameter*> moving_cell_;
    std::map<std::string, List> rows_;
    struct Copy {
        const Parameter* p;
        Object phase, atom;
    };
    std::vector<Copy> copies_;
    // The equivalence a value is in, and its multiplier there.
    struct RowOf {
        std::string group;
        std::size_t index = 0;
        double multiplier = 1.;
    };
    std::map<const Parameter*, RowOf> rows_of_;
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

// GSAS-II's background: its chebyschev-1 series from the first to the last fitted point, in GSAS-II's basis, or for
// line segments a fixed background pattern, `fixed`, with one zero term.
Dict background_extra(const std::string& fixed) {
    return Dict{{{"nDebye", 0},
                 {"debyeTerms", List{}},
                 {"nPeaks", 0},
                 {"peaksList", List{}},
                 {"background PWDR", List{{fixed, 1.0, false}}}}};
}

// A series of one zero term, with `fixed` as the background pattern, or none.
Object zero_background(const std::string& fixed) {
    return List{{List{{"chebyschev-1", false, 1, 0.}}, background_extra(fixed)}};
}

Object background(const BraggPdExperiment& experiment, const std::vector<double>& x,
                  const program_export::FittedRange& range, const Relations& relations, const std::string& fixed) {
    if (!fixed.empty()) return zero_background(fixed);
    // GSAS-II's series runs over the points it slices for the fit, from the first at or above the lower limit to
    // the first at or above the upper one (GSASIIstrMath.errRefine). With the limit halfway past the last kept point
    // that is the next point, which the limit then masks out of the fit.
    const double a = x[range.first];
    const auto past = std::lower_bound(x.begin(), x.end(), range.high);
    const double b = past == x.end() ? x.back() : *past;
    const auto series = program_export::chebyshev_background(experiment, a, b, relations, "GSAS-II");
    List terms{{"chebyschev-1", series.free, static_cast<int>(series.coefficients.size())}};
    for (const double c : series.coefficients) terms.items.emplace_back(c);
    return List{{std::move(terms), background_extra("")}};
}

struct Pattern {
    const BraggPdExperiment* model = nullptr;
    std::string name;  // "PWDR <name>"
    std::int64_t id = 0;
    bool tof = false;
    bool xray = false;
    double polarization_factor = 1.;  // n of the X-ray polarisation, carried by the scale
};

Dict instrument_cw(const BraggPdExperiment& experiment, Pattern& pattern, Relations& relations) {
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
    // Each value under its GSAS-II name, edi's value times `factor`, refined when it moves.
    const auto term = [&](const OptionalParameter& p, const char* key, double factor) {
        relations.name(p, pattern_variable(pattern.id, key, factor));
        return triple(value(p) * factor, relations.moves(p));
    };
    // FWHM² in deg² to GSAS-II's variance in centidegrees².
    const double gauss = 10'000. / (8 * std::numbers::ln2);

    // GSAS-II has one aperture sum, S/L + D/L. Two equal apertures are written as it; moving, one must follow the
    // other one to one, since two free apertures cannot become one.
    const double s = value(peak.asym_fcj_1), d = value(peak.asym_fcj_2);
    const bool s_moves = relations.moves(peak.asym_fcj_1), d_moves = relations.moves(peak.asym_fcj_2);
    if (s != d || s_moves != d_moves) {
        unsupported(name + "GSAS-II has one axial aperture: S/L and D/L must be equal, and both fixed or one "
                           "following the other");
    }
    if (s_moves) {
        const auto equal = [&](const OptionalParameter& follower, const OptionalParameter& source) {
            const auto* tie = relations.tie(*follower);
            return tie != nullptr && tie->source == &*source && tie->slope == 1.;
        };
        if (equal(peak.asym_fcj_2, peak.asym_fcj_1)) {
            relations.held(*peak.asym_fcj_2);
            relations.name(peak.asym_fcj_1, pattern_variable(pattern.id, "SH/L", 2.));
        } else if (equal(peak.asym_fcj_1, peak.asym_fcj_2)) {
            relations.held(*peak.asym_fcj_1);
            relations.name(peak.asym_fcj_2, pattern_variable(pattern.id, "SH/L", 2.));
        } else {
            unsupported(name + "GSAS-II has one axial aperture: two free apertures cannot become one; make D/L "
                               "follow S/L, or fix both");
        }
        if (s + d < 0.002) unsupported(name + "a free S/L + D/L below GSAS-II's floor of 0.002");
    }

    const std::string mode = pattern.xray ? "PXC" : "PNC";
    Dict out{{{"Type", List{{mode, mode, false}}}, {"Bank", triple(1., false)}}};
    const double first = value(instrument.setup_wavelength);
    const double second = value(instrument.setup_wavelength_2);
    const double ratio = value(instrument.setup_wavelength_2_to_1_ratio);
    if (!(first > 0.)) unsupported(name + "the wavelength must be positive");
    if (second != 0. && ratio != 0.) {
        if (!pattern.xray) unsupported(name + "a neutron pattern has one wavelength");
        out.items.emplace_back("Lam1", term(instrument.setup_wavelength, "Lam1", 1.));
        out.items.emplace_back("Lam2", term(instrument.setup_wavelength_2, "Lam2", 1.));
        out.items.emplace_back("I(L2)/I(L1)", term(instrument.setup_wavelength_2_to_1_ratio, "I(L2)/I(L1)", 1.));
    } else {
        out.items.emplace_back("Lam", term(instrument.setup_wavelength, "Lam", 1.));
    }
    out.items.emplace_back("Zero", term(instrument.calib_twotheta_offset, "Zero", 1.));
    if (pattern.xray) {
        // P = 1 - K + K cos²2θm cos²2θ is n (p + (1 - p) cos²2θ) with GSAS-II's p at azimuth 0.
        const double k = value(instrument.setup_polarization_coefficient);
        const double c = std::pow(std::cos(radians(value(instrument.setup_monochromator_twotheta))), 2);
        if (relations.moves(instrument.setup_monochromator_twotheta)) {
            unsupported(name + "GSAS-II has no monochromator angle to refine");
        }
        const bool k_moves = relations.moves(instrument.setup_polarization_coefficient);
        if (k_moves && c != 1.) unsupported(name + "a free polarisation needs a monochromator angle of 0 in GSAS-II");
        const double n = 1 - k + k * c;
        if (!(n > 0.)) unsupported(name + "the polarisation leaves no intensity");
        pattern.polarization_factor = n;
        out.items.emplace_back("Polariz.", triple((1 - k) / n, k_moves));
        out.items.emplace_back("Azimuth", triple(0., false));
    }
    out.items.emplace_back("U", term(peak.broad_gauss_u, "U", gauss));
    out.items.emplace_back("V", term(peak.broad_gauss_v, "V", gauss));
    out.items.emplace_back("W", term(peak.broad_gauss_w, "W", gauss));
    // GSAS-II's X goes with 1/cos θ and its Y with tan θ: edi's y and x.
    out.items.emplace_back("X", term(peak.broad_lorentz_y, "X", 100.));
    out.items.emplace_back("Y", term(peak.broad_lorentz_x, "Y", 100.));
    out.items.emplace_back("Z", term(peak.broad_lorentz_z, "Z", 100.));
    out.items.emplace_back("SH/L", triple(s + d, s_moves));
    return out;
}

Dict instrument_tof(const BraggPdExperiment& experiment, std::size_t bank, const Pattern& pattern,
                    Relations& relations) {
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
    const auto one = [&](const Parameter& p, const char* key) {
        relations.name(p, pattern_variable(pattern.id, key));
        return triple(p.value.get(), relations.moves(p));
    };
    const double difc = instrument.calib_d_to_tof_linear.value.get();
    const double bank_angle = instrument.setup_twotheta_bank.value.get();
    const double angle = std::abs(bank_angle);
    relations.name(instrument.setup_twotheta_bank, pattern_variable(pattern.id, "2-theta", bank_angle < 0 ? -1. : 1.));
    if (!(difc > 0.) || !(angle > 0.)) unsupported(name + "the bank needs a positive difC and angle");
    // L = difC/(505.632 sin θ) in metres, GSAS-II's own relation.
    const double path = difc / (505.632 * std::sin(radians(angle / 2)));
    return Dict{{{"Type", List{{"PNT", "PNT", false}}},
                 {"Bank", triple(static_cast<double>(bank), false)},
                 {"fltPath", triple(path, false)},
                 {"2-theta", triple(angle, relations.moves(instrument.setup_twotheta_bank))},
                 {"Zero", one(instrument.calib_d_to_tof_offset, "Zero")},
                 {"difC", one(instrument.calib_d_to_tof_linear, "difC")},
                 {"difA", one(instrument.calib_d_to_tof_quadratic, "difA")},
                 {"difB", triple(0., false)},
                 {"alpha", one(peak.rise_alpha_1, "alpha")},
                 {"beta-0", one(peak.decay_beta_0, "beta-0")},
                 {"beta-1", one(peak.decay_beta_1, "beta-1")},
                 {"beta-q", triple(0., false)},
                 {"sig-0", one(peak.broad_gauss_sigma_0, "sig-0")},
                 {"sig-1", one(peak.broad_gauss_sigma_1, "sig-1")},
                 {"sig-2", one(peak.broad_gauss_sigma_2, "sig-2")},
                 {"sig-q", triple(0., false)},
                 {"Z", one(peak.broad_lorentz_gamma_0, "Z")},
                 {"X", one(peak.broad_lorentz_gamma_1, "X")},
                 {"Y", one(peak.broad_lorentz_gamma_2, "Y")},
                 {"Azimuth", triple(0., false)}}};
}

// GSAS-II's default goniometer radius; the displacements are written in µm at this radius.
constexpr double kRadius = 200.;

Dict sample(const BraggPdExperiment& experiment, const Pattern& pattern, double scale, bool scale_free,
            Relations& relations) {
    const auto& instrument = experiment.instrument;
    // edi's shifts are in degrees at 2θ = 0 of cos θ and sin 2θ; GSAS-II's in µm: µm = -deg π R / 0.18.
    const double factor = -std::numbers::pi * kRadius / 0.18;
    const auto shift = [&](const OptionalParameter& p, const char* key) {
        relations.name(p, pattern_variable(pattern.id, key, factor));
        return pair(value(p) * factor, relations.moves(p));
    };
    return Dict{{{"InstrName", ""},
                 {"ranId", pattern.id},
                 {"Scale", pair(scale, scale_free)},
                 {"Type", "Debye-Scherrer"},
                 {"Absorption", pair(0., false)},
                 {"DisplaceX",
                  pattern.tof ? pair(0., false) : shift(instrument.calib_sample_displacement, "DisplaceX")},
                 {"DisplaceY",
                  pattern.tof ? pair(0., false) : shift(instrument.calib_sample_transparency, "DisplaceY")},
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

// One phase's isotropic size or microstrain in GSAS-II's terms: the size D in µm or the
// microstrain in ppm, its Lorentzian share mx, and whether each is refined.
struct Isotropic {
    double value = 0.;
    double mx = 1.;
    bool value_free = false;
    bool mx_free = false;
};

Isotropic isotropic_part(crysta::IsotropicPart part, const Parameter& gauss, const Parameter& lorentz,
                         const BraggPdExperiment& experiment, const Pattern& pattern, const Relations& relations,
                         const std::string& where) {
    const bool size = part == crysta::IsotropicPart::Size;
    const std::string what = size ? "size" : "strain";
    const double g = gauss.value.get(), l = lorentz.value.get();
    const bool g_moves = relations.moves(gauss), l_moves = relations.moves(lorentz);
    if (pattern.tof && (g != 0. || g_moves)) {
        unsupported(where + "GSAS-II's time-of-flight " + what + " is Lorentzian; the Gaussian " + what +
                    " term must be 0 and fixed");
    }
    if (g == 0. && g_moves) {
        unsupported(where + "a Gaussian " + what + " term of 0 cannot be free in GSAS-II; give it a start value");
    }
    // GSAS-II works the size width out with λ, and on time of flight both widths with difC, so that value must not
    // move. Its constant-wavelength strain needs no beam value.
    const auto& instrument = experiment.instrument;
    const Parameter* beam = pattern.tof ? &instrument.calib_d_to_tof_linear
                            : size      ? &*instrument.setup_wavelength
                                        : nullptr;
    if (beam != nullptr && relations.moves(*beam) && (g != 0. || l != 0. || g_moves || l_moves)) {
        unsupported(where + "GSAS-II works the " + what + " width out with " +
                    (pattern.tof ? "difC" : "the wavelength") + ", which moves in the fit; fix it, or the " + what +
                    " terms, to export");
    }
    const auto fwhm = crysta::isotropic_fwhms(part, g, l, pattern.tof, beam != nullptr ? beam->value.get() : 0.);
    const double width = fwhm[0] + std::sqrt(fwhm[1]);
    Isotropic out;
    if (width == 0.) {
        if (size) {
            // GSAS-II divides by the size and has no zero: 10⁶ µm leaves a width far below its own floor.
            if (l_moves) {
                unsupported(where + "a size width of 0 cannot be free in GSAS-II, which divides by the size; give "
                                    "it a start value");
            }
            out.value = 1.e6;
        } else {
            out.value_free = l_moves;
        }
        return out;
    }
    out.mx = fwhm[0] / width;
    // One free term moves alone only when the other is 0, mx then 1 or 0; two free terms are the size and mx.
    if ((l_moves != g_moves) && ((l_moves && g != 0.) || (g_moves && l != 0.))) {
        unsupported(where + "GSAS-II moves the Gaussian and Lorentzian " + what +
                    " terms together; free both, or fix the other one at 0");
    }
    out.value_free = l_moves || g_moves;
    out.mx_free = l_moves && g_moves;
    // GSAS-II's constant-wavelength microstrain is twice crysta's.
    out.value = size ? 1. / (1.e4 * width) : 1.e6 * width * (pattern.tof ? 1. : 2.);
    return out;
}

// GSAS-II's per phase and histogram record. A phase without sample broadening has a size of 10⁶ µm and no strain.
Dict phase_histogram(const BraggPdExperiment& experiment, const Structure& structure, const Pattern& pattern,
                     const PhaseTables& tables, double scale, bool scale_free, const Relations& relations,
                     std::array<Isotropic, 2>* widths = nullptr) {
    const auto where = experiment.name.value() + ": " + structure.name.value() + ": ";
    Isotropic size{1.e6, 1., false, false}, strain;
    for (const auto& row : experiment.sample_broadening) {
        if (row->structure_id.value() != structure.name.value()) continue;
        const std::array<std::pair<const char*, std::string>, 2> models{
            {{"size", row->size_model.value()}, {"strain", row->strain_model.value()}}};
        for (const auto& [kind, model] : models) {
            if (model != "none" && model != "isotropic") {
                unsupported(detail::joined({where, "anisotropic ", kind, " broadening (", model,
                    ") is not written to GSAS-II"}));
            }
        }
        if (relations.moves(row->size_mixing) || relations.moves(row->strain_mixing)) {
            unsupported(where + "GSAS-II's isotropic size and strain have no place for a free mixing");
        }
        size = isotropic_part(crysta::IsotropicPart::Size, row->broad_gauss_size, row->broad_lorentz_size, experiment,
                              pattern, relations, where);
        strain = isotropic_part(crysta::IsotropicPart::Strain, row->broad_gauss_strain, row->broad_lorentz_strain,
                                experiment, pattern, relations, where);
    }
    if (widths != nullptr) *widths = {size, strain};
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
                 {"Size", List{{"isotropic", List{{size.value, size.value, size.mx}},
                                List{{size.value_free, false, size.mx_free}}, List{{0, 0, 1}},
                                List{{1., 1., 1., 0., 0., 0.}}, falses(6)}}},
                 {"Mustrain", List{{"isotropic", List{{strain.value, strain.value, strain.mx}},
                                    List{{strain.value_free, false, strain.mx_free}}, List{{0, 0, 1}},
                                    std::move(mustrain_values), std::move(mustrain_flags)}}},
                 {"HStrain", List{{std::move(strain_values), std::move(strain_flags)}}},
                 {"Extinction", pair(0., false)},
                 {"Babinet", Dict{{{"BabA", pair(0., false)}, {"BabU", pair(0., false)}}}},
                 {"Use", true},
                 {"LeBail", false},
                 {"hId", pattern.id}}};
}

// The site's row of anisotropic displacements, or null. A displacement type GSAS-II has no place for is refused.
const AtomSiteAniso* displacement_tensor(const Structure& structure, const AtomSite& site, const std::string& kind,
                                         bool anisotropic, const std::string& name) {
    const AtomSiteAniso* tensor = nullptr;
    for (const auto& row : structure.atom_site_aniso) {
        if (row->id.value() == site.id.value()) tensor = row.get();
    }
    if (kind != "Uiso" && kind != "Biso" && !anisotropic) unsupported(name + "displacement type " + kind);
    if (anisotropic && tensor == nullptr) unsupported(name + "the anisotropic displacements are missing");
    return tensor;
}

// GSAS-II's X and U each refine every direction the site symmetry leaves free, so the values that move must be
// all of the site's own values or none.
bool all_or_none(const std::vector<std::pair<const Parameter*, const char*>>& values, const char* what,
                 const std::string& name, const Relations& relations) {
    std::string own;
    bool any = false, all = true;
    for (const auto& [p, label] : values) {
        if (p->dependence == Dependence::SymmetryFixed || p->dependence == Dependence::SymmetryTied) continue;
        own += std::string(own.empty() ? "" : ", ") + label;
        const bool moves = relations.moves(*p);
        any = any || moves;
        all = all && moves;
    }
    if (any && !all) {
        unsupported(name + "GSAS-II refines all of the site's " + what + " (" + own +
                    ") or none; free them all or fix them");
    }
    return any;
}

// Whether GSAS-II refines the site's coordinates. The ones that move must be all that the site symmetry leaves free.
bool coordinates_move(const AtomSite& site, const Site& symmetry, const std::string& name,
                      const Relations& relations) {
    const bool moving = all_or_none({{&site.fract_x, "x"}, {&site.fract_y, "y"}, {&site.fract_z, "z"}},
                                    "coordinates", name, relations);
    int own = 0;
    for (const Parameter* p : {&site.fract_x, &site.fract_y, &site.fract_z}) {
        if (p->dependence != Dependence::SymmetryFixed && p->dependence != Dependence::SymmetryTied) ++own;
    }
    if (moving && own != symmetry.free_directions) {
        unsupported(name + "GSAS-II gives this site " + std::to_string(symmetry.free_directions) +
                    " free coordinate directions and EasyDiffraction " + std::to_string(own) +
                    "; fix its coordinates to export");
    }
    return moving;
}

// Writes the six anisotropic displacements as U into `uij`, names each for GSAS-II with `atom`, and says whether they
// move.
bool tensor_moves(const AtomSiteAniso& tensor, double to_u, const std::string& name, const Relations& relations,
                  const auto& atom, std::vector<double>& uij) {
    auto& t = const_cast<AtomSiteAniso&>(tensor);
    const auto components = t.parameters();
    static const std::array<const char*, 6> keys{"AU11", "AU22", "AU33", "AU12", "AU13", "AU23"};
    static const std::array<const char*, 6> labels{"U11", "U22", "U33", "U12", "U13", "U23"};
    std::vector<std::pair<const Parameter*, const char*>> values;
    for (std::size_t i = 0; i < 6; ++i) {
        uij[i] = components[i]->value.get() * to_u;
        values.emplace_back(components[i], labels[i]);
        atom(*components[i], keys[i], to_u, false);
    }
    return all_or_none(values, "anisotropic displacements", name, relations);
}

// One site as GSAS-II's atom row: name, type, refine flags, x y z, occupancy, site symmetry, multiplicity, I or A,
// Uiso, U11 U22 U33 U12 U13 U23 and the random id. Displacements are U in Å².
List atom_row(const Structure& structure, const AtomSite& site, const Site& symmetry, const std::string& symbol,
              std::int64_t phase_id, std::int64_t id, Relations& relations) {
    const auto name = structure.name.value() + ": " + site.id.value() + ": ";
    const std::string kind = site.adp_type.value();
    const double to_u = kind.front() == 'B' ? 1. / (8 * std::numbers::pi * std::numbers::pi) : 1.;
    const bool anisotropic = kind == "Uani" || kind == "Bani";
    const AtomSiteAniso* tensor = displacement_tensor(structure, site, kind, anisotropic, name);
    const auto atom = [&](const Parameter& p, const char* key, double factor, bool shift) {
        relations.name(p, Variable{phase_id, nullptr, key, id, factor, shift, "Phase"});
    };
    const bool moving = coordinates_move(site, symmetry, name, relations);
    atom(site.fract_x, "dAx", 1., true);
    atom(site.fract_y, "dAy", 1., true);
    atom(site.fract_z, "dAz", 1., true);
    atom(site.occupancy, "Afrac", 1., false);
    std::string flags;
    if (relations.moves(site.occupancy)) flags += 'F';
    if (moving) flags += 'X';
    bool u = false;
    std::vector<double> uij(6, 0.);
    if (anisotropic) {
        u = tensor_moves(*tensor, to_u, name, relations, atom, uij);
    } else {
        atom(site.adp_iso, "AUiso", to_u, false);
        u = relations.moves(site.adp_iso);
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
// `members`: the phase's sites, by index into atom_sites, each with its GSAS-II atom type.
void add_element_records(Dict& general, const Structure& structure, const PhaseTables& tables,
                         const std::vector<std::pair<std::size_t, std::string>>& members) {
    const auto& elements = gsas_ii_tables().at("elements");
    List types, bond, angle, vdw, mass, colour;
    Dict isotopes, isotope;
    std::vector<std::string> order;
    std::map<std::string, double> counts;
    double z = 0.;
    for (const auto& [i, symbol] : members) {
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
bool cell_refined(const Structure& structure, const PhaseTables& tables, const Relations& relations) {
    const auto& cell = structure.cell;
    const std::array<const Parameter*, 6> values{&cell.length_a, &cell.length_b, &cell.length_c,
                                                 &cell.angle_alpha, &cell.angle_beta, &cell.angle_gamma};
    std::size_t independent = 0, moving = 0;
    for (std::size_t i = 0; i < 6; ++i) {
        if (!tables.cell.is_independent(i)) continue;
        ++independent;
        if (relations.moves(*values[i])) ++moving;
    }
    if (moving != 0 && moving != independent) {
        unsupported(structure.name.value() + ": GSAS-II refines all " + std::to_string(independent) +
                    " independent cell values or none; free them all or fix them");
    }
    return moving != 0;
}

// The magnetic half of a paired GSAS-II phase: GSAS-II's own record of the magnetic group, and the sites with a
// moment, each with its ion in GSAS-II's spelling.
struct MagneticTables {
    Object space_group;
    std::string name;
    std::vector<std::pair<std::size_t, std::string>> sites;
    std::vector<std::int64_t> atom_ids;
    std::int64_t id = 0;
};

bool whole(const std::array<double, 3>& t) {
    return std::ranges::all_of(t, [](double v) { return std::abs(v - std::nearbyint(v)) < 1e-6; });
}

// The structure's magnetic operations and centrings. A black-white lattice and a grey group are refused.
std::pair<std::vector<crysta::MagneticOperation>, std::vector<crysta::MagneticOperation>> magnetic_operations(
    const Structure& structure, const std::string& name) {
    const auto& magnetic = structure.magnetic.get();
    std::vector<crysta::MagneticOperation> operations, centrings;
    try {
        for (const auto& row : magnetic.operations) operations.push_back(crysta::parse_magnetic_operation(row.second));
        for (const auto& row : magnetic.centerings) centrings.push_back(crysta::parse_magnetic_operation(row.second));
    } catch (const std::exception& error) {
        unsupported(name + error.what());
    }
    const std::array<int, 9> identity{1, 0, 0, 0, 1, 0, 0, 0, 1};
    if (centrings.empty()) centrings.push_back({identity, {0., 0., 0.}, 1});
    for (const auto& centring : centrings) {
        if (centring.theta < 0) {
            unsupported(name + "the magnetic group has an anti-translation (a black-white lattice), which is not "
                               "written to GSAS-II");
        }
    }
    for (const auto& operation : operations) {
        if (operation.theta < 0 && operation.rotation == identity && whole(operation.translation)) {
            unsupported(name + "a grey magnetic group (with 1') is not written to GSAS-II");
        }
    }
    return {std::move(operations), std::move(centrings)};
}

// The time reversal of the magnetic operation with this rotation and shift, up to a centring, or nothing.
std::optional<int> time_reversal(const std::vector<crysta::MagneticOperation>& operations,
                                 const std::vector<crysta::MagneticOperation>& centrings,
                                 const std::array<int, 9>& rotation, const std::array<double, 3>& shift) {
    std::optional<int> theta;
    for (const auto& operation : operations) {
        if (operation.rotation != rotation) continue;
        for (const auto& centring : centrings) {
            std::array<double, 3> rest{};
            for (std::size_t i = 0; i < 3; ++i) {
                rest[i] = shift[i] - operation.translation[i] - centring.translation[i];
            }
            if (whole(rest)) theta = operation.theta;
        }
    }
    return theta;
}

// The time reversal of each GSAS-II operator, and its product with the determinant of the rotation.
struct SpinFlips {
    std::vector<int> flips;
    std::vector<double> moments;
};

// Each GSAS-II operator of the setting in GSAS-II's order, centrings outermost, then the operators and their
// inverses, with its time reversal from the structure's own operations.
SpinFlips spin_flips(const Structure& structure, const PhaseTables& tables,
                     const std::vector<crysta::MagneticOperation>& operations,
                     const std::vector<crysta::MagneticOperation>& centrings, const std::string& name) {
    const auto& data = tables.entry->at("sgdata");
    const auto& centres = data.at("SGCen").array("SGCen");
    const auto& ops = data.at("SGOps").array("SGOps");
    const bool inversion = data.at("SGInv").boolean("SGInv");
    SpinFlips out;
    auto& [flips, moments] = out;
    for (const auto& centre : centres) {
        for (const double sign : {1., -1.}) {
            if (sign < 0 && !inversion) break;
            for (const auto& op : ops) {
                const auto& parts = op.array("SGOps entry");
                std::array<int, 9> rotation{};
                std::array<double, 3> shift{};
                for (std::size_t i = 0; i < 3; ++i) {
                    const auto& row = parts[0].array("SGOps matrix").at(i).array("SGOps row");
                    for (std::size_t j = 0; j < 3; ++j) {
                        rotation[3 * i + j] = static_cast<int>(std::lround(sign * row.at(j).number("SGOps value")));
                    }
                    shift[i] = sign * parts[1].array("SGOps shift").at(i).number("SGOps shift") +
                               centre.array("SGCen row").at(i).number("SGCen value");
                }
                const auto theta = time_reversal(operations, centrings, rotation, shift);
                if (!theta) {
                    unsupported(name + "the magnetic operations are not those of " +
                                structure.space_group.name_h_m.value() + " as GSAS-II sets it");
                }
                const auto& r = rotation;
                const int det = r[0] * (r[4] * r[8] - r[5] * r[7]) - r[1] * (r[3] * r[8] - r[5] * r[6]) +
                                r[2] * (r[3] * r[7] - r[4] * r[6]);
                flips.push_back(*theta);
                moments.push_back(static_cast<double>(*theta * det));
            }
        }
    }
    if (operations.size() * centrings.size() != flips.size()) {
        unsupported(name + "the magnetic group has " + std::to_string(operations.size() * centrings.size()) +
                    " operations and GSAS-II's setting of " + structure.space_group.name_h_m.value() + " " +
                    std::to_string(flips.size()));
    }
    return out;
}

// GSAS-II's group with these spin flips, as GSAS-II names it.
const json::Value* magnetic_choice(const PhaseTables& tables, const std::vector<int>& flips,
                                   const std::string& name) {
    const auto& centres = tables.entry->at("sgdata").at("SGCen").array("SGCen");
    const std::size_t per_centre = flips.size() / centres.size();
    const auto& records = tables.entry->at("magnetic");
    const json::Value* chosen = nullptr;
    for (const auto& choice : records.at("choices").array("magnetic choices")) {
        const auto& listed = choice.at("flips").array("flips");
        bool same = listed.size() == per_centre;
        for (std::size_t k = 0; same && k < flips.size(); ++k) {
            same = static_cast<int>(listed[k % per_centre].number("flip")) == flips[k];
        }
        if (same) chosen = &choice;
    }
    if (chosen == nullptr) unsupported(name + "GSAS-II has no magnetic group of this setting with these spins");
    return chosen;
}

// GSAS-II's record of the magnetic group: that of the space group with the spins, the flips and the names.
Dict magnetic_record(const PhaseTables& tables, const json::Value& chosen, const std::vector<int>& flips,
                     const std::vector<double>& moments) {
    const auto& records = tables.entry->at("magnetic");
    Dict record;
    for (auto& item : std::get<Dict>(tables.space_group.value).items) {
        if (std::get<std::string>(item.first.value) != "SGSpin") record.items.push_back(item);
    }
    std::vector<double> flip_values(flips.begin(), flips.end());
    record.items.emplace_back("SGSpin", pickled(chosen.at("spins")));
    record.items.emplace_back("GenSym", pickled(records.at("generators")));
    record.items.emplace_back("GenFlg", pickled(records.at("generator_flags")));
    record.items.emplace_back("SpnFlp", Array{"i4", {flip_values.size()}, flip_values, std::nullopt});
    record.items.emplace_back("MagMom", Array{"f8", {moments.size()}, moments, std::nullopt});
    record.items.emplace_back("MagSpGrp", chosen.at("name").string("magnetic group name"));
    record.items.emplace_back("MagPtGp", chosen.at("point_group").string("magnetic point group"));
    return record;
}

// The site's magnetic ion as GSAS-II spells it. A site GSAS-II's magnetic phase cannot hold is refused.
std::string magnetic_ion(Structure& structure, const AtomSite& site, const Relations& relations,
                         const std::string& where) {
    const auto& table = gsas_ii_tables();
    const auto& ions = table.at("magnetic_ions").array("magnetic ions");
    const auto& magnetic = structure.magnetic.get();
    if (site.adp_type.value() != "Uiso" && site.adp_type.value() != "Biso") {
        unsupported(where + "GSAS-II's magnetic phase holds isotropic sites only");
    }
    const auto& type = site.type_symbol.value();
    std::string ion = crysta::magnetic_type_ion(type);
    for (const auto& factor : structure.magnetic_form_factors) {
        if (factor->id.value() != type) continue;
        // A dipole form with no j2, j4 or j6 term is <j0>, which is what GSAS-II calculates with g = 2.
        const auto parameters = factor->parameters();
        const bool plain = std::ranges::all_of(parameters, [&](const Parameter* term) {
            return term->value.get() == 0. && !relations.moves(*term);
        });
        if (factor->approximation.value() != "j0" && !plain) {
            unsupported(where + "GSAS-II's magnetic form factor is <j0>; set the j2, j4 and j6 terms to 0 and "
                                "fix them to export");
        }
        if (!factor->ion.empty()) ion = factor->ion.value();
    }
    for (const auto& [held, coefficients] : magnetic.radial_coefficients) {
        if (held == type) unsupported(where + "GSAS-II uses its own magnetic form factors, not the structure's");
    }
    std::string symbol = program_export::ion_name(ion);
    for (std::size_t k = 0; k < symbol.size(); ++k) {
        symbol[k] = static_cast<char>(k == 0 ? std::toupper(static_cast<unsigned char>(symbol[k]))
                                             : std::tolower(static_cast<unsigned char>(symbol[k])));
    }
    const bool known = std::ranges::any_of(ions, [&](const auto& v) { return v.string("ion") == symbol; });
    if (ion.empty() || !known || table.at("elements").get(symbol).is_null()) {
        unsupported(where + "GSAS-II has no magnetic form factor for " + (ion.empty() ? type : symbol));
    }
    return symbol;
}

std::optional<MagneticTables> magnetic_tables(Structure& structure, const PhaseTables& tables, Ids& ids,
                                              Relations& relations) {
    if (!structure_magnetic(structure)) return std::nullopt;
    const auto name = structure.name.value() + ": ";
    const auto [operations, centrings] = magnetic_operations(structure, name);
    const auto [flips, moments] = spin_flips(structure, tables, operations, centrings, name);
    const json::Value* chosen = magnetic_choice(tables, flips, name);
    MagneticTables out;
    out.space_group = magnetic_record(tables, *chosen, flips, moments);
    out.name = structure.name.value() + " magnetic";

    // The sites with a moment, each under its magnetic ion, which GSAS-II takes the form factor of (GetMFtable).
    for (std::size_t i = 0; i < structure.atom_sites.size(); ++i) {
        const auto& site = *structure.atom_sites[i];
        const auto moment = std::find_if(structure.atom_site_moment.begin(), structure.atom_site_moment.end(),
                                         [&](const auto& row) { return row->id.value() == site.id.value(); });
        if (moment == structure.atom_site_moment.end()) continue;
        const auto where = name + site.id.value() + ": ";
        out.sites.emplace_back(i, magnetic_ion(structure, site, relations, where));
    }
    out.id = ids.take();
    for (std::size_t i = 0; i < out.sites.size(); ++i) out.atom_ids.push_back(ids.take());
    return out;
}

// One magnetic site as GSAS-II's row: name, type, flags, x y z, occupancy, Mx My Mz in μB along the cell axes, site
// symmetry, multiplicity, I, Uiso, six zeros and the random id. Its position, occupancy and Uiso follow the nuclear
// site's, and GSAS-II refines every moment direction the site allows, so the ones that stay fixed are held.
// Ties to a nuclear value that does not move are left out: GSAS-II drops an equivalence with an unvaried member.
List magnetic_atom_row(const Structure& structure, std::size_t index, const PhaseTables& tables,
                       const MagneticTables& magnetic, std::size_t k, Relations& relations) {
    const auto& site = *structure.atom_sites[index];
    const auto name = structure.name.value() + ": " + site.id.value() + ": ";
    const auto& moment = **std::find_if(structure.atom_site_moment.begin(), structure.atom_site_moment.end(),
                                        [&](const auto& row) { return row->id.value() == site.id.value(); });
    if (moment.spherical_form.get()) {
        for (const auto* p : {&moment.spherical_modulus, &moment.spherical_polar, &moment.spherical_azimuthal}) {
            if (relations.moves(*p)) unsupported(name + "a moment fitted in spherical form is not written to GSAS-II");
        }
    }
    const std::int64_t atom = magnetic.atom_ids[k];
    const double to_u = site.adp_type.value().front() == 'B' ? 1. / (8 * std::numbers::pi * std::numbers::pi) : 1.;
    // An equivalence with factor 1 from the nuclear site's value, which both refine.
    const auto pair_with = [&](const Parameter& p) { relations.copy(p, magnetic.id, atom); };
    std::string flags;
    // GSAS-II refines the shift of each position the site allows, and the nuclear row already refuses a site with
    // only some of them free, so the moving ones tie to the nuclear site's.
    const std::array<const Parameter*, 3> position{&site.fract_x, &site.fract_y, &site.fract_z};
    for (std::size_t i = 0; i < 3; ++i) {
        const bool own = position[i]->dependence != Dependence::SymmetryFixed &&
                         position[i]->dependence != Dependence::SymmetryTied;
        if (own && relations.moves(*position[i])) {
            if (flags.empty()) flags += 'X';
            pair_with(*position[i]);
        }
    }
    if (relations.moves(site.occupancy)) {
        flags += 'F';
        pair_with(site.occupancy);
    }
    if (relations.moves(site.adp_iso)) {
        flags += 'U';
        pair_with(site.adp_iso);
    }
    const std::array<const Parameter*, 3> components{&moment.crystalaxis_x, &moment.crystalaxis_y,
                                                     &moment.crystalaxis_z};
    static const std::array<const char*, 3> keys{"AMx", "AMy", "AMz"};
    const bool moving = std::ranges::any_of(components, [&](const Parameter* p) { return relations.moves(*p); });
    for (std::size_t i = 0; i < 3; ++i) {
        relations.name(*components[i], Variable{magnetic.id, nullptr, keys[i], atom, 1., false, "Phase"});
        const bool own = components[i]->dependence != Dependence::SymmetryFixed &&
                         components[i]->dependence != Dependence::SymmetryTied;
        if (moving && own && !relations.moves(*components[i])) {
            relations.hold(magnetic.id, keys[i], atom);
        }
    }
    if (moving) flags += 'M';
    List row{{site.id.value(), magnetic.sites[k].second, flags, site.fract_x.value.get(), site.fract_y.value.get(),
              site.fract_z.value.get(), site.occupancy.value.get(), components[0]->value.get(),
              components[1]->value.get(), components[2]->value.get(), tables.sites[index].code,
              tables.sites[index].multiplicity, "I", site.adp_iso.value.get() * to_u}};
    for (int i = 0; i < 6; ++i) row.items.emplace_back(0.);
    row.items.emplace_back(atom);
    return row;
}

// A phase record: the structure's nuclear phase, or with `magnetic` its paired magnetic phase.
Dict phase_record(const Structure& structure, const PhaseTables& tables, Dict histograms, Relations& relations,
                  const MagneticTables* magnetic = nullptr, double magnetic_d_min = 0.) {
    const auto& cell = structure.cell;
    List atoms;
    std::vector<std::pair<std::size_t, std::string>> members;
    if (magnetic != nullptr) {
        for (std::size_t k = 0; k < magnetic->sites.size(); ++k) {
            atoms.items.emplace_back(
                magnetic_atom_row(structure, magnetic->sites[k].first, tables, *magnetic, k, relations));
        }
        members = magnetic->sites;
    } else {
        for (std::size_t i = 0; i < structure.atom_sites.size(); ++i) {
            atoms.items.emplace_back(atom_row(structure, *structure.atom_sites[i], tables.sites.at(i),
                                              tables.symbols.at(i), tables.id, tables.atom_ids.at(i), relations));
            members.emplace_back(i, tables.symbols[i]);
        }
    }
    Dict general{{{"Name", magnetic != nullptr ? magnetic->name : structure.name.value()},
                  {"Type", magnetic != nullptr ? "magnetic" : "nuclear"},
                  {"Modulated", false},
                  {"AtomPtrs", magnetic != nullptr ? List{{3, 1, 10, 12}} : List{{3, 1, 7, 9}}},
                  {"SGData", magnetic != nullptr ? magnetic->space_group : tables.space_group},
                  {"Cell", List{{cell_refined(structure, tables, relations), cell.length_a.value.get(),
                                 cell.length_b.value.get(), cell.length_c.value.get(), cell.angle_alpha.value.get(),
                                 cell.angle_beta.value.get(), cell.angle_gamma.value.get(), cell_volume(cell)}}},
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
    add_element_records(general, structure, tables, members);
    if (magnetic != nullptr) {
        List lande;
        std::set<std::string> seen;
        for (const auto& [i, symbol] : members) {
            if (seen.insert(symbol).second) lande.items.emplace_back(2.);
        }
        general.items.emplace_back("Lande g", std::move(lande));
        general.items.emplace_back("MagDmin", magnetic_d_min);
    }
    return Dict{{{"ranId", magnetic != nullptr ? magnetic->id : tables.id},
                 {"General", std::move(general)},
                 {"Atoms", std::move(atoms)},
                 {"Drawing", Dict{}},
                 {"Histograms", std::move(histograms)},
                 {"Pawley ref", List{}},
                 {"RBModels", Dict{}}}};
}

// Each magnetic link's lower d, keyed by experiment and structure, 0 for none. It is read from the project the user
// holds: the export's copy is not the project its links belong to, so "auto" cannot be worked out there.
using MagneticLimits = std::map<std::pair<std::string, std::string>, double>;

MagneticLimits magnetic_limits(const Project& source) {
    MagneticLimits out;
    for (const auto& experiment : source.experiments) {
        for (const auto& link : experiment->linked_structures) {
            std::string structure = link->structure_id.value();
            if (structure.empty() && source.structures.size() == 1) structure = source.structures[0]->name.value();
            out[{experiment->name.value(), structure}] = magnetic_d_min_in_use(*link).value_or(0.);
        }
    }
    return out;
}

// GSAS-II's independent A terms of a cell in the Laue class.
std::vector<int> cell_tie_terms(const std::string& laue, const std::string& unique) {
    std::vector<int> terms{0};
    if (laue == "-1") terms = {0, 1, 2, 3, 4, 5};
    if (laue == "2/m") terms = {0, 1, 2, unique == "a" ? 5 : unique == "b" ? 4 : 3};
    if (laue == "mmm") terms = {0, 1, 2};
    if (laue == "4/m" || laue == "4/mmm" || laue == "6/m" || laue == "6/mmm" || laue == "3m1" ||
        laue == "31m" || laue == "3") {
        terms = {0, 2};
    }
    if (laue == "3R" || laue == "3mR") terms = {0, 3};
    return terms;
}

bool cell_is_moving(const Cell& cell, const Relations& relations) {
    return std::ranges::any_of(
        std::array{&cell.length_a, &cell.length_b, &cell.length_c, &cell.angle_alpha, &cell.angle_beta,
                   &cell.angle_gamma},
        [&](const Parameter* value) { return relations.moves(*value); });
}

// A pattern's weight and its plot settings.
Dict plot_values(double weight_factor, double low, double high) {
    return Dict{{{"wtFactor", weight_factor},
                 {"Dummy", false},
                 {"Offset", List{{0., 0.}}},
                 {"delOffset", 0.02 * high},
                 {"refOffset", -0.1 * high},
                 {"refDelt", 0.1 * high},
                 {"Yminmax", List{{low, high}}}}};
}

void conversion_notes(bool series_backgrounds, bool segment_backgrounds,
                      const std::vector<std::optional<MagneticTables>>& magnetics, program_export::Notes& notes) {
    if (series_backgrounds) {
        notes.converted.push_back("A Chebyshev background is GSAS-II's Chebyshev series over the fitted range, the "
                                  "same curve in GSAS-II's basis.");
    }
    if (segment_backgrounds) {
        notes.converted.push_back("A line-segment background is a fixed background pattern, \"PWDR <pattern> "
                                  "background\", on the pattern's points: straight between the points and level "
                                  "beyond the ends. GSAS-II adds it to the calculated pattern and does not fit it.");
    }
    notes.converted.push_back("Displacements are written as U in Å², widths in GSAS-II's centidegree units and the "
                              "scale with the cell volume GSAS-II divides by.");
    notes.differences.push_back("FCJ asymmetry: GSAS-II's own FCJ profile gives slightly different low-angle peak "
                                "shapes from EasyDiffraction's.");
    notes.differences.push_back("Zero shift and sample displacement: GSAS-II applies them at a different stage, so "
                                "intensities and widths are taken at slightly different angles.");
    notes.differences.push_back("GSAS-II uses its own scattering factors and neutron scattering lengths.");
    if (std::ranges::any_of(magnetics, [](const auto& m) { return m.has_value(); })) {
        notes.converted.push_back("Each magnetic structure is two GSAS-II phases on one cell: the nuclear phase and a "
                                  "magnetic phase holding the sites with a moment. Their cell, positions, occupancies, "
                                  "Uiso, scale and widths are tied with equivalences.");
        notes.differences.push_back("GSAS-II uses its own <j0> magnetic form factors with a Landé g of 2.");
    }
    notes.unchecked.push_back("The file was checked against GSAS-II revision 46b3d7b5 only; another GSAS-II may "
                              "read it differently.");
    notes.unchecked.push_back("GSAS-II was not run on this file when it was written: open it and calculate once "
                              "before fitting.");
}

TreeItem controls_item() {
    return TreeItem{"Controls",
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
                          // The revision whose meaning of the scale and displacements the file follows (ADR-0097).
                          {"LastSavedUsing", "5849 EasyDiffraction"},
                          {"newLeBail", false},
                          {"FreePrm1", "Sample humidity (%)"},
                          {"FreePrm2", "Sample voltage (V)"},
                          {"FreePrm3", "Applied load (MN)"},
                          {"ShowCell", false}}},
                    {}};
}

// The project's patterns, each with its id. One that GSAS-II cannot hold is refused.
std::vector<Pattern> admitted_patterns(Project& project, Ids& ids) {
    std::vector<Pattern> patterns;
    for (const auto& experiment : project.experiments) {
        const auto name = experiment->name.value() + ": ";
        if (experiment->experiment_type.effective_sample_form() == SampleFormEnum::SINGLE_CRYSTAL) {
            unsupported(name +
                        "a single-crystal experiment is not written to GSAS-II, which takes powder patterns here");
        }
        if (experiment->experiment_type.effective_sample_form() != SampleFormEnum::POWDER ||
            experiment->experiment_type.effective_scattering_type() != ScatteringTypeEnum::BRAGG ||
            !experiment->data || experiment->calculation_only) {
            unsupported(name + "GSAS-II takes measured powder diffraction patterns");
        }
        Pattern pattern{experiment.get(), "PWDR " + experiment->name.value(), ids.take(),
                        experiment->effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT,
                        experiment->experiment_type.effective_radiation_probe() == RadiationProbeEnum::XRAY};
        if (pattern.tof && pattern.xray) unsupported(name + "GSAS-II has no time-of-flight X-ray pattern");
        if (experiment->surface_roughness.declared()) {
            unsupported(name + "surface roughness is not written to GSAS-II");
        }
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
    return patterns;
}

// Each structure's tables and ids, and those of its magnetic phase.
void add_phase_tables(Project& project, bool neutrons, Ids& ids, Relations& relations,
                      std::vector<PhaseTables>& tables, std::vector<std::optional<MagneticTables>>& magnetics) {
    for (const auto& structure : project.structures) {
        if (extracts_intensities(*structure)) {
            unsupported(structure->name.value() + ": a " + calc_method_token(*structure) +
                        " phase extracts its intensities, which is not written to GSAS-II");
        }
        // GSAS-II calculates with its own scattering tables; a length the project sets itself has no place there.
        if (neutrons && !structure->scattering_lengths_fm.empty()) {
            unsupported(structure->name.value() + ": GSAS-II uses its own neutron scattering lengths; remove the "
                        "structure's own lengths to export it");
        }
        tables.push_back(gsas_tables(*structure));
        tables.back().id = ids.take();
        for (std::size_t i = 0; i < structure->atom_sites.size(); ++i) tables.back().atom_ids.push_back(ids.take());
        magnetics.push_back(magnetic_tables(*structure, tables.back(), ids, relations));
        // GSAS-II pairs a magnetic site with the nuclear site of the same name and type, so both carry the ion.
        if (magnetics.back()) {
            for (const auto& [i, symbol] : magnetics.back()->sites) tables.back().symbols[i] = symbol;
        }
        if (magnetics.back()) {
            for (const auto& other : project.structures) {
                if (other->name.value() == magnetics.back()->name) {
                    unsupported(other->name.value() + ": the name GSAS-II gives another structure's magnetic phase");
                }
            }
        }
    }
}

// The inverse variances. Points that GSAS-II cannot take are refused.
std::vector<double> point_weights(const std::vector<double>& x, const std::vector<double>& y,
                                  const std::vector<double>& sigma, const std::string& name) {
    if (x.size() < 2 || y.size() != x.size() || sigma.size() != x.size()) {
        unsupported(name + "the pattern needs points with intensities and their s.u.s");
    }
    std::vector<double> weight(x.size());
    for (std::size_t i = 0; i < x.size(); ++i) {
        if (!std::isfinite(x[i]) || (i > 0 && x[i] <= x[i - 1]) || !std::isfinite(y[i]) ||
            !std::isfinite(sigma[i]) || sigma[i] <= 0.) {
            unsupported(name + "the points must increase and every s.u. be positive");
        }
        weight[i] = 1. / (sigma[i] * sigma[i]);
    }
    return weight;
}

std::vector<TreeItem> project_tree(Project& project, const MagneticLimits& d_limits, program_export::Notes& notes) {
    if (project.experiments.empty() || project.structures.empty() || project.sequential_fit.declared()) {
        unsupported("expected a project with measured powder patterns and at least one structure");
    }
    Relations relations(project);
    Ids ids;
    bool series_backgrounds = false, segment_backgrounds = false;
    std::vector<TreeItem> tree;
    tree.push_back({"Notebook", List{{""}}, {}});
    tree.push_back(controls_item());
    tree.push_back({"Covariance", Dict{}, {}});
    const std::size_t constraints_at = tree.size();
    tree.push_back({"Constraints", Dict{}, {}});
    tree.push_back({"Restraints", Dict{}, {}});
    tree.push_back({"Rigid bodies",
                    Dict{{{"Vector", Dict{{{"AtInfo", Dict{}}}}},
                          {"Residue", Dict{{{"AtInfo", Dict{}}}}},
                          {"Spin", Dict{}},
                          {"RBIds", Dict{{{"Vector", List{}}, {"Residue", List{}}, {"Spin", List{}}}}}}},
                    {}});

    std::vector<Pattern> patterns = admitted_patterns(project, ids);

    std::vector<PhaseTables> tables;
    std::vector<std::optional<MagneticTables>> magnetics;
    std::vector<std::optional<double>> magnetic_d_min(project.structures.size());
    const bool neutrons = std::any_of(patterns.begin(), patterns.end(), [](const Pattern& p) { return !p.xray; });
    add_phase_tables(project, neutrons, ids, relations, tables, magnetics);

    std::vector<Dict> phase_histograms(project.structures.size()), magnetic_histograms(project.structures.size());
    for (std::size_t n = 0; n < patterns.size(); ++n) {
        auto& pattern = patterns[n];
        const auto& experiment = *pattern.model;
        const auto name = experiment.name.value() + ": ";
        const auto& data = *experiment.data;
        const auto& x = data.axis();
        const auto& y = data.intensity_meas.get();
        const auto sigma = program_export::written_sigma(x, experiment);
        const std::vector<double> weight = point_weights(x, y, sigma, name);
        std::vector<double> zeros(x.size(), 0.);
        const auto instrument = pattern.tof ? instrument_tof(experiment, n + 1, pattern, relations)
                                            : instrument_cw(experiment, pattern, relations);
        const auto range = program_export::fitted_range(x, experiment, "GSAS-II");

        // The scale: one phase keeps the histogram's, several phases each their own. GSAS-II divides by the cell
        // volume, and by 100 at constant wavelength.
        std::vector<std::pair<std::size_t, const LinkedStructure*>> links;
        for (std::size_t p = 0; p < project.structures.size(); ++p) {
            if (const auto* link = program_export::link_for(experiment, *project.structures[p])) {
                links.emplace_back(p, link);
            }
        }
        if (links.empty()) unsupported(name + "no enabled phase");
        double histogram_scale = 1.;
        bool histogram_free = false;
        for (const auto& [p, link] : links) {
            const auto& structure = *project.structures[p];
            if (link->has_extinction()) unsupported(name + structure.name.value() + ": extinction");
            for (const auto& row : experiment.special_reflections) {
                const auto terms = row->parameters();
                if (datablock_key(row->structure_id.value(), "structure") ==
                        datablock_key(structure.name.value(), "structure") &&
                    std::any_of(terms.begin(), terms.end(), [](const Parameter* term) {
                        return term->value.get() != 0. || term->free.get();
                    })) {
                    unsupported(name + structure.name.value() +
                                ": GSAS-II has no width or shift of its own for a single reflection");
                }
            }
            // GSAS-II holds one instrument per pattern, so a phase's own fixed peak coefficients have no place.
            program_export::refuse_own_profile(experiment, *link, "GSAS-II",
                                               "GSAS-II has one instrument profile per pattern");
            // GSAS-II's scale carries the cell volume. A free scale of its own takes up the cell's change; a fixed
            // or tied one would change with the cell differently from EasyDiffraction's.
            const auto& cell = structure.cell;
            const bool cell_moves = cell_is_moving(cell, relations);
            const bool scale_own = link->scale.free.get() && relations.tie(link->scale) == nullptr;
            if (cell_moves && !scale_own) {
                unsupported(name + structure.name.value() +
                            ": GSAS-II's scale carries the cell volume, so a scale that is fixed or follows another "
                            "value needs a fixed cell");
            }
            if (cell_moves) relations.on_moving_cell(link->scale);
            const double factor = cell_volume(cell) * (pattern.tof ? 1. : 100.) * pattern.polarization_factor;
            const double scale = link->scale.value.get() * factor;
            const bool scale_moves = relations.moves(link->scale);
            double phase_scale = 1.;
            bool phase_free = false;
            if (links.size() == 1) {
                histogram_scale = scale;
                histogram_free = scale_moves;
                relations.name(link->scale, pattern_variable(pattern.id, "Scale", factor));
            } else {
                phase_scale = scale;
                phase_free = scale_moves;
                relations.name(link->scale,
                               Variable{tables[p].id, pattern.id, "Scale", nullptr, factor, false, "HAP"});
            }
            std::array<Isotropic, 2> widths;
            phase_histograms[p].items.emplace_back(
                pattern.name, phase_histogram(experiment, structure, pattern, tables[p], phase_scale, phase_free,
                                              relations, &widths));
            if (const auto& magnetic = magnetics[p]) {
                // The magnetic phase shares the pattern's scale and the phase's widths.
                if (pattern.tof || pattern.xray) {
                    unsupported(name + structure.name.value() + ": GSAS-II's paired magnetic phase is written for "
                                                                "constant-wavelength neutron patterns");
                }
                magnetic_histograms[p].items.emplace_back(pattern.name, phase_histograms[p].items.back().second);
                const auto tie = [&](const char* key) {
                    relations.same("HAP", tables[p].id, magnetic->id, pattern.id, key, nullptr, nullptr);
                };
                if (phase_free) tie("Scale");
                if (widths[0].value_free) tie("Size;i");
                if (widths[0].mx_free) tie("Size;mx");
                if (widths[1].value_free) tie("Mustrain;i");
                if (widths[1].mx_free) tie("Mustrain;mx");
                // GSAS-II's MagDmin, one per phase: the d below which the magnetic reflections stop.
                const auto held = d_limits.find({experiment.name.value(), structure.name.value()});
                if (held == d_limits.end()) unsupported(name + structure.name.value() + ": the link was not found");
                const double limit = held->second;
                if (magnetic_d_min[p] && *magnetic_d_min[p] != limit) {
                    unsupported(structure.name.value() + ": GSAS-II has one magnetic d limit per phase, and the "
                                                         "patterns use different ones");
                }
                magnetic_d_min[p] = limit;
            }
        }

        List limits{{List{{x.front(), x.back()}}, List{{range.low, range.high}}}};
        for (const auto& [a, b] : range.excluded) limits.items.emplace_back(List{{a, b}});
        Dict reflections;
        for (const auto& [p, link] : links) {
            reflections.items.emplace_back(project.structures[p]->name.value(), Dict{});
            if (magnetics[p]) reflections.items.emplace_back(magnetics[p]->name, Dict{});
        }
        const double ymin = *std::min_element(y.begin(), y.end());
        const double ymax = *std::max_element(y.begin(), y.end());
        Dict values = plot_values(experiment.dataset_weight, ymin, ymax);
        // Line segments: GSAS-II refines no such background, so fixed heights are a fixed background pattern on
        // the same points, which no phase uses, and free ones are refused.
        std::string fixed_name;
        std::vector<double> fixed_curve;
        (experiment.background_type == "line-segment" ? segment_backgrounds : series_backgrounds) = true;
        if (experiment.background_type == "line-segment") {
            for (const auto& point : experiment.background) {
                if (relations.moves(point->intensity)) {
                    unsupported(name + "GSAS-II cannot fit a line-segment background; fix its heights, or export "
                                       "with --fixed");
                }
            }
            fixed_name = pattern.name + " background";
            fixed_curve = program_export::segment_curve(experiment, x, "GSAS-II");
        }
        const auto sample_record = sample(experiment, pattern, histogram_scale, histogram_free, relations);
        const auto pattern_item = [&](const std::string& item, std::int64_t id, Dict head, List points,
                                      Object back, Dict reflections_of) {
            head.items.emplace_back("ranId", id);
            return TreeItem{item,
                            List{{std::move(head), std::move(points), item}},
                            {{"Comments", List{}},
                             {"Limits", limits},
                             {"Background", std::move(back)},
                             {"Instrument Parameters", List{{instrument, Dict{}}}},
                             {"Sample Parameters", sample_record},
                             {"Peak List", Dict{{{"peaks", List{}}, {"sigDict", Dict{}}}}},
                             {"Index Peak List", List{{List{}, List{}}}},
                             {"Unit Cells List", List{}},
                             {"Reflection Lists", std::move(reflections_of)}}};
        };
        List points{{column(x), column(y), column(weight), column(zeros), column(zeros), column(zeros)}};
        tree.push_back(pattern_item(pattern.name, pattern.id, values, std::move(points),
                                    background(experiment, x, range, relations, fixed_name), std::move(reflections)));
        if (!fixed_name.empty()) {
            for (const auto& other : project.experiments) {
                if ("PWDR " + other->name.value() == fixed_name) {
                    unsupported(name + "the pattern " + other->name.value() + " has the name GSAS-II gives this "
                                                                              "pattern's background");
                }
            }
            const double low = *std::min_element(fixed_curve.begin(), fixed_curve.end());
            const double high = *std::max_element(fixed_curve.begin(), fixed_curve.end());
            Dict fixed_values = plot_values(1., low, high);
            List fixed_points{{column(x), column(fixed_curve), column(std::vector<double>(x.size(), 1.)),
                               column(zeros), column(zeros), column(zeros)}};
            tree.push_back(pattern_item(fixed_name, ids.take(), std::move(fixed_values), std::move(fixed_points),
                                        zero_background(""), Dict{}));
        }
    }

    TreeItem phases{"Phases", Object{}, {}};
    for (std::size_t p = 0; p < project.structures.size(); ++p) {
        const auto& structure = *project.structures[p];
        phases.children.emplace_back(structure.name.value(),
                                     phase_record(structure, tables[p], std::move(phase_histograms[p]), relations));
        if (const auto& magnetic = magnetics[p]) {
            phases.children.emplace_back(magnetic->name,
                                         phase_record(structure, tables[p], std::move(magnetic_histograms[p]),
                                                      relations, &*magnetic, magnetic_d_min[p].value_or(0.)));
            // The two cells are one: GSAS-II's independent A terms of the Laue class tie (cellVary).
            const auto& cell = structure.cell;
            const bool cell_moves = cell_is_moving(cell, relations);
            if (cell_moves) {
                const auto& data = tables[p].entry->at("sgdata");
                const auto laue = data.at("SGLaue").string("SGLaue");
                const auto unique = data.at("SGUniq").string("SGUniq");
                const std::vector<int> terms = cell_tie_terms(laue, unique);
                for (const int a : terms) {
                    const std::string key = "A" + std::to_string(a);
                    relations.same("Phase", tables[p].id, magnetic->id, nullptr, key, nullptr, nullptr);
                }
            }
        }
    }
    tree.push_back(std::move(phases));
    tree[constraints_at].data = relations.constraints();
    conversion_notes(series_backgrounds, segment_backgrounds, magnetics, notes);
    return tree;
}

}  // namespace

std::string gsas_ii_symbol(const Structure& structure) {
    const json::Value* entry = setting_entry(resolved_group(structure));
    return entry ? entry->at("sgdata").at("SpGrp").string("SpGrp") : std::string();
}

std::string export_gsas_ii_project(const Project& stored, const std::string& directory, bool fixed) {
    const Project source = program_export::up_to_date(stored, "GSAS-II");
    Project project = fixed ? program_export::all_fixed(source) : source;
    program_export::Notes notes;
    program_export::beta_tensors_to_u(project, "GSAS-II", false, notes);
    const auto tree = project_tree(project, magnetic_limits(source), notes);
    return program_export::publish(source, "gsas-ii", directory, "project.gpx", [&](const fs::path& folder) {
        std::ofstream out(folder / "project.gpx", std::ios::binary);
        out << gpx::out::project_file(tree);
        out.close();
        if (!out) unsupported("could not write project.gpx");
        notes.write(folder, "GSAS-II", project);
        program_export::write_fit_results(source, folder, "project.gpx", "GSAS-II");
    });
}

}  // namespace edi
