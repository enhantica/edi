// SPDX-License-Identifier: BSD-3-Clause
// Starts Auto fit so that its groups run.
#pragma once

#include <algorithm>
#include <utility>

#include "edi/fit_sequence.hpp"
#include "edi/parameter_walk.hpp"

// Auto fit begins with one fit of everything the project marks free or the options name, and may
// run no group after it (ADR-0171). For a test of the groups nothing is marked or named, and
// everything else is held instead: the groups then free the same parameters.
inline edi::FitSequenceOptions byStages(edi::Project& project,
                                        edi::FitSequenceOptions options = {}) {
    const auto named = std::exchange(options.subset, {});
    for (const auto& entry : edi::parameter_entries(project)) {
        if (!entry.parameter) continue;
        const bool fitted = named.empty() ? entry.parameter->free.get()
                                          : std::ranges::find(named, entry.path) != named.end();
        if (!fitted) options.fixed.push_back(entry.path);
        entry.parameter->free = false;
    }
    return options;
}
