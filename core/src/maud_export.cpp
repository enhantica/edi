// SPDX-License-Identifier: BSD-3-Clause
// A project as a MAUD analysis (ADR-0146): project.par with the pattern's points inside, in the nested objects MAUD
// 3.06 saves and reads. A free value is written with an error in brackets, `0.19(0)`, and a value that follows another
// as `#equalTo c + r * #refN` of the other's `#refN` (MAUD Parameter.writeParameter), so the analysis moves along the
// same directions as the project. MAUD holds one scale for each phase, so one pattern is written.
#include "maud_export.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <map>
#include <numbers>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "edi/instrument_file.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/project_import.hpp"
#include "fullprof_project_io.hpp"
#include "program_export.hpp"

namespace edi {
namespace {

namespace fs = std::filesystem;

[[noreturn]] void unsupported(const std::string& message) { throw IoError("MAUD export: " + message); }

double value(const OptionalParameter& p) { return p ? p->value.get() : 0.; }
bool is_free(const OptionalParameter& p) { return p && p->free.get(); }
// Not 0, or free: a term that changes the pattern or can.
bool engaged(const Parameter& p) { return p.value.get() != 0. || p.free.get(); }
bool engaged(const OptionalParameter& p) { return p && engaged(*p); }

// The shortest text that reads back as the same number, with a decimal point whatever the locale.
std::string number(double v) {
    if (!std::isfinite(v)) unsupported("a value is not a finite number");
    char buffer[32];
    const auto [end, error] = std::to_chars(buffer, buffer + sizeof buffer, v);
    if (error != std::errc{}) unsupported("a number could not be written");
    std::string text(buffer, end);
    if (text.find_first_of(".e") == std::string::npos) text += ".0";
    return text;
}

std::string quoted(const std::string& text) {
    if (text.empty() || text.find_first_of("'\r\n") != std::string::npos) {
        unsupported("the name '" + text + "' is empty or holds a quote or a line break");
    }
    return "'" + text + "'";
}

// The analysis's values. Each is written as a placeholder and filled in once the whole analysis is known, since a
// value that follows another names the other's `#refN`.
class Values {
public:
    explicit Values(Project& project) {
        for (auto& relation : detail::relation_directions(project, "MAUD", true)) {
            follows_.emplace(relation.target, relation);
            leads_.insert(relation.source);
        }
    }

    // Free, or following a free value.
    bool moves(const Parameter& parameter) const { return parameter.free.get() || follows_.contains(&parameter); }
    // Following another value, or followed by one.
    bool tied(const Parameter& parameter) const {
        return follows_.contains(&parameter) || leads_.contains(&parameter);
    }

    // `parameter` × `factor`, in MAUD's units; `name` says which value it is.
    std::string add(const Parameter& parameter, double factor, const std::string& name) {
        if (!written_.emplace(&parameter, Written{name, factor}).second) unsupported(name + " would be written twice");
        slots_.push_back(&parameter);
        return std::string(1, '\x01') + std::to_string(slots_.size() - 1) + '\x02';
    }

    // A free value written through a conversion of its own: the background terms, the crystallite size and strain.
    void cover(const Parameter& parameter) { covered_.insert(&parameter); }

    std::string text(const std::string& body) const {
        // A value another written value follows gets `#refN`, numbered in the order the values are written.
        std::map<const Parameter*, int> references;
        for (const Parameter* slot : slots_) {
            const auto tie = follows_.find(slot);
            if (tie == follows_.end()) continue;
            if (!written_.contains(tie->second.source)) {
                unsupported(written_.at(slot).name + " follows a value that has no place in the MAUD analysis");
            }
        }
        for (const Parameter* slot : slots_) {
            const bool leads = std::any_of(follows_.begin(), follows_.end(), [&](const auto& entry) {
                return entry.second.source == slot && written_.contains(entry.first);
            });
            if (leads) references.emplace(slot, static_cast<int>(references.size()) + 1);
        }
        std::string out;
        for (std::size_t i = 0; i < body.size(); ++i) {
            if (body[i] != '\x01') {
                out += body[i];
                continue;
            }
            const auto end = body.find('\x02', i);
            out += render(slots_.at(std::stoul(body.substr(i + 1, end - i - 1))), references);
            i = end;
        }
        return out;
    }

    // Every free value of the project has a place in the analysis.
    void require_placed(Project& project) const {
        for (const auto& entry : parameter_entries(project)) {
            const Parameter* p = entry.parameter;
            if (!p->free.get() || covered_.contains(p) || written_.contains(p)) continue;
            unsupported(entry.path + " is free and has no place in the MAUD analysis; fix it to export");
        }
    }

private:
    struct Written {
        std::string name;
        double factor = 1.;
    };

