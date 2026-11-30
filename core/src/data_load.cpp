// SPDX-License-Identifier: BSD-3-Clause
#include "edi/data_load.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "edi/background_estimate.hpp"
#include "edi/calculation.hpp"

namespace edi {

namespace {

bool measured(const ExperimentBase& experiment) {
    return experiment.reflections ? !experiment.reflections->index_h.get().empty()
                                  : experiment.data.has_value() && !experiment.calculation_only;
}

// A value the user, a file or a project set: positive, finite and not the start value a new experiment is built with.
bool known_value(double value, double start) { return std::isfinite(value) && value > 0.0 && value != start; }

constexpr const char* kWavelengthItem = "instrument.setup_wavelength";
constexpr const char* kDtofLinearItem = "instrument.calib_d_to_tof_linear";

double median_of(std::vector<double> values) {
    if (values.empty()) return 0.0;
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
}

// The direct beam's edge in a constant-wavelength powder pattern. The beam itself sits at 2θ = 0, so its tail is the
// pattern's first points, far above the pattern's level and falling point by point until the pattern's own level is
// reached; a few degrees at most. Each test below refuses rather than guesses (ADR-0117 §3).
constexpr double kEdgeStartMaximumDegrees = 5.0;  // a pattern starting higher cannot show the beam's tail
constexpr double kEdgeCrestWithinDegrees = 1.0;   // the beam's crest lies within this of the pattern's start
constexpr double kEdgeAboveBaselineNoise = 5.0;   // the first point stands this many noise widths above the baseline
constexpr double kEdgeAboveBaselineFactor = 2.0;  // and at least this many times the baseline
constexpr double kEdgeFloorNoise = 3.0;           // the descent has reached the pattern's level within this
constexpr std::size_t kEdgeMinimumPoints = 3;     // a descent of fewer points is noise
constexpr std::size_t kEdgePlateauPoints = 3;     // this many points without a new minimum end the descent

}  // namespace

std::vector<EssentialValue> essential_values(const ExperimentBase& experiment) {
    std::vector<EssentialValue> values;
    const bool constant_wavelength = experiment.effective_beam_mode() == BeamModeEnum::CONSTANT_WAVELENGTH;
    const bool powder = experiment.experiment_type.effective_sample_form() == SampleFormEnum::POWDER;
    if (constant_wavelength) {
        // A powder's and a single crystal's alike; the X-ray second wavelength is optional and stays on the Main tab.
        const OptionalParameter& wavelength = experiment.instrument.setup_wavelength;
        const double value = wavelength ? wavelength->value.get() : 0.0;
        values.push_back({kWavelengthItem, "Wavelength", "Å", value, known_value(value, kStartWavelength)});
    } else if (powder) {
        // Time of flight: the linear d-to-TOF conversion (DIFC); the offset and quadratic terms are 0 for many banks,
        // so they are not asked. A time-of-flight single crystal has no instrument category (its wavelength band is
        // read from its reflections).
        const double value = experiment.instrument.calib_d_to_tof_linear.value.get();
        values.push_back({kDtofLinearItem, "d to TOF, linear (DIFC)", "µs/Å", value, known_value(value, kStartDtofLinear)});
    }
    return values;
}

std::vector<EssentialValue> missing_essential_values(const ExperimentBase& experiment) {
    std::vector<EssentialValue> missing;
    for (EssentialValue& value : essential_values(experiment))
        if (!value.known) missing.push_back(std::move(value));
    return missing;
}

Parameter* essential_parameter(ExperimentBase& experiment, const std::string& item) {
    if (item == kWavelengthItem) {
        if (experiment.effective_beam_mode() != BeamModeEnum::CONSTANT_WAVELENGTH) return nullptr;
        OptionalParameter& wavelength = experiment.instrument.setup_wavelength;
        if (!wavelength) {
            // A file that declared none: engaged at the start value, then written like any other.
            Parameter fresh(kStartWavelength);
            fresh.spec = &spec::instrument_wavelength;
            wavelength = fresh;
        }
        return &*wavelength;
    }
    if (item == kDtofLinearItem) {
        if (experiment.effective_beam_mode() != BeamModeEnum::TIME_OF_FLIGHT ||
            experiment.experiment_type.effective_sample_form() != SampleFormEnum::POWDER)
            return nullptr;
        return &experiment.instrument.calib_d_to_tof_linear;
    }
    return nullptr;
}

std::optional<DetectedRegion> detect_direct_beam(const ExperimentBase& experiment) {
    if (experiment.reflections || !experiment.data || experiment.calculation_only) return std::nullopt;
    if (experiment.effective_beam_mode() != BeamModeEnum::CONSTANT_WAVELENGTH) return std::nullopt;
    if (experiment.experiment_type.effective_sample_form() != SampleFormEnum::POWDER) return std::nullopt;
    const std::vector<double>& x = experiment.data->axis();
    const std::vector<double>& y = experiment.data->intensity_meas.get();
    const std::vector<double>& su = experiment.data->intensity_meas_su.get();
    const std::size_t n = y.size();
    if (n < 50 || x.size() != n || !(x.front() < kEdgeStartMaximumDegrees)) return std::nullopt;
    // A three-point running median, so one noisy point neither starts nor ends the edge.
    std::vector<double> smooth(n);
    for (std::size_t i = 0; i < n; ++i) {
        const double a = y[i > 0 ? i - 1 : i];
        const double b = y[i];
        const double c = y[i + 1 < n ? i + 1 : i];
        smooth[i] = std::max(std::min(a, b), std::min(std::max(a, b), c));
    }
    // The pattern's level: the 10th percentile of the measured intensities, as the common scale factor's baseline
    // (ADR-0094); its noise the median standard uncertainty, or the baseline's counting noise without one.
    std::vector<double> sorted(y);
    std::sort(sorted.begin(), sorted.end());
    const double baseline = sorted[n / 10];
    const double noise = su.size() == n ? median_of(su) : std::sqrt(std::max(baseline, 1.0));
    // The beam's crest: a scan that starts just before the beam's centre rises for a few points first (Co₂SiO₄ on D20
    // starts at 0.1° and peaks at 0.3°), so the tail is walked from the highest of the first points within a degree.
    std::size_t top = 0;
    for (std::size_t i = 1; i < n && x[i] - x.front() <= kEdgeCrestWithinDegrees; ++i) {
        if (!(smooth[i] > smooth[top])) break;
        top = i;
    }
    if (!(noise > 0.0) || !(smooth[top] > baseline + kEdgeAboveBaselineNoise * noise) ||
        !(smooth[top] > kEdgeAboveBaselineFactor * baseline))
        return std::nullopt;
    // Walk the descent: each new minimum extends it, until a plateau holds (the tail decays below the pattern's 10th
    // percentile where the sample's own background has not risen yet, so the level is checked at the end, not on the way).
    std::size_t minimum = top;
    std::size_t plateau = 0;
    const std::size_t limit = std::min(n, std::max<std::size_t>(top + kEdgeMinimumPoints + 1, n / 5));
    for (std::size_t i = top + 1; i < limit; ++i) {
        if (smooth[i] > smooth[i - 1] + kEdgeFloorNoise * noise) break;  // a rise: the edge ended before it
        if (smooth[i] < smooth[minimum]) {
            minimum = i;
            plateau = 0;
        } else if (++plateau >= kEdgePlateauPoints) {
            break;
        }
    }
    if (minimum - top < kEdgeMinimumPoints) return std::nullopt;
    // The descent reached the pattern's level: the floor near the baseline, and far below where it began.
    if (!(smooth[minimum] <= baseline + kEdgeFloorNoise * noise) || !(smooth[minimum] < 0.5 * smooth[top]))
        return std::nullopt;
    const double step = x.size() > 1 ? x[1] - x[0] : 0.0;
    DetectedRegion region;
    region.start = std::max(0.0, x.front() - step);
    region.end = x[minimum];
    region.reason = "the pattern falls from the direct beam at its lowest angles to its own level";
    return region;
}

DataLoadOptions default_load_options(const ExperimentBase& loaded) {
    // Every step on, whatever the experiment holds (the owner, 2026-11-30): the steps belong to the loaded data, a checked
    // one computes for it in place of what the experiment had, and unchecking a step keeps that. No detected region leaves
    // the regions as they are.
    DataLoadOptions options;
    if (const std::optional<DetectedRegion> found = detect_direct_beam(loaded))
        options.regions.emplace_back(found->start, found->end);
    options.excluded_regions = !options.regions.empty();
    options.background = true;
    options.scale = true;
    return options;
}

DataLoadOutcome apply_load_options(Project& project, std::size_t index, const DataLoadOptions& options) {
    if (index >= project.experiments.size()) throw std::out_of_range("the experiment is not in the project");
    ExperimentBase& experiment = *project.experiments[index];
    DataLoadOutcome outcome;
    // Every essential value is checked as the Main tab checks a typed one before any is written: its range, and for a
    // wavelength whether the calculation can hold it (ADR-0010).
    std::vector<std::pair<Parameter*, double>> writes;
    for (const auto& [item, value] : options.essentials) {
        Parameter* parameter = essential_parameter(experiment, item);
        if (parameter == nullptr)
            throw std::invalid_argument("'" + item + "' is not a value the experiment '" + experiment.name.value() +
                                        "' needs");
        if (!std::isfinite(value)) throw std::invalid_argument("'" + item + "' needs a number");
        check_enterable(parameter->spec, value);
        check_admissible(parameter->spec, value, parameter->spec != nullptr ? parameter->spec->name : "value");
        if (parameter->spec == &spec::instrument_wavelength) {
            if (const std::string refusal = wavelength_refusal(project, *parameter, value); !refusal.empty())
                throw std::invalid_argument("the calculation cannot hold this wavelength: " + refusal);
        }
        writes.emplace_back(parameter, value);
    }
    for (const auto& [start, end] : options.regions) {
        if (options.excluded_regions && !(std::isfinite(start) && std::isfinite(end) && start < end))
            throw std::invalid_argument("an excluded region ends before it starts");
    }
    for (const auto& [parameter, value] : writes) assign_value(*parameter, value);
    for (const EssentialValue& value : essential_values(experiment))
        for (const auto& [item, written] : options.essentials)
            if (value.item == item) outcome.essentials.push_back(value);
    if (!measured(experiment)) return outcome;
    if (options.excluded_regions && !options.regions.empty()) {
        // The detected regions in place of the ones the experiment had (the owner, 2026-11-30).
        outcome.regions_replaced = experiment.excluded_regions.size();
        experiment.excluded_regions.assign(std::vector<ItemVec<ExcludedRegion>::Ptr>{});
        for (const auto& [start, end] : options.regions) {
            experiment.excluded_regions.push_back(ExcludedRegion(start, end));
            outcome.regions.emplace_back(start, end);
        }
    }
    if (options.background) {
        // The mode in the project, then the estimate every calculation runs first (ADR-0040 §5), on this project.
        const std::string before = background_estimate_mode(experiment);
        if (before != "auto") set_background_estimate_mode(experiment, "auto");
        try {
            std::vector<std::pair<std::string, std::string>> reasons;
            refresh_background_estimates(project, &reasons);
            outcome.background_estimated = true;
            for (const auto& [name, reason] : reasons)
                if (name == experiment.name.value()) outcome.background_note = reason;
        } catch (const std::exception& refusal) {
            // An estimate the engine refuses leaves the background as it was, said in Messages.
            if (before != "auto") set_background_estimate_mode(experiment, before);
            outcome.background_note = refusal.what();
        }
    }
    if (options.scale) outcome.scaled = apply_common_scale(project, index);
    return outcome;
}

}  // namespace edi
