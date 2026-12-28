// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_STAGED_FIT_SCREEN_HPP
#define EDI_STAGED_FIT_SCREEN_HPP

// Plays an Auto fit as the desktop shows it, on the project alone: the fit's result, Undo, the boxes and relations, the
// values set in their fields, Fit. What the solver really began from, as the ended fit records it, must be what the project
// showed at the click: a value or a Free box that differs changed with nothing shown. Only a term the fit holds may be set,
// and an Undo changes no term to a value no fit showed.

#include <algorithm>
#include <array>
#include <charconv>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <set>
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
    int unseen = 0;                        // the fits that ended without a result, whose start is not recorded
    edi::FitSequenceReport report;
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

// The values an ended fit's solver began from, and what it varied. A dataset fitted alone has no list of its own here, so the
// Free boxes of the fitted copy tell.
inline std::pair<std::map<std::string, double>, std::set<std::string>> solver_start(edi::Project fitted) {
    std::pair<std::map<std::string, double>, std::set<std::string>> start;
    for (const auto& entry : edi::parameter_entries(fitted)) {
        if (!entry.parameter || entry.parameter->dependence != edi::Dependence::Independent) continue;
        const bool varied = entry.parameter->free.get();
        const double value = entry.parameter->value.get();
        start.first.emplace(entry.path, varied ? entry.parameter->start_value.get().value_or(value) : value);
        if (varied) start.second.insert(entry.path);
    }
    return start;
}

inline StagedFitScreen play_staged_fit(edi::Project& live, const edi::FitSequenceOptions& options) {
    StagedFitScreen screen;
    std::mutex mutex;
    std::condition_variable arrived;
    std::deque<edi::work::Delivery> deliveries;
    edi::work::Worker worker([&](edi::work::Delivery delivery) {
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
        job.sequence_wrote(owned);
    };
    // Every value a parameter had on the project with something shown for it: a fit's result, or one that was set.
    std::map<std::string, std::set<double>> seen;
    const auto note = [&seen](const std::map<std::string, double>& values) {
        for (const auto& [path, value] : values) seen[path].insert(value);
    };
    note(independent_values(live));
    while (!job.sequence_finished()) {
        (void)job.show_sequence_background();
        if (const auto back = job.sequence_back()) {
            edit(edi::Edit::restore_relations(live, *back));
            ++screen.undos;
            for (const auto& [path, value] : independent_values(live))
                if (const auto at = seen.find(path); at != seen.end() && !at->second.contains(value))
                    screen.unexplained.push_back("undo " + std::to_string(screen.undos) + ": " + path + " -> " + exact(value));
        }
        const auto inputs = job.sequence_inputs();
        if (!inputs) break;
        auto rows = edi::capture_relations(live);
        const auto wanted = edi::capture_relations(*inputs->project);
        rows.aliases = wanted.aliases;
        rows.constraints = wanted.constraints;
        for (auto& state : rows.parameters)
            for (const auto& other : wanted.parameters)
                if (other.unique_name == state.unique_name) state.free = other.free;
        edit(edi::Edit::restore_relations(live, rows));
        const std::string fit = "fit " + std::to_string(screen.fits + 1) + ", " + inputs->name + " " + inputs->kind;
        if (const auto values = job.sequence_values(); !values.empty()) {
            for (const auto& [path, value] : values)
                if (inputs->free.contains(path)) screen.unexplained.push_back(fit + ": " + path + " is set and fitted");
            std::vector<std::pair<edi::Parameter*, double>> fields;
            for (const auto& entry : edi::parameter_entries(live))
                for (const auto& [path, value] : values)
                    if (entry.parameter && entry.path == path) fields.emplace_back(entry.parameter, value);
            edit(edi::Edit::values(std::move(fields), &live));
            screen.set.push_back(static_cast<int>(values.size()));
        }
        const auto shown = independent_values(live);
        note(shown);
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
        if (const auto fitted = job.sequence_fitted()) {
            const auto [began, varied] = solver_start(*fitted);
            for (const auto& [path, value] : shown)
                if (const auto at = began.find(path); at != began.end() && at->second != value)
                    screen.unexplained.push_back(fit + ": " + path + " " + exact(value) + " -> " + exact(at->second));
            for (const auto& path : inputs->free)
                if (!varied.contains(path)) screen.unexplained.push_back(fit + ": " + path + " is ticked and not fitted");
            for (const auto& path : varied)
                if (!inputs->free.contains(path)) screen.unexplained.push_back(fit + ": " + path + " is fitted and not ticked");
        } else ++screen.unseen;
        (void)job.show_sequence_stage(nullptr);
        note(independent_values(live));
    }
    if (const auto* report = job.sequence_report()) screen.report = *report;
    (void)job.abandon_sequence();
    return screen;
}

}  // namespace edi_test

#endif  // EDI_STAGED_FIT_SCREEN_HPP
