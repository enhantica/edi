// SPDX-License-Identifier: BSD-3-Clause
// A project as a TOPAS job. Every value has a name: a free value refines under it, and a value that follows another
// (a symmetry tie or one of the project's constraints) is written as an equation of that name, so the job moves along
// the same directions as the project. The peak is TOPAS's pv with edi's TCH laws written out as equations.
#include "topas_export.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <map>
#include <numbers>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "edi/instrument_file.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"
#include "fullprof_project_io.hpp"
#include "program_export.hpp"
#include "joined_text.hpp"

namespace edi {
namespace {

namespace fs = std::filesystem;

[[noreturn]] void unsupported(const std::string& message) { throw IoError("TOPAS export: " + message); }

double value(const OptionalParameter& p) { return p ? p->value.get() : 0.; }
double radians(double degrees) { return degrees * std::numbers::pi / 180.; }

// The goniometer radius the job states, in mm. edi holds none: only the axial lengths and the displacement read it,
// and both are written against it.
constexpr double kRadius = 217.5;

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

bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

// A TOPAS parameter name: ASCII letters, digits and underscores, starting with a letter.
std::string identifier(const std::string& text) {
    std::string out;
    for (const char c : text) out += letter(c) || (c >= '0' && c <= '9') ? c : '_';
    if (out.empty() || !letter(out.front())) out = "p_" + out;
    return out;
}

std::string in_quotes(const std::string& text) {
    if (text.find_first_of("\"\r\n") != std::string::npos) unsupported("the name " + text + " holds a quote");
    return "\"" + text + "\"";
}

// How a value is written: after a keyword (`x 0.19`), as a declared parameter (`prm name 0.19`), or as a macro's name
// and value (`Zero_Error(name, 0.03)`).
enum class Form { Keyword, Prm, Macro };

// The job's values. Each is written as a placeholder and filled in once the whole job is known, since a value that
// follows another is written as an equation of the other's name.
class Values : public program_export::Ties {
public:
    explicit Values(Project& project) : Ties(project, "TOPAS", true, true) {}

    // `parameter` × `factor`, in TOPAS's units, under `name` the first time it is written.
    std::string add(const Parameter& parameter, double factor, const std::string& name, Form form) {
        auto found = written_.find(&parameter);
        if (found == written_.end()) {
            found = written_.emplace(&parameter, Written{unique(identifier(name)), factor}).first;
        } else if (found->second.factor != factor) {
            unsupported(found->second.name + " would be written twice in different units");
        }
        slots_.push_back({&parameter, form});
        return std::string(1, '\x01') + std::to_string(slots_.size() - 1) + '\x02';
    }

    // The name `parameter` was written under.
    const std::string& name(const Parameter& parameter) const { return written_.at(&parameter).name; }

    // A free value written by a statement of its own, the background's bkg.
    void cover(const Parameter& parameter) { covered_.insert(&parameter); }

    std::string text(const std::string& job) const {
        std::string out;
        for (std::size_t i = 0; i < job.size(); ++i) {
            if (job[i] != '\x01') {
                out += job[i];
                continue;
            }
            const auto end = job.find('\x02', i);
            out += render(slots_.at(std::stoul(job.substr(i + 1, end - i - 1))));
            i = end;
        }
        return out;
    }

    // Every moving value of the exported phases has a place in the job.
    void require_placed(Project& project) const {
        Ties::require_placed(project, "the TOPAS job",
                             [&](const Parameter& p) { return covered_.contains(&p) || written_.contains(&p); });
    }

private:
    struct Written {
        std::string name;
        double factor = 1.;
    };
    struct Slot {
        const Parameter* parameter = nullptr;
        Form form = Form::Keyword;
    };

    std::string unique(const std::string& name) {
        std::string out = name;
        for (int n = 2; taken_.contains(out); ++n) out = name + "_" + std::to_string(n);
        taken_.insert(out);
        return out;
    }

