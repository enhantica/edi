// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_DATA_LOAD_HPP
#define EDI_DATA_LOAD_HPP

// Loading measured data (edi ADR-0126): the values an experiment's type needs that a data file cannot supply, and the
// automatic starting steps a load offers, worked out on a detached copy of the project and published with the data
// in its one undo step.

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "edi/model.hpp"
#include "edi/selectors.hpp"

namespace edi {

/// A new experiment's starting wavelength and d-to-TOF conversion (simulation_experiment), which it marks as
/// placeholders (Parameter::placeholder) until somebody sets them.
inline constexpr double kStartWavelength = 1.0;
inline constexpr double kStartDtofLinear = 7000.0;
/// A new time-of-flight experiment's starting detector angle, in degrees. A load says when a detector keeps it.
inline constexpr double kStartTwothetaBank = 90.0;

/// One value an experiment's type needs that a measured-data file cannot supply (ADR-0126 §1). A type's values are a
/// set read from one source (an X-ray tube's lines, a bank's d-to-TOF conversion): the first is the one a calculation
/// cannot do without, and the others are asked with it, so they count as known when it is.
struct EssentialValue {
    std::string item;   ///< `category.name`, e.g. instrument.setup_wavelength or instrument.calib_d_to_tof_linear
    std::string label;  ///< in words, as the Main tab names it
    std::string unit;
    double value = 0.0;  ///< the experiment's current value, what the popup prefills
    bool known = false;  ///< somebody set it (the user, a file, a project): present, positive and not a placeholder
    bool present = true;    ///< the experiment holds a value for it, so the popup has one to prefill
    bool optional = false;  ///< may be left empty: an X-ray tube's second line, absent for a single line
};

/// The order in which the banks of a time-of-flight measurement become experiments when they are
/// loaded (ADR-0134): the highest detector angle first; when some bank has none, the larger DIFC
/// first; when some has none of these either, by name, with numbers counted. Both are the values
/// the source declared. Banks alike keep the order given, and so does everything else. Banks with
/// the same entry in `measurements` are one measurement, ordered among their own places.
std::vector<std::size_t> loaded_bank_order(const std::vector<const BraggPdExperiment*>& loaded,
                                           const std::vector<std::string>& measurements);

/// The essential values of `experiment`'s type, each with whether it is known: the wavelength of constant-wavelength
/// data (for X-ray powder data with the second line and its intensity ratio), the d-to-TOF conversion of
/// time-of-flight powder data (offset, linear, quadratic). None for a type that needs nothing a file lacks (a
/// time-of-flight single crystal).
std::vector<EssentialValue> essential_values(const ExperimentBase& experiment);
/// Those not known: what a load asks.
std::vector<EssentialValue> missing_essential_values(const ExperimentBase& experiment);

// The X-ray pair's joint rule, the loader's (edi ADR-0126): a non-zero second to first intensity ratio needs a positive
// second wavelength, an absent one counting as 0. Empty when the pair is valid, else the refusal.
std::string doublet_refusal(double wavelength_2, double ratio);
// The calibration items' one check (edi ADR-0126): every writer of a wavelength, the X-ray pair or a d-to-TOF term
// (the popup's preflight and apply, the Main tab, Python's setters) passes it before its first write. `writes` are the
// values the writer gives the items of `experiment`, by item; nullopt clears an optional item, which then counts 0.
// Each value must be a number in its range, and the X-ray pair valid as the writes leave it together. Returns each
// refusal with the item it is shown at; none when the writes are valid. The interactive writers add the wavelength
// reach check (check_essential, the Main tab's) on top.
using CalibrationWrites = std::vector<std::pair<std::string, std::optional<double>>>;
std::vector<std::pair<std::string, std::string>> calibration_refusals(const ExperimentBase& experiment,
                                                                      const CalibrationWrites& writes);
// The calibration item `field` is in `experiment` (an OptionalParameter, a Parameter or the one an optional holds), or
// empty for any other field.
std::string calibration_item(const ExperimentBase& experiment, const void* field);
// Value writes by parameter: a number, or nullopt to clear an optional item.
using ValueWrites = std::vector<std::pair<const Parameter*, std::optional<double>>>;
// The check every value write passes before its first write, whoever writes (edi ADR-0126): each written calibration
// item against the experiment that holds it, with that experiment's other writes of the same call (calibration_refusals).
// The experiment is the one in `project` holding the parameter, else the one the parameter's handle reached (an
// experiment outside any project, as a Python factory returns it). A parameter that is no calibration item passes.
// The first refusal; empty when every write is valid.
std::string value_write_refusal(const Project* project, const ValueWrites& writes);
// value_write_refusal for one write.
std::string calibration_refusal(const Project& project, const Parameter& parameter, std::optional<double> value);
/// The parameter an essential item names, when the experiment's type carries it and it is engaged; null otherwise.
/// Reads only.
const Parameter* essential_item(const ExperimentBase& experiment, const std::string& item);

/// An excluded region a detector proposes, with why.
struct DetectedRegion {
    double start = 0.0;
    double end = 0.0;
    std::string reason;
    bool unmeasured = false;  ///< its points were never measured: each has an uncertainty of zero
};
/// The low-angle direct-beam region of a constant-wavelength powder pattern, as crysta detects it.
/// None when the edge is not clearly present, and never for time-of-flight or single-crystal data (ADR-0126 §4).
std::optional<DetectedRegion> detect_direct_beam(const ExperimentBase& experiment);
/// Every region the measured powder pattern asks to exclude, as crysta detects it: a constant-wavelength pattern's direct
/// beam, a time-of-flight pattern's unreliable ends (the owner, 2026-12-03), and in either the points that were never
/// measured. None for single-crystal data.
std::vector<DetectedRegion> detect_excluded_regions(const ExperimentBase& experiment);
/// crysta's detector on a pattern's arrays: `x` ascending, `y` its intensities; zero or more `[start, end]` regions
/// in x units; a time-of-flight pattern's unreliable ends; the points whose `uncertainty` is zero. The adapter's one
/// contact for it.
std::vector<std::pair<double, double>> direct_beam_regions(bool constant_wavelength, const std::vector<double>& x,
                                                           const std::vector<double>& y,
                                                           const std::vector<double>& uncertainty = {});
/// Why a fit leaves out a row of the measured data, by crysta's rule (ADR-0126). Both can hold.
struct PointExclusion {
    bool region = false;      ///< it lies in an excluded region, which is the user's
    bool unmeasured = false;  ///< its uncertainty is zero beside a positive one
    bool out() const { return region || unmeasured; }
};
/// One answer for each row. Whatever asks whether a row is in the fit asks this; the ranges below are for a list, a
/// chart's bands or another program's file. Of two rows at one x the measured one stays.
std::vector<PointExclusion> point_exclusions(const std::vector<double>& x, const std::vector<double>& uncertainty,
                                             const std::vector<std::pair<double, double>>& excluded = {});
std::vector<PointExclusion> point_exclusions(const ExperimentBase& experiment);
/// Which fitted rows a line does not join to the fitted row before them, as one of `ranges` lies between the two, whether
/// or not a row was sampled in it. One per row, in the order given; 0 for the first fitted row and for every row `out` marks.
std::vector<char> line_breaks(const std::vector<double>& x, const std::vector<char>& out,
                              const std::vector<std::pair<double, double>>& ranges);
/// `ranges` in order, each from its lower end, those that meet as one; a range without two finite ends is left out.
std::vector<std::pair<double, double>> joined_ranges(std::vector<std::pair<double, double>> ranges);
/// The longest run of neighbouring unmeasured rows, as empty bins between low counts, that a line is drawn across.
inline constexpr std::size_t kBridgedRows = 3;
/// The ranges a line of `x` breaks at: the user's `regions`, and the `runs` of unmeasured rows longer than kBridgedRows.
std::vector<std::pair<double, double>> line_gaps(const std::vector<double>& x,
                                                 std::vector<std::pair<double, double>> regions,
                                                 const std::vector<std::pair<double, double>>& runs);
/// The smallest and largest x of the measured rows: a row that was not measured needs no d-spacing.
std::pair<double, double> measured_axis_ends(const std::vector<double>& x, const std::vector<double>& uncertainty);
/// crysta's runs of points with an uncertainty of zero, less those `excluded` covers already. An x that a measured row
/// shares is in none.
std::vector<std::pair<double, double>> unmeasured_regions(const std::vector<double>& x,
                                                          const std::vector<double>& uncertainty,
                                                          const std::vector<std::pair<double, double>>& excluded = {});
/// The runs of `experiment`'s powder points that were never measured, on the axis its data have now, less those
/// `excluded` covers.
std::vector<std::pair<double, double>> unmeasured_runs(const ExperimentBase& experiment,
                                                       const std::vector<std::pair<double, double>>& excluded = {});
/// How many of `experiment`'s powder points were never measured, those in its excluded regions and the empty bins (no
/// counts, no uncertainty) included. A load's message leaves the empty bins out.
std::size_t unmeasured_points(const ExperimentBase& experiment);
/// What a fit of `experiment` leaves out: its excluded regions, which are the user's, then the runs of points that were
/// never measured outside them, worked out from the data it holds now and never stored (ADR-0126).
std::vector<std::pair<double, double>> unfitted_ranges(const ExperimentBase& experiment);
/// The most places with unmeasured points that Messages and the report name one by one.
inline constexpr std::size_t kNamedPlaces = 5;
/// One line about points that were not measured: one place, or all of them together when there are many.
struct UnmeasuredLine {
    double start = 0.0, end = 0.0;  ///< the first and last such point
    std::size_t points = 0;
    std::size_t places = 1;
    /// "312 points in 267 places"; empty for one place, whose ends say it all.
    std::string count_text() const;
};
/// What Messages and the report say of unmeasured_runs(experiment, excluded): a line for each run up to
/// kNamedPlaces, one line for all of them above it.
std::vector<UnmeasuredLine> unmeasured_lines(const ExperimentBase& experiment,
                                             const std::vector<std::pair<double, double>>& excluded = {});
/// The choices a measured-data load applies with the data (ADR-0126 §2): three plain steps, each on unless unchecked.
struct DataLoadOptions {
    /// Answers to the essential values, item and value; written to an experiment only where it does not know the
    /// value itself, so one answer serves a batch without overwriting a file-supplied value.
    std::vector<std::pair<std::string, double>> essentials;
    /// `regions` in place of the experiment's. Off, the experiment's stay. The points that were never measured are left
    /// out either way, and are not among them.
    bool excluded_regions = true;
    std::vector<std::pair<double, double>> regions;
    bool background = true;  ///< `_background_estimate.mode auto` and one estimate (ADR-0040)
    bool scale = true;       ///< the common phase-scale factor (ADR-0094), without its starting background point
};
/// The options a load starts from (the owner, 2026-11-30): every step on, the regions those the detector found among
/// the measured points.
DataLoadOptions default_load_options(const ExperimentBase& loaded);

/// What applying the options did, for Messages.
struct DataLoadOutcome {
    std::vector<EssentialValue> essentials;        ///< the values written, as written
    std::vector<std::pair<double, double>> regions;  ///< the excluded regions added
    std::size_t regions_replaced = 0;                ///< the excluded regions the step took away
    bool noisy_ends = false;  ///< the measured points' regions are a time-of-flight pattern's noisy ends, not a direct beam
    std::vector<UnmeasuredLine> unmeasured;  ///< the points never measured, those a stored region covers included
    bool background_estimated = false;
    bool background_replaced = false;  ///< the experiment had a background, and the estimate has other values
    bool fitted_background_replaced = false;  ///< and a fit had given it values
    bool background_kept = false;  ///< the step was off on an experiment estimating its background: the points stay
    std::string background_note;   ///< why the calculated peaks were used or not, or why no estimate was made
    std::optional<CommonScaleOutcome> scaled;  ///< when the scale step ran, for an experiment with measured data
};
/// The uncertainty of a fit whose value `parameter` of `experiment` still has: its own, or for one fixed since, which is
/// saved without, that of the fit's list. None when no fit gave the value, or nothing held says so: a typed number ends its
/// own, and the list goes with the data it was made on.
crysta::Uncertainty fit_uncertainty(const Project& project, const ExperimentBase& experiment, const Parameter& parameter);
/// Checks `options` against experiment `index` of `project` as the apply checks them, on a copy, writing nothing:
/// each essential value's range and, for a wavelength, whether the calculation can hold it (ADR-0010); each region's
/// bounds. Throws std::invalid_argument naming the first refusal.
void check_load_options(const Project& project, std::size_t index, const DataLoadOptions& options);
/// Every refusal check_load_options could give, each with the essential item it belongs to: the popup's preflight,
/// which shows each at its field. Each answer alone (range, reach), then the answers together (calibration_refusals).
std::vector<std::pair<std::string, std::string>> load_option_refusals(const Project& project, std::size_t index,
                                                                      const DataLoadOptions& options);
/// The same check for the patterns of one load, each as the load would make it: in `project` in place of the experiment
/// of its name, or beside the others. `project` is not changed, and is copied once at most, when the first wavelength's
/// reach is checked.
class LoadOptionCheck {
   public:
    explicit LoadOptionCheck(const Project& project) : project_(project) {}
    std::vector<std::pair<std::string, std::string>> refusals(const BraggPdExperiment& pattern, const DataLoadOptions& options);
    std::size_t project_copies() const { return scratch_ ? 1 : 0; }

