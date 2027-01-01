// SPDX-License-Identifier: BSD-3-Clause
#include "fullprof_wavelength.hpp"

#include "edi/data_load.hpp"
#include "edi/ascii_text.hpp"
#include "edi/magnetic_cell.hpp"
#include "edi/fullprof.hpp"
#include "edi/fullprof_irf.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/symmetry.hpp"
#include "fullprof_broadening.hpp"
#include "fullprof_project_io.hpp"
#include "program_export.hpp"
#include "identity_bridge.hpp"
#include "import_symmetry.hpp"
#include "crysta/magnetic.hpp"
#include "crysta/symmetry.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <map>
#include <numbers>
#include <numeric>
#include <ostream>
#include <set>
#include <sstream>
#include <string_view>
#include <type_traits>

namespace edi {
namespace {

namespace fs = std::filesystem;

[[noreturn]] void unsupported(const std::string& message) {
    throw IoError("FullProf export: " + message);
}

double value(const OptionalParameter& field) {
    return field ? field->value.get() : 0.;
}

double value(const Parameter& field) { return field.value.get(); }

struct Field {
    double value = 0.;
    double code = 0.;
};

class Codes {
    struct Direction {
        std::size_t ordinal = 0;
        std::string path;
        double slope = 0.;
    };

public:
    Codes(Project& project, bool fixed) {
        for (const auto& entry : parameter_entries(project)) {
            if (!entry.coefficient_label.empty()) {
                coefficients_.emplace(entry.parameter,
                                      detail::CoefficientName{entry.category, entry.coefficient_label});
            }
        }
        if (fixed) {
            return;
        }
        // A Le Bail structure's atoms, scale and texture keep their free flags but are not fitted,
        // so FullProf gets the fit's own free set. A Rietveld project is written as before.
        const bool extracting =
            std::any_of(project.structures.begin(), project.structures.end(),
                        [](const auto& structure) { return extracts_intensities(*structure); });
        std::set<const Parameter*> fitted;
        if (extracting) {
            const auto free = project.free_parameters();
            fitted.insert(free.begin(), free.end());
        }
        for (const auto& entry : parameter_entries(project)) {
            if (extracting && !fitted.contains(entry.parameter)) {
                continue;
            }
            if (entry.refinable && entry.parameter->free.get() && !directions_.contains(entry.parameter)) {
                directions_.emplace(entry.parameter, Direction{++count_, entry.path, 1.});
            }
        }
        for (const auto& relation : detail::relation_directions(project)) {
            const auto seed = directions_.find(relation.source);
            if (seed == directions_.end()) {
                // A relation between parameters the Le Bail fit leaves idle ties nothing FullProf fits.
                if (extracting && relation.source->free.get() && !fitted.contains(relation.source)) {
                    continue;
                }
                unsupported("constraint has no exported free source for " + relation.name);
            }
            const auto ordinal = seed->second.ordinal;
            // The shifts are those of FullProf's numbers.
            const double source_unit = unit_of(relation.source), target_unit = unit_of(relation.target);
            const double slope =
                source_unit == target_unit ? relation.slope : relation.slope * source_unit / target_unit;
            directions_.emplace(relation.target, Direction{ordinal, relation.name, slope});
            double& largest = group_maximum_[ordinal];
            largest = std::max({1., largest, std::abs(slope)});
        }
    }

    // The parameter's value as FullProf counts it: a size or strain coefficient in the scaled units.
    double scaled(const Parameter& parameter) const {
        const auto name = coefficients_.find(&parameter);
        return name == coefficients_.end()
                   ? parameter.value.get()
                   : detail::scaled_coefficient(name->second.category, name->second.label, parameter.value.get());
    }

    // `factor` times that value, with its codeword.
    Field field(const Parameter& parameter, double factor = 1.) {
        const auto direction = directions_.find(&parameter);
        if (direction == directions_.end()) {
            return {scaled(parameter) * factor};
        }
        written_.insert(&parameter);
        const auto ordinal = direction->second.ordinal;
        double shift = 1.;
        if (const auto group = group_maximum_.find(ordinal); group != group_maximum_.end()) {
            // Leave room for unit conversions such as Uiso to Biso within the codeword's decimal slot.
            shift = (direction->second.slope / group->second) * (factor / 16.);
        }
        const double base = 10. * static_cast<double>(ordinal);
        const double code = std::copysign(base + std::abs(shift), shift);
        if (static_cast<float>(std::abs(code)) == static_cast<float>(base) || std::abs(shift) >= 10.) {
            unsupported("refinement multiplier is too small or large for " + direction->second.path);
        }
        return {scaled(parameter) * factor, code};
    }

    Field field(const OptionalParameter& parameter, double factor = 1.) {
        return parameter ? field(*parameter, factor) : Field{0.};
    }

    Field profile_sum(Field a, Field b, std::string_view column) const {
        if (a.code != 0. && b.code != 0. && code_ordinal(a.code) != code_ordinal(b.code)) {
            unsupported("FullProf " + std::string(column) + " cannot carry two independent refinement directions");
        }
        return profile_pair(a, b, 1., 1., 1.)[0];
    }

    std::array<Field, 2> profile_pair(Field a, Field b, double first, double coupled, double second) const {
        const auto shift = [&](double code) {
            return std::copysign(std::abs(code) - 10. * static_cast<double>(code_ordinal(code)), code);
        };
        const auto encode = [](std::size_t group, double step) {
            if (step == 0.) {
                return 0.;
            }
            const auto base = 10. * static_cast<double>(group);
            if (std::abs(step) >= 10. || static_cast<float>(base + std::abs(step)) == static_cast<float>(base)) {
                unsupported("unrepresentable transformed profile refinement multiplier");
            }
            return std::copysign(base + std::abs(step), step);
        };
        double combined = first * shift(a.code);
        if (a.code != 0. && b.code != 0. && code_ordinal(a.code) != code_ordinal(b.code)) {
            if (group_maximum_.contains(code_ordinal(a.code)) || group_maximum_.contains(code_ordinal(b.code))) {
                unsupported("two linked native directions contribute to one FullProf profile field");
            }
        } else {
            combined += coupled * shift(b.code);
        }
        return {{{first * a.value + coupled * b.value, encode(code_ordinal(a.code != 0. ? a.code : b.code), combined)},
                 {second * b.value, encode(code_ordinal(b.code), second * shift(b.code))}}};
    }

    Field profile_correction(Field correction, Field base, const char* column) const {
        // Keep the calibrated value in the IRF. A PCR correction on the same basis can carry its derivative.
        base.value = 0.;
        return profile_sum(correction, base, column);
    }

    template<class P>
    Field profile_correction(const OptionalParameter& correction, const P& base, const char* column) {
        return profile_correction(field(correction), field(base), column);
    }

    std::size_t count() const { return count_; }

    double emitted_code(const Field& field) {
        if (field.code != 0.) emitted_ordinals_.insert(code_ordinal(field.code));
        return field.code;
    }

    bool linked(const Field& field) const { return group_maximum_.contains(code_ordinal(field.code)); }

    void check_written() const {
        for (const auto& [parameter, direction] : directions_) {
            if (!written_.contains(parameter)) {
                unsupported("cannot write the refinement direction for " + direction.path);
            }
            if (!emitted_ordinals_.contains(direction.ordinal)) {
                unsupported("the refinement direction for " + direction.path + " has no emitted FullProf code");
            }
        }
    }

private:
    static std::size_t code_ordinal(double code) {
        return static_cast<std::size_t>(std::floor(std::abs(code) / 10.));
    }

    double unit_of(const Parameter* parameter) const {
        const auto name = coefficients_.find(parameter);
        return name == coefficients_.end() ? 1. : detail::coefficient_unit(name->second.category, name->second.label);
    }

    std::size_t count_ = 0;
    std::map<const Parameter*, detail::CoefficientName> coefficients_;
    std::map<const Parameter*, Direction> directions_;
    std::map<std::size_t, double> group_maximum_;
    std::set<const Parameter*> written_;
    std::set<std::size_t> emitted_ordinals_;
};

void values(std::ostream& out, const std::vector<Field>& fields) {
    for (const auto& field : fields) {
        if (!std::isfinite(field.value)) {
            unsupported("a parameter is not finite");
        }
        out << ' ' << field.value;
    }
}

void pair_rows(std::ostream& out, Codes& codes, std::string_view header, const std::vector<Field>& fields,
               std::string_view trailing = {}) {
    out << "! " << header << '\n';
    values(out, fields);
    out << trailing << '\n';
    for (const auto& field : fields) {
        out << ' ' << codes.emitted_code(field);
    }
    out << '\n';
}

std::string title_text(std::string text) {
    for (char& c : text) {
        if (c == '!' || c == '#' || c == '\n' || c == '\r') {
            c = ' ';
        }
    }
    if (text.size() > 120) {
        text.resize(120);
    }
    return text;
}

bool token_field(std::string_view text) {
    return !text.empty() && text.find_first_of(" \t\n\r!#") == std::string_view::npos;
}

struct Bank {
    const BraggPdExperiment* model = nullptr;
    std::string file;
    int job = 0;
    int npr = 0;
    int nba = 0;
    bool texture = false;
    double step = 0.;
    double origin = 0.;
    bool chebyshev_to_data = false;  // written over the ends of the data, not over its own interval
    double range_min = 0.;
    double range_max = 0.;
    double cthm = 0.;
    double rpolarz = 0.;
    int ilo = 0;
    double intensity_scale = 1.;
    std::map<std::string, double> neutron_lengths{};
    std::map<std::string, std::array<double, 2>> xray_dispersion{};
    // The instrument file part, written as a FullProf `.irf` beside the pcr (ADR-0129): its Res and file name.
    int res = 0;
    bool irf_owns_wavelength = false;
    std::string resolution_file{};

    // Whether the instrument file supplied this item: it is in the `.irf`, so the pcr carries only the correction.
    // A wavelength the fit varies is the pcr's, which carries its refinement.
    bool from_file(const char* tag) const {
        const InstrumentBase& instrument = model->instrument;
        const auto varied = [](const OptionalParameter& slot) { return slot && slot->free.get(); };
        if (res == 0 || model->instrument_file_name.empty() || varied(instrument.setup_wavelength) ||
            varied(instrument.setup_wavelength_2) || varied(instrument.setup_wavelength_2_to_1_ratio)) {
            return false;
        }
        return std::any_of(model->instrument_file_items.begin(), model->instrument_file_items.end(),
                           [&](const auto& row) { return row->tag.value() == tag; });
    }

