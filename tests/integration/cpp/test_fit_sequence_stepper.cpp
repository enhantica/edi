#include <doctest/doctest.h>

#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "edi/fit_sequence.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"

namespace {
namespace fs = std::filesystem;

// A private copy of the LBCO HRPT example. Cut to 52-64 degrees, freeing Lorentz X and Y makes the profile
// stage undo their strong correlation and fit again with fewer parameters, in few cheap fits.
struct Example {
    fs::path directory = fs::temp_directory_path() /
                         ("edi-sequence-stepper-" +
                          std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    explicit Example(bool narrow) {
        fs::copy(fs::path(__FILE__).parent_path() / "../../../docs/user/cli/pd-neut-cwl_lbco-hrpt/project",
                 directory, fs::copy_options::recursive);
        if (!narrow) return;
        // Only the measured points between 52 and 64 degrees, so each fit is cheap.
        const auto experiment = directory / "experiments/hrpt.edi";
        std::ifstream input(experiment);
        std::string text, line;
        bool data = false;
        while (std::getline(input, line)) {
            if (data && !line.empty() && std::isdigit(static_cast<unsigned char>(line[0]))) {
                const double two_theta = std::stod(line);
                if (two_theta < 52.0 || two_theta > 64.0) continue;
            }
            data = data || line == "_data.intensity_meas_su";
            text += line + "\n";
        }
        input.close();
        REQUIRE_MESSAGE(data, "The example holds its measured points in the experiment file");
        std::ofstream(experiment) << text;
    }

    ~Example() {
        std::error_code error;
        fs::remove_all(directory, error);
    }

    edi::Project load() const { return edi::load_project(directory.string()); }
};

const std::string lorentz_y = "experiment.instrument_profile.broad_lorentz_y";

edi::FitSequenceOptions narrowed() {
    edi::FitSequenceOptions options;
    options.subset = {"experiment.instrument_profile.broad_lorentz_x", lorentz_y};
    return options;
}

double value_of(edi::Project& project, const std::string& path) {
    for (auto& entry : edi::parameter_entries(project))
        if (entry.path == path && entry.parameter) return entry.parameter->value;
    FAIL("The example has no parameter " << path);
    return 0.0;
}

// Every parameter's value, standard uncertainty and free flag: the model state a fit leaves on the project.
std::string parameters_of(edi::Project& project) {
    std::ostringstream text;
    text.precision(17);
    for (auto& entry : edi::parameter_entries(project)) {
        if (!entry.parameter) continue;
        const std::optional<double>& su = entry.parameter->uncertainty;
        text << entry.path << ' ' << static_cast<double>(entry.parameter->value) << ' ';
        if (su) text << *su;
        else text << '-';
        text << ' ' << static_cast<bool>(entry.parameter->free) << '\n';
    }
    return text.str();
}

}  // namespace

// Each case runs a short sequence twice, once per path, to stay inside the integration tier's time bound: the
// retry case stops right after the stage that undoes a correlation, the finish case frees only the scale.
TEST_CASE("Stepping through a correlation retry reports what the single call reports") {
    const Example example(true);
    // Cancel as soon as a stage has been reduced, so both paths stop at the same point after the retry.
    const auto stop_after_retry = [](bool& reduced) {
        edi::FitSequenceCallbacks callbacks;
        callbacks.on_stage = [&reduced](const edi::FitSequenceStageOutcome& stage) { reduced |= stage.undone; };
        callbacks.should_cancel = [&reduced] { return reduced; };
        return callbacks;
    };
    auto whole = example.load();
    bool whole_reduced = false;
    const auto expected = edi::run_fit_sequence(whole, narrowed(), stop_after_retry(whole_reduced));
    REQUIRE_MESSAGE(whole_reduced, "The cut LBCO profile stage undoes a correlation, so the retry path is covered");

    auto stepped = example.load();
    const double start = value_of(stepped, lorentz_y);
    bool reduced = false;
    const auto callbacks = stop_after_retry(reduced);
    edi::FitSequenceRun run(stepped, narrowed());
    REQUIRE_MESSAGE(!run.finished(), "A resolvable scope plans the run instead of refusing it");
    std::size_t retried = run.plan().stages.size();
    while (!run.finished() && run.next_stage() < run.plan().stages.size()) {
        const auto index = run.next_stage();
        const auto outcome = run.run_stage(stepped, index, callbacks);
        if (run.finished()) break;
        CHECK_MESSAGE(outcome.name == run.plan().stages[index].name, "Each step returns its own stage's outcome");
        CHECK_MESSAGE(run.report().stages.back().status == outcome.status,
                      "The report so far ends with the stage just run");
        if (outcome.undone) {
            retried = index;
            CHECK_MESSAGE(outcome.status == "reduced", "The undone stage is accepted on its smaller set");
            CHECK_MESSAGE(!outcome.retry_removed.empty(), "The retry names what it held");
            CHECK_MESSAGE(value_of(stepped, lorentz_y) == start,
                          "The caller's project stays untouched until the run finishes");
        }
    }
    CHECK_MESSAGE(retried < run.plan().stages.size(), "The stepped run reaches the same retry");
    // The stages after the profile are skipped, so the stop takes effect at the closing fits.
    const auto& report = run.finish(stepped, callbacks);
    CHECK_MESSAGE(report.status == "cancelled", "The stop after the retry cancels the stepped run");
    CHECK_MESSAGE(edi::fit_sequence_report_json(report) == edi::fit_sequence_report_json(expected),
                  "The stepped run reports the retry exactly as the single call does");
}

TEST_CASE("Finishing a stepped fit sequence gives the single call's report and project") {
    const Example example(true);
    edi::FitSequenceOptions options;
    options.subset = {"experiment.linked_structures[lbco].scale"};

    auto whole = example.load();
    std::vector<std::string> whole_stages;
    edi::FitSequenceCallbacks whole_callbacks;
    whole_callbacks.on_stage = [&](const edi::FitSequenceStageOutcome& stage) { whole_stages.push_back(stage.name); };
    const auto expected = edi::run_fit_sequence(whole, options, whole_callbacks);
    REQUIRE_MESSAGE(expected.status == "completed", "The scale-only LBCO sequence completes");

    auto stepped = example.load();
    edi::FitSequenceRun run(stepped, options);
    std::vector<std::string> stepped_stages;
    edi::FitSequenceCallbacks callbacks;
    callbacks.on_stage = [&](const edi::FitSequenceStageOutcome& stage) { stepped_stages.push_back(stage.name); };
    for (std::size_t index = 0; index < run.plan().stages.size(); ++index) {
        REQUIRE_MESSAGE(run.next_stage() == index, "The run offers the planned stages in order");
        run.run_stage(stepped, index, callbacks);
        REQUIRE_MESSAGE(!run.finished(), "No scale-only stage hands back");
    }
    CHECK_THROWS_AS_MESSAGE(run.run_stage(stepped, run.next_stage(), callbacks), std::logic_error,
                            "There is no planned stage after the last one");
    const auto& report = run.finish(stepped, callbacks);
    CHECK_MESSAGE(run.finished(), "Finishing ends the run");
    CHECK_MESSAGE(stepped_stages == whole_stages, "Both paths announce the same stages in the same order");
    CHECK_MESSAGE(edi::fit_sequence_report_json(report) == edi::fit_sequence_report_json(expected),
                  "The stepped run reports exactly what the single call reports");
    CHECK_MESSAGE(parameters_of(stepped) == parameters_of(whole),
                  "The stepped run leaves every parameter exactly as the single call does");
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
    auto start = example.load();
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
    CHECK_MESSAGE(parameters_of(whole) == parameters_of(start), "The cancelled single call leaves every parameter as it was");
    CHECK_MESSAGE(parameters_of(stepped) == parameters_of(start), "The cancelled stepped run leaves every parameter as it was");
}

TEST_CASE("Cancelling the last fit of a sequence leaves the project as it was") {
    const Example example(true);
    edi::FitSequenceOptions options;
    options.subset = {"experiment.linked_structures[lbco].scale"};
    auto project = example.load();
    const auto start = parameters_of(project);
    edi::FitSequenceRun run(project, options);
    while (!run.finished() && run.next_stage() < run.plan().stages.size()) run.run_stage(project, run.next_stage());
    REQUIRE_MESSAGE(!run.finished(), "No scale-only stage hands back");

    // The one free scale has no partner to correlate with, so no stage held anything back and only the plateau fit
    // is left to run.
    edi::FitSequenceCallbacks callbacks;
    callbacks.should_cancel = [] { return true; };
    const auto& report = run.finish(project, callbacks);
    CHECK_MESSAGE(report.status == "cancelled", "A stop during the last fit cancels the sequence");
    CHECK_MESSAGE(report.project_restored, "The report says that the project was not changed");
    REQUIRE_MESSAGE(!report.stages.empty(), "The report keeps the stages that ran");
    CHECK_MESSAGE(report.stages.back().name == "plateau", "The plateau fit is the one that was stopped");
    CHECK_MESSAGE(report.stages.back().status == "rejected", "The stopped fit is not accepted");
    CHECK_MESSAGE(report.stages.back().reason == "cancelled", "The stopped fit says why");
    CHECK_MESSAGE(parameters_of(project) == start, "The accepted stages are not written to the project");
}

TEST_CASE("A fit sequence that does not match the project it is written to is refused") {
    const Example example(true);
    edi::FitSequenceOptions options;
    options.subset = {"experiment.linked_structures[lbco].scale"};
    auto project = example.load();
    edi::FitSequenceRun run(project, options);
    while (!run.finished() && run.next_stage() < run.plan().stages.size()) run.run_stage(project, run.next_stage());
    REQUIRE_MESSAGE(!run.finished(), "No scale-only stage hands back");

    auto other = example.load();
    other.experiments.clear();  // the fitted experiment is gone, so its values have nowhere to go
    const auto start = parameters_of(other);
    const auto& report = run.finish(other);
    CHECK_MESSAGE(report.status == "refused", "A result that cannot be written is refused");
    CHECK_MESSAGE(report.reason == "internal_error: The fitted experiments do not match", "The reason names the cause");
    CHECK_MESSAGE(report.project_restored, "The report says that the project was not changed");
    CHECK_MESSAGE(!report.result.has_value(), "A refused run reports no fit result");
    CHECK_MESSAGE(report.parameters.empty(), "A refused run reports no fitted parameters");
    CHECK_MESSAGE(report.banks.empty(), "A refused run reports no dataset figures");
    CHECK_MESSAGE(report.n_points == 0, "A refused run counts no points");
    CHECK_MESSAGE(report.n_free == 0, "A refused run counts no free parameters");
    CHECK_MESSAGE(parameters_of(other) == start, "The project keeps its values and flags");
}
