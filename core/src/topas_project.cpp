// SPDX-License-Identifier: BSD-3-Clause
// A TOPAS input file (`.inp`) as an edi project (ADR-0142). TOPAS reads a free-form language of keywords, macros and
// named parameters; this file reads the part of it a Rietveld refinement of one X-ray pattern uses, with the meanings
// the TOPAS Technical Reference gives, and refuses any other keyword by name. `@` or a name refines a value, `!name`
// or a bare number keeps it; one name used in several places is one value.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "edi/instrument_file.hpp"
#include "edi/io.hpp"
#include "edi/project_import.hpp"
#include "edi/symmetry.hpp"
#include "fullprof_project_io.hpp"
#include "gsas_project.hpp"
#include "identity_bridge.hpp"
#include "import_symmetry.hpp"
#include "instrument_text.hpp"
#include "topas_project.hpp"

namespace edi {
namespace {
using namespace instrument_text;
namespace fs = std::filesystem;

struct Token {
    std::string text;
    std::size_t line = 0;
    bool string = false;  // written in double quotes
};

struct Inp {
    Source& file;
    std::vector<Token> tokens;
    std::size_t at = 0;

    bool done() const { return at >= tokens.size(); }
    const Token& peek(std::size_t ahead = 0) const {
        static const Token end{"", 0, false};
        return at + ahead < tokens.size() ? tokens[at + ahead] : end;
    }
    const Token& next() {
        if (done()) file.fail("the file ends inside a statement", file.lines.empty() ? 0 : file.lines.size() - 1);
        return tokens[at++];
    }
    void expect(const std::string& text) {
        const Token& token = next();
        if (token.text != text) file.fail("'" + text + "' is expected, not '" + token.text + "'", token.line);
    }
};

// TOPAS comments run from `'` to the end of the line or between `/*` and `*/`. A `#` line is the preprocessor
// (#include, #define, #ifdef), which this reader does not run.
std::vector<Token> tokens_of(const Source& file) {
    std::vector<Token> out;
    bool block = false;
    for (std::size_t n = 0; n < file.lines.size(); ++n) {
        const std::string& line = file.lines[n];
        for (std::size_t i = 0; i < line.size();) {
            if (block) {
                const auto close = line.find("*/", i);
                if (close == std::string::npos) break;
                block = false;
                i = close + 2;
                continue;
            }
            const char c = line[i];
            if (std::isspace(static_cast<unsigned char>(c))) { ++i; continue; }
            if (c == '\'') break;
            if (line.compare(i, 2, "/*") == 0) { block = true; i += 2; continue; }
            if (c == '#') {
                const auto end = line.find_first_of(" \t", i);
                file.fail("the preprocessor directive " + line.substr(i, end == std::string::npos ? end : end - i) +
                              " is not read; expand it in TOPAS first", n);
            }
            if (c == '"') {
                const auto close = line.find('"', i + 1);
                if (close == std::string::npos) file.fail("a string is not closed", n);
                out.push_back({line.substr(i + 1, close - i - 1), n, true});
                i = close + 1;
                continue;
            }
            if (std::string("(){},;=@!").find(c) != std::string::npos) {
                out.push_back({std::string(1, c), n, false});
                ++i;
                continue;
            }
            std::size_t end = i;
            while (end < line.size() && !std::isspace(static_cast<unsigned char>(line[end])) &&
                   std::string("(){},;=@!'\"").find(line[end]) == std::string::npos) {
                ++end;
            }
            out.push_back({line.substr(i, end - i), n, false});
            i = end;
        }
    }
    return out;
}

// A TOPAS number, as TOPAS writes a refined one: `0.0078538806`` or `5.43094`_0.00012`.
std::optional<double> number_of(const std::string& text) {
    const auto cut = text.find_first_of("`_");
    return parse_number(text.substr(0, cut), Grammar::cif);
}

// One value in the file: its number, whether TOPAS refines it and the name it shares.
struct Value {
    double number = 0.;
    bool free = false;
    std::string name;
    std::size_t line = 0;
};

// The limits and options TOPAS writes after a value; none changes the value.
void skip_limits(Inp& inp) {
    static const std::set<std::string> words{"min", "max", "del", "update", "stop_when", "val_on_continue"};
    while (!inp.done() && words.contains(inp.peek().text)) {
        inp.next();
        if (inp.peek().text == "=") {
            while (!inp.done() && inp.next().text != ";") {}
        } else {
            inp.next();
        }
    }
}

// `[@|name|!name] number`; an equation (`= ...;`) is refused.
Value value(Inp& inp) {
    Value out;
    const Token& first = inp.next();
    out.line = first.line;
    const Token* number = &first;
    if (first.text == "@") {
        out.free = true;
        number = &inp.next();
    } else if (first.text == "!") {
        out.name = inp.next().text;
        number = &inp.next();
    } else if (!number_of(first.text) && first.text != "=") {
        out.name = first.text;
        out.free = true;
        number = &inp.next();
    }
    if (number->text == "=") inp.file.fail("a parameter given by an equation is not read", number->line);
    const auto parsed = number_of(number->text);
    if (!parsed) inp.file.fail("'" + number->text + "' is not a number", number->line);
    out.number = *parsed;
    skip_limits(inp);
    return out;
}

// A macro's arguments, each its tokens, between the brackets.
std::vector<std::vector<Token>> arguments(Inp& inp) {
    inp.expect("(");
    std::vector<std::vector<Token>> out(1);
    int depth = 1;
    while (true) {
        const Token& token = inp.next();
        if (token.text == "(") ++depth;
        if (token.text == ")" && --depth == 0) break;
        if (token.text == "," && depth == 1) {
            out.emplace_back();
            continue;
        }
        out.back().push_back(token);
    }
    return out;
}

// A macro's `c, v` pair, or its value alone: the name refines it unless it is `!name` or empty.
Value pair(const Inp& inp, const std::vector<Token>& name, const std::vector<Token>& number) {
    Value out;
    const auto parsed = number.empty() ? std::nullopt : number_of(number.front().text);
    if (!parsed) {
        const std::size_t line = !number.empty() ? number.front().line : !name.empty() ? name.front().line : 0;
        inp.file.fail("a macro value is not a number", line);
    }
    out.number = *parsed;
    out.line = number.front().line;
    if (!name.empty() && name.front().text == "@") {
        out.free = true;
    } else if (!name.empty() && name.front().text == "!") {
        if (name.size() > 1) out.name = name[1].text;
    } else if (!name.empty()) {
        out.name = name.front().text;
        out.free = true;
    }
    return out;
}

Value macro_value(Inp& inp, const std::string& macro) {
    const auto args = arguments(inp);
    if (args.size() == 1) return pair(inp, {}, args[0]);
    if (args.size() != 2) inp.file.fail(macro + " takes a name and a value", inp.peek().line);
    return pair(inp, args[0], args[1]);
}

// TCHZ_Peak_Type(pku, u, pkv, v, pkw, w, pkz, z, pkx, x, pky, y), in the order topas.inc takes them and TOPAS files
// write them: FWHM_G² = U tan²θ + V tanθ + W + Z / cos²θ and FWHM_L = X tanθ + Y / cosθ, in degrees (Technical
// Reference 5.2), as edi's TCH widths are.
struct Tchz {
    Value u, v, w, z, x, y;
    std::size_t line = 0;
};
Tchz tchz(Inp& inp) {
    const std::size_t line = inp.peek().line;
    const auto args = arguments(inp);
    if (args.size() != 12) inp.file.fail("TCHZ_Peak_Type takes six names and values", line);
    const auto at = [&](std::size_t k) { return pair(inp, args[2 * k], args[2 * k + 1]); };
    return {at(0), at(1), at(2), at(3), at(4), at(5), line};
}

// A value of the project and where it is, found again once the project holds it.
struct Tracked {
    Value value;
    std::string structure, atom, field, experiment;
    // The project holds factor × the TOPAS value; 0 marks a conversion that is not a factor (a size, a strain), which
    // a name can share only with values converted the same way.
    double factor = 1.;
    double offset = 0.;  // added to that by a coordinate moved to another image of its position
};

struct Phase {  // NOLINT(bugprone-exception-escape): a structure's move may throw, by the model's rule.
    Structure structure;
    std::optional<Value> scale;
    std::optional<Tchz> profile;
    std::optional<Value> size_l, size_g, strain_l, strain_g;
    std::size_t line = 0;
    std::size_t tracked_from = 0, tracked_to = 0;  // its values in the tracked list
};

struct Pattern {
    std::string file;
    std::size_t line = 0;
    std::vector<std::pair<double, double>> lines;  // la, lo
    std::optional<Value> zero, displacement, monochromator;
    double radius = 217.5;  // Rs, the TOPAS default in mm
    std::vector<Value> background;
    std::optional<double> start, finish;
    std::vector<std::pair<double, double>> excluded;
    std::optional<Tchz> profile;
    std::vector<Phase> phases;
};

// The peak profile of the pattern, or its first phase's own.
const Tchz& profile_of(const Inp& inp, const Pattern& pattern) {
    if (pattern.profile) return *pattern.profile;
    if (!pattern.phases.empty()) {
        if (const auto& own = pattern.phases.front().profile) return *own;
    }
    inp.file.fail("the pattern " + pattern.file + " has no TCHZ_Peak_Type", pattern.line);
}

void refuse_zero(const Inp& inp, const Value& value, const std::string& what) {
    if (value.number != 0. || value.free) inp.file.fail(what + " is not read", value.line);
}

// `site L [num_posns n] x v y v z v occ Type v beq v`.
AtomSite site(Inp& inp, std::vector<Tracked>& tracked, const std::string& structure) {
    AtomSite out;
    const Token& label = inp.next();
    out.id = detail::imported_name(label.text, "atom_");
    bool occupancy = false;
    const auto put = [&](Parameter& parameter, const char* field) {
        const Value v = value(inp);
        parameter.value = v.number;
        parameter.free = v.free;
        tracked.push_back({v, structure, out.id.value(), field, {}});
    };
    while (!inp.done()) {
        const std::string key = inp.peek().text;
        if (key == "x") { inp.next(); put(out.fract_x, "x"); }
        else if (key == "y") { inp.next(); put(out.fract_y, "y"); }
        else if (key == "z") { inp.next(); put(out.fract_z, "z"); }
        else if (key == "occ") {
            inp.next();
            if (occupancy) inp.file.fail("site " + out.id.value() + " is shared by several atom types; one is read", inp.peek().line);
            occupancy = true;
            std::string type = inp.next().text;
            const auto charge = type.find_first_of("+-");
            out.type_symbol = charge == std::string::npos ? type : detail::gsas_ion_symbol(type);
            put(out.occupancy, "occupancy");
        } else if (key == "beq") {
            inp.next();
            out.adp_type = "Biso";
            put(out.adp_iso, "adp");
        } else if (key == "num_posns") {
            inp.next();
            inp.next();
        } else if (key == "ADPs" || key == "u11" || key == "rand_xyz" || key == "rotate" || key == "scale_occ") {
            inp.file.fail("'" + key + "' on site " + out.id.value() + " is not read", inp.peek().line);
        } else {
            break;
        }
    }
    if (!occupancy) inp.file.fail("site " + out.id.value() + " has no occ", label.line);
    return out;
}

void cell_macro(Inp& inp, const std::string& macro, Structure& structure, std::vector<Tracked>& tracked) {
    const auto args = arguments(inp);
    // Each argument is one value written as `[@|name|!name] number`.
    std::vector<Value> values;
    for (const auto& arg : args) {
        Inp one{inp.file, arg, 0};
        values.push_back(value(one));
    }
    auto& cell = structure.cell;
    const std::string name = structure.name.value();
    const auto set = [&](Parameter& parameter, const Value& v, const char* field) {
        parameter.value = v.number;
        parameter.free = v.free;
        tracked.push_back({v, name, {}, field, {}});
    };
    if (macro == "Cubic" && values.size() == 1) {
        set(cell.length_a, values[0], "a");
        cell.length_b.value = cell.length_c.value = values[0].number;
    } else if ((macro == "Tetragonal" || macro == "Hexagonal") && values.size() == 2) {
        set(cell.length_a, values[0], "a");
        cell.length_b.value = values[0].number;
        set(cell.length_c, values[1], "c");
        if (macro == "Hexagonal") cell.angle_gamma.value = 120.;
    } else {
        inp.file.fail(macro + " is not read with " + std::to_string(values.size()) + " values", inp.peek().line);
    }
}

Phase phase(Inp& inp, std::vector<Tracked>& tracked, std::size_t count) {
    Phase out;
    out.line = inp.peek().line;
    out.structure.name = "phase" + std::to_string(count + 1);
    std::vector<Tracked> mine;
    bool group = false;
    auto& cell = out.structure.cell;
    const std::map<std::string, Parameter*> lengths{{"a", &cell.length_a}, {"b", &cell.length_b}, {"c", &cell.length_c},
                                                    {"al", &cell.angle_alpha}, {"be", &cell.angle_beta}, {"ga", &cell.angle_gamma}};
    while (!inp.done()) {
        const Token& token = inp.peek();
        const std::string key = token.text;
        if (key == "str" || key == "xdd" || key == "hkl_Is" || key == "xo_Is" || key == "d_Is") break;
        inp.next();
        if (key == "phase_name") {
            out.structure.name = detail::imported_name(inp.next().text, "phase_");
        } else if (key == "space_group") {
            const Token& symbol = inp.next();
            const auto setting = detail::space_group_with_setting(symbol.text);
            if (!setting) inp.file.fail("the space group '" + symbol.text + "' is not read", symbol.line);
            assign_space_group_setting(out.structure.space_group, *setting, true);
            group = true;
        } else if (const auto length = lengths.find(key); length != lengths.end()) {
            const Value v = value(inp);
            length->second->value = v.number;
            length->second->free = v.free;
            mine.push_back({v, {}, {}, key, {}});
        } else if (key == "Cubic" || key == "Tetragonal" || key == "Hexagonal") {
            cell_macro(inp, key, out.structure, mine);
        } else if (key == "site") {
            out.structure.atom_sites.push_back(site(inp, mine, {}));
        } else if (key == "scale") {
            out.scale = value(inp);
        } else if (key == "TCHZ_Peak_Type") {
            out.profile = tchz(inp);
        } else if (key == "CS_L" || key == "CS") {
            out.size_l = macro_value(inp, key);
        } else if (key == "CS_G") {
            out.size_g = macro_value(inp, key);
        } else if (key == "Strain_L" || key == "MS") {
            out.strain_l = macro_value(inp, key);
        } else if (key == "Strain_G") {
            out.strain_g = macro_value(inp, key);
        } else if (key.starts_with("Out_") || key == "MVW" || key == "Phase_Density_g_on_cm3" || key == "Cell_Mass" ||
                   key == "Cell_Volume" || key == "Phase_LAC_1_on_cm" || key == "Phase_Atomic_Mass") {
            arguments(inp);
        } else if (key == "r_bragg" || key == "weight_percent" || key == "cell_volume" || key == "cell_mass") {
            value(inp);
        } else {
            inp.file.fail("the phase keyword or macro '" + key + "' is not read", token.line);
        }
    }
    if (!group) inp.file.fail("the phase " + out.structure.name.value() + " has no space_group", out.line);
    if (out.structure.atom_sites.empty()) inp.file.fail("the phase " + out.structure.name.value() + " has no site", out.line);
    if (!out.scale) inp.file.fail("the phase " + out.structure.name.value() + " has no scale", out.line);
    out.tracked_from = tracked.size();
    for (auto& entry : mine) {
        entry.structure = out.structure.name.value();
        tracked.push_back(entry);
    }
    out.tracked_to = tracked.size();
    for (auto& atom : out.structure.atom_sites) {
        const auto turn = detail::place_on_wyckoff_position(out.structure, *atom);
        for (std::size_t t = out.tracked_from; t < out.tracked_to; ++t) {
            Tracked& entry = tracked[t];
            if (entry.atom != atom->id.value()) continue;
            detail::carry_coordinate(turn, *atom, entry.value.number, entry.field, entry.factor,
                                     entry.offset);
        }
    }
    for (const auto& tie : structure_ties(out.structure)) {
        if (tie.kind != TieKind::Independent) const_cast<Parameter*>(tie.parameter)->free = false;
    }
    return out;
}

// The emission profile: `lam` and its `la` (area) `lo` (wavelength) lines. Line widths (`lh`, `lg`) are refused.
void emission(Inp& inp, Pattern& pattern) {
    while (inp.peek().text == "ymin_on_ymax" || inp.peek().text == "la") {
        if (inp.next().text == "ymin_on_ymax") {
            inp.next();
            continue;
        }
        const Value area = value(inp);
        if (area.free) inp.file.fail("a refined line area is not read", area.line);
        inp.expect("lo");
        const Value wavelength = value(inp);
        if (wavelength.free) inp.file.fail("a refined wavelength is not read", wavelength.line);
        while (inp.peek().text == "lh" || inp.peek().text == "lg") {
            const std::string what = inp.next().text;
            refuse_zero(inp, value(inp), "an emission line width (" + what + ")");
        }
        pattern.lines.emplace_back(area.number, wavelength.number);
    }
    if (pattern.lines.empty() || pattern.lines.size() > 2) {
        inp.file.fail("lam gives " + std::to_string(pattern.lines.size()) + " lines; one or two are read", inp.peek().line);
    }
}

std::vector<Pattern> patterns_of(Inp& inp, std::vector<Tracked>& tracked) {
    std::vector<Pattern> out;
    Pattern global;
    const auto current = [&]() -> Pattern& { return out.empty() ? global : out.back(); };
    static const std::set<std::string> outputs{"iters", "r_exp", "r_exp_dash", "r_wp", "r_wp_dash", "r_p", "r_p_dash",
                                               "gof", "weighted_Durbin_Watson", "chi2_convergence_criteria",
                                               "x_calculation_step", "num_runs", "percent_zeros_before_sparse_A",
                                               "A_matrix_memory_allowed_in_Mbytes", "yobs_to_xo_posn_yobs"};
    static const std::set<std::string> flags{"do_errors", "continue_after_convergence", "view_structure",
                                             "approximate_A", "conserve_memory", "no_LIMIT_warnings", "quick_refine"};
    std::size_t count = 0;
    while (!inp.done()) {
        const Token& token = inp.next();
        const std::string& key = token.text;
        if (outputs.contains(key)) {
            value(inp);
        } else if (flags.contains(key)) {
        } else if (key == "xdd") {
            Pattern pattern = global;
            pattern.file = inp.next().text;
            pattern.line = token.line;
            static const std::set<std::string> formats{"xye", "xy", "raw", "gsas", "fxye", "xdd", "dat"};
            if (formats.contains(inp.peek().text)) inp.next();
            out.push_back(std::move(pattern));
        } else if (key == "lam") {
            emission(inp, current());
        } else if (key == "LP_Factor") {
            current().monochromator = macro_value(inp, key);
        } else if (key == "Zero_Error" || key == "ZE") {
            current().zero = macro_value(inp, key);
        } else if (key == "Specimen_Displacement" || key == "SD") {
            current().displacement = macro_value(inp, key);
        } else if (key == "Rs") {
            current().radius = value(inp).number;
        } else if (key == "bkg") {
            bool all = false;
            if (inp.peek().text == "@") {
                inp.next();
                all = true;
            }
            while (!inp.done()) {
                const auto number = number_of(inp.peek().text);
                if (!number) break;
                Value term;
                term.line = inp.peek().line;
                term.number = *number;
                inp.next();
                term.free = all;
                current().background.push_back(term);
                skip_limits(inp);
            }
        } else if (key == "start_X") {
            current().start = value(inp).number;
        } else if (key == "finish_X") {
            current().finish = value(inp).number;
        } else if (key == "exclude") {
            const double from = value(inp).number, to = value(inp).number;
            current().excluded.emplace_back(from, to);
        } else if (key == "TCHZ_Peak_Type") {
            current().profile = tchz(inp);
        } else if (key == "str") {
            if (out.empty()) inp.file.fail("a phase stands before any xdd pattern", token.line);
            out.back().phases.push_back(phase(inp, tracked, count++));
        } else if (key.starts_with("Out_") || key.starts_with("Create_")) {
            arguments(inp);
        } else if (key == "hkl_Is" || key == "xo_Is" || key == "d_Is") {
            inp.file.fail("a " + key + " phase (Pawley, Le Bail or peaks) is not read", token.line);
        } else {
            inp.file.fail("the keyword or macro '" + key + "' is not read", token.line);
        }
    }
    if (out.empty()) inp.file.fail("the file has no xdd pattern", 0);
    return out;
}

// The pattern's instrument as `.edi` text, read by edi's own reader as every instrument file is.
InstrumentFile instrument(const Inp& inp, const Pattern& pattern) {
    if (pattern.lines.empty()) inp.file.fail("the pattern " + pattern.file + " has no lam emission profile", pattern.line);
    if (!pattern.monochromator) {
        inp.file.fail("the pattern " + pattern.file + " has no LP_Factor; edi applies a Lorentz-polarisation factor", pattern.line);
    }
    const Tchz& profile = profile_of(inp, pattern);
    refuse_zero(inp, profile.z, "TCHZ's Z term (a Gaussian 1/cos²θ width)");
    Bank bank;
    bank.line("_experiment_type.sample_form powder");
    bank.line("_experiment_type.beam_mode 'constant wavelength'");
    bank.line("_experiment_type.radiation_probe xray");
    bank.line("_experiment_type.scattering_type bragg");
    bank.line("_peak_profile.function cwl_tch_pseudo_voigt");
    bank.line("_instrument_profile.broad_gauss_law tan_theta");
    bank.line("_instrument_profile.broad_lorentz_law tan_theta");
    bank.item("_instrument_profile.broad_gauss_u", profile.u.number);
    bank.item("_instrument_profile.broad_gauss_v", profile.v.number);
    bank.item("_instrument_profile.broad_gauss_w", profile.w.number);
    bank.item("_instrument_profile.broad_lorentz_x", profile.x.number);
    bank.item("_instrument_profile.broad_lorentz_y", profile.y.number);
    // The line with the largest area is the wavelength (Technical Reference, Lam).
    auto lines = pattern.lines;
    std::sort(lines.begin(), lines.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    bank.item("_instrument.setup_wavelength", lines[0].second);
    if (lines.size() == 2) {
        bank.item("_instrument.setup_wavelength_2", lines[1].second);
        bank.item("_instrument.setup_wavelength_2_to_1_ratio", lines[1].first / lines[0].first);
    }
    // TOPAS moves a peak by th2_offset: Zero_Error adds its value, as edi's zero does.
    bank.item("_instrument.calib_twotheta_offset", pattern.zero ? pattern.zero->number : 0., pattern.zero.has_value());
    // Specimen_Displacement: th2_offset = −2 Rad c cosθ / Rs (Technical Reference), and edi moves a peak by its
    // displacement times cosθ.
    if (pattern.displacement) {
        bank.item("_instrument.calib_sample_displacement", -360. / std::numbers::pi * pattern.displacement->number / pattern.radius);
    }
    // LP_Factor: (1 + cos²(2θm) cos²2θ) / (sin²θ cosθ). edi's is (1 − K + K cos²(2θm) cos²2θ) / (sin θ sin 2θ); with
    // K = 1/2 the two differ by the constant 4, taken into the phase scale.
    bank.item("_instrument.setup_polarization_coefficient", 0.5);
    bank.item("_instrument.setup_monochromator_twotheta", pattern.monochromator->number);
    return instrument_file(inp.file.path, "topas", {bank});
}

// edi's isotropic size and strain terms: CS_L and CS_G in nm with FWHM 0.1 λ / (c cos θ) radians; Strain_L and
// Strain_G with FWHM c tan θ in degrees (Technical Reference, 19.2 and 17.4.6.2).
void broadening(const Inp& inp, const Phase& phase, BraggPdExperiment& experiment) {
    if (!phase.size_l && !phase.size_g && !phase.strain_l && !phase.strain_g) return;
    auto row = std::make_shared<SampleBroadening>();
    row->structure_id = phase.structure.name.value();
    const double wavelength = experiment.instrument.setup_wavelength ? experiment.instrument.setup_wavelength->value.get() : 0.;
    if (phase.size_l || phase.size_g) {
        row->size_model = "isotropic";
        for (const auto* size : {&phase.size_l, &phase.size_g}) {
            if (!*size) continue;
            if (!((*size)->number > 0.)) inp.file.fail("a crystallite size must be positive", (*size)->line);
            const bool lorentz = size == &phase.size_l;
            const auto terms = detail::isotropic_size_terms((*size)->number / 1000., lorentz ? 1. : 0., false, 0., wavelength);
            Parameter& slot = lorentz ? row->broad_lorentz_size : row->broad_gauss_size;
            slot.value = terms[lorentz ? 1 : 0];
            slot.free = (*size)->free;
        }
    }
    if (phase.strain_l || phase.strain_g) {
        row->strain_model = "isotropic";
        for (const auto* strain : {&phase.strain_l, &phase.strain_g}) {
            if (!*strain) continue;
            const bool lorentz = strain == &phase.strain_l;
            const double mu = std::abs((*strain)->number) * std::numbers::pi / 360. * 1e6;
            const auto terms = detail::isotropic_strain_terms(mu, lorentz ? 1. : 0., false, 0.);
            Parameter& slot = lorentz ? row->broad_lorentz_strain : row->broad_gauss_strain;
            slot.value = terms[lorentz ? 1 : 0];
            slot.free = (*strain)->free;
        }
    }
    experiment.sample_broadening.push_back(row);
}

Parameter* tracked_parameter(Project& project, const Tracked& entry) {
    if (!entry.experiment.empty()) {
        auto& held = *project.experiments.front();
        if (entry.experiment == "experiment") {
            const std::map<std::string, OptionalParameter*> slots{
                {"u", &held.peak.broad_gauss_u}, {"v", &held.peak.broad_gauss_v}, {"w", &held.peak.broad_gauss_w},
                {"x", &held.peak.broad_lorentz_x}, {"y", &held.peak.broad_lorentz_y},
                {"zero", &held.instrument.calib_twotheta_offset},
                {"displacement", &held.instrument.calib_sample_displacement}};
            const auto slot = slots.find(entry.field);
            return slot != slots.end() && *slot->second ? &slot->second->value() : nullptr;
        }
        if (entry.field == "scale") {
            for (auto& link : held.linked_structures) {
                if (link->structure_id.value() == entry.structure) return &link->scale;
            }
            return nullptr;
        }
        for (auto& row : held.sample_broadening) {
            if (row->structure_id.value() != entry.structure) continue;
            if (entry.field == "size_l") return &row->broad_lorentz_size;
            if (entry.field == "size_g") return &row->broad_gauss_size;
            if (entry.field == "strain_l") return &row->broad_lorentz_strain;
            if (entry.field == "strain_g") return &row->broad_gauss_strain;
        }
        return nullptr;
    }
    for (auto& structure : project.structures) {
        if (structure->name.value() != entry.structure) continue;
        auto& cell = structure->cell;
        if (entry.atom.empty()) {
            if (entry.field == "a") return &cell.length_a;
            if (entry.field == "b") return &cell.length_b;
            if (entry.field == "c") return &cell.length_c;
            if (entry.field == "al") return &cell.angle_alpha;
            if (entry.field == "be") return &cell.angle_beta;
            if (entry.field == "ga") return &cell.angle_gamma;
            return nullptr;
        }
        for (auto& atom : structure->atom_sites) {
            if (atom->id.value() != entry.atom) continue;
            if (entry.field == "x") return &atom->fract_x;
            if (entry.field == "y") return &atom->fract_y;
            if (entry.field == "z") return &atom->fract_z;
            if (entry.field == "occupancy") return &atom->occupancy;
            if (entry.field == "adp") return &atom->adp_iso;
        }
    }
    return nullptr;
}

void fix_own_profile(const Inp& inp, const Tchz& profile, const Tchz& own, BraggPdExperiment& experiment,
                     LinkedStructure& link) {
    refuse_zero(inp, own.z, "TCHZ's Z term (a Gaussian 1/cos²θ width)");
    detail::FixedPeakProfile overrides;
    auto& peak = experiment.peak;
    const std::pair<OptionalParameter*, const Value*> terms[] = {
        {&peak.broad_gauss_u, &own.u}, {&peak.broad_gauss_v, &own.v}, {&peak.broad_gauss_w, &own.w},
        {&peak.broad_lorentz_x, &own.x}, {&peak.broad_lorentz_y, &own.y}};
    const std::pair<const Value*, const Value*> widths[] = {
        {&profile.u, &own.u}, {&profile.v, &own.v}, {&profile.w, &own.w}, {&profile.x, &own.x}, {&profile.y, &own.y}};
    for (std::size_t k = 0; k < 5; ++k) {
        OptionalParameter& shared = *terms[k].first;
        const Value& v = *terms[k].second;
        if (!shared) continue;
        // The phase uses the pattern's width only when the source makes it one value: the same name, or
        // both fixed at one value. Otherwise its own value stays, even when it starts equal.
        const Value& base = *widths[k].first;
        if (!v.name.empty() && v.name == base.name) continue;
        if (v.free) inp.file.fail("the phase " + link.structure_id.value() + " refines its own TCHZ width", own.line);
        if (!shared->free.get() && shared->value.get() == v.number) continue;
        overrides.emplace(detail::fullprof_phase_peak_key(*shared->spec), v.number);
    }
    link.fixed_peak_profile = detail::format_fixed_peak_profile(overrides);
}

void link_phases(const Inp& inp, const Pattern& pattern, const Tchz& profile, const std::string& name,
                 BraggPdExperiment& experiment, std::vector<Tracked>& tracked) {
    for (const auto& phase : pattern.phases) {
        LinkedStructure link;
        link.structure_id = phase.structure.name.value();
        if (!phase.scale) inp.file.fail("the phase " + phase.structure.name.value() + " has no scale", phase.line);
        const Value& scale = *phase.scale;
        link.scale.value = 4. * scale.number;  // the LP_Factor's constant (instrument, above)
        link.scale.free = scale.free;
        tracked.push_back({scale, phase.structure.name.value(), {}, "scale", name, 4.});
        for (const auto& [size, field] : {std::pair{&phase.size_l, "size_l"}, std::pair{&phase.size_g, "size_g"},
                                          std::pair{&phase.strain_l, "strain_l"}, std::pair{&phase.strain_g, "strain_g"}}) {
            if (*size) tracked.push_back({**size, phase.structure.name.value(), {}, field, name, 0.});
        }
        const Tchz* const own_profile = phase.profile ? &*phase.profile : nullptr;
        if (own_profile != nullptr && own_profile != &profile) fix_own_profile(inp, profile, *own_profile, experiment, link);
        experiment.linked_structures.push_back(link);
        broadening(inp, phase, experiment);
    }
}

std::pair<double, double> measured_points(const std::string& path, const Source& file, const Pattern& pattern,
                                          BraggPdExperiment& experiment) {
    // The data file beside the input, by its name alone, read by the measured-data readers.
    const fs::path data = detail::sibling_file(fs::path(path), detail::referenced_basename(pattern.file), [&] {
        file.fail("several files beside the input match " + pattern.file, pattern.line);
    });
    if (data.empty()) file.fail("the data file " + pattern.file + " is not beside the input", pattern.line);
    PlainDataLoad load = experiment_with_plain_data(experiment, data.string(), data.string(), false);
    if (!load.more.empty()) file.fail(pattern.file + " holds several patterns; one is read", pattern.line);
    experiment = std::move(load.experiment);
    const std::vector<double> x = experiment.data ? experiment.data->two_theta.get().value_or(std::vector<double>{}) : std::vector<double>{};
    if (x.size() < 2) file.fail(pattern.file + " holds fewer than two points", pattern.line);
    const double first = x.front(), last = x.back();
    const double low = pattern.start.value_or(first), high = pattern.finish.value_or(last);
    // TOPAS fits the points from start_X to finish_X, both included, less those an `exclude` range covers.
    std::vector<bool> fitted(x.size());
    for (std::size_t i = 0; i < x.size(); ++i) {
        fitted[i] = x[i] >= low && x[i] <= high;
        for (const auto& [from, to] : pattern.excluded) fitted[i] = fitted[i] && !(x[i] >= from && x[i] <= to);
    }
    if (!detail::exclude_unfitted(experiment, x, fitted)) file.fail("start_X, finish_X and exclude leave no point to fit", pattern.line);
    return {low, high};
}

std::vector<detail::SharedShiftGroup> shared_groups(const Source& file, Project& project,
                                                    const std::vector<Tracked>& tracked) {
    std::map<std::string, std::vector<const Tracked*>> named;
    for (const auto& entry : tracked) {
        if (!entry.value.name.empty() && entry.value.free) named[entry.value.name].push_back(&entry);
    }
    std::vector<detail::SharedShiftGroup> groups;
    for (const auto& [shared, entries] : named) {
        if (entries.size() < 2) continue;
        detail::SharedShiftGroup group{"topas_" + detail::imported_name(shared, "prm_"), {}};
        // Values converted by factors keep TOPAS's one value through their factors; a size or a strain only with
        // places converted the same way.
        const bool factors = std::all_of(entries.begin(), entries.end(), [](const Tracked* e) { return e->factor != 0.; });
        const Tracked& lead = *entries.front();
        Parameter* leader = nullptr;
        for (const Tracked* entry : entries) {
            Parameter* parameter = tracked_parameter(project, *entry);
            if (parameter == nullptr || !parameter->free.get()) {
                file.fail("the parameter " + shared + " is shared by a value edi does not refine", entry->value.line);
            }
            if (!factors && entry->field != lead.field) {
                file.fail("the parameter " + shared + " is shared by values edi converts differently (" + lead.field +
                              " and " + entry->field + ")",
                          entry->value.line);
            }
            const double direction = factors ? entry->factor : 1.;
            // TOPAS gives a name one value; the first place states it.
            if (leader == nullptr) {
                leader = parameter;
            } else {
                parameter->value =
                    factors ? (leader->value.get() - lead.offset) / lead.factor * entry->factor +
                                  entry->offset
                            : leader->value.get();
            }
            group.members.push_back({parameter, direction, shared});
        }
        groups.push_back(std::move(group));
    }
    return groups;
}

std::set<std::string> unique_phase_names(Pattern& pattern, std::vector<Tracked>& tracked) {
    std::set<std::string> names;
    for (auto& phase : pattern.phases) {
        const std::string first = phase.structure.name.value();
        std::string name = first;
        for (int n = 2; names.contains(name); ++n) name = first + "_" + std::to_string(n);
        for (std::size_t t = phase.tracked_from; t < phase.tracked_to; ++t) tracked[t].structure = name;
        phase.structure.name = name;
        names.insert(name);
    }
    return names;
}

Project convert(const std::string& path) {
    Source file(path);
    Inp inp{file, tokens_of(file), 0};
    if (inp.tokens.empty()) file.fail("the file is empty", 0);
    std::vector<Tracked> tracked;
    auto patterns = patterns_of(inp, tracked);
    if (patterns.size() != 1) file.fail("the file holds " + std::to_string(patterns.size()) + " xdd patterns; one is read", patterns[1].line);
    Pattern& pattern = patterns.front();
    if (pattern.phases.empty()) file.fail("the pattern " + pattern.file + " has no str phase", pattern.line);

    const std::set<std::string> names = unique_phase_names(pattern, tracked);

    BraggPdExperiment experiment = detail::imported_cw_powder_experiment(RadiationProbeEnum::XRAY);
    try {
        apply_instrument_file(experiment, instrument(inp, pattern));
    } catch (const std::invalid_argument& error) {
        file.fail(error.what(), pattern.line);
    }
    experiment.instrument_file_name.clear();
    experiment.instrument_file_format.clear();
    experiment.instrument_file_bank.clear();
    experiment.instrument_file_note.clear();
    experiment.instrument_file_items.clear();
    for (auto* parameter : experiment.parameters()) parameter->free = false;
    experiment.xray_form_factor = "it1992";
    const Tchz& profile = profile_of(inp, pattern);
    const auto refine = [](OptionalParameter& slot, const Value& v) { if (slot) slot->free = v.free; };
    refine(experiment.peak.broad_gauss_u, profile.u);
    refine(experiment.peak.broad_gauss_v, profile.v);
    refine(experiment.peak.broad_gauss_w, profile.w);
    refine(experiment.peak.broad_lorentz_x, profile.x);
    refine(experiment.peak.broad_lorentz_y, profile.y);
    if (pattern.zero) refine(experiment.instrument.calib_twotheta_offset, *pattern.zero);
    if (pattern.displacement) refine(experiment.instrument.calib_sample_displacement, *pattern.displacement);
    if (pattern.monochromator && pattern.monochromator->free) file.fail("a refined LP_Factor angle is not read", pattern.monochromator->line);
    tracked.push_back({profile.u, {}, {}, "u", "experiment"});
    tracked.push_back({profile.v, {}, {}, "v", "experiment"});
    tracked.push_back({profile.w, {}, {}, "w", "experiment"});
    tracked.push_back({profile.x, {}, {}, "x", "experiment"});
    tracked.push_back({profile.y, {}, {}, "y", "experiment"});
    if (pattern.zero) tracked.push_back({*pattern.zero, {}, {}, "zero", "experiment"});
    if (pattern.displacement) {
        tracked.push_back({*pattern.displacement, {}, {}, "displacement", "experiment", -360. / std::numbers::pi / pattern.radius});
    }

    const auto [low, high] = measured_points(path, file, pattern, experiment);
    // bkg is a Chebyshev series; it is taken over the fitted range, start_X to finish_X.
    experiment.background_type = "chebyshev";
    experiment.background_x_min = low;
    experiment.background_x_max = high;
    for (std::size_t i = 0; i < pattern.background.size(); ++i) {
        PolynomialTerm term;
        term.id = std::to_string(i + 1);
        term.order = static_cast<int>(i);
        term.coef.value = pattern.background[i].number;
        term.coef.free = pattern.background[i].free;
        experiment.background_terms.push_back(term);
    }

    std::string name = detail::imported_name(fs::path(detail::referenced_basename(pattern.file)).stem().string(), "data_");
    if (names.contains(name)) name = detail::imported_name(name + "_data", "data_");
    experiment.name = name;
    link_phases(inp, pattern, profile, name, experiment, tracked);

    Project project = empty_project("topas_import", {});
    project.fitting_mode = "single";
    for (const auto& phase : pattern.phases) add_loaded_structure(project, phase.structure);
    add_loaded_experiment(project, std::move(experiment));

    // One name in several places is one value: the first place leads and the others follow it.
    const std::vector<detail::SharedShiftGroup> groups = shared_groups(file, project, tracked);
    if (!groups.empty()) {
        detail::add_shared_shift_relations(project, groups, [&](const std::string& member) {
            file.fail("the shared parameter " + member + " has no name", 0);
        });
        if (!apply_relations(project)) file.fail("the TOPAS shared parameters cannot be held as EasyDiffraction relations: " + relation_problem(project), 0);
        refresh_relations(project);
    }
    return project;
}

}  // namespace

namespace detail {
Project import_topas_project(const std::string& path, const WarningSink&) {
    return reading_file(path, [&] { return convert(path); });
}
}  // namespace detail
}  // namespace edi
