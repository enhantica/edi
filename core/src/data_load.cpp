// SPDX-License-Identifier: BSD-3-Clause
#include "edi/data_load.hpp"

#include <type_traits>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <stdexcept>

#include "edi/background_estimate.hpp"
#include "edi/calculation.hpp"
#include "edi/display.hpp"
#include "edi/io.hpp"

namespace edi {

namespace {

bool measured(const ExperimentBase& experiment) {
    return experiment.reflections ? !experiment.reflections->index_h.get().empty()
                                  : experiment.data.has_value() && !experiment.calculation_only;
}

bool known_value(const Parameter& parameter) {
    const double value = parameter.value.get();
    return !parameter.placeholder && std::isfinite(value) && value > 0.0;
}

constexpr const char* kWavelengthItem = "instrument.setup_wavelength";
constexpr const char* kWavelength2Item = "instrument.setup_wavelength_2";
constexpr const char* kWavelengthRatioItem = "instrument.setup_wavelength_2_to_1_ratio";
constexpr const char* kDtofOffsetItem = "instrument.calib_d_to_tof_offset";
constexpr const char* kDtofLinearItem = "instrument.calib_d_to_tof_linear";
constexpr const char* kDtofQuadraticItem = "instrument.calib_d_to_tof_quadratic";

bool carries_wavelength(const ExperimentBase& experiment) {
    return experiment.effective_beam_mode() == BeamModeEnum::CONSTANT_WAVELENGTH;
}
bool carries_dtof(const ExperimentBase& experiment) {
    return experiment.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT &&
           experiment.experiment_type.effective_sample_form() == SampleFormEnum::POWDER;
}
// An X-ray powder pattern's tube lines: the second line and its intensity ratio, which a single crystal's calculation
// does not use.
bool carries_doublet(const ExperimentBase& experiment) {
    return carries_wavelength(experiment) &&
           experiment.experiment_type.effective_radiation_probe() == RadiationProbeEnum::XRAY &&
           experiment.experiment_type.effective_sample_form() == SampleFormEnum::POWDER;
}

// An optional parameter engaged when absent, from its spec, marked a placeholder until written.
Parameter* engaged(OptionalParameter& parameter, double start, const ParameterSpec& spec) {
    if (!parameter) {
        Parameter fresh(start);
        fresh.spec = &spec;
        fresh.placeholder = true;
        parameter = fresh;
    }
    return &*parameter;
}

// The parameter an item names, engaged when absent (a file that declared no wavelength): for the apply only.
Parameter* essential_parameter(ExperimentBase& experiment, const std::string& item) {
    InstrumentBase& instrument = experiment.instrument;
    if (item == kWavelengthItem && carries_wavelength(experiment))
        return engaged(instrument.setup_wavelength, kStartWavelength, spec::instrument_wavelength);
    if (item == kWavelength2Item && carries_doublet(experiment))
        return engaged(instrument.setup_wavelength_2, kStartWavelength, spec::instrument_wavelength_2);
    if (item == kWavelengthRatioItem && carries_doublet(experiment))
        return engaged(instrument.setup_wavelength_2_to_1_ratio, 0.0, spec::instrument_wavelength_2_to_1_ratio);
    if (carries_dtof(experiment)) {
        if (item == kDtofOffsetItem) return &instrument.calib_d_to_tof_offset;
        if (item == kDtofLinearItem) return &instrument.calib_d_to_tof_linear;
        if (item == kDtofQuadraticItem) return &instrument.calib_d_to_tof_quadratic;
    }
    return nullptr;
}

// The checks every essential value passes before anything is written, as the Main tab checks a typed value: the range
// (check_enterable, check_admissible) and, for a wavelength, whether the calculation can hold it (ADR-0010).
// `reach` says why the calculation cannot hold a wavelength, or nothing.
template <class Reach>
void check_essential(ExperimentBase& experiment, const std::string& item, double value, const Reach& reach) {
    Parameter* parameter = essential_parameter(experiment, item);
    if (parameter == nullptr)
        throw std::invalid_argument("'" + item + "' is not a value the experiment '" + experiment.name.value() +
                                    "' needs");
    if (!std::isfinite(value)) throw std::invalid_argument("'" + item + "' needs a number");
    check_enterable(parameter->spec, value);
    check_admissible(parameter->spec, value, parameter->spec != nullptr ? parameter->spec->name : "value");
    // A load needs a DIFC above 0 to know the bank's calibration (known_value). Elsewhere 0 stays a value, which a
    // positive DIFA can go with.
    if (item == kDtofLinearItem && !(value > 0.0)) throw std::invalid_argument("A DIFC must be above 0 µs/Å");
    // Either wavelength must be reachable, as the Main tab checks it; an absent second line (0) reaches nothing.
    if (parameter->spec == &spec::instrument_wavelength || (parameter->spec == &spec::instrument_wavelength_2 && value > 0.0)) {
        if (const std::string refusal = reach(*parameter); !refusal.empty())
            throw std::invalid_argument(refusal);
    }
}

void check_regions(const DataLoadOptions& options) {
    if (!options.excluded_regions) return;
    for (const auto& [start, end] : options.regions)
        if (!is_excluded_range(start, end))
            throw std::invalid_argument("an excluded region ends before it starts");
}

}  // namespace

std::vector<EssentialValue> essential_values(const ExperimentBase& experiment) {
    std::vector<EssentialValue> values;
    const auto add = [&values](const char* item, double value, bool known, bool present = true, bool optional = false) {
        values.push_back({item, label(item), units_label(item), value, known, present, optional});
    };
    const InstrumentBase& instrument = experiment.instrument;
    if (carries_wavelength(experiment)) {
        // A powder's and a single crystal's alike. X-ray powder data adds the tube's second line and its intensity
        // ratio, asked with the wavelength and left empty for a single line.
        const OptionalParameter& wavelength = instrument.setup_wavelength;
        const bool known = wavelength && known_value(*wavelength);
        add(kWavelengthItem, wavelength ? wavelength->value.get() : 0.0, known, wavelength.has_value());
        if (carries_doublet(experiment)) {
            const OptionalParameter& second = instrument.setup_wavelength_2;
            const OptionalParameter& ratio = instrument.setup_wavelength_2_to_1_ratio;
            add(kWavelength2Item, second ? second->value.get() : 0.0, known, second.has_value(), true);
            add(kWavelengthRatioItem, ratio ? ratio->value.get() : 0.0, known, ratio.has_value(), true);
        }
    } else if (carries_dtof(experiment)) {
        // Time of flight: the d-to-TOF conversion an instrument file states (offset, linear DIFC, quadratic DIFA); the
        // linear term is the one no calculation can do without. A time-of-flight single crystal has no instrument
        // category (its wavelength band is read from its reflections).
        const Parameter& linear = instrument.calib_d_to_tof_linear;
        const bool known = known_value(linear);
        add(kDtofOffsetItem, instrument.calib_d_to_tof_offset.value.get(), known);
        add(kDtofLinearItem, linear.value.get(), known);
        add(kDtofQuadraticItem, instrument.calib_d_to_tof_quadratic.value.get(), known);
    }
    return values;
}

std::string doublet_refusal(double wavelength_2, double ratio) {
    if (ratio == 0.0 || wavelength_2 > 0.0) return {};
    char shown[32];
    std::snprintf(shown, sizeof shown, "%g", ratio);
    return std::string("An intensity ratio of ") + shown +
           " needs the second wavelength. Enter the second wavelength, or set the ratio to 0 for a single line.";
}

std::string calibration_item(const ExperimentBase& experiment, const void* field) {
    if (field == nullptr) return {};
    const InstrumentBase& instrument = experiment.instrument;
    const auto is = [field](const OptionalParameter& slot) { return field == &slot || (slot && field == &*slot); };
    if (carries_wavelength(experiment) && is(instrument.setup_wavelength)) return kWavelengthItem;
    if (is(instrument.setup_wavelength_2)) return kWavelength2Item;
    if (is(instrument.setup_wavelength_2_to_1_ratio)) return kWavelengthRatioItem;
    if (carries_dtof(experiment)) {
        if (field == &instrument.calib_d_to_tof_offset) return kDtofOffsetItem;
        if (field == &instrument.calib_d_to_tof_linear) return kDtofLinearItem;
        if (field == &instrument.calib_d_to_tof_quadratic) return kDtofQuadraticItem;
    }
    return {};
}

std::vector<std::pair<std::string, std::string>> calibration_refusals(const ExperimentBase& experiment,
                                                                      const CalibrationWrites& writes) {
    std::vector<std::pair<std::string, std::string>> refusals;
    const InstrumentBase& instrument = experiment.instrument;
    const auto spec_of = [&](const std::string& item) -> const ParameterSpec* {
        if (item == kWavelengthItem) return &spec::instrument_wavelength;
        if (item == kWavelength2Item) return &spec::instrument_wavelength_2;
        if (item == kWavelengthRatioItem) return &spec::instrument_wavelength_2_to_1_ratio;
        if (item == kDtofOffsetItem) return instrument.calib_d_to_tof_offset.spec;
        if (item == kDtofLinearItem) return instrument.calib_d_to_tof_linear.spec;
        if (item == kDtofQuadraticItem) return instrument.calib_d_to_tof_quadratic.spec;
        return nullptr;
    };
    // Each value alone: a number, in its admissible range. The stricter entry rule (a wavelength above 0) is the
    // interactive writers' own (check_essential, assign_value): a model built in Python engages its members at 0.
    for (const auto& [item, value] : writes) {
        if (!value) continue;  // cleared: an absent optional item
        try {
            if (!std::isfinite(*value)) throw std::invalid_argument("Enter a number");
            const ParameterSpec* spec = spec_of(item);
            check_admissible(spec, *value, spec != nullptr ? spec->name : "value");
        } catch (const std::exception& refusal) {
            refusals.emplace_back(item, refusal.what());
        }
    }
    // The X-ray pair together, as the writes leave it: the ratio is refused, or the second wavelength when only it is
    // written.
    if (carries_doublet(experiment)) {
        const auto held = [](const OptionalParameter& parameter) { return parameter ? parameter->value.get() : 0.0; };
        double wavelength_2 = held(instrument.setup_wavelength_2);
        double ratio = held(instrument.setup_wavelength_2_to_1_ratio);
        bool ratio_written = false;
        for (const auto& [item, value] : writes) {
            if (item == kWavelength2Item) wavelength_2 = value.value_or(0.0);
            if (item == kWavelengthRatioItem) {
                ratio = value.value_or(0.0);
                ratio_written = true;
            }
        }
        if (std::string refusal = doublet_refusal(wavelength_2, ratio); !refusal.empty())
            refusals.emplace_back(ratio_written ? kWavelengthRatioItem : kWavelength2Item, std::move(refusal));
    }
    return refusals;
}

std::string value_write_refusal(const Project* project, const ValueWrites& writes) {
    std::vector<std::pair<const ExperimentBase*, CalibrationWrites>> held;
    for (const auto& [parameter, value] : writes) {
        if (parameter == nullptr) continue;
        if (value && !std::isfinite(*value)) {
            try {
                check_finite_mode_amplitude(parameter->spec, *value);
            } catch (const std::invalid_argument& error) {
                return error.what();
            }
        }
        const ExperimentBase* holder = nullptr;
        std::string item;
        if (project != nullptr) {
            for (const auto& experiment : project->experiments) {
                item = calibration_item(*experiment, parameter);
                if (!item.empty()) {
                    holder = &*experiment;
                    break;
                }
            }
        }
        // A copy of a parameter starts without the experiment its handle reached, so this one holds it.
        if (holder == nullptr && parameter->category.experiment() != nullptr) {
            item = calibration_item(*parameter->category.experiment(), parameter);
            if (!item.empty()) holder = parameter->category.experiment();
        }
        if (holder == nullptr) continue;
        auto found = std::find_if(held.begin(), held.end(), [holder](const auto& each) { return each.first == holder; });
        if (found == held.end()) found = held.insert(held.end(), {holder, {}});
        found->second.emplace_back(item, value);
    }
    for (const auto& [experiment, items] : held)
        if (const auto refusals = calibration_refusals(*experiment, items); !refusals.empty())
            return refusals.front().second;
    return {};
}

std::string calibration_refusal(const Project& project, const Parameter& parameter, std::optional<double> value) {
    return value_write_refusal(&project, {{&parameter, value}});
}

std::vector<EssentialValue> missing_essential_values(const ExperimentBase& experiment) {
    std::vector<EssentialValue> missing;
    for (EssentialValue& value : essential_values(experiment))
        if (!value.known) missing.push_back(std::move(value));
    return missing;
}

const Parameter* essential_item(const ExperimentBase& experiment, const std::string& item) {
    const InstrumentBase& instrument = experiment.instrument;
    const auto held = [](const OptionalParameter& parameter) { return parameter ? &*parameter : nullptr; };
    if (item == kWavelengthItem && carries_wavelength(experiment)) return held(instrument.setup_wavelength);
    if (item == kWavelength2Item && carries_doublet(experiment)) return held(instrument.setup_wavelength_2);
    if (item == kWavelengthRatioItem && carries_doublet(experiment)) return held(instrument.setup_wavelength_2_to_1_ratio);
    if (carries_dtof(experiment)) {
        if (item == kDtofOffsetItem) return &instrument.calib_d_to_tof_offset;
        if (item == kDtofLinearItem) return &instrument.calib_d_to_tof_linear;
        if (item == kDtofQuadraticItem) return &instrument.calib_d_to_tof_quadratic;
    }
    return nullptr;
}

namespace {
// Whether `experiment` knows an essential item, as essential_values says: a value asked with another is known with it.
bool item_known(const ExperimentBase& experiment, const std::string& item) {
    for (const EssentialValue& value : essential_values(experiment))
        if (value.item == item) return value.known;
    return false;
}
}  // namespace

namespace {
// Whether crysta's detector reads the experiment: a powder with measured data.
bool detectable(const ExperimentBase& experiment) {
    return !experiment.reflections && experiment.data && !experiment.calculation_only &&
           experiment.experiment_type.effective_sample_form() == SampleFormEnum::POWDER;
}
}  // namespace

std::optional<DetectedRegion> detect_direct_beam(const ExperimentBase& experiment) {
    if (!carries_wavelength(experiment)) return std::nullopt;
    for (const DetectedRegion& found : detect_excluded_regions(experiment))
        if (!found.unmeasured) return found;
    return std::nullopt;
}

std::vector<DetectedRegion> detect_excluded_regions(const ExperimentBase& experiment) {
    std::vector<DetectedRegion> regions;
    if (!experiment.pending_axis.empty() || !detectable(experiment)) return regions;  // or not yet on its axis
    const bool cw = carries_wavelength(experiment);
    const std::vector<double> x = experiment.data->axis();
    const std::vector<double>& su = experiment.data->intensity_meas_su.get();
    const std::vector<std::pair<double, double>> unmeasured = unmeasured_regions(x, su);
    // The first measured point, which a region at the pattern's start reaches.
    const auto weighted = std::find_if(su.begin(), su.end(), [](double value) { return value != 0.0; });
    const std::size_t first = weighted == su.end() ? 0 : static_cast<std::size_t>(weighted - su.begin());
    for (const auto& found : direct_beam_regions(cw, x, experiment.data->intensity_meas.get(), su)) {
        DetectedRegion region;
        region.start = found.first;
        region.end = found.second;
        region.unmeasured = std::find(unmeasured.begin(), unmeasured.end(), found) != unmeasured.end();
        region.reason = region.unmeasured  ? "not measured"
                        : cw               ? "the pattern begins in the direct beam and falls to its own level"
                        : found.first <= x[first] ? "the pattern's first points scatter by more than a third of their level"
                                               : "the pattern's last points scatter by more than a third of their level";
        regions.push_back(region);
    }
    return regions;
}

std::vector<std::pair<double, double>> unmeasured_runs(const ExperimentBase& experiment,
                                                       const std::vector<std::pair<double, double>>& excluded) {
    if (!detectable(experiment)) return {};
    return unmeasured_regions(experiment.data->axis(), experiment.data->intensity_meas_su.get(), excluded);
}

std::vector<std::pair<double, double>> unfitted_ranges(const ExperimentBase& experiment) {
    std::vector<std::pair<double, double>> ranges = excluded_region_ranges(experiment.excluded_regions);
    const std::vector<std::pair<double, double>> runs = unmeasured_runs(experiment, ranges);
    ranges.insert(ranges.end(), runs.begin(), runs.end());
    return ranges;
}

ItemVec<ExcludedRegion> unfitted_rows(const ExperimentBase& experiment) {
    ItemVec<ExcludedRegion> rows = experiment.excluded_regions;
    for (const auto& [start, end] : unmeasured_runs(experiment, excluded_region_ranges(rows)))
        rows.push_back(ExcludedRegion(start, end));
    return rows;
}

std::vector<std::pair<double, double>> exclude_unmeasured_points(ExperimentBase& experiment) {
    if (!experiment.pending_axis.empty()) return {};  // not yet on its axis
    std::vector<std::pair<double, double>> added =
        unmeasured_runs(experiment, excluded_region_ranges(experiment.excluded_regions));
    for (const auto& [start, end] : added) experiment.excluded_regions.push_back(ExcludedRegion(start, end));
    return added;
}

void release_unmeasured_regions(ExperimentBase& experiment) {
    const std::vector<std::pair<double, double>> runs = unmeasured_runs(experiment);
    for (std::size_t i = experiment.excluded_regions.size(); i-- > 0;) {
        const ExcludedRegion& region = *experiment.excluded_regions[i];
        if (std::find(runs.begin(), runs.end(), std::pair(region.first.get(), region.second.get())) != runs.end())
            experiment.excluded_regions.erase_at(i);
    }
}

std::optional<ItemVec<ExcludedRegion>> regions_for_data(const ExperimentBase& experiment, const PdDataBase& next) {
    if (experiment.reflections || experiment.experiment_type.effective_sample_form() != SampleFormEnum::POWDER)
        return std::nullopt;
    const std::vector<std::pair<double, double>> before = excluded_region_ranges(experiment.excluded_regions);
    const std::vector<std::pair<double, double>> old = unmeasured_runs(experiment);
    const auto stays = [&old](const std::pair<double, double>& range) {
        return std::find(old.begin(), old.end(), range) == old.end();
    };
    std::vector<std::pair<double, double>> after;
    std::copy_if(before.begin(), before.end(), std::back_inserter(after), stays);
    const std::vector<std::pair<double, double>> runs = unmeasured_regions(next.axis(), next.intensity_meas_su.get(), after);
    after.insert(after.end(), runs.begin(), runs.end());
    if (after == before) return std::nullopt;
    ItemVec<ExcludedRegion> rows = experiment.excluded_regions;
    for (std::size_t i = rows.size(); i-- > 0;)
        if (!stays(before[i])) rows.erase_at(i);
    for (const auto& [start, end] : runs) rows.push_back(ExcludedRegion(start, end));
    return rows;
}

void replace_measured_data(ExperimentBase& experiment, PdDataBase next) {
    if (auto regions = regions_for_data(experiment, next)) experiment.excluded_regions = std::move(*regions);
    experiment.data = std::move(next);
    experiment.calculation_only = false;
}

DataLoadOptions default_load_options(const ExperimentBase& loaded) {
    // Every step on, whatever the experiment holds (the owner, 2026-11-30): the steps belong to the loaded data.
    DataLoadOptions options;
    for (const DetectedRegion& found : detect_excluded_regions(loaded)) options.regions.emplace_back(found.start, found.end);
    return options;
}

void check_load_options(const Project& project, std::size_t index, const DataLoadOptions& options) {
    if (index >= project.experiments.size()) throw std::out_of_range("the experiment is not in the project");
    check_regions(options);
    if (options.essentials.empty()) return;
    const auto refusals = load_option_refusals(project, index, options);
    if (!refusals.empty()) throw std::invalid_argument(refusals.front().second);
}

std::vector<std::pair<std::string, std::string>> load_option_refusals(const Project& project, std::size_t index,
                                                                      const DataLoadOptions& options) {
    if (index >= project.experiments.size()) throw std::out_of_range("the experiment is not in the project");
    return LoadOptionCheck(project).refusals(*project.experiments[index], options);
}

std::string LoadOptionCheck::reach_refusal(const BraggPdExperiment& pattern, bool second, double value) {
    if (!scratch_) scratch_ = snapshot_for_work(project_).project;
    const std::vector<ItemVec<BraggPdExperiment>::Ptr> others(scratch_->experiments.begin(), scratch_->experiments.end());
    std::vector<ItemVec<BraggPdExperiment>::Ptr> held = others;
    const std::string key = KeyTraits<BraggPdExperiment>::canonical(pattern.name);
    const auto same = std::find_if(held.begin(), held.end(), [&key](const auto& each) {
        return KeyTraits<BraggPdExperiment>::canonical(each->name) == key;
    });
    const auto at = static_cast<std::size_t>(same - held.begin());
    auto own = std::make_shared<BraggPdExperiment>(pattern);
    own->computed_source.reset();
    if (same == held.end()) held.push_back(std::move(own));
    else *same = std::move(own);
    scratch_->experiments.assign(std::move(held));
    scratch_->adopt_experiments();
    // What follows from the wavelength is worked out again at the next check, so only the experiment is put back.
    std::string refusal = wavelength_refusal_in(*scratch_, at, second, value);
    scratch_->experiments.assign(others);
    scratch_->adopt_experiments();
    return refusal;
}

std::vector<std::pair<std::string, std::string>> LoadOptionCheck::refusals(const BraggPdExperiment& pattern,
                                                                           const DataLoadOptions& options) {
    std::vector<std::pair<std::string, std::string>> refusals;
    // On a copy: the check engages an absent parameter.
    BraggPdExperiment experiment(pattern);
    CalibrationWrites writes;
    for (const auto& [item, value] : options.essentials) {
        if (item_known(experiment, item)) continue;  // the experiment knows it: the answer is not for it
        try {
            check_essential(experiment, item, value, [&](const Parameter& parameter) {
                return reach_refusal(experiment, parameter.spec == &spec::instrument_wavelength_2, value);
            });
        } catch (const std::exception& refusal) {
            refusals.emplace_back(item, refusal.what());
        }
        writes.emplace_back(item, value);
    }
    for (auto& refusal : calibration_refusals(experiment, writes))
        if (std::none_of(refusals.begin(), refusals.end(), [&](const auto& held) { return held.first == refusal.first; }))
            refusals.push_back(std::move(refusal));
    return refusals;
}

DataLoadOutcome apply_load_options(Project& project, std::size_t index, const DataLoadOptions& options) {
    if (index >= project.experiments.size()) throw std::out_of_range("the experiment is not in the project");
    ExperimentBase& experiment = *project.experiments[index];
    DataLoadOutcome outcome;
    check_regions(options);
    // The essential values, each checked before any is written, only where the experiment does not know its own.
    std::vector<std::pair<std::string, double>> writes;
    for (const auto& [item, value] : options.essentials) {
        if (item_known(experiment, item)) continue;
        check_essential(experiment, item, value,
                        [&](const Parameter& parameter) { return wavelength_refusal(project, parameter, value); });
        writes.emplace_back(item, value);
    }
    // The one calibration check (edi ADR-0126), on all of the answers together, before the first write.
    {
        CalibrationWrites checked(writes.begin(), writes.end());
        if (const auto refusals = calibration_refusals(experiment, checked); !refusals.empty())
            throw std::invalid_argument(refusals.front().second);
    }
    // The loaded grid under the calibration the answers complete, before any is written.
    if (const BraggPdExperiment& powder = *project.experiments[index];
        powder.data.has_value() && !powder.calculation_only) {
        BraggPdExperiment checked(powder);
        for (const auto& [item, value] : writes)
            assign_value(*essential_parameter(checked, item), value);
        // A NeXus Q or d axis waiting for these answers is checked as the TOF it becomes, not as read.
        // Still unconverted, it is refused below for what is missing.
        if (missing_essential_values(checked).empty()) convert_pending_axis(checked);
        if (checked.pending_axis.empty())
            refuse_ikeda_carpenter_grid(
                checked, *checked.data,
                checked.data_file.empty() ? checked.name.value() : checked.data_file);
    }
    for (const auto& [item, value] : writes) assign_value(*essential_parameter(experiment, item), value);
    for (const EssentialValue& value : essential_values(experiment))
        for (const auto& [item, written] : writes)
            if (value.item == item) outcome.essentials.push_back(value);
    // What the data needs must be known once the load is in, whoever answered: an experiment still holding a
    // placeholder refuses the load, explicit and silent publication alike.
    for (const EssentialValue& value : missing_essential_values(experiment))
        throw std::invalid_argument("the " + value.label + " of '" + experiment.name.value() +
                                    "' is not known: enter it before loading measured data");
    // A NeXus Q or d axis kept for the answers above becomes the experiment's x now.
    convert_pending_axis(*project.experiments[index]);
    if (!measured(experiment)) return outcome;
    // The background belongs to a powder pattern; a single crystal's reflections have none to estimate. A single
    // crystal's load runs the scale only, neither the regions nor the background (the owner, 2026-12-03).
    const bool powder = experiment.experiment_type.effective_sample_form() == SampleFormEnum::POWDER;
    const bool pattern = experiment.data.has_value() && !experiment.calculation_only && !experiment.reflections;
    // 1. The excluded regions: the step's result for the new data in place of the experiment's, the detected regions
    // or none (the owner, 2026-11-30: the regions belong to the data).
    if (powder) {
        outcome.noisy_ends = !carries_wavelength(experiment);
        if (options.excluded_regions) {
            outcome.regions_replaced = experiment.excluded_regions.size();
            experiment.excluded_regions.assign(std::vector<ItemVec<ExcludedRegion>::Ptr>{});
            for (const auto& [start, end] : options.regions) {
                experiment.excluded_regions.push_back(ExcludedRegion(start, end));
                outcome.regions.emplace_back(start, end);
            }
        }
        // The points that were never measured are not a choice: no fit takes them. With the step off, or on an axis
        // converted above, their regions are added here.
        for (const auto& added : exclude_unmeasured_points(experiment)) outcome.regions.push_back(added);
        const std::vector<std::pair<double, double>> unmeasured = unmeasured_runs(experiment);
        for (const auto& region : outcome.regions)
            if (std::find(unmeasured.begin(), unmeasured.end(), region) != unmeasured.end())
                outcome.unmeasured.push_back(region);
    }
    // 2. The background: one estimate for the data now held, as every calculation in Auto runs first (ADR-0040 §5),
    // on a copy where no other experiment is due, so nothing else is estimated or refused; only this experiment's
    // points or terms come back, as plain values. The mode stays as it was: a manual experiment stays manual (the
    // owner, 2026-12-10).
    if (options.background && pattern) {
        // The whole state as it was: an estimate that is refused, or that has nothing to estimate from, gives it back,
        // the mode and the record included, so the live project is not left with a stale record that the next edit's
        // refresh would retry on the GUI thread.
        const BackgroundState kept = capture_background(experiment);
        set_background_estimate_mode(experiment, "auto");
        invalidate_background_estimate(experiment);
        try {
            Project probe(project);
            for (std::size_t i = 0; i < probe.experiments.size(); ++i)
                if (i != index) retain_background_estimate(*probe.experiments[i]);
            std::vector<std::pair<std::string, std::string>> reasons;
            std::string reason;
            if (refresh_background_estimates(probe, &reasons)) {
                BackgroundState estimated = capture_background(*probe.experiments[index]);
                if (kept.mode != std::optional<std::string>("auto")) {
                    estimated.mode = kept.mode;
                    estimated.inputs = kept.inputs;
                    estimated.written = kept.written;
                }
                restore_background(experiment, estimated);
                outcome.background_estimated = true;
            } else {
                // Nothing to estimate from (every point excluded): the background stays as it was, retained against
                // the data now held (the unchecked step's rule), and the line says why.
                restore_background(experiment, kept);
                retain_background_estimate(experiment);
                reason = "the background was not estimated: the excluded regions leave no measured point";
            }
            for (const auto& [name, said] : reasons)
                if (name == experiment.name.value()) reason = said;
            outcome.background_note = reason;
        } catch (const std::exception& refusal) {
            // An estimate the engine refuses leaves the background as it was, said in Messages, and retained against
            // the data now held: the next live edit does not retry what was refused on the same input.
            restore_background(experiment, kept);
            retain_background_estimate(experiment);
            outcome.background_note = refusal.what();
        }
    } else if (options.background && powder) {
        outcome.background_note = "the background is not estimated for reflections";
    } else if (background_estimate_mode(experiment) == "auto") {
        retain_background_estimate(experiment);
        outcome.background_kept = true;
    }
    // 3. The scale, without the starting background point the standalone factor adds (the background step owns the
    // background).
    if (options.scale) outcome.scaled = apply_common_scale(project, index, false);
    return outcome;
}

}  // namespace edi
