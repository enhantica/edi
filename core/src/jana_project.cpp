// SPDX-License-Identifier: BSD-3-Clause
// A Jana2006 or Jana2020 powder job as an edi project (ADR-0142). A job is files with one stem: `.m50` (cell, symmetry,
// atom types and refine commands), `.m40` (the structure and its refine keys), `.m41` (powder profile, shifts and
// background) and `.m90` (radiation and the measured profile). The record layouts follow GSAS-II's Jana reader and
// the files Jana writes; the meanings follow the Jana2006 Cookbook and Dušek's Jana powder notes. Codes no source
// read defines are refused by name.
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "crysta/magnetic.hpp"
#include "crysta/symmetry.hpp"
#include "edi/ascii_text.hpp"
#include "edi/instrument_file.hpp"
#include "edi/io.hpp"
#include "edi/project_import.hpp"
#include "edi/symmetry.hpp"
#include "fullprof_project_io.hpp"
#include "gsas_project.hpp"
#include "gsas_records.hpp"
#include "identity_bridge.hpp"
#include "import_symmetry.hpp"
#include "instrument_text.hpp"
#include "jana_laws.hpp"
#include "jana_project.hpp"
#include "joined_text.hpp"

namespace edi {
namespace {
using namespace instrument_text;
namespace fs = std::filesystem;

std::vector<std::string> words(const std::string& line) {
    std::istringstream in(line);
    std::vector<std::string> out;
    for (std::string word; in >> word;) out.push_back(word);
    return out;
}

std::string spaced(const std::vector<std::string>& parts) {
    std::string out;
    for (const auto& part : parts) out += (out.empty() ? "" : " ") + part;
    return out;
}

std::string lower(std::string text) {
    for (char& c : text) c = ascii_lower(c);
    return text;
}

double number(const Source& file, const std::string& text, std::size_t line) {
    const auto value = parse_number(text, Grammar::cif);
    if (!value) file.fail("'" + text + "' is not a number", line);
    return *value;
}

// `key value key value ...` lines, as `.m41`, `.m90` and the refine commands write them. A key can have several numbers,
// and one without a value is seen only where a known key or the line's end follows.
struct Header {
    std::map<std::string, std::pair<std::string, std::size_t>> values;
    std::vector<std::string> unknown;  // the pairs whose key is not a known one, as written
    std::size_t end = 0;               // the line after `end`