    bool tof() const { return job < 0; }
    bool simulation() const { return std::abs(job) > 1; }
    const PdDataBase& data() const {
        if (!model->data) unsupported("experiment " + model->name.value() + " has no measured data");
        return *model->data;
    }
};

bool portable_irf_name(std::string_view name) {
    constexpr std::string_view alphanumeric = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    if (name.size() <= 4 || alphanumeric.find(name.front()) == name.npos ||
        name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") != name.npos ||
        !std::equal(name.end() - 4, name.end(), ".irf", [](char a, char b) { return ascii_lower(a) == b; })) {
        return false;
    }
    // Windows reserves device names even when they have an extension.
    std::string stem(name.substr(0, name.find('.')));
    for (char& c : stem) c = ascii_lower(c);
    return stem != "con" && stem != "prn" && stem != "aux" && stem != "nul" &&
           !(stem.size() == 4 && (stem.starts_with("com") || stem.starts_with("lpt")) &&
             stem.back() >= '0' && stem.back() <= '9');
}

void check_export_grid(BraggPdExperiment& experiment, const std::string& prefix) {
    // NOLINTNEXTLINE(bugprone-unchecked-optional-access): bank_for tested the data
    const auto& data = *experiment.data;
    const auto& x = data.axis();
    const bool simulation = experiment.calculation_only;
    const std::vector<double> sigmas = program_export::written_sigma(x, experiment);
    if (x.size() < 2 ||
        (!simulation && (data.intensity_meas.size() != x.size() || data.intensity_meas_su.size() != x.size())) ||
        !std::isfinite(experiment.dataset_weight) || experiment.dataset_weight <= 0.) {
        unsupported(prefix + "invalid observation grid or bank weight");
    }
    for (std::size_t i = 0; i < x.size(); ++i) {
        const double y = simulation ? 0. : data.intensity_meas.get()[i];
        const double sigma = simulation ? 1. : sigmas[i];
        if (!std::isfinite(x[i]) || (i > 0 && x[i] <= x[i - 1]) || !std::isfinite(y) ||
            !std::isfinite(sigma) || sigma <= 0.) {
            unsupported(prefix + "requires increasing coordinates and finite measurements with positive sigma");
        }
    }
}

int fullprof_npr(BraggPdExperiment& experiment, const std::string& prefix, bool tof) {
    const auto peak = experiment.peak.type.value_or(tof ? "tof_jorgensen" : "cwl_tch_pseudo_voigt");
    int npr = 0;
    if (tof) {
        if (peak == "tof_pseudo_voigt") {
            npr = 7;
        } else if (peak == "tof_jorgensen" || peak == "tof_jorgensen_von_dreele") {
            // The crossover law is FullProf's Npr 10 (TOF manual, Panels 9-10).
            npr = experiment.instrument.calib_d_to_tof_law == "crossover" ? 10 : 9;
        } else if (peak == "tof_ikeda_carpenter") {
            npr = 13;
        } else {
            unsupported(prefix + "peak profile " + peak);
        }
    } else if (peak == "cwl_lorentzian") {
        npr = 1;
    } else if (peak == "cwl_pseudo_voigt" || peak == "cwl_pseudo_voigt_berar_baldinozzi") {
        npr = 5;
    } else if (peak == "cwl_tch_pseudo_voigt" || peak == "cwl_tch_pseudo_voigt_fcj") {
        npr = 7;
    } else if (peak != "cwl_gaussian") {
        unsupported(prefix + "peak profile " + peak);
    }
    return npr;
}

void set_background(BraggPdExperiment& experiment, const std::string& prefix, Bank& bank) {
    // NOLINTNEXTLINE(bugprone-unchecked-optional-access): bank_for tested the data
    const auto& data = *experiment.data;
    const auto& x = data.axis();
    if (experiment.background_type == "line-segment") {
        if (experiment.background.size() >= 2) {
            bank.nba = static_cast<int>(experiment.background.size());
        }
    } else if (experiment.background_type == "polynomial" && experiment.background_origin) {
        bank.origin = *experiment.background_origin;
        if (std::any_of(experiment.background_terms.begin(), experiment.background_terms.end(),
                        [](const auto& term) { return term->order.get() >= 6; })) {
            bank.nba = -3;
        }
    } else if (experiment.background_type == "chebyshev" && experiment.background_x_min && experiment.background_x_max) {
        bank.nba = -5;
        const double low = *experiment.background_x_min;
        const double high = *experiment.background_x_max;
        const double at_low = detail::fullprof_range_tolerance(x.front());
        const double at_high = detail::fullprof_range_tolerance(x.back());
        // For a measured pattern FullProf takes the interval of the data file; another one, as the data in use have,
        // is rewritten for that. A calculation takes its range from here, so only a narrower one is.
        bank.chebyshev_to_data = low > x.front() + at_low || high < x.back() - at_high ||
                                 (!experiment.calculation_only && (low < x.front() - at_low || high > x.back() + at_high));
        if (!bank.chebyshev_to_data) {
            bank.range_min = low;
            bank.range_max = high;
        }
    } else {
        unsupported(prefix + "background " + experiment.background_type + " without its interval or origin");
    }
    if (bank.nba == 0 && bank.origin == 0.) {
        // A line-segment background of fewer than two points is written as a constant: any origin gives it, and
        // a Bkpos of 0 does not read back (a polynomial needs a non-zero origin).
        bank.origin = 0.5 * (x.front() + x.back());
    }
}

void set_polarization(BraggPdExperiment& experiment, const std::string& prefix, bool xray, Bank& bank) {
    const auto& instrument = experiment.instrument;
    if (xray && value(instrument.setup_polarization_coefficient) != 0.) {
        if (value(instrument.setup_polarization_coefficient) != 0.5) {
            unsupported(prefix + "only characteristic X-ray polarization is representable");
        }
        const double angle = value(instrument.setup_monochromator_twotheta) * std::numbers::pi / 180.;
        bank.cthm = std::pow(std::cos(angle), 2);
        if (bank.cthm < 1.e-12) {
            unsupported(prefix + "ambiguous zero Cthm polarization");
        }
        bank.intensity_scale = 0.5;
    }
    if (experiment.surface_roughness.declared()) unsupported(prefix + "surface roughness");
}

void check_absorption_and_wavelength(BraggPdExperiment& experiment, const std::string& prefix, bool tof,
                                     bool xray) {
    const auto& instrument = experiment.instrument;
    const auto absorption = experiment.absorption.type.value_or("none");
    if (absorption != "none" && absorption != (tof ? "cylinder" : "cylinder-hewat")) {
        unsupported(prefix + "absorption model " + absorption);
    }
    if (!tof) {
        const double first = value(instrument.setup_wavelength);
        const double second = value(instrument.setup_wavelength_2);
        const double ratio = value(instrument.setup_wavelength_2_to_1_ratio);
        if (const char* problem = detail::fullprof_wavelength_export_problem(first, second, ratio)) {
            unsupported(prefix + problem);
        }
        if (!xray && detail::fullprof_doublet(first, second, ratio)) {
            unsupported(prefix + "a neutron pattern has one wavelength");
        }
    }
}

void set_resolution_file(BraggPdExperiment& experiment, const std::string& prefix, std::size_t index,
                         bool tof, int npr, Bank& bank) {
    const auto& instrument = experiment.instrument;
    const auto& profile = experiment.peak;
    const bool table = profile.resolution_kind == "table";
    const bool g2 = profile.gauss_law == "two_theta", l2 = profile.lorentz_law == "two_theta";
    const bool cw_needs_irf = !tof && (g2 || l2 || value(profile.broad_lorentz_z) != 0. ||
                                      (profile.broad_lorentz_z && profile.broad_lorentz_z->free.get()));
    bool has_corrections = false;
    for (const OptionalParameter* correction : instrument_corrections(experiment)) {
        if (*correction && (value(*correction) != 0. || (*correction)->free.get())) {
            has_corrections = true;
            break;
        }
    }
    if (tof && instrument.calib_d_to_tof_law == "crossover" && npr != 10) {
        unsupported(prefix + "the crossover calibration needs the FullProf Npr=10 profile");
    }
    if (tof && npr == 10 && (value(instrument.calib_d_to_tof_quadratic) != 0. ||
                             value(instrument.calib_d_to_tof_reciprocal) != 0. ||
                             value(instrument.correction_calib_d_to_tof_quadratic) != 0.)) {
        unsupported(prefix + "the crossover law has no epithermal quadratic or reciprocal calibration term");
    }
    if (table || cw_needs_irf || has_corrections || !experiment.instrument_file_name.empty()) {
        if (tof) {
            if (npr != 9 && npr != 10) {
                unsupported(prefix + "a FullProf resolution file here is the Jorgensen-Von Dreele profile (Res=5, 6)");
            }
            bank.res = npr == 10 ? 6 : 5;
        } else {
            if (npr != 7) {
                unsupported(prefix + (cw_needs_irf ? "FullProf needs a TCH IRF for Z or a two-theta width law"
                                                    : "a FullProf resolution file here is the TCH profile (PROF 7)"));
            }
            bank.res = table ? 4 : g2 ? 3 : l2 ? 2 : 1;
        }
        // A PCR reference occupies one unquoted line. Use a numbered name if the source basename cannot go there.
        const std::string& own = experiment.instrument_file_name;
        bank.resolution_file = portable_irf_name(own) ? own : "pattern_" + std::to_string(index) + ".irf";
    }
}

void set_wavelength_owner(BraggPdExperiment& experiment, const std::string& prefix, bool tof, Bank& bank) {
    const auto& instrument = experiment.instrument;
    if (!tof && bank.res >= 1 && bank.res <= 3) {
        bank.irf_owns_wavelength = bank.from_file("_instrument.setup_wavelength");
        const bool doublet = detail::fullprof_doublet(value(instrument.setup_wavelength),
                                                     value(instrument.setup_wavelength_2),
                                                     value(instrument.setup_wavelength_2_to_1_ratio));
        if (doublet && (bank.irf_owns_wavelength != bank.from_file("_instrument.setup_wavelength_2") ||
                        bank.irf_owns_wavelength != bank.from_file("_instrument.setup_wavelength_2_to_1_ratio"))) {
            unsupported(prefix + "FullProf requires one owner for both wavelengths and their intensity ratio");
        }
    }
}

Bank bank_for(BraggPdExperiment& experiment, std::size_t index) {
    const auto prefix = experiment.name.value() + ": ";
    check_instrument_readable(experiment, experiment.name.value());
    if (experiment.experiment_type.effective_sample_form() != SampleFormEnum::POWDER ||
        !experiment.data || experiment.experiment_type.effective_scattering_type() != ScatteringTypeEnum::BRAGG) {
        unsupported(prefix + "requires a nuclear powder pattern with an observation or calculation grid");
    }
    const bool tof = experiment.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT;
    const bool xray = experiment.experiment_type.effective_radiation_probe() == RadiationProbeEnum::XRAY;
    if (xray && (tof || experiment.xray_form_factor.value_or("") != "it1992" ||
                experiment.xray_dispersion.value_or("") != "sasaki1989")) {
        unsupported(prefix + "X-ray scattering tables differ from this FullProf export");
    }
    if (!xray && experiment.neutron_scattering_length.value_or("sears1992") != "sears1992") {
        unsupported(prefix + "neutron scattering table differs from FullProf's Sears table");
    }
    const auto& data = *experiment.data;
    const auto& x = data.axis();
    const bool simulation = experiment.calculation_only;
    check_export_grid(experiment, prefix);

    const int npr = fullprof_npr(experiment, prefix, tof);
    const int job = simulation ? (tof ? -3 : xray ? 2 : 3) : (tof ? -1 : xray ? 0 : 1);
    Bank bank{&experiment, "pattern_" + std::to_string(index) + ".dat", job, npr, 0,
              !experiment.preferred_orientation.empty()};
    bank.range_min = x.front();
    bank.range_max = x.back();
    bank.step = (x.back() - x.front()) / static_cast<double>(x.size() - 1);
    if (simulation) {
        for (std::size_t i = 1; i < x.size(); ++i) {
            const double requested = x.front() + bank.step * static_cast<double>(i);
            if (std::abs(x[i] - requested) > bank.step * 1.e-6) {
                unsupported(prefix + "FullProf calculations require a regular grid");
            }
        }
    }
    set_background(experiment, prefix, bank);

    set_polarization(experiment, prefix, xray, bank);
    check_absorption_and_wavelength(experiment, prefix, tof, xray);
    set_resolution_file(experiment, prefix, index, tof, npr, bank);
    set_wavelength_owner(experiment, prefix, tof, bank);
    return bank;
}

const LinkedStructure* link_for(const Bank& bank, const Structure& structure) {
    const auto name = datablock_key(structure.name.value(), "structure");
    for (const auto& link : bank.model->linked_structures) {
        if (link->enabled.get() && datablock_key(link->structure_id.value(), "structure") == name) {
            return link.get();
        }
    }
    return nullptr;
}

// FullProf's Nsp_Ref rows of a phase in a time-of-flight pattern: a special reflection and its indices in the file.
struct SpecialRow {
    const SpecialReflection* terms = nullptr;
    std::array<int, 3> hkl{};
};

// FullProf applies a row only to the exact h k l it generated, and which member of a Laue orbit that is depends on the
// group. So every member is written, the project's own indices first; the import joins them again.
std::vector<SpecialRow> special_rows(const Bank& bank, const Structure& structure) {
    std::vector<SpecialRow> rows;
    const auto name = datablock_key(structure.name.value(), "structure");
    std::vector<std::array<int, 9>> rotations;
    for (const auto& terms : bank.model->special_reflections) {
        if (!bank.tof() || datablock_key(terms->structure_id.value(), "structure") != name) {
            continue;
        }
        if (rotations.empty()) {
            if (structure_magnetic(structure)) {
                for (const auto& [id, operation] : structure.magnetic->operations) {
                    rotations.push_back(crysta::parse_magnetic_operation(operation).rotation);
                }
            } else {
                rotations = space_group_rotations(structure.space_group);
            }
        }
        const std::array<int, 3> own{terms->index_h.get(), terms->index_k.get(), terms->index_l.get()};
        std::vector<std::array<int, 3>> members{own, {-own[0], -own[1], -own[2]}};
        for (const auto& rotation : rotations) {
            std::array<int, 3> image{};
            for (std::size_t j = 0; j < 3; ++j) {
                image[j] = own[0] * rotation[j] + own[1] * rotation[3 + j] + own[2] * rotation[6 + j];
            }
            for (const auto& member : {image, std::array<int, 3>{-image[0], -image[1], -image[2]}}) {
                if (std::find(members.begin(), members.end(), member) == members.end()) {
                    members.push_back(member);
                }
            }
        }
        for (const auto& member : members) {
            rows.push_back({terms.get(), member});
        }
    }
    constexpr std::size_t most = 200;  // FullProf news, 15 May 2014
    if (rows.size() > most) {
        unsupported(std::format("{}: the special reflections of {} need {} rows with their equivalents, and FullProf "
                                "reads at most {} for a phase", bank.model->name.value(), structure.name.value(),
                                rows.size(), most));
    }
    return rows;
}

// A magnetic phase's manual lower d in each pattern, as FullProf's DLIM <pattern> <d> on its name line.
std::string d_limits(const std::vector<const LinkedStructure*>& links) {
    std::string text;
    for (std::size_t i = 0; i < links.size(); ++i) {
        const LinkedStructure* link = links[i];
        if (link == nullptr || link->magnetic_d_min_mode.value() != "manual" || !link->magnetic_d_min.get()) continue;
        text += std::format(" DLIM {} {}", i + 1, *link->magnetic_d_min.get());
    }
    return text;
}

bool needs_neutron_lengths(const Structure& structure) {
    return !magnetic_only(structure) && (!structure.scattering_lengths_fm.empty() ||
        std::any_of(structure.atom_sites.begin(), structure.atom_sites.end(), [](const auto& site) {
            const auto& type = site->type_symbol.value();
            return !type.empty() && std::isdigit(static_cast<unsigned char>(type.front()));
        }));
}

void add_neutron_lengths(std::map<std::string, double>& lengths, const Structure& structure) {
    if (magnetic_only(structure)) {
        return;
    }
    for (const auto& site : structure.atom_sites) {
        const auto& type = site->type_symbol.value();
        const auto symbol = detail::fullprof_scattering_type(type);
        const auto& overrides = structure.scattering_lengths_fm.get();
        const auto held = overrides.find(type);
        const auto standard = detail::fullprof_default_neutron_length(type);
        if (!overrides.empty() && held == overrides.end()) {
            unsupported("missing custom neutron scattering length for " + type);
        }
        double length = 0.;
        if (held != overrides.end()) {
            length = held->second;
        } else if (standard) {
            length = *standard;
        } else {
            unsupported("unknown isotope scattering length for " + type);
        }
        const auto [entry, fresh] = lengths.emplace(symbol, length);
        if (!fresh && entry->second != length) {
            unsupported("FullProf patterns share one scattering length per atom type " + symbol);
        }
    }
}

void write_neutron_lengths(std::ostream& out, const std::map<std::string, double>& lengths, std::size_t index) {
    if (lengths.empty()) {
        return;
    }
    if (lengths.size() > 99) {
        unsupported("too many FullProf neutron scattering overrides");
    }
    out << "! Additional scattering factors for Pattern# " << index << '\n';
    for (const auto& [symbol, length] : lengths) {
        out << symbol << ' ' << length / 10. << " 0 0\n";
    }
}

// FullProf keeps f' and f'' for a few tube lines only, so the PCR gives those EDI calculates with.
void add_xray_dispersion(std::map<std::string, std::array<double, 2>>& rows, const Structure& structure,
                         double wavelength) {
    for (const auto& site : structure.atom_sites) {
        const auto& type = site->type_symbol.value();
        if (const auto held = detail::fullprof_xray_scattering(type, wavelength)) {
            rows.emplace(ascii_lower(detail::fullprof_scattering_type(type)), std::array{held->real, held->imaginary});
        }
    }
}

void write_xray_dispersion(std::ostream& out, const std::map<std::string, std::array<double, 2>>& rows,
                           std::size_t index) {
    if (rows.empty()) {
        return;
    }
    if (rows.size() > 99) {
        unsupported("too many FullProf X-ray scattering types");
    }
    out << "! Additional scattering factors for Pattern# " << index << '\n';
    for (const auto& [symbol, shift] : rows) {
        out << std::format("{} {:.4f} {:.4f} 2\n", symbol, shift[0], shift[1]);
    }
}

const PrefOrient* texture_for(const Bank& bank, const Structure& structure) {
    for (const auto& row : bank.model->preferred_orientation) {
        if (row->structure_id.value() == structure.name.value()) {
            return row.get();
        }
    }
    return nullptr;
}

// FullProf takes an X-ray pattern with Ilo 0 for Bragg-Brentano, where SyCos moves a line by cos θ. EasyDiffraction's
// sample displacement follows cos 2θ, which is SyCos in FullProf's Debye-Scherrer geometry for X-rays, Ilo -2. That
// geometry takes the polarised fraction from Rpolarz and has no monochromator angle.
void choose_xray_geometry(Bank& bank, Codes& codes) {
    if (bank.job != 0 && bank.job != 2) return;
    const auto shift = codes.field(bank.model->instrument.calib_sample_displacement);
    if (shift.value == 0. && shift.code == 0.) return;
    if (bank.cthm != 0.) {
        if (bank.cthm != 1.) {
            unsupported(bank.model->name.value() +
                        ": FullProf cannot hold an X-ray sample displacement that follows cos 2θ beside a monochromator "
                        "angle");
        }
        bank.rpolarz = value(bank.model->instrument.setup_polarization_coefficient);
        bank.cthm = 0.;
        bank.intensity_scale = 1.;
    }
    bank.ilo = -2;
}

// FullProf's Wdt. A cut-off of 0 is the whole pattern here, but FullProf takes 0 for 3 widths at a constant wavelength
// and for one point per reflection in time of flight (fp2k 8.40), so a width that holds the whole peak is written. In
// time of flight fp2k gave NaN from 300 on.
double window(const Bank& bank, program_export::Notes& notes) {
    const double cutoff = bank.model->peak.cutoff_fwhm;
    if (cutoff > 0.) return bank.tof() ? detail::fullprof_tof_cutoff_from_native(cutoff) : cutoff;
    const double whole = bank.tof() ? 100. : 2000.;
    notes.converted.push_back(std::format(
        "{}: the profile cut-off of 0, each peak over the whole pattern, is written as Wdt {}, since FullProf would take "
        "0 for {}.",
        bank.model->name.value(), whole, bank.tof() ? "a single point of each peak" : "3 widths"));
    if (bank.tof()) {
        notes.differences.push_back(bank.model->name.value() + ": FullProf ends each peak at 100 widths, EasyDiffraction "
                                                               "calculates it over the whole pattern.");
    }
    return whole;
}

void write_setup(std::ostream& out, const Bank& bank, std::size_t index, program_export::Notes& notes) {
    const auto& experiment = *bank.model;
    const auto& instrument = experiment.instrument;
    if (bank.tof()) {
        out << "! Bkpos Wdt Iabscor for Pattern# " << index << '\n'
            << bank.origin << ' ' << window(bank, notes) << ' '
            << (experiment.absorption.abscor1 ? 2 : 0) << '\n';
    } else {
        out << "! Lambda1 Lambda2 Ratio Bkpos Wdt Cthm muR AsyLim Rpolarz 2nd-muR -> Patt# " << index << '\n'
            << value(instrument.setup_wavelength) << ' '
            << (value(instrument.setup_wavelength_2_to_1_ratio) > 0. ? value(instrument.setup_wavelength_2)
                                                                    : value(instrument.setup_wavelength))
            << ' ' << value(instrument.setup_wavelength_2_to_1_ratio) << ' ' << bank.origin << ' '
            << window(bank, notes) << ' ' << bank.cthm << ' ' << value(experiment.absorption.mu_r) << ' '
            << (experiment.peak.asym_beba_limit ? value(experiment.peak.asym_beba_limit)
                                               : 180.) << ' ' << bank.rpolarz << ' '
            << (value(instrument.setup_wavelength_2_to_1_ratio) > 0. ? value(experiment.absorption.mu_r) : 0.) << '\n';
    }
}

// The same Chebyshev series over the interval of the data. A term of the old interval gives terms of its own
// order and below, so a fit stays the same one when the free terms are the lowest ones. The other programs take all
// terms free or none (program_export's chebyshev_background); FullProf has a code for each.
void fit_chebyshev_to_data(std::vector<Field>& terms, const Bank& bank, const Codes& codes) {
    const auto& experiment = *bank.model;
    // set_background takes the interval only where both ends are given.
    const double low = experiment.background_x_min.value_or(bank.range_min);
    const double high = experiment.background_x_max.value_or(bank.range_max);
    const auto fixed = std::find_if(terms.begin(), terms.end(), [](const Field& term) { return term.code == 0.; });
    if (std::any_of(fixed, terms.end(), [](const Field& term) { return term.code != 0.; }) ||
        std::any_of(terms.begin(), terms.end(), [&](const Field& term) { return codes.linked(term); })) {
        unsupported(std::format("{}: FullProf takes the data's ends, {} to {}, for the interval of the Chebyshev "
                                "background, not {} to {}. Set the interval to the data's ends, or free its terms "
                                "from the lowest on without a gap and without a constraint",
                                experiment.name.value(), bank.range_min, bank.range_max, low, high));
    }
    // T_n(a t + b) in the T_k(t), with t from -1 to 1 over the data: T_n+1 = 2 (a t + b) T_n - T_n-1.
    const double width = high - low;
    const double a = (bank.range_max - bank.range_min) / width;
    const double b = (bank.range_max + bank.range_min - high - low) /
                     width;
    // Nba -5 has 24 terms.
    constexpr std::size_t most = 24;
    const std::size_t count = std::min(terms.size(), most);
    std::array<double, most> sums{};
    std::array<double, most> previous{};
    std::array<double, most> current{};
    current[0] = 1.;
    for (std::size_t n = 0; n < count; ++n) {
        std::array<double, most> next{};
        for (std::size_t k = 0; k <= n; ++k) {
            sums[k] += terms[n].value * current[k];
            const double twice = (n == 0 ? 1. : 2.) * current[k];
            next[k] += b * twice - previous[k];
            // t T_0 = T_1, and above it t T_k is the mean of T_k-1 and T_k+1
            const double beside = (k == 0 ? 1. : 0.5) * a * twice;
            if (k > 0) next[k - 1] += beside;
            if (k + 1 < most) next[k + 1] += beside;
        }
        previous = current;
        current = next;
    }
    for (std::size_t k = 0; k < count; ++k) {
        terms[k].value = sums[k];
    }
}

void write_background(std::ostream& out, const Bank& bank, Codes& codes, std::size_t index) {
    const auto& experiment = *bank.model;
    if (bank.nba >= 2) {
        out << "!2Theta/TOF/E(Kev) Background for Pattern# " << index << '\n';
        double previous = -std::numeric_limits<double>::infinity();
        for (const auto& point : experiment.background) {
            if (!std::isfinite(point->position.get()) || point->position.get() <= previous) {
                unsupported(experiment.name.value() + ": background points must be distinct and in increasing order");
            }
            previous = point->position.get();
            const auto intensity = codes.field(point->intensity);
            out << previous << ' ' << intensity.value << ' ' << codes.emitted_code(intensity) << '\n';
        }
        return;
    }
    const std::size_t terms = bank.nba == -5 ? 24U : bank.nba == -3 ? 12U : 6U;
    std::vector<Field> fields(terms, Field{0.});
    if (!experiment.background.empty()) {
        fields.front() = codes.field(experiment.background[0]->intensity);
    }
    for (const auto& term : experiment.background_terms) {
        if (term->order.get() < 0 || static_cast<std::size_t>(term->order.get()) >= fields.size()) {
            unsupported(experiment.name.value() + ": polynomial order exceeds FullProf's supported range");
        }
        fields[static_cast<std::size_t>(term->order.get())] = codes.field(term->coef);
    }
    if (bank.chebyshev_to_data) {
        fit_chebyshev_to_data(fields, bank, codes);
    }
    out << "! Background coefficients/codes for Pattern# " << index << '\n';
    for (std::size_t from = 0; from < fields.size(); from += 6) {
        const auto start = fields.begin() + static_cast<std::ptrdiff_t>(from);
        const std::vector<Field> row(start, start + 6);
        values(out, row);
        out << '\n';
        for (const auto& field : row) {
            out << ' ' << codes.emitted_code(field);
        }
        out << '\n';
    }
}

void write_calibration(std::ostream& out, const Bank& bank, Codes& codes, std::size_t index) {
    const auto& instrument = bank.model->instrument;
    const auto field = [&](const Field& phase) { out << ' ' << phase.value << ' ' << codes.emitted_code(phase); };
    if (bank.tof()) {
        // Beside a resolution file the pcr's Dtt1 and Dtt2 are the corrections FullProf adds to the file's.
        const bool file = bank.res != 0;
        // Npr 10's line has no Dtt_1overd pair, and its Dtt2 is 0: the crossover law is two straight lines (FullProf's
        // `gabriela.pcr` example; a ninth field there is read as the bank angle).
        const bool crossover = bank.npr == 10;
        out << (crossover ? "! Zero Code Dtt1 Code Dtt2 Code 2ThetaBank -> Patt# "
                          : "! Zero Code Dtt1 Code Dtt2 Code Dtt_1overd Code 2ThetaBank -> Patt# ")
            << index << '\n';
        field(codes.field(instrument.calib_d_to_tof_offset));
        if (file && crossover) {
            // FullProf 8.50 ignores a Res=6 file's epithermal Dtt1 (measured with fp2k): the pcr holds the whole value.
            field(codes.profile_sum(codes.field(instrument.correction_calib_d_to_tof_linear),
                                    codes.field(instrument.calib_d_to_tof_linear), "Dtt1"));
        } else {
            field(file ? codes.profile_correction(instrument.correction_calib_d_to_tof_linear,
                                                  instrument.calib_d_to_tof_linear, "Dtt1")
                       : codes.field(instrument.calib_d_to_tof_linear));
        }
        if (crossover) {
            field(Field{0.});
        } else {
            field(file ? codes.profile_correction(instrument.correction_calib_d_to_tof_quadratic,
                                                  instrument.calib_d_to_tof_quadratic, "Dtt2")
                       : codes.field(instrument.calib_d_to_tof_quadratic));
            field(file ? Field{0.} : codes.field(instrument.calib_d_to_tof_reciprocal));
        }
        out << ' ' << instrument.setup_twotheta_bank.value.get() << '\n';
        if (bank.npr == 10) {
            // LINE 16: the thermal line and the crossover; beside a resolution file all but Zerot are corrections.
            const auto term = [&](const OptionalParameter& correction, const OptionalParameter& own, const char* column) {
                return file ? codes.profile_correction(correction, own, column) : codes.field(own);
            };
            pair_rows(out, codes, "Zerot Dtt1t Dtt2t x-cross Width",
                      {codes.profile_sum(codes.field(instrument.calib_d_to_tof_thermal_offset),
                                        codes.field(instrument.correction_calib_d_to_tof_thermal_offset),
                                        "Zerot (thermal offset and its correction)"),
                       term(instrument.correction_calib_d_to_tof_thermal_linear, instrument.calib_d_to_tof_thermal_linear, "Dtt1t"),
                       term(instrument.correction_calib_d_to_tof_thermal_reciprocal,
                            instrument.calib_d_to_tof_thermal_reciprocal, "Dtt2t"),
                       term(instrument.correction_calib_crossover_position, instrument.calib_crossover_position, "x-cross"),
                       term(instrument.correction_calib_crossover_width, instrument.calib_crossover_width, "Width")});
        }
    } else {
        out << "! Zero Code SyCos Code SySin Code Lambda Code MORE -> Patt# " << index << '\n';
        field(codes.field(instrument.calib_twotheta_offset));
        field(codes.field(instrument.calib_sample_displacement));
        field(codes.field(instrument.calib_sample_transparency));
        field(bank.irf_owns_wavelength ? Field{value(instrument.setup_wavelength)}
                                                                             : codes.field(instrument.setup_wavelength));
        out << " 0\n";
    }
}

struct SizeModelLines {
    bool quadratic = false;       // FullProf's quadratic size (Str=2 or -1), its SZ lines in `quadratic_lines`
    std::string quadratic_lines;  // LINE 37 SZ1-SZ6
    int number = 0;
    Field lorentz{0.};  // CW LorSiz or TOF Ani-LSize for a platelet or needle
    std::string lines;  // LINE 36
};

// A phase's size coefficient of one label in a pattern, or null where the pattern has none.
const SizeCoefficient* size_coefficient(const Bank& bank, const Structure& structure, const std::string& label) {
    const auto key = datablock_key(structure.name.value(), "structure");
    for (const auto& row : bank.model->size_coefficients) {
        if (datablock_key(row->structure_id.value(), "structure") == key && row->label.value() == label) {
            return row.get();
        }
    }
    return nullptr;
}

// FullProf's quadratic size (Str=2) as LINE 37.
SizeModelLines quadratic_size_lines(const Bank& bank, const Structure& structure, const SampleBroadening& broadening,
                                    const std::string& where, Codes& codes) {
    SizeModelLines out;
    const auto key = datablock_key(structure.name.value(), "structure");
    // SZ1-SZ6 are the h², k², l², kl, hl, hk terms of the form the native coefficients make, the cross terms
    // halved as fp2k doubles them. A term that two free coefficients move cannot take one codeword.
    static const std::array<std::array<int, 3>, 6> kPowers{
        {{2, 0, 0}, {0, 2, 0}, {0, 0, 2}, {0, 1, 1}, {1, 0, 1}, {1, 1, 0}}};
    std::vector<std::string> labels;
    for (const auto& row : bank.model->size_coefficients) {
        if (datablock_key(row->structure_id.value(), "structure") == key) labels.push_back(row->label.value());
    }
    const auto native = detail::sample_broadening_size_labels(structure, broadening);
    std::array<Field, 6> fields{};
    std::array<const Parameter*, 6> moved_by{};
    for (std::size_t t = 0; t < native.size(); ++t) {
        const SizeCoefficient* row = size_coefficient(bank, structure, native[t]);
        if (row == nullptr) continue;
        std::vector<double> one(native.size(), 0.);
        one[t] = 1.;
        for (const auto& term : detail::engine_broadening_form(structure, 2, one)) {
            const auto at = std::find(kPowers.begin(), kPowers.end(), term.powers);
            if (at == kPowers.end() || term.coefficient == 0.) continue;
            const auto i = static_cast<std::size_t>(at - kPowers.begin());
            const double weight = term.coefficient / (i < 3 ? 1. : 2.);
            fields[i].value += weight * codes.scaled(row->value);
            const Field coded = codes.field(row->value, weight);
            if (coded.code == 0.) continue;
            if (moved_by[i] != nullptr && moved_by[i] != &row->value) {
                unsupported("FullProf's quadratic size term SZ" + std::to_string(i + 1) + " of " + where +
                            " would move with two free coefficients; it takes one codeword");
            }
            moved_by[i] = &row->value;
            fields[i].code = coded.code;
        }
    }
    for (const auto& label : labels) {
        if (std::find(native.begin(), native.end(), label) == native.end()) {
            unsupported(std::string("FullProf's quadratic size has no term ").append(label).append(" (").append(where).append(")"));
        }
    }
    std::ostringstream sz;
    sz.imbue(std::locale::classic());
    pair_rows(sz, codes, "SZ1 SZ2 SZ3 SZ4 SZ5 SZ6", std::vector<Field>(fields.begin(), fields.end()));
    out.quadratic = true;
    out.quadratic_lines = sz.str();
    return out;
}

// The axial size as Size-Model 1 (platelet) or -1 (needle): LorSiz is its width, LINE 36 its axis.
SizeModelLines axial_size_lines(const Bank& bank, const Structure& structure, const SampleBroadening& broadening,
                                Codes& codes) {
    SizeModelLines out;
    std::ostringstream lines;
    lines.imbue(std::locale::classic());
    out.number = broadening.axial_form.value() == "needle" ? -1 : 1;
    // FullProf scales SZ by ks like the harmonic coefficients, so p is SZ as written.
    const SizeCoefficient* p = size_coefficient(bank, structure, "p");
    if (p != nullptr) {
        out.lorentz = codes.field(p->value, 1.);
    }
    lines << "! Platelet-Needle vector (Size)\n"
          << broadening.axis_h.get() << ' ' << broadening.axis_k.get() << ' ' << broadening.axis_l.get()
          << '\n';
    out.lines = lines.str();
    return out;
}

// A monoclinic pair turns back into FullProf's frame (x along c*): exact when both terms or neither are free.
void turn_harmonic_pairs(std::map<std::string, Field>& values, const Structure& structure, const std::string& where) {
    double turn = 0.;
    try {
        turn = detail::fullprof_harmonic_turn(structure);
    } catch (const std::invalid_argument& error) {
        unsupported(std::string(error.what()) + " (" + where + ")");
    }
    for (auto& [name, plus] : values) {
        if (turn == 0. || name.back() != '+') continue;
        Field& minus = values[name.substr(0, name.size() - 1) + "-"];
        const auto ordinal = [](double code) { return std::floor(std::abs(code) / 10.); };
        if ((plus.code == 0.) != (minus.code == 0.) || (plus.code != 0. && ordinal(plus.code) == ordinal(minus.code))) {
            unsupported(std::string("FullProf turns ")
                            .append(name)
                            .append(" and its minus term together; free both independently or neither (")
                            .append(where)
                            .append(")"));
        }
        const double angle = (name[2] - '0') * turn;
        const double c = std::cos(angle), s = std::sin(angle);
        const double plus_value = c * plus.value + s * minus.value;
        minus.value = -s * plus.value + c * minus.value;
        plus.value = plus_value;
    }
}

// The harmonic size as the Size-Model 15-22 of the phase's Laue class, its coefficients on LINE 36.
SizeModelLines harmonic_size_lines(const Bank& bank, const Structure& structure, const std::string& where,
                                   Codes& codes) {
    SizeModelLines out;
    const auto key = datablock_key(structure.name.value(), "structure");
    std::ostringstream lines;
    lines.imbue(std::locale::classic());
    const std::string laue = detail::laue_class_name_of(structure);
    out.number = fullprof_broadening::harmonic_size_model(laue);
    if (out.number == 0) unsupported("FullProf has no size harmonics for the Laue class " + laue + " (" + where + ")");
    // fp2k applies the values in its own order (applied_harmonics) under the manual's headings.
    const auto headings = fullprof_broadening::harmonic_lines(out.number);
    const auto applied = fullprof_broadening::applied_harmonics(out.number);
    std::map<std::string, Field> values;
    std::vector<std::string> written;
    for (const auto& names : applied) {
        for (const auto& name : names) {
            const SizeCoefficient* row = size_coefficient(bank, structure, name);
            values[name] = row != nullptr ? codes.field(row->value) : Field{0.};
            written.push_back(name);
        }
    }
    turn_harmonic_pairs(values, structure, where);
    for (std::size_t line = 0; line < headings.size(); ++line) {
        std::vector<Field> fields;
        std::string header;
        for (std::size_t i = 0; i < headings[line].size(); ++i) {
            fields.push_back(values.at(applied[line][i]));
            header += (header.empty() ? "" : " ") + headings[line][i];
        }
        pair_rows(lines, codes, header, fields);
    }
    for (const auto& row : bank.model->size_coefficients) {
        if (datablock_key(row->structure_id.value(), "structure") == key &&
            std::find(written.begin(), written.end(), row->label.value()) == written.end() &&
            in_use(row->value)) {
            unsupported("FullProf's Size-Model " + std::to_string(out.number) + " has no harmonic " +
                        row->label.value() + " (" + where + ")");
        }
    }
    out.lines = lines.str();
    return out;
}

// A phase's size and strain models in FullProf's terms (ADR-0129): the harmonics as
// Size-Model 15-22 with their coefficients as read, the axial model as Size-Model 1 or -1 with
// LorSiz its width. Every other model is refused, naming it.
SizeModelLines size_model_lines(const Bank& bank, const Structure& structure, const SampleBroadening* broadening,
                                Codes& codes) {
    SizeModelLines out;
    if (broadening == nullptr) return out;
    const std::string where = "structure '" + structure.name.value() + "'";
    const std::string& model = broadening->size_model.value();
    if (!crysta::microstructure::has_own_model(model)) return out;  // the isotropic terms go with the profile
    // FullProf has a Uniaxial's platelet and needle; a spheroid is GSAS-II's. An Ellipsoid on FullProf's law is its
    // quadratic size, as the import reads it.
    const bool axial = model == "uniaxial" && broadening->axial_form.value() != "spheroid";
    const bool quadratic = model == "ellipsoid" && broadening->ellipsoid_basis.value() == "quadratic_hkl";
    if (model != "harmonic" && !axial && !quadratic) {
        unsupported("FullProf has no " + model + " size model (" + where + ")");
    }
    const auto& mixing = broadening->size_mixing;
    if (mixing.value.get() != 1. || mixing.free.get()) {
        unsupported("FullProf's anisotropic size is wholly Lorentzian; " + where + " has a size mixing");
    }
    if (quadratic) return quadratic_size_lines(bank, structure, *broadening, where, codes);
    if (axial) return axial_size_lines(bank, structure, *broadening, codes);
    return harmonic_size_lines(bank, structure, where, codes);
}

const SampleBroadening* broadening_of(const Bank& bank, const Structure& structure) {
    const SampleBroadening* found = nullptr;
    for (const auto& row : bank.model->sample_broadening) {
        if (datablock_key(row->structure_id.value(), "structure") == datablock_key(structure.name.value(), "structure")) {
            found = row.get();
        }
    }
    return found;
}

bool quadratic_in(const Bank& bank, const Structure& structure) {
    const SampleBroadening* row = broadening_of(bank, structure);
    return row != nullptr && row->size_model.value() == "ellipsoid" && row->ellipsoid_basis.value() == "quadratic_hkl";
}

bool stephens_in(const Bank& bank, const Structure& structure) {
    const SampleBroadening* row = broadening_of(bank, structure);
    return row != nullptr && row->strain_model.value() == "stephens";
}

struct StrainLines {
    int number = 0;     // Strain-Model on LINE 26
    std::string lines;  // LINE 37 and 38
};

// A phase's strain model in FullProf's terms: Stephens as Str=1 with its class's Strain-Model, each S_HKL the native
// coefficient it equals (FullProf's terms are crysta's native ones in these classes) over stephens_scale, and ξ as
// the Lorentzian strain coefficient. On time of flight FullProf reads the same lines in d* (measured with fp2k, as the
// import reads them); any other strain model is refused, naming it.
StrainLines strain_lines(const Bank& bank, const Structure& structure, const SampleBroadening* broadening,
                         Codes& codes) {
    StrainLines out;
    if (broadening == nullptr || !crysta::microstructure::has_own_model(broadening->strain_model.value())) {
        return out;  // the isotropic terms go with the profile
    }
    const std::string where = "structure '" + structure.name.value() + "'";
    if (broadening->strain_model.value() != "stephens") {
        unsupported("FullProf export of the " + broadening->strain_model.value() + " strain model of " + where);
    }
    const std::string laue = detail::laue_class_name_of(structure);
    const auto models = fullprof_broadening::stephens_models(laue);
    if (models.empty()) {
        unsupported("FullProf export of Stephens strain in the Laue class " + laue + " (" + where + ")");
    }
    const auto key = datablock_key(structure.name.value(), "structure");
    std::map<std::string, const StrainCoefficient*> native;
    for (const auto& row : bank.model->strain_coefficients) {
        if (datablock_key(row->structure_id.value(), "structure") == key) native.emplace(row->label.value(), row.get());
    }
    // The setting decides between the two monoclinic models: the one listing every coefficient that moves.
    const auto moves = [](const StrainCoefficient* row) { return in_use(row->value); };
    const fullprof_broadening::StephensModel* chosen = nullptr;
    std::string outside;
    for (const auto& model : models) {
        std::string missing;
        for (const auto& [label, row] : native) {
            bool listed = false;
            for (const auto& line : model.lines) listed = listed || std::find(line.begin(), line.end(), label) != line.end();
            if (!listed && moves(row) && missing.empty()) missing = label;
        }
        if (missing.empty()) {
            chosen = &model;
            break;
        }
        if (outside.empty()) outside = missing;
    }
    if (chosen == nullptr) {
        unsupported("FullProf's Stephens terms for the Laue class " + laue + " have no " + outside + " (" + where + ")");
    }
    out.number = chosen->number;
    std::ostringstream lines;
    lines.imbue(std::locale::classic());
    const double factor = 1. / fullprof_broadening::stephens_scale();
    for (const auto& line : chosen->lines) {
        std::vector<Field> fields;
        std::string header;
        for (const auto& label : line) {
            const auto row = native.find(label);
            fields.push_back(row != native.end() ? codes.field(row->second->value, factor) : Field{0.});
            header += (header.empty() ? "" : " ") + ("S_" + label.substr(1));
        }
        pair_rows(lines, codes, header, fields);
    }
    const Field xi = codes.field(broadening->strain_mixing);
    lines << "! Lorentzian strain coeff.+ code\n" << xi.value << ' ' << codes.emitted_code(xi) << '\n';
    out.lines = lines.str();
    return out;
}

void write_tof_widths(std::ostream& out, Codes& codes, const Bank& bank, const SizeModelLines& size,
                      const auto& peak_field, const auto& term) {
    const auto& peak = bank.model->peak;
    // FullProf adds the isotropic size and strain columns to the width rows (fp2k 8.50), so the rows carry the
    // instrument terms alone. Beside a resolution file the instrument terms are the file's, and the pcr's are their
    // corrections.
    const bool file = bank.res != 0;
    const auto instrument = [&](const OptionalParameter& correction, const Parameter& own, const char* column) {
        if (!file) return peak_field(own);
        if (peak.resolution_kind == "table") return peak_field(correction);
        return codes.profile_correction(peak_field(correction), peak_field(own), column);
    };
    pair_rows(out, codes, "Sigma-2 Sigma-1 Sigma-0 Sigma-Q Iso-GStrain Iso-GSize Ani-LSize Size-Model",
              {instrument(peak.correction_broad_gauss_sigma_2, peak.broad_gauss_sigma_2, "Sigma-2"),
               instrument(peak.correction_broad_gauss_sigma_1, peak.broad_gauss_sigma_1, "Sigma-1"),
               instrument(peak.correction_broad_gauss_sigma_0, peak.broad_gauss_sigma_0, "Sigma-0"), {0.},
               term(&SampleBroadening::broad_gauss_strain), term(&SampleBroadening::broad_gauss_size), size.lorentz},
              " " + std::to_string(size.number));
    pair_rows(out, codes, "Gamma-2 Gamma-1 Gamma-0 Iso-LorStrain Iso-LorSize",
              {instrument(peak.correction_broad_lorentz_gamma_2, peak.broad_lorentz_gamma_2, "Gamma-2"),
               instrument(peak.correction_broad_lorentz_gamma_1, peak.broad_lorentz_gamma_1, "Gamma-1"),
               instrument(peak.correction_broad_lorentz_gamma_0, peak.broad_lorentz_gamma_0, "Gamma-0"),
               term(&SampleBroadening::broad_lorentz_strain), term(&SampleBroadening::broad_lorentz_size)});
}

void write_cw_widths(std::ostream& out, Codes& codes, const Structure& structure, const Bank& bank,
                     const SizeModelLines& size, const detail::FixedPeakProfile& fixed_profile,
                     const auto& peak_field, const auto& term) {
    const auto& peak = bank.model->peak;
    // FullProf's pcr U and X carry the phase's strains (the same laws) and GauSiz its Gaussian size. Beside a
    // resolution file the instrument U, V, W, X, Y are in the `.irf` and the pcr's are the corrections.
    const bool file = bank.res != 0;
    const bool tch = bank.npr == 7;
    // FullProf's pcr has no constant Lorentzian width, so a Z no resolution file holds cannot be written.
    const auto z = peak_field(peak.broad_lorentz_z);
    if (!file && (z.value != 0. || z.code != 0. ||
                  (peak.broad_lorentz_z && peak.broad_lorentz_z->free.get() &&
                   !fixed_profile.contains(peak.broad_lorentz_z->spec->name)))) {
        unsupported("FullProf has no TCH Z term; the profile's Z is set or refined");
    }
    const auto instrument = [&](const OptionalParameter& correction, const OptionalParameter& own, const char* column,
                                bool matching_basis) {
        if (!file) return peak_field(own);
        return matching_basis ? codes.profile_correction(peak_field(correction), peak_field(own), column)
                              : peak_field(correction);
    };
    const bool gauss_matches = bank.res == 1 || bank.res == 2;
    const bool lorentz_matches = bank.res == 1;
    const auto moves = [](const Field& item) { return item.value != 0. || item.code != 0.; };
    const Field gauss_size = term(&SampleBroadening::broad_gauss_size);
    const Field gauss_strain = term(&SampleBroadening::broad_gauss_strain);
    const Field lorentz_size = term(&SampleBroadening::broad_lorentz_size);
    const Field lorentz_strain = term(&SampleBroadening::broad_lorentz_strain);
    if (!tch && (moves(gauss_size) || moves(gauss_strain) || moves(lorentz_size) || moves(lorentz_strain))) {
        unsupported("FullProf reads CW size and strain terms only with the TCH pseudo-Voigt profile (structure '" +
                    structure.name.value() + "')");
    }
    // Y also holds the isotropic Lorentzian size (the same law) where LorSiz cannot: a platelet or needle has its
    // width there, and beside a Res=4 table fp2k 8.50 does not draw LorSiz as Y/cosθ (measured 2026-12-05).
    const bool axial = size.number == 1 || size.number == -1;
    const bool size_in_y = file || axial;
    const auto u = tch ? codes.profile_sum(instrument(peak.correction_broad_gauss_u, peak.broad_gauss_u, "U", gauss_matches),
                                           gauss_strain, "U (instrument Gaussian width and sample Gaussian strain)")
                       : peak_field(peak.broad_gauss_u);
    const auto x = tch ? codes.profile_sum(instrument(peak.correction_broad_lorentz_x, peak.broad_lorentz_x, "X", lorentz_matches),
                                           lorentz_strain, "X (instrument Lorentzian width and sample Lorentzian strain)")
                       : peak.mixing_eta_1 ? peak_field(peak.mixing_eta_1) : peak_field(peak.broad_lorentz_x);
    const auto y = tch ? codes.profile_sum(instrument(peak.correction_broad_lorentz_y, peak.broad_lorentz_y, "Y", lorentz_matches),
                                           size_in_y ? lorentz_size : Field{0.},
                                           "Y (instrument Lorentzian width and sample Lorentzian size)")
                       : peak_field(peak.broad_lorentz_y);
    const std::vector<Field> widths{u, instrument(peak.correction_broad_gauss_v, peak.broad_gauss_v, "V", gauss_matches),
                                    instrument(peak.correction_broad_gauss_w, peak.broad_gauss_w, "W", gauss_matches), x, y,
                                    gauss_size, axial ? size.lorentz : size_in_y ? Field{0.} : lorentz_size};
    pair_rows(out, codes, "U V W X Y GauSiz LorSiz Size-Model", widths, " " + std::to_string(size.number));
}

void write_tof_rates(std::ostream& out, Codes& codes, const Bank& bank, const auto& peak_field) {
    const auto& peak = bank.model->peak;
    const bool file = bank.res != 0;
    // Npr 10's alph0..beta1 are the epithermal times, and LINE 31 the thermal ones.
    const auto rate = [&](const OptionalParameter& correction, const auto& own, const char* column) {
        if (bank.npr == 7) return Field{0.};
        if (!file) return peak_field(own);
        if (peak.resolution_kind == "table") return peak_field(correction);
        return codes.profile_correction(peak_field(correction), peak_field(own), column);
    };
    if (bank.npr == 10) {
        pair_rows(out, codes, "Pref1 Pref2 alph0 beta0 alph1 beta1 alphQ betaQ",
                  {{0.}, {0.}, rate(peak.correction_rise_time_epithermal_0, peak.rise_time_epithermal_0, "alph0"),
                   rate(peak.correction_decay_time_epithermal_0, peak.decay_time_epithermal_0, "beta0"),
                   rate(peak.correction_rise_time_epithermal_1, peak.rise_time_epithermal_1, "alph1"),
                   rate(peak.correction_decay_time_epithermal_1, peak.decay_time_epithermal_1, "beta1"), {0.}, {0.}});
        pair_rows(out, codes, "alph0t beta0t alph1t beta1t",
                  {rate(peak.correction_rise_time_thermal_0, peak.rise_time_thermal_0, "alpht0"),
                   rate(peak.correction_decay_time_thermal_0, peak.decay_time_thermal_0, "betat0"),
                   rate(peak.correction_rise_time_thermal_1, peak.rise_time_thermal_1, "alpht1"),
                   rate(peak.correction_decay_time_thermal_1, peak.decay_time_thermal_1, "betat1")});
    } else if (bank.npr == 13) {
        pair_rows(out, codes, "Pref1 Pref2 alph0 beta0 alph1 Kappa alphQ betaQ",
                  {{0.}, {0.}, rate(peak.correction_rise_alpha_0, peak.rise_alpha_0, "alph0"),
                   rate(peak.correction_decay_beta_0, peak.decay_beta_0, "beta0"),
                   rate(peak.correction_rise_alpha_1, peak.rise_alpha_1, "alph1"),
                   peak_field(peak.storage_kappa), {0.}, {0.}});
    } else {
        pair_rows(out, codes, "Pref1 Pref2 alph0 beta0 alph1 beta1 alphQ betaQ",
                  {{0.}, {0.}, rate(peak.correction_rise_alpha_0, peak.rise_alpha_0, "alph0"),
                   rate(peak.correction_decay_beta_0, peak.decay_beta_0, "beta0"),
                   rate(peak.correction_rise_alpha_1, peak.rise_alpha_1, "alph1"),
                   rate(peak.correction_decay_beta_1, peak.decay_beta_1, "beta1"), {0.}, {0.}});
    }
}

void write_cw_asymmetry(std::ostream& out, Codes& codes, const Bank& bank, const PrefOrient* texture,
                        const auto& peak_field) {
    const auto& peak = bank.model->peak;
    const auto low = codes.profile_pair(peak_field(peak.asym_beba_a0), peak_field(peak.asym_beba_b0), -1., 3., -1.);
    const auto high = codes.profile_pair(peak_field(peak.asym_beba_a1), peak_field(peak.asym_beba_b1), -1., 3., -1.);
    std::vector<Field> shape{texture ? codes.field(texture->march_r) : Field{bank.texture ? 1. : 0.},
                             texture ? codes.field(texture->march_random_fract) : Field{0.},
                             low[0], low[1], high[0], high[1]};
    if (bank.npr == 7) {
        // A law IRF has ASYM. A Res=4 table leaves both apertures to the PCR.
        const bool pcr_fcj = peak.type == "cwl_tch_pseudo_voigt_fcj" && (bank.res == 0 || bank.res == 4);
        const auto aperture_1 = pcr_fcj ? peak_field(peak.asym_fcj_1) : Field{0.};
        const auto aperture_2 = pcr_fcj ? peak_field(peak.asym_fcj_2) : Field{0.};
        if ((aperture_1.value == 0.) != (aperture_2.value == 0.)) {
            unsupported("FullProf interprets a single nonzero FCJ aperture as an equal-aperture model (S/L and D/L)");
        }
        shape.push_back(aperture_1);
        shape.push_back(aperture_2);
    }
    pair_rows(out, codes, "Pref1 Pref2 Asy1 Asy2 Asy3 Asy4 S_L D_L", shape);
}

void write_special_reflections(std::ostream& out, Codes& codes, const Bank& bank, const Structure& structure) {
    const auto rows = special_rows(bank, structure);
    if (rows.empty()) {
        return;
    }
    out << "! Special reflections:\n"
        << "! h k l nvk D-HG^2 Cod_D-HG^2 D-HL Cod_D-HL Shift Cod_Shift Del_alpha Code Del_beta Code\n";
    for (const auto& row : rows) {
        out << row.hkl[0] << ' ' << row.hkl[1] << ' ' << row.hkl[2] << " 0";
        for (const auto* parameter : {&row.terms->broad_gauss_sigma_0, &row.terms->broad_lorentz_gamma_0,
                                      &row.terms->calib_d_to_tof_offset}) {
            const Field term = codes.field(*parameter);
            values(out, {term});
            out << ' ' << codes.emitted_code(term);
        }
        out << " 0 0 0 0\n";
    }
}

void write_profile(std::ostream& out, Structure& structure, const Bank& bank, std::size_t index,
                   std::size_t phase, const LinkedStructure& link, Codes& codes) {
    const auto& peak = bank.model->peak;
    const auto* texture = texture_for(bank, structure);
    const auto field = [&codes](const auto& parameter) { return codes.field(parameter); };
    // The phase's own size and strain terms (ADR-0129); a phase without a broadening row has none.
    const SampleBroadening* broadening = broadening_of(bank, structure);
    const auto fixed_profile = detail::parse_fixed_peak_profile(link.fixed_peak_profile.get());
    const auto peak_field = [&](const auto& parameter) {
        const Parameter* coefficient = nullptr;
        if constexpr (std::is_same_v<std::decay_t<decltype(parameter)>, Parameter>) {
            coefficient = &parameter;
        } else if (parameter) {
            coefficient = &*parameter;
        }
        if (coefficient && coefficient->spec) {
            const auto held = fixed_profile.find(detail::fullprof_phase_peak_key(*coefficient->spec));
            if (held != fixed_profile.end()) {
                return Field{held->second};
            }
        }
        return field(parameter);
    };
    out << "!-------> Profile Parameters for Pattern # " << index << " ----> Phase # " << phase << '\n';
    const StrainLines strain = strain_lines(bank, structure, broadening, codes);
    // Extinc multiplies FullProf's own F squared, so it takes the units of the scale.
    const double intensity_units = detail::fullprof_powder_scale_in_native_units(structure);
    pair_rows(out, codes, bank.tof() ? "Scale Extinc Bov Str1 Str2 Str3 Strain-Model"
                             : "Scale Shape1 Bov Str1 Str2 Str3 Strain-Model",
              {codes.field(link.scale, bank.intensity_scale / intensity_units),
               bank.tof() ? codes.field(link.extinction, 1. / intensity_units) : peak_field(peak.mixing_eta_0),
               {0.}, {0.}, {0.}, {0.}},
              " " + std::to_string(strain.number));
    const auto term = [&](Parameter SampleBroadening::*member) {
        return broadening != nullptr ? field(broadening->*member) : Field{0.};
    };
    // The phase's anisotropic size model as FullProf's Size-Model and LINE 36 (ADR-0129).
    const SizeModelLines size = size_model_lines(bank, structure, broadening, codes);
    if (bank.tof()) {
        write_tof_widths(out, codes, bank, size, peak_field, term);
    } else {
        write_cw_widths(out, codes, structure, bank, size, fixed_profile, peak_field, term);
    }
    std::vector<Field> cell;
    for (const auto* parameter : structure.cell.parameters()) {
        cell.push_back(field(*parameter));
    }
    pair_rows(out, codes, "a b c alpha beta gamma", cell);
    if (bank.tof()) {
        write_tof_rates(out, codes, bank, peak_field);
        const auto absorption = field(bank.model->absorption.abscor1);
        out << "!Absorption correction parameters\n" << absorption.value << ' ' << codes.emitted_code(absorption)
            << " 0 0 ABS: ABSCOR1 ABSCOR2\n";
    } else {
        write_cw_asymmetry(out, codes, bank, texture, peak_field);
    }
    out << size.lines << strain.lines << size.quadratic_lines;
    write_special_reflections(out, codes, bank, structure);
}

void require_structure(const Structure& structure, bool atoms_needed = true) {
    if (!token_field(structure.name.value()) || (atoms_needed && structure.atom_sites.empty())) {
        unsupported(structure.name.value() + ": requires a named structure");
    }
}

struct MagneticAtomLabel {
    std::string pcr;
    std::string element;
    detail::FullProfIonDeclaration ion_declaration{};
};

MagneticAtomLabel magnetic_label(const Structure& structure, const AtomSite& site) {
    const auto factor = std::find_if(structure.magnetic_form_factors.begin(), structure.magnetic_form_factors.end(),
                                    [&](const auto& row) { return row->id.value() == site.type_symbol.value(); });
    std::string ion = crysta::magnetic_type_ion(site.type_symbol.value());
    if (factor != structure.magnetic_form_factors.end()) {
        if ((*factor)->approximation.value() != "j0") {
            unsupported("non-j0 magnetic form factor for " + site.type_symbol.value());
        }
        if (!(*factor)->ion.empty()) {
            ion = (*factor)->ion.value();
        }
    }
    if (ion.empty()) {
        unsupported("no magnetic form factor for " + site.type_symbol.value());
    }
    if (ion.back() == '+') {
        ion.pop_back();
    }
    if (ion.empty() || !std::isdigit(static_cast<unsigned char>(ion.back()))) {
        ion += '0';
    }
    const std::string element = ion.substr(0, ion.size() - 1);
    if (element.empty() || element.size() > 2 || !std::ranges::all_of(element, [](unsigned char c) {
            return std::isalpha(c);
        })) {
        unsupported("FullProf cannot write magnetic ion " + ion + " for " + site.type_symbol.value());
    }
    const auto declaration = factor == structure.magnetic_form_factors.end()
                                 ? detail::FullProfIonDeclaration::Omitted
                                 : (*factor)->ion.empty() ? detail::FullProfIonDeclaration::Defaulted
                                                          : detail::FullProfIonDeclaration::Explicit;
    for (char& c : ion) {
        c = ascii_upper(c);
    }
    const auto& radial = structure.magnetic->radial_coefficients;
    const auto held = std::find_if(radial.begin(), radial.end(),
                                   [&](const auto& row) { return row.first == site.type_symbol.value(); });
    if (held == radial.end()) {
        return {"M" + ion, element, declaration};
    }
    const auto expected = detail::fullprof_magnetic_radial("J" + ion);
    if (!expected || expected->values != held->second.values) {
        unsupported("custom magnetic form factor for " + site.type_symbol.value());
    }
    return {"J" + ion, element, declaration};
}

std::string fullprof_symbol(std::string group, const std::string& code, const std::string& name) {
    if (group.empty() || group.find_first_of("!#\r\n") != std::string::npos) {
        unsupported(name + ": missing or invalid Hermann–Mauguin symbol");
    }
    if (code == "r") {
        group += ":R";
    } else if (code.starts_with('1') || code.starts_with('2')) {
        const auto standard = detail::fullprof_default_space_group(group);
        if (!standard || standard->coord_system_code != code) {
            auto alternate = code;
            alternate.front() = '2';
            if (!code.starts_with('1') || !standard || standard->coord_system_code != alternate) {
                unsupported(name + ": FullProf origin choice " + code + " is unsupported for " + group);
            }
            group += ":1";
        }
    }
    return group;
}

void write_magnetic_group(std::ostream& out, const Structure& structure) {
    const auto& magnetic = structure.magnetic.get();
    const auto setting = held_magnetic_setting(structure);
    if (!bns_transform_consistent(magnetic)) {
        unsupported(structure.name.value() + ": FullProf magnetic export requires consistent BNS setting information");
    }
    const auto symmetry = detail::fullprof_magnetic_operators(structure);
    if (symmetry.operators.empty()) {
        unsupported(structure.name.value() + ": no FullProf magnetic symmetry operators");
    }
    const auto& group = magnetic.group.name_uni.empty() ? magnetic.group.name_bns : magnetic.group.name_uni;
    if (magnetic.group.number_bns.empty()) {
        out << "P1 <--Magnetic Space Group Symbol\n";
    } else {
        out << group << " number: " << magnetic.group.number_bns << " <--Magnetic Space Group Symbol\n";
    }
    out << "Transform to standard: " << setting << '\n';
    if (const auto parent = magnetic_parent_setting(structure)) {
        const auto name = fullprof_symbol(parent->name_h_m, parent->coord_system_code,
                                         structure.name.value());
        out << "Parent Space Group: " << name << " IT_number: " << parent->it_number << '\n';
    }
    if (!magnetic.parent.child_transform_pp_abc.empty()) {
        out << "Transform from Parent: " << magnetic.parent.child_transform_pp_abc << '\n';
    }
    if (!magnetic.parent.transform_pp_abc.empty()) {
        out << "! " << detail::fullprof_parent_transform_marker
            << std::quoted(magnetic.parent.transform_pp_abc) << '\n';
    }
    const std::string_view record = magnetic.parent.reference_structure;
    if (!record.empty()) {
        for (std::size_t start = 0;;) {
            const std::size_t end = record.find('\n', start);
            out << "! " << detail::fullprof_parent_record_marker
                << std::quoted(record.substr(start, end - start)) << '\n';
            if (end == record.npos) {
                break;
            }
            start = end + 1;
        }
    }
    // The exported magnetic cell already contains the order. FullProf's Nvk stays zero.
    for (const auto& [id, wave] : magnetic.propagation_vectors) {
        out << "! " << detail::fullprof_wave_marker << std::quoted(id) << ' ' << std::quoted(wave) << '\n';
    }
    out << "! Nsym Cen N_Clat N_Ant\n" << symmetry.operators.size() << ' '
        << (symmetry.centrosymmetric ? 2 : 1) << ' ' << symmetry.centerings.size() << ' '
        << symmetry.anti_centerings.size() << '\n';
    const auto write_centerings = [&](const auto& centerings, std::string_view heading) {
        if (!centerings.empty()) {
            out << heading << '\n';
        }
        for (const auto& shift : centerings) {
            out << shift[0] << ' ' << shift[1] << ' ' << shift[2] << '\n';
        }
    };
    write_centerings(symmetry.centerings, "! Centring vectors");
    write_centerings(symmetry.anti_centerings, "! Anti-Centring vectors");
    out << "! Symmetry operators\n";
    for (std::size_t i = 0; i < symmetry.operators.size(); ++i) {
        out << i + 1 << ' ' << symmetry.operators[i] << '\n';
    }
}

void write_atoms(std::ostream& out, Structure& structure, Codes& codes, bool magnetic = false, bool atoms = true) {
    if (magnetic) {
        write_magnetic_group(out, structure);
        out << "!Atom Typ Mag Vek X Y Z Biso Occ N_type Spc/Fftype\n";
    } else {
        const std::string group = fullprof_symbol(structure.space_group.name_h_m.value(),
                                                  structure.space_group.coord_system_code.value(),
                                                  structure.name.value());
        out << group << " <--Space group symbol\n!Atom Typ X Y Z Biso Occ In Fin N_t Spc /Codes\n";
    }
    if (!atoms) {
        return;
    }

    for (const auto& site : structure.atom_sites) {
        const auto label = site->id.value();
        const std::string& native_type = site->type_symbol.value();
        auto type = detail::fullprof_scattering_type(native_type);
        const auto adp = site->adp_type.value();
        const auto moment = std::find_if(structure.atom_site_moment.begin(), structure.atom_site_moment.end(),
                                         [&](const auto& row) { return row->id.value() == label; });
        const bool moment_present = magnetic && moment != structure.atom_site_moment.end();
        std::optional<MagneticAtomLabel> magnetic_type;
        if (moment_present) {
            magnetic_type = magnetic_label(structure, *site);
            type = magnetic_type->pcr;
        }
        if (!token_field(label) || label.size() > 6 || !token_field(type) || !token_field(native_type) ||
            (adp != "Biso" && adp != "Uiso" && adp != "beta")) {
            unsupported(structure.name.value() + ": unsupported atom label, scattering type or ADP for " + label);
        }
        const auto geometry = detail::fullprof_site_geometry(structure, *site);
        if (geometry.site_multiplicity <= 0 || geometry.general_multiplicity <= 0) {
            unsupported(structure.name.value() + ": cannot establish site multiplicity for " + label);
        }
        const bool tensor = adp == "beta";
        const std::vector<Field> row{codes.field(site->fract_x), codes.field(site->fract_y), codes.field(site->fract_z),
                                     tensor ? Field{0.} : codes.field(site->adp_iso, adp == "Uiso" ? 8. * std::numbers::pi * std::numbers::pi : 1.),
                                     codes.field(site->occupancy, static_cast<double>(geometry.site_multiplicity) / geometry.general_multiplicity)};
        out << label << ' ' << type;
        if (magnetic) {
            out << (moment_present ? " 1 0" : " 0 0");
        }
        values(out, row);
        if (magnetic) {
            out << ' ' << static_cast<int>(moment_present) + 2 * static_cast<int>(tensor) << " 0";
            if (magnetic_type && (native_type != magnetic_type->element ||
                                  magnetic_type->ion_declaration != detail::FullProfIonDeclaration::Explicit)) {
                out << " ! " << detail::fullprof_native_type_marker << std::quoted(native_type);
                if (magnetic_type->ion_declaration == detail::FullProfIonDeclaration::Omitted) {
                    out << " default";
                } else if (magnetic_type->ion_declaration == detail::FullProfIonDeclaration::Defaulted) {
                    out << " default-ion";
                }
            }
            out << '\n';
        } else {
            out << " 0 0 " << (tensor ? 2 : 0) << " 0\n";
        }
        for (const auto& field : row) {
            out << ' ' << codes.emitted_code(field);
        }
        out << '\n';
        if (moment_present) {
            std::vector<Field> fields;
            for (const auto* parameter : (*moment)->parameters()) {
                fields.push_back(codes.field(*parameter));
            }
            fields.resize(7, Field{0.});
            pair_rows(out, codes, "Rx Ry Rz Ix Iy Iz MagPh", fields);
        }
        if (tensor) {
            const auto found = std::find_if(structure.atom_site_aniso.begin(), structure.atom_site_aniso.end(),
                                            [&](const auto& candidate) { return candidate->id.value() == label; });
            if (found == structure.atom_site_aniso.end()) {
                unsupported("missing beta tensor for " + label);
            }
            std::vector<Field> beta;
            for (const auto* parameter : (*found)->parameters()) {
                beta.push_back(codes.field(*parameter));
            }
            pair_rows(out, codes, "beta11 beta22 beta33 beta12 beta13 beta23", beta);
        }
    }
}

// A magnetic Le Bail phase's reflections in one bank, from the magnetic group as crysta lists them (edi ADR-0114 §9):
// FullProf's profile matching generates reflections from an ordinary space group only, which drops magnetic
// reflections that group forbids, so they are written to the phase's reflection file for the pattern (Irf=1,
// CODFIL<phase>_<pattern>.hkl in the multi-pattern format) with one line and multiplicity per Laue orbit, as crysta
// keeps one total intensity per orbit. Read from the bank's calculated `_refln` rows of the structure.
void write_reflection_list(const fs::path& path, const Structure& structure, const Bank& bank) {
    const std::string key = datablock_key(structure.name, "structure");
    std::map<std::array<int, 3>, double> d_of;
    const PowderReflnDataBase& refln = bank.model->refln;
    for (std::size_t row = 0; row < refln.size(); ++row) {
        if (datablock_key(refln.structure_id[row], "structure") == key) {
            d_of.emplace(std::array<int, 3>{refln.index_h[row], refln.index_k[row], refln.index_l[row]},
                         refln.d_spacing[row]);
        }
    }
    if (d_of.empty()) {
        unsupported(structure.name.value() + ": no reflections of the magnetic Le Bail structure in the range of " +
                    bank.model->name.value());
    }
    std::vector<std::pair<double, std::array<int, 3>>> ordered;
    ordered.reserve(d_of.size());
    for (const auto& [hkl, d] : d_of) {
        ordered.emplace_back(d, hkl);
    }
    std::sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b) {
        return a.first != b.first ? a.first > b.first : a.second < b.second;
    });
    std::vector<std::array<int, 3>> hkls;
    hkls.reserve(ordered.size());
    for (const auto& [d, hkl] : ordered) {
        hkls.push_back(hkl);
    }
    const std::vector<int> multiplicities = detail::fullprof_orbit_multiplicities(structure, hkls);
    std::ofstream out(path);
    if (!out) {
        unsupported("cannot write " + path.string());
    }
    out.imbue(std::locale::classic());
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out << title_text(structure.name.value()) << ": reflections of the magnetic group, exported by EasyDiffraction\n"
        << "! h k l mult\n";
    for (std::size_t i = 0; i < hkls.size(); ++i) {
        out << hkls[i][0] << ' ' << hkls[i][1] << ' ' << hkls[i][2] << ' ' << multiplicities[i] << '\n';
    }
    out.close();
}

