// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>

#include "edi/model.hpp"

namespace {
std::string refusal(edi::Project& project) {
    try {
        (void)project.fit_sequential();
    } catch (const std::invalid_argument& error) {
        return error.what();
    }
    return {};
}
}  // namespace

TEST_CASE("A sequential fit names what its project lacks") {
    edi::Project project;
    project.fitting_mode = "sequential";

    CHECK_MESSAGE(refusal(project).find("no directory") != std::string::npos,
                  "A project that was never saved has no folder to read the scan from");

    // The folder is only named here: the missing scan folder is refused before anything is read.
    project.path = (std::filesystem::temp_directory_path() / "edi-scan-refusal").string();
    CHECK_MESSAGE(refusal(project).find("_sequential_fit.data_dir") != std::string::npos,
                  "A saved project without a scan folder is told which item to set");

    auto second = std::make_shared<edi::BraggPdExperiment>();
    second->name = "second";
    project.experiments.push_back(second);
    CHECK_MESSAGE(refusal(project).find("2 experiments") != std::string::npos,
                  "A scan of single files takes one experiment, and the refusal counts those there are");
}