    void read(const std::vector<std::string>& parts, std::size_t line, const std::set<std::string>& known) {
        for (std::size_t i = 0; i < parts.size();) {
            const std::string& written = parts[i++];
            const std::string key = lower(written);
            std::string value;
            if (i < parts.size() && !known.contains(lower(parts[i]))) value = parts[i++];
            while (!value.empty() && i < parts.size() && parse_number(parts[i], Grammar::cif)) value += " " + parts[i++];
            values[key] = {value, line};
            if (!known.contains(key)) unknown.push_back(value.empty() ? written : detail::joined({written, " ", value}));
        }
    }
    // Switches edi has no counterpart of; the files Jana writes hold them at 0, off.
    void known_when_zero(std::initializer_list<const char*> keys) {
        for (const char* key : keys) {
            const auto it = values.find(key);
            if (it != values.end() && it->second.first != "0") unknown.push_back(detail::joined({key, " ", it->second.first}));
        }
    }
};
Header header(const Source& file, const std::set<std::string>& known, std::size_t from = 0) {
    Header out;
    for (std::size_t n = from; n < file.lines.size(); ++n) {
        const auto parts = words(file.lines[n]);
        if (parts.size() == 1 && lower(parts[0]) == "end") {
            out.end = n + 1;
            return out;
        }
        out.read(parts, n, known);
    }
    file.fail("the header has no 'end' line", file.lines.empty() ? 0 : file.lines.size() - 1);
}

// One note for all the entries of a file that edi does not know.
void note_unknown(const Source& file, const std::vector<std::string>& unknown, const WarningSink& warn) {
    if (unknown.empty() || !warn) return;
    std::string list;
    for (const auto& entry : unknown) list += (list.empty() ? "" : ", ") + entry;
    warn(detail::joined({fs::path(file.path).filename().string(),
                         " holds settings that EasyDiffraction does not know and leaves out: ", list,
                         ". Check whether the model needs them."}));
}

double value_of(const Source& file, const Header& head, const std::string& key, double fallback) {
    const auto it = head.values.find(key);
    return it == head.values.end() ? fallback : number(file, it->second.first, it->second.second);
}

void require(const Source& file, const Header& head, const std::string& key, double neutral, const std::string& what) {
    const auto it = head.values.find(key);
    if (it != head.values.end() && number(file, it->second.first, it->second.second) != neutral) {
        file.fail(what + " (" + key + " " + it->second.first + ") is not read", it->second.second);
    }
}

// Values and their refine keys, as Jana writes a parameter line: up to six 9-column numbers, then one key digit per
// value from column 61 (1 refines).
struct Keyed {
    std::vector<double> values;
    std::string keys;
    std::size_t line = 0;
    bool free(std::size_t i) const { return i < keys.size() && keys[i] == '1'; }
};
Keyed keyed(const Source& file, std::size_t n) {
    if (n >= file.lines.size()) file.fail("the file ends before its parameters", file.lines.empty() ? 0 : file.lines.size() - 1);
    const std::string& line = file.lines[n];
    Keyed out;
    out.line = n;
    const std::string numbers = line.substr(0, std::min<std::size_t>(line.size(), 60));
    for (std::size_t at = 0; at < numbers.size(); at += 9) {
        const std::string field = numbers.substr(at, 9);
        if (words(field).empty()) continue;
        out.values.push_back(number(file, words(field).front(), n));
    }
    if (line.size() > 60) {
        const auto keys = words(line.substr(60));
        if (!keys.empty()) out.keys = keys.front();
    }
    return out;
}

// ---- .m50 -------------------------------------------------------------------------------------------------------

struct Restriction {
    std::vector<std::string> atoms;  // labels, or `O*` and `*` for every atom whose label starts so
    bool occupancy = false;          // the occupancies keep their sum too
    std::size_t line = 0;
};

// An atom type's own f' and f'', where the .m50 gives them.
struct Dispersion {
    std::optional<double> real, imaginary;
    std::size_t line = 0;
};

struct Job {  // NOLINT(bugprone-exception-escape): a structure's move may throw, by the model's rule.
    Structure structure;
    std::vector<std::string> types;
    std::vector<Dispersion> dispersion;  // one for each type
    std::vector<Restriction> restrictions;
    std::vector<std::string> unknown;
    std::string setting_note;  // set where the symbol and the operations name different settings
    std::vector<std::string> polarisation;  // the .m50's polarisation settings, as written
};

// The .m50 records of the space group: `spgroup` symbol and number, `lattice` letter, one `symmetry` line for each
// rotation, and for lattice X its centring vectors in `lattvec` lines. `centro` stands for the operations with the
// inversion at the origin when they are not listed (Jana98 manual, table 9).
struct Symmetry {
    std::string symbol, number, lattice;
    std::size_t line = 0;
    std::vector<std::pair<std::vector<std::string>, std::size_t>> operations, vectors;
    bool centro = false;
};

detail::SymmetryRow symmetry_row(const Source& file, const std::string& triplet, std::size_t line) {
    try {
        const auto operation = crysta::parse_magnetic_operation(triplet + ",+1");
        if (const auto row = detail::symmetry_row(operation.rotation, operation.translation)) return *row;
    } catch (const std::invalid_argument&) {
        // refused below, with its line
    }
    file.fail("'" + spaced(words(file.lines[line])) + "' is not a symmetry operation that is read", line);
}

// Whether `symbol`, written without spaces, is the setting's own name: in full (`P112/a`), or without the 1s of the other
// axes (`P2/a`).
bool names_setting(const std::string& symbol, const crysta::SpaceGroup& group) {
    std::string full, brief;
    for (const auto& part : words(lower(group.name_h_m))) {
        full += part;
        if (part != "1") brief += part;
    }
    return lower(symbol) == full || lower(symbol) == brief;
}

// The table setting whose operations are the ones the file lists. The symbol alone names two crystals where a group has
// two origins, and the file's coordinates belong to its operations. `note` says where the symbol names another setting.
SpaceGroupSettingName space_group(const Source& file, const Symmetry& written, std::string& note) {
    auto groups = crysta::space_groups_named(written.symbol);
    const auto named = groups.size();
    const auto number = integer_word(written.number, Grammar::cif);
    // A name in the table can be the short form of another group's: `P312` is number 149, and number 151 is P 31 1 2.
    bool agrees = groups.empty() || written.number.empty() ||
                  std::any_of(groups.begin(), groups.end(), [&](const auto& group) { return group.it_number == number; });
    for (const auto& setting : space_group_settings()) {
        if (setting.it_number == number) {
            groups.push_back(crysta::resolve_space_group_by_code(setting.it_number, setting.coord_system_code));
            agrees = agrees || names_setting(written.symbol, groups.back());
        }
    }
    if (!agrees) file.fail("the space group " + written.symbol + " is not number " + written.number, written.line);
    if (groups.empty()) file.fail("the space group '" + written.symbol + "' is not read", written.line);
    const auto name_of = [](const crysta::SpaceGroup& group) {
        return SpaceGroupSettingName{group.it_number, group.name_h_m, group.coord_system_code, 0};
    };
    if (written.operations.empty()) {
        if (named == 1) return name_of(groups.front());
        file.fail("the file has no symmetry lines, and '" + written.symbol + "' names several settings", written.line);
    }

    const auto joined = [](const std::vector<std::string>& parts) { return parts[0] + "," + parts[1] + "," + parts[2]; };
    std::set<detail::SymmetryRow> listed, vectors{{1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0}};
    for (const auto& [parts, line] : written.operations) {
        if (parts.size() != 3) file.fail("a symmetry line has " + std::to_string(parts.size()) + " parts, not 3", line);
        auto row = symmetry_row(file, lower(joined(parts)), line);
        listed.insert(row);
        if (!written.centro) continue;
        for (std::size_t i = 0; i < row.size(); ++i) row[i] = i < 9 ? -row[i] : (24 - row[i]) % 24;
        listed.insert(row);
    }
    for (const auto& [parts, line] : written.vectors) {
        if (parts.size() != 3) file.fail("a centring vector has " + std::to_string(parts.size()) + " parts, not 3", line);
        vectors.insert(symmetry_row(file, "x+" + parts[0] + ",y+" + parts[1] + ",z+" + parts[2], line));
    }
    const std::string lattice = written.lattice.empty() ? written.symbol.substr(0, 1) : written.lattice;
    for (std::size_t g = 0; g < groups.size(); ++g) {
        const auto& group = groups[g];
        const auto rows = detail::symmetry_rows(group);
        // The setting's own centring vectors: its operations that do not turn. The file gives the centring by letter.
        std::set<detail::SymmetryRow> centring;
        for (const auto& row : rows) {
            if (std::equal(row.begin(), row.begin() + 9, vectors.begin()->begin())) centring.insert(row);
        }
        const char letter = std::string_view("PABCIFR")[static_cast<std::size_t>(group.centring)];
        if (lower(lattice) == "x" ? centring != vectors : lower(lattice) != lower(std::string(1, letter))) continue;
        std::set<detail::SymmetryRow> all;
        for (const auto& row : listed) {
            for (const auto& vector : centring) {
                auto moved = row;
                for (std::size_t i = 9; i < 12; ++i) moved[i] = (row[i] + vector[i]) % 24;
                all.insert(moved);
            }
        }
        if (all != rows) continue;
        if (g >= named && !names_setting(written.symbol, group)) {
            note = detail::joined({fs::path(file.path).filename().string(), " names the space group ", written.symbol,
                                   ", but its symmetry lines are those of ", group.name_h_m, ". The symmetry lines are used."});
        }
        return name_of(group);
    }
    file.fail("no setting of the space group " + written.symbol + " has the operations of the symmetry and lattice lines", written.line);
}

// The .m50 lines and refine commands that are read here or change no calculated pattern: names, atom colours, listings,
// cycles, weights and reflection choices (the Cookbook's jobs; Jana98 manual, tables 9 and 15 to 18).
const std::set<std::string>& crystal_keys() {
    static const std::set<std::string> keys{"version", "title", "cell", "esdcell", "spgroup", "lattice", "lattvec",
        "lattvect", "centro", "symmetry", "unitsnumb", "chemform", "atlist", "formtab", "atom", "atweight",
        "roundmethod", "lambda", "radtype", "lpfactor", "monangle", "perfmono", "datcolltemp", "end", "refine"};
    return keys;
}
const std::set<std::string>& refine_keys() {
    static const std::set<std::string> keys{"cycles", "nlebail", "damp", "dolebail", "repeat", "fofc", "autkeys",
        "autspec", "fsquare", "print", "corr", "stat", "weight", "unstab", "yomin", "yomax", "siglevel", "twmax",
        "twdiff", "iext", "itype", "itypex", "idistr", "radius"};
    return keys;
}

// The keys of an atom type, on its `atom` line or the lines after it (Jana98 manual, table 9; the Cookbook's jobs and,
// for the hydrogen bonds' `donor` and `acceptor`, Jana2020's). All but f' and f'' change no X-ray pattern.
const std::set<std::string>& atom_keys() {
    static const std::set<std::string> keys{"f'", "f\"", "acceptor", "atweight", "atradius", "atmag", "color", "dmax",
        "donor", "formula", "fneutron"};
    return keys;
}

void atom_items(const Source& file, const std::vector<std::string>& parts, std::size_t line, Job& out) {
    Header items;
    items.read(parts, line, atom_keys());
    Dispersion& held = out.dispersion.back();
    for (const auto& [key, slot] : {std::pair{"f'", &held.real}, {"f\"", &held.imaginary}}) {
        const auto it = items.values.find(key);
        if (it == items.values.end()) continue;
        *slot = number(file, it->second.first, line);
        held.line = line;
    }
    for (const auto& entry : items.unknown) out.unknown.push_back(detail::joined({"atom ", out.types.back(), " ", entry}));
}

Job job(const Source& file) {
    Job out;
    Header commands;
    Symmetry symmetry;
    bool version = false, group = false, cell = false, refine = false, crystal = true;
    for (std::size_t n = 0; n < file.lines.size(); ++n) {
        const auto parts = words(file.lines[n]);
        if (parts.empty() || parts[0].starts_with("*")) continue;
        const std::string key = lower(parts[0]);
        if (refine) {
            if (key == "end") {
                refine = false;
            } else if (key == "restric") {
                // `restric <atoms> <code> <atoms>`: code 2 keeps the ADPs equal and the occupancies complementary
                // (Cookbook, split atoms); code 12 keeps only the ADPs equal, coordinates and occupancies free
                // (Cookbook pp. 639, 647, 699). Other codes are not defined by a source this reader follows.
                Restriction r;
                r.line = n;
                std::string code;
                for (std::size_t i = 1; i < parts.size(); ++i) {
                    if (!parts[i].empty() && std::isdigit(static_cast<unsigned char>(parts[i][0]))) code = parts[i];
                    else r.atoms.push_back(parts[i]);
                }
                if (code != "2" && code != "12") file.fail("the restriction code '" + code + "' of '" + file.lines[n] + "' is not read", n);
                r.occupancy = code == "2";
                out.restrictions.push_back(r);
            } else if (key == "equation" || key == "keep" || key == "fixed" || key == "rigid" || key == "restrain") {
                file.fail("the refine command '" + parts[0] + "' is not read", n);
            } else {
                commands.read(parts, n, refine_keys());
            }
            continue;
        }
        // The settings of the polarisation can follow another on its line.
        if (crystal && key != "title") {
            for (std::size_t i = 0; i < parts.size(); ++i) {
                const std::string name = lower(parts[i]);
                if (name != "lpfactor" && name != "monangle" && name != "perfmono") continue;
                out.polarisation.push_back(i + 1 < parts.size() ? name + " " + parts[i + 1] : name);
            }
        }
        if (key == "version") {
            if (parts.size() < 2 || (parts[1] != "Jana2006" && parts[1] != "Jana2020")) {
                file.fail("the version line names " + (parts.size() > 1 ? parts[1] : std::string("nothing")) + "; Jana2006 and Jana2020 are read", n);
            }
            version = true;
        } else if (key == "cell") {
            if (parts.size() != 7) file.fail("the cell line has " + std::to_string(parts.size() - 1) + " values", n);
            const auto parameters = out.structure.cell.parameters();
            for (std::size_t i = 0; i < 6; ++i) take_value(*parameters[i], number(file, parts[i + 1], n));
            cell = true;
        } else if (key == "spgroup") {
            if (parts.size() < 2) file.fail("the spgroup line has no symbol", n);
            symmetry.symbol = parts[1];
            symmetry.number = parts.size() > 2 ? parts[2] : std::string();
            symmetry.line = n;
            group = true;
        } else if (key == "lattice") {
            symmetry.lattice = parts.size() > 1 ? parts[1] : std::string();
        } else if (key == "symmetry") {
            symmetry.operations.push_back({{parts.begin() + 1, parts.end()}, n});
        } else if (key == "lattvec" || key == "lattvect") {
            symmetry.vectors.push_back({{parts.begin() + 1, parts.end()}, n});
        } else if (key == "centro") {
            symmetry.centro = true;
        } else if (key == "atom") {
            if (parts.size() < 2) file.fail("the atom line has no type", n);
            out.types.push_back(parts[1]);
            out.dispersion.emplace_back();
            atom_items(file, {parts.begin() + 2, parts.end()}, n, out);
        } else if (crystal && !out.types.empty() && atom_keys().contains(key)) {
            atom_items(file, parts, n, out);
        } else if (key == "qi" || key == "qr" || key == "commen" || key == "phase" || key == "magnetic") {
            file.fail("'" + parts[0] + "' (modulated, composite, multiphase or magnetic jobs) is not read", n);
        } else if (key == "refine") {
            refine = true;
        } else if (key == "end") {
            crystal = false;  // the commands of Jana's other programs follow
        } else if (crystal && !crystal_keys().contains(key) && !parse_number(key, Grammar::cif)) {
            out.unknown.push_back(spaced(parts));
        }
    }
    if (const auto it = commands.values.find("dolebail"); it != commands.values.end() && it->second.first != "0") {
        file.fail("a Le Bail refinement (dolebail) is not read; edi imports Rietveld models", it->second.second);
    }
    require(file, commands, "iext", 0., "an extinction correction");
    out.unknown.insert(out.unknown.end(), commands.unknown.begin(), commands.unknown.end());
    if (!version) file.fail("the file has no Version line; Jana2000 jobs (B and beta units) are not read", 0);
    if (!cell) file.fail("the file has no cell line", 0);
    if (!group) file.fail("the file has no spgroup line", 0);
    if (out.types.empty()) file.fail("the file has no atom types", 0);
    assign_space_group_setting(out.structure.space_group, space_group(file, symmetry, out.setting_note), true);
    return out;
}

// ---- .m40 -------------------------------------------------------------------------------------------------------

struct Model {
    double scale = 1.;
    bool scale_free = false;
};

// The header's first number is the atom count; four lines of overall parameters follow, the first holding the scale
// (as GSAS-II's reader skips them). Each atom is a line with label, type index, ADP order, x y z and `ai`, then its ADP
// line: Uiso, or six Uij in Å². `ai` is the occupancy reduced by the site's multiplicity (Cookbook: an atom on a
// mirror plane has 0.5).
Model atoms(const Source& file, Job& job) {
    Model out;
    if (file.lines.empty()) file.fail("the file is empty", 0);
    const auto head = words(file.lines[0]);
    if (head.empty()) file.fail("the header line is empty", 0);
    const int count = static_cast<int>(number(file, head[0], 0));
    if (count < 1) file.fail("the job has no atoms", 0);
    if (head.size() > 1 && head[1] != "0") file.fail("molecules are not read", 0);
    const Keyed overall = keyed(file, 1);
    out.scale = overall.values.empty() ? 1. : overall.values[0];
    out.scale_free = overall.free(0);
    std::size_t n = 5;
    for (int a = 0; a < count; ++a, n += 2) {
        if (n + 1 >= file.lines.size()) file.fail("the file ends before atom " + std::to_string(a + 1), file.lines.size() - 1);
        const std::string& line = file.lines[n];
        const auto cut = [&](std::size_t from, std::size_t to) { return from < line.size() ? line.substr(from, to - from) : std::string(); };
        AtomSite site;
        const std::string label = words(cut(0, 8)).empty() ? std::string() : words(cut(0, 8)).front();
        site.id = detail::imported_name(label, "atom_");
        const auto ints = words(cut(8, 18));
        if (ints.size() < 2) file.fail("atom " + label + " has no type and ADP order", n);
        const int type = static_cast<int>(number(file, ints[0], n));
        const int order = static_cast<int>(number(file, ints[1], n));
        if (type < 1 || type > static_cast<int>(job.types.size())) file.fail("atom " + label + " has type " + ints[0] + ", not one in the .m50", n);
        site.type_symbol = detail::gsas_ion_symbol(job.types[static_cast<std::size_t>(type - 1)]);
        const auto column = [&](std::size_t from, const char* what) {
            const auto field = words(cut(from, from + 9));
            if (field.empty()) file.fail("atom " + label + " has no " + what + "; its line ends too soon", n);
            return number(file, field.front(), n);
        };
        const double ai = column(18, "ai");
        take_value(site.fract_x, column(27, "x"));
        take_value(site.fract_y, column(36, "y"));
        take_value(site.fract_z, column(45, "z"));
        const Keyed adp = keyed(file, n + 1);
        // The ai, x, y, z keys sit on the atom line, or ahead of the ADP keys on the next one (Jana2020).
        std::string position_keys = line.size() > 60 && !words(line.substr(60)).empty() ? words(line.substr(60)).front() : std::string();
        std::string adp_keys = adp.keys;
        // The line has room for six ADP keys whatever the order, so an isotropic atom's may be one or six.
        if (position_keys.empty() && (adp_keys.size() == 10 || (order == 1 && adp_keys.size() == 5))) {
            position_keys = adp_keys.substr(0, 4);
            adp_keys = adp_keys.substr(4);
        }
        const auto key = [](const std::string& keys, std::size_t i) { return i < keys.size() && keys[i] == '1'; };
        site.occupancy.free = key(position_keys, 0);
        site.fract_x.free = key(position_keys, 1);
        site.fract_y.free = key(position_keys, 2);
        site.fract_z.free = key(position_keys, 3);
        if (order == 1) {
            if (adp.values.empty()) file.fail("atom " + label + " has no Uiso", n + 1);
            site.adp_type = "Uiso";
            take_value(site.adp_iso, adp.values[0]);
            site.adp_iso.free = key(adp_keys, 0);
        } else if (order == 2) {
            if (adp.values.size() != 6) file.fail("atom " + label + " has not six Uij", n + 1);
            site.adp_type = "Uani";
            AtomSiteAniso tensor;
            tensor.id = site.id.value();
            // Jana lists U11 U22 U33 U12 U13 U23, edi's order.
            const auto components = tensor.parameters();
            for (std::size_t i = 0; i < 6; ++i) {
                take_value(*components[i], adp.values[i]);
                components[i]->free = key(adp_keys, i);
            }
            job.structure.atom_site_aniso.push_back(tensor);
        } else {
            file.fail("atom " + label + " has ADP order " + ints[1] + "; 1 and 2 are read", n);
        }
        site.wyckoff_letter = detail::inferred_wyckoff_letter(job.structure, site);
        const auto geometry = detail::fullprof_site_geometry(job.structure, site);
        if (geometry.site_multiplicity < 1) file.fail("atom " + label + " has no site multiplicity", n);
        site.occupancy.value = ai * geometry.general_multiplicity / geometry.site_multiplicity;
        job.structure.atom_sites.push_back(site);
        // Lines after the ADP line (anharmonic, multipoles, modulation) are not read.
        if (n + 2 < file.lines.size()) {
            const auto next = words(file.lines[n + 2]);
            if (a + 1 < count && !next.empty() && parse_number(next[0], Grammar::cif)) {
                file.fail("atom " + label + " has more lines than position and ADP (modulation, anharmonic or multipoles)", n + 2);
            }
        }
    }
    detail::assign_letters(job.structure);
    if (!job.structure.atom_site_aniso.empty()) complete_atom_site_aniso(job.structure);
    return out;
}

// ---- .m41 -------------------------------------------------------------------------------------------------------

struct Profile {
    Header head;
    std::map<std::string, Keyed> blocks;  // by its comment, lower case: "shift", "cell", "gaussian", ...
    std::vector<std::string> unknown;
};

// The .m41 keys that are read, or that change nothing here: the peak range, the Le Bail settings, and the form of an
// asymmetry or absorption, which is refused itself.
const std::set<std::string>& profile_keys() {
    static const std::set<std::string> keys{"bckgtype", "bckgnum", "manbckg", "proffun", "asymm", "strain",
        "rough", "illum", "focusbb", "absor", "mir", "cutoff", "wtlebail", "uklebail", "usehs", "useinvx",
        "splitprof", "partbroad", "skipfrdl"};
    return keys;
}
const std::set<std::string>& profile_blocks() {
    static const std::set<std::string> keys{"shift", "cell", "gaussian", "lorentzian", "background", "asymmetry"};
    return keys;
}

Profile profile(const Source& file) {
    Profile out;
    out.head = header(file, profile_keys());
    out.head.known_when_zero({"useinvx", "splitprof", "partbroad", "skipfrdl"});
    out.unknown = out.head.unknown;
    std::string name;
    std::map<std::string, std::string> titles;
    for (std::size_t n = out.head.end; n < file.lines.size(); ++n) {
        const std::string& line = file.lines[n];
        if (line.starts_with("---")) break;  // the s.u. block
        if (line.starts_with("*")) continue;
        if (line.starts_with("#")) {
            const auto parts = words(line.substr(1));
            name = parts.empty() ? std::string() : lower(parts[0]);
            titles.emplace(name, spaced(parts));
            continue;
        }
        if (name.empty()) continue;
        if (!out.blocks.contains(name)) {
            out.blocks[name] = keyed(file, n);
        } else {
            // A block runs on over as many lines as it needs, each with its own keys.
            Keyed& block = out.blocks[name];
            const Keyed more = keyed(file, n);
            block.keys.resize(block.values.size(), '0');
            block.values.insert(block.values.end(), more.values.begin(), more.values.end());
            block.keys += more.keys;
        }
    }
    // Every block holds terms of the calculated profile, so an unknown one can only be left out while it is fixed and
    // changes nothing: at 0, or with the first value 1 for a preferred orientation (the March-Dollase function).
    for (const auto& [key, block] : out.blocks) {
        if (profile_blocks().contains(key)) continue;
        auto first = block.values.begin();
        if (key == "preferred" && first != block.values.end() && *first == 1.) ++first;
        if (block.keys.find('1') != std::string::npos ||
            std::any_of(first, block.values.end(), [](double v) { return v != 0.; })) {
            file.fail("the parameter block '" + titles[key] + "' is not read", block.line);
        }
        out.unknown.push_back(titles[key]);
    }
    return out;
}

// ---- .m90 -------------------------------------------------------------------------------------------------------

const std::set<std::string>& pattern_keys() {
    static const std::set<std::string> keys{"nref", "radtype", "dattype", "pwdmethod", "lambda", "lpfactor",
        "nalpha", "kalpha1", "kalpha2", "kalphar", "datcolltemp"};
    return keys;
}

struct Pattern {
    Header head;
    std::vector<double> x, y, su;
    std::size_t estimated = 0, left_out = 0;  // points without a standard uncertainty, with counts and without
};

Pattern pattern(const Source& file) {
    Pattern out;
    std::size_t start = 0;
    while (start < file.lines.size() && !lower(file.lines[start]).starts_with("datblock")) ++start;
    if (start == file.lines.size()) file.fail("the file has no datblock", 0);
    out.head = header(file, pattern_keys(), start + 1);
    for (std::size_t n = out.head.end; n < file.lines.size(); ++n) {
        const auto parts = words(file.lines[n]);
        if (parts.empty()) continue;
        if (lower(parts[0]) == "data") {
            if (!out.x.empty()) file.fail("the file holds a second data block; one is read", n);
            continue;
        }
        if (lower(parts[0]) == "datblock") file.fail("the file holds a second data block; one is read", n);
        if (parts.size() < 3) file.fail("a point has fewer than three columns (2θ, I, σ)", n);
        const double y = number(file, parts[1], n);
        double s = number(file, parts[2], n);
        // Data imported without a standard uncertainty have 0 here. Jana then takes the square root of the intensity,
        // and does not use a point whose intensity is 0 as well (ADR-0142).
        if (s == 0. && y > 0.) {
            s = std::sqrt(y);
            ++out.estimated;
        }
        if (!(s > 0.)) {
            ++out.left_out;
            continue;
        }
        out.x.push_back(number(file, parts[0], n));
        out.y.push_back(y);
        out.su.push_back(s);
    }
    if (out.x.size() < 2) file.fail("the file holds fewer than two used points", out.head.end);
    return out;
}

// The beam edi assumes for the job, and the .m50's polarisation settings, whose formula no source gives (ADR-0142).
void note_polarisation(const Source& m50, const std::vector<std::string>& settings, const WarningSink& warn) {
    if (!warn) return;
    std::string note = "The beam is taken as unpolarised, as from a laboratory tube: polarization coefficient 0.5, no "
                       "monochromator.";
    if (!settings.empty()) {
        note += " " + fs::path(m50.path).filename().string() + " has polarisation settings that are not used: ";
        for (std::size_t i = 0; i < settings.size(); ++i) note += (i == 0 ? "" : ", ") + settings[i];
        note += ".";
    }
    warn(note + " Set the monochromator's 2θ if there is one, and the coefficient to 0 for a synchrotron beam.");
}

void note_uncertainties(const Source& file, const Pattern& data, const WarningSink& warn) {
    if (!warn || data.estimated + data.left_out == 0) return;
    std::string note = fs::path(file.path).filename().string() + " has points without a standard uncertainty.";
    if (data.estimated > 0) note += " Set to the square root of the intensity, as Jana does: " + std::to_string(data.estimated) + ".";
    if (data.left_out > 0) note += " Left out, as their intensity is 0 too: " + std::to_string(data.left_out) + ".";
    warn(note);
}

// The radiation and profile as `.edi` text, read by edi's own reader as every instrument file is.
InstrumentFile instrument(const Source& m41, const Profile& prof, const Source& m90, const Pattern& data) {
    const Header& head = data.head;
    require(m90, head, "radtype", 1., "a radiation other than X-rays");
    // The method Jana's import asks for, by its place in that list: 1 Debye-Scherrer, 2 Bragg-Brentano with a fixed
    // divergence slit, 3 with a variable one, whose intensities edi cannot correct. 0 is a method not stated.
    if (const auto method = head.values.find("pwdmethod"); method != head.values.end()) {
        const double code = number(m90, method->second.first, method->second.second);
        if (code != 0. && code != 1. && code != 2.) {
            // No published job holds a 3, so the message says what the reason rests on.
            const std::string why = code == 3. ? "; by its place in Jana's list it is a variable divergence slit, "
                                                 "which edi has no correction for"
                                               : "";
            m90.fail("the measuring method (pwdmethod " + method->second.first + ") is not read" + why,
                     method->second.second);
        }
    }
    // lpfactor and perfmono (the monochromator's perfectness) have no formula in a source this reader follows.
    const auto lp = head.values.find("lpfactor");
    if (lp != head.values.end()) {
        m90.fail("the Lorentz-polarisation setting lpfactor " + lp->second.first + " is not read", lp->second.second);
    }
    require(m41, prof.head, "asymm", 0., "a peak asymmetry");
    require(m41, prof.head, "strain", 0., "anisotropic strain");
    require(m41, prof.head, "rough", 0., "a surface roughness correction");
    require(m41, prof.head, "illum", 0., "an illuminated-length correction");
    require(m41, prof.head, "focusbb", 0., "a Bragg-Brentano focusing correction");
    require(m41, prof.head, "absor", 0., "a sample absorption correction");
    require(m41, prof.head, "manbckg", 0., "a manual background");
    require(m41, prof.head, "proffun", 3., "a profile other than pseudo-Voigt");
    const auto gaussian = prof.blocks.find("gaussian");
    const auto lorentzian = prof.blocks.find("lorentzian");
    if (gaussian == prof.blocks.end() || gaussian->second.values.size() != 4) m41.fail("the file has no Gaussian parameters (U V W P)", 0);
    if (lorentzian == prof.blocks.end() || lorentzian->second.values.size() != 4) m41.fail("the file has no Lorentzian parameters (LX LXe LY LYe)", 0);
    const auto& g = gaussian->second.values;
    const auto& l = lorentzian->second.values;
    if (g[3] != 0.) m41.fail("the Gaussian P term (1/cos²θ) is not read", gaussian->second.line);
    if (l[1] != 0. || l[3] != 0.) m41.fail("anisotropic Lorentzian terms (LXe, LYe) are not read", lorentzian->second.line);
    Bank bank;
    bank.line("_experiment_type.sample_form powder");
    bank.line("_experiment_type.beam_mode 'constant wavelength'");
    bank.line("_experiment_type.radiation_probe xray");
    bank.line("_experiment_type.scattering_type bragg");
    // An unpolarised laboratory beam, as the TOPAS and MAUD imports take it. No setting read here tells a synchrotron's.
    bank.item("_instrument.setup_polarization_coefficient", 0.5);
    // GU GV GW are Gaussian variances in 0.0001 deg² and LX (1/cos θ), LY (tan θ) Lorentzian widths in 0.01 deg, as
    // GSAS's (Dušek, Jana powder notes).
    detail::cw_widths(bank, g[0], g[1], g[2], l[0], l[2], 0., 0., 0., false);
    if (value_of(m90, head, "nalpha", 1.) == 2.) {
        bank.item("_instrument.setup_wavelength", value_of(m90, head, "kalpha1", 0.));
        bank.item("_instrument.setup_wavelength_2", value_of(m90, head, "kalpha2", 0.));
        bank.item("_instrument.setup_wavelength_2_to_1_ratio", value_of(m90, head, "kalphar", 0.5));
    } else {
        bank.item("_instrument.setup_wavelength", value_of(m90, head, "lambda", 0.));
    }
    const auto shift = prof.blocks.find("shift");
    if (shift != prof.blocks.end()) {
        const auto& s = shift->second.values;
        // shift is the zero in 0.01 deg, added to the calculated position. sycos and sysin have no unit stated.
        if (s.size() > 1 && (s[1] != 0. || shift->second.free(1))) m41.fail("the sycos shift is not read", shift->second.line);
        if (s.size() > 2 && (s[2] != 0. || shift->second.free(2))) m41.fail("the sysin shift is not read", shift->second.line);
        bank.item("_instrument.calib_twotheta_offset", s.empty() ? 0. : s[0] / 100.);
        bank.computed({"_instrument.calib_twotheta_offset"});
    }
    return instrument_file(m90.path, "jana", {bank});
}

// Jana's background type 1 is a series of `bckgnum` Legendre polynomials (Cookbook p. 183), orthonormal on [-1, +1]
// with the measured 2θ interval mapped linearly onto it (Dušek, Jana powder notes p. 14): p_n = √((2n+1)/2) P_n.
// edi holds a Chebyshev series on the same interval, so the same polynomial is rewritten in T_k exactly.
void background(const Source& m41, const Profile& prof, const Pattern& data, BraggPdExperiment& experiment) {
    const double count = value_of(m41, prof.head, "bckgnum", 0.);
    if (count == 0.) return;
    const std::string written = prof.head.values.at("bckgnum").first;
    require(m41, prof.head, "bckgtype", 1., "a background other than Legendre polynomials");
    const auto block = prof.blocks.find("background");
    if (count < 0. || count != std::floor(count) || count > 36.) {
        m41.fail("a Jana background has 1 to 36 terms, not " + written, prof.head.values.at("bckgnum").second);
    }
    const auto n = static_cast<std::size_t>(count);
    if (block == prof.blocks.end() || block->second.values.size() < n) {
        m41.fail("the background parameters hold fewer than bckgnum " + written + " terms", 0);
    }
    const Keyed& terms = block->second;
    std::size_t refined = 0;
    for (std::size_t i = 0; i < n; ++i) refined += terms.free(i) ? 1U : 0U;
    // A Chebyshev term mixes every Legendre term of its degree and above, so only all or none can be refined.
    if (refined != 0 && refined != n) m41.fail("some background terms are refined and others fixed; edi refines all or none", terms.line);
    const auto coefficients = jana::chebyshev_from_jana({terms.values.begin(), terms.values.begin() + static_cast<std::ptrdiff_t>(n)});
    experiment.background_type = "chebyshev";
    experiment.background_x_min = *std::min_element(data.x.begin(), data.x.end());
    experiment.background_x_max = *std::max_element(data.x.begin(), data.x.end());
    experiment.background_terms.clear();
    for (std::size_t k = 0; k < n; ++k) {
        PolynomialTerm term;
        term.id = std::to_string(k + 1);
        term.order = static_cast<int>(k);
        term.coef.value = coefficients[k];
        term.coef.free = refined != 0;
        experiment.background_terms.push_back(term);
    }
}

// The four files of a job, found beside the one the user opened.
fs::path companion(const std::string& path, const std::string& suffix) {
    const fs::path opened(path);
    return detail::sibling_file(opened, opened.stem().string() + suffix, [&] {
        throw IoError("several files beside " + path + " match " + opened.stem().string() + suffix);
    });
}

Project convert(const std::string& path, const WarningSink& warn) {
    std::map<std::string, fs::path> files;
    for (const char* suffix : {".m50", ".m40", ".m41", ".m90"}) {
        files[suffix] = companion(path, suffix);
        if (files[suffix].empty()) Source(path).fail("the job has no " + fs::path(path).stem().string() + suffix + " beside it", 0);
    }
    const Source m50(files[".m50"].string()), m40(files[".m40"].string()), m41(files[".m41"].string()), m90(files[".m90"].string());
    Job jana = job(m50);
    jana.structure.name = detail::imported_name(fs::path(path).stem().string(), "phase_");
    const Model model = atoms(m40, jana);
    const Profile prof = profile(m41);
    const auto cell = prof.blocks.find("cell");
    if (cell != prof.blocks.end()) {
        if (cell->second.values.size() != 6) m41.fail("the cell parameters are not six", cell->second.line);
        const auto parameters = jana.structure.cell.parameters();
        for (std::size_t i = 0; i < 6; ++i) {
            take_value(*parameters[i], cell->second.values[i]);
            parameters[i]->free = cell->second.free(i);
        }
    }
    for (const auto& tie : structure_ties(jana.structure)) {
        if (tie.kind != TieKind::Independent) const_cast<Parameter*>(tie.parameter)->free = false;
    }
    const Pattern data = pattern(m90);

    BraggPdExperiment experiment = detail::imported_cw_powder_experiment(RadiationProbeEnum::XRAY);
    try {
        apply_instrument_file(experiment, instrument(m41, prof, m90, data));
    } catch (const std::invalid_argument& error) {
        m90.fail(error.what(), 0);
    }
    experiment.instrument_file_name.clear();
    experiment.instrument_file_format.clear();
    experiment.instrument_file_bank.clear();
    experiment.instrument_file_note.clear();
    experiment.instrument_file_items.clear();
    for (auto* parameter : experiment.parameters()) parameter->free = false;
    const auto gaussian = prof.blocks.at("gaussian");
    const auto lorentzian = prof.blocks.at("lorentzian");
    const auto refine = [](OptionalParameter& slot, bool free) { if (slot) slot->free = free; };
    refine(experiment.peak.broad_gauss_u, gaussian.free(0));
    refine(experiment.peak.broad_gauss_v, gaussian.free(1));
    refine(experiment.peak.broad_gauss_w, gaussian.free(2));
    refine(experiment.peak.broad_lorentz_y, lorentzian.free(0));
    refine(experiment.peak.broad_lorentz_x, lorentzian.free(2));
    if (const auto shift = prof.blocks.find("shift"); shift != prof.blocks.end()) {
        refine(experiment.instrument.calib_twotheta_offset, shift->second.free(0));
    }
    background(m41, prof, data, experiment);
    experiment.xray_form_factor = "it1992";
    std::optional<detail::DispersionDifference> replaced;
    const double wavelength = experiment.instrument.setup_wavelength->value.get();
    for (std::size_t i = 0; i < jana.types.size(); ++i) {
        const Dispersion& own = jana.dispersion[i];
        const std::string type = detail::gsas_ion_symbol(jana.types[i]);
        if ((!own.real && !own.imaginary) ||
            std::none_of(jana.structure.atom_sites.begin(), jana.structure.atom_sites.end(),
                         [&](const auto& site) { return site->type_symbol.value() == type; })) continue;
        if (const auto held = detail::dispersion_difference(type, wavelength, 0., own.real, own.imaginary, "Jana");
            held && held->share >= 0.01) {
            m50.fail(detail::unread_dispersion("the job", "f' and f\" of the atom type", *held), own.line);
        }
        const auto held = detail::dispersion_difference(type, wavelength, data.x.back(), own.real, own.imaginary, "Jana");
        if (held && held->share >= 0.001 && (!replaced || held->share > replaced->share)) replaced = held;
    }
    if (warn && replaced) warn(detail::replaced_dispersion("The job", "f' and f\" of the atom type", *replaced));
    PdDataBase observations;
    observations.two_theta = data.x;
    observations.intensity_meas = data.y;
    observations.intensity_meas_su = data.su;
    experiment.data = std::move(observations);
    experiment.name = detail::imported_name(fs::path(path).stem().string() + "_data", "data_");

    LinkedStructure link;
    link.structure_id = jana.structure.name.value();
    take_value(link.scale, model.scale);
    link.scale.free = model.scale_free;
    experiment.linked_structures.push_back(link);
    if (warn && !jana.setting_note.empty()) warn(jana.setting_note);
    note_unknown(m50, jana.unknown, warn);
    note_unknown(m41, prof.unknown, warn);
    note_unknown(m90, data.head.unknown, warn);
    note_uncertainties(m90, data, warn);
    note_polarisation(m50, jana.polarisation, warn);
    if (warn) warn("The Jana scale is taken as written; refine the scale before comparing the fit with Jana's.");

    Project project = empty_project("jana_import", {});
    project.fitting_mode = "single";
    add_loaded_structure(project, jana.structure);
    add_loaded_experiment(project, std::move(experiment));

    // A restriction's ADPs follow its first atom; with code 2 the occupancies also keep their sum.
    std::vector<detail::SharedShiftGroup> groups;
    auto& held = *project.structures.front();
    const auto sites = [&](const Restriction& r) {
        std::vector<AtomSite*> out;
        for (const std::string& name : r.atoms) {
            const bool prefix = name.ends_with('*');
            const std::string start = prefix ? name.substr(0, name.size() - 1) : name;
            const std::size_t before = out.size();
            for (auto& atom : held.atom_sites) {
                const std::string& label = atom->id.value();
                if ((prefix ? label.starts_with(start) : label == name) &&
                    std::find(out.begin(), out.end(), atom.get()) == out.end()) {
                    out.push_back(atom.get());
                }
            }
            if (out.size() == before) m50.fail("the restriction names " + name + ", which no atom of the .m40 matches", r.line);
        }
        return out;
    };
    for (const auto& r : jana.restrictions) {
        const std::vector<AtomSite*> atoms = sites(r);
        if (atoms.size() < 2) {
            // `restric * 12` on a one-atom structure ties nothing.
            if (std::any_of(r.atoms.begin(), r.atoms.end(), [](const std::string& a) { return a.ends_with('*'); })) continue;
            m50.fail("a restriction needs two atoms", r.line);
        }
        AtomSite& first = *atoms.front();
        detail::SharedShiftGroup adp{"jana_adp_" + first.id.value(), {}};
        detail::SharedShiftGroup occupancy{"jana_occ_" + first.id.value(), {}};
        double leader_factor = 1.;
        for (std::size_t i = 0; i < atoms.size(); ++i) {
            AtomSite& atom = *atoms[i];
            if (atom.adp_type.value() != "Uiso") m50.fail("a restriction of anisotropic atoms is not read", r.line);
            if (i > 0) atom.adp_iso.value = first.adp_iso.value.get();
            adp.members.push_back({&atom.adp_iso, 1., atom.id.value() + ".adp_iso"});
            // The sum Jana keeps is of ai; each occupancy is ai times its site's general over site multiplicity.
            const auto geometry = detail::fullprof_site_geometry(held, atom);
            const double factor = static_cast<double>(geometry.general_multiplicity) / geometry.site_multiplicity;
            if (i == 0) leader_factor = factor;
            occupancy.members.push_back({&atom.occupancy,
                                         i == 0 ? 1. : -factor / leader_factor / static_cast<double>(atoms.size() - 1),
                                         atom.id.value() + ".occupancy"});
        }
        if (first.adp_iso.free.get()) {
            for (auto& member : adp.members) member.parameter->free = true;
            groups.push_back(adp);
        }
        if (r.occupancy && first.occupancy.free.get()) {
            for (auto& member : occupancy.members) member.parameter->free = true;
            groups.push_back(occupancy);
        }
    }
    if (!groups.empty()) {
        detail::add_shared_shift_relations(project, groups, [&](const std::string& member) {
            m50.fail("the restricted parameter " + member + " has no name", 0);
        });
    }
    detail::place_sites(project);
    if (!groups.empty()) {
        if (!apply_relations(project)) m50.fail("the Jana restrictions cannot be held as EasyDiffraction relations: " + relation_problem(project), 0);
        refresh_relations(project);
    }
    return project;
}

}  // namespace

namespace detail {
Project import_jana_project(const std::string& path, const WarningSink& on_warning) {
    return reading_file(path, [&] { return convert(path, on_warning); });
}
}  // namespace detail
}  // namespace edi