// The phase's link in each pattern, null where the pattern does not have the phase.
std::vector<const LinkedStructure*> phase_links(const std::vector<Bank>& banks, const Structure& structure, bool magnetic,
                                                bool listed) {
    std::vector<const LinkedStructure*> links;
    for (const auto& bank : banks) {
        const auto* link = link_for(bank, structure);
        if (link && magnetic && !listed && (bank.job == 0 || bank.job == 2)) {
            unsupported("FullProf magnetic export requires a neutron experiment");
        }
        links.push_back(link);
    }
    if (std::none_of(links.begin(), links.end(), [](const auto* link) { return link != nullptr; })) {
        unsupported(structure.name.value() + ": phase is unused");
    }
    return links;
}

// Str is one per phase: Stephens strain in every pattern it contributes to, or in none.
// So is its quadratic size.
int strain_and_size_flag(const std::vector<Bank>& banks, const Structure& structure,
                         const std::vector<const LinkedStructure*>& links) {
    std::size_t stephens_patterns = 0, quadratic_patterns = 0, patterns = 0;
    for (std::size_t i = 0; i < banks.size(); ++i) {
        if (!links[i]) continue;
        ++patterns;
        if (stephens_in(banks[i], structure)) ++stephens_patterns;
        if (quadratic_in(banks[i], structure)) ++quadratic_patterns;
    }
    if (stephens_patterns != 0 && stephens_patterns != patterns) {
        unsupported(structure.name.value() + ": FullProf needs Stephens strain in every pattern of a phase, or in none");
    }
    if (quadratic_patterns != 0 && quadratic_patterns != patterns) {
        unsupported(structure.name.value() +
                    ": FullProf needs the quadratic size in every pattern of a phase, or in none");
    }
    const bool stephens = stephens_patterns != 0;
    const bool quadratic = quadratic_patterns != 0;
    return stephens && quadratic ? -1 : stephens ? 1 : quadratic ? 2 : 0;
}

