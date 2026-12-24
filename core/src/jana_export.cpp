// SPDX-License-Identifier: BSD-3-Clause
// A project as a Jana2020 powder job (ADR-0146): project.m50 (cell, symmetry, atom types, restrictions), project.m40
// (the structure), project.m41 (background and profile) and project.m90 (radiation and points). The records and their
// columns follow the jobs Jana's own Cookbook ships. What no source read defines is refused by name.
#include "jana_export.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <format>
#include <limits>
#include <map>
#include <numbers>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "edi/instrument_file.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/project_import.hpp"
#include "edi/symmetry.hpp"
#include "fullprof_project_io.hpp"
#include "gsas_export.hpp"
#include "jana_laws.hpp"
#include "number_token.hpp"
#include "program_export.hpp"
#include "joined_text.hpp"

namespace edi {
namespace {

namespace fs = std::filesystem;

[[noreturn]] void unsupported(const std::string& message) { throw IoError("Jana2020 export: " + message); }

double value(const OptionalParameter& p) { return p ? p->value.get() : 0.; }

// Every value of the .m40 and .m41 fills 9 columns, usually with 7 significant digits and at most 6 decimals, as Jana
// writes it.
int decimals_of(double v) {
    const double size = std::abs(v);
    return size < 10. ? 6 : std::max(0, 6 - static_cast<int>(std::floor(std::log10(size))));
}
// The largest error a written value may have, in the file's units.
constexpr double kAnyError = std::numeric_limits<double>::infinity();
double coefficient_error(double v) { return 1e-6 * std::abs(v); }
// Jana reads the 9 columns with the decimal point where it stands, so a value that needs more digits than Jana writes
// takes the columns the others leave blank, and the one of the 0 before the point.
std::string field(double v, const std::string& name, double error) {
    if (!std::isfinite(v)) unsupported(name + " is not a finite number");
    const auto text_with = [&](int decimals) {
        std::string text = std::format("{:9.{}f}", v, decimals);
        const std::size_t sign = text.front() == '-' ? 1 : 0;
        if (text.size() > 9 && text[sign] == '0') text.erase(sign, 1);
        return text;
    };
    const int usual = decimals_of(v);
    for (int decimals = usual; decimals <= 8; ++decimals) {
        std::string text = text_with(decimals);
        int held = decimals;
        if (text.size() > 9 && decimals == usual && decimals > 0) text = text_with(--held);  // 99.999999 rounds up
        if (text.size() > 9) break;
        const double unit = std::pow(10., held);
        if (std::abs(std::round(v * unit) / unit - v) > error) continue;
        return text.find_first_not_of(" -0.") == std::string::npos ? " 0.000000" : text;
    }
    unsupported(name + " (" + std::format("{}", v) + ") does not fit Jana's 9 columns with the digits it needs");
}

struct Written {
    std::string text;
    bool free = false;
};

// One parameter line: up to six values, and from column 61 one key for each, 1 for a value Jana refines.
std::string parameter_line(const std::vector<Written>& values, const std::string& more_keys = {}) {
    std::string numbers, keys;
    for (const auto& one : values) {
        numbers += one.text;
        keys += one.free ? '1' : '0';
    }
    numbers.resize(60, ' ');
    return numbers + (more_keys.empty() ? keys : more_keys) + "\n";
}

const std::string kRule(79, '*');

// The project's ties. Jana holds the ones symmetry makes itself, so only the independent value is marked free; the
// project's own can only keep atoms' Uiso equal.
class Values : public program_export::Ties {
public:
    explicit Values(Project& project) : Ties(project, "Jana2020", true, true), own_(project) {}

    Written add(const Parameter& parameter, double factor, const std::string& name, double error) {
        const bool follows = tie(parameter) != nullptr;
        if (follows) followers_.emplace(&parameter, name);
        placed_.insert(&parameter);
        return {field(parameter.value.get() * factor, name, error), parameter.free.get() && !follows};
    }
    void cover(const Parameter& parameter) { placed_.insert(&parameter); }

