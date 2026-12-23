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
    /// Whose fit it is: no fit or one nobody can name, one of the values the project holds, a scan's (each dataset its
    /// own fit, its numbers in its results row), a parametric series' (one fit of every point), or a single fit of a
    /// dataset the project does not hold: history, whose numbers nothing checked on the saved, rounded values.
    enum class Of { nothing, own_values, scan, series, dataset };
    Of of = Of::nothing;
    /// The dataset that decided a scan's or a series' outcome, or that was fitted (`dataset`), by name;
    /// empty when the record names none.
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

/// The scan's dataset the recorded fit is of, by file name: a single fit's record names it. Empty for a
/// fit of the project's own data, and for a record that names none.
std::string single_fit_dataset(const Project& scan);

/// Before the scan's template data are replaced by `file`'s: a fit of the data held until now that names no dataset
/// goes, as nothing could tell it from a fit of the new ones. A named one stays, as history.
void leave_template_data(Project& scan, const std::string& file);

/// The recorded fit as the one of the scan's dataset `file`: nothing unless
/// the record itself names that dataset (`single_fit_dataset`).
FitReading start_dataset_fit(const Project& scan, const std::string& file);

/// How much an ending weighs when several fits give one: a negative surface roughness factor most,
/// then any other failure, then a success. The fit pools its experiments by it too.
int outcome_rank(FitStatus status);

}  // namespace edi