// The options and the preferred orientation of the phase in each pattern it contributes to.
void write_phase_patterns(std::ostream& out, const Structure& structure, const std::vector<Bank>& banks,
                          const std::vector<const LinkedStructure*>& links, bool listed) {
    for (std::size_t i = 0; i < banks.size(); ++i) {
        if (!links[i]) {
            continue;
        }
        const auto& bank = banks[i];
        const auto* texture = texture_for(bank, structure);
        out << "!Irf Npr Jtyp Nsp_Ref Ph_Shift for Pattern# " << i + 1 << '\n' << (listed ? 1 : 0) << ' ' << bank.npr
            << ' ' << (bank.tof() ? -1 : bank.job) << ' ' << special_rows(bank, structure).size() << " 0\n"
            << "! Pr1 Pr2 Pr3 Brind Rmua Rmub Rmuc for Pattern# " << i + 1 << '\n';
        if (texture) {
            out << texture->index_h.get() << ' ' << texture->index_k.get() << ' ' << texture->index_l.get();
        } else {
            out << "0 0 1";
        }
        out << " 1 0 0 0\n";
    }
}

void write_phase(std::ostream& out, Structure& structure, const std::vector<Bank>& banks, std::size_t number,
                 Codes& codes, const fs::path& folder) {
    // FullProf's profile matching with a constant scale (Jbt=2) is Le Bail; it needs no atoms, and
    // the atoms a structure has give its first cycle's intensities. FullProf has no Pawley mode.
    const std::string method = calc_method_token(structure);
    if (method == "pawley") {
        unsupported(structure.name.value() + ": FullProf has no Pawley mode");
    }
    const bool le_bail = method == "le_bail";
    require_structure(structure, !le_bail);
    const bool magnetic = structure_magnetic(structure);
    // A magnetic Le Bail phase is profile matching over its reflection list, without atoms: their moments have no
    // place in a Jbt=2 phase, and atoms alone would start every magnetic reflection at zero.
    const bool listed = le_bail && magnetic;
    const std::vector<const LinkedStructure*> links = phase_links(banks, structure, magnetic, listed);
    const int str = strain_and_size_flag(banks, structure, links);
    for (std::size_t i = 0; listed && i < banks.size(); ++i) {
        if (links[i]) {
            write_reflection_list(folder / std::format("project{}_{}.hkl", number, i + 1), structure, banks[i]);
        }
    }
    out << "!-------------------------------------------------------------------------------\n"
        << "! Data for PHASE number: " << number << '\n'
        << "!-------------------------------------------------------------------------------\n"
        << structure.name.value() << (magnetic_only(structure) && !listed ? " mag_only" : "")
        << d_limits(links) << '\n'
        << "!Nat Dis Ang Jbt Isy Str Furth ATZ Nvk More\n"
        << (listed ? 0 : structure.atom_sites.size())
        << (le_bail ? " 0 0 2 0 " : magnetic ? " 0 0 10 2 " : " 0 0 0 0 ") << str << " 0 0 0 0\n"
        << "!Contributions (0/1) of this phase to the patterns\n";
    for (const auto* link : links) {
        out << (link ? " 1" : " 0");
    }
    out << '\n';
    write_phase_patterns(out, structure, banks, links, listed);
    write_atoms(out, structure, codes, magnetic && !listed, !listed);
    if (listed) {
        // The family space group alone cannot say which reflections the magnetic group adds, so
        // the group follows as comment lines: FullProf skips them and the import rebuilds the
        // structure from them.
        std::ostringstream group;
        group.imbue(std::locale::classic());
        write_magnetic_group(group, structure);
        std::istringstream lines(group.str());
        for (std::string line; std::getline(lines, line);) {
            out << '!' << detail::fullprof_listed_group_marker << ' ' << line << '\n';
        }
    }
    for (std::size_t i = 0; i < banks.size(); ++i) {
        if (links[i]) {
            write_profile(out, structure, banks[i], i + 1, number, *links[i], codes);
        }
    }
}