    std::string render(const Slot& slot) const {
        const auto& own = written_.at(slot.parameter);
        const double now = slot.parameter->value.get() * own.factor;
        if (const auto* relation = tie(*slot.parameter)) {
            const auto source = written_.find(relation->source);
            if (source == written_.end()) {
                unsupported(own.name + " follows a free value that has no place in the TOPAS job");
            }
            const double slope = relation->slope * own.factor / source->second.factor;
            const double offset = Ties::offset(*relation) * own.factor;
            const std::string& name = source->second.name;
            std::string expression = offset != 0. ? number(offset) : "";
            if (slope == 1.) {
                expression += (offset != 0. ? " + " : "") + name;
            } else if (slope < 0.) {
                expression += (offset != 0. ? " - " : "-") + (slope == -1. ? "" : number(-slope) + "*") + name;
            } else {
                expression += (offset != 0. ? " + " : "") + number(slope) + "*" + name;
            }
            if (slot.form == Form::Macro) {
                unsupported(own.name + " follows another value, which its TOPAS macro cannot take");
            }
            return slot.form == Form::Prm ? "prm " + own.name + " = " + expression + ";" : "= " + expression + ";";
        }
        const bool free = slot.parameter->free.get();
        switch (slot.form) {
            case Form::Keyword:
                return free ? own.name + " " + number(now) : number(now);
            case Form::Prm:
                return "prm " + std::string(free ? "" : "!") + own.name + " " + number(now);
            case Form::Macro:
                return std::string(free ? "" : "!") + own.name + ", " + number(now);
        }
        return {};
    }

