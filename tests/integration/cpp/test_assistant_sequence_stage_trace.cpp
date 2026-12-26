#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <set>
#include <string>
#include <vector>

#include "edi/fit_sequence.hpp"
#include "edi/io.hpp"

namespace {
namespace fs = std::filesystem;
using Paths = std::set<std::string>;
const std::string scale = "experiment.linked_structures[lbco].scale";
const std::string lorentz_x = "experiment.instrument_profile.broad_lorentz_x";
const std::string lorentz_y = "experiment.instrument_profile.broad_lorentz_y";

struct FitSource {
    fs::path directory =
        fs::temp_directory_path() /
        ("edi-sequence-trace-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    FitSource() {
        const auto example = fs::path(__FILE__).parent_path() /
                             "../../../docs/user/cli/pd-neut-cwl_lbco-hrpt/project";
        fs::copy(example, directory, fs::copy_options::recursive);
    }

    ~FitSource() {
        std::error_code error;
        fs::remove_all(directory, error);
    }

    void narrow_peak_range() const {
        const auto experiment = directory / "experiments/hrpt.edi";
        std::ifstream input(experiment);
        std::string text(std::istreambuf_iterator<char>{input}, {});
        input.close();
        const auto left = text.find("1 0 5\n");
        const auto right = text.find("2 165 180\n");
        REQUIRE_MESSAGE((left != std::string::npos && right != std::string::npos),
                        "The measured fixture must have both declared exclusion rows");
        text.replace(right, 10, "2 93 180\n");
        text.replace(left, 6, "1 0 52\n");
        std::ofstream output(experiment);
        output << text;
    }
};

struct Trial {
    Paths population;
    double objective;
    double x = std::numeric_limits<double>::quiet_NaN();
};

Paths adding(Paths existing, const std::vector<std::string>& added) {
    existing.insert(added.begin(), added.end());
    return existing;
}

void check_trace(bool narrow) {
    FitSource source;
    edi::FitSequenceOptions options;
    if (narrow) {
        source.narrow_peak_range();
        options.subset = {scale, lorentz_x, lorentz_y};
    }
    auto project = edi::load_project(source.directory.string());
    std::vector<Trial> trials;
    std::vector<std::string> stages;
    std::vector<std::string> terminal_trials;
    std::vector<Paths> profile_trials;
    std::size_t visited = 0;
    Paths accepted;
    double previous = std::numeric_limits<double>::infinity();
    bool reduced = false;
    edi::FitSequenceCallbacks callbacks;
    callbacks.on_iteration = [&](const edi::IterationRecord& record) {
        Paths free;
        for (const auto& entry : record.values) free.insert(entry.first);
        REQUIRE_MESSAGE(record.objective_value.has_value(),
                        "The real fitter must stream the weighted objective for each step");
        if (record.iteration == 1) trials.push_back({free, *record.objective_value});
        REQUIRE_MESSAGE(!trials.empty(), "Each native attempt must start its own iteration trace");
        CHECK_MESSAGE(free == trials.back().population,
                      "The attempt must keep the actual free membership from its first iteration");
        trials.back().objective = *record.objective_value;
        if (const auto x = record.values.find(lorentz_x); x != record.values.end())
            trials.back().x = x->second;
    };
    callbacks.on_stage = [&](const edi::FitSequenceStageOutcome& stage) {
        CAPTURE(stage.name);
        CAPTURE(stage.status);
        CAPTURE(stage.reason);
        CAPTURE(stage.pair_correlation);
        if (stage.name == "reintroduction" || stage.name == "plateau") {
            terminal_trials.push_back(stage.name + " " + stage.status);
            if (stage.name == "reintroduction")
                CHECK_MESSAGE((stage.tried == std::vector<std::string>{lorentz_x} &&
                               stage.reason.ends_with("negative:" + lorentz_x)),
                              "The late trial frees only Lorentz-X, which is negative again");
            REQUIRE_MESSAGE((stage.status == "accepted" || stage.status == "rejected"),
                            "Each terminal decision must record whether its fit was adopted");
            REQUIRE_MESSAGE((trials.size() == visited + stage.fits.size() && trials.size() > visited),
                            "Every terminal fit must have its own native attempt");
            CHECK_MESSAGE(trials[visited].population == adding(accepted, stage.tried),
                          "Terminal trials must retain earlier directions and add only their "
                          "declared directions at the first fit");
            if (stage.name == "plateau") {
                CHECK_MESSAGE((stage.tried.empty() && trials.size() == visited + 1),
                              "Plateau checks the retained free set in one fit");
            }
            if (stage.status == "accepted") {
                for (const auto& path : stage.retry_removed) accepted.erase(path);
                accepted = adding(accepted, stage.accepted);
                CHECK_MESSAGE(trials.back().population == accepted,
                              "An adopted terminal fit must use the surviving free directions");
                const double objective = trials.back().objective;
                CHECK_MESSAGE(
                    (std::isfinite(objective) &&
                     objective <= previous + 1e-12 * std::max(1.0, previous)),
                    "An accepted terminal trial must preserve the weighted objective bound");
                previous = objective;
            }
            visited = trials.size();
            return;
        }
        if (stage.status == "skipped") {
            CHECK_MESSAGE(trials.size() == visited,
                          "A skipped group must issue no native attempt");
            return;
        }
        stages.push_back(stage.name);
        if (stage.name == "profile")
            profile_trials.emplace_back(stage.tried.begin(), stage.tried.end());
        REQUIRE_MESSAGE((stage.status == "accepted" || stage.status == "reduced"),
                        "The witness must reach settlement on each eligible group");
        REQUIRE_MESSAGE(trials.size() == visited + (stage.undone ? 2 : 1),
                        "Each stage gets one attempt and at most one reduced retry");
        if (stage.undone) {
            REQUIRE_MESSAGE((narrow && stage.name == "profile" &&
                             stage.tried == std::vector<std::string>{lorentz_y}),
                            "This range exercises a held retry when it adds Lorentz-Y");
            CHECK_MESSAGE((trials[visited].x < 0 && stage.reason == "negative:" + lorentz_x),
                          "The native trial makes the already released Lorentz-X negative");
            CHECK_MESSAGE(stage.retry_removed == std::vector<std::string>{lorentz_x},
                          "The retry identifies Lorentz-X as the direction to hold");
            CHECK_MESSAGE((!trials.back().population.contains(lorentz_x) &&
                           trials.back().population.contains(scale) &&
                           trials.back().population.contains(lorentz_y)),
                          "The held retry drops the negative width and retains scale and Y");
        }
        CHECK_MESSAGE(trials[visited].population == adding(accepted, stage.tried),
                      "The engine must retain every earlier free direction on the next trial");
        for (const auto& path : stage.retry_removed) accepted.erase(path);
        accepted = adding(accepted, stage.accepted);
        CHECK_MESSAGE(trials.back().population == accepted,
                      "The actual accepted attempt must contain the retained and surviving terms");
        const double objective = trials.back().objective;
        CHECK_MESSAGE(
            (std::isfinite(objective) && objective <= previous + 1e-12 * std::max(1.0, previous)),
            "Each accepted trial must preserve the weighted objective bound");
        previous = objective;
        visited = trials.size();
        reduced |= stage.undone;
    };
    const auto report = edi::run_fit_sequence(project, options, callbacks);
    REQUIRE_MESSAGE(report.status == "completed", "The stage trace must reach a completed fit");
    CHECK_MESSAGE(reduced == narrow, "Only the narrowed measured range must exercise the retry");
    const auto expected_stages =
        narrow ? std::vector<std::string>{"scale", "profile", "profile"}
               : std::vector<std::string>{"scale", "background", "profile", "profile", "adp"};
    CHECK_MESSAGE(stages == expected_stages,
                  "Every eligible group and separate optional stage must run");
    const auto expected_profile_trials = narrow
        ? std::vector<Paths>{{lorentz_x}, {lorentz_y}}
        : std::vector<Paths>{{"experiment.instrument_profile.broad_gauss_u",
                              "experiment.instrument_profile.broad_gauss_v",
                              "experiment.instrument_profile.broad_gauss_w"},
                             {lorentz_y}};
    CHECK_MESSAGE(profile_trials == expected_profile_trials,
                  "Each optional width is released in its own stage after the earlier profile terms");
    // The narrowed range holds Lorentz-X below zero: it is tried once more, alone, after the plateau.
    const auto expected_terminal_trials =
        narrow ? std::vector<std::string>{"plateau accepted", "reintroduction rejected"}
               : std::vector<std::string>{"plateau accepted"};
    REQUIRE_MESSAGE(terminal_trials == expected_terminal_trials,
                    "One plateau check comes first and only a held width is tried again after it");
    // An undone trial changes nothing that was kept.
    CHECK_MESSAGE((trials.size() == visited &&
                   trials[visited - (narrow ? 2 : 1)].population == accepted),
                  "The plateau checks exactly the retained and surviving free directions");
}
}  // namespace

TEST_CASE("Assistant native iterations retain free membership and the weighted stage objective") {
    check_trace(false);
}

TEST_CASE("Assistant reduced retry retains the previously accepted scale on the engine boundary") {
    check_trace(true);
}
