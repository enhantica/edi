// SPDX-License-Identifier: BSD-3-Clause
#pragma once

// A table row is checked when it is complete and left, not while it is typed (edi ADR-0024). Here are the checks a whole
// row needs before it is applied, what Add writes for a new constraint, and what a constraint does to the parameters:
// the app asks with these words first, so no value and no free mark changes unseen.

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "edi/model.hpp"

namespace edi {

/// Whether Add has an alias to write: one of a shown phase that no constraint sets yet. `reason` says why not.
bool constraint_possible(const Project& project, std::string* reason = nullptr);
/// The expression Add starts with: a link of the first two aliases of one kind, such as two B values or two lengths of a
/// cell, else of any two, the second one first and the first one last; never one that is refused, such as a circle. With one alias, or no link that holds, an alias equal to its own value in six digits.
/// Empty when nothing holds.
std::string suggested_constraint(const Project& project);

/// A constrained parameter that a change of the constraints gives another value or takes the free mark from.
struct ConstraintEffect {
    std::string unique_name;
    double before = 0.0, after = 0.0;
    bool ends_free = false;
    bool changes_value = false;  ///< by more than the rounding of a written value
};
/// What `change`, made to a copy of the project, does. It throws the refusal the change itself would meet.
std::vector<ConstraintEffect> constraint_effects(const Project& project, const std::function<void(Project&)>& change);

/// The question before it is applied, with the caller's names and numbers; empty when nothing changes.
std::string constraint_question(const Project& project, const std::string& expression, const std::vector<ConstraintEffect>& effects,
                                const std::function<std::string(const Parameter&)>& short_name = {},
                                const std::function<std::string(const Parameter&, double)>& number = {});

/// Why a region from `start` to `end` cannot be applied, as row `row` or as a new one; empty when it can.
std::string excluded_region_problem(const ExperimentBase& experiment, std::optional<std::size_t> row, double start, double end);

}  // namespace edi
