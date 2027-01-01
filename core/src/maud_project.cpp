// SPDX-License-Identifier: BSD-3-Clause
// A MAUD analysis (`.par`) as an edi project (ADR-0142). MAUD nests its objects between `#subordinateObject_`
// markers; the walk that reads its instruments (ADR-0129) gives every object here, so the instrument stays with that
// reader and this file reads the phases, the data sets and their data. Free values are written `v(e)`
// (MAUD Parameter.writeParameter); `#ref<n>` and `#equalTo c + r * #ref<n>` tie one value to another.
#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <numbers>
#include <optional>
#include <regex>
#include <set>
#include <string>
#include <vector>

#include "edi/instrument_file.hpp"
#include "edi/io.hpp"
#include "edi/project_import.hpp"
#include "edi/symmetry.hpp"
#include "fullprof_project_io.hpp"
#include "import_symmetry.hpp"
#include "instrument_text.hpp"
#include "maud_laws.hpp"
#include "maud_objects.hpp"
#include "joined_text.hpp"

namespace edi {
namespace {
using namespace instrument_text;
using detail::MaudItem;
using detail::MaudNode;

struct Maud {
    Source& file;
    // cppcheck-suppress uninitMemberVarNoCtor ; a reference, bound where the struct is made
    const std::vector<MaudNode>& objects;

