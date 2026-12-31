// SPDX-License-Identifier: BSD-3-Clause
// A value Auto fit holds has no uncertainty anywhere: not in the project, not in the fit's machine record, not in the
// results files. It must not matter how the dataset was chosen: the only one, one of two, or both.
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "edi/fit_sequence.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"

namespace {

namespace fs = std::filesystem;

const fs::path kExamples = fs::path(__FILE__).parent_path().parent_path().parent_path() / "docs" / "user" / "cli";

// The lead sulphate of the laboratory instrument, whose peak shape has a mixing slope; with the neutron dataset beside it
// when `both`. In a folder of its own, removed at the end.
class LeadSulphate {
   public:
    LeadSulphate(const std::string& name, bool both)
        : root_(fs::temp_directory_path() / ("edi_held_value_" + name)), project_(laid_out(root_, both)) {}
    ~LeadSulphate() {
        std::error_code ignored;
        fs::remove_all(root_, ignored);
    }
    LeadSulphate(const LeadSulphate&) = delete;
    LeadSulphate& operator=(const LeadSulphate&) = delete;

    edi::Project& project() { return project_; }
    std::string results(const std::string& file) const {
        std::ifstream in(root_ / "analysis" / file);
        std::ostringstream text;
        text << in.rdbuf();
        return text.str();
    }

   private:
    static edi::Project laid_out(const fs::path& root, bool both) {
        fs::remove_all(root);
        fs::create_directories(root);
        fs::copy(kExamples / "pd-xray-cwl_pbso4-lab" / "project", root, fs::copy_options::recursive);
        if (both) {
            fs::copy(kExamples / "pd-neut-cwl_pbso4_beba-asymmetry" / "project" / "experiments" / "d1a.edi", root / "experiments" / "d1a.edi");
            std::ofstream(root / "analysis" / "analysis.edi")
                << "_edi.schema_version 3\n\n_fitting_mode.type joint\n\n_minimizer.type crysta\n\nloop_\n"
                   "_joint_fit.experiment_id\n_joint_fit.weight\nd1a 0.5\nlab 0.5\n";
        }
        return edi::load_project(root.string());
    }
    fs::path root_;
    edi::Project project_;
};

std::vector<std::string> cells(const std::string& line) {
    std::vector<std::string> out;
    std::istringstream in(line);
    for (std::string cell; std::getline(in, cell, ',');) out.push_back(cell);
    return out;
}

// Whether the results table gives `name` an uncertainty in any row.
bool told_in_results(const std::string& table, const std::string& name) {
    std::istringstream in(table);
    std::string line;
    std::getline(in, line);
    const std::vector<std::string> header = cells(line);
    const auto at = static_cast<std::size_t>(std::ranges::find(header, name + ".uncertainty") - header.begin());
    if (at == header.size()) return false;
    while (std::getline(in, line)) {
        const std::vector<std::string> row = cells(line);
        if (at < row.size() && !row[at].empty() && row[at] != "nan") return true;
    }
    return false;
}

// Fits `experiments` (all when empty) and looks at every value fixed at a limit. Returns whether the mixing slope was one.
bool held_without_uncertainty(LeadSulphate& data, const std::vector<std::string>& experiments) {
    edi::Project& project = data.project();
    edi::FitSequenceOptions options;
    options.experiments = experiments;
    const edi::FitSequenceReport report = edi::run_fit_sequence(project, options);
    if (!report.result) {
        FAIL_CHECK("no fit was kept: ", report.reason);
        return false;
    }
    const edi::FitResultBase& result = *report.result;

    // The result names every value as the project does.
    const std::vector<edi::ParameterEntry> entries = edi::parameter_entries(project);
    std::set<std::string> known;
    for (const auto& entry : entries) known.insert(entry.path);
    CHECK_FALSE(result.engine_labels.empty());
    for (const auto& [path, label] : result.engine_labels) CHECK_MESSAGE(known.contains(path), path);

    const std::string table = data.results("results.csv");
    CHECK_FALSE(table.empty());
    bool slope = false;
    for (const auto& held : report.held) {
        if (held.rule != "mixing_outside" && held.rule != "physical_check:width_gauss") continue;
        CAPTURE(held.path);
        slope = slope || held.path.ends_with(".mixing_eta_1");
        const auto entry = std::ranges::find(entries, held.path, &edi::ParameterEntry::path);
        REQUIRE(entry != entries.end());
        CHECK_FALSE(entry->parameter->uncertainty.get().number().has_value());
        if (const auto su = result.uncertainty.find(held.path); su != result.uncertainty.end()) CHECK(std::isnan(su->second));
        if (const auto label = result.engine_labels.find(held.path); label != result.engine_labels.end())
            if (const auto su = result.engine_uncertainty.find(label->second); su != result.engine_uncertainty.end())
                CHECK(std::isnan(su->second));
        CHECK(std::ranges::find(report.parameters, held.path, &edi::FitSequenceParameter::path) == report.parameters.end());
        CHECK_FALSE(told_in_results(table, edi::edi_name_of(*entry)));
    }
    return slope;
}

}  // namespace

TEST_CASE("held value: the only dataset") {
    LeadSulphate data("only", false);
    WARN(held_without_uncertainty(data, {}));
}

TEST_CASE("held value: one of two datasets") {
    LeadSulphate data("one", true);
    CHECK(held_without_uncertainty(data, {"lab"}));
}

TEST_CASE("held value: one of two datasets, after a fit of the other") {
    LeadSulphate data("after", true);
    edi::FitSequenceOptions other;
    other.experiments = {"d1a"};
    (void)edi::run_fit_sequence(data.project(), other);
    CHECK(held_without_uncertainty(data, {"lab"}));
}

TEST_CASE("held value: both datasets") {
    LeadSulphate data("both", true);
    WARN(held_without_uncertainty(data, {}));
}
