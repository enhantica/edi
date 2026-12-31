// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <utility>

#include "../../project_copy.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/threading.hpp"

namespace {

namespace fs = std::filesystem;
const auto source = fs::path(__FILE__).parent_path() / "../../..";
const auto example = source / "docs/user/cli/pd-neut-cwl_lamn-3t2/project";
const auto starts = source / "tests/fixtures/stephens_roundtrip";
constexpr auto experiment_file = "experiments/pattern.edi";

std::string read(const fs::path& path) {
    std::ifstream input(path);
    REQUIRE_MESSAGE(input.is_open(), "The project's measured experiment is readable");
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

void write(const fs::path& path, const std::string& text) {
    std::ofstream output(path);
    output << text;
    output.close();
    REQUIRE_MESSAGE(output.good(), "The private project file was written completely");
}

std::map<std::string, std::string> coefficient_tokens(const fs::path& folder) {
    std::map<std::string, std::string> tokens;
    std::istringstream input(read(folder / experiment_file));
    for (std::string line; std::getline(input, line);) {
        std::istringstream cells(line);
        std::string phase, label, value;
        if (cells >> phase >> label >> value && phase == "LaMnO3" &&
            (label == "S400" || label == "S040" || label == "S004"))
            tokens.emplace(label, value);
    }
    REQUIRE_MESSAGE(tokens.size() == 3, "The file names all three Stephens coefficients");
    return tokens;
}

auto reopened_coefficients(const fs::path& folder) {
    auto project = edi::load_project(folder.string());
    std::map<std::string, std::pair<double, std::optional<double>>> values;
    for (const auto& entry : edi::parameter_entries(project)) {
        if (entry.parameter && entry.block_name == "pattern" && entry.category == "microstructure_strain_coefficient")
            values.emplace(entry.coefficient_label,
                           std::pair{entry.parameter->value.get(), entry.parameter->uncertainty.get().number()});
    }
    return values;
}

}  // namespace

TEST_CASE("A simulated bank leaves the measured Stephens fit intact through Save") {
    const edi::ScopedCores cores({.threads = 1, .scan_workers = 1});
    const test_support::ProjectCopy alone(example);
    const auto original = read(alone.path() / experiment_file);
    const auto data = original.find("_data_source.file_name");
    REQUIRE_MESSAGE(data != std::string::npos, "The example supplies embedded measured data");
    const auto status = original.find("_data.calc_status\n", data);
    REQUIRE_MESSAGE(status != std::string::npos, "The example has a measured data loop");
    const auto first_row = status + std::string("_data.calc_status\n").size();
    std::istringstream observations(original.substr(first_row));
    const auto start = read(starts / "pattern.edi");
    auto measured = start + original.substr(data, first_row - data);
    // Keep the full angular span with fewer measured points.
    std::size_t row = 0;
    for (std::string line; std::getline(observations, line) && !line.empty();) {
        if (row++ % 4 == 0) measured += line + '\n';
    }
    write(alone.path() / experiment_file, measured);
    write(alone.path() / "structures/LaMnO3.edi", read(starts / "LaMnO3.edi"));
    const auto fixed_value = reopened_coefficients(alone.path()).at("S400").first;
    REQUIRE_MESSAGE(fixed_value > 0.0, "The fixed coefficient starts nonzero");

    const test_support::ProjectCopy mixed(alone.path());
    auto simulated = start;
    const auto block = simulated.find("data_pattern");
    REQUIRE_MESSAGE(block != std::string::npos, "The starting model names its experiment");
    simulated.replace(block, std::string("data_pattern").size(), "data_simulated");
    for (auto flag = simulated.find("()"); flag != std::string::npos; flag = simulated.find("()", flag))
        simulated.erase(flag, 2);
    write(mixed.path() / "experiments/simulated.edi",
          simulated + "_data_range.two_theta_min 20\n_data_range.two_theta_max 30\n_data_range.two_theta_step 0.1\n");

    for (const auto& folder : {alone.path(), mixed.path()}) {
        auto project = edi::load_project(folder.string());
        REQUIRE_MESSAGE(project.experiments.size() == (folder == mixed.path() ? 2U : 1U),
                        "The measured experiment is alone or accompanied by exactly one simulation");
        for (const auto& bank : project.experiments)
            CHECK_MESSAGE(bank->calculation_only == (bank->name.value() == "simulated"),
                          "Only the simulated experiment has no measured data");
        project.fitting_mode = "joint";
        const auto result = project.fit_joint();
        REQUIRE_MESSAGE(result.converged, "The measured pattern converges in both project arrangements");
        CHECK_MESSAGE(result.uncertainty.size() == 2, "Only the two free coefficients have fitted uncertainties");
        edi::save_project_in_place(project);
    }
    const auto expected = coefficient_tokens(alone.path());
    const auto actual = coefficient_tokens(mixed.path());
    const auto reference_reopened = reopened_coefficients(alone.path());
    const auto mixed_reopened = reopened_coefficients(mixed.path());
    for (const auto* label : {"S040", "S004"}) {
        CAPTURE(std::string(label));
        REQUIRE_MESSAGE(reference_reopened.at(label).second.value_or(0.0) > 0.0,
                        "The isolated fit supplies a positive standard uncertainty");
        CHECK_MESSAGE(actual.at(label) == expected.at(label),
                      "The fitted number and its uncertainty have the isolated fit's exact saved bytes");
        CHECK_MESSAGE(mixed_reopened.at(label) == reference_reopened.at(label),
                      "Opening the mixed project reads the isolated fit's value and uncertainty at this label");
    }
    CHECK_MESSAGE(actual.at("S400") == expected.at("S400"),
                  "Save writes the same fixed coefficient in both arrangements");
    CHECK_MESSAGE(reference_reopened.at("S400").first == fixed_value,
                  "Reopening the isolated project keeps the original fixed value");
    CHECK_MESSAGE(mixed_reopened.at("S400").first == fixed_value,
                  "Reopening the mixed project keeps the original fixed value");
}
