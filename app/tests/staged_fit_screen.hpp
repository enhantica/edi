// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_STAGED_FIT_SCREEN_HPP
#define EDI_STAGED_FIT_SCREEN_HPP

// Plays an Auto fit as the desktop shows it, on the project alone: the fit's result, Undo, the boxes and relations, the
// typed values, Fit. Before each Fit the project must hold every value that fit starts from, and only a term the fit
// holds may be typed: any other difference would be a value that changed with nothing shown.

#include <algorithm>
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
    std::vector<int> typed;               // how many values were typed before a fit, where some were
    std::vector<std::string> unexplained;  // "fit <n>, <group> <kind>: <path> <shown> -> <started from>"
    edi::FitSequenceReport report;
};

inline std::map<std::string, double> independent_values(edi::Project& project) {
    std::map<std::string, double> values;
    for (const auto& entry : edi::parameter_entries(project))
        if (entry.parameter && entry.parameter->dependence == edi::Dependence::Independent)
            values.emplace(entry.path, entry.parameter->value.get());
    return values;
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
    while (!job.sequence_finished()) {
        (void)job.show_sequence_background();
        if (const auto back = job.sequence_back()) {
            edit(edi::Edit::restore_relations(live, *back));
            ++screen.undos;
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
        const auto starts = independent_values(*inputs->project);
        const auto differ = [&](const std::set<std::string>* only) {
            for (const auto& [path, value] : independent_values(live))
                if (const auto at = starts.find(path); at != starts.end() && at->second != value && (!only || only->contains(path)))
                    screen.unexplained.push_back(fit + ": " + path + " " + std::to_string(value) + " -> " + std::to_string(at->second));
        };
        if (const auto values = job.sequence_values(); !values.empty()) {
            // A fitted term is never typed.
            std::set<std::string> fitted(inputs->free.begin(), inputs->free.end());
            differ(&fitted);
            std::vector<std::pair<edi::Parameter*, double>> fields;
            for (const auto& entry : edi::parameter_entries(live))
                for (const auto& [path, value] : values)
                    if (entry.parameter && entry.path == path) fields.emplace_back(entry.parameter, value);
            edit(edi::Edit::values(std::move(fields), &live));
            screen.typed.push_back(static_cast<int>(values.size()));
        }
        differ(nullptr);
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
        (void)job.show_sequence_stage(nullptr);
    }
    if (const auto* report = job.sequence_report()) screen.report = *report;
    (void)job.abandon_sequence();
    return screen;
}

}  // namespace edi_test

#endif  // EDI_STAGED_FIT_SCREEN_HPP
