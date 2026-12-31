// SPDX-License-Identifier: BSD-3-Clause
// A value Auto fit fixes at a limit after the last fit has no uncertainty anywhere: not in the project, not in the fit's
// result, not in the results files. It must not matter how the datasets were chosen or in which mode they are fitted.
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <locale>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "edi/fit_sequence.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"
#include "example_copy.hpp"

namespace {

using edi_tests::ExampleCopy;

const std::string kSlope = "peak_profile.mixing_eta_1";
const std::string kWidth = "instrument_profile.broad_gauss_w";
const std::string kWidthRule = "physical_check:width_gauss";

std::string joint_analysis(const std::string& first, const std::string& second) {
    return "_edi.schema_version 3\n\n_fitting_mode.type joint\n\n_minimizer.type crysta\n\nloop_\n_joint_fit.experiment_id\n"
           "_joint_fit.weight\n" + first + " 0.5\n" + second + " 0.5\n";
}

// The lead sulphate of the laboratory instrument, whose peak shape has a mixing slope, beside the neutron dataset.
void add_neutrons(const ExampleCopy& copy) {
    std::filesystem::copy(edi_tests::example("pd-neut-cwl_pbso4_beba-asymmetry") / "experiments" / "d1a.edi",
                          std::filesystem::path(copy.root()) / "experiments" / "d1a.edi");
    copy.write("analysis/analysis.edi", joint_analysis("d1a", "lab"));
}

std::vector<std::string> cells(const std::string& line) {
    std::vector<std::string> out;
    std::istringstream in(line);
    for (std::string cell; std::getline(in, cell, ',');) out.push_back(cell);
    return out;
}

// The row of `bank` in results_experiments.csv by column; empty without one.
std::map<std::string, std::string> experiment_row(const ExampleCopy& copy, const std::string& bank) {
    std::istringstream in(copy.read("analysis/results_experiments.csv"));
    std::string line;
    std::getline(in, line);
    const std::vector<std::string> header = cells(line);
    std::map<std::string, std::string> found;
    while (std::getline(in, line)) {
        const std::vector<std::string> row = cells(line);
        if (row.size() < 2 || row[1] != bank) continue;
        for (std::size_t i = 0; i < row.size() && i < header.size(); ++i) found[header[i]] = row[i];
    }
    return found;
}

double number(const std::string& text) {
    std::istringstream in(text);
    in.imbue(std::locale::classic());
    double value = 0.0;
    return in >> value ? value : std::numeric_limits<double>::quiet_NaN();
}

double su_of(edi::Project& project, const std::string& path) {
    for (const auto& entry : edi::parameter_entries(project))
        if (entry.path == path && entry.parameter != nullptr) return entry.parameter->uncertainty.get().number().value_or(0.0);
    return -1.0;
}

struct Fixed {
    std::string bank, item;
};

// The value a last fit varied along the limit is in both maps of its result, without an uncertainty.
void check_maps(const edi::FitResultBase& result, const std::string& path) {
    CAPTURE(path);
    REQUIRE(result.uncertainty.contains(path));
    CHECK(std::isnan(result.uncertainty.at(path)));
    REQUIRE(result.engine_labels.contains(path));
    REQUIRE(result.engine_uncertainty.contains(result.engine_labels.at(path)));
    CHECK(std::isnan(result.engine_uncertainty.at(result.engine_labels.at(path))));
}

// The results file keeps the column and the value; the writer gives 0 for no uncertainty.
void check_row(const std::map<std::string, std::string>& row, const std::string& item, double value) {
    CAPTURE(item);
    REQUIRE(row.contains(item));
    REQUIRE(row.contains(item + ".uncertainty"));
    CHECK(std::abs(number(row.at(item)) - value) <= 1e-5 * std::abs(value));  // six digits
    CHECK(row.at(item + ".uncertainty") == "0");
}

// Auto fit of `experiments` (all when empty) must fix `fixed` at a limit, and nothing may give it an uncertainty then.
void check_fixed(const ExampleCopy& copy, edi::Project& project, const std::vector<std::string>& experiments, const Fixed& fixed) {
    const std::string root = project.experiments.size() > 1 ? "experiments[" + fixed.bank + "]." : "experiment.";
    const std::string path = root + fixed.item;
    // The start that leads to the limit: the slope ticked beside the example's own boxes, or no box at all, where Auto fit
    // chooses the widths itself.
    for (const auto& entry : edi::parameter_entries(project)) {
        if (entry.parameter == nullptr) continue;
        if (fixed.item == kWidth) entry.parameter->free = false;
        if (entry.path == root + kSlope) entry.parameter->free = true;
    }
    double before = 0.0;  // the last uncertainty a fit gave it
    edi::FitSequenceCallbacks callbacks;
    callbacks.on_kept = [&](const edi::Project& kept) {
        edi::Project shown(kept);
        if (const double su = su_of(shown, path); su > 0.0) before = su;
    };
    edi::FitSequenceOptions options;
    options.experiments = experiments;
    const edi::FitSequenceReport report = edi::run_fit_sequence(project, options, callbacks);
    CAPTURE(path);
    CAPTURE(report.status);
    CAPTURE(report.reason);
    if (!report.result) {
        FAIL_CHECK("no fit was kept");
        return;
    }
    const edi::FitResultBase& result = *report.result;

    CHECK(before > 0.0);
    CHECK(std::ranges::find(report.parameters, path, &edi::FitSequenceParameter::path) == report.parameters.end());

    const std::vector<edi::ParameterEntry> entries = edi::parameter_entries(project);
    const auto entry = std::ranges::find(entries, path, &edi::ParameterEntry::path);
    REQUIRE(entry != entries.end());
    CHECK_FALSE(entry->parameter->free.get());
    CHECK_FALSE(entry->parameter->uncertainty.get().number().has_value());
    const double value = entry->parameter->value.get();
    const auto row = experiment_row(copy, fixed.bank);
    check_row(row, fixed.item, value);

    const auto held = std::ranges::find(report.held, path, &edi::FitSequenceHeld::path);
    REQUIRE(held != report.held.end());
    if (fixed.item == kWidth) {
        // The limit gives W from U and V, so the last fit has these two, varied along the limit, and need not have W.
        CHECK(held->rule == kWidthRule);
        for (const std::string other : {"instrument_profile.broad_gauss_u", "instrument_profile.broad_gauss_v"}) {
            CAPTURE(other);
            const auto along = std::ranges::find(report.held, root + other, &edi::FitSequenceHeld::path);
            REQUIRE(along != report.held.end());
            CHECK(along->rule == kWidthRule);
            check_maps(result, along->path);
            check_row(row, other, along->value);
        }
        return;
    }
    CHECK(held->value == value);
    check_maps(result, path);
}

}  // namespace

