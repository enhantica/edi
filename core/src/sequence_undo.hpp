// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_SEQUENCE_UNDO_HPP
#define EDI_SEQUENCE_UNDO_HPP

// The Undo of a sequence's trial: the one the desktop clicks, and the one the sequence reckons with when it decides
// whether a last Fit has anything new to show.

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>

#include "edi/edit.hpp"
#include "edi/parameter_walk.hpp"

namespace edi {

inline std::map<std::string, Parameter*> parameters_by_path(Project& project) {
    std::map<std::string, Parameter*> out;
    for (const auto& entry : parameter_entries(project))
        if (entry.parameter) out.emplace(entry.path, entry.parameter);
    return out;
}

// Which of a parameter's fields are still as the sequence last wrote them. Nobody types a dependent value: an edit
// elsewhere only had it calculated again.
struct SequenceFields {
    bool value = false, uncertainty = false;
};

// Adds to `rules` the constraints of `project` that `start` did not have on: the sequence's own.
inline void note_sequence_rules(std::set<std::string>& rules, const Project& start, const Project& project) {
    for (const auto& rule : project.constraints)
        if (std::none_of(start.constraints.begin(), start.constraints.end(), [&](const auto& row) {
                // One of the project's own that was off is the sequence's while it is on.
                return row->id.value() == rule->id.value() && (row->enabled.get() || !rule->enabled.get());
            }))
            rules.emplace(rule->id.value());
}

// The step that takes the sequence's own fields of the live project back to `target`'s; with no number to take back, the
// constraints it released (or tied) and `target` did not. None when the project is there already.
// `owned` says which fields of an entry are still the sequence's. With `always`, a trial that was not kept is undone by
// a click even when it ended where it began.
template <typename Owned>
std::optional<RelationsUndo> sequence_undo(Project& live, Project& target, const std::set<std::string>& rules,
                                           bool always, const Owned& owned) {
    const auto wanted = parameters_by_path(target);
    struct Back {
        const Parameter* to;
        SequenceFields fields;
    };
    std::map<const Parameter*, Back> back;
    bool moved = false;
    for (const auto& entry : parameter_entries(live)) {
        const auto to = wanted.find(entry.path);
        if (!entry.parameter || to == wanted.end()) continue;
        auto fields = owned(entry);
        fields.value = fields.value && entry.parameter->value.get() != to->second->value.get();
        fields.uncertainty = fields.uncertainty && (!same_su(entry.parameter->uncertainty.get(), to->second->uncertainty.get()) ||
                                                    entry.parameter->fitted.get() != to->second->fitted.get());
        if (!fields.value && !fields.uncertainty) continue;
        back.emplace(entry.parameter, Back{to->second, fields});
        moved = moved || entry.parameter->dependence == Dependence::Independent;
    }
    auto undo = capture_relations(live);
    if (!moved) {
        // Only a dependent differs, or nothing: what separates the two is a relation.
        bool changed = false;
        for (auto& row : undo.constraints) {
            const auto kept = std::find_if(target.constraints.begin(), target.constraints.end(),
                                           [&](const auto& item) { return item->id.value() == row.id.value(); });
            if (kept == target.constraints.end() || !rules.contains(std::string(row.id.value())) ||
                (*kept)->enabled.get() == row.enabled.get())
                continue;
            row.enabled = (*kept)->enabled.get();
            changed = true;
        }
        if (!changed && !always) return std::nullopt;
    }
    std::map<std::string, Back> named;
    for (const NamedSlot& slot : named_slots(live))
        if (const auto found = back.find(slot.parameter); found != back.end()) named.emplace(slot.unique_name, found->second);
    std::erase_if(undo.parameters, [&](const auto& state) { return !named.contains(state.unique_name); });
    for (auto& state : undo.parameters) {
        const Back& to = named.at(state.unique_name);
        if (to.fields.value) state.value = to.to->value.get();
        if (!to.fields.uncertainty) continue;
        state.uncertainty = to.to->uncertainty.get();
        state.fitted = to.to->fitted.get();
    }
    return undo;
}

}  // namespace edi

#endif  // EDI_SEQUENCE_UNDO_HPP