    std::string render(const Parameter* parameter, const std::map<const Parameter*, int>& references) const {
        const auto& own = written_.at(parameter);
        const double now = parameter->value.get() * own.factor;
        const auto tie = follows_.find(parameter);
        std::string out = number(now);
        if (parameter->free.get() && tie == follows_.end()) out += "(0)";
        if (const auto reference = references.find(parameter); reference != references.end()) {
            out += " #ref" + std::to_string(reference->second);
        }
        if (tie != follows_.end()) {
            const Parameter* source = tie->second.source;
            const double factor = written_.at(source).factor;
            const double ratio = tie->second.slope * own.factor / factor;
            double constant = now - ratio * source->value.get() * factor;
            if (std::abs(constant) <= 1e-12 * std::max(1., std::abs(now))) constant = 0.;
            // MAUD reads the constant, the ratio and the reference as three words, and writes a negative ratio
            // after its plus sign.
            out += " #equalTo " + number(constant) + " + " + number(ratio) + " * #ref" +
                   std::to_string(references.at(source));
        }
        return out;
    }

    std::map<const Parameter*, detail::RelationDirection> follows_;
    std::set<const Parameter*> leads_;
    std::map<const Parameter*, Written> written_;
    std::vector<const Parameter*> slots_;
    std::set<const Parameter*> covered_;
};

// MAUD's space group: the Hermann–Mauguin symbol without spaces and a :1, :2, :H or :R setting.
std::string space_group(const Structure& structure) {
    std::string symbol;
    for (const char c : structure.space_group.name_h_m.value()) {
        if (c != ' ') symbol += c;
    }
    if (symbol.empty()) unsupported(structure.name.value() + ": the structure has no space group");
    std::string code = structure.space_group.coord_system_code.value();
    std::transform(code.begin(), code.end(), code.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; });
    if (code == "1") return symbol + ":1";
    if (code == "2") return symbol + ":2";
    if (code == "h") return symbol + ":H";
    if (code == "r") return symbol + ":R";
    return symbol;
}

const LinkedStructure* link_for(const BraggPdExperiment& experiment, const Structure& structure) {
    for (const auto& link : experiment.linked_structures) {
        if (link->enabled.get() && link->structure_id.value() == structure.name.value()) return link.get();
    }
    return nullptr;
}

const SampleBroadening* broadening_for(const BraggPdExperiment& experiment, const Structure& structure) {
    for (const auto& row : experiment.sample_broadening) {
        if (row->structure_id.value() == structure.name.value()) return row.get();
    }
    return nullptr;
}

bool doublet(const BraggPdExperiment& experiment) {
    const auto& instrument = experiment.instrument;
    return value(instrument.setup_wavelength_2) != 0. && value(instrument.setup_wavelength_2_to_1_ratio) != 0.;
}

bool tch(const BraggPdExperiment& experiment) {
    return experiment.peak.type.value_or("cwl_tch_pseudo_voigt") == "cwl_tch_pseudo_voigt";
}

void check_experiment(const BraggPdExperiment& experiment, const Values& values) {
    const auto name = experiment.name.value() + ": ";
    if (experiment.experiment_type.effective_sample_form() == SampleFormEnum::SINGLE_CRYSTAL) {
        unsupported(name + "a single-crystal experiment is not written to MAUD, which takes powder patterns here");
    }
    if (experiment.experiment_type.effective_sample_form() != SampleFormEnum::POWDER ||
        experiment.experiment_type.effective_scattering_type() != ScatteringTypeEnum::BRAGG || !experiment.data ||
        experiment.calculation_only) {
        unsupported(name + "MAUD takes measured powder diffraction patterns");
    }
    if (experiment.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT) {
        unsupported(name + "time-of-flight (TOF) patterns are not written to MAUD");
    }
    if (experiment.experiment_type.effective_radiation_probe() != RadiationProbeEnum::XRAY) {
        unsupported(name + "neutron patterns are not written to MAUD, which takes X-ray patterns here");
    }
    if (experiment.absorption.type.value_or("none") != "none") unsupported(name + "absorption is not written to MAUD");
    if (!experiment.preferred_orientation.empty()) {
        unsupported(name + "preferred orientation is not written to MAUD");
    }
    for (const OptionalParameter* correction : instrument_corrections(const_cast<BraggPdExperiment&>(experiment))) {
        if (engaged(*correction)) unsupported(name + "MAUD has no place for the instrument's correction terms");
    }
    const auto& peak = experiment.peak;
    const auto type = peak.type.value_or("cwl_tch_pseudo_voigt");
    if (type == "cwl_tch_pseudo_voigt_fcj" || type == "cwl_pseudo_voigt_fcj") {
        unsupported(name + "the FCJ peak asymmetry is not written to MAUD");
    }
    if (type == "cwl_pseudo_voigt_berar_baldinozzi") {
        for (const auto* term : {&peak.asym_beba_a0, &peak.asym_beba_b0, &peak.asym_beba_a1, &peak.asym_beba_b1}) {
            if (engaged(*term)) unsupported(name + "a peak asymmetry that is free or not 0 is not written to MAUD");
        }
    } else if (type != "cwl_tch_pseudo_voigt" && type != "cwl_pseudo_voigt") {
        unsupported(name + "the analysis writes a pseudo-Voigt peak, not " + type);
    }
    if (peak.resolution_kind == "table" || peak.lorentz_law == "two_theta") {
        unsupported(name + "a width table or a Lorentzian width law in 2θ is not written to MAUD");
    }
    if (engaged(peak.broad_lorentz_z)) unsupported(name + "MAUD's widths have no constant Lorentzian term (Z)");
    if (tch(experiment) && engaged(peak.broad_lorentz_x)) {
        unsupported(name + "a Lorentzian tan θ width of the instrument (X) is not written to MAUD");
    }
    const auto& instrument = experiment.instrument;
    if (engaged(instrument.calib_sample_transparency)) unsupported(name + "sample transparency is not written to MAUD");
    if (engaged(instrument.calib_sample_displacement)) unsupported(name + "sample displacement is not written to MAUD");
    for (const OptionalParameter* wavelength : {&instrument.setup_wavelength, &instrument.setup_wavelength_2,
                                                &instrument.setup_wavelength_2_to_1_ratio}) {
        if (*wavelength && values.moves(**wavelength)) {
            unsupported(name + "a free wavelength, or one following a free value, is not written to MAUD");
        }
    }
    if (!(value(instrument.setup_wavelength) > 0.)) unsupported(name + "the wavelength must be positive");
    // MAUD's tube is unpolarised, (1 + cos²2θm cos²2θ)/2, which is EasyDiffraction's K 0.5.
    if (is_free(instrument.setup_polarization_coefficient) || is_free(instrument.setup_monochromator_twotheta)) {
        unsupported(name + "MAUD's polarisation and monochromator angle are not refined");
    }
    if (value(instrument.setup_polarization_coefficient) != 0.5) {
        const double k = value(instrument.setup_polarization_coefficient);
        unsupported(name + "a polarised tube (polarisation K " + number(k) +
                    ") is not written to MAUD, whose tube is unpolarised: K 0.5");
    }
}

// The phase's Delft crystallite size in Å and r.m.s. microstrain, from EasyDiffraction's Lorentzian 1/cos θ width
// (the phase's own and the instrument's Y, added) and Gaussian tan θ strain width, both full widths in degrees:
// D = 2λ·180/(π²L), ε = √G_e·π/(360 √(8 ln 2)). A size width of 0 is a D of 0, which MAUD reads as no broadening.
struct Delft {
    std::string size = "0.0";
    std::string strain = "0.0";
};

Delft delft(const BraggPdExperiment& experiment, const Structure& structure, std::size_t phases, Values& values) {
    const auto name = experiment.name.value() + ": " + structure.name.value() + ": ";
    const auto* row = broadening_for(experiment, structure);
    const Parameter* own_size = row ? &row->broad_lorentz_size : nullptr;
    const Parameter* own_strain = row ? &row->broad_gauss_strain : nullptr;
    const Parameter* instrument_size = tch(experiment) && experiment.peak.broad_lorentz_y
                                           ? &*experiment.peak.broad_lorentz_y
                                           : nullptr;
    if (row) {
        for (const auto& [model, kind] : {std::pair{row->size_model.value(), "size"},
                                          std::pair{row->strain_model.value(), "strain"}}) {
            if (model != "none" && model != "isotropic") {
                unsupported(name + "anisotropic " + kind + " broadening (" + model + ") is not written to MAUD");
            }
        }
    }
    const bool any = (row && std::any_of(kIsotropicTerms.begin(), kIsotropicTerms.end(),
                                         [&](auto term) { return engaged(row->*term); })) ||
                     (instrument_size && engaged(*instrument_size));
    if (any && doublet(experiment)) {
        unsupported(name + "a doublet with a size or strain width, the instrument's 1/cos θ width (Y) included, is "
                           "not written to MAUD, whose width then differs between the two lines");
    }
    if (row && engaged(row->broad_gauss_size)) unsupported(name + "a Gaussian size width is not written to MAUD");
    if (row && engaged(row->broad_lorentz_strain)) {
        unsupported(name + "a Lorentzian strain width is not written to MAUD");
    }
    if (instrument_size && instrument_size->free.get() && phases > 1) {
        unsupported(name + "a free Lorentzian 1/cos θ width of the instrument (Y) with several phases is not written "
                           "to MAUD, which holds it in each phase's crystallite size");
    }
    for (const Parameter* term : {own_size, own_strain, instrument_size}) {
        if (term && values.tied(*term)) {
            unsupported(name + "a size or strain width that follows another value, or that another follows, is not "
                               "written to MAUD, whose crystallite size and microstrain are other quantities");
        }
    }
    Delft out;
    const double lambda = value(experiment.instrument.setup_wavelength);
    const double l_own = own_size ? own_size->value.get() : 0.;
    const double l_instrument = instrument_size ? instrument_size->value.get() : 0.;
    const bool own_free = own_size && own_size->free.get();
    const bool instrument_free = instrument_size && instrument_size->free.get();
    if (own_free && instrument_free) {
        unsupported(name + "the phase's size width and the instrument's Y are both free, and MAUD holds one "
                           "crystallite size for both");
    }
    if ((own_free && l_instrument != 0.) || (instrument_free && l_own != 0.)) {
        unsupported(name + "the phase's size width and the instrument's Y, one free and one fixed and not 0, are "
                           "not written to MAUD, which holds one crystallite size for both");
    }
    const double width = l_own + l_instrument;
    const bool size_free = own_free || instrument_free;
    if (width < 0.) unsupported(name + "the 1/cos θ width is negative");
    if (width == 0. && size_free) {
        unsupported(name + "a free size width of 0 is not written to MAUD, whose crystallite size cannot start from "
                           "no broadening");
    }
    if (width > 0.) {
        out.size = number(2 * lambda * 180. / (std::numbers::pi * std::numbers::pi * width)) + (size_free ? "(0)" : "");
    }
    if (own_size && own_free) values.cover(*own_size);
    if (instrument_size && instrument_free) values.cover(*instrument_size);
    if (own_strain) {
        const double g = own_strain->value.get();
        if (g < 0.) unsupported(name + "the Gaussian strain width is negative");
        if (g == 0. && own_strain->free.get()) {
            unsupported(name + "a free strain width of 0 is not written to MAUD");
        }
        out.strain = number(std::sqrt(g) * std::numbers::pi / (360. * std::sqrt(8 * std::log(2.)))) +
                     (own_strain->free.get() ? "(0)" : "");
        if (own_strain->free.get()) values.cover(*own_strain);
    }
    return out;
}

// The criteria a fixed line-segment background meets as MAUD's polynomial.
constexpr std::size_t kMostTerms = 24;
constexpr double kRmsLimit = 0.5;
constexpr double kPointLimit = 3.;

struct Background {
    std::vector<double> power;  // Σ aₖ (2θ)ᵏ
    bool free = false;
    std::string note;
};

double power_at(const std::vector<double>& power, double x) {
    double sum = 0.;
    for (std::size_t k = power.size(); k-- > 0;) sum = sum * x + power[k];
    return sum;
}

Background background(const BraggPdExperiment& experiment, const std::vector<double>& x,
                      const std::vector<double>& sigma, const std::vector<bool>& kept, Values& values) {
    const auto name = experiment.name.value() + ": ";
    for (const auto& term : experiment.background_terms) {
        if (values.tied(term->coef)) unsupported(name + "a background term that follows or leads another value is not "
                                                        "written to MAUD");
    }
    for (const auto& point : experiment.background) {
        if (values.tied(point->intensity)) {
            unsupported(name + "a background height that follows or leads another value is not written to MAUD");
        }
    }
    const double a = x.front(), b = x.back();
    if (experiment.background_type != "line-segment") {
        const auto series = program_export::chebyshev_background(experiment, a, b, "MAUD");
        if (series.free) {
            for (const auto& term : experiment.background_terms) values.cover(term->coef);
        }
        return {program_export::chebyshev_as_power(series.coefficients, a, b), series.free, {}};
    }
    for (const auto& point : experiment.background) {
        if (point->intensity.free.get()) {
            unsupported(name + "free line-segment heights are not written to MAUD, whose polynomial would refine "
                               "along other directions; fix the background first, or export with --fixed");
        }
    }
    const auto curve = program_export::segment_curve(experiment, x, "MAUD");
    for (std::size_t terms = 1; terms <= kMostTerms; ++terms) {
        const auto c = program_export::chebyshev_fit(x, curve, sigma, kept, a, b, terms);
        if (c.empty()) break;
        // Checked as MAUD evaluates it, the power series in 2θ.
        const auto power = program_export::chebyshev_as_power(c, a, b);
        double squares = 0., worst = 0.;
        std::size_t count = 0;
        for (std::size_t i = 0; i < x.size(); ++i) {
            if (!kept[i]) continue;
            const double d = std::abs(power_at(power, x[i]) - curve[i]) / sigma[i];
            squares += d * d;
            worst = std::max(worst, d);
            ++count;
        }
        const double rms = std::sqrt(squares / static_cast<double>(count));
        if (std::isfinite(rms) && rms <= kRmsLimit && worst <= kPointLimit) {
            return {power, false,
                    "The fixed line-segment background is MAUD's polynomial with " + std::to_string(terms) +
                        " terms, fitted by least squares on the fitted points: it differs by " + number(rms) +
                        " σ rms and at most " + number(worst) + " σ."};
        }
    }
    unsupported(name + "the fixed line-segment background has no MAUD polynomial of up to " +
                std::to_string(kMostTerms) + " terms within 0.5 σ rms and 3 σ at every point");
}

// The excluded runs of points as MAUD regions, each written with its ends halfway to the kept points beside it, as
// MAUD keeps a region's ends; a run at an end of the pattern reaches one step beyond the data.
std::vector<std::pair<double, double>> regions(const std::vector<double>& x, const std::vector<bool>& out) {
    std::vector<std::pair<double, double>> runs;
    const std::size_t n = x.size();
    for (std::size_t i = 0; i < n; ++i) {
        if (!out[i]) continue;
        std::size_t j = i;
        while (j + 1 < n && out[j + 1]) ++j;
        const double low = i == 0 ? x[0] - (x[1] - x[0]) : 0.5 * (x[i - 1] + x[i]);
        const double high = j + 1 == n ? x[n - 1] + (x[n - 1] - x[n - 2]) : 0.5 * (x[j] + x[j + 1]);
        runs.emplace_back(low, high);
        i = j;
    }
    return runs;
}

std::string object(const std::string& name, const std::string& inside) {
    return "#subordinateObject_" + name + "\n\n" + inside + "\n#end_subordinateObject_" + name + "\n\n";
}

std::string loop(const std::string& tag, const std::vector<std::string>& rows) {
    std::string out = "loop_\n" + tag + "\n";
    for (const auto& row : rows) out += "  " + row + "\n";
    return out + "\n";
}

std::string phase_text(const BraggPdExperiment& experiment, const Structure& structure, const LinkedStructure& link,
                       std::size_t phases, Values& values) {
    const auto name = structure.name.value();
    if (link.has_extinction()) {
        unsupported(experiment.name.value() + ": " + name + ": extinction is not written to MAUD");
    }
    const double volume = detail::cell_volume(structure);
    const auto& cell = structure.cell;
    // MAUD's phase scale holds the cell volume squared: a scale that is not free cannot follow a moving cell.
    if (!link.scale.free.get() || values.tied(link.scale)) {
        for (const Parameter* p : {&cell.length_a, &cell.length_b, &cell.length_c, &cell.angle_alpha, &cell.angle_beta,
                                   &cell.angle_gamma}) {
            if (values.moves(*p)) {
                unsupported(experiment.name.value() + ": " + name + ": a fixed or tied scale whose cell is free or "
                            "follows a free value is not written to MAUD, whose scale holds the cell volume");
            }
        }
    }
    std::string out = "_pd_phase_name " + quoted(name) + "\n";
    out += "_symmetry_space_group_name_H-M " + space_group(structure) + "\n";
    const std::array<std::pair<const char*, const Parameter*>, 6> lengths{{{"_cell_length_a", &cell.length_a},
                                                                          {"_cell_length_b", &cell.length_b},
                                                                          {"_cell_length_c", &cell.length_c},
                                                                          {"_cell_angle_alpha", &cell.angle_alpha},
                                                                          {"_cell_angle_beta", &cell.angle_beta},
                                                                          {"_cell_angle_gamma", &cell.angle_gamma}}};
    for (const auto& [tag, parameter] : lengths) {
        out += std::string(tag) + " " + values.add(*parameter, 1., name + " " + (tag + 1)) + "\n";
    }
    out += "_riet_par_phase_scale_factor " + values.add(link.scale, volume * volume, name + " scale") + "\n\n";
    const auto sizes = delft(experiment, structure, phases, values);
    out += object("Delft", "_riet_size_strain_model 'Delft'\n");
    out += object("Isotropic", "_riet_sizestrain_sym_model 'Isotropic'\n_riet_par_cryst_size " + sizes.size +
                                   "\n_riet_par_rs_microstrain " + sizes.strain + "\n");

    std::string atoms;
    const double b = 8 * std::numbers::pi * std::numbers::pi;
    for (const auto& site : structure.atom_sites) {
        const std::string label = site->id.value();
        const std::string where = name + " " + label;
        const std::string kind = site->adp_type.value();
        if (kind == "Uani" || kind == "Bani") {
            unsupported(name + ": " + label + ": anisotropic displacements (Uij) are not written to MAUD");
        }
        if (kind != "Uiso" && kind != "Biso") {
            unsupported(name + ": " + label + ": displacement type " + kind + " is not written to MAUD");
        }
        const std::string symbol = site->type_symbol.value();
        if (symbol.empty() || symbol.find_first_of(" \t'\"") != std::string::npos) {
            unsupported(name + ": " + label + ": the atom type '" + symbol + "' cannot be written to MAUD");
        }
        // The site names its one scatterer, as MAUD reads it, with MAUD's own spelling of the ion (AtomSite).
        std::string inside = "_atom_site_label " + quoted(label) + "\n_atom_site_type_symbol " + symbol + "\n";
        inside += "_atom_site_occupancy " + values.add(site->occupancy, 1., where + " occupancy") + "\n";
        inside += "_atom_site_fract_x " + values.add(site->fract_x, 1., where + " x") + "\n";
        inside += "_atom_site_fract_y " + values.add(site->fract_y, 1., where + " y") + "\n";
        inside += "_atom_site_fract_z " + values.add(site->fract_z, 1., where + " z") + "\n";
        inside += "_atom_site_B_iso_or_equiv " + values.add(site->adp_iso, kind == "Uiso" ? b : 1., where + " B") +
                  "\n\n";
        atoms += object(label, inside);
    }
    out += object("Atomic Structure", "_riet_structure_model 'Atomic Structure'\n\n" + atoms);
    return object(name, out);
}

struct Analysis {
    std::string par;
};

Analysis build(Project& project, program_export::Notes& notes) {
    if (project.experiments.empty() || project.structures.empty() || project.sequential_fit.declared()) {
        unsupported("expected a project with one measured powder pattern and at least one structure");
    }
    Values values(project);
    for (const auto& experiment : project.experiments) check_experiment(*experiment, values);
    if (project.experiments.size() > 1) {
        unsupported("several patterns are not written to MAUD, which holds one scale for each phase and one for each "
                    "pattern where EasyDiffraction holds one for each phase in each pattern; export one pattern at a "
                    "time");
    }
    for (const auto& structure : project.structures) {
        const auto name = structure->name.value() + ": ";
        if (!structure->atom_site_moment.empty()) unsupported(name + "magnetic scattering is not written to MAUD");
        if (extracts_intensities(*structure)) {
            unsupported(name + "a " + calc_method_token(*structure) +
                        " phase extracts its intensities, which is not written to MAUD");
        }
    }
    const auto& experiment = *project.experiments.front();
    const auto name = experiment.name.value() + ": ";
    const auto& data = *experiment.data;
    const auto& x = data.axis();
    const auto& y = data.intensity_meas.get();
    const auto& sigma = data.intensity_meas_su.get();
    if (x.size() < 2 || y.size() != x.size() || sigma.size() != x.size()) {
        unsupported(name + "the pattern needs points with intensities and their s.u.s");
    }
    std::string points;
    for (std::size_t i = 0; i < x.size(); ++i) {
        if (!std::isfinite(x[i]) || (i > 0 && x[i] <= x[i - 1]) || !std::isfinite(y[i]) || !std::isfinite(sigma[i]) ||
            sigma[i] <= 0.) {
            unsupported(name + "the points must increase and every s.u. be positive");
        }
        // MAUD's sigma column holds the weight 1/σ.
        points += " " + number(x[i]) + " " + number(y[i]) + " " + number(1. / sigma[i]) + "\n";
    }

    const auto& instrument = experiment.instrument;
    const auto& peak = experiment.peak;
    const auto out = program_export::excluded_points(x, experiment);
    if (std::all_of(out.begin(), out.end(), [](bool b) { return b; })) unsupported(name + "every point is excluded");
    const bool excluded = std::find(out.begin(), out.end(), true) != out.end();
    // MAUD selects points on the calibrated angle, which moves with its zero.
    if (excluded && engaged(instrument.calib_twotheta_offset)) {
        unsupported(name + "excluded points with a zero that is free or not 0 are not written to MAUD, which picks "
                           "the fitted points on the angle the zero corrects");
    }
    std::vector<bool> kept(out.size());
    std::transform(out.begin(), out.end(), kept.begin(), [](bool b) { return !b; });
    const auto bkg = background(experiment, x, sigma, kept, values);

    std::string set = "_pd_meas_dataset_id " + quoted(experiment.name.value()) + "\n\n";
    set += "_riet_meas_dataset_compute true\n_riet_chebyshev_polynomial_background false\n";
    set += "_riet_par_background_interpolated false\n";
    set += "_pd_proc_2theta_range_min 0\n_pd_proc_2theta_range_max 0\n\n";
    std::vector<std::string> terms;
    for (const double a : bkg.power) terms.push_back(number(a) + (bkg.free ? "(0)" : ""));
    set += loop("_riet_par_background_pol", terms);
    int region_count = 0;
    for (const auto& [low, high] : regions(x, out)) {
        const std::string label = "Region " + std::to_string(++region_count);
        set += object(label, "_pd_proc_info_excluded_regions " + quoted(label) + "\n\n_riet_excl_2theta_range_min " +
                                 number(low) + "\n_riet_excl_2theta_range_max " + number(high) + "\n");
    }

    std::string device = "_diffrn_measurement_device 'Diffraction Instrument'\n\n";
    device += "_pd_proc_intensity_incident 1.0\n\n";
    device += object("none cal", "_inst_intensity_calibration 'none cal'\n");
    std::string zero = "0.0";
    if (instrument.calib_twotheta_offset) {
        // MAUD adds its offset to the measured angle; EasyDiffraction's zero moves a peak to 2θ + zero.
        zero = values.add(*instrument.calib_twotheta_offset, -1., "zero");
    }
    device += object("Instrument disalignment",
                     "_inst_angular_calibration 'Instrument disalignment'\n\n" +
                         loop("_riet_par_2-theta_offset", {zero}));
    device += object("Bragg-Brentano", "_pd_instr_geometry 'Bragg-Brentano'\n\n_pd_instr_2theta_monochr_post " +
                                           number(value(instrument.setup_monochromator_twotheta)) +
                                           "\n_pd_instr_2theta_monochr_pre 0\n_diffrn_radiation_polarisn_ratio 0\n");
    device += object("Theta-2Theta", "_diffrn_measurement_method 'Theta-2Theta'\n");
    std::string tube = "_diffrn_radiation_type 'X-ray tube'\n\n";
    std::vector<std::pair<double, double>> lines{{value(instrument.setup_wavelength), 1.}};
    if (doublet(experiment)) {
        lines.emplace_back(value(instrument.setup_wavelength_2), value(instrument.setup_wavelength_2_to_1_ratio));
    }
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const std::string id = std::to_string(i + 1);
        tube += object(id, "_diffrn_radiation_wavelength_id '" + id + "'\n\n_diffrn_radiation_wavelength " +
                               number(lines[i].first) + "\n_diffrn_radiation_wavelength_wt " + number(lines[i].second) +
                               "\n");
    }
    device += object("X-ray tube", tube);
    device += object("Scintillation", "_diffrn_radiation_detector 'Scintillation'\n");
    // FWHM² = W + V t + U t² with t = tan θ (or 2θ), MAUD's HWHM √(…)/2; its mixing η₀ + η₁ 2θ, 0 for the TCH
    // instrument, whose Lorentzian Y is each phase's crystallite size.
    const auto width = [&](const OptionalParameter& p, const char* label) {
        return p ? values.add(*p, 1., std::string("instrument ") + label) : std::string("0.0");
    };
    std::string broadening = "_diffrn_inst_broadening 'Caglioti PV'\n\n";
    broadening += std::string("_riet_caglioti_d_dep ") + (peak.gauss_law == "two_theta" ? "false" : "true") + "\n";
    broadening += "_riet_asymmetry_tan_dep true\n_riet_par_asymmetry_truncation 0.4\n\n";
    broadening += loop("_riet_par_asymmetry_value", {"0.0"});
    broadening += loop("_riet_par_caglioti_value", {width(peak.broad_gauss_w, "W"), width(peak.broad_gauss_v, "V"),
                                                    width(peak.broad_gauss_u, "U")});
    if (tch(experiment)) {
        broadening += loop("_riet_par_gaussian_value", {"0.0"});
    } else {
        broadening += loop("_riet_par_gaussian_value",
                           {width(peak.mixing_eta_0, "mixing η0"), width(peak.mixing_eta_1, "mixing η1")});
    }
    device += object("Caglioti PV", broadening);
    device += object("none abs", "_exptl_absorpt_correction_type 'none abs'\n");
    set += object("Diffraction Instrument", device);

