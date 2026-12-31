// SPDX-License-Identifier: BSD-3-Clause
#include "edi/fit_reading.hpp"

#include <algorithm>
#include <string_view>

#include "edi/io.hpp"

namespace edi {

namespace {

FitStatus status_of(std::string_view reason, bool success) {
    if (reason == "max_iter") return FitStatus::MAX_ITER;
    if (reason == "no_step") return FitStatus::NO_STEP;
    if (reason == "not_physical") return FitStatus::NOT_PHYSICAL;
    if (reason == "cancelled") return FitStatus::CANCELLED;
    return success ? FitStatus::DONE : FitStatus::ERROR;
}

// The dataset the record names in its message: its outcome, then the name, "not_physical (T005.xye)".
std::string named_dataset(const FitResultRecord& record) {
    const std::string start = record.exit_reason + " (";
    if (!record.message.starts_with(start) || !record.message.ends_with(')')) return {};
    return record.message.substr(start.size(), record.message.size() - start.size() - 1);
}

FitReading::Of of_record(const Project& project) {
    const FitResultRecord& record = project.fit_result;
    if (!record.held()) return FitReading::Of::nothing;
    if (!record.of_own_values()) {
        if (record.scope == "series") return FitReading::Of::series;
        return record.scope == "scan" ? FitReading::Of::scan : FitReading::Of::nothing;
    }
    // Without a declared template nothing says whose data the project holds: today's first file need not be the one.
    const std::string named = single_fit_dataset(project);
    if (named.empty() || named == project.fitted_dataset || named == project.sequential_fit.template_file)
        return FitReading::Of::own_values;
    return FitReading::Of::dataset;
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
    if (of != FitReading::Of::own_values) reading.where = named_dataset(record);
    if (of == FitReading::Of::scan) return reading;  // a dataset's numbers are in its results row
    reading.fitting_time = record.fitting_time;
    reading.iterations = record.iterations;
    reading.n_data_points = record.n_data_points;
    reading.n_free_parameters = record.n_free_parameters;
    reading.reduced_chi_square = record.reduced_chi_square;
    if (of != FitReading::Of::series) take_factors(reading, record);  // a series' are its points'
    return reading;
}

}  // namespace

int outcome_rank(FitStatus status) {
    if (status == FitStatus::NOT_PHYSICAL) return 2;
    return status == FitStatus::DONE ? 0 : 1;
}

FitReading recorded_fit(const Project& project) {
    return whole(project.fit_result, of_record(project));
}

FitReading experiment_fit(const Project& project, std::size_t index) {
    return project.shown_dataset ? FitReading{} : recorded_share(project, index);
}

FitReading recorded_share(const Project& project, std::size_t index) {
    const FitResultRecord& record = project.fit_result;
    if (index >= project.experiments.size() || of_record(project) != FitReading::Of::own_values)
        return {};
    const ExperimentBase& experiment = *project.experiments[index];
    const std::size_t held = shares_held(project);
    const bool own = experiment.fit_share_held();
    const bool alone = fitted_alone(project);
    const bool several = project.experiments.size() > 1;
    // Without a share of its own an experiment had a part only in a fit of all of them, or in the one that names it.
    if (!own && (alone ? experiment.fit_exit_reason.empty() : held > 0 || (several && record.scope == "single")))
        return {};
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
    if (held > 1 || (held == 0 && several && record.scope != "single"))
        reading.chi_square_over = record.scope == "independent" ? "pooled" : "joint";
    reading.of_experiment = own;
    if (own) {
        reading.n_data_points = experiment.fit_n_data_points;
        reading.prof_r_factor = experiment.fit_prof_r_factor;
        reading.prof_wr_factor = experiment.fit_prof_wr_factor;
        reading.prof_wr_expected = experiment.fit_prof_wr_expected;
        reading.prof_cr_factor = experiment.fit_prof_cr_factor;
        reading.prof_cwr_factor = experiment.fit_prof_cwr_factor;
    } else if (!several) {
        take_factors(reading, record);
    }
    return reading;
}

std::string single_fit_dataset(const Project& scan) {
    // Of several experiments the name is an experiment's.
    if (scan.fit_result.scope != "single" || !scan.fit_result.held() || scan.experiments.size() != 1) return {};
    return named_dataset(scan.fit_result);
}

void leave_template_data(Project& scan, const std::string& file) {
    if (recorded_fit(scan).of == FitReading::Of::own_values && single_fit_dataset(scan).empty() &&
        file != scan.sequential_fit.template_file)
        clear_fit_result(scan);
}

FitReading start_dataset_fit(const Project& scan, const std::string& file) {
    if (file.empty() || file != single_fit_dataset(scan)) return {};
    return recorded_fit(scan);
}

bool fit_not_physical(const Project& project, const ExperimentBase& experiment) {
    if (project.shown_dataset || project.shown_not_physical) return project.shown_not_physical;
    const FitResultRecord& record = project.fit_result;
    if (record.exit_reason != "not_physical" || !record.of_own_values()) return false;
    // One fit of every experiment, or a record without their outcomes, is every experiment's.
    return !fitted_alone(project) || experiment.fit_exit_reason == "not_physical";
}

}  // namespace edi