    std::map<const Parameter*, Written> written_;
    std::vector<Slot> slots_;
    std::set<std::string> taken_;
    std::set<const Parameter*> covered_;
};

// TOPAS's space group: the Hermann–Mauguin symbol without spaces and a :2, :H or :R setting. rietx measured that
// TOPAS 6 stops on :1, so the first of two origins is refused until its spelling is known.
std::string space_group(const Structure& structure) {
    std::string symbol;
    for (const char c : structure.space_group.name_h_m.value()) {
        if (c != ' ') symbol += c;
    }
    if (symbol.empty()) unsupported(structure.name.value() + ": the structure has no space group");
    const std::string mark = program_export::setting_mark(structure);
    if (mark == "1") {
        unsupported(structure.name.value() + ": origin choice 1 of " + structure.space_group.name_h_m.value() +
                    " is not written to TOPAS yet");
    }
    return mark.empty() ? symbol : symbol + ":" + mark;
}

const SampleBroadening* broadening_for(const BraggPdExperiment& experiment, const Structure& structure) {
    for (const auto& row : experiment.sample_broadening) {
        if (row->structure_id.value() == structure.name.value()) return row.get();
    }
    return nullptr;
}

// The line segments as one fit_obj per height: its straight rise and fall to the neighbouring anchors, and for the
// first and last height the value 1 out to the end of the data, as edi holds the end heights beyond the anchors.
std::string line_segments(const BraggPdExperiment& experiment, Values& values, const std::string& prefix) {
    std::vector<const LineSegment*> anchors;
    for (const auto& point : experiment.background) anchors.push_back(point.get());
    if (anchors.empty()) unsupported(experiment.name.value() + ": the background has no points");
    std::sort(anchors.begin(), anchors.end(),
              [](const auto* a, const auto* b) { return a->position.get() < b->position.get(); });
    for (std::size_t i = 1; i < anchors.size(); ++i) {
        if (anchors[i]->position.get() == anchors[i - 1]->position.get()) {
            unsupported(experiment.name.value() + ": two background points share one position");
        }
    }
    const auto at = [&](std::size_t i) { return number(anchors[i]->position.get()); };
    const auto rise = [&](std::size_t from, std::size_t to) {
        return "(X - " + at(from) + ")/" + number(anchors[to]->position.get() - anchors[from]->position.get());
    };
    const auto fall = [&](std::size_t from, std::size_t to) {
        return "(" + at(to) + " - X)/" + number(anchors[to]->position.get() - anchors[from]->position.get());
    };
    const std::size_t n = anchors.size();
    std::string out;
    for (std::size_t i = 0; i < n; ++i) {
        std::string shape;
        if (n == 1) {
            shape = "1";
        } else if (i == 0) {
            shape = "If(X < " + at(0) + ", 1, If(X < " + at(1) + ", " + fall(0, 1) + ", 0))";
        } else if (i + 1 == n) {
            shape = "If(X < " + at(i - 1) + ", 0, If(X < " + at(i) + ", " + rise(i - 1, i) + ", 1))";
        } else {
            shape = "If(X < " + at(i - 1) + ", 0, If(X < " + at(i) + ", " + rise(i - 1, i) + ", If(X < " + at(i + 1) +
                    ", " + fall(i, i + 1) + ", 0)))";
        }
        const std::string name = prefix + "_bkg_" + anchors[i]->id.value();
        out += "  " + values.add(anchors[i]->intensity, 1., name, Form::Prm) + "\n";
        out += "  fit_obj = " + values.name(anchors[i]->intensity) + "*" + shape + ";\n";
    }
    return out;
}


// The scale and LP_Factor of one pattern. edi's polarisation 1 − K + K cos²2θm cos²2θ is (1 − K)(1 + cos²c cos²2θ)
// with cos²c = K cos²2θm/(1 − K), and TOPAS's Lorentz factor is twice edi's, so the scale is edi's × (1 − K)/2.
// Neutrons are unpolarised: c is 90°.
struct Polarisation {
    double c = 90.;
    double scale = 0.5;
};

Polarisation polarisation(const BraggPdExperiment& experiment, bool xray, const Values& values) {
    if (!xray) return {};
    const auto name = experiment.name.value() + ": ";
    const auto& instrument = experiment.instrument;
    if (values.moves(instrument.setup_polarization_coefficient) ||
        values.moves(instrument.setup_monochromator_twotheta)) {
        unsupported(name + "TOPAS's LP_Factor holds no polarisation or monochromator angle to refine");
    }
    const double k = value(instrument.setup_polarization_coefficient);
    const double m = std::pow(std::cos(radians(value(instrument.setup_monochromator_twotheta))), 2);
    const double c2 = k < 1. ? k * m / (1. - k) : 2.;
    if (k < 0. || c2 > 1.) {
        unsupported(name + "the polarisation K " + number(k) + " has no TOPAS LP_Factor, which needs K cos²2θm/(1 − K) "
                           "at most 1");
    }
    return {std::acos(std::sqrt(c2)) * 180. / std::numbers::pi, (1. - k) / 2.};
}

// The TCH widths of one phase in one pattern: the instrument's U, V, W, X and Y with the phase's own size and strain
// terms, each under its own name, combined as edi combines them.
struct Widths {
    std::string gauss;    // FWHM², deg²
    std::string lorentz;  // FWHM, deg
};

std::string tch_fwhm(const std::string& g, const std::string& l) {
    return "(" + g + "^5 + 2.69269*" + g + "^4*" + l + " + 2.42843*" + g + "^3*" + l + "^2 + 4.47163*" + g + "^2*" + l +
           "^3 + 0.07842*" + g + "*" + l + "^4 + " + l + "^5)^0.2";
}

std::string peak_lines(const Widths& widths) {
    // edi refuses a non-positive Gaussian variance before it calculates, so the root needs no guard.
    const std::string g = "Sqrt(" + widths.gauss + ")";
    const std::string l = "(" + widths.lorentz + ")";
    const std::string fwhm = tch_fwhm(g, l);
    const std::string q = "(" + l + "/" + fwhm + ")";
    return "    peak_type pv\n    pv_fwhm = " + fwhm + ";\n    pv_lor = 1.36603*" + q + " - 0.47719*" + q +
           "^2 + 0.11116*" + q + "^3;\n";
}

// The narrowest instrument width over the fitted range, for TOPAS's calculation grid: rietx measured 6 % of the
// peak between TOPAS 6 and the same model at one point per data step, and 0.3 % at 16 points per FWHM.
int convolution_step(const BraggPdExperiment& experiment, const std::vector<double>& x,
                     const program_export::FittedRange& range) {
    const auto& peak = experiment.peak;
    double narrowest = 0.;
    for (int i = 0; i <= 256; ++i) {
        const double two_theta = range.low + (range.high - range.low) * i / 256.;
        const double t = std::tan(radians(two_theta / 2)), c = std::cos(radians(two_theta / 2));
        const double g2 = value(peak.broad_gauss_u) * t * t + value(peak.broad_gauss_v) * t + value(peak.broad_gauss_w);
        const double l = value(peak.broad_lorentz_x) * t + value(peak.broad_lorentz_y) / c;
        if (!(g2 > 0.)) continue;
        const double g = std::sqrt(g2);
        const double h = std::pow(std::pow(g, 5) + 2.69269 * std::pow(g, 4) * l + 2.42843 * std::pow(g, 3) * l * l +
                                      4.47163 * g * g * l * l * l + 0.07842 * g * std::pow(l, 4) + std::pow(l, 5),
                                  0.2);
        if (h > 0. && (narrowest == 0. || h < narrowest)) narrowest = h;
    }
    std::vector<double> steps;
    for (std::size_t i = range.first; i < range.last; ++i) steps.push_back(x[i + 1] - x[i]);
    if (steps.empty() || narrowest == 0.) return 1;
    std::nth_element(steps.begin(), steps.begin() + static_cast<std::ptrdiff_t>(steps.size() / 2), steps.end());
    const double step = steps[steps.size() / 2];
    return std::max(1, static_cast<int>(std::ceil(16. * step / narrowest)));
}

void check_experiment(const BraggPdExperiment& experiment, const Values& values) {
    const auto name = experiment.name.value() + ": ";
    if (experiment.experiment_type.effective_sample_form() == SampleFormEnum::SINGLE_CRYSTAL) {
        unsupported(name + "a single-crystal experiment is not written to TOPAS, which takes powder patterns here");
    }
    if (experiment.experiment_type.effective_sample_form() != SampleFormEnum::POWDER ||
        experiment.experiment_type.effective_scattering_type() != ScatteringTypeEnum::BRAGG || !experiment.data ||
        experiment.calculation_only) {
        unsupported(name + "TOPAS takes measured powder diffraction patterns");
    }
    if (experiment.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT) {
        unsupported(name + "time-of-flight (TOF) patterns are not written to TOPAS");
    }
    if (experiment.absorption.type.value_or("none") != "none") unsupported(name + "absorption is not written to TOPAS");
    if (experiment.surface_roughness.declared()) unsupported(name + "surface roughness is not written to TOPAS");
    if (program_export::textured(experiment)) {
        unsupported(name + "preferred orientation is not written to TOPAS");
    }
    for (const OptionalParameter* correction : instrument_corrections(const_cast<BraggPdExperiment&>(experiment))) {
        if (values.engaged(*correction)) {
            unsupported(name + "TOPAS has no place for the instrument's correction terms");
        }
    }
    const auto& peak = experiment.peak;
    const auto type = peak.type.value_or("cwl_tch_pseudo_voigt");
    if (type != "cwl_tch_pseudo_voigt" && type != "cwl_tch_pseudo_voigt_fcj") {
        unsupported(name + "the job writes the TCH pseudo-Voigt profile, with or without FCJ asymmetry, not " + type);
    }
    if (peak.resolution_kind == "table" || peak.gauss_law == "two_theta" || peak.lorentz_law == "two_theta") {
        unsupported(name + "a width table or a width law in 2θ is not written to TOPAS");
    }
    if (values.engaged(peak.broad_lorentz_z)) {
        unsupported(name + "TOPAS's TCH widths have no constant Lorentzian term (Z)");
    }
    const auto& instrument = experiment.instrument;
    if (values.engaged(instrument.calib_sample_transparency)) {
        unsupported(name + "sample transparency is not written to TOPAS");
    }
    for (const OptionalParameter* wavelength : {&instrument.setup_wavelength, &instrument.setup_wavelength_2,
                                                &instrument.setup_wavelength_2_to_1_ratio}) {
        // A wavelength following a free value moves as much as a free one.
        if (values.moves(*wavelength)) {
            unsupported(name + "a free wavelength, or one following a free value, is not written to TOPAS");
        }
    }
    if (!(value(instrument.setup_wavelength) > 0.)) unsupported(name + "the wavelength must be positive");
}

std::string phase_job(const BraggPdExperiment& experiment, const Structure& structure, const LinkedStructure& link,
                      const Polarisation& lp, const std::string& prefix, const std::string& widths_g,
                      const std::string& widths_l, Values& values) {
    const auto name = experiment.name.value() + ": " + structure.name.value() + ": ";
    if (link.has_extinction()) unsupported(name + "extinction is not written to TOPAS");
    program_export::refuse_own_profile(experiment, link, "TOPAS",
                                       "the TOPAS job has one instrument profile per pattern");
    const std::string phase = identifier(structure.name.value());
    std::string out = "  str\n";
    out += "    phase_name " + in_quotes(structure.name.value()) + "\n";
    out += "    space_group " + in_quotes(space_group(structure)) + "\n";
    out += "    scale " + values.add(link.scale, lp.scale, prefix + "_" + phase + "_scale", Form::Keyword) + "\n";
    const auto& cell = structure.cell;
    const std::array<std::pair<const char*, const Parameter*>, 6> lengths{{{"a", &cell.length_a},
                                                                           {"b", &cell.length_b},
                                                                           {"c", &cell.length_c},
                                                                           {"al", &cell.angle_alpha},
                                                                           {"be", &cell.angle_beta},
                                                                           {"ga", &cell.angle_gamma}}};
    out += "   ";
    for (const auto& [key, parameter] : lengths) {
        out += std::string(" ") + key + " " + values.add(*parameter, 1., phase + "_" + key, Form::Keyword);
    }
    out += "\n";

    Widths widths{widths_g, widths_l};
    if (const auto* row = broadening_for(experiment, structure)) {
        for (const auto& [model, kind] : {std::pair{row->size_model.value(), "size"},
                                          std::pair{row->strain_model.value(), "strain"}}) {
            if (model != "none" && model != "isotropic") {
                unsupported(detail::joined({name, "anisotropic ", kind, " broadening (", model,
                    ") is not written to TOPAS"}));
            }
        }
        // Gaussian size over cos²θ and strain with tan²θ; Lorentzian size over cos θ and strain with tan θ.
        const std::array<std::tuple<const Parameter*, const char*, std::string*, const char*>, 4> terms{
            {{&row->broad_gauss_size, "gauss_size", &widths.gauss, "/Cos(Th)^2"},
             {&row->broad_gauss_strain, "gauss_strain", &widths.gauss, "*Tan(Th)^2"},
             {&row->broad_lorentz_size, "lor_size", &widths.lorentz, "/Cos(Th)"},
             {&row->broad_lorentz_strain, "lor_strain", &widths.lorentz, "*Tan(Th)"}}};
        for (const auto& [parameter, label, sum, angle] : terms) {
            if (!values.engaged(*parameter)) continue;
            out += "    " + values.add(*parameter, 1., detail::joined({prefix, "_", phase, "_", label}), Form::Prm) + "\n";
            *sum += " + " + values.name(*parameter) + angle;
        }
    }
    out += peak_lines(widths);

    // TOPAS's own tolerance is not published here, so the count must not depend on it.
    program_export::require_counted_sites(structure, "TOPAS", {2e-6, 1e-3});
    for (const auto& site : structure.atom_sites) {
        const std::string label = site->id.value();
        const std::string stem = phase + "_" + identifier(label);
        std::string symbol = program_export::ion_name(site->type_symbol.value());
        out += "    site " + identifier(label);
        out += " x " + values.add(site->fract_x, 1., stem + "_x", Form::Keyword);
        out += " y " + values.add(site->fract_y, 1., stem + "_y", Form::Keyword);
        out += " z " + values.add(site->fract_z, 1., stem + "_z", Form::Keyword);
        out += " occ " + symbol + " " + values.add(site->occupancy, 1., stem + "_occ", Form::Keyword);
        const std::string kind = site->adp_type.value();
        const double b = 8 * std::numbers::pi * std::numbers::pi;
        if (kind == "Uiso" || kind == "Biso") {
            out += " beq " + values.add(site->adp_iso, kind == "Uiso" ? b : 1., stem + "_beq", Form::Keyword);
        } else if (kind == "Uani" || kind == "Bani") {
            const AtomSiteAniso* tensor = nullptr;
            for (const auto& row : structure.atom_site_aniso) {
                if (row->id.value() == label) tensor = row.get();
            }
            if (tensor == nullptr) unsupported(name + label + ": the anisotropic displacements are missing");
            const std::array<std::pair<const char*, const Parameter*>, 6> uij{{{"u11", &tensor->adp_11},
                                                                               {"u22", &tensor->adp_22},
                                                                               {"u33", &tensor->adp_33},
                                                                               {"u12", &tensor->adp_12},
                                                                               {"u13", &tensor->adp_13},
                                                                               {"u23", &tensor->adp_23}}};
            for (const auto& [key, parameter] : uij) {
                out += std::string(" ") + key + " " +
                       values.add(*parameter, kind == "Uani" ? 1. : 1. / b, stem + "_" + key, Form::Keyword);
            }
        } else {
            unsupported(detail::joined({name, label, ": displacement type ", kind, " is not written to TOPAS"}));
        }
        out += "\n";
    }
    return out;
}

struct Job {
    std::string inp;
    std::vector<std::pair<std::string, std::string>> data;  // file name, text
};

void check_structure(const Project& project, const Structure& structure) {
    const auto name = structure.name.value() + ": ";
    const bool neutrons = std::any_of(
        project.experiments.begin(), project.experiments.end(), [&](const auto& experiment) {
            return experiment->experiment_type.effective_radiation_probe() != RadiationProbeEnum::XRAY &&
                   program_export::link_for(*experiment, structure);
        });
    if (!structure.atom_site_moment.empty()) unsupported(name + "magnetic scattering is not written to TOPAS");
    if (extracts_intensities(structure)) {
        unsupported(name + "a " + calc_method_token(structure) +
                    " phase extracts its intensities, which is not written to TOPAS");
    }
    // TOPAS calculates with its own scattering tables; a length the project sets itself has no place there.
    if (neutrons && !structure.scattering_lengths_fm.empty()) {
        unsupported(name + "TOPAS uses its own neutron scattering lengths; remove the structure's own lengths to "
                           "export it");
    }
}

// The .xye file of one pattern: position, intensity and s.u. of every point.
std::string pattern_points(const BraggPdExperiment& experiment) {
    const auto name = experiment.name.value() + ": ";
    if (!experiment.data) unsupported(name + "it has no measured pattern");
    const auto& data = *experiment.data;
    const auto& x = data.axis();
    const auto& y = data.intensity_meas.get();
    const auto sigma = program_export::written_sigma(x, experiment);
    if (x.size() < 2 || y.size() != x.size() || sigma.size() != x.size()) {
        unsupported(name + "the pattern needs points with intensities and their s.u.s");
    }
    std::string points;
    for (std::size_t i = 0; i < x.size(); ++i) {
        if (!std::isfinite(x[i]) || (i > 0 && x[i] <= x[i - 1]) || !std::isfinite(y[i]) ||
            !std::isfinite(sigma[i]) || sigma[i] <= 0.) {
            unsupported(name + "the points must increase and every s.u. be positive");
        }
        points += number(x[i]) + " " + number(y[i]) + " " + number(sigma[i]) + "\n";
    }
    return points;
}

std::string background_lines(const BraggPdExperiment& experiment, const program_export::FittedRange& range,
                             const std::string& prefix, Values& values) {
    std::string body;
    if (experiment.background_type == "line-segment") {
        body += line_segments(experiment, values, prefix);
    } else {
        const auto series =
            program_export::chebyshev_background(experiment, range.low, range.high, values, "TOPAS");
        body += std::string("  bkg") + (series.free ? " @" : "");
        for (const double c : series.coefficients) body += " " + number(c);
        body += "\n";
        if (series.free) {
            for (const auto& term : experiment.background_terms) values.cover(term->coef);
        }
    }
    return body;
}

// The wavelengths, the polarisation, the zero shift and the sample displacement of one pattern.
std::string instrument_lines(const BraggPdExperiment& experiment, bool xray, const Polarisation& lp,
                             const std::string& prefix, Values& values) {
    const auto name = experiment.name.value() + ": ";
    const auto& instrument = experiment.instrument;
    std::string body;
    body += "  lam ymin_on_ymax 1e-06\n";
    body += "    la 1.0 lo " + number(value(instrument.setup_wavelength)) + " lh 1e-06\n";
    const double second = value(instrument.setup_wavelength_2);
    const double ratio = value(instrument.setup_wavelength_2_to_1_ratio);
    if (second != 0. && ratio != 0.) {
        if (!xray) unsupported(name + "a neutron pattern has one wavelength");
        body += "    la " + number(ratio) + " lo " + number(second) + " lh 1e-06\n";
    }
    if (!xray) body += "  neutron_data\n";
    body += "  LP_Factor(" + number(lp.c) + ")\n";
    if (const auto& zero = instrument.calib_twotheta_offset) {
        body += "  Zero_Error(" + values.add(*zero, 1., prefix + "_zero", Form::Macro) + ")\n";
    }
    if (const auto& displacement = instrument.calib_sample_displacement;
        values.engaged(displacement)) {
        // edi's shift is in degrees of cos θ; TOPAS's displacement in mm at Rs: c = −deg π Rs/360.
        body += "  Specimen_Displacement(" +
                values.add(*displacement, -std::numbers::pi * kRadius / 360., prefix + "_displacement",
                           Form::Macro) +
                ")\n";
    }
    return body;
}

// The FCJ asymmetry, where the pattern has it, and the declared TCH widths U, V, W, X and Y.
std::string profile_lines(const BraggPdExperiment& experiment, const std::string& prefix, Values& values) {
    const auto name = experiment.name.value() + ": ";
    const auto& peak = experiment.peak;
    std::string body;
    if (peak.type.value_or("") == "cwl_tch_pseudo_voigt_fcj") {
        // Finger, Cox and Jephcoat's S/L and D/L as TOPAS's full lengths at Rs: 2 Rs × each.
        for (const auto& [field, label] : {std::pair{&peak.asym_fcj_1, "_sample_length"},
                                           std::pair{&peak.asym_fcj_2, "_detector_length"}}) {
            if (!*field) unsupported(name + "the FCJ asymmetry has no S/L or D/L");
            body += "  " + values.add(**field, 2 * kRadius, prefix + label, Form::Prm) + "\n";
        }
        body += "  Finger_et_al(=" + values.name(*peak.asym_fcj_1) + ";, =" + values.name(*peak.asym_fcj_2) +
                ";)\n";
    }
    for (const auto& [field, label] :
         {std::pair{&peak.broad_gauss_u, "u"}, std::pair{&peak.broad_gauss_v, "v"},
          std::pair{&peak.broad_gauss_w, "w"}, std::pair{&peak.broad_lorentz_x, "x"},
          std::pair{&peak.broad_lorentz_y, "y"}}) {
        if (!*field) unsupported(name + "the TCH widths are missing " + label);
        body += "  " + values.add(**field, 1., prefix + "_" + label, Form::Prm) + "\n";
    }
    return body;
}

// One xdd block: the pattern's range, background, instrument and peak, then its phases.
std::string pattern_job(const Project& project, const BraggPdExperiment& experiment, const std::string& file,
                        const std::string& prefix, Values& values) {
    const auto name = experiment.name.value() + ": ";
    const auto& x = experiment.data->axis();
    std::string body;
    const bool xray = experiment.experiment_type.effective_radiation_probe() == RadiationProbeEnum::XRAY;
    const auto range = program_export::fitted_range(x, experiment, "TOPAS");
    const auto lp = polarisation(experiment, xray, values);
    const auto& peak = experiment.peak;

    body += "\nxdd " + in_quotes(file) + " xye_format\n";
    const double weight = experiment.dataset_weight;
    body += "  weighting = " + (weight == 1. ? std::string("1") : number(weight)) + " / SigmaYobs^2;\n";
    body += "  start_X " + number(range.low) + "\n";
    body += "  finish_X " + number(range.high) + "\n";
    for (const auto& [a, b] : range.excluded) body += "  exclude " + number(a) + " " + number(b) + "\n";
    body += "  Rp " + number(kRadius) + " Rs " + number(kRadius) + "\n";

    body += background_lines(experiment, range, prefix, values);

    body += instrument_lines(experiment, xray, lp, prefix, values);
    body += profile_lines(experiment, prefix, values);
    const std::string g = values.name(*peak.broad_gauss_u) + "*Tan(Th)^2 + " + values.name(*peak.broad_gauss_v) +
                          "*Tan(Th) + " + values.name(*peak.broad_gauss_w);
    const std::string l =
        values.name(*peak.broad_lorentz_x) + "*Tan(Th) + " + values.name(*peak.broad_lorentz_y) + "/Cos(Th)";
    body += "  convolution_step " + std::to_string(convolution_step(experiment, x, range)) + "\n";

    bool linked = false;
    for (const auto& structure : project.structures) {
        const auto* link = program_export::link_for(experiment, *structure);
        if (link == nullptr) continue;
        linked = true;
        body += phase_job(experiment, *structure, *link, lp, prefix, g, l, values);
    }
    if (!linked) unsupported(name + "no enabled phase");
    return body;
}

void write_notes(bool segments, program_export::Notes& notes) {
    notes.converted.push_back("Each pattern's points are in its .xye file. TOPAS fits from start_X to finish_X and "
                              "leaves out each excluded run.");
    notes.converted.push_back("The peak is TOPAS's pv with the TCH widths written as pv_fwhm and pv_lor equations; "
                              "the instrument's U, V, W, X, Y and each phase's size and strain keep their own names.");
    notes.converted.push_back(segments ? "Each line-segment height is a fit_obj with its own flag, held beyond the "
                                         "first and last anchors as in EasyDiffraction."
                                       : "The background is TOPAS's bkg Chebyshev series from start_X to finish_X, "
                                         "the same curve in TOPAS's basis.");
    notes.converted.push_back("The scale is TOPAS's: EasyDiffraction's times (1 - K)/2, with LP_Factor holding the "
                              "polarisation. Displacements are written as beq, B = 8π²U.");
    notes.converted.push_back("A value that follows another, through symmetry or the project's constraints, is an "
                              "equation of the other's name.");
    notes.differences.push_back("TOPAS calculates each peak on a grid finer than the data's, set by convolution_step "
                                "to 16 points per narrowest instrument width.");
    notes.differences.push_back("EasyDiffraction's wavelengths have no width; each lam line is written with lh 1e-06.");
    notes.differences.push_back("TOPAS uses its own scattering factors and lengths.");
    notes.unchecked.push_back("Neither TOPAS nor another program calculated an exported job when the exporter was "
                              "checked. Its statements and equations were, and the peak and scale laws behind them "
                              "against rietx's engine and its published TOPAS-64 v6 runs.");
}

Job build(Project& project, program_export::Notes& notes) {
    if (project.experiments.empty() || project.structures.empty() || project.sequential_fit.declared()) {
        unsupported("expected a project with measured powder patterns and at least one structure");
    }
    Values values(project);
    bool segments = false;
    for (const auto& experiment : project.experiments) {
        check_experiment(*experiment, values);
        if (experiment->background_type == "line-segment") segments = true;
    }
    for (const auto& structure : project.structures) {
        if (!program_export::active(project, *structure)) continue;
        check_structure(project, *structure);
    }

    Job job;
    std::string body;
    std::set<std::string> files;
    for (const auto& experiment : project.experiments) {
        std::string points = pattern_points(*experiment);
        const std::string prefix = identifier(experiment->name.value());
        std::string file = prefix + ".xye";
        for (int n = 2; files.contains(file); ++n) file = prefix + "_" + std::to_string(n) + ".xye";
        files.insert(file);
        job.data.emplace_back(file, std::move(points));

        body += pattern_job(project, *experiment, file, prefix, values);
    }
    values.require_placed(project);

    job.inp = "' A TOPAS job written by EasyDiffraction; export_notes.txt says what was converted.\n"
              "r_wp 0 r_exp 0 r_p 0 gof 0\niters 100000\nchi2_convergence_criteria 1e-07\ndo_errors\n" +
              values.text(body);

    write_notes(segments, notes);
    return job;
}

}  // namespace

std::string export_topas_project(const Project& stored, const std::string& directory, bool fixed) {
    const Project source = program_export::up_to_date(stored, "TOPAS");
    Project project = fixed ? program_export::all_fixed(source) : source;
    program_export::Notes notes;
    program_export::beta_tensors_to_u(project, "TOPAS", true, notes);
    const auto job = build(project, notes);
    return program_export::publish(source, "topas", directory, "project.inp", [&](const fs::path& folder) {
        program_export::text_file(folder / "project.inp") << job.inp;
        for (const auto& [file, text] : job.data) program_export::text_file(folder / file) << text;
        notes.write(folder, "TOPAS", project);
        program_export::write_fit_results(source, folder, "project.inp", "TOPAS");
    });
}

}  // namespace edi