std::ofstream output_file(const fs::path& path) {
    // Binary, so a line ends in LF on every platform, as crysta writes the project's files.
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        unsupported("cannot write " + path.string());
    }
    out.imbue(std::locale::classic());
    out << std::setprecision(std::numeric_limits<double>::max_digits10);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    return out;
}

// The excluded regions that hold a channel. One that holds none leaves nothing out and is not written: FullProf gives an
// edge between two channels to the one before it, so it would leave that one out.
std::vector<std::pair<double, double>> written_exclusions(const Bank& bank) {
    const auto& axis = bank.data().axis();
    std::vector<std::pair<double, double>> written;
    for (const auto& [start, end] : excluded_region_ranges(bank.model->excluded_regions)) {
        const auto [first, last] = std::minmax(start, end);
        const auto channel = std::lower_bound(axis.begin(), axis.end(), first);
        if (channel != axis.end() && *channel <= last) {
            written.emplace_back(first, last);
        }
    }
    return written;
}

void write_data(const Bank& bank, const fs::path& folder) {
    auto out = output_file(folder / bank.file);
    const auto& data = bank.data();
    const auto& x = data.axis();
    // XYDATA has six lines before its points; with fewer, FullProf takes the first point for one.
    out << "XYDATA " << title_text(bank.model->name.value())
        << "\n! Exported by EasyDiffraction\n! X Y sigma\n!\nINTER 1 1 0 0\nTEMP 0\n";
    // A simulated pattern has no measurement: its grid carries zeros with unit sigma.
    const bool simulated = bank.simulation();
    const std::vector<double> sigma = program_export::written_sigma(x, *bank.model);
    for (std::size_t i = 0; i < x.size(); ++i) {
        out << x[i] << ' ' << (simulated ? 0. : data.intensity_meas.get()[i]) << ' '
            << (simulated ? 1. : sigma[i]) << '\n';
    }
    out.close();
}