    const std::string file = experiment.name.value() + ".xy";
    std::string datafile = "_riet_meas_datafile_name " + quoted(file) + "\n\n_riet_meas_datafile_compute true\n\n";
    datafile += "#custom_object_intensity_data\n_pd_meas_number_of_points " + std::to_string(x.size()) + "\n";
    datafile += "_riet_meas_datafile_calibrated false\n_riet_meas_datafile_dspacing_based false\n";
    datafile += "_riet_meas_datafile_energy_dispersive false\n_riet_meas_datafile_constant_step false\n";
    datafile += "loop_\n_pd_meas_position _pd_meas_intensity_total _pd_meas_intensity_sigma\n" + points;
    datafile += "\n#end_custom_object_intensity_data\n";
    set += object(file, datafile);

    std::vector<const Structure*> linked;
    for (const auto& structure : project.structures) {
        if (link_for(experiment, *structure)) linked.push_back(structure.get());
    }
    if (linked.empty()) unsupported(name + "no enabled phase");
    std::vector<std::string> quantities(linked.size(), "1.0");
    std::string phases;
    for (const Structure* structure : linked) {
        phases += phase_text(experiment, *structure, *link_for(experiment, *structure), linked.size(), values);
    }
    values.require_placed(project);

    std::string sample = "data_Sample_Sample_x\n\n";
    sample += object("layer1", "_riet_spec_layer_id 'layer1'\n\n_riet_par_spec_layer_thickness 1.0E7\n\n" +
                                   loop("_pd_phase_atom_%", quantities));
    sample += object("DataFileSet_x", set);
    sample += phases;

