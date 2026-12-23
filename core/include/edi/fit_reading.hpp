// SPDX-License-Identifier: BSD-3-Clause
// What the project's recorded fit says of one experiment, of a scan's start dataset, or as a whole
// (ADR-0154). The record is of the values the project holds only for some fits, and of one
// experiment only for some of those, so everything that shows, exports or judges a fit asks here;
// tools/checks/fit_readers.py lists what may read the record.
#pragma once

#include <cstddef>
#include <optional>
#include <string>

#include "edi/model.hpp"

namespace edi {

/// A fit's outcome and numbers. A number the record does not hold of what was asked is none, never
/// zero.
struct FitReading {
    /// Whose fit it is: no fit, one of the values the project holds, a scan's (each dataset its
    /// own fit, its numbers in its results row), or a parametric series' (one fit of every point).
    enum class Of { nothing, own_values, scan, series };
    Of of = Of::nothing;
    /// The dataset that decided a scan's or a series' outcome, by name; empty when the record
    /// names none.
    std::string where;
    /// Whether how it ended is known. An experiment with numbers and nothing free has none.
    bool ended = false;
    FitStatus status = FitStatus::UNAVAILABLE;
    std::string exit_reason;
    std::string stopping_rule;

    std::optional<double> fitting_time;
    std::optional<int> iterations;
    std::optional<int> n_data_points;
    std::optional<int> n_free_parameters;
    std::optional<double> reduced_chi_square;
    /// Over how many experiments χ² was taken when that is more than one: `joint` (one fit) or
    /// `pooled` (each alone).
    std::string chi_square_over;
    /// Whether the points and the R factors below are of the asked experiment itself, not of the
    /// whole fit.
    bool of_experiment = false;
    std::optional<double> prof_r_factor;
    std::optional<double> prof_wr_factor;
    std::optional<double> prof_wr_expected;
    std::optional<double> prof_cr_factor;
    std::optional<double> prof_cwr_factor;

    bool held() const { return of != Of::nothing; }
};

/// The record as a whole.
FitReading recorded_fit(const Project& project);

/// The part the experiment at `index` had in the recorded fit; nothing when the fit was a scan's,
/// or without this experiment. χ² is the whole fit's.
FitReading recorded_share(const Project& project, std::size_t index);

/// The same as the fit of the values the experiment holds now: nothing also while the project
/// shows a scan's dataset, whose values are its own fit's.
FitReading experiment_fit(const Project& project, std::size_t index);

/// The recorded fit as one of the scan's dataset `file`, whose values `scan` holds: a single fit
/// of it, never the scan's own outcome. `single_file` is the dataset the last single fit measured,
/// by the scan's run record, empty when it names none; then the fit is of the start file
/// (`is_start`), and only while the scan has no result of its own
/// (`scan_fitted`), as projects written before both the run record and `_fit_result.scope` hold
/// it.
FitReading start_dataset_fit(const Project& scan, const std::string& file,
                             const std::string& single_file, bool is_start, bool scan_fitted);

}  // namespace edi
