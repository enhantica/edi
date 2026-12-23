// SPDX-License-Identifier: BSD-3-Clause
#include "edi/fit_reading.hpp"

#include <algorithm>
#include <string_view>

namespace edi {

namespace {

FitStatus status_of(std::string_view reason, bool success) {
    if (reason == "max_iter") return FitStatus::MAX_ITER;
    if (reason == "no_step") return FitStatus::NO_STEP;
    if (reason == "not_physical") return FitStatus::NOT_PHYSICAL;
    if (reason == "cancelled") return FitStatus::CANCELLED;
    return success ? FitStatus::DONE : FitStatus::ERROR;
}

FitReading::Of of_record(const FitResultRecord& record) {
    if (!record.held()) return FitReading::Of::nothing;
    if (record.of_own_values()) return FitReading::Of::own_values;
    return record.scope == "series" ? FitReading::Of::series : FitReading::Of::scan;
}

// Whether each experiment was fitted alone, with an outcome of its own.
bool fitted_alone(const Project& project) {
    return std::any_of(project.experiments.begin(), project.experiments.end(),
                       [](const auto& each) { return !each->fit_exit_reason.empty(); });
}

std::size_t shares_held(const Project& project) {
    return static_cast<std::size_t>(
        std::count_if(project.experiments.begin(), project.experiments.end(),
                      [](const auto& each) { return each->fit_share_held(); }));
}

void take_ending(FitReading& reading, const FitResultRecord& record) {
    reading.ended = true;
    reading.exit_reason = record.exit_reason;
    reading.status = status_of(record.exit_reason, record.success);
    reading.stopping_rule = record.stopping_rule;
}

void take_factors(FitReading& reading, const FitResultRecord& record) {
    reading.prof_r_factor = record.prof_r_factor;
    reading.prof_wr_factor = record.prof_wr_factor;
    reading.prof_wr_expected = record.prof_wr_expected;
    reading.prof_cr_factor = record.prof_cr_factor;
    reading.prof_cwr_factor = record.prof_cwr_factor;
}

FitReading whole(const FitResultRecord& record, FitReading::Of of) {
    FitReading reading;
    reading.of = of;
    if (of == FitReading::Of::nothing) return reading;
    take_ending(reading, record);
    if (of != FitReading::Of::own_values) {
        // crysta's message of a scan is its status, then the deciding dataset: "not_physical
        // (T005.xye)".
        const std::size_t open = record.message.find(" (");
        if (open != std::string::npos && record.message.ends_with(')'))
            reading.where = record.message.substr(open + 2, record.message.size() - open - 3);
    }
    if (of == FitReading::Of::scan) return reading;  // a dataset's numbers are in its results row
    reading.fitting_time = record.fitting_time;
    reading.iterations = record.iterations;
    reading.n_data_points = record.n_data_points;
    reading.n_free_parameters = record.n_free_parameters;
    reading.reduced_chi_square = record.reduced_chi_square;
    if (of == FitReading::Of::own_values)
        take_factors(reading, record);  // a series' are its points'
    return reading;
}

}  // namespace

FitReading recorded_fit(const Project& project) {
    return whole(project.fit_result, of_record(project.fit_result));
}

FitReading experiment_fit(const Project& project, std::size_t index) {
    return project.shown_dataset ? FitReading{} : recorded_share(project, index);
}

FitReading recorded_share(const Project& project, std::size_t index) {
    const FitResultRecord& record = project.fit_result;
    if (index >= project.experiments.size() || of_record(record) != FitReading::Of::own_values)
        return {};
    const ExperimentBase& experiment = *project.experiments[index];
    const std::size_t held = shares_held(project);
    const bool own = experiment.fit_share_held();
    const bool alone = fitted_alone(project);
    // A record without shares, saved before them, is of the first experiment, or of the one it
    // names.
    if (!own && (held > 0 || (alone ? experiment.fit_exit_reason.empty() : index != 0))) return {};
    FitReading reading;
    reading.of = FitReading::Of::own_values;
    if (!alone) {
        take_ending(reading, record);
    } else if (!experiment.fit_exit_reason.empty()) {
        reading.ended = true;
        reading.exit_reason = experiment.fit_exit_reason;
        reading.status =
            status_of(experiment.fit_exit_reason, experiment.fit_exit_reason == "done");
        // The pooled rule is this fit's when it is the only one.
        if (record.scope != "independent") reading.stopping_rule = record.stopping_rule;
    }
    reading.reduced_chi_square = record.reduced_chi_square;
    if (held > 1) reading.chi_square_over = record.scope == "independent" ? "pooled" : "joint";
    reading.of_experiment = own;
    if (own) {
        reading.n_data_points = experiment.fit_n_data_points;
        reading.prof_r_factor = experiment.fit_prof_r_factor;
        reading.prof_wr_factor = experiment.fit_prof_wr_factor;
        reading.prof_wr_expected = experiment.fit_prof_wr_expected;
        reading.prof_cr_factor = experiment.fit_prof_cr_factor;
        reading.prof_cwr_factor = experiment.fit_prof_cwr_factor;
    } else {
        take_factors(reading, record);
    }
    return reading;
}

FitReading start_dataset_fit(const Project& scan, const std::string& file,
                             const std::string& single_file, bool is_start, bool scan_fitted) {
    const FitResultRecord& record = scan.fit_result;
    const FitReading::Of of = of_record(record);
    if (of == FitReading::Of::nothing || of == FitReading::Of::series) return {};
    if (of == FitReading::Of::scan) {
        // Read from a file without `_fit_result.scope`, a single fit beside a scan is taken for
        // the scan's. A scan's own record has no R factor, and a single fit's has.
        const bool older =
            record.prof_wr_factor.has_value() && (!single_file.empty() || !scan_fitted);
        if (!older) return {};
    }
    if (single_file.empty() ? !is_start : file != single_file) return {};
    return whole(record, FitReading::Of::own_values);
}

bool fit_not_physical(const Project& project, const ExperimentBase& experiment) {
    if (project.shown_dataset || project.shown_not_physical) return project.shown_not_physical;
    const FitResultRecord& record = project.fit_result;
    if (record.exit_reason != "not_physical" || !record.of_own_values()) return false;
    // One fit of every experiment, or a record without their outcomes, is every experiment's.
    return !fitted_alone(project) || experiment.fit_exit_reason == "not_physical";
}

}  // namespace edi