constexpr std::array extinction_fields{&ExtinctionBase::coefficient_11, &ExtinctionBase::coefficient_22,
    &ExtinctionBase::coefficient_33, &ExtinctionBase::coefficient_12, &ExtinctionBase::coefficient_13,
    &ExtinctionBase::coefficient_23};

// One FullProf file holds datasets that agree with the first in all but their reflections and scale.
void check_single_crystal_dataset(const BraggPdExperiment& exp, const BraggPdExperiment& first,
                                  const Structure& structure) {
    const bool tof = first.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT;
    const bool xray = first.experiment_type.effective_radiation_probe() == RadiationProbeEnum::XRAY;
    const auto wavelength = value(first.instrument.setup_wavelength);
    const auto threshold = first.reflns_threshold_sigma.value_or(0.);
    const auto extinction_type = first.extinction.type.value_or("none");
    if (exp.experiment_type.effective_sample_form() != SampleFormEnum::SINGLE_CRYSTAL ||
        exp.effective_beam_mode() != first.effective_beam_mode() ||
        exp.experiment_type.effective_radiation_probe() != first.experiment_type.effective_radiation_probe() ||
        value(exp.instrument.setup_wavelength) != wavelength || exp.extinction.type.value_or("none") != extinction_type ||
        !exp.reflections || !exp.reflections->rectangular() || exp.reflections->size() == 0 ||
        exp.reflections->wavelength.empty() == tof ||
        !exp.excluded_regions.empty() || !exp.excluded_reflections.empty() ||
        exp.reflns_threshold_sigma.value_or(0.) != threshold || exp.reflns_merge.value_or("none") != "none" ||
        exp.reflns_absences.value_or("include") != "include" || exp.dataset_weight != first.dataset_weight) {
        unsupported("single-crystal datasets must share geometry, wavelength, weighting and extinction law");
    }
    if ((!xray && exp.neutron_scattering_length.value_or("sears1992") != "sears1992") ||
        (xray && (exp.xray_form_factor.value_or("") != "it1992" || exp.xray_dispersion.value_or("") != "sasaki1989")) ||
        exp.linked_structures.size() != 1 || !exp.linked_structure().enabled.get() ||
        datablock_key(exp.linked_structure().structure_id.value(), "structure") !=
            datablock_key(structure.name.value(), "structure")) {
        unsupported("single-crystal export requires one enabled phase with standard scattering factors");
    }
}

