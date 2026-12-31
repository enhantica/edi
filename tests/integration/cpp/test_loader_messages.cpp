// SPDX-License-Identifier: BSD-3-Clause
// What the project loader tells its caller beside the project: the file each warning comes from,
// the order of the warnings, and the file a refusal is about.
#include "../../fixtures/projects/example_roots.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "assistant_project_io.hpp"
#include "edi/io.hpp"
#include "edi/model.hpp"

namespace {
namespace fs = std::filesystem;

// A copy of the small LBCO simulation: one structure, one experiment with a calculation grid.
struct Folder {
    fs::path path = fs::temp_directory_path() /
                    ("edi-loader-messages-" +
                     std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Folder() {
        fs::copy(fs::path(__FILE__).parent_path() /
                     "../../../" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco_simulation/project",
                 path, fs::copy_options::recursive);
    }
    ~Folder() {
        std::error_code error;
        fs::remove_all(path, error);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;

    void write(const std::string& relative, const std::string& text) const {
        std::ofstream(path / relative, std::ios::binary) << text;
    }
    void append(const std::string& relative, const std::string& text) const {
        std::ofstream(path / relative, std::ios::binary | std::ios::app) << text;
    }
    void replace(const std::string& relative, const std::string& from,
                 const std::string& to) const {
        std::ifstream file(path / relative, std::ios::binary);
        std::string text(std::istreambuf_iterator<char>{file}, {});
        file.close();
        const auto at = text.find(from);
        REQUIRE_MESSAGE(at != std::string::npos, "The example holds the changed line: ", from);
        write(relative, text.replace(at, from.size(), to));
    }
};

std::string refusal(const Folder& folder) {
    try {
        edi::load_project(folder.path.string());
    } catch (const std::exception& error) {
        return error.what();
    }
    return {};
}

// The assistant's result holds its measured data, so the calculation grid gives way to six points.
std::string assistant_refusal(const Folder& folder) {
    folder.replace("experiments/hrpt.edi",
                   "_data_range.two_theta_min 10\n_data_range.two_theta_max 160\n"
                   "_data_range.two_theta_step 0.05\n",
                   "loop_\n_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n"
                   "30 10 1\n40 12 1\n50 9 1\n60 8 1\n70 10 1\n80 11 1\n");
    try {
        edi::detail::load_assistant_project(folder.path.string());
    } catch (const edi::IoError& error) {
        return error.what();
    }
    return {};
}
}  // namespace

TEST_CASE("The loader gives each warning with its file, in the order it reads the files") {
    const Folder folder;
    folder.append("experiments/hrpt.edi", "\n_calculator.type other\n");
    folder.replace("analysis/analysis.edi", "_minimizer.type crysta", "_minimizer.type other");
    folder.append("analysis/analysis.edi", "\nloop_\n_constraint.expression\n\"a = b\"\n");
    folder.append("project.edi", "\n_rendering_plot.type other\n");
    // An occupancy is a fraction of a full site, so 1.5 lies outside its range.
    folder.replace("structures/lbco.edi", "La La 0 0 0 a 0.5", "La La 0 0 0 a 1.5");

    std::vector<std::pair<std::string, std::string>> given;
    edi::load_project(folder.path.string(), edi::ProjectLoadMode::Construction,
                      [&given](const std::string& file, const std::string& message) {
                          given.emplace_back(file, message);
                      });

    // The file and a part of each message. The constraint names aliases the project does not
    // declare; the relations are about no one file.
    const std::vector<std::pair<std::string, std::string>> expected{
        {"experiments/hrpt.edi", "unsupported _calculator.type \"other\" - using crysta"},
        {"analysis/analysis.edi", "unsupported _minimizer.type \"other\" - using crysta"},
        {"project.edi", "unsupported _rendering_plot.type \"other\" - using auto"},
        {"structures/lbco.edi", "is outside its admissible range"},
        {"",
         "The aliases and constraints do not hold, so the calculation waits until they are fixed"},
    };
    auto from = given.begin();
    for (const auto& [file, part] : expected) {
        const auto found = std::find_if(from, given.end(), [&part](const auto& warning) {
            return warning.second.find(part) != std::string::npos;
        });
        REQUIRE_MESSAGE(found != given.end(), "The warning follows the ones before it: ", part);
        CHECK_MESSAGE(found->first == file, "The warning names the file it comes from: ", part);
        from = std::next(found);
    }
}

TEST_CASE("A refused project names the file that was being read") {
    edi::take_failed_file();
    {
        const Folder folder;
        folder.append("analysis/analysis.edi", "\n_minimizer.max_iterations 0\n");
        CHECK_MESSAGE(refusal(folder).find("_minimizer.max_iterations") != std::string::npos,
                      "The iteration bound needs a positive integer");
        const auto file = folder.path / "analysis" / "analysis.edi";
        CHECK_MESSAGE(edi::take_failed_file() == file.string(),
                      "A fault in the analysis file is about that file");
    }
    {
        const Folder folder;
        folder.write("project.edi", "_edi.schema_version 4\n");
        CHECK_MESSAGE(refusal(folder).find("_edi.schema_version") != std::string::npos,
                      "The loader reads project records of versions 1 to 3");
        CHECK_MESSAGE(edi::take_failed_file() == (folder.path / "project.edi").string(),
                      "A fault in the project record is about that file");
    }
}

TEST_CASE("An assistant's result may declare no scan and no report files") {
    {
        const Folder folder;
        folder.append("analysis/analysis.edi", "\n_sequential_fit.data_dir scan\n");
        CHECK_MESSAGE(assistant_refusal(folder) ==
                          "assistant result external scan declarations are unsupported",
                      "A scan folder lies outside the result");
    }
    {
        const Folder folder;
        fs::create_directory(folder.path / "reports");
        folder.write("reports/report.edi",
                     "_edi.schema_version 3\nloop_\n_report_file.name\nsummary\n");
        CHECK_MESSAGE(
            assistant_refusal(folder) == "assistant result external report files are unsupported",
            "A saved report lies outside the result");
    }
}
