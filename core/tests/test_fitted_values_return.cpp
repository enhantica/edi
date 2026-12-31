// SPDX-License-Identifier: BSD-3-Clause
// A fit of some of a project's datasets runs on a copy. Every value it fitted must return to its own place: two size or
// strain coefficients of one structure differ in their basis label alone.
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "crysta/identity.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"
#include "example_copy.hpp"

namespace {

using edi_tests::ExampleCopy;
using edi_tests::replaced;

const std::string kStrain = "microstructure_strain_coefficient";
const std::string kSize = "microstructure_size_coefficient";

void change(std::string& text, const std::string& from, const std::string& to) {
    CAPTURE(from);
    REQUIRE(text.find(from) != std::string::npos);
    text = replaced(text, from, to);
}

// The manganite pattern: S040 is free as it stands, S004 (and S022) are freed, the other strain coefficients stay fixed.
std::string strained(const ExampleCopy& copy, bool three) {
    std::string pattern = copy.read("experiments/pattern.edi");
    change(pattern, "LaMnO3 S004 0\n", "LaMnO3 S004 0()\n");
    if (three) change(pattern, "LaMnO3 S022 0\n", "LaMnO3 S022 0()\n");
    return pattern;
}

// The same with a crystallite size in spherical harmonics, two of them free and one fixed, and no free strain.
std::string harmonic(const ExampleCopy& copy) {
    std::string pattern = copy.read("experiments/pattern.edi");
    const std::size_t at = pattern.find("LaMnO3 S040 ");
    REQUIRE(at != std::string::npos);
    const std::size_t mark = pattern.find("()", at);
    REQUIRE(mark < pattern.find('\n', at));
    pattern.erase(mark, 2);
    const std::size_t row = pattern.find("LaMnO3 isotropic stephens ");
    REQUIRE(row != std::string::npos);
    pattern.replace(row, pattern.find('\n', row) + 1 - row,
           "LaMnO3 harmonic stephens 0 . .\n\nloop_\n_microstructure_size_coefficient.structure_id\n"
           "_microstructure_size_coefficient.basis_label\n_microstructure_size_coefficient.value\n"
           "LaMnO3 Y00 0.03()\nLaMnO3 Y20 0.001()\nLaMnO3 Y22+ 0.0005\n");
    return pattern;
}

// `pattern` beside a second measured dataset and, if asked for, a third that is only calculated, each of a structure of
// its own.
edi::Project datasets_of(const ExampleCopy& copy, const std::string& pattern, bool simulated, const std::string& mode) {
    copy.write("experiments/pattern.edi", pattern);
    const auto add = [&](const std::string& name, const std::string& structure, const std::string& text) {
        copy.write(crysta::entity_path("experiments", name, "experiment").generic_string(),
                   replaced(replaced(text, "data_pattern", "data_" + name), "LaMnO3", structure));
        copy.write(crysta::entity_path("structures", structure, "structure").generic_string(),
                   replaced(copy.read("structures/LaMnO3.edi"), "LaMnO3", structure));
    };
    add("other", "Second", pattern);
    if (simulated) {
        const std::size_t data = pattern.find("_data_source.file_name");
        REQUIRE(data != std::string::npos);
        add("simulated", "Third",
            pattern.substr(0, data) + "_data_range.two_theta_min 10\n_data_range.two_theta_max 120\n_data_range.two_theta_step 0.05\n");
    }
    edi::Project project = edi::load_project(copy.root());
    project.fitting_mode = mode;
    if (mode == "single") project.single_fit_experiment = "pattern";
    return project;
}

bool same(double one, double other) { return std::abs(one - other) <= 1e-9 * std::abs(other); }

struct Before {
    double value = 0.0;
    bool free = false;
};

std::map<std::string, Before> coefficients(edi::Project& project) {
    std::map<std::string, Before> found;
    for (const auto& entry : edi::parameter_entries(project))
        if (entry.parameter != nullptr && (entry.category == kStrain || entry.category == kSize))
            found[entry.path] = {entry.parameter->value.get(), entry.parameter->free.get()};
    return found;
}

// The free coefficients of `datasets` have the value and the uncertainty the fit gives each of them; the others stay.
void check_returned(edi::Project& project, const std::map<std::string, Before>& before, const edi::FitResultBase& result,
                    const std::vector<std::string>& datasets, std::size_t free) {
    std::map<std::string, std::size_t> fitted;
    for (const auto& entry : edi::parameter_entries(project)) {
        if (entry.parameter == nullptr || (entry.category != kStrain && entry.category != kSize)) continue;
        CAPTURE(entry.path);
        const Before& was = before.at(entry.path);
        const auto value = result.values.find(entry.path);
        const auto su = result.uncertainty.find(entry.path);
        const bool in_fit = std::ranges::find(datasets, entry.block_name) != datasets.end();
        if (!was.free || !in_fit) {
            CHECK(value == result.values.end());
            CHECK(entry.parameter->value.get() == was.value);
            continue;
        }
        ++fitted[entry.block_name];
        REQUIRE(value != result.values.end());
        REQUIRE(su != result.uncertainty.end());
        CHECK(value->second != was.value);
        CHECK(same(entry.parameter->value.get(), value->second));
        CHECK(su->second > 0.0);
        CHECK(same(entry.parameter->uncertainty.get().number().value_or(0.0), su->second));
    }
    for (const std::string& dataset : datasets) {
        CAPTURE(dataset);
        CHECK(fitted[dataset] == free);
    }
}

// The model of every project folder below `folder` that loads, by its path; one made to be refused has no model.
std::map<std::string, edi::Project> projects_below(const std::filesystem::path& folder) {
    std::map<std::string, edi::Project> found;
    if (!std::filesystem::exists(folder)) return found;
    for (const auto& item : std::filesystem::recursive_directory_iterator(folder)) {
        if (item.path().filename() != "project.edi") continue;
        const std::string root = item.path().parent_path().string();
        try {
            found.emplace(root, edi::load_project(root));
        } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch): made to be refused, or only a part of a project
        }
    }
    return found;
}

