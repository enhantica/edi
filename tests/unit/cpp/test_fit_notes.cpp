// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include "e04_t9_support.hpp"
#include "edi/fit_job.hpp"
#include "edi/fit_notes.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"

// The lines below the fit results, the steps of Auto fit and the chart during it. The sentences are the ones agreed for
// the fit results; the numbers are put into the project and the report by hand.
namespace {
namespace fs = std::filesystem;

const fs::path fixtures = fs::path(__FILE__).parent_path().parent_path().parent_path() / "fixtures";
const std::string aluminium = "structure.atom_sites[Al].adp_iso";
const std::string missing = " Something may be missing: absorption, surface roughness, atom type.\n";

std::string text_of(const fs::path& path) {
    std::ifstream file(path);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

// Al is 0 in the project, held there by the run that would have given it `fitted`.
edi::FitSequenceReport held_aluminium(double fitted) {
    edi::FitSequenceReport report;
    report.status = "completed";
    report.result.emplace();
    report.result->converged = true;
    edi::FitSequenceHeld held;
    held.path = aluminium;
    held.rule = "physical_check:adp_iso";
    held.value = 0;
    held.fitted = fitted;
    held.fitted_su = 0.12;
    report.held = {held};
    return report;
}

edi::FitSequenceStageOutcome step(const std::string& name, const std::string& status, double before, double after) {
    edi::FitSequenceStageOutcome one;
    one.name = name;
    one.status = status;
    one.chi_square_before = before;
    one.chi_square_after = after;
    one.fits.emplace_back();
    one.fits.back().kind = "first";
    return one;
}

// A fit writes its result tables beside the project, so it is run on a copy.
struct Copy {
    fs::path folder = fs::temp_directory_path() / ("edi-fit-notes-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    explicit Copy(const fs::path& project) { fs::copy(project, folder, fs::copy_options::recursive); }
    ~Copy() {
        std::error_code ignored;
        fs::remove_all(folder, ignored);
    }
    Copy(const Copy&) = delete;
    Copy& operator=(const Copy&) = delete;
};

// The displayed fit's sum of squares, from the frame's own curves.
double sum_of_squares(const edi::PatternSource& pattern, const edi::Project& project) {
    const auto& su = project.experiment().data->intensity_meas_su.get();
    double sum = 0;
    for (std::size_t i = 0; i < su.size(); ++i) sum += std::pow((pattern.meas->at(i) - pattern.calc->at(i)) / su[i], 2);
    return sum;
}

// The run waits at its checkpoints until the owner has taken all it sent, so a Cancel pressed on a kept step's pattern
// reaches the run before its next step ends.
class InStep {
    std::mutex mutex_;
    std::condition_variable taken_;
    std::size_t waiting_ = 0;
   public:
    void sent() {
        const std::lock_guard lock(mutex_);
        ++waiting_;
    }
    void took() {
        const std::lock_guard lock(mutex_);
        --waiting_;
        taken_.notify_all();
    }
    void wait() {
        std::unique_lock lock(mutex_);
        taken_.wait_for(lock, std::chrono::seconds(10), [this] { return waiting_ == 0; });
    }
};

}  // namespace

TEST_CASE("The notes below a fit's results say what is not physical, held and not determined") {
    const auto project = edi::load_project((fixtures / "fit_notes/stored").string());
    const std::string stored = text_of(fixtures / "fit_notes/notes.txt");
    REQUIRE_MESSAGE(!stored.empty(), "The agreed lines are read from their file");
    CHECK_MESSAGE(edi::fit_notes_text(edi::fit_notes(project)) == stored, "A saved fit has the notes that follow from its values");

    const auto split = stored.find("Not determined");
    for (const auto& [fitted, line] : {std::pair{-0.70, "Held at 0: B of Al, it would be −0.70(12)." + missing},
                                       std::pair{-0.10, std::string("Held at 0: B of Al, it would be −0.10(12). Zero within its uncertainty.\n")}}) {
        auto report = held_aluminium(fitted);
        const auto notes = edi::fit_notes(project, &report);
        CHECK_MESSAGE(edi::fit_notes_text(notes) == stored.substr(0, split) + line + stored.substr(split),
                      "The run's report adds what Auto fit held, below what cannot be true");
        REQUIRE_MESSAGE(notes.notes.size() == 3, "Each of the three kinds has one note");
        CHECK_MESSAGE((notes.notes[0].serious && !notes.notes[1].serious && !notes.notes[2].serious),
                      "Only a value that cannot be true is a serious note");
        report.result.reset();
        CHECK_MESSAGE(edi::fit_notes(project, &report).notes.empty(),
                      "Auto fit without a kept result cannot report notes from an earlier fit");
    }
}

TEST_CASE("More than four notes end in a line that counts the rest") {
    edi::FitNotes notes;
    for (const char* text : {"a.", "b.", "c.", "d."}) notes.notes.push_back({"held", "Held at 0", text, false, {}});
    CHECK_MESSAGE(edi::fit_notes_text(notes) == "Held at 0: a.\nHeld at 0: b.\nHeld at 0: c.\nHeld at 0: d.\n", "Four notes are all shown");
    notes.notes.push_back(notes.notes.back());
    CHECK_MESSAGE(edi::fit_notes_text(notes) == "Held at 0: a.\nHeld at 0: b.\nHeld at 0: c.\nand 2 more\n",
                  "With five the fourth line says how many are left out");
}

TEST_CASE("The steps of Auto fit say which were kept, taken back, tried and held") {
    const auto project = edi::load_project((fixtures / "fit_notes/stored").string());
    auto report = held_aluminium(-0.70);
    auto first = step("profile.cell", "accepted", 407.0, 71.8);
    first.added = {"structure.cell.length_a", "experiment.background[1].coef"};
    auto absorption = step("effect.absorption", "undone", 71.8, std::nan(""));
    absorption.reason = "no_real_improvement";
    auto skipped = step("structure.moments", "skipped", 71.8, std::nan(""));
    skipped.fits.clear();
    auto second = step("everything", "undone", 2.82, 3.12);
    second.part = 2;
    second.reason = "higher_end";
    auto physical = step("physical_values", "accepted", 2.82, 2.96);
    physical.retry_removed = {aluminium};
    report.stages = {first, absorption, skipped, second, physical};

    const auto steps = edi::fit_steps(project, report);
    REQUIRE_MESSAGE(steps.size() == 4, "A step that fitted nothing is not listed");
    for (std::size_t i = 0; i < steps.size(); ++i) CHECK_MESSAGE(steps[i].number == static_cast<int>(i) + 1, "The steps are numbered in their order");
    CHECK_MESSAGE((steps[0].mark == "kept" && steps[0].chi_square == "407.00 → 71.80" && steps[0].reason.empty()),
                  "The first kept step gives where the fit came from and needs no reason: ", steps[0].chi_square);
    CHECK_MESSAGE(steps[0].text == "Cell, background",
                  "It names what it fitted: ", steps[0].text);
    CHECK_MESSAGE((steps[1].mark == "taken_back" && steps[1].text == "Absorption, tried" && steps[1].chi_square == "–"),
                  "A correction that was tried says so: ", steps[1].text, " ", steps[1].chi_square);
    CHECK_MESSAGE((steps[1].reason.starts_with("No real improvement") && steps[1].reason.ends_with("off again")),
                  "It says why it is off again: ", steps[1].reason);
    CHECK_MESSAGE((steps[2].mark == "taken_back" && steps[2].text == "Second attempt from the start" && steps[2].chi_square == "3.12" &&
                   steps[2].reason == "Not better, not used"),
                  "A second attempt that was not better was not used: ", steps[2].text, " ", steps[2].reason);
    CHECK_MESSAGE((steps[3].mark == "held" && steps[3].text == "B of Al held at 0" && steps[3].chi_square == "2.96" &&
                   steps[3].reason == "It would be −0.70(12)"),
                  "The last step says what was held and what it would be: ", steps[3].text, " ", steps[3].reason);
}

TEST_CASE("Auto fit sends the chart one pattern for each step it keeps and none after Cancel") {
    for (const bool cancelled : {false, true}) {
        CAPTURE(cancelled);
        const Copy copy(fixtures / "fit_notes/angle-absorbed");
        auto live = edi::load_project(copy.folder.string());
        e04_t9::OwnerQueue queue;
        InStep in_step;
        edi::work::Worker worker([&](auto delivery) {
            in_step.sent();
            queue.post(std::move(delivery));
        });
        std::vector<edi::FitSequenceStageOutcome> kept;
        std::vector<edi::FitFrame> frames;
        std::optional<edi::FitReport> final;
        std::size_t after_cancel = 0;
        bool stop_sent = false;
        edi::FitJob::Hooks hooks;
        hooks.frame = [&](const edi::FitFrame& frame) {
            if (stop_sent) ++after_cancel;
            frames.push_back(frame);
        };
        hooks.finished = [&](const edi::FitReport& report) { final = report; };
        edi::FitJob fit(live, worker, std::move(hooks), {}, [&]() noexcept {
            in_step.wait();
            return false;
        });
        const bool started = fit.start_sequence({}, [&](const edi::FitSequenceStageOutcome& stage) {
            if (stage.status != "accepted" && stage.status != "reduced") return;
            CHECK_MESSAGE((stop_sent || frames.size() == kept.size()), "Each kept step has sent its pattern before the next one ends");
            kept.push_back(stage);
        });
        REQUIRE_MESSAGE(started, "The project can be fitted by Auto fit");
        while (!final) {
            queue.one();
            if (cancelled && !stop_sent && frames.size() == 1) {
                fit.cancel();
                stop_sent = true;
            }
            in_step.took();
        }
        queue.drain();
        if (cancelled) {
            CHECK_MESSAGE(stop_sent, "The first kept step was on the chart when the user cancelled");
            CHECK_MESSAGE(after_cancel == 0, "The run sends no pattern of a later step after Cancel");
            CHECK_MESSAGE(final->status == edi::FitStatus::CANCELLED, "The run ends as cancelled");
            continue;
        }
        REQUIRE_MESSAGE(kept.size() >= 2, "The run keeps more than one step, so the chart moves");
        REQUIRE_MESSAGE(frames.size() == kept.size(), "The chart gets one pattern for each kept step");
        for (std::size_t i = 0; i < frames.size(); ++i) {
            REQUIRE_MESSAGE((frames[i].size() == 1 && frames[i][0].calc), "The pattern of the one dataset is there");
            const double points = static_cast<double>(live.experiment().data->intensity_meas_su.get().size());
            const double freedom = sum_of_squares(frames[i][0], live) / kept[i].chi_square_after;
            CHECK_MESSAGE((std::abs(freedom - std::round(freedom)) < 1e-3 && freedom < points && freedom > points - 6),
                          "The curve is the one this step's chi-square is of: N - P = ", freedom);
        }
    }
}
