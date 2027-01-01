// SPDX-License-Identifier: BSD-3-Clause
#include "edi/data_load.hpp"

#include <type_traits>
#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <limits>
#include <memory>
#include <map>
#include <set>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <string>

#include "crysta/su_format.hpp"
#include "edi/ascii_text.hpp"
#include "edi/background_estimate.hpp"
#include "edi/calculation.hpp"
#include "edi/display.hpp"
#include "edi/io.hpp"
#include "number_token.hpp"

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

std::vector<std::size_t> loaded_bank_order(const std::vector<const BraggPdExperiment*>& loaded,
                                           const std::vector<std::string>& measurements) {
    std::vector<std::size_t> order(loaded.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::map<std::string, std::vector<std::size_t>> banks;  // the places of each measurement's
    for (const std::size_t at : order) banks[measurements.at(at)].push_back(at);
    for (const auto& [measurement, places] : banks) {
        const auto all = [&](const auto& holds) {
            return std::ranges::all_of(places, [&](std::size_t at) { return holds(*loaded[at]); });
        };
        if (!all([](const BraggPdExperiment& bank) { return carries_dtof(bank); })) continue;
        const bool angles =
            all([](const BraggPdExperiment& bank) { return bank.declared_angle.has_value(); });
        const bool difcs =
            all([](const BraggPdExperiment& bank) { return bank.declared_difc.has_value(); });
        std::vector<std::size_t> sorted = places;
        std::ranges::stable_sort(sorted, [&](std::size_t a, std::size_t b) {
            if (angles) return *loaded[a]->declared_angle > *loaded[b]->declared_angle;
            if (difcs) return *loaded[a]->declared_difc > *loaded[b]->declared_difc;
            return natural_less(loaded[a]->name.value(), loaded[b]->name.value());
        });
        for (std::size_t k = 0; k < places.size(); ++k) order[places[k]] = sorted[k];
    }
    return order;
}

std::string doublet_refusal(double wavelength_2, double ratio) {
    if (ratio == 0.0 || wavelength_2 > 0.0) return {};
    return "An intensity ratio of " + std::format("{:g}", ratio) +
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
// The pattern crysta's detector reads: that of a powder with measured data; null when it reads none.
const PdDataBase* detectable_data(const ExperimentBase& experiment) {
    if (experiment.reflections || !experiment.data || experiment.calculation_only ||
        experiment.experiment_type.effective_sample_form() != SampleFormEnum::POWDER)
        return nullptr;
    return &*experiment.data;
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
    const PdDataBase* const data = detectable_data(experiment);
    if (!experiment.pending_axis.empty() || data == nullptr) return regions;  // or not yet on its axis
    const bool cw = carries_wavelength(experiment);
    const std::vector<double> x = data->axis();
    const std::vector<double>& su = data->intensity_meas_su.get();
    const std::vector<std::pair<double, double>> unmeasured = unmeasured_regions(x, su);
    // The first measured point, which a region at the pattern's start reaches.
    const auto weighted = std::find_if(su.begin(), su.end(), [](double value) { return value != 0.0; });
    const std::size_t first = weighted == su.end() ? 0 : static_cast<std::size_t>(weighted - su.begin());
    for (const auto& found : direct_beam_regions(cw, x, data->intensity_meas.get(), su)) {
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
    const PdDataBase* const data = detectable_data(experiment);
    if (data == nullptr) return {};
    return unmeasured_regions(data->axis(), data->intensity_meas_su.get(), excluded);
}

std::vector<PointExclusion> point_exclusions(const ExperimentBase& experiment) {
    if (!experiment.data) return {};
    static const std::vector<double> kNone;
    const PdDataBase* const measured = detectable_data(experiment);
    return point_exclusions(experiment.data->axis(), measured != nullptr ? measured->intensity_meas_su.get() : kNone,
                            excluded_region_ranges(experiment.excluded_regions));
}

std::size_t unmeasured_points(const ExperimentBase& experiment) {
    const auto rows = point_exclusions(experiment);
    return static_cast<std::size_t>(std::ranges::count_if(rows, [](const auto& row) { return row.unmeasured; }));
}

std::vector<std::pair<double, double>> joined_ranges(std::vector<std::pair<double, double>> ranges) {
    std::erase_if(ranges, [](const auto& range) { return !std::isfinite(range.first) || !std::isfinite(range.second); });
    for (auto& [low, high] : ranges)
        if (low > high) std::swap(low, high);
    std::sort(ranges.begin(), ranges.end());
    std::vector<std::pair<double, double>> joined;
    for (const auto& range : ranges) {
        if (!joined.empty() && range.first <= joined.back().second) {
            joined.back().second = std::max(joined.back().second, range.second);
        } else {
            joined.push_back(range);
        }
    }
    return joined;
}

std::vector<char> line_breaks(const std::vector<double>& x, const std::vector<char>& out,
                              const std::vector<std::pair<double, double>>& ranges) {
    std::vector<char> breaks(x.size(), 0);
    const std::vector<std::pair<double, double>> joined = joined_ranges(ranges);
    if (joined.empty()) return breaks;
    double before = std::numeric_limits<double>::quiet_NaN();
    for (std::size_t row = 0; row < x.size(); ++row) {
        if (!std::isfinite(x[row]) || (row < out.size() && out[row] != 0)) continue;
        if (std::isfinite(before)) {
            const double low = std::min(before, x[row]), high = std::max(before, x[row]);
            const auto range = std::upper_bound(joined.begin(), joined.end(), low,
                                                [](double value, const auto& one) { return value < one.second; });
            breaks[row] = range != joined.end() && range->first < high ? 1 : 0;
        }
        before = x[row];
    }
    return breaks;
}

namespace {
// How many of `x` lie in each of `runs`, which come in order and apart.
std::vector<std::size_t> rows_in(const std::vector<double>& x, const std::vector<std::pair<double, double>>& runs) {
    std::vector<std::size_t> count(runs.size(), 0);
    for (const double value : x) {
        const auto run = std::lower_bound(runs.begin(), runs.end(), value,
                                          [](const auto& one, double at) { return one.second < at; });
        if (run != runs.end() && run->first <= value) ++count[static_cast<std::size_t>(run - runs.begin())];
    }
    return count;
}
}  // namespace

std::vector<std::pair<double, double>> line_gaps(const std::vector<double>& x,
                                                 std::vector<std::pair<double, double>> regions,
                                                 const std::vector<std::pair<double, double>>& runs) {
    const std::vector<std::pair<double, double>> apart = joined_ranges(runs);
    const std::vector<std::size_t> count = rows_in(x, apart);
    for (std::size_t run = 0; run < apart.size(); ++run)
        if (count[run] > kBridgedRows) regions.push_back(apart[run]);
    return regions;
}

std::string UnmeasuredLine::count_text() const {
    return places == 1 ? std::string() : std::to_string(points) + " points in " + std::to_string(places) + " places";
}

std::vector<UnmeasuredLine> unmeasured_lines(const ExperimentBase& experiment,
                                             const std::vector<std::pair<double, double>>& excluded) {
    const std::vector<std::pair<double, double>> runs = joined_ranges(unmeasured_runs(experiment, excluded));
    if (runs.empty() || !experiment.data) return {};
    const std::vector<std::size_t> count = rows_in(experiment.data->axis(), runs);
    if (runs.size() > kNamedPlaces)
        return {{runs.front().first, runs.back().second, std::accumulate(count.begin(), count.end(), std::size_t{0}),
                 runs.size()}};
    std::vector<UnmeasuredLine> lines;
    lines.reserve(runs.size());
    for (std::size_t run = 0; run < runs.size(); ++run)
        lines.push_back({runs[run].first, runs[run].second, count[run], 1});
    return lines;
}

std::vector<std::pair<double, double>> unfitted_ranges(const ExperimentBase& experiment) {
    std::vector<std::pair<double, double>> ranges = excluded_region_ranges(experiment.excluded_regions);
    const std::vector<std::pair<double, double>> runs = unmeasured_runs(experiment, ranges);
    ranges.insert(ranges.end(), runs.begin(), runs.end());
    return ranges;
}

DataLoadOptions default_load_options(const ExperimentBase& loaded) {
    // Every step on, whatever the experiment holds (the owner, 2026-11-30): the steps belong to the loaded data.
    DataLoadOptions options;
    for (const DetectedRegion& found : detect_excluded_regions(loaded))
        if (!found.unmeasured) options.regions.emplace_back(found.start, found.end);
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

namespace {

// The essential values, each checked before any is written, only where the experiment does not know its own.
std::vector<std::pair<std::string, double>> checked_essentials(const Project& project, ExperimentBase& experiment,
                                                               const DataLoadOptions& options) {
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
    return writes;
}

// The loaded grid under the calibration the answers complete, before any is written.
void check_loaded_grid(const BraggPdExperiment& powder, const std::vector<std::pair<std::string, double>>& writes) {
    if (powder.data.has_value() && !powder.calculation_only) {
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
}

// Writes the checked answers and returns them as the experiment then holds them.
std::vector<EssentialValue> write_essentials(ExperimentBase& experiment,
                                             const std::vector<std::pair<std::string, double>>& writes) {
    for (const auto& [item, value] : writes) {
        Parameter* const written = essential_parameter(experiment, item);
        assign_value(*written, value);
        if (written == &experiment.instrument.calib_d_to_tof_linear)
            experiment.declared_difc = value;
    }
    std::vector<EssentialValue> written_values;
    for (const EssentialValue& value : essential_values(experiment))
        for (const auto& [item, written] : writes)
            if (value.item == item) written_values.push_back(value);
    return written_values;
}

}  // namespace

void forget_essential_values(ExperimentBase& experiment) {
    if (carries_doublet(experiment)) {
        experiment.instrument.setup_wavelength_2.reset();
        experiment.instrument.setup_wavelength_2_to_1_ratio.reset();
    }
    for (const EssentialValue& value : essential_values(experiment))
        if (!value.optional) essential_parameter(experiment, value.item)->placeholder = true;
}

void set_essential_values(BraggPdExperiment& experiment, const Project& project,
                          const std::vector<std::pair<std::string, double>>& values) {
    DataLoadOptions options;
    options.essentials = values;
    LoadOptionCheck check(project);
    if (const auto refusals = check.refusals(experiment, options); !refusals.empty())
        throw std::invalid_argument(refusals.front().second);
    write_essentials(experiment, values);
}

namespace {

// What the data needs must be known once the load is in, whoever answered: an experiment still holding a
// placeholder refuses the load, explicit and silent publication alike.
void refuse_missing_essentials(const ExperimentBase& experiment) {
    for (const EssentialValue& value : missing_essential_values(experiment))
        throw std::invalid_argument("the " + value.label + " of '" + experiment.name.value() +
                                    "' is not known: enter it before loading measured data");
}

// The regions of the load in place of the experiment's.
void replace_excluded_regions(ExperimentBase& experiment, const DataLoadOptions& options, DataLoadOutcome& outcome) {
    outcome.regions_replaced = experiment.excluded_regions.size();
    experiment.excluded_regions.assign(std::vector<ItemVec<ExcludedRegion>::Ptr>{});
    for (const auto& [start, end] : options.regions) {
        experiment.excluded_regions.push_back(ExcludedRegion(start, end));
        outcome.regions.emplace_back(start, end);
    }
}

// One background estimate for the data now held, made on a copy of the project.
void estimate_loaded_background(const Project& project, std::size_t index, ExperimentBase& experiment,
                                bool fitted, DataLoadOutcome& outcome) {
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
        const bool zeros = experiment.data && only_zero_counts(experiment.data->intensity_meas.get());
        if (!zeros && refresh_background_estimates(probe, &reasons)) {
            BackgroundState estimated = capture_background(*probe.experiments[index]);
            if (kept.mode != std::optional<std::string>("auto")) {
                estimated.mode = kept.mode;
                estimated.inputs = kept.inputs;
                estimated.written = kept.written;
            }
            restore_background(experiment, estimated);
            outcome.background_estimated = true;
            const std::vector<double> before = background_values(kept);
            outcome.background_replaced = !before.empty() && before != background_values(estimated);
            outcome.fitted_background_replaced = outcome.background_replaced && fitted;
        } else {
            // Nothing to estimate from (every point excluded): the background stays as it was, retained against
            // the data now held (the unchecked step's rule), and the line says why.
            restore_background(experiment, kept);
            retain_background_estimate(experiment);
            reason = zeros
                         ? "the background was not estimated: every count is zero"
                         : "the background was not estimated: the excluded regions leave no measured point";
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
}

}  // namespace

std::vector<double> background_values(const BackgroundState& state) {
    std::vector<double> values;
    for (const auto& point : state.points) values.insert(values.end(), {point.position.get(), point.intensity.value.get()});
    for (const auto& term : state.terms) values.insert(values.end(), {static_cast<double>(term.order.get()), term.coef.value.get()});
    return values;
}

namespace {
bool given_by_fit(const Parameter& value) { return !value.uncertainty.get().is_none(); }

// Whether the value is a fit's number as a file has it once the parameter is fixed: in the digits of its uncertainty by
// either rounding rule, which can have changed since, or in the six of a value without one. Some versions wrote the
// list in the digits of the uncertainty and the value in six: a value of six digits is then rounded as the list was.
bool saved_as(const Parameter& value, const FittedParameter& row) {
    const double fitted = row.value.get();
    const double now = value.value.get();
    if (!std::isfinite(fitted) || !std::isfinite(now)) return false;
    if (crysta::round_plain(fitted) == now) return true;
    const std::optional<double> su = row.uncertainty.get().number();
    if (!value.spec || !su || *su <= 0.0 || !std::isfinite(*su)) return false;
    const auto rounded_to = [&](double from, double to, const char* rule) {
        double number = 0.0;
        const std::string text = fitted_text(uid_of(*value.spec), from, *su, rule).value;
        return detail::read_number(text, number) == detail::NumberToken::ok && number == to;
    };
    const bool six_digits = crysta::round_plain(now) == now;
    return std::ranges::any_of(std::array{"iucr_19", "iucr_99"}, [&](const char* rule) {
        return rounded_to(fitted, now, rule) || (six_digits && rounded_to(now, fitted, rule));
    });
}

bool holds_row(const Parameter& value, const FittedParameter& row) {
    return row.value.get() == value.value.get() || saved_as(value, row);
}

// Whether the fit's list gives a background value of the experiment as it is now: a fixed one is saved without its
// uncertainty. Only the list's own number for that row counts, in all its digits or as it is saved: an estimate's rows
// have the same names, and one near a fitted value is no fitted value. Asked at each step of a drag, so by the names'
// first part, not by a walk over every parameter.
bool background_listed(const Project& project, const ExperimentBase& experiment) {
    const auto& members = project.fit_result.members;
    if (members.empty() || (experiment.background.empty() && experiment.background_terms.empty())) return false;
    const std::string prefix = datablock_key(experiment.name.value(), "experiment") + ".background.";
    std::map<std::string, const FittedParameter*> rows;
    for (const auto& row : members)
        if (row->unique_name.value().starts_with(prefix)) rows.emplace(row->unique_name.value().substr(prefix.size()), row.get());
    if (rows.empty()) return false;
    const auto listed = [&](const std::string& name, const Parameter& value) {
        const auto row = rows.find(name);
        return row != rows.end() && holds_row(value, *row->second);
    };
    return std::ranges::any_of(experiment.background, [&](const auto& point) { return listed(point->id.value() + ".intensity", point->intensity); }) ||
           std::ranges::any_of(experiment.background_terms, [&](const auto& term) { return listed(term->id.value() + ".coef", term->coef); });
}
}  // namespace

crysta::Uncertainty fit_uncertainty(const Project& project, const ExperimentBase& experiment, const Parameter& parameter) {
    if (given_by_fit(parameter) || parameter.spec == nullptr) return parameter.uncertainty.get();
    const FittedParameter* row =
        project.fit_result.member(datablock_key(experiment.name.value(), "experiment") + "." + uid_of(*parameter.spec));
    return row != nullptr && holds_row(parameter, *row) ? row->uncertainty.get() : crysta::Uncertainty::none();
}

std::map<std::string, std::vector<double>> fitted_backgrounds(const Project& project) {
    std::map<std::string, std::vector<double>> fitted;
    for (const auto& experiment : project.experiments)
        if (std::ranges::any_of(experiment->background, [](const auto& point) { return given_by_fit(point->intensity); }) ||
            std::ranges::any_of(experiment->background_terms, [](const auto& term) { return given_by_fit(term->coef); }) ||
            background_listed(project, *experiment))
            fitted.emplace(experiment->name.value(), background_values(capture_background(*experiment)));
    return fitted;
}

std::map<std::string, std::vector<double>> due_backgrounds(std::map<std::string, std::vector<double>> fitted,
                                                           const Project& project) {
    for (const auto& experiment : project.experiments)
        if (const auto own = fitted.find(experiment->name.value());
            own != fitted.end() && !background_estimate_due(*experiment))
            fitted.erase(own);
    return fitted;
}

std::vector<std::string> replaced_backgrounds(const std::map<std::string, std::vector<double>>& fitted,
                                              const Project& project) {
    std::vector<std::string> replaced;
    for (const auto& experiment : project.experiments) {
        const auto before = fitted.find(experiment->name.value());
        if (before != fitted.end() && before->second != background_values(capture_background(*experiment)))
            replaced.push_back(experiment->name.value());
    }
    return replaced;
}

DataLoadOutcome apply_load_options(Project& project, std::size_t index, const DataLoadOptions& options) {
    const auto fitted = fitted_backgrounds(project);
    return apply_load_options(project, index, options,
                              index < project.experiments.size() && fitted.contains(project.experiments[index]->name.value()));
}

DataLoadOutcome apply_load_options(Project& project, std::size_t index, const DataLoadOptions& options,
                                   bool fitted) {
    if (index >= project.experiments.size()) throw std::out_of_range("the experiment is not in the project");
    ExperimentBase& experiment = *project.experiments[index];
    DataLoadOutcome outcome;
    check_regions(options);
    const std::vector<std::pair<std::string, double>> writes = checked_essentials(project, experiment, options);
    check_loaded_grid(*project.experiments[index], writes);
    outcome.essentials = write_essentials(experiment, writes);
    refuse_missing_essentials(experiment);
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
        if (options.excluded_regions) replace_excluded_regions(experiment, options, outcome);
        // The points that were never measured are not a choice and no row of the experiment: no fit takes them, whatever
        // the step did. They are only reported, those inside a stored region too.
        outcome.unmeasured = unmeasured_lines(experiment);
    }
    // 2. The background: one estimate for the data now held, as every calculation in Auto runs first (ADR-0040 §5),
    // on a copy where no other experiment is due, so nothing else is estimated or refused; only this experiment's
    // points or terms come back, as plain values. The mode stays as it was: a manual experiment stays manual (the
    // owner, 2026-12-10).
    if (options.background && pattern) {
        estimate_loaded_background(project, index, experiment, fitted, outcome);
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