// The parameters of a project that a fit on a copy could not tell apart, one line for each doubled one.
std::string doubled(edi::Project& project) {
    std::set<std::tuple<std::string, std::string, std::string, std::string, std::string, std::string>> places;
    std::string twice;
    for (const auto& entry : edi::parameter_entries(project))
        if (!places.emplace(entry.block_kind, entry.block_name, entry.category, entry.row_label, entry.coefficient_label, entry.name).second)
            twice += entry.path + '\n';
    return twice;
}

void check_fit(const std::string& mode, bool simulated, const std::string& pattern, const ExampleCopy& copy, std::size_t free) {
    edi::Project project = datasets_of(copy, pattern, simulated, mode);
    const auto before = coefficients(project);
    const edi::FitResultBase result = mode == "independent" ? project.fit_independent() : mode == "joint" ? project.fit_joint() : project.fit();
    check_returned(project, before, result, mode == "single" ? std::vector<std::string>{"pattern"} : std::vector<std::string>{"other", "pattern"}, free);
}

}  // namespace

TEST_CASE("fitted values return: two strain coefficients") {
    const ExampleCopy copy("pd-neut-cwl_lamn-3t2");
    const std::string pattern = strained(copy, false);
    SUBCASE("one selected dataset") { check_fit("single", false, pattern, copy, 2); }
    SUBCASE("independent datasets") { check_fit("independent", false, pattern, copy, 2); }
    SUBCASE("two measured datasets beside a simulated one") { check_fit("joint", true, pattern, copy, 2); }
}

TEST_CASE("fitted values return: three strain coefficients") {
    const ExampleCopy copy("pd-neut-cwl_lamn-3t2");
    const std::string pattern = strained(copy, true);
    SUBCASE("one selected dataset") { check_fit("single", false, pattern, copy, 3); }
    SUBCASE("independent datasets") { check_fit("independent", false, pattern, copy, 3); }
    SUBCASE("two measured datasets beside a simulated one") { check_fit("joint", true, pattern, copy, 3); }
}

TEST_CASE("fitted values return: a size in spherical harmonics") {
    const ExampleCopy copy("pd-neut-cwl_lamn-3t2");
    const std::string pattern = harmonic(copy);
    SUBCASE("one selected dataset") { check_fit("single", false, pattern, copy, 2); }
    SUBCASE("independent datasets") { check_fit("independent", false, pattern, copy, 2); }
    SUBCASE("two measured datasets beside a simulated one") { check_fit("joint", true, pattern, copy, 2); }
}

TEST_CASE("every parameter of a shipped project has a place of its own") {
    const std::filesystem::path root = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
    std::size_t examples = 0;
    std::size_t parameters = 0;
    for (const std::string folder : {"docs/user", "app/examples", "tests/fixtures"}) {
        for (auto& [path, project] : projects_below(root / folder)) {
            CAPTURE(path);
            CHECK(doubled(project) == "");
            parameters += edi::parameter_entries(project).size();
            if (folder != "tests/fixtures") ++examples;
        }
    }
    MESSAGE(examples << " examples, " << parameters << " parameters with the test projects");
    CHECK(examples >= 70);
}
