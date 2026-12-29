// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_STAGED_FIT_SCREEN_HPP
#define EDI_STAGED_FIT_SCREEN_HPP

// Plays an Auto fit as the desktop shows it, on the project alone: the fit's result, Undo, the boxes and relations, the
// values set in their fields, Fit. What the solver really began from must be what the project showed at the click: a value
// or a Free box that differs changed with nothing shown. Only a term the fit holds may be set, and the scales a fit of the
// scales alone ended on, for the fit it was made for: `took` says which fit was clicked with which of them on the project, for
// the caller to compare with what its example must do. The Undo of such a fit brings back every value it was clicked with, and
// after the last fit the project is, by Undo and by steps that set a value, where the sequence ended. An Undo changes no term to a value no fit showed. After every step the app asks for the next one from the
// beginning, the Undo first, and so does this: steps that take each other back never reach the click.

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "edi/edit.hpp"
#include "edi/fit_job.hpp"
#include "edi/fit_sequence.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/worker.hpp"

namespace edi_test {

struct StagedFitScreen {
    int fits = 0, undos = 0;
    std::vector<int> set;                  // how many values were set before a fit, where some were
    std::vector<std::string> unexplained;  // "fit <n>, <group> <kind>: <path> <shown> -> <started from>"
    std::vector<std::string> took;         // "fit <source> to fit <n>, <group>: <its scales>"
    int unseen = 0;                        // the fits whose solver did not start
    edi::FitSequenceReport report;
};

// What a playback does wrong on purpose, so that the checks are seen to fail: the scales are not set where they belong, they
// are set for the fit after it, or the Undo of the last fit is left out. `refuse`: this fit is refused by the engine.
struct StagedFitFault {
    enum Kind { None, Lost, Elsewhere, NoLastUndo } kind = None;
    int refuse = 0;
};

inline std::map<std::string, double> independent_values(edi::Project& project) {
    std::map<std::string, double> values;
    for (const auto& entry : edi::parameter_entries(project))
        if (entry.parameter && entry.parameter->dependence == edi::Dependence::Independent)
            values.emplace(entry.path, entry.parameter->value.get());
    return values;
}

inline std::string exact(double value) {
    std::array<char, 32> text{};
    return {text.data(), std::to_chars(text.data(), text.data() + text.size(), value).ptr};
}

inline StagedFitScreen play_staged_fit(edi::Project& live, const edi::FitSequenceOptions& options, StagedFitFault fault = {}) {
    StagedFitScreen screen;
    std::atomic<int> refuse = 0;  // at this message from the worker: the first one is sent before the solver starts
    std::mutex mutex;
    std::condition_variable arrived;
    std::deque<edi::work::Delivery> deliveries;
    edi::work::Worker worker([&](edi::work::Delivery delivery) {
        if (refuse > 0 && refuse.fetch_sub(1) == 1) throw std::runtime_error("refused here");
        const std::scoped_lock lock(mutex);
        deliveries.push_back(std::move(delivery));
        arrived.notify_one();
    });
    edi::FitJob job(live, worker, {});
    if (!job.begin_sequence(options)) return screen;
    // Every edit that shows the sequence leaves its values the sequence's own, as in the app.
    const auto edit = [&](const edi::Edit& change) {
        const auto owned = job.sequence_owned();
        change();
        edi::complete_relations(live);
        job.sequence_wrote(owned);
    };
    // Every value a parameter had on the project with something shown for it: a fit's result, or one that was set.
    std::map<std::string, std::set<double>> seen;
    const auto note = [&seen](const std::map<std::string, double>& values) {
        for (const auto& [path, value] : values) seen[path].insert(value);
    };
    const auto opening = independent_values(live);
    note(opening);
    std::map<std::string, double> scales, clicked;  // where the last fit of the scales alone ended, and what it was clicked with
    const auto scale = [](const std::string& path) { return path.find("linked_structures[") != std::string::npos && path.ends_with(".scale"); };
    int source = 0;  // the number of that fit
    std::map<std::string, double> late, result;  // `result`: the values the last fit showed
    const auto write = [&](const std::vector<std::pair<std::string, double>>& values) {
        std::vector<std::pair<edi::Parameter*, double>> fields;
        for (const auto& entry : edi::parameter_entries(live))
            for (const auto& [path, value] : values)
                if (entry.parameter && entry.path == path) fields.emplace_back(entry.parameter, value);
        edit(edi::Edit::values(std::move(fields), &live));
    };
    bool boxes = false, from_scales = false, scales_shown = false;
    std::string before;  // the group of the fit before this one
    int steps = 0, set = 0;
    while (!job.sequence_finished()) {
        if (++steps > 20) {
            screen.unexplained.push_back("fit " + std::to_string(screen.fits + 1) + ": its steps never reach the click");
            break;
        }
        (void)job.show_sequence_background();
        if (const auto back = job.sequence_back()) {
            edit(edi::Edit::restore_relations(live, *back));
            ++screen.undos;
            for (const auto& [path, value] : independent_values(live))
                if (const auto at = seen.find(path); at != seen.end() && !at->second.contains(value))
                    screen.unexplained.push_back("undo " + std::to_string(screen.undos) + ": " + path + " -> " + exact(value));
            if (std::exchange(scales_shown, false) && independent_values(live) != clicked)
                screen.unexplained.push_back("undo " + std::to_string(screen.undos) + ": not where the fit of the scales was clicked");
            continue;
        }
        const auto inputs = job.sequence_inputs();
        if (!inputs) break;
        if (!std::exchange(boxes, true)) {
            auto rows = edi::capture_relations(live);
            const auto wanted = edi::capture_relations(*inputs->project);
            rows.aliases = wanted.aliases;
            rows.constraints = wanted.constraints;
            for (auto& state : rows.parameters)
                for (const auto& other : wanted.parameters)
                    if (other.unique_name == state.unique_name) state.free = other.free;
            edit(edi::Edit::restore_relations(live, rows));
            continue;
        }
        const std::string fit = "fit " + std::to_string(screen.fits + 1) + ", " + inputs->name + " " + inputs->kind;
        const auto unexplained = [&screen, &fit](const std::string& path, const std::string& what) {
            screen.unexplained.push_back(std::string(fit).append(": ").append(path).append(what));
        };
        // The fit right after it, and the first one of a second attempt: that of everything, or with ticked boxes, where the
        // first attempt was a fit of everything ticked, that of the scales.
        const bool takes = inputs->kind == "first" && (from_scales || (inputs->part == 2 && inputs->name == "everything") ||
                                                       (inputs->name == "structure.scale" && before == "first_fit"));
        // The scales' own fit before a second attempt is made from the project's start.
        const bool again = inputs->kind == "scales";
        auto values = job.sequence_values();
        if ((fault.kind == StagedFitFault::Lost || fault.kind == StagedFitFault::Elsewhere) && takes)
            std::erase_if(values, [&](const auto& row) {
                if (!scales.contains(row.first)) return false;
                if (fault.kind == StagedFitFault::Elsewhere) late.insert(row);
                return true;
            });
        else if (!late.empty()) write({late.begin(), late.end()}), late.clear();
        if (!values.empty()) {
            for (const auto& [path, value] : values)
                if (const auto& from = again ? opening : scales; inputs->free.contains(path) &&
                    !((takes || again) && scale(path) && from.contains(path) && from.at(path) == value))
                    unexplained(path, " is set and fitted");
            write(values);
            set += static_cast<int>(values.size());
            continue;
        }
        if (set > 0) screen.set.push_back(set);
        steps = set = 0;
        scales_shown = false;
        boxes = false;
        const auto shown = independent_values(live);
        note(shown);
        std::string given;
        for (const auto& [path, value] : scales)
            if (inputs->free.contains(path) && shown.contains(path) && shown.at(path) == value && value != clicked[path] &&
                (source == screen.fits || result[path] != value)) given += (given.empty() ? "" : " ") + path;
        if (!given.empty())
            screen.took.push_back("fit " + std::to_string(source) + " to fit " + std::to_string(screen.fits + 1) + ", " + inputs->name + ": " + given);
        refuse = fault.refuse == screen.fits + 1 ? 2 : 0;
        bool ended = false;
        if (!job.start_sequence_fit([&](const std::vector<edi::FitSequenceStageOutcome>&) { ended = true; })) break;
        while (!ended) {
            std::unique_lock lock(mutex);
            arrived.wait(lock, [&] { return !deliveries.empty(); });
            const auto next = std::move(deliveries.front());
            deliveries.pop_front();
            lock.unlock();
            if (next) next();
        }
        ++screen.fits;
        if (const auto [began, varied] = job.sequence_began(); !began.empty()) {
            for (const auto& [path, value] : shown)
                if (const auto at = began.find(path); at == began.end())
                    unexplained(path, " follows a relation that is not on the project");
                else if (at->second != value)
                    unexplained(path, std::string(" ").append(exact(value)).append(" -> ").append(exact(at->second)));
            for (const auto& path : inputs->free)
                if (!varied.contains(path)) unexplained(path, " is ticked and not fitted");
            for (const auto& path : varied)
                if (!inputs->free.contains(path)) unexplained(path, " is fitted and not ticked");
        } else ++screen.unseen;
        (void)job.show_sequence_stage(nullptr);
        from_scales = scales_shown = inputs->kind == "scales";
        before = inputs->name;
        if (from_scales) {
            scales.clear();
            source = screen.fits;
            clicked = shown;
            for (const auto& [path, value] : independent_values(live))
                if (inputs->free.contains(path) && scale(path)) scales.emplace(path, value);
        }
        result = independent_values(live);
        note(result);
    }
    if (const auto* report = job.sequence_report()) screen.report = *report;
    if (job.sequence_finished()) {
        const bool rejected = job.sequence_trial() == edi::FitTrial::Rejected;
        const auto back = fault.kind == StagedFitFault::NoLastUndo ? std::nullopt : job.sequence_back();
        if (back) {
            edit(edi::Edit::restore_relations(live, *back));
            ++screen.undos;
            if (scales_shown && independent_values(live) != clicked) screen.unexplained.push_back("the last undo: not where the fit of the scales was clicked");
        } else if (rejected) screen.unexplained.push_back("the last undo: missing");
        if (const auto values = job.sequence_values(); !values.empty()) write(values);
        if (const auto* accepted = job.sequence_accepted()) {
            auto kept = *accepted;
            const auto now = independent_values(live);
            for (const auto& [path, value] : independent_values(kept))
                if (const auto at = now.find(path); at != now.end() && at->second != value)
                    screen.unexplained.push_back("the end: " + path + " " + exact(at->second) + " -> " + exact(value));
        }
    }
    (void)job.abandon_sequence();
    return screen;
}

}  // namespace edi_test

#endif  // EDI_STAGED_FIT_SCREEN_HPP