    void require_placed(Project& project) const {
        Ties::require_placed(project, "the Jana2020 job", [&](const Parameter& p) { return placed_.contains(&p); });
    }
    const std::vector<detail::RelationDirection>& own() const { return own_.relations(); }
    bool symmetry_ties() const {
        return std::any_of(followers_.begin(), followers_.end(),
                           [&](const auto& one) { return own_.tie(*one.first) == nullptr; });
    }

private:
    struct Own : program_export::Ties {
        explicit Own(Project& project) : Ties(project, "Jana2020", false, true) {}
        const std::vector<detail::RelationDirection>& relations() const { return relations_; }
    };
    Own own_;
    std::set<const Parameter*> placed_;
    std::map<const Parameter*, std::string> followers_;
};

void check_experiment(const BraggPdExperiment& experiment, const Values& values) {
    const auto name = experiment.name.value() + ": ";
    const auto& type = experiment.experiment_type;
    if (type.effective_sample_form() == SampleFormEnum::SINGLE_CRYSTAL) {
        unsupported(name + "a single-crystal experiment is not written to Jana2020, which takes powder patterns here");
    }
    if (type.effective_sample_form() != SampleFormEnum::POWDER ||
        type.effective_scattering_type() != ScatteringTypeEnum::BRAGG || !experiment.data ||
        experiment.calculation_only) {
        unsupported(name + "Jana2020 takes measured powder diffraction patterns");
    }
    if (experiment.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT) {
        unsupported(name + "time-of-flight (TOF) patterns are not written to Jana2020");
    }
    if (type.effective_radiation_probe() != RadiationProbeEnum::NEUTRON) {
        unsupported(name + "X-ray patterns are not written to Jana2020, whose X-ray polarisation codes are not known");
    }
    if (type.effective_polarisation() != "unpolarised") {
        unsupported(name + "a polarised beam is not written to Jana2020");
    }
    if (experiment.surface_roughness.declared()) unsupported(name + "surface roughness is not written to Jana2020");
    if (experiment.absorption.type.value_or("none") != "none") {
        unsupported(name + "absorption is not written to Jana2020");
    }
    if (program_export::textured(experiment)) {
        unsupported(name + "preferred orientation is not written to Jana2020");
    }
    for (const OptionalParameter* correction : instrument_corrections(const_cast<BraggPdExperiment&>(experiment))) {
        if (values.engaged(*correction)) {
            unsupported(name + "the instrument's correction terms are not written to Jana2020");
        }
    }
    const auto& peak = experiment.peak;
    const auto function = peak.type.value_or("cwl_tch_pseudo_voigt");
    if (function == "cwl_tch_pseudo_voigt_fcj") {
        if (values.engaged(peak.asym_fcj_1) || values.engaged(peak.asym_fcj_2)) {
            unsupported(name + "the FCJ peak asymmetry is not written to Jana2020");
        }
    } else if (function != "cwl_tch_pseudo_voigt") {
        unsupported(name + "the job writes the TCH pseudo-Voigt profile, not " + function);
    }
    if (peak.resolution_kind == "table" || peak.gauss_law == "two_theta" || peak.lorentz_law == "two_theta") {
        unsupported(name + "a width table or a width law in 2θ is not written to Jana2020");
    }
    if (values.engaged(peak.broad_lorentz_z)) {
        unsupported(name + "a constant Lorentzian width (Z) is not written to Jana2020");
    }
    const auto& instrument = experiment.instrument;
    if (values.engaged(instrument.calib_sample_transparency)) {
        unsupported(name + "sample transparency is not written to Jana2020");
    }
    if (values.engaged(instrument.calib_sample_displacement)) {
        unsupported(name + "sample displacement is not written to Jana2020");
    }
    if (values.moves(instrument.setup_wavelength)) {
        unsupported(name + "a free wavelength, or one following a free value, is not written to Jana2020");
    }
    if (values.engaged(instrument.setup_wavelength_2) && values.engaged(instrument.setup_wavelength_2_to_1_ratio)) {
        unsupported(name + "a second wavelength is not written to Jana2020");
    }
    if (!(value(instrument.setup_wavelength) > 0.)) unsupported(name + "the wavelength must be positive");
}

// One operator as Jana writes it, its rotation alone, and how many of its components are shifted.
struct OperatorRow {
    std::string line, rotation;
    std::size_t shifted = 0;
};

// `operation` is x,y,z text with a comma after each component, the last one too.
OperatorRow operator_row(const std::string& operation) {
    std::string line = "symmetry", rotation;
    std::string component;
    std::size_t shifted = 0;
    for (const char c : operation) {
        if (c == ' ') continue;
        if (c != ',') {
            component += c;
            continue;
        }
        // The terms in x, y and z first, then the translation, as Jana writes them: x+1/2.
        std::string axes, shift;
        for (std::size_t at = 0; at < component.size();) {
            std::size_t end = component.find_first_of("+-", at + 1);
            if (end == std::string::npos) end = component.size();
            std::string term = component.substr(at, end - at);
            const bool axis = term.find_first_of("xyzXYZ") != std::string::npos;
            if (term.front() != '+' && term.front() != '-') term.insert(0, "+");
            (axis ? axes : shift) += term;
            at = end;
        }
        if (axes.starts_with('+')) axes.erase(0, 1);
        line += detail::joined({" ", axes, shift});
        shifted += shift.empty() ? 0U : 1U;
        rotation += axes + ",";
        component.clear();
    }
    return {line, rotation, shifted};
}

std::string operator_lines(Structure& structure) {
    // Of a rotation's operators, which differ by the centring, the one with the fewest shifts.
    std::vector<std::string> rotations, lines;
    std::vector<std::size_t> shifts;
    const auto& operations = structure.current_geometry().space_group_symop.operation_xyz;
    for (std::size_t i = 0; i < operations.size(); ++i) {
        const auto [line, rotation, shifted] = operator_row(std::string(operations[i]) + ",");
        const auto found = std::find(rotations.begin(), rotations.end(), rotation);
        const auto at = static_cast<std::size_t>(found - rotations.begin());
        if (found == rotations.end()) {
            rotations.push_back(rotation);
            lines.push_back(line);
            shifts.push_back(shifted);
        } else if (shifted < shifts[at]) {
            lines[at] = line;
            shifts[at] = shifted;
        }
    }
    std::string out;
    for (const auto& line : lines) out += line + "\n";
    return out;
}

// The symbol the .m50 names the setting by; a setting the symbol does not tell apart is refused.
std::string symbol_in_file(const Structure& structure, const SpaceGroupSettingName& setting, const std::string& name,
                           const std::string& code) {
    const auto refuse_setting = [&](const std::string& reason) {
        unsupported(name + "the setting of " + setting.name_h_m + (code.empty() ? "" : " (" + code + ")") +
                    " is not written to Jana2020: " + reason);
    };
    // The .m50 names the setting by its symbol without spaces, and a monoclinic one by its short form, P21/n. Only a
    // symbol that GSAS-II's reader of Jana files turns into this setting's operators is known to be read as meant.
    std::vector<std::string> symbols;
    std::istringstream spaced(setting.name_h_m);
    for (std::string part; spaced >> part;) symbols.push_back(part);
    if (setting.it_number >= 3 && setting.it_number <= 15 && symbols.size() == 4) {
        if (symbols[1] != "1" || symbols[3] != "1") refuse_setting("the unique axis must be b");
        // The short form leaves out both 1s.
        symbols.pop_back();
        symbols.erase(symbols.begin() + 1);
    }
    std::string symbol;
    for (const auto& part : symbols) symbol += part;
    const auto settings = space_group_settings();
    const auto sharing = std::count_if(settings.begin(), settings.end(), [&](const auto& one) {
        return same_space_group_name(one.name_h_m, setting.name_h_m);
    });
    if (sharing > 1 && !same_space_group_name(gsas_ii_symbol(structure), setting.name_h_m)) {
        refuse_setting("its file names only the symbol, which several settings share");
    }
    if (symbol == "P21nm") refuse_setting("the reader it was checked with takes the symbol for another setting");
    return symbol;
}

// The space group's symbol without spaces, its number, the lattice letter and one operator for each rotation: Jana adds
// the lattice's centring itself.
std::string symmetry_text(Structure& structure) {
    const auto name = structure.name.value() + ": ";
    const auto& group = structure.space_group;
    const std::string code = group.coord_system_code.value();
    if (group.name_h_m.value().empty()) unsupported(name + "the structure has no space group");
    if (program_export::setting_mark(structure) == "R") {
        unsupported(name + "rhombohedral axes are not written to Jana2020; use the hexagonal axes");
    }
    auto setting = detail::space_group_with_setting(group.name_h_m.value());
    if (setting && !code.empty()) setting = space_group_setting_for_code(setting->it_number, code);
    if (!setting) unsupported(name + "the space group '" + group.name_h_m.value() + "' has no number");
    const std::string symbol = symbol_in_file(structure, *setting, name, code);
    std::string out = "spgroup " + symbol + " " + std::to_string(setting->it_number) + "\n";
    out += std::string("lattice ") + static_cast<char>(std::toupper(static_cast<unsigned char>(symbol.front()))) + "\n";
    out += operator_lines(structure);
    return out;
}

// The element of a type symbol, its charge left out: Jana's neutron scattering lengths belong to the element.
std::string element(const std::string& symbol, const std::string& where) {
    std::string out = symbol.substr(0, symbol.find_first_of("0123456789+-"));
    if (out.empty() || out.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz") != std::string::npos) {
        unsupported(where + ": the atom type '" + symbol + "' is not an element; isotopes are not written to Jana2020");
    }
    for (std::size_t i = 0; i < out.size(); ++i) {
        const auto c = static_cast<unsigned char>(out[i]);
        out[i] = static_cast<char>(i == 0 ? std::toupper(c) : std::tolower(c));
    }
    return out;
}

constexpr double kB = 8 * std::numbers::pi * std::numbers::pi;

struct Atoms {
    std::string lines;                // the .m40's atom records
    std::vector<std::string> types;   // the .m50's atom types, in the order the atoms name them
    std::string restrictions;         // the .m50's refine commands
};

// The .m50's refine commands, one for each group of atoms whose Uiso the project keeps equal. `uiso` holds the atom a
// Uiso belongs to, and its U per unit.
std::string equal_uiso_lines(const Values& values,
                             const std::map<const Parameter*, std::pair<std::string, double>>& uiso) {
    std::string restrictions;
    std::vector<std::pair<std::string, std::vector<std::string>>> groups;
    for (const auto& relation : values.own()) {
        const auto target = uiso.find(relation.target), source = uiso.find(relation.source);
        if (target == uiso.end() || source == uiso.end()) {
            unsupported(relation.name + " follows another value, and the only tie written to Jana2020 is an equal Uiso "
                                        "of two atoms; remove the constraint or export to another program");
        }
        const auto& [label, unit] = target->second;
        const auto& [leader, leader_unit] = source->second;
        const double own = relation.target->value.get() * unit, led = relation.source->value.get() * leader_unit;
        if (std::abs(relation.slope * unit / leader_unit - 1.) > 1e-9 ||
            std::abs(own - led) > 1e-9 * std::max(std::abs(led), 1e-3)) {
            unsupported(relation.name + " follows another Uiso with a factor or an offset; Jana2020 keeps them equal");
        }
        auto group = std::find_if(groups.begin(), groups.end(), [&](const auto& one) { return one.first == leader; });
        if (group == groups.end()) group = groups.insert(groups.end(), {leader, {}});
        group->second.push_back(label);
    }
    for (const auto& [leader, followers] : groups) {
        restrictions += "  restric " + leader + " 12";
        for (const auto& label : followers) restrictions += " " + label;
        restrictions += "\n";
    }
    return restrictions;
}

// Refuses a label Jana cannot hold, or one of the `labels` met before; else adds it to them.
void check_atom_name(const std::string& label, const std::string& where, std::set<std::string>& labels) {
    if (label.empty() || label.size() > 8 || label.find_first_of(" \t*") != std::string::npos ||
        !std::isalpha(static_cast<unsigned char>(label.front()))) {
        unsupported(where + ": a Jana atom name starts with a letter and has at most 8 characters");
    }
    if (!labels.insert(label).second) unsupported(where + ": two atoms share the name");
}

double occupancy_share(const Structure& structure, const AtomSite& site, const std::string& where) {
    // Jana's ai is the occupancy times the site's multiplicity over the general position's.
    const auto geometry = detail::fullprof_site_geometry(structure, site);
    if (geometry.site_multiplicity < 1 || geometry.general_multiplicity < 1) {
        unsupported(where + ": the site has no multiplicity");
    }
    return static_cast<double>(geometry.site_multiplicity) / geometry.general_multiplicity;
}

// The atom's six tensor components in U; `unit` is the U of 1 in the site's own type.
std::vector<Written> tensor_values(const Structure& structure, const std::string& label, const std::string& where,
                                   double unit, Values& values) {
    std::vector<Written> adp;
    const AtomSiteAniso* tensor = nullptr;
    for (const auto& row : structure.atom_site_aniso) {
        if (row->id.value() == label) tensor = row.get();
    }
    if (tensor == nullptr) unsupported(where + ": the anisotropic displacements are missing");
    for (const auto& [parameter, what] :
         {std::pair{&tensor->adp_11, " U11"}, std::pair{&tensor->adp_22, " U22"},
          std::pair{&tensor->adp_33, " U33"}, std::pair{&tensor->adp_12, " U12"},
          std::pair{&tensor->adp_13, " U13"}, std::pair{&tensor->adp_23, " U23"}}) {
        adp.push_back(values.add(*parameter, unit, where + what, 1e-5));
    }
    return adp;
}

Atoms atoms(const Structure& structure, Values& values) {
    const auto name = structure.name.value() + ": ";
    Atoms out;
    std::map<const Parameter*, std::pair<std::string, double>> uiso;  // the atom a Uiso belongs to, and its U per unit
    std::set<std::string> labels;
    for (const auto& site : structure.atom_sites) {
        const std::string label = site->id.value();
        const std::string where = name + label;
        check_atom_name(label, where, labels);
        const std::string type = element(site->type_symbol.value(), where);
        auto found = std::find(out.types.begin(), out.types.end(), type);
        if (found == out.types.end()) found = out.types.insert(out.types.end(), type);
        const auto index = found - out.types.begin() + 1;
        const std::string kind = site->adp_type.value();
        const bool isotropic = kind == "Uiso" || kind == "Biso";
        if (!isotropic && kind != "Uani" && kind != "Bani") {
            unsupported(detail::joined({where, ": displacement type ", kind, " is not written to Jana2020"}));
        }
        const double unit = kind == "Uiso" || kind == "Uani" ? 1. : 1. / kB;

        const double share = occupancy_share(structure, *site, where);
        std::string keys;
        std::string position = std::format("{:<8}{:3}{:3}    ", label, index, isotropic ? 1 : 2);
        for (const auto& [parameter, factor, what, error] :
             {std::tuple{&site->occupancy, share, " occupancy", 1e-4 * share},
              std::tuple{&site->fract_x, 1., " x", 1e-5}, std::tuple{&site->fract_y, 1., " y", 1e-5},
              std::tuple{&site->fract_z, 1., " z", 1e-5}}) {
            const auto written = values.add(*parameter, factor, where + what, error);
            position += written.text;
            keys += written.free ? '1' : '0';
        }
        std::vector<Written> adp;
        if (isotropic) {
            adp.push_back(values.add(site->adp_iso, unit, where + " Uiso", 1e-5));
            uiso.emplace(&site->adp_iso, std::pair{label, unit});
        } else {
            adp = tensor_values(structure, label, where, unit, values);
        }
        while (adp.size() < 6) adp.push_back({" 0.000000", false});
        for (const auto& one : adp) keys += one.free ? '1' : '0';
        // The position line ends with z, where Jana's own does; the keys of both lines follow the displacements.
        out.lines += position + "\n" + parameter_line(adp, keys);
    }
    if (out.lines.empty()) unsupported(name + "the structure has no atoms");

    out.restrictions = equal_uiso_lines(values, uiso);
    return out;
}

// Two widths Jana adds into one value: both fixed, or one of them free and the other 0 and fixed.
Written sum(const Parameter* instrument, const Parameter* phase, double factor, const std::string& name,
            Values& values) {
    double total = 0.;
    bool free = false;
    for (const auto& [own, other] : {std::pair{instrument, phase}, std::pair{phase, instrument}}) {
        if (own == nullptr) continue;
        total += own->value.get();
        if (!own->free.get()) continue;
        if (other && other->free.get()) {
            unsupported(name + ": the instrument's and the phase's widths are both free, and Jana2020 holds one value "
                               "for both");
        }
        if (other && other->value.get() != 0.) {
            unsupported(name + ": the instrument's and the phase's widths, one free and one fixed and not 0, are not "
                               "written to Jana2020, which holds one value for both");
        }
        free = true;
        values.cover(*own);
    }
    return {field(total * factor, name, coefficient_error(total * factor)), free};
}

std::string profile_text(const BraggPdExperiment& experiment, const Structure& structure, const std::vector<double>& x,
                         const std::vector<double>& sigma, Values& values, program_export::Notes& notes) {
    const auto name = experiment.name.value() + ": ";
    const double a = x.front(), b = x.back();
    std::vector<double> terms;
    bool free = false;
    // The project's own terms are held to the digits a coefficient needs. A fitted series is judged by the curve of its
    // terms as written, so each takes the digits Jana writes.
    const bool own = experiment.background_type != "line-segment";
    const auto term_text = [&](double term, std::size_t i) {
        return field(term, name + "term " + std::to_string(i + 1) + " of the background in Jana's series",
                     own ? coefficient_error(term) : kAnyError);
    };
    const auto rounded = [&](std::vector<double> c) {
        for (std::size_t i = 0; i < c.size(); ++i) {
            const std::string text = term_text(c[i], i);
            if (detail::read_number(text.substr(text.find_first_not_of(' ')), c[i]) != detail::NumberToken::ok) {
                throw std::logic_error("a Jana field does not read back: " + text);
            }
        }
        return c;
    };
    if (!own) {
        // Checked as Jana holds it, the rounded Legendre terms.
        const auto as_written = [&](const std::vector<double>& c) -> program_export::Curve {
            return [held = jana::chebyshev_from_jana(rounded(jana::jana_from_chebyshev(c))), a, b](double at) {
                const double t = (2. * at - a - b) / (b - a);
                double next = 0., after = 0.;
                for (std::size_t k = held.size(); k-- > 1;) {
                    const double now = held[k] + 2. * t * next - after;
                    after = next;
                    next = now;
                }
                return held[0] + t * next - after;
            };
        };
        const auto series = program_export::segment_series(experiment, x, sigma, std::vector<bool>(x.size(), true),
                                                           values, "Jana2020", false, as_written);
        terms = jana::jana_from_chebyshev(series.coefficients);
        notes.converted.push_back("The fixed line-segment background is Jana's Legendre series with " +
                                  std::to_string(terms.size()) +
                                  " terms, fitted by least squares on the points: it differs by " + series.difference +
                                  ".");
    } else {
        auto series = program_export::chebyshev_background(experiment, a, b, values, "Jana2020");
        terms = jana::jana_from_chebyshev(series.coefficients, &series.rounding);
        free = series.free;
        if (free) {
            for (const auto& term : experiment.background_terms) values.cover(term->coef);
        }
        notes.converted.push_back("The background is Jana's Legendre series √((2n+1)/2) Pₙ over the measured range, the "
                                  "same curve as EasyDiffraction's.");
        // Where the terms mixed into one cancel, what is left is their rounding and not a value of the project.
        for (std::size_t i = 0; i < terms.size(); ++i) {
            if (terms[i] == 0. || std::abs(terms[i]) > series.rounding[i]) continue;
            notes.converted.push_back(std::format("Term {} of the background in Jana's series, {}, is written as 0: the "
                                                  "project's terms cancel there to the last digits they hold.",
                                                  i + 1, terms[i]));
            terms[i] = 0.;
        }
    }
    if (terms.empty()) terms.push_back(0.);
    if (terms.size() > 36) unsupported(name + "Jana2020's background has at most 36 terms");

    std::string out = "bckgtype 1 bckgnum " + std::to_string(terms.size()) + " manbckg 0 asymm 0\n";
    out += "proffun 3 strain 0\nend\n" + kRule + "\n";
    const Written none{" 0.000000", false};
    const auto& zero = experiment.instrument.calib_twotheta_offset;
    out += "# Shift parameters - zero, sycos, sysin\n";
    const double shift = 100. * value(zero);
    out += parameter_line({zero ? values.add(*zero, 100., name + "zero", coefficient_error(shift)) : none, none, none});
    out += "# Background parameters\n";
    for (std::size_t from = 0; from < terms.size(); from += 6) {
        std::vector<Written> line;
        for (std::size_t i = from; i < std::min(from + 6, terms.size()); ++i) {
            line.push_back({term_text(terms[i], i), free});
        }
        out += parameter_line(line);
    }
    const auto& cell = structure.cell;
    std::vector<Written> lengths;
    for (const auto& [parameter, what] :
         {std::pair{&cell.length_a, "cell a"}, std::pair{&cell.length_b, "cell b"}, std::pair{&cell.length_c, "cell c"},
          std::pair{&cell.angle_alpha, "cell α"}, std::pair{&cell.angle_beta, "cell β"},
          std::pair{&cell.angle_gamma, "cell γ"}}) {
        lengths.push_back(
            values.add(*parameter, 1., structure.name.value() + ": " + what, lengths.size() < 3 ? 1e-5 : 1e-4));
    }
    out += "# Cell parameters - a,b,c,alpha,beta,gamma\n" + parameter_line(lengths);

    const SampleBroadening* row = nullptr;
    for (const auto& one : experiment.sample_broadening) {
        if (one->structure_id.value() == structure.name.value()) row = one.get();
    }
    if (row) {
        for (const auto& [model, kind] : {std::pair{row->size_model.value(), "size"},
                                          std::pair{row->strain_model.value(), "strain"}}) {
            if (model != "none" && model != "isotropic") {
                unsupported(detail::joined({name, "anisotropic ", kind, " broadening (", model,
                    ") is not written to Jana2020"}));
            }
        }
        if (values.engaged(row->broad_gauss_size)) {
            unsupported(name + "a Gaussian size width is not written to Jana2020");
        }
    }
    const auto& peak = experiment.peak;
    const auto held = [](const OptionalParameter& p) { return p ? &*p : nullptr; };
    // Jana's Gaussian terms are variances in (0.01°)², its Lorentzian ones full widths in 0.01°.
    const double variance = 1e4 / (8. * std::numbers::ln2);
    out += "# Gaussian parameters - U,V,W,P\n";
    out += parameter_line({sum(held(peak.broad_gauss_u), row ? &row->broad_gauss_strain : nullptr, variance,
                               name + "the Gaussian tan²θ width (U)", values),
                           sum(held(peak.broad_gauss_v), nullptr, variance, name + "V", values),
                           sum(held(peak.broad_gauss_w), nullptr, variance, name + "W", values), none});
    out += "# Lorentzian parameters - LX,LXe,LY,LYe\n";
    out += parameter_line({sum(held(peak.broad_lorentz_y), row ? &row->broad_lorentz_size : nullptr, 100.,
                               name + "the Lorentzian 1/cos θ width (Y)", values),
                           none,
                           sum(held(peak.broad_lorentz_x), row ? &row->broad_lorentz_strain : nullptr, 100.,
                               name + "the Lorentzian tan θ width (X)", values),
                           none});
    return out;
}

struct Job {
    std::string m40, m41, m50, m90;
};

// The one structure the experiment has an enabled link to.
Structure& only_phase(Project& project, const BraggPdExperiment& experiment, const std::string& name) {
    Structure* phase = nullptr;
    for (const auto& one : project.structures) {
        if (!program_export::link_for(experiment, *one)) continue;
        if (phase) unsupported(name + "several phases are not written to Jana2020");
        phase = one.get();
    }
    if (!phase) unsupported(name + "no enabled phase");
    return *phase;
}

void check_structure(const Structure& structure) {
    const auto where = structure.name.value() + ": ";
    if (!structure.atom_site_moment.empty()) unsupported(where + "magnetic scattering is not written to Jana2020");
    if (extracts_intensities(structure)) {
        unsupported(where + "a " + calc_method_token(structure) +
                    " phase extracts its intensities, which is not written to Jana2020");
    }
    if (!structure.scattering_lengths_fm.empty()) {
        unsupported(where + "Jana2020 uses its own neutron scattering lengths; remove the structure's own lengths to "
                            "export it");
    }
}

// The .m90's rows: the angle, the intensity and its s.u.
std::string points_text(const BraggPdExperiment& experiment, const std::vector<double>& x, const std::vector<double>& y,
                        const std::vector<double>& sigma, const std::string& name) {
    if (x.size() < 2 || y.size() != x.size() || sigma.size() != x.size()) {
        unsupported(name + "the pattern needs points with intensities and their s.u.s");
    }
    const auto out = program_export::excluded_points(x, experiment);
    if (std::find(out.begin(), out.end(), true) != out.end()) {
        unsupported(name + "excluded regions are not written to Jana2020");
    }
    std::string points;
    for (std::size_t i = 0; i < x.size(); ++i) {
        if (!std::isfinite(x[i]) || (i > 0 && x[i] <= x[i - 1]) || !std::isfinite(y[i]) || !std::isfinite(sigma[i]) ||
            sigma[i] <= 0.) {
            unsupported(name + "the points must increase and every s.u. be positive");
        }
        points += std::format("  {} {} {}\n", x[i], y[i], sigma[i]);
    }
    return points;
}

std::string model_text(Structure& structure, const Atoms& held) {
    const auto& cell = structure.cell;
    std::string m50 = "Version Jana2006\ntitle " + structure.name.value() + "\n";
    m50 += std::format("cell {} {} {} {} {} {}\n", cell.length_a.value.get(), cell.length_b.value.get(),
                       cell.length_c.value.get(), cell.angle_alpha.value.get(), cell.angle_beta.value.get(),
                       cell.angle_gamma.value.get());
    m50 += "esdcell 0 0 0 0 0 0\n" + symmetry_text(structure);
    for (const auto& type : held.types) m50 += "atom " + type + "\n";
    m50 += "end\n" + kRule + "\nrefine\n" + held.restrictions + "end refine\n";
    return m50;
}

void add_notes(const Values& values, program_export::Notes& notes) {
    notes.converted.push_back("The scale is written as 1 and free: how Jana's scale relates to EasyDiffraction's is not "
                              "known. Refine the scale first, alone.");
    notes.converted.push_back("The zero is Jana's shift in 0.01°. The Gaussian widths are variances in (0.01°)², "
                              "U, V and W times 10⁴/(8 ln 2); the Lorentzian 1/cos θ width is LX and the tan θ width LY, "
                              "in 0.01°. The phase's size and strain widths are added to the instrument's.");
    notes.converted.push_back("An atom's ai is its occupancy times its site's multiplicity over the general position's. "
                              "Displacements are written as U.");
    notes.converted.push_back("Values are rounded to Jana's 9 columns: 7 digits and 6 decimals, or more where a "
                              "coefficient needs them.");
    if (values.symmetry_ties()) {
        notes.converted.push_back("Of values symmetry ties together only the independent one is marked free.");
        notes.unchecked.push_back("That Jana2020 moves the values symmetry ties together with the free one.");
    }
    notes.differences.push_back("Jana uses its own neutron scattering lengths.");
    notes.unchecked.push_back("The profile and scale are unchecked: no calculation with Jana2020 has been compared with "
                              "EasyDiffraction's.");
    notes.unchecked.push_back("The lpfactor 3 in project.m90, written as Jana writes it for neutrons, and the symmetry "
                              "code Jana puts after the space group's number, which is left out.");
}

Job build(Project& project, program_export::Notes& notes) {
    if (project.experiments.empty() || project.structures.empty() || project.sequential_fit.declared()) {
        unsupported("expected a project with one measured powder pattern and one structure");
    }
    Values values(project);
    for (const auto& experiment : project.experiments) check_experiment(*experiment, values);
    if (project.experiments.size() > 1) unsupported("several patterns are not written to one Jana2020 job");
    const auto& experiment = *project.experiments.front();
    const auto name = experiment.name.value() + ": ";

    Structure& structure = only_phase(project, experiment, name);
    check_structure(structure);
    const auto& link = *program_export::link_for(experiment, structure);
    if (link.has_extinction()) unsupported(name + structure.name.value() + ": extinction is not written to Jana2020");
    program_export::refuse_own_profile(experiment, link, "Jana2020", "the job has one profile");
    if (!link.scale.free.get() || values.tied(link.scale)) {
        unsupported(name + "a fixed or tied scale is not written to Jana2020: how its scale relates to "
                           "EasyDiffraction's is not known, so the job starts from a free scale of 1");
    }
    values.cover(link.scale);

    if (!experiment.data) unsupported(name + "it has no measured pattern");
    const auto& data = *experiment.data;
    const auto& x = data.axis();
    const auto& y = data.intensity_meas.get();
    const auto sigma = program_export::written_sigma(x, experiment);
    const std::string points = points_text(experiment, x, y, sigma, name);

    const auto held = atoms(structure, values);
    Job job;
    const std::string zeros = parameter_line(std::vector<Written>(6, {" 0.000000", false}));
    job.m40 = std::format("{:5}    0    0    1\n", structure.atom_sites.size());
    std::vector<Written> scale(6, {" 0.000000", false});
    scale[0] = {" 1.000000", true};
    job.m40 += parameter_line(scale) + zeros + zeros + zeros + held.lines;

    job.m41 = profile_text(experiment, structure, x, sigma, values, notes);

    job.m50 = model_text(structure, held);

    job.m90 = std::format("datblock Block1\nnref {}\nradtype 2 dattype 2 pwdmethod 0\nlambda {} lpfactor 3\nend\n"
                          "Data Block1\n",
                          x.size(), value(experiment.instrument.setup_wavelength)) +
              points;
    values.require_placed(project);

    add_notes(values, notes);
    return job;
}

}  // namespace

std::string export_jana_project(const Project& stored, const std::string& directory, bool fixed) {
    if (fixed) {
        unsupported("an export with nothing free is not written to Jana2020: how its scale relates to EasyDiffraction's "
                    "is not known, so the job needs a free scale");
    }
    const Project source = program_export::up_to_date(stored, "Jana2020");
    Project project = source;
    program_export::Notes notes;
    program_export::beta_tensors_to_u(project, "Jana2020", true, notes);
    const auto job = build(project, notes);
    return program_export::publish(source, "jana", directory, "project.m50", [&](const fs::path& folder) {
        program_export::text_file(folder / "project.m50") << job.m50;
        program_export::text_file(folder / "project.m40") << job.m40;
        program_export::text_file(folder / "project.m41") << job.m41;
        program_export::text_file(folder / "project.m90") << job.m90;
        notes.write(folder, "Jana2020", project);
        program_export::write_fit_results(source, folder, "project.m50", "Jana2020");
    });
}

}  // namespace edi