std::vector<Field> shared_extinction(const Project& project, Codes& codes, bool isotropic, bool anisotropic) {
    const auto& first = *project.experiments[0];
    const auto common_extinction = [&](auto field) {
        const auto common = codes.field(first.extinction.*field);
        for (const auto& exp : project.experiments) {
            const auto other = codes.field(exp->extinction.*field);
            if (other.value != common.value || other.code != common.code) {
                unsupported("FullProf INT datasets share one extinction coefficient tensor");
            }
        }
        return common;
    };
    std::vector<Field> extinction;
    if (isotropic) {
        extinction.push_back(common_extinction(&ExtinctionBase::coefficient));
    } else if (anisotropic) {
        for (const auto field : extinction_fields) {
            extinction.push_back(common_extinction(field));
        }
    }
    extinction.resize(7, Field{0.});
    return extinction;
}

void write_single_crystal_options(std::ostream& out, const Project& project, const Codes& codes, int job,
                                  std::size_t scattering_factors) {
    out << "COMM " << title_text(project.metadata.title.empty() ? project.metadata.name : project.metadata.title)
        << "\n! Files => DAT-file: project.int, PCR-file: project\n"
        << "!Job Npr Nph Nba Nex Nsc Nor Dum Iwg Ilo Ias Res Ste Nre Cry Uni Cor Opt Aut\n"
        << job << " 0 1 0 0 " << scattering_factors << " 0 0 0 0 0 0 0 0 1 0 0 0 1\n"
        << "!Ipr Ppl Ioc Mat Pcr Ls1 Ls2 Ls3 NLI Prf Ins Rpa Sym Hkl Fou Sho Ana\n"
        << "0 0 1 0 2 0 4 0 0 1 0 0 0 0 0 0 0\n"
        << "!NCY Eps R_at R_an R_pr R_gl Thmin Step Thmax PSD Sent0\n"
        << (codes.count() == 0 ? 1 : std::max(1, project.minimizer_max_iterations))
        << " 0.05 0.2 0.2 0.2 0.2 0 0.1 89.9 0 0\n";
}

void write_reflections(const Project& project, const fs::path& folder, bool tof, double wavelength) {
    const auto& first = *project.experiments[0];
    auto data = output_file(folder / "project.int");
    data << title_text(first.name.value()) << (tof ? "\n(3i4,2f20.8,i4,4f16.8)\n" : "\n(3i4,2f20.8,i4,3f8.0)\n")
         << (tof ? 0. : wavelength) << " 0 0\n";
    data << std::fixed << std::setprecision(8);
    for (std::size_t dataset = 0; dataset < project.experiments.size(); ++dataset) {
        const auto& reflections = project.experiments[dataset]->reflections;
        if (!reflections) unsupported("experiment " + project.experiments[dataset]->name.value() + " has no reflections");
        const auto& rows = *reflections;
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const auto h = rows.index_h.get()[i];
            const auto k = rows.index_k.get()[i];
            const auto l = rows.index_l.get()[i];
            const double y = rows.intensity_meas.get()[i];
            const double sigma = rows.intensity_meas_su.get()[i];
            if (h < -999 || h > 9999 || k < -999 || k > 9999 || l < -999 || l > 9999 ||
                !std::isfinite(y) || std::abs(y) >= 1.e9 || !std::isfinite(sigma) || sigma < 1.e-8 || sigma >= 1.e9) {
                unsupported("single-crystal observation exceeds the FullProf INT record precision or width");
            }
            data << std::setw(4) << h << std::setw(4) << k << std::setw(4) << l
                 << std::setw(20) << y << std::setw(20) << sigma << std::setw(4) << dataset + 1;
            if (tof) {
                const auto lambda = rows.wavelength.get()[i];
                if (!std::isfinite(lambda) || lambda < 1.e-8 || lambda > 1.e4) {
                    unsupported("TOF reflection wavelength exceeds the FullProf INT record precision or width");
                }
                // These auxiliary angles are not used by the supported nuclear F-squared laws.
                data << std::setw(16) << lambda << std::setw(16) << 0. << std::setw(16) << 0. << std::setw(16) << 0.;
            }
            data << '\n';
        }
    }
    data.close();
}