    const MaudItem* item(std::size_t node, const std::string& tag) const {
        const auto found = objects[node].items.find(tag);
        return found == objects[node].items.end() || found->second.empty() ? nullptr : &found->second.front();
    }
    const MaudItem& at(std::size_t node, const std::string& tag) const {
        const MaudItem* found = item(node, tag);
        if (found == nullptr) file.fail("the object '" + objects[node].name + "' has no " + tag, objects[node].first);
        return *found;
    }
    const std::vector<MaudItem>* loop(std::size_t node, const std::string& tag) const {
        const auto found = objects[node].items.find(tag);
        return found == objects[node].items.end() ? nullptr : &found->second;
    }
    std::string text(std::size_t node, const std::string& tag, const std::string& otherwise = {}) const {
        const MaudItem* found = item(node, tag);
        return found ? lower(found->value.text) : otherwise;
    }
    // The objects directly inside `node`, or every top object when `node` is empty.
    std::vector<std::size_t> children(std::optional<std::size_t> node) const {
        std::vector<std::size_t> out;
        for (std::size_t k = 0; k < objects.size(); ++k) {
            if (objects[k].parent == node) out.push_back(k);
        }
        return out;
    }
    // The objects inside `node` at any depth that hold `tag`.
    std::vector<std::size_t> holding(std::size_t node, const std::string& tag) const {
        std::vector<std::size_t> out;
        for (std::size_t k = node + 1; k < objects.size(); ++k) {
            for (auto up = objects[k].parent; up; up = objects[*up].parent) {
                if (*up != node) continue;
                if (item(k, tag)) out.push_back(k);
                break;
            }
        }
        return out;
    }
    // MAUD writes a free value with its error in brackets, `0.24(2)` or `72.3(0.1)`.
    double number(const MaudItem& value) const {
        const std::string& text = value.value.text;
        const auto parsed = parse_number(text.substr(0, text.find('(')), Grammar::cif);
        if (value.value.quoted || !parsed) file.fail("'" + text + "' is not a number", value.line);
        return *parsed;
    }
    static bool free(const MaudItem& value) { return value.value.text.find('(') != std::string::npos; }
    // The comment after a value on its line: MAUD keeps `#ref` and `#equalTo` there.
    std::string comment(const MaudItem& value) const {
        const std::string& line = file.lines[value.line];
        // An item's value follows its tag; a loop row starts with its value.
        const auto start = line.find_first_not_of(" \t");
        const auto after = start != std::string::npos && line[start] == '_' ? line.find_first_of(" \t", start) : start;
        const auto from = after == std::string::npos ? std::string::npos : line.find(value.value.text, after);
        const auto hash = line.find('#', from == std::string::npos ? 0 : from + value.value.text.size());
        return hash == std::string::npos ? std::string() : line.substr(hash);
    }
};

// MAUD's settings that edi has no form for: each object names its model, and only the plain ones are read.
void refuse_model(const Maud& maud, std::size_t phase, const std::string& tag, const std::set<std::string>& plain,
                  const std::string& what) {
    for (const std::size_t k : maud.holding(phase, tag)) {
        const std::string model = maud.text(k, tag);
        if (!plain.contains(model)) maud.file.fail(detail::joined({what, " '", model, "' is not read"}), maud.at(k, tag).line);
    }
}

SpaceGroupSettingName space_group(const Maud& maud, std::size_t phase) {
    const MaudItem& item = maud.at(phase, "_symmetry_space_group_name_h-m");
    const auto setting = detail::space_group_with_setting(item.value.text);
    if (!setting) maud.file.fail("the space group '" + item.value.text + "' is not read", item.line);
    return *setting;
}

// A value of the project and where it came from, for `#ref` and `#equalTo` once the project holds it.
struct Tracked {
    const MaudItem* item = nullptr;
    std::string structure, atom, field;  // a structure's cell or atom value, or an experiment's phase scale
    std::string experiment;
    // The project holds factor × the MAUD value. A phase scale's factor holds the incident intensity, the phase
    // quantity and the cell volume; `factor_fixed` says the first two are fixed, the cell is checked once ties resolve.
    double factor = 1.;
    bool factor_fixed = true;
    bool free = false;  // the project's value is refined (for a scale, the phase scale or its quantity)
};

Structure structure_model(const Maud& maud, std::size_t phase, std::vector<Tracked>& tracked) {
    Structure structure;
    const std::string name = maud.at(phase, "_pd_phase_name").value.text;
    structure.name = detail::imported_name(name, "phase_");
    assign_space_group_setting(structure.space_group, space_group(maud, phase), true);
    const auto cell = structure.cell.parameters();
    const char* cell_tags[] = {"_cell_length_a", "_cell_length_b", "_cell_length_c",
                               "_cell_angle_alpha", "_cell_angle_beta", "_cell_angle_gamma"};
    for (std::size_t i = 0; i < 6; ++i) {
        const MaudItem& value = maud.at(phase, cell_tags[i]);
        take_value(*cell[i], maud.number(value));
        cell[i]->free = Maud::free(value);
        tracked.push_back({&value, structure.name.value(), {}, cell_tags[i], {}});
    }
    refuse_model(maud, phase, "_pd_proc_ls_pref_orient_corr", {"none tex"}, "the texture");
    refuse_model(maud, phase, "_riet_antiphase_boundary", {"none abm"}, "the antiphase boundary model");
    refuse_model(maud, phase, "_riet_planar_defect", {"none pd"}, "the planar defect model");
    refuse_model(maud, phase, "_riet_magnetic_structure_model", {"no magnetic"}, "the magnetic model");
    refuse_model(maud, phase, "_riet_par_strain_model", {"no strain"}, "the residual stress model");
    refuse_model(maud, phase, "_riet_micro_absorption_model", {"no microabsorption"}, "the microabsorption model");
    refuse_model(maud, phase, "_riet_structure_model", {"atomic structure"}, "the structure model");
    refuse_model(maud, phase, "_riet_structure_force_field", {"no force field"}, "the force field");

    for (const std::size_t atom : maud.holding(phase, "_atom_site_label")) {
        AtomSite site;
        site.id = detail::imported_name(maud.at(atom, "_atom_site_label").value.text, "atom_");
        const auto scatterers = maud.holding(atom, "_atom_type_symbol");
        // A site may name its one scatterer itself, which MAUD turns into the scatterer as it reads (AtomSite).
        const MaudItem* own = maud.item(atom, "_atom_site_type_symbol");
        const bool named = own && !lower(own->value.text).starts_with("dum");
        if (scatterers.size() + (named ? 1 : 0) != 1) {
            maud.file.fail("atom " + site.id.value() + " holds " + std::to_string(scatterers.size() + (named ? 1 : 0)) +
                               " scatterers; one is read", maud.objects[atom].first);
        }
        std::string type = named ? own->value.text : maud.at(scatterers.front(), "_atom_type_symbol").value.text;
        site.type_symbol = type;
        const MaudItem* share = named ? nullptr : maud.item(scatterers.front(), "_atom_site_occupancy");
        const double fraction = share ? maud.number(*share) : 1.;
        if (share && Maud::free(*share)) maud.file.fail("a refined scatterer share is not read", share->line);
        const auto set = [&](Parameter& parameter, const char* tag, const char* field, double factor) {
            const MaudItem& value = maud.at(atom, tag);
            parameter.value = maud.number(value) * factor;
            if (factor == 1.) take_value(parameter, maud.number(value));
            parameter.free = Maud::free(value);
            tracked.push_back({&value, structure.name.value(), site.id.value(), field, {}, factor, true});
        };
        set(site.fract_x, "_atom_site_fract_x", "x", 1.);
        set(site.fract_y, "_atom_site_fract_y", "y", 1.);
        set(site.fract_z, "_atom_site_fract_z", "z", 1.);
        set(site.occupancy, "_atom_site_occupancy", "occupancy", fraction);
        site.adp_type = "Biso";
        set(site.adp_iso, "_atom_site_b_iso_or_equiv", "adp", 1.);
        for (const char* tag : {"_atom_site_aniso_b_11", "_atom_site_aniso_b_22", "_atom_site_aniso_b_33",
                                "_atom_site_aniso_b_12", "_atom_site_aniso_b_13", "_atom_site_aniso_b_23"}) {
            const MaudItem* value = maud.item(atom, tag);
            if (value && (maud.number(*value) != 0. || Maud::free(*value))) {
                maud.file.fail("anisotropic displacements of atom " + site.id.value() + " are not read", value->line);
            }
        }
        site.wyckoff_letter = detail::inferred_wyckoff_letter(structure, site);
        structure.atom_sites.push_back(site);
    }
    if (structure.atom_sites.empty()) maud.file.fail("the phase " + name + " has no atoms", maud.objects[phase].first);
    detail::assign_letters(structure);
    for (const auto& tie : structure_ties(structure)) {
        if (tie.kind != TieKind::Independent) const_cast<Parameter*>(tie.parameter)->free = false;
    }
    return structure;
}

// The Delft model (MAUD SizeStrainDelf): a Lorentzian integral breadth d²/D for the size D in Å and a Gaussian one
// 2 √(π/2) ε d for the r.m.s. microstrain ε. The size's full width is the one MAUD calculates (maud_laws.hpp); the
// strain's is edi's microstrain √(8 ln 2) ε (crysta's isotropic terms are full widths).
void phase_broadening(const Maud& maud, std::size_t phase, const Structure& structure, BraggPdExperiment& experiment) {
    const auto models = maud.holding(phase, "_riet_size_strain_model");
    const std::string model = models.empty() ? "none" : maud.text(models.front(), "_riet_size_strain_model");
    if (model == "none") return;
    if (model != "delft") maud.file.fail("the size-strain model '" + model + "' is not read", maud.at(models.front(), "_riet_size_strain_model").line);
    const auto symmetric = maud.holding(phase, "_riet_sizestrain_sym_model");
    if (symmetric.size() != 1 || maud.text(symmetric.front(), "_riet_sizestrain_sym_model") != "isotropic") {
        maud.file.fail("only the isotropic Delft size and strain are read", maud.objects[phase].first);
    }
    const std::size_t node = symmetric.front();
    const MaudItem& size = maud.at(node, "_riet_par_cryst_size");
    const MaudItem& strain = maud.at(node, "_riet_par_rs_microstrain");
    auto row = std::make_shared<SampleBroadening>();
    row->structure_id = structure.name.value();
    const double wavelength = experiment.instrument.setup_wavelength ? experiment.instrument.setup_wavelength->value.get() : 0.;
    const double d = maud.number(size);
    if (d > 0.) {
        row->size_model = "isotropic";
        row->broad_gauss_size.value = 0.;
        row->broad_lorentz_size.value = maud::width_from_size(wavelength, d);
        row->broad_lorentz_size.free = Maud::free(size);
    } else if (Maud::free(size)) {
        maud.file.fail("a refined crystallite size of 0 is not read", size.line);
    }
    const double epsilon = std::abs(maud.number(strain));
    if (epsilon > 0. || Maud::free(strain)) {
        const auto terms = detail::isotropic_strain_terms(std::sqrt(8 * std::numbers::ln2) * epsilon * 1e6, 0., false, 0.);
        row->strain_model = "isotropic";
        row->broad_gauss_strain.value = terms[0];
        row->broad_gauss_strain.free = Maud::free(strain);
        row->broad_lorentz_strain.value = terms[1];
    }
    if (d > 0. || epsilon > 0. || Maud::free(strain)) experiment.sample_broadening.push_back(row);
}

// What MAUD adds to the data set's polynomial (DataFileSet and DiffrDataFile computeBackground): terms in the sample's
// tilt angles, peaks, the data file's own polynomial, and a data file that holds a measured background.
void refuse_other_backgrounds(const Maud& maud, std::size_t dataset, std::size_t datafile) {
    const auto refuse = [&](std::size_t node, const std::string& tag, const std::string& what) {
        const auto* terms = maud.loop(node, tag);
        if (terms == nullptr) return;
        for (const auto& term : *terms) {
            if (term.value.text != "?" && (maud.number(term) != 0. || Maud::free(term))) maud.file.fail(what + " not read", term.line);
        }
    };
    refuse(dataset, "_riet_par_background_chi", "MAUD's background terms in the angle chi are");
    refuse(dataset, "_riet_par_background_eta", "MAUD's background terms in the angle eta are");
    refuse(dataset, "_riet_par_background_theta", "MAUD's background terms in the detector's tilt are");
    refuse(datafile, "_riet_par_background_pol", "the data file's own background polynomial is");
    // Each peak is an object of its own, in the data set or in a data file (BkgPeak, Oscillator).
    auto peaks = maud.holding(dataset, "_riet_par_background_peak_height");
    peaks.push_back(dataset);
    for (const std::size_t peak : peaks) {
        refuse(peak, "_riet_par_background_peak_height", "MAUD's background peaks are");
    }
}

// The layer's factor on every line in Bragg-Brentano geometry is 1 − exp(−2 t m/sin θ), with t the thickness over
// 1e7 Å and m the sample's mass absorption in cm²/g (MAUD Sample getLayerAbsorption_new). m is the photoabsorption
// 2 r_e λ f'' and 0.1 cm²/g for the scattered part, which is more for every element below 100 keV, so the factor found
// is never nearer to 1 than MAUD's. An atom type without f'' has the second part only.
void warn_thin_layer(const Maud& maud, std::optional<std::size_t> layer, const std::vector<const Structure*>& phases,
                     const std::vector<double>& quantities, double wavelength, double last, const std::string& id,
                     const WarningSink& warn) {
    // MAUD makes a layer of its default thickness when the file has none.
    const MaudItem* given = layer ? maud.item(*layer, "_riet_par_spec_layer_thickness") : nullptr;
    const bool stated = given && given->value.text != "?";
    const double thickness = stated ? maud.number(*given) : 1e7;  // MAUD's default (Layer)
    constexpr double scattered = 0.1;
    double absorption = 0., mass = 0.;
    bool known = true;
    for (std::size_t k = 0; k < phases.size(); ++k) {
        const double share = quantities[k] / detail::cell_volume(*phases[k]);
        for (const auto& site : phases[k]->atom_sites) {
            const std::string& type = site->type_symbol.value();
            const auto held = detail::fullprof_xray_scattering(type, wavelength);
            const auto atom = detail::import_atomic_mass(type);
            known = known && held && atom;
            const double grams = share * detail::fullprof_site_geometry(*phases[k], *site).site_multiplicity *
                                 site->occupancy.value.get() * atom.value_or(12.);
            // 2 r_e N_A · 1e-8 cm/Å = 3394 cm² Å⁻¹ mol⁻¹
            const double own = held && atom ? 3394. * wavelength * held->imaginary / *atom : 0.;
            absorption += grams * (own + scattered);
            mass += grams;
        }
    }
    const double m = mass > 0. ? absorption / mass : scattered;
    const double lost = std::exp(-2. * thickness / 1e7 * m / std::sin(0.5 * last * std::numbers::pi / 180.));
    if (lost <= 0.001) return;
    const MaudItem* name = layer ? maud.item(*layer, "_riet_spec_layer_id") : nullptr;
    const std::string label = name ? " " + name->value.text : layer ? " " + maud.objects[*layer].name : "";
    const std::string amount =
        known ? std::format(", by at most about {:.{}f} % at the highest angle", 100. * lost, lost < 0.1 ? 1 : 0) : "";
    warn(std::format("The sample layer{} is {} angstroms thick{}. MAUD lowers the intensities of the data set {} by the layer's "
                     "absorption{}; EasyDiffraction does not.",
                     label,
                     stated ? given->value.text.substr(0, given->value.text.find('(')) : "1.0E7",
                     stated ? "" : ", MAUD's default", id, amount));
}

// MAUD's polynomial background Σ aₖ (2θ − zero)ᵏ (DataFileSet computeBackground, on the angle its offset has
// corrected) as edi's Σ cᵢ (2θ/o − 1)ⁱ about the middle of the data: cᵢ = Σₖ aₖ C(k, i) (o − zero)ᵏ⁻ⁱ oⁱ.
// Refining all its terms spans the same curves; refining some of them does not.
void background(const Maud& maud, std::size_t dataset, BraggPdExperiment& experiment, double origin,
                const std::string& id, const WarningSink& warn) {
    const std::string function = maud.text(dataset, "_pd_proc_ls_background_function", "polinomial");
    if (function != "polinomial") maud.file.fail("the background function '" + function + "' is not read", maud.at(dataset, "_pd_proc_ls_background_function").line);
    if (maud.text(dataset, "_riet_chebyshev_polynomial_background", "false") == "true") {
        maud.file.fail("MAUD's Chebyshev background on the raw 2θ is not read", maud.at(dataset, "_riet_chebyshev_polynomial_background").line);
    }
    if (maud.text(dataset, "_riet_par_background_interpolated", "false") == "true") {
        maud.file.fail("an interpolated background is not read", maud.at(dataset, "_riet_par_background_interpolated").line);
    }
    const auto* terms = maud.loop(dataset, "_riet_par_background_pol");
    experiment.background_type = "polynomial";
    experiment.background_origin = origin;
    if (terms == nullptr) return;
    const auto& offset = experiment.instrument.calib_twotheta_offset;
    const double zero = offset ? offset->value.get() : 0.;
    const std::size_t count = terms->size();
    std::size_t free = 0;
    for (const auto& term : *terms) if (Maud::free(term)) ++free;
    if (free != 0 && free != count) maud.file.fail("some, not all, background terms are refined", terms->front().line);
    const bool sloped = std::any_of(terms->begin() + 1, terms->end(), [&](const auto& term) { return maud.number(term) != 0.; });
    // The instrument reader gives values without MAUD's flags, so the zero's flag is read here. The walk keeps the
    // coefficients of a calibration object as `name@object`; 'no ang' reads the Instrument's own.
    const auto calibrations = maud.holding(dataset, "_inst_angular_calibration");
    const std::string calibration = calibrations.empty() ? "instrument disalignment"
                                                         : maud.text(calibrations.front(), "_inst_angular_calibration");
    const std::string zero_tag = calibration == "no ang" ? "_riet_par_2-theta_offset"
                                 : calibration == "polynomial angular" ? "_inst_ang_calibration_coeff@" + calibration
                                                                       : "_riet_par_2-theta_offset@" + calibration;
    const auto zeros = maud.holding(dataset, zero_tag);
    const bool refined = !zeros.empty() && Maud::free(maud.at(zeros.front(), zero_tag));
    if (warn && free == 0 && sloped && refined) {
        warn("MAUD refines the zero of the data set " + id + " under a fixed background, which moves along 2θ with it; "
             "EasyDiffraction's background stays on the measured angle.");
    }
    std::vector<double> c(count, 0.);
    for (std::size_t k = 0; k < count; ++k) {
        double binomial = 1.;  // C(k, i)
        const double a = maud.number((*terms)[k]);
        for (std::size_t i = 0; i <= k; ++i) {
            c[i] += a * binomial * std::pow(origin - zero, static_cast<double>(k - i)) *
                    std::pow(origin, static_cast<double>(i));
            binomial = binomial * static_cast<double>(k - i) / static_cast<double>(i + 1);
        }
    }
    for (std::size_t i = 0; i < count; ++i) {
        PolynomialTerm term;
        term.id = std::to_string(i);
        term.order = static_cast<int>(i);
        term.coef.value = c[i];
        if (c[i] == maud.number((*terms)[i])) take_value(term.coef, c[i]);  // no shift of the zero changed it
        term.coef.free = free != 0;
        experiment.background_terms.push_back(term);
    }
}

// MAUD's sample displacements move a Bragg-Brentano line by cos θ and sin θ (Theta2ThetaMeasurement, DiffrDataFile),
// edi's by cos 2θ. MAUD keeps them on the data set, on its data file and on the sample, whose items stand in a data
// block of their own, outside every object.
void refuse_displacements(const Maud& maud, std::size_t dataset, std::size_t datafile) {
    static const std::string stem = "_riet_par_spec_displac_";
    const auto check = [&](const MaudItem& shift) {
        if (shift.value.text == "?") return;
        const std::string note = maud.comment(shift);
        if (maud.number(shift) != 0. || Maud::free(shift) || note.find("#equalTo") != std::string::npos ||
            note.find("#boundEquation") != std::string::npos) {
            maud.file.fail("a sample displacement is not read: MAUD's moves a line by cos θ and sin θ, "
                           "EasyDiffraction's by cos 2θ",
                           shift.line);
        }
    };
    for (const std::size_t node : {dataset, datafile}) {
        for (const auto& [tag, values] : maud.objects[node].items) {
            if (tag.starts_with(stem)) std::for_each(values.begin(), values.end(), check);
        }
    }
    for (std::size_t i = 0; i < maud.file.lines.size(); ++i) {
        const auto& tokens = maud.file.line_tokens[i];
        if (tokens.size() < 2 || tokens[0].quoted || !lower(tokens[0].text).starts_with(stem)) continue;
        const bool inside = std::any_of(maud.objects.begin(), maud.objects.end(),
                                        [&](const MaudNode& object) { return object.first < i && i < object.end; });
        if (!inside) check({tokens[1], i});
    }
}

// The points MAUD fitted, stored in the analysis under its weight tag: `_pd_meas_intensity_sigma` holds 1/σ
// (MAUD DiffrDataFile). A computed range narrower than the data excludes the rest.
// Returns the first and last angle.
std::pair<double, double> measured_data(const Maud& maud, std::size_t datafile, BraggPdExperiment& experiment) {
    const std::string name = maud.at(datafile, "_riet_meas_datafile_name").value.text;
    for (const char* tag : {"_riet_meas_datafile_dspacing_based", "_riet_meas_datafile_energy_dispersive"}) {
        if (maud.text(datafile, tag, "false") == "true") maud.file.fail(name + ": " + tag + " is not read", maud.at(datafile, tag).line);
    }
    const auto* x = maud.loop(datafile, "_pd_meas_position");
    const auto* y = maud.loop(datafile, "_pd_meas_intensity_total");
    const auto* w = maud.loop(datafile, "_pd_meas_intensity_sigma");
    if (x == nullptr || y == nullptr) {
        maud.file.fail("the analysis does not store the points of " + name + "; save it in MAUD with its data", maud.objects[datafile].first);
    }
    if (x->size() != y->size() || (w && w->size() != x->size()) || x->size() < 2) {
        maud.file.fail("the points of " + name + " are not whole", x->front().line);
    }
    std::vector<double> angles, counts, sigmas;
    for (std::size_t i = 0; i < x->size(); ++i) {
        angles.push_back(maud.number((*x)[i]));
        counts.push_back(maud.number((*y)[i]));
        if (w) {
            const double weight = maud.number((*w)[i]);
            if (!(weight > 0.)) maud.file.fail("a point of " + name + " has no positive weight", (*w)[i].line);
            sigmas.push_back(1. / weight);
        } else {
            sigmas.push_back(std::sqrt(std::max(counts.back(), 1.)));
        }
    }
    const double first = maud.number(x->front()), last = maud.number(x->back());
    if (!std::is_sorted(angles.begin(), angles.end()) || !(first < last)) {
        maud.file.fail("the points of " + name + " are not in ascending 2θ", x->front().line);
    }
    // MAUD picks the fitted points on its calibrated axis (DataFileSet, DiffrDataFile): the stored angle less the
    // constant 2θ correction the instrument reader gives as edi's zero, whichever calibration holds it
    // (AngularDisalignment adds its offset, 'no ang' subtracts the Instrument's through getCorrectedCoordinate). The
    // data set's range (0 to 0 is the whole pattern) gives the first point at or above its minimum and stops before
    // the last point at or below its maximum; a `Region` drops the points strictly inside it (getWeight).
    // A data file's own 2θ shift is added before the calibration (getXDataForCalibration); it is not read.
    if (const MaudItem* shift = maud.item(datafile, "_riet_par_2-theta_offset")) {
        const auto* loop = maud.loop(datafile, "_riet_par_2-theta_offset");
        const auto active = [&](const MaudItem& c) { return maud.number(c) != 0. || Maud::free(c); };
        if (loop ? std::any_of(loop->begin(), loop->end(), active) : active(*shift)) {
            maud.file.fail("the 2θ shift of the data file " + name + " is not read", shift->line);
        }
    }
    const std::size_t set = maud.objects[datafile].parent.value_or(datafile);
    const auto& offset = experiment.instrument.calib_twotheta_offset;
    const double zero = offset ? offset->value.get() : 0.;
    std::vector<double> axis;
    axis.reserve(angles.size());
    for (double angle : angles) axis.push_back(angle - zero);
    const std::size_t n = axis.size();
    std::vector<bool> fitted(n, true);
    const MaudItem* low = maud.item(set, "_pd_proc_2theta_range_min");
    const MaudItem* high = maud.item(set, "_pd_proc_2theta_range_max");
    const auto given = [&](const MaudItem* limit) { return limit && limit->value.text != "?" ? maud.number(*limit) : 0.; };
    const double from = given(low), to = given(high);
    if (from != 0. || to != 0.) {
        std::size_t begin = 0, stop = n - 1;
        while (begin < n - 1 && axis[begin] < from) ++begin;
        while (stop > 0 && axis[stop] > to) --stop;
        for (std::size_t i = 0; i < n; ++i) fitted[i] = i >= begin && i < stop;
    }
    for (const std::size_t region : maud.children(set)) {
        const MaudItem* a = maud.item(region, "_riet_excl_2theta_range_min");
        const MaudItem* b = maud.item(region, "_riet_excl_2theta_range_max");
        if (a == nullptr || b == nullptr) continue;
        const double lo = maud.number(*a), hi = maud.number(*b);
        for (std::size_t i = 0; i < n; ++i) {
            if (axis[i] > lo && axis[i] < hi) fitted[i] = false;
        }
    }
    if (!detail::exclude_unfitted(experiment, angles, fitted)) {
        maud.file.fail("the data set fits no point of " + name, low ? low->line : maud.objects[set].first);
    }
    PdDataBase observations;
    observations.two_theta = std::move(angles);
    observations.intensity_meas = std::move(counts);
    observations.intensity_meas_su = std::move(sigmas);
    experiment.data = std::move(observations);
    return {first, last};
}

struct Phase {  // NOLINT(bugprone-exception-escape): a structure's move may throw, by the model's rule.
    std::size_t node = 0;
    std::size_t index = 0;  // its place among the analysis's phases, as the layer's quantity loop lists them
    Structure structure;
};

struct Follower {
    Parameter* parameter;
    std::string reference, path;
    double offset = 0.0, ratio = 1.0;
    std::size_t line = 0;
    const Tracked* entry = nullptr;
};

using Leaders = std::map<std::string, std::pair<Parameter*, const Tracked*>>;

// Each tracked value as the project holds it.
Parameter* tracked_parameter(Project& project, const Tracked& entry) {
    if (!entry.experiment.empty()) {
        for (auto& experiment : project.experiments) {
            if (experiment->name.value() != entry.experiment) continue;
            for (auto& link : experiment->linked_structures) {
                if (link->structure_id.value() == entry.structure) return &link->scale;
            }
        }
        return nullptr;
    }
    for (auto& structure : project.structures) {
        if (structure->name.value() != entry.structure) continue;
        if (entry.atom.empty()) {
            const auto cell = structure->cell.parameters();
            const char* tags[] = {"_cell_length_a", "_cell_length_b", "_cell_length_c",
                                  "_cell_angle_alpha", "_cell_angle_beta", "_cell_angle_gamma"};
            for (std::size_t i = 0; i < 6; ++i) if (entry.field == tags[i]) return cell[i];
            return nullptr;
        }
        for (auto& site : structure->atom_sites) {
            if (site->id.value() != entry.atom) continue;
            if (entry.field == "x") return &site->fract_x;
            if (entry.field == "y") return &site->fract_y;
            if (entry.field == "z") return &site->fract_z;
            if (entry.field == "occupancy") return &site->occupancy;
            if (entry.field == "adp") return &site->adp_iso;
        }
    }
    return nullptr;
}

void refuse_unread_dataset(const Maud& maud, std::size_t dataset, const std::string& id) {
    const auto radiation = maud.holding(dataset, "_diffrn_radiation_type");
    const std::string kind = radiation.empty() ? std::string() : maud.text(radiation.front(), "_diffrn_radiation_type");
    if (kind.find("x-ray") == std::string::npos && kind.find("synchrotron") == std::string::npos) {
        maud.file.fail(detail::joined({"the data set ", id, " uses '", kind, "' radiation; X-ray analyses are read"}), maud.objects[dataset].first);
    }
    // The scale's conversion holds for one geometry, and another's intensity changes differently with the angle.
    const auto geometries = maud.holding(dataset, "_pd_instr_geometry");
    if (geometries.empty()) {
        maud.file.fail("the data set " + id + " names no instrument geometry; Bragg-Brentano is read",
                       maud.objects[dataset].first);
    }
    for (const std::size_t at : geometries) {
        if (maud.text(at, "_pd_instr_geometry") != "bragg-brentano") {
            maud.file.fail("the data set " + id + " uses the geometry '" + maud.at(at, "_pd_instr_geometry").value.text +
                               "'; Bragg-Brentano is read",
                           maud.at(at, "_pd_instr_geometry").line);
        }
    }
    const auto calibration = maud.holding(dataset, "_inst_intensity_calibration");
    if (!calibration.empty() && maud.text(calibration.front(), "_inst_intensity_calibration") != "none cal") {
        maud.file.fail("an intensity calibration is not read", maud.at(calibration.front(), "_inst_intensity_calibration").line);
    }
}

void link_phases(const Maud& maud, const std::vector<Phase>& phases, const std::vector<const MaudItem*>& quantities,
                 const MaudItem& incident, double intensity, const std::string& name, BraggPdExperiment& experiment,
                 std::vector<Tracked>& tracked) {
    for (const auto& phase : phases) {
        LinkedStructure link;
        link.structure_id = phase.structure.name.value();
        const MaudItem& scale = maud.at(phase.node, "_riet_par_phase_scale_factor");
        const MaudItem* quantity = quantities[phase.index];
        const double per_scale = maud::scale_factor(detail::cell_volume(phase.structure));
        const double fraction = quantity ? maud.number(*quantity) : 1.;
        link.scale.value = intensity * maud.number(scale) * fraction / per_scale;
        link.scale.free = Maud::free(scale) || (quantity && Maud::free(*quantity)) || Maud::free(incident);
        if (Maud::free(incident) && (Maud::free(scale) || (quantity && Maud::free(*quantity)))) {
            maud.file.fail("the incident intensity is refined with a phase quantity; edi has one scale for each phase", incident.line);
        }
        experiment.linked_structures.push_back(link);
        const double factor = intensity * fraction / per_scale;
        const bool quantity_free = quantity && Maud::free(*quantity);
        tracked.push_back({&scale, phase.structure.name.value(), {}, "scale", name, factor,
                           !quantity_free && !Maud::free(incident), Maud::free(scale) || quantity_free});
        phase_broadening(maud, phase.node, phase.structure, experiment);
    }
}

// A refined Delft size or strain is one MAUD value for every data set: each data set's row follows the first's,
// which holds only when edi converts it the same way there (the size's conversion depends on the wavelength).
void share_delft_terms(const Maud& maud, const std::vector<Phase>& phases, Project& project,
                       std::vector<detail::SharedShiftGroup>& groups) {
    for (const auto& phase : phases) {
        const std::string id = phase.structure.name.value();
        const auto shared = [&](Parameter SampleBroadening::*field, const std::string& what) {
            detail::SharedShiftGroup group{detail::joined({"maud_", what, "_", id}), {}};
            for (auto& experiment : project.experiments) {
                for (auto& row : experiment->sample_broadening) {
                    if (row->structure_id.value() != id || !(row.get()->*field).free.get()) continue;
                    Parameter& parameter = row.get()->*field;
                    if (!group.members.empty() && parameter.value.get() != group.members.front().parameter->value.get()) {
                        maud.file.fail(detail::joined({"the refined Delft ", what, " of ", id,
                            " converts differently in its data sets (their wavelengths differ)"}), maud.objects[phase.node].first);
                    }
                    group.members.push_back({&parameter, 1., experiment->name.value() + "." + id});
                }
            }
            if (group.members.size() > 1) groups.push_back(std::move(group));
        };
        shared(&SampleBroadening::broad_lorentz_size, "size");
        shared(&SampleBroadening::broad_gauss_strain, "strain");
    }
}

std::map<std::string, detail::SharedShiftGroup> tied_groups(const Maud& maud, const std::vector<Tracked>& tracked,
                                                            const std::vector<Follower>& followers,
                                                            const Leaders& leaders) {
    // A value moves in a fit when MAUD refines it or when it follows one that moves.
    std::set<const MaudItem*> moving;
    for (const auto& entry : tracked) {
        if (Maud::free(*entry.item)) moving.insert(entry.item);
    }
    for (bool grew = true; grew;) {
        grew = false;
        for (const auto& follower : followers) {
            const auto leader = leaders.find(follower.reference);
            if (leader != leaders.end() && moving.contains(leader->second.second->item) && moving.insert(follower.entry->item).second) grew = true;
        }
    }
    const auto conversion_fixed = [&](const Tracked& entry) {
        if (!entry.factor_fixed) return false;
        if (entry.field != "scale") return true;
        return std::none_of(tracked.begin(), tracked.end(), [&](const Tracked& cell) {
            return cell.experiment.empty() && cell.atom.empty() && cell.structure == entry.structure && moving.contains(cell.item);
        });
    };
    std::map<std::string, detail::SharedShiftGroup> tied;
    for (const auto& follower : followers) {
        const auto leader = leaders.find(follower.reference);
        if (leader == leaders.end() || leader->second.first == nullptr || follower.parameter == nullptr) {
            maud.file.fail("#ref" + follower.reference + " names no value the project holds", follower.line);
        }
        const Tracked& lead = *leader->second.second;
        const Tracked& own = *follower.entry;
        // MAUD ties its own values; the project holds each times its factor, so the tie is converted with them.
        if (!conversion_fixed(lead) || !conversion_fixed(own)) {
            maud.file.fail("a tie of a phase scale whose conversion moves with refined values (cell, quantity or incident "
                           "intensity) is not read",
                           follower.line);
        }
        Parameter* leading = leader->second.first;
        // MAUD computes the follower from its leader, so the follower starts at c + r × leader in MAUD's units.
        follower.parameter->value = own.factor * (follower.offset + follower.ratio * leading->value.get() / lead.factor);
        auto& group = tied[follower.reference];
        if (group.members.empty()) group = {"maud_ref" + follower.reference, {{leading, 1., "#ref" + follower.reference}}};
        group.members.push_back({follower.parameter, follower.ratio * own.factor / lead.factor, follower.path});
    }
    return tied;
}

// One refined phase scale or quantity is one value however many data sets MAUD fits: each data set's scale is its
// incident intensity times it, so the others follow the first in proportion.
void share_phase_scales(Project& project, const std::vector<Tracked>& tracked, const std::vector<Follower>& followers,
                        std::vector<detail::SharedShiftGroup>& groups) {
    std::map<const MaudItem*, detail::SharedShiftGroup> shared;
    for (const auto& entry : tracked) {
        if (entry.field != "scale" || entry.experiment.empty() || !entry.free) continue;
        if (std::any_of(followers.begin(), followers.end(), [&](const Follower& f) { return f.entry->item == entry.item; })) continue;
        Parameter* parameter = tracked_parameter(project, entry);
        auto& group = shared[entry.item];
        if (group.members.empty()) {
            group = {"maud_scale_" + entry.experiment + "_" + entry.structure, {{parameter, entry.factor, entry.experiment + "." + entry.structure}}};
        } else {
            group.members.push_back({parameter, entry.factor, entry.experiment + "." + entry.structure});
        }
    }
    for (auto& [item, group] : shared) {
        if (group.members.size() > 1) groups.push_back(std::move(group));
    }
}

// `#ref<n>` names a value; `#equalTo c + r * #ref<n>` makes another follow it (MAUD Parameter).
void read_ties(const Maud& maud, Project& project, const std::vector<Tracked>& tracked, Leaders& leaders,
               std::vector<Follower>& followers) {
    static const std::regex ref(R"(#ref(\d+))");
    static const std::regex equal(R"(#equalTo\s+(?:([-+]?[0-9.]+(?:[eE][-+]?\d+)?)\s*([-+])\s*)?(?:([-+]?[0-9.]+(?:[eE][-+]?\d+)?)\s*\*\s*)?#ref(\d+)\s*(?:#|$))");
    for (const auto& entry : tracked) {
        const std::string note = maud.comment(*entry.item);
        const std::string where = entry.structure + (entry.atom.empty() ? "" : "." + entry.atom) + "." + entry.field;
        if (note.find("#equalTo") != std::string::npos) {
            std::smatch match;
            if (!std::regex_search(note, match, equal)) maud.file.fail("the relation '" + note + "' is not read; edi reads c + r * #ref", entry.item->line);
            const auto term = [&](std::size_t group, double absent) {
                if (!match[group].matched) return absent;
                const auto value = parse_number(match[group].str(), Grammar::cif);
                if (!value) maud.file.fail("the relation '" + note + "' holds '" + match[group].str() + "', not a number", entry.item->line);
                return *value;
            };
            double ratio = term(3, 1.);
            if (match[2].matched && match[2].str() == "-") ratio = -ratio;
            followers.push_back({tracked_parameter(project, entry), match[4].str(), where, term(1, 0.), ratio, entry.item->line, &entry});
        } else if (note.find("#boundEquation") != std::string::npos) {
            maud.file.fail("the relation '" + note + "' is not read; edi reads c + r * #ref", entry.item->line);
        } else if (std::smatch match; std::regex_search(note, match, ref)) {
            // A phase scale is held once per data set; its first is the one the others follow.
            leaders.emplace(match[1].str(), std::pair{tracked_parameter(project, entry), &entry});
        }
    }
}

Project convert(const std::string& path, const WarningSink& warn) {
    Source file(path);
    file.grammar = Grammar::cif;
    const detail::MaudAnalysis analysis = detail::read_maud_analysis(file);
    const Maud maud{file, analysis.objects};

    std::vector<Tracked> tracked;
    std::vector<Phase> phases;
    std::set<std::string> names;
    for (std::size_t k = 0; k < analysis.objects.size(); ++k) {
        if (!maud.item(k, "_pd_phase_name")) continue;
        const std::size_t mine = tracked.size();
        Structure structure = structure_model(maud, k, tracked);
        std::string name = structure.name.value();
        for (int n = 2; names.contains(name); ++n) name = structure.name.value() + "_" + std::to_string(n);
        for (std::size_t t = mine; t < tracked.size(); ++t) tracked[t].structure = name;
        structure.name = name;
        names.insert(name);
        phases.push_back({k, phases.size(), structure});
    }
    if (phases.empty()) file.fail("the analysis has no phase (_pd_phase_name)", 0);

    // One layer holds each phase's quantity (MAUD Layer `_pd_phase_atom_%`, in phase order); with none it is 1.
    std::vector<const MaudItem*> quantities(phases.size(), nullptr);
    std::size_t layers = 0;
    std::optional<std::size_t> layer;
    for (std::size_t k = 0; k < analysis.objects.size(); ++k) {
        const auto* loop = maud.loop(k, "_pd_phase_atom_%");
        if (loop || (!layer && maud.item(k, "_riet_par_spec_layer_thickness"))) layer = k;
        if (loop == nullptr) continue;
        if (++layers > 1) file.fail("a sample of several layers is not read", maud.objects[k].first);
        for (std::size_t i = 0; i < loop->size() && i < phases.size(); ++i) quantities[i] = &(*loop)[i];
    }
    // A phase scale holds the incident intensity and the quantity at their starting values, so neither may follow
    // another value (MAUD writes the binding in the value's comment).
    const auto bound = [&](const MaudItem& value) {
        const std::string note = maud.comment(value);
        return note.find("#equalTo") != std::string::npos || note.find("#boundEquation") != std::string::npos;
    };
    for (const MaudItem* quantity : quantities) {
        if (quantity && bound(*quantity)) file.fail("a phase quantity bound to another value is not read", quantity->line);
    }

    Project project = empty_project("maud_import", {});
    for (const auto& phase : phases) add_loaded_structure(project, phase.structure);

    std::set<std::string> experiments;
    std::vector<detail::SharedShiftGroup> groups;
    std::vector<bool> incident_free;  // by experiment
    for (std::size_t dataset = 0; dataset < analysis.objects.size(); ++dataset) {
        if (!maud.item(dataset, "_pd_meas_dataset_id")) continue;
        const std::string id = maud.at(dataset, "_pd_meas_dataset_id").value.text;
        if (maud.text(dataset, "_riet_meas_dataset_compute", "true") != "true") {
            if (warn) warn("The MAUD data set " + id + " is switched off in the analysis and is left out.");
            continue;
        }
        for (const std::size_t k : maud.holding(dataset, "_riet_meas_datafile_as_background")) {
            if (maud.text(k, "_riet_meas_datafile_as_background") != "true") continue;
            file.fail("the data set " + id + " takes its background from a data file, which is not read",
                      maud.at(k, "_riet_meas_datafile_as_background").line);
        }
        std::vector<std::size_t> files;
        for (const std::size_t k : maud.holding(dataset, "_riet_meas_datafile_name")) {
            if (maud.text(k, "_riet_meas_datafile_compute", "true") == "true") files.push_back(k);
        }
        if (files.size() != 1) file.fail("the data set " + id + " holds " + std::to_string(files.size()) + " computed data files; one is read", maud.objects[dataset].first);
        refuse_displacements(maud, dataset, files.front());
        refuse_other_backgrounds(maud, dataset, files.front());
        if (!analysis.objects[dataset].bank) file.fail("the data set " + id + " holds no instrument", maud.objects[dataset].first);
        refuse_unread_dataset(maud, dataset, id);

        BraggPdExperiment experiment = detail::imported_cw_powder_experiment(RadiationProbeEnum::XRAY);
        try {
            // NOLINTNEXTLINE(bugprone-unchecked-optional-access): refused above without it
            apply_instrument_file(experiment, analysis.instruments, *analysis.objects[dataset].bank);
        } catch (const std::invalid_argument& error) {
            file.fail(error.what(), maud.objects[dataset].first);
        }
        // The instrument is the project's own, not a file loaded into it.
        experiment.instrument_file_name.clear();
        experiment.instrument_file_format.clear();
        experiment.instrument_file_bank.clear();
        experiment.instrument_file_note.clear();
        experiment.instrument_file_items.clear();
        experiment.xray_form_factor = "it1992";
        const auto [first, last] = measured_data(maud, files.front(), experiment);
        background(maud, dataset, experiment, 0.5 * (first + last), id, warn);
        if (warn && experiment.instrument.setup_wavelength) {
            std::vector<const Structure*> samples;
            std::vector<double> amounts;
            for (const auto& phase : phases) {
                samples.push_back(&phase.structure);
                amounts.push_back(quantities[phase.index] ? maud.number(*quantities[phase.index]) : 1.);
            }
            warn_thin_layer(maud, layer, samples, amounts, experiment.instrument.setup_wavelength->value.get(), last,
                            id, warn);
        }

        // MAUD's intensity is the incident intensity × phase scale × layer quantity / V² (MAUD Sample, Instrument),
        // times the geometry's constant (maud_laws.hpp).
        const auto incident_at = maud.holding(dataset, "_pd_proc_intensity_incident");
        if (incident_at.empty()) file.fail("the data set " + id + " has no incident intensity", maud.objects[dataset].first);
        const MaudItem& incident = maud.at(incident_at.front(), "_pd_proc_intensity_incident");
        const double intensity = maud.number(incident);
        if (bound(incident)) file.fail("an incident intensity bound to another value is not read", incident.line);
        std::string name = detail::imported_name(id, "data_");
        if (experiments.contains(name) || names.contains(name)) name = detail::imported_name(detail::joined({name,
            "_data"}), "data_");
        experiments.insert(name);
        experiment.name = name;
        link_phases(maud, phases, quantities, incident, intensity, name, experiment, tracked);
        incident_free.push_back(Maud::free(incident));
        add_loaded_experiment(project, std::move(experiment));
    }
    if (project.experiments.empty()) file.fail("the analysis has no data set that MAUD computes", 0);
    // MAUD refines every computed data set in one fit (Sample).
    project.fitting_mode = project.experiments.size() == 1 ? "single" : "joint";
    share_delft_terms(maud, phases, project, groups);

    Leaders leaders;
    std::vector<Follower> followers;
    read_ties(maud, project, tracked, leaders, followers);
    std::map<std::string, detail::SharedShiftGroup> tied = tied_groups(maud, tracked, followers, leaders);
    share_phase_scales(project, tracked, followers, groups);
    for (auto& [reference, group] : tied) groups.push_back(std::move(group));
    const auto unnamed = [&](const std::string& member) { file.fail("the tied parameter " + member + " has no name", 0); };
    detail::add_shared_shift_relations(project, groups, unnamed);
    // Each phase's scale holds the incident intensity over its cell volume squared: a refined incident intensity moves
    // every phase of its data set at once, and a refined cell moves its own phase's scale.
    for (std::size_t k = 0; k < project.experiments.size(); ++k) {
        auto& experiment = *project.experiments[k];
        std::vector<detail::VolumeScaleMember> members;
        for (const auto& link : experiment.linked_structures) {
            members.push_back({&link->scale, link->structure_id.value(), experiment.name.value() + "." + link->structure_id.value()});
        }
        detail::add_volume_scale_relations(project, "maud_intensity_" + std::to_string(k + 1), members, 2,
                                           incident_free[k] && members.size() > 1, unnamed);
    }
    detail::place_sites(project);
    if (!project.constraints.empty()) {
        if (!apply_relations(project)) file.fail("the MAUD relations cannot be held as EasyDiffraction relations: " + relation_problem(project), 0);
        refresh_relations(project);
    }
    return project;
}

}  // namespace

namespace detail {
Project import_maud_project(const std::string& path, const WarningSink& on_warning) {
    return reading_file(path, [&] { return convert(path, on_warning); });
}
}  // namespace detail
}  // namespace edi