   private:
    std::string reach_refusal(const BraggPdExperiment& pattern, bool second, double value);
    const Project& project_;
    std::optional<Project> scratch_;
};
/// Marks the essential values of `experiment` as not known, so that answers can replace what a file gave.
void forget_essential_values(ExperimentBase& experiment);
/// Writes `values`, item and value, to `experiment`, which is not in `project`: a new one, before it is created. Checked
/// as check_load_options checks them; throws std::invalid_argument with the first refusal and then writes nothing.
void set_essential_values(BraggPdExperiment& experiment, const Project& project,
                          const std::vector<std::pair<std::string, double>>& values);
/// Applies `options` to experiment `index` of `project`, in this order: the essential values, the excluded regions,
/// the background, the scale. Meant for the detached project a load prepares off the GUI thread; the caller publishes
/// the result as one edit, so a refusal here (std::invalid_argument, as check_load_options) leaves the live project
/// untouched. A step that is off writes nothing: a background already estimated automatically keeps its points and
/// records them as the estimate's for the new data, as fitted points are after a fit (ADR-0040). The steps after the
/// essential values do nothing for an experiment without measured data; the background step touches no other
/// experiment of `project`. `fitted`: whether a fit had given its background, asked before the load, which clears the
/// fit's list. Without it, `project` is asked as it is.
DataLoadOutcome apply_load_options(Project& project, std::size_t index, const DataLoadOptions& options,
                                   bool fitted);
DataLoadOutcome apply_load_options(Project& project, std::size_t index, const DataLoadOptions& options);

}  // namespace edi

#endif