void write_single_crystal(Project& project, const fs::path& folder, Codes& codes) {
    if (project.experiments.size() > 6 || project.structures.size() != 1) {
        unsupported("one FullProf INT file requires one structure and at most six datasets");
    }
    auto& structure = *project.structures[0];
    const auto& first = *project.experiments[0];
    if (extracts_intensities(structure)) {
        unsupported(structure.name.value() + ": Le Bail and Pawley need a powder pattern");
    }
    require_structure(structure);
    const bool magnetic = structure_magnetic(structure);
    const bool tof = first.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT;
    const bool xray = first.experiment_type.effective_radiation_probe() == RadiationProbeEnum::XRAY;
    const auto wavelength = value(first.instrument.setup_wavelength);
    const auto threshold = first.reflns_threshold_sigma.value_or(0.);
    const auto extinction_type = first.extinction.type.value_or("none");
    const bool anisotropic = extinction_type == "larson-anisotropic";
    const bool isotropic = extinction_type == "larson-isotropic";
    if ((tof && xray) || (magnetic && xray) || (!tof && (!std::isfinite(wavelength) || wavelength <= 0.)) ||
        (!anisotropic && !isotropic && extinction_type != "none")) {
        unsupported("single-crystal wavelength, probe or extinction law");
    }
    std::vector<Field> scales;
    for (const auto& held : project.experiments) {
        const auto& exp = *held;
        check_single_crystal_dataset(exp, first, structure);
        scales.push_back(codes.field(exp.linked_structure().scale));
    }
    scales.resize(6, Field{0.});
    std::map<std::string, double> neutron_lengths;
    if (!xray && needs_neutron_lengths(structure)) {
        add_neutron_lengths(neutron_lengths, structure);
    }
    std::map<std::string, std::array<double, 2>> xray_dispersion;
    if (xray) {
        add_xray_dispersion(xray_dispersion, structure, wavelength);
    }
    const std::vector<Field> extinction = shared_extinction(project, codes, isotropic, anisotropic);
    const int job = tof ? -1 : xray ? 0 : 1;
    auto out = output_file(folder / "project.pcr");
    write_single_crystal_options(out, project, codes, job, neutron_lengths.size() + xray_dispersion.size());
    write_neutron_lengths(out, neutron_lengths, 1);
    write_xray_dispersion(out, xray_dispersion, 1);
    out << codes.count() << " !Number of refined parameters\n"
        << "!-------------------------------------------------------------------------------\n"
        << "! Data for PHASE number: 1\n"
        << "!-------------------------------------------------------------------------------\n"
        << structure.name.value() << (magnetic_only(structure) ? " mag_only\n" : "\n")
        << "!Nat Dis Ang Pr1 Pr2 Pr3 Jbt Irf Isy Str Furth ATZ Nvk Npr More\n"
        << structure.atom_sites.size()
        << (magnetic ? " 0 0 0 0 1 10 4 2 0 0 0 0 0 1\n" : " 0 0 0 0 1 0 4 0 0 0 0 0 0 1\n")
        << "!Jvi Jdi Hel Sol Mom Ter Brind RMua RMub RMuc Jtyp Nsp_Ref Ph_Shift N_Domains\n"
        << "0 0 0 0 0 0 1 " << first.dataset_weight << ' ' << threshold << " 0 " << job << " 0 0 0\n";
    write_atoms(out, structure, codes, magnetic);
    out << "!-------> Scale, Extinction and Cell Parameters for Pattern # 1\n";
    pair_rows(out, codes, "Sc1 Sc2 Sc3 Sc4 Sc5 Sc6", scales);
    pair_rows(out, codes, "Ext1 Ext2 Ext3 Ext4 Ext5 Ext6 Ext7 Ext-Model", extinction, anisotropic ? " 4" : " 1");
    std::vector<Field> cell;
    for (const auto* parameter : structure.cell.parameters()) {
        cell.push_back(codes.field(*parameter));
    }
    pair_rows(out, codes, "a b c alpha beta gamma", cell);
    pair_rows(out, codes, "x-Lambda/2 optional terms", {{0.}, {0.}, {0.}, {0.}, {0.}});
    out << "! 2Th1/TOF1 2Th2/TOF2 Pattern to plot\n0 89.9 1\n";
    codes.check_written();
    out.close();

    write_reflections(project, folder, tof, wavelength);
}

std::vector<Bank> powder_banks(const Project& project, Codes& codes) {
    std::vector<Bank> banks;
    for (const auto& experiment : project.experiments) {
        auto bank = bank_for(*experiment, banks.size() + 1);
        if (bank.job != 0 && bank.job != 2 &&
            std::any_of(project.structures.begin(), project.structures.end(), [&](const auto& phase) {
                return link_for(bank, *phase) && needs_neutron_lengths(*phase);
            })) {
            for (const auto& phase : project.structures) {
                if (link_for(bank, *phase)) {
                    add_neutron_lengths(bank.neutron_lengths, *phase);
                }
            }
        }
        if (bank.job == 0 || bank.job == 2) {
            for (const auto& phase : project.structures) {
                if (link_for(bank, *phase)) {
                    add_xray_dispersion(bank.xray_dispersion, *phase,
                                        value(bank.model->instrument.setup_wavelength));
                }
            }
        }
        choose_xray_geometry(bank, codes);
        banks.push_back(std::move(bank));
    }
    return banks;
}

// The title and the lines that count the patterns, weight them and give each one its options.
void write_pattern_options(std::ostream& out, const Project& project, const std::vector<Bank>& banks) {
    out << "COMM " << title_text(project.metadata.title.empty() ? project.metadata.name : project.metadata.title)
        << "\nNPATT " << banks.size();
    for (const auto& bank : banks) {
        if (std::none_of(project.structures.begin(), project.structures.end(),
                         [&](const auto& structure) { return link_for(bank, *structure); })) {
            unsupported(bank.model->name.value() + ": no enabled phase");
        }
        out << " 1";
    }
    out << "\nW_PAT";
    for (const auto& bank : banks) {
        out << ' ' << bank.model->dataset_weight;
    }
    out << "\n!Nph Dum Ias Nre Cry Opt Aut\n" << project.structures.size()
        << " 0 0 0 0 1 1\n!Job Npr Nba Nex Nsc Nor Iwg Ilo Res Ste Uni Cor Anm Int\n";
    for (const auto& bank : banks) {
        out << bank.job << ' ' << bank.npr << ' ' << bank.nba << ' ' << written_exclusions(bank).size()
            << ' ' << bank.neutron_lengths.size() + bank.xray_dispersion.size() << ' ' << static_cast<int>(bank.texture)
            << " 0 " << bank.ilo << ' ' << bank.res << " 0 " << static_cast<int>(bank.tof()) << " 0 0 0\n";
    }
}

void write_data_names(std::ostream& out, const std::vector<Bank>& banks) {
    out << "!File names of data(patterns) files\n";
    // FullProf (fp2k 8.50) reads no data file name for a simulated constant-wavelength pattern; it skips a stray one
    // before the next block, but reads a following resolution file line in its place, so with a resolution file
    // those names are left out. A simulated TOF pattern's name is read.
    const bool resolution_files = std::any_of(banks.begin(), banks.end(), [](const Bank& bank) { return bank.res != 0; });
    for (const auto& bank : banks) {
        if (resolution_files && bank.simulation() && !bank.tof()) continue;
        out << bank.file << '\n';
    }
}

void name_resolution_files(std::vector<Bank>& banks) {
    // Every resolution file gets its own name before any is written, so no bank's file replaces another's. Names
    // compare without regard to case, as on a case-insensitive file system, and never reuse the PCR's or a data file's.
    const auto lower = [](std::string text) {
        return ascii_lower(std::move(text));
    };
    std::set<std::string> taken{"project.pcr"};
    for (const auto& bank : banks) taken.insert(lower(bank.file));
    for (std::size_t i = 0; i < banks.size(); ++i) {
        if (banks[i].res == 0) continue;
        std::string name = banks[i].resolution_file;
        for (int k = 1; taken.contains(lower(name)); ++k) {
            name = "pattern_" + std::to_string(i + 1) + (k == 1 ? "" : "_" + std::to_string(k)) + ".irf";
        }
        taken.insert(lower(name));
        banks[i].resolution_file = name;
    }
}

void write_excluded_regions(std::ostream& out, const Bank& bank, std::size_t index) {
    const auto exclusions = written_exclusions(bank);
    if (!exclusions.empty()) {
        out << "! Excluded regions (LowT HighT) for Pattern# " << index << '\n';
        const auto& axis = bank.data().axis();
        for (const auto& [first, last] : exclusions) {
            const auto channel = std::lower_bound(axis.begin(), axis.end(), first);
            // FullProf gives an edge to the channel at or before it, and one exactly on a
            // channel to the channel before that, so both edges go between channels.
            double start = first;
            double end = last;
            if (bank.tof() || !bank.model->calculation_only) {
                const auto locate_edge = [&](auto next) {
                    const auto included = *std::prev(next);
                    const auto following = next == axis.end() ? included + (included - *std::prev(next, 2)) : *next;
                    return std::midpoint(included, following);
                };
                const auto after = std::upper_bound(axis.begin(), axis.end(), last);
                start = locate_edge(std::next(channel));
                end = locate_edge(after);
                // FullProf requires a nonempty coordinate interval even
                // when both edges select a single measured channel.
                if (start == end) {
                    start = std::midpoint(*channel, end);
                }
            } else if (first == last && channel != axis.end() && *channel == first) {
                // One channel, as an interval that is not empty and ends before the next one.
                const double width = (std::next(channel) != axis.end() ? *std::next(channel) - first : bank.step);
                start = first + 0.25 * width;
                end = first + 0.5 * width;
            } else if (channel != axis.end() && *channel == first && std::next(channel) != axis.end()) {
                start = std::midpoint(first, std::min(last, *std::next(channel)));
            }
            out << start << ' ' << end << '\n';
        }
    }
}

void write_pcr(Project& project, const fs::path& folder, bool fixed, program_export::Notes& notes) {
    notes.converted.push_back("An atom's Occ is its occupancy times its site's share of the general position. An isotropic U "
                              "is written as the equivalent B.");
    if (project.experiments.empty() || project.structures.empty() || project.sequential_fit.declared()) {
        unsupported("expected a complete project with measured experiments");
    }
    complete_relations(project);
    Codes codes(project, fixed);
    // A magnetic Le Bail phase lists the reflections crysta calculates (write_reflection_list).
    if (std::any_of(project.structures.begin(), project.structures.end(), [](const auto& structure) {
            return structure_magnetic(*structure) && calc_method_token(*structure) == "le_bail";
        })) {
        project.calculate(DueEstimates::Defer);
    }
    if (project.experiments[0]->experiment_type.effective_sample_form() == SampleFormEnum::SINGLE_CRYSTAL) {
        write_single_crystal(project, folder, codes);
        return;
    }
    std::vector<Bank> banks = powder_banks(project, codes);
    if (std::any_of(banks.begin(), banks.end(), [](const Bank& bank) { return bank.tof() && bank.model->peak.cutoff_fwhm > 0.; })) {
        notes.differences.push_back("FullProf cuts a time-of-flight peak off at Wdt, where EasyDiffraction lets it fall "
                                    "smoothly to 0 at its cut-off. Wdt is set a little lower for about the same area.");
    }
    auto out = output_file(folder / "project.pcr");
    write_pattern_options(out, project, banks);
    write_data_names(out, banks);
    name_resolution_files(banks);
    for (std::size_t i = 0; i < banks.size(); ++i) {
        if (banks[i].res == 0) continue;
        out << "!  Resolution file for Pattern#   " << i + 1 << '\n' << banks[i].resolution_file << '\n';
        write_irf_beside_pcr(*banks[i].model, (folder / banks[i].resolution_file).string(), banks[i].irf_owns_wavelength);
    }
    out << "!Mat Pcr NLI Rpa Sym Sho\n0 2 0 1 0 0\n!Ipr Ppl Ioc Ls1 Ls2 Ls3 Prf Ins Hkl Fou Ana\n";
    for (std::size_t i = 0; i < banks.size(); ++i) {
        out << "0 2 1 0 4 0 2 10 0 0 0\n";
    }
    for (std::size_t i = 0; i < banks.size(); ++i) {
        write_setup(out, banks[i], i + 1, notes);
    }
    out << "!NCY Eps R_at R_an R_pr R_gl\n" << (codes.count() == 0 ? 1 : std::max(1, project.minimizer_max_iterations))
        << " 0.05 0.2 0.2 0.2 0.2\n";
    for (const auto& bank : banks) {
        out << (bank.tof() ? "! TOF-min <Step> TOF-max\n" : "! Thmin Step Thmax PSD Sent0\n")
            << bank.range_min << ' ' << bank.step << ' ' << bank.range_max << (bank.tof() ? "\n" : " 0 0\n");
    }
    for (std::size_t i = 0; i < banks.size(); ++i) {
        // FullProf reads this section in pattern order, with each bank's
        // background points immediately followed by its exclusion intervals.
        if (banks[i].nba >= 2) {
            write_background(out, banks[i], codes, i + 1);
        }
        write_excluded_regions(out, banks[i], i + 1);
    }
    for (std::size_t i = 0; i < banks.size(); ++i) {
        write_neutron_lengths(out, banks[i].neutron_lengths, i + 1);
        write_xray_dispersion(out, banks[i].xray_dispersion, i + 1);
    }
    out << codes.count() << " !Number of refined parameters\n";
    for (std::size_t i = 0; i < banks.size(); ++i) {
        write_calibration(out, banks[i], codes, i + 1);
        if (banks[i].nba < 2) {
            write_background(out, banks[i], codes, i + 1);
        }
    }
    for (std::size_t i = 0; i < project.structures.size(); ++i) {
        write_phase(out, *project.structures[i], banks, i + 1, codes, folder);
    }
    out << "! 2Th1/TOF1 2Th2/TOF2 Pattern to plot\n" << banks.front().data().axis().front() << ' '
        << banks.front().data().axis().back() << " 1\n";
    codes.check_written();
    out.close();
    for (const auto& bank : banks) {
        // FullProf reads a simulated TOF pattern's grid from its data file (fp2k 8.50); a CW one's from the pcr.
        if (!bank.simulation() || bank.tof()) {
            write_data(bank, folder);
        }
    }
}

}  // namespace

std::string export_fullprof_project(const Project& source, const std::string& directory, bool fixed) {
    return program_export::publish(source, "fullprof", directory, "project.pcr", [&](const fs::path& folder) {
        auto project = source;
        program_export::drop_unmeasured_points(project);
        program_export::Notes notes;
        write_pcr(project, folder, fixed, notes);
        notes.write(folder, "FullProf", project);
        // FullProf reads only the PCR, which already holds the fitted values (ADR-0096).
        program_export::write_fit_results(project, folder, "project.pcr", "FullProf");
    });
}

}  // namespace edi