TEST_CASE("fixed at a limit: the only dataset") {
    const ExampleCopy copy("pd-xray-cwl_pbso4-lab");
    edi::Project project = edi::load_project(copy.root());
    check_fixed(copy, project, {}, {"lab", kSlope});
}

TEST_CASE("fixed at a limit: one of two datasets") {
    const ExampleCopy copy("pd-xray-cwl_pbso4-lab");
    add_neutrons(copy);
    edi::Project project = edi::load_project(copy.root());
    check_fixed(copy, project, {"lab"}, {"lab", kSlope});
}

TEST_CASE("fixed at a limit: one of two datasets, after a fit of the other") {
    const ExampleCopy copy("pd-xray-cwl_pbso4-lab");
    add_neutrons(copy);
    edi::Project project = edi::load_project(copy.root());
    edi::FitSequenceOptions other;
    other.experiments = {"d1a"};
    const edi::FitSequenceReport first = edi::run_fit_sequence(project, other);
    CAPTURE(first.reason);
    REQUIRE(first.status == "completed");
    REQUIRE(first.result.has_value());
    check_fixed(copy, project, {"lab"}, {"lab", kSlope});
}

TEST_CASE("fixed at a limit: both datasets together") {
    const ExampleCopy copy("pd-xray-cwl_pbso4-lab");
    add_neutrons(copy);
    edi::Project project = edi::load_project(copy.root());
    check_fixed(copy, project, {}, {"lab", kSlope});
}

TEST_CASE("fixed at a limit: a width of one dataset of a joint project") {
    const ExampleCopy copy("pd-xray-cwl_ceo2-round-robin");
    copy.write("analysis/analysis.edi", joint_analysis("sample", "standard"));
    edi::Project project = edi::load_project(copy.root());
    check_fixed(copy, project, {"standard"}, {"standard", kWidth});
}

TEST_CASE("fixed at a limit: a width of one of two datasets fitted together") {
    const ExampleCopy copy("pd-xray-cwl_ceo2-round-robin");
    copy.write("analysis/analysis.edi", joint_analysis("sample", "standard"));
    edi::Project project = edi::load_project(copy.root());
    check_fixed(copy, project, {}, {"standard", kWidth});
}

TEST_CASE("fixed at a limit: a width of datasets fitted independently") {
    const ExampleCopy copy("pd-xray-cwl_ceo2-round-robin");
    edi::Project project = edi::load_project(copy.root());
    check_fixed(copy, project, {}, {"standard", kWidth});
}
