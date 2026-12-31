#include "../../fixtures/projects/example_roots.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "edi/background_estimate.hpp"
#include "edi/fit_sequence.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"

namespace fs = std::filesystem;

namespace {

// LiF with Cu K-alpha: FullProf's calculated profile, zero between the peaks, with no background of its own.
edi::Project calculated_profile(double background) {
    auto project = edi::load_project(
        (fs::path(__FILE__).parent_path() / "../../../" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-xray-cwl_lif_single/project").string());
    auto& data = *project.experiments.front()->data;
    std::vector<double> intensity = data.intensity_meas.get();
    for (double& value : intensity) value += background;
    data.intensity_meas = intensity;
    return project;
}

}  // namespace

TEST_CASE("A calculated profile's background estimate places a bounded number of points") {
    // Zero between the peaks, and nearly zero (a third of the uncertainty of 1).
    for (const double background : {0.0, 0.3}) {
        CAPTURE(background);
        const auto project = calculated_profile(background);
        const auto& experiment = *project.experiments.front();
        const auto estimate = edi::estimate_background(experiment, edi::background_estimate_options(experiment));
        CHECK_MESSAGE(estimate.points.size() >= 2, "an estimate still spans the pattern");
        CHECK_MESSAGE(estimate.points.size() <= edi::kMostEstimatedBackgroundPoints,
                      "a background with nothing to follow gets tens of points, not one per data point");
    }
}

TEST_CASE("A number of points the experiment asks for is placed as asked") {
    const auto project = calculated_profile(0.0);
    const auto& experiment = *project.experiments.front();
    auto options = edi::background_estimate_options(experiment);
    options.n_points = 150;
    CHECK_MESSAGE(edi::estimate_background(experiment, options).points.size() == 150,
                  "the bound applies only when the number is left blank");
}

TEST_CASE("The standard fit of a calculated profile frees a bounded background") {
    auto project = calculated_profile(0.0);
    // Where something is marked free, only that is fitted.
    for (auto& entry : edi::parameter_entries(project))
        if (entry.parameter) entry.parameter->free = false;
    const edi::FitSequenceRun run(project, {});
    const auto& stages = run.plan().stages;
    std::set<std::string> background;
    for (const auto& stage : stages)
        for (const auto& path : stage.paths)
            if (path.find(".background[") != std::string::npos) background.insert(path);
    CHECK_MESSAGE(background.size() >= 2, "the groups free the estimated points");
    CHECK_MESSAGE(background.size() <= edi::kMostEstimatedBackgroundPoints,
                  "the groups free tens of points, not thousands");
}
