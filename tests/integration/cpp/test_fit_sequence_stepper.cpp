#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include "edi/fit_sequence.hpp"
#include "edi/io.hpp"

namespace {
namespace fs = std::filesystem;

// A private copy of the LBCO HRPT example. The narrowed range makes the profile stage undo a strong
// correlation and the closing reintroduction run, so the state carried between stages is exercised.
struct Example {
    fs::path directory = fs::temp_directory_path() /
                         ("edi-sequence-stepper-" +
                          std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    explicit Example(bool narrow) {
        fs::copy(fs::path(__FILE__).parent_path() / "../../../docs/user/cli/pd-neut-cwl_lbco-hrpt/project",
                 directory, fs::copy_options::recursive);
        if (!narrow) return;
        const auto experiment = directory / "experiments/hrpt.edi";
        std::ifstream input(experiment);
        std::string text(std::istreambuf_iterator<char>{input}, {});
        input.close();
        const auto left = text.find("1 0 5\n");
        const auto right = text.find("2 165 180\n");
        REQUIRE_MESSAGE((left != std::string::npos && right != std::string::npos),
                        "The example declares both exclusion rows the narrowed range edits");
        text.replace(right, 10, "2 93 180\n");
        text.replace(left, 6, "1 0 52\n");
        std::ofstream(experiment) << text;
    }

    ~Example() {
        std::error_code error;
        fs::remove_all(directory, error);
    }

    edi::Project load() const { return edi::load_project(directory.string()); }
};

edi::FitSequenceOptions narrowed() {
    edi::FitSequenceOptions options;
    options.subset = {"experiment.linked_structures[lbco].scale",
                      "experiment.instrument_profile.broad_lorentz_x",
                      "experiment.instrument_profile.broad_lorentz_y"};
    return options;
}

// The saved project, less the fit's wall-clock time, which differs between any two fits.
std::string saved(const edi::Project& project, const fs::path& directory) {
    edi::save_project(project, directory.string());
    std::string text;
    for (const char* file : {"structures/lbco.edi", "experiments/hrpt.edi", "analysis/analysis.edi"}) {
        std::ifstream input(directory / file);
        for (std::string line; std::getline(input, line);)
            if (!line.starts_with("_fit_result.fitting_time")) text += line + "\n";
    }
    return text;
}

}  // namespace

TEST_CASE("Stepping the fit sequence stage by stage gives the single call's report and project") {
    const Example example(true);
    const auto options = narrowed();

    auto whole = example.load();
    std::vector<std::string> whole_stages;
    edi::FitSequenceCallbacks whole_callbacks;
    whole_callbacks.on_stage = [&](const edi::FitSequenceStageOutcome& stage) { whole_stages.push_back(stage.name); };
    const auto expected = edi::run_fit_sequence(whole, options, whole_callbacks);
    REQUIRE_MESSAGE(expected.status == "completed", "The narrowed LBCO sequence completes");

    auto stepped = example.load();
    const auto before = saved(stepped, example.directory / "before");
    edi::FitSequenceRun run(stepped, options);
    REQUIRE_MESSAGE(!run.finished(), "A resolvable scope plans the run instead of refusing it");
    std::vector<std::string> stepped_stages;
    edi::FitSequenceCallbacks callbacks;
    callbacks.on_stage = [&](const edi::FitSequenceStageOutcome& stage) { stepped_stages.push_back(stage.name); };
    bool reduced = false;
    for (std::size_t index = 0; index < run.plan().stages.size(); ++index) {
        REQUIRE_MESSAGE(run.next_stage() == index, "The run offers the planned stages in order");
        const auto outcome = run.run_stage(stepped, index, callbacks);
        REQUIRE_MESSAGE(!run.finished(), "No narrowed LBCO stage hands back");
        CHECK_MESSAGE(outcome.name == run.plan().stages[index].name, "Each step returns its own stage's outcome");
        CHECK_MESSAGE(run.report().stages.back().status == outcome.status,
                      "The report so far ends with the stage just run");
        reduced |= outcome.undone;
    }
    CHECK_MESSAGE(saved(stepped, example.directory / "stepping") == before,
                  "The caller's project stays untouched until the run finishes");
    CHECK_MESSAGE(reduced, "The narrowed range makes one stage undo a correlation, so the retry path is covered");
    CHECK_THROWS_AS_MESSAGE(run.run_stage(stepped, run.next_stage(), callbacks), std::logic_error,
                            "There is no planned stage after the last one");
    const auto& report = run.finish(stepped, callbacks);
    CHECK_MESSAGE(run.finished(), "Finishing ends the run");

    CHECK_MESSAGE(stepped_stages == whole_stages, "Both paths announce the same stages in the same order");
    CHECK_MESSAGE(edi::fit_sequence_report_json(report) == edi::fit_sequence_report_json(expected),
                  "The stepped run reports exactly what the single call reports");
    CHECK_MESSAGE(saved(stepped, example.directory / "stepped") == saved(whole, example.directory / "whole"),
                  "The stepped run leaves the project exactly as the single call does");
    CHECK_MESSAGE(&run.finish(stepped, callbacks) == &report, "Finishing again returns the same report");
}

TEST_CASE("A fit sequence run refuses an unknown scope and steps only in order") {
    const Example example(false);
    auto project = example.load();
    edi::FitSequenceOptions unknown;
    unknown.experiments = {"no-such-experiment"};
    edi::FitSequenceRun refused(project, unknown);
    CHECK_MESSAGE(refused.finished(), "An unknown experiment refuses the run when it is planned");
    CHECK_MESSAGE(refused.report().status == "refused", "The refusal is the run's report");
    CHECK_MESSAGE(edi::fit_sequence_report_json(refused.finish(project)) ==
                      edi::fit_sequence_report_json(edi::run_fit_sequence(project, unknown)),
                  "The refused run reports what the single call reports");
    CHECK_THROWS_AS_MESSAGE(refused.run_stage(project, 0), std::logic_error, "A finished run takes no stage");

    edi::FitSequenceRun run(project, narrowed());
    REQUIRE_MESSAGE(run.plan().stages.size() > 1, "The LBCO plan has several stages");
    CHECK_THROWS_AS_MESSAGE(run.run_stage(project, 1), std::logic_error, "A stage cannot be skipped");
    CHECK_MESSAGE(run.next_stage() == 0, "A refused step leaves the run where it was");
}

TEST_CASE("Cancelling a stepped fit sequence restores the project the way the single call does") {
    const Example example(false);
    const auto cancel_on_second = [](int& asked) {
        edi::FitSequenceCallbacks callbacks;
        callbacks.on_stage = [&asked](const edi::FitSequenceStageOutcome&) { ++asked; };
        callbacks.should_cancel = [&asked] { return asked >= 1; };
        return callbacks;
    };
    auto whole = example.load();
    int whole_asked = 0;
    const auto expected = edi::run_fit_sequence(whole, narrowed(), cancel_on_second(whole_asked));
    REQUIRE_MESSAGE(expected.status == "cancelled", "Cancelling after the first stage cancels the sequence");

    auto stepped = example.load();
    int asked = 0;
    const auto callbacks = cancel_on_second(asked);
    edi::FitSequenceRun run(stepped, narrowed());
    while (!run.finished() && run.next_stage() < run.plan().stages.size())
        run.run_stage(stepped, run.next_stage(), callbacks);
    CHECK_MESSAGE(run.finished(), "A cancelled stage finishes the run before its planned stages run out");
    CHECK_MESSAGE(run.report().status == "cancelled", "The stepped run is cancelled");
    CHECK_MESSAGE(edi::fit_sequence_report_json(run.report()) == edi::fit_sequence_report_json(expected),
                  "The cancelled stepped run reports what the cancelled single call reports");
    CHECK_MESSAGE(saved(stepped, example.directory / "stepped") == saved(whole, example.directory / "whole"),
                  "Both cancelled paths leave the project as it was");
}