    // MAUD reads the file's version from the number in its creation method.
    std::string par = "data_global\n_audit_creation_method 'Maud version 3.06'\n"
                      "_computing_structure_refinement 'Maud, version 3.06'\n"
                      "_publ_section_title 'Written by EasyDiffraction; export_notes.txt says what was converted'\n";
    par += "_pd_proc_ls_weight_scheme default\n_refine_ls_weighting_scheme WgtSS\n\n";
    par += object("Marqardt Least Squares",
                  "_computing_refinement_algorithm 'Marqardt Least Squares'\n\n_refine_ls_number_iteration 10\n");
    par += "\n" + sample;

    notes.converted.push_back("The pattern's points are inside project.par, each with its weight 1/σ, which MAUD's "
                              "default weighting uses. Each excluded run of points is a MAUD region whose ends lie "
                              "halfway to the kept points beside it.");
    notes.converted.push_back("The scale is MAUD's phase scale, EasyDiffraction's times the cell volume squared, with "
                              "the incident intensity and each phase's quantity 1 and fixed.");
    notes.converted.push_back("The zero is MAUD's 2θ offset with the opposite sign. Displacements are written as B, "
                              "B = 8π²U.");
    notes.converted.push_back(bkg.note.empty() ? "The background is MAUD's polynomial Σ aₖ(2θ)ᵏ, the same curve as "
                                                 "EasyDiffraction's."
                                               : bkg.note);
    notes.converted.push_back("The instrument's U, V and W are MAUD's Caglioti terms. Each phase's Lorentzian 1/cos θ "
                              "width, with the instrument's Y, is MAUD's Delft crystallite size D = 2λ·180/(π²L), and "
                              "its Gaussian strain width the microstrain ε = √G·π/(360 √(8 ln 2)).");
    notes.converted.push_back("A value that follows another, through symmetry or the project's constraints, is bound "
                              "to it with #equalTo.");
    notes.differences.push_back("MAUD combines the instrument's pseudo-Voigt and each phase's Delft size and strain "
                                "its own way, where EasyDiffraction adds the widths in the TCH pseudo-Voigt.");
    notes.differences.push_back("MAUD uses its own scattering factors.");
    return {values.text(par)};
}

}  // namespace

std::string export_maud_project(const Project& source, const std::string& directory, bool fixed) {
    Project project = fixed ? program_export::all_fixed(source) : source;
    program_export::Notes notes;
    const auto analysis = build(project, notes);
    return program_export::publish("maud", directory, "project.par", [&](const fs::path& folder) {
        program_export::text_file(folder / "project.par") << analysis.par;
        notes.write(folder, "MAUD", project);
        program_export::write_fit_results(source, folder, "project.par", "MAUD");
    });
}

}  // namespace edi
