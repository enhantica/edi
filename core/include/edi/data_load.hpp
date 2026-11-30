// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_DATA_LOAD_HPP
#define EDI_DATA_LOAD_HPP

// Loading measured data (edi ADR-0117): the values an experiment's type needs that a data file cannot supply, and the
// automatic starting steps a load offers, applied with the data in its one undo step.

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "edi/model.hpp"
#include "edi/selectors.hpp"

namespace edi {

/// A new experiment's starting wavelength and d-to-TOF conversion (simulation_experiment): values no instrument
/// supplies, so an experiment still holding one has not been told its own yet, and a measured-data load asks for it.
inline constexpr double kStartWavelength = 1.0;
inline constexpr double kStartDtofLinear = 7000.0;

/// One value an experiment's type needs that a measured-data file cannot supply (ADR-0117 §1).
struct EssentialValue {
    std::string item;   ///< `category.name`: instrument.setup_wavelength or instrument.calib_d_to_tof_linear
    std::string label;  ///< in words, as the Main tab names it
    std::string unit;
    double value = 0.0;  ///< the experiment's current value, what the popup prefills
    bool known = false;  ///< set by the user, a file or a project: not asked
};

/// The essential values of `experiment`'s type, each with whether it is known: the wavelength of constant-wavelength
/// powder and single-crystal data, the linear d-to-TOF conversion of time-of-flight powder data. None for a type that
/// needs nothing a file lacks (a time-of-flight single crystal).
std::vector<EssentialValue> essential_values(const ExperimentBase& experiment);
/// Those not known: what a load asks.
std::vector<EssentialValue> missing_essential_values(const ExperimentBase& experiment);
/// The parameter an essential item names, engaged when the experiment's type carries it; null otherwise.
Parameter* essential_parameter(ExperimentBase& experiment, const std::string& item);

/// An excluded region a detector proposes, with why.
struct DetectedRegion {
    double start = 0.0;
    double end = 0.0;
    std::string reason;
};
/// The low-angle direct-beam region of a constant-wavelength powder pattern, as crysta detects it (crysta ADR-0139):
/// the beam's edge falling from the lowest angles down to the pattern's own level. None when the edge is not clearly
/// present, and never for time-of-flight or single-crystal data (ADR-0117 §3).
std::optional<DetectedRegion> detect_direct_beam(const ExperimentBase& experiment);
/// crysta's detector (crysta ADR-0139) on a pattern's arrays: `x` ascending, `y` its intensities; zero or more
/// `[start, end]` regions in x units, none for time-of-flight data. The adapter's one contact for it.
std::vector<std::pair<double, double>> direct_beam_regions(bool constant_wavelength, const std::vector<double>& x,
                                                           const std::vector<double>& y);

/// The choices a measured-data load applies with the data, in its one undo step (ADR-0117 §2).
struct DataLoadOptions {
    std::vector<std::pair<std::string, double>> essentials;  ///< item and value: the essential values to set
    bool excluded_regions = true;                            ///< add `regions` as ordinary excluded regions
    std::vector<std::pair<double, double>> regions;
    bool background = true;  ///< `_background_estimate.mode auto` and one estimate (ADR-0040)
    bool scale = true;       ///< the common phase-scale factor (ADR-0094)
};
/// The options a load starts from (the owner, 2026-11-30): every step on, the regions those the detector found (none
/// found, that step is off); a checked step's result stands in place of what the experiment held for earlier data.
DataLoadOptions default_load_options(const ExperimentBase& loaded);


/// What applying the options did, for Messages.
struct DataLoadOutcome {
    std::vector<EssentialValue> essentials;        ///< the values set, as written
    std::vector<std::pair<double, double>> regions;  ///< the excluded regions added
    std::size_t regions_replaced = 0;                ///< the excluded regions they replaced
    bool background_estimated = false;
    std::string background_note;  ///< why the calculated peaks were used or not, or why no estimate was made
    std::optional<CommonScaleOutcome> scaled;  ///< when the scale was asked, for an experiment with measured data
};
/// Applies `options` to experiment `index` of `project`, in this order: the essential values, the excluded regions, the
/// background estimate, the scale. The steps after the essential values do nothing for an experiment without measured
/// data. Throws std::invalid_argument, with nothing written, when an essential value is refused as the Main tab refuses
/// it (a wavelength the calculation cannot hold included) or a region ends before it starts.
DataLoadOutcome apply_load_options(Project& project, std::size_t index, const DataLoadOptions& options);

}  // namespace edi

#endif
