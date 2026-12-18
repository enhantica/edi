// SPDX-License-Identifier: BSD-3-Clause
#include "gsas_export.hpp"

#include "edi/io.hpp"
#include "gpx_writer.hpp"
#include "program_export.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace edi {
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

// What GSAS-II works out from a phase's symmetry and elements and then reads back as stored, so the file has to
// hold GSAS-II's own values: the space group record, each site's symmetry and multiplicity, the number of strain
// terms, and the element records of the phase's General entry.
struct PhaseTables {
    Object space_group;
    std::vector<std::pair<std::string, int>> sites;  // in atom_sites order
    std::size_t mustrain_terms = 0;
    std::size_t hstrain_terms = 0;
    std::vector<std::pair<std::string, Object>> general;
};

PhaseTables gsas_tables(const Structure& structure, bool neutrons) {
    (void)neutrons;
    unsupported(structure.name.value() + ": GSAS-II's symmetry and element tables are not in this build");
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
    const double a = x[range.first];
    const double b = x[range.last];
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
    if (instrument.calib_d_to_tof_law != "quadratic" && !instrument.calib_d_to_tof_law.empty()) {
        unsupported(name + "GSAS-II has no " + instrument.calib_d_to_tof_law + " calibration");
    }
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
List atom_row(const Structure& structure, const AtomSite& site, const std::pair<std::string, int>& symmetry,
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

    const bool x = site.fract_x.free.get(), y = site.fract_y.free.get(), z = site.fract_z.free.get();
    std::string flags;
    if (site.occupancy.free.get()) flags += 'F';
    if (x || y || z) flags += 'X';
    bool u = !anisotropic && site.adp_iso.free.get();
    std::vector<double> uij(6, 0.);
    if (anisotropic) {
        auto& t = const_cast<AtomSiteAniso&>(*tensor);
        const auto components = t.parameters();
        std::size_t freed = 0;
        for (std::size_t i = 0; i < 6; ++i) {
            uij[i] = components[i]->value.get() * to_u;
            if (components[i]->free.get()) ++freed;
        }
        u = freed != 0;
    }
    if (u) flags += 'U';
    List row{{site.id.value(), ion_name(site.type_symbol.value()), flags, site.fract_x.value.get(),
              site.fract_y.value.get(), site.fract_z.value.get(), site.occupancy.value.get(), symmetry.first,
              symmetry.second, anisotropic ? "A" : "I", anisotropic ? 0. : site.adp_iso.value.get() * to_u}};
    for (const double v : uij) row.items.emplace_back(v);
    row.items.emplace_back(id);
    return row;
}

Dict phase_record(const Structure& structure, const PhaseTables& tables, Dict histograms, std::int64_t id,
                  Ids& ids) {
    const auto& cell = structure.cell;
    List atoms;
    for (std::size_t i = 0; i < structure.atom_sites.size(); ++i) {
        atoms.items.emplace_back(atom_row(structure, *structure.atom_sites[i], tables.sites.at(i), ids.take()));
    }
    Dict general{{{"Name", structure.name.value()},
                  {"Type", "nuclear"},
                  {"Modulated", false},
                  {"AtomPtrs", List{{3, 1, 7, 9}}},
                  {"SGData", tables.space_group},
                  {"Cell", List{{cell_free(cell), cell.length_a.value.get(), cell.length_b.value.get(),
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
    for (const auto& [key, item] : tables.general) general.items.emplace_back(key, item);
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
    bool neutrons = false;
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
        neutrons = neutrons || !pattern.xray;
        if (experiment->absorption.type.value_or("none") != "none") {
            unsupported(name + "absorption is not written to GSAS-II");
        }
        if (!experiment->preferred_orientation.empty()) {
            unsupported(name + "preferred orientation is not written to GSAS-II yet");
        }
        patterns.push_back(pattern);
    }

    std::vector<PhaseTables> tables;
    for (const auto& structure : project.structures) tables.push_back(gsas_tables(*structure, neutrons));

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
