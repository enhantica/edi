// SPDX-License-Identifier: BSD-3-Clause
// The type selectors of edi/selectors.hpp — the options each category offers and the one write
// each selection makes.

#include "edi/selectors.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <locale>
#include <map>
#include <numbers>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "edi/background_estimate.hpp"
#include "edi/display.hpp"
#include "edi/edit.hpp"
#include "edi/io.hpp"

namespace edi {
namespace {

// The shipped profiles of each beam mode in their `.edi` order (crysta's shipped grammar; the
// loader's peak_type_rows holds the same tokens and their modes).
const std::vector<std::string>& shipped_peak_profiles(BeamModeEnum mode) {
    static const std::vector<std::string> constant_wavelength{
        "cwl_gaussian",         "cwl_lorentzian",          "cwl_pseudo_voigt",
        "cwl_pseudo_voigt_berar_baldinozzi", "cwl_pseudo_voigt_fcj",
        "cwl_tch_pseudo_voigt",              "cwl_tch_pseudo_voigt_fcj"};
    static const std::vector<std::string> time_of_flight{
        "tof_jorgensen", "tof_jorgensen_von_dreele", "tof_pseudo_voigt", "tof_ikeda_carpenter"};
    return mode == BeamModeEnum::CONSTANT_WAVELENGTH ? constant_wavelength : time_of_flight;
}

// A newly engaged optional field at the loader's default (io.cpp, the CW asymmetry block).
std::optional<Parameter> defaulted(const ParameterSpec& spec, double value = 0.0) {
    Parameter parameter;
    parameter.value = value;
    parameter.spec = &spec;
    return parameter;
}

// Engage `field` at its default when the new profile declares it and it is absent; drop it when the
// profile does not declare it. An engaged field the profile keeps is left as it is (D-j).
void keep_if(OptionalParameter& field, bool declared, const ParameterSpec& spec,
             double default_value = 0.0) {
    if (!declared) {
        field.reset();
    } else if (!field.has_value()) {
        field = defaulted(spec, default_value);
    }
}

bool contains(const std::vector<std::string>& values, const std::string& value) {
    return std::find(values.begin(), values.end(), value) != values.end();
}

}  // namespace

std::string scattering_source_value(const ExperimentBase& experiment, ScatteringSourceItem item) {
    const std::optional<std::string>* field = &experiment.neutron_scattering_length;
    if (item == ScatteringSourceItem::XRAY_FORM_FACTOR) {
        field = &experiment.xray_form_factor;
    } else if (item == ScatteringSourceItem::XRAY_DISPERSION) {
        field = &experiment.xray_dispersion;
    }
    return field->value_or(std::string{});
}

void visit_supported_peak_profiles(BeamModeEnum mode, const std::function<void(const std::string&)>& visitor) {
    const auto shipped = shipped_peak_profiles(mode);
    for (const auto& token : shipped) visitor(token);
    visit_registered_peak_types([&](const std::string& token, std::optional<BeamModeEnum> registered_mode) {
        if (!contains(shipped, token) && registered_mode == mode) visitor(token);
    });
}

std::vector<std::string> supported_peak_profiles(BeamModeEnum mode) {
    std::vector<std::string> profiles = shipped_peak_profiles(mode);
    for (const std::string& token : registered_peak_types()) {
        if (!contains(profiles, token) && peak_type_beam_mode(token) == mode) {
            profiles.push_back(token);
        }
    }
    return profiles;
}

std::string default_peak_profile(BeamModeEnum mode) {
    return mode == BeamModeEnum::CONSTANT_WAVELENGTH ? "cwl_tch_pseudo_voigt" : "tof_jorgensen";
}

std::vector<std::string> supported_absorption_families(BeamModeEnum mode) {
    // crysta's vocabulary table, in its order (ADR-0017): edi keeps no list of its own.
    return absorption_file_tokens(mode);
}

std::vector<std::string> supported_background_types() {
    return {"line-segment", "chebyshev", "polynomial"};
}

std::vector<std::string> supported_minimizer_types() { return {"crysta"}; }

std::vector<std::string> supported_fitting_modes() {
    return {"single", "joint", "sequential", "independent"};
}

std::vector<std::string> applicable_fitting_modes(const Project& project) {
    if (project.sequential_fit.declared()) {
        return {"sequential", "independent", "joint", "single"};
    }
    if (project.experiments.size() > 1) {
        return {"single", "joint", "independent"};  // single: the shown experiment; independent: each alone (ADR-0081)
    }
    return {"single"};
}

void select_peak_profile(ExperimentBase& experiment, const std::string& token) {
    const BeamModeEnum mode = experiment.effective_beam_mode();
    const std::optional<BeamModeEnum> token_mode = peak_type_beam_mode(token);
    if (!token_mode.has_value()) {
        throw std::invalid_argument("peak type '" + token +
                                    "' is neither a shipped profile token nor a registered extension");
    }
    if (*token_mode != mode) {
        throw std::invalid_argument("peak type '" + token + "' is a " +
                                    (*token_mode == BeamModeEnum::CONSTANT_WAVELENGTH
                                         ? "constant-wavelength"
                                         : "time-of-flight") +
                                    " profile; this experiment's beam mode is " + edi::token(mode));
    }
    experiment.peak.type = token;
    conform_peak_slots(experiment.peak, token);
    engage_tch_z(experiment.peak, token);
}

void engage_tch_z(PeakBase& peak, const std::string& token) {
    // ADR-0129: a TCH profile chosen by the user takes Z at 0, so a calibration can free it. A file read or imported
    // without Z keeps it absent and saves as it was.
    if (tch_z_missing(peak, token)) peak.broad_lorentz_z = defaulted(spec::peak_broad_lorentz_z, 0.0);
}

bool tch_z_missing(const PeakBase& peak, const std::string& token) {
    return peak_type_beam_mode(token) == BeamModeEnum::CONSTANT_WAVELENGTH && cwl_profile_slots(token).lorentz_xy &&
           !peak.broad_lorentz_z;
}

void conform_peak_slots(PeakBase& peak, const std::string& token) {
    if (peak_type_beam_mode(token) != BeamModeEnum::CONSTANT_WAVELENGTH) {
        // The fourth slot changes quantity between beta_1 and Ikeda-Carpenter's kappa, so the new one starts at 0,
        // as crysta's switch does: kappa engaged at 0 on a switch to it, beta_1 back at 0 on a switch away.
        const bool kappa = token == "tof_ikeda_carpenter";
        if (kappa != peak.storage_kappa.has_value()) {
            // In place, so a held reference to the slot stays valid.
            peak.decay_beta_1.value = 0.0;
            peak.decay_beta_1.uncertainty = Uncertainty::none();
            peak.decay_beta_1.free = false;
        }
        keep_if(peak.storage_kappa, kappa, spec::peak_storage_kappa);
        return;
    }
    // The slots the new CW profile carries, U, V, W on every one.
    const CwlProfileSlots slots = cwl_profile_slots(token);
    keep_if(peak.broad_lorentz_x, slots.lorentz_xy, spec::peak_broad_lorentz_x);
    keep_if(peak.broad_lorentz_y, slots.lorentz_xy, spec::peak_broad_lorentz_y);
    keep_if(peak.broad_lorentz_z, slots.lorentz_xy, spec::peak_broad_lorentz_z);
    keep_if(peak.mixing_eta_0, slots.mixing_eta, spec::peak_mixing_eta_0);
    keep_if(peak.mixing_eta_1, slots.mixing_eta, spec::peak_mixing_eta_1);
    keep_if(peak.asym_fcj_1, slots.fcj, spec::peak_asym_fcj_1);
    keep_if(peak.asym_fcj_2, slots.fcj, spec::peak_asym_fcj_2);
    keep_if(peak.asym_beba_a0, slots.beba, spec::peak_asym_beba_a0);
    keep_if(peak.asym_beba_b0, slots.beba, spec::peak_asym_beba_b0);
    keep_if(peak.asym_beba_a1, slots.beba, spec::peak_asym_beba_a1);
    keep_if(peak.asym_beba_b1, slots.beba, spec::peak_asym_beba_b1);
    keep_if(peak.asym_beba_limit, slots.beba, spec::peak_asym_beba_limit, 180.0);
    if (!slots.lorentz_xy) peak.broad_lorentz_z.reset();  // ADR-0129: Z is a TCH term, held only when declared
}

void select_absorption(ExperimentBase& experiment, const std::string& value) {
    // The one setter rule, which the Python AbsorptionBase.type setter calls too. The
    // vocabulary and the registry-token-to-file-spelling mapping are crysta's own table,
    // through the adapter — edi lists and maps nothing itself.
    const std::string token = absorption_file_token(experiment.effective_beam_mode(), value);
    require_absorption_choice(experiment, token);
    apply_absorption_family(experiment.absorption, token);
}

void require_absorption_choice(const ExperimentBase& experiment, const std::string& token) {
    if (token == "none" || !experiment.surface_roughness.declared()) return;
    throw std::invalid_argument("experiment '" + experiment.name + "': absorption type '" + token +
                                "' states a cylinder, and the surface roughness is for a flat specimen in reflection; "
                                "set the surface roughness to none first");
}

void select_surface_roughness(ExperimentBase& experiment, const std::string& token) {
    const std::vector<std::string> known = surface_roughness_tokens();
    if (std::find(known.begin(), known.end(), token) != known.end() && token != "none") {
        if (const std::string why = surface_roughness_refusal(experiment); !why.empty()) {
            throw std::invalid_argument("experiment '" + experiment.name + "': " + why);
        }
    }
    apply_surface_roughness_type(experiment.surface_roughness, token);
}

// Each value of a selector by its dictionary name (edi ADR-0051).
static std::vector<std::string> option_labels(std::string_view uid, const std::vector<std::string>& tokens) {
    std::vector<std::string> labels;
    labels.reserve(tokens.size());
    for (const std::string& token : tokens) {
        labels.push_back(option_label(uid, token));
    }
    return labels;
}

std::vector<std::string> extinction_type_labels() {
    return option_labels("extinction.type", extinction_type_tokens());
}

std::vector<std::string> extinction_type_choice_labels() {
    std::vector<std::string> labels = extinction_type_labels();
    const std::vector<std::string> tokens = extinction_type_tokens();
    for (std::size_t index = 0; index < tokens.size(); ++index) {
        if (tokens[index].starts_with("becker-coppens-")) {
            labels[index] += " (analytical)";
        } else if (tokens[index].starts_with("larson-")) {
            labels[index] += " (empirical)";
        }
    }
    return labels;
}

std::vector<std::string> mosaic_distribution_labels() {
    return option_labels("extinction.mosaic_distribution", mosaic_distribution_tokens());
}

void select_extinction(ExperimentBase& experiment, const std::string& token) {
    if (!experiment.reflections.has_value()) {
        throw std::invalid_argument("extinction belongs to a single crystal");
    }
    apply_extinction_type(experiment.extinction, token);
}

std::vector<std::string> reflns_threshold_basis_labels() {
    return option_labels("reflns.threshold_basis", reflns_threshold_basis_tokens());
}

void select_mosaic_distribution(ExperimentBase& experiment, const std::string& token) {
    const std::vector<std::string> distributions = mosaic_distribution_tokens();
    if (std::find(distributions.begin(), distributions.end(), token) == distributions.end()) {
        throw std::invalid_argument("mosaic distribution '" + token + "' is not supported (expected 'gaussian' or "
                                    "'lorentzian')");
    }
    if (!experiment.extinction.mosaic_distribution) {
        throw std::invalid_argument("extinction type '" + experiment.extinction.type.value_or("none") +
                                    "' has no mosaic distribution");
    }
    experiment.extinction.mosaic_distribution = token;
}

void select_background_type(ExperimentBase& experiment, const std::string& token) {
    const std::vector<std::string> types = supported_background_types();
    if (std::find(types.begin(), types.end(), token) == types.end()) {
        throw std::invalid_argument("background type '" + token + "' is not one edi computes (line-segment, " +
                                    "chebyshev, polynomial)");
    }
    if (token == experiment.background_type) {
        return;
    }
    // The ends of the data in use, or of the whole axis where nothing is measured, for the constants the new type needs.
    double low = 0.0;
    double high = 1.0;
    if (experiment.data.has_value()) {
        try {
            const std::vector<double>& axis = experiment.data->axis();
            const auto [lowest, highest] = std::minmax_element(axis.begin(), axis.end());
            if (const auto used = used_data_ends(experiment)) {
                std::tie(low, high) = *used;
            } else if (lowest != axis.end() && std::isfinite(*lowest) && std::isfinite(*highest) && *lowest < *highest) {
                low = *lowest;
                high = *highest;
            }
        } catch (const std::exception&) {
            // No single engaged axis: the defaults stand.
        }
    }
    const double middle = low + (high - low) / 2.0;
    experiment.background.clear();
    experiment.background_terms.clear();
    experiment.background_origin.reset();
    experiment.background_x_min.reset();
    experiment.background_x_max.reset();
    experiment.background_type = token;
    if (token == "polynomial") {
        experiment.background_origin = middle != 0.0 ? middle : 1.0;
    } else if (token == "chebyshev") {
        experiment.background_x_min = low;
        experiment.background_x_max = high;
    }
    rebaseline_background_estimate(experiment);  // ADR-0040: auto estimates the new type, never a hand edit
}

PolynomialTerm next_background_term(const ExperimentBase& experiment) {
    const int highest = background_max_order(experiment.background_type);
    if (highest < 0) {
        throw std::invalid_argument("a " + experiment.background_type + " background has points, not terms");
    }
    for (int order = 0; order <= highest; ++order) {
        const bool held = std::any_of(experiment.background_terms.begin(), experiment.background_terms.end(),
                                      [order](const auto& term) { return term->order.get() == order; });
        if (!held) {
            PolynomialTerm term;
            term.order = order;
            // Named by the first number no other term holds, as a loaded term without an id is numbered.
            for (int number = 1;; ++number) {
                const std::string id = std::to_string(number);
                if (std::none_of(experiment.background_terms.begin(), experiment.background_terms.end(),
                                 [&id](const auto& held_term) { return held_term->id.value() == id; })) {
                    term.id = id;
                    break;
                }
            }
            return term;
        }
    }
    throw std::invalid_argument("this " + experiment.background_type + " background holds every order 0.." +
                                std::to_string(highest));
}

std::vector<std::string> position_point_ids(const ExperimentBase& experiment) {
    const std::size_t n = experiment.background.size();
    std::vector<int> decimals(n, 0);
    std::vector<std::string> ids(n);
    const auto spelled = [](double position, int places) {
        std::ostringstream text;
        text.imbue(std::locale::classic());
        text << std::fixed << std::setprecision(places) << position;
        return text.str() == "-0" ? std::string("0") : text.str();
    };
    for (int round = 0; round < 16; ++round) {
        for (std::size_t i = 0; i < n; ++i) {
            ids[i] = spelled(experiment.background[i]->position.get(), decimals[i]);
        }
        std::map<std::string, std::vector<std::size_t>> holders;
        for (std::size_t i = 0; i < n; ++i) {
            holders[ids[i]].push_back(i);
        }
        bool shared = false;
        for (const auto& [id, rows] : holders) {
            if (rows.size() > 1) {
                shared = true;
                for (const std::size_t row : rows) {
                    ++decimals[row];
                }
            }
        }
        if (!shared) {
            return ids;
        }
    }
    // Positions equal to every printed decimal: the rows keep apart by their place.
    for (std::size_t i = 0; i < n; ++i) {
        ids[i] += "-" + std::to_string(i + 1);
    }
    return ids;
}

namespace {
// A background table's rows renamed to `ids`, in their order. Two passes, so no rename meets an id another row
// still holds: first to names no row holds, then to the ids asked for.
template <class Row>
void rename_rows(ItemVec<Row>& rows, const std::vector<std::string>& ids, const std::string& what) {
    if (ids.size() != rows.size()) {
        throw std::invalid_argument("background " + what + " ids: " + std::to_string(ids.size()) + " ids for " +
                                    std::to_string(rows.size()) + " " + what + "s");
    }
    const std::set<std::string> distinct(ids.begin(), ids.end());
    if (distinct.size() != ids.size() || distinct.contains(std::string())) {
        throw std::invalid_argument("background " + what + " ids must be distinct and not empty");
    }
    std::set<std::string> held;
    for (const auto& row : rows) {
        held.insert(row->id.value());
    }
    held.insert(ids.begin(), ids.end());
    std::size_t counter = 0;
    for (const auto& row : rows) {
        std::string spare;
        do {
            spare = "renaming-" + std::to_string(++counter);
        } while (held.contains(spare));
        row->id = spare;
    }
    for (std::size_t i = 0; i < ids.size(); ++i) {
        rows[i]->id = ids[i];
    }
}
}  // namespace

void set_background_point_ids(ExperimentBase& experiment, const std::vector<std::string>& ids) {
    rename_rows(experiment.background, ids, "point");
}

std::vector<std::string> order_term_ids(const ExperimentBase& experiment) {
    std::vector<std::string> ids;
    ids.reserve(experiment.background_terms.size());
    for (const auto& term : experiment.background_terms) {
        ids.push_back(std::to_string(term->order.get()));
    }
    return ids;
}

void set_background_term_ids(ExperimentBase& experiment, const std::vector<std::string>& ids) {
    rename_rows(experiment.background_terms, ids, "term");
}

void set_background_points(ExperimentBase& experiment, const std::vector<LineSegment>& points) {
    if (experiment.background_type != "line-segment") {
        throw std::invalid_argument("a " + experiment.background_type +
                                    " background holds terms, not line-segment points; set background_type first");
    }
    std::vector<std::shared_ptr<LineSegment>> rows;
    rows.reserve(points.size());
    for (const LineSegment& point : points) {
        rows.push_back(std::make_shared<LineSegment>(point));
    }
    experiment.background.assign(std::move(rows));
}

void set_background_terms(ExperimentBase& experiment, const std::vector<PolynomialTerm>& terms) {
    if (experiment.background_type == "line-segment") {
        throw std::invalid_argument("a line-segment background holds points, not terms; set background_type first");
    }
    std::vector<std::shared_ptr<PolynomialTerm>> rows;
    rows.reserve(terms.size());
    for (const PolynomialTerm& term : terms) {
        rows.push_back(std::make_shared<PolynomialTerm>(term));
    }
    experiment.background_terms.assign(std::move(rows));
}

void set_background_term_order(ExperimentBase& experiment, PolynomialTerm& term, int order) {
    const int highest = background_max_order(experiment.background_type);
    if (order < 0 || order > highest) {
        throw std::invalid_argument("a " + experiment.background_type + " background's term order is 0.." +
                                    std::to_string(highest));
    }
    for (const auto& other : experiment.background_terms) {
        if (other.get() != &term && other->order.get() == order) {
            throw std::invalid_argument("another term has order " + std::to_string(order));
        }
    }
    term.order = order;
}

void set_background_origin(ExperimentBase& experiment, double origin) {
    if (experiment.background_type != "polynomial") {
        throw std::invalid_argument("only a polynomial background has an origin");
    }
    if (!std::isfinite(origin) || origin == 0.0) {
        throw std::invalid_argument("the polynomial background's origin must be a finite number other than 0");
    }
    experiment.background_origin = origin;
}

void set_background_domain(ExperimentBase& experiment, bool end, double value) {
    if (experiment.background_type != "chebyshev") {
        throw std::invalid_argument("only a Chebyshev background has a domain");
    }
    const double low = end ? experiment.background_x_min.value_or(value) : value;
    const double high = end ? value : experiment.background_x_max.value_or(value);
    if (!std::isfinite(value) || !(low < high)) {
        throw std::invalid_argument("the Chebyshev background's x min must be a finite number below its x max");
    }
    (end ? experiment.background_x_max : experiment.background_x_min) = value;
}

void select_scattering_source(ExperimentBase& experiment, ScatteringSourceItem item,
                              const std::string& token) {
    const RadiationProbeEnum probe = experiment.experiment_type.effective_radiation_probe();
    // Clearing checks only that the item applies to the probe: its default is always known.
    const std::string checked = token.empty() ? supported_scattering_sources(item).front() : token;
    if (const auto refusal = scattering_source_refusal(probe, item, checked)) {
        throw std::invalid_argument(refusal->message);
    }
    std::optional<std::string>& field =
        item == ScatteringSourceItem::XRAY_FORM_FACTOR  ? experiment.xray_form_factor
        : item == ScatteringSourceItem::XRAY_DISPERSION ? experiment.xray_dispersion
                                                        : experiment.neutron_scattering_length;
    if (token.empty()) {
        field.reset();
    } else {
        field = token;
    }
}

void set_fitting_mode(Project& project, const std::string& mode) {
    if (!is_declared_fitting_mode(mode)) {
        throw std::invalid_argument("_fitting_mode.type is '" + mode + "', expected " +
                                    declared_fitting_modes());
    }
    project.fitting_mode = mode;
}

std::vector<std::string> supported_descents() { return descent_ids(); }

void set_descent(Project& project, const std::string& id) {
    // The default's former id is stored under its current one.
    const std::string current = current_descent_id(id);
    validate_descent(current, "edi descent");
    project.descent = current;
}

PdCalculationRange pd_calculation_range(const ExperimentBase& experiment) {
    const bool cw = experiment.effective_beam_mode() == BeamModeEnum::CONSTANT_WAVELENGTH;
    constexpr double nan = std::numeric_limits<double>::quiet_NaN();
    if (experiment.data) {
        const auto& column = (cw ? experiment.data->two_theta : experiment.data->time_of_flight).get();
        if (column && !column->empty()) {
            const std::vector<double>& axis = *column;
            if (axis.size() == 1) {
                return {axis.front(), axis.front(), std::nullopt};
            }
            const double estimate = (axis.back() - axis.front()) / static_cast<double>(axis.size() - 1);
            for (std::size_t i = 1; i < axis.size(); ++i) {
                if (std::abs((axis[i] - axis[i - 1]) - estimate) > 1e-6 * std::abs(estimate)) {
                    return {axis.front(), axis.back(), std::nullopt};  // a non-uniform measured grid
                }
            }
            // The shortest decimal step that builds the grid again point for point, as a save declares it.
            for (int digits = 1; digits <= 17; ++digits) {
                std::ostringstream text;
                text.imbue(std::locale::classic());
                text << std::setprecision(digits) << estimate;
                std::istringstream read(text.str());
                read.imbue(std::locale::classic());
                double step = 0.0;
                read >> step;
                bool same = step > 0.0;
                for (std::size_t i = 0; same && i < axis.size(); ++i) {
                    const double offset = static_cast<double>(i) * step;
                    same = axis.front() + offset == axis[i];
                }
                if (same) {
                    return {axis.front(), axis.back(), step};
                }
            }
            return {axis.front(), axis.back(), estimate};
        }
    }
    constexpr double d_min = 0.5, d_max = 10.0, points = 1000.0;
    const auto& instrument = experiment.instrument;
    double low = nan, high = nan;
    if (cw) {
        if (instrument.setup_wavelength) {
            const double wavelength = instrument.setup_wavelength->value.get();
            const auto two_theta = [wavelength](double d) {
                return 2.0 * std::asin(std::min(wavelength / (2.0 * d), 0.999999)) * 180.0 / std::numbers::pi;
            };
            low = two_theta(d_max);
            high = std::min(two_theta(d_min), 170.0);
        }
    } else {
        const double offset = instrument.calib_d_to_tof_offset.value.get();
        const double linear = instrument.calib_d_to_tof_linear.value.get();
        const double quadratic = instrument.calib_d_to_tof_quadratic.value.get();
        low = offset + linear * d_min + quadratic * d_min * d_min;
        high = offset + linear * d_max + quadratic * d_max * d_max;
    }
    const double step = (high - low) / (points - 1.0);
    return {low, high, std::isfinite(step) ? std::optional<double>(step) : std::nullopt};
}

void set_pd_calculation_range(ExperimentBase& experiment, PdRangeValue which, double value) {
    if (experiment.data && !experiment.data->intensity_meas.get().empty()) {
        throw std::invalid_argument("Cannot set the calculation range for experiment '" + experiment.name.value() +
                                    "': it is determined by the measured data");
    }
    const PdCalculationRange range = pd_calculation_range(experiment);
    double min = range.min, max = range.max;
    double step = range.step.value_or(std::numeric_limits<double>::quiet_NaN());
    (which == PdRangeValue::Min ? min : which == PdRangeValue::Max ? max : step) = value;
    const bool was = experiment.calculation_only;
    experiment.calculation_only = true;  // a grid without measured data, as a declared range loads
    try {
        Edit::data_range(experiment, min, max, step)();
    } catch (...) {
        experiment.calculation_only = was;
        throw;
    }
}

}  // namespace edi
