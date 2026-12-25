// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "assistant_json.hpp"
#include "edi/edit.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/selectors.hpp"
#include "edi/sharing.hpp"
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <limits>

namespace edi::assistant::detail {
struct NativeAliasInput { std::string id, path; };
struct NativeConstraintInput { std::string id, expression; bool enabled = false; };

// The existing manual alias/constraint editor and Undo consume the same declared
// rows. Append a whole validated declaration, never replace an existing rule or
// parse its affine expression in the app. Actual crysta completion owns semantics.
// A refusal names the field to change, crysta's reason when it gave one, and the form edi accepts, so the
// assistant can read the parameters and send a corrected batch instead of ending the turn.
[[noreturn]] inline void refuse_relation(const std::string& field, const std::string& problem, const std::string& accepted) {
    refuse("invalid_argument", field + ": " + problem + ". " + accepted +
        " Call list_parameters, then send add_relations again with this field corrected.");
}
inline std::string relation_field(const char* list, std::size_t index, const char* key) {
    return std::string(list) + "[" + std::to_string(index) + "]." + key;
}
inline std::string clipped(const std::string& text, std::size_t limit = 80) {
    return text.size() > limit ? text.substr(0, limit) + "..." : text;
}

inline void check_relation_texts(const std::vector<NativeAliasInput>& aliases,
                                 const std::vector<NativeConstraintInput>& constraints) {
    if (aliases.empty() && constraints.empty())
        refuse("invalid_argument", "Supply at least one alias or constraint");
    std::uint64_t bytes = sizeof("{\"aliases\":[],\"constraints\":[]}") - 1;
    const auto charge = [&](std::uint64_t n) {
        if (n > std::numeric_limits<std::uint64_t>::max() - bytes) throw std::overflow_error("Native relation byte count overflow");
        bytes += n;
    };
    const auto text = [&](const std::string& value, std::optional<std::uint64_t> limit, const std::string& field) {
        if (value.empty() || (limit && value.size() > *limit) || value.find('\0') != std::string::npos || !utf8(value))
            refuse_relation(field, "empty, not text or too long", "Give nonempty text.");
        charge(json::encoded_string_size(value));
    };
    for (std::size_t i = 0; i < aliases.size(); ++i) {
        if (i) charge(sizeof(",") - 1);
        charge(sizeof("{\"id\":,\"path\":}") - 1);
        text(aliases[i].id, Limits::id_bytes, relation_field("aliases", i, "id"));
        text(aliases[i].path, Limits::id_bytes, relation_field("aliases", i, "path"));
    }
    for (std::size_t i = 0; i < constraints.size(); ++i) {
        if (i) charge(sizeof(",") - 1);
        charge(sizeof("{\"id\":,\"expression\":,\"enabled\":}") - 1);
        charge(constraints[i].enabled ? sizeof("true") - 1 : sizeof("false") - 1);
        text(constraints[i].id, Limits::id_bytes, relation_field("constraints", i, "id"));
        text(constraints[i].expression, std::nullopt, relation_field("constraints", i, "expression"));
    }
}

inline std::map<std::string, const Parameter*> shown_parameter_paths(Project& project,
                                                                     const std::map<const Parameter*, std::string>& names) {
    std::map<std::string, const Parameter*> paths;
    // Only parameters the user's views show (edi::ActiveView): no alias to a disabled phase.
    const ActiveView shown(project);
    for (const auto& entry : parameter_entries(project))
        if (names.count(entry.parameter) && shown.shown(entry.parameter)) paths.emplace(entry.path, entry.parameter);
    return paths;
}

inline void append_aliases(const std::vector<NativeAliasInput>& aliases, const std::map<const Parameter*, std::string>& names,
                           const std::map<std::string, const Parameter*>& paths, std::set<std::string>& alias_ids,
                           RelationsUndo& declaration) {
    for (std::size_t i = 0; i < aliases.size(); ++i) {
        const auto& row = aliases[i];
        const auto found = paths.find(row.path);
        if (found == paths.end())
            refuse_relation(relation_field("aliases", i, "path"), "'" + clipped(row.path) + "' is not a shown parameter of this project",
                "Use a path exactly as list_parameters gives it, such as structure.atom_sites[Co1].adp_iso.");
        if (!alias_ids.insert(row.id).second)
            refuse_relation(relation_field("aliases", i, "id"), "'" + clipped(row.id) + "' is already an alias id", "Choose a new id.");
        ParameterAlias alias; alias.id = row.id; alias.parameter_unique_name = names.at(found->second);
        declaration.aliases.push_back(std::move(alias));
    }
}

inline void append_constraints(const std::vector<NativeConstraintInput>& constraints, std::set<std::string>& constraint_ids,
                               RelationsUndo& declaration) {
    for (std::size_t i = 0; i < constraints.size(); ++i) {
        const auto& row = constraints[i];
        if (!constraint_ids.insert(row.id).second)
            refuse_relation(relation_field("constraints", i, "id"), "'" + clipped(row.id) + "' is already a constraint id", "Choose a new id.");
        ParameterConstraint constraint; constraint.id = row.id; constraint.expression = row.expression; constraint.enabled = row.enabled;
        declaration.constraints.push_back(std::move(constraint));
    }
}

// The whole batch is validated at once. A refusal from crysta keeps its reason; it names a row only when
// crysta's diagnostic is about that row's constraint or alias, else the batch.
inline std::pair<std::string, std::string> refused_row(const std::string& reason, const std::vector<NativeAliasInput>& aliases,
                                                       const std::vector<NativeConstraintInput>& constraints) {
    // crysta writes a diagnostic as "<kind> '<id>': <problem>"; the first such subject is the row it is about.
    static const std::regex pattern("(constraint|alias) '([^']*)':");
    std::smatch found;
    const bool named = std::regex_search(reason, found, pattern);
    const auto subject = [&](const std::string& kind) -> std::optional<std::string> {
        if (named && found[1].str() == kind) return found[2].str();
        return std::nullopt;
    };
    if (const auto id = subject("constraint"))
        for (std::size_t i = 0; i < constraints.size(); ++i)
            if (constraints[i].id == *id)
                return {relation_field("constraints", i, "expression"), "Write one dependent alias = an expression of other aliases, as in co2_biso = co1_biso."};
    if (const auto id = subject("alias"))
        for (std::size_t i = 0; i < aliases.size(); ++i)
            if (aliases[i].id == *id)
                return {relation_field("aliases", i, "id"), "Use a short id of letters, digits and _, such as co1_biso."};
    return {constraints.empty() ? "aliases" : "constraints",
            "Check each row against list_parameters and the project's relations; a parameter a constraint already sets takes no second one."};
}

inline void validate_declaration(const Project& project, const std::vector<NativeAliasInput>& aliases,
                                 const std::vector<NativeConstraintInput>& constraints, RelationsUndo& declaration) {
    Project validated = project;
    try {
        Edit::restore_relations(validated, declaration)();
        // Every new constraint names only aliases that exist and are shown, in the declaration as it will be.
        const ActiveView prospective(validated);
        for (std::size_t i = 0; i < constraints.size(); ++i)
            if (!prospective.admits(constraints[i].expression))
                refuse_relation(relation_field("constraints", i, "expression"), "names an alias of a disabled phase",
                    "Name only aliases of shown parameters.");
        complete_relations(validated); // Existing SDK grammar/cycles/ranges/symmetry/physical validation, not another solver.
        // ADR-0116: a Shared row whose parameter a new constraint now sets is dropped, as the ordinary editor does.
        (void)settle_parametric_shared(validated);
        declaration.shared.clear();
        for (const auto& row : validated.sequential_fit.shared) declaration.shared.push_back(row->parameter_unique_name.value());
    } catch (const Refusal&) {
        throw;
    } catch (const std::exception& error) {
        const auto [field, accepted] = refused_row(error.what(), aliases, constraints);
        refuse_relation(field, "refused: " + clipped(error.what(), 160), accepted);
    }
}

inline Edit prepare_relation_append(Project& project, const std::vector<NativeAliasInput>& aliases,
                                     const std::vector<NativeConstraintInput>& constraints) {
    check_relation_texts(aliases, constraints);
    if (project.structures.empty())
        refuse("unsupported_model", "Native affine relations require a structure that the existing relation engine can validate");
    // Resolve exactly the same exposed paths used by set_parameters/set_free.
    std::map<const Parameter*, std::string> names;
    for (const auto& slot : named_slots(project)) names.emplace(slot.parameter, slot.unique_name);
    const auto paths = shown_parameter_paths(project, names);
    RelationsUndo declaration;
    std::set<std::string> alias_ids, constraint_ids;
    for (const auto& row : project.aliases) { alias_ids.insert(row->id.value()); declaration.aliases.push_back(*row); }
    for (const auto& row : project.constraints) { constraint_ids.insert(row->id.value()); declaration.constraints.push_back(*row); }
    // The declaration also restores a scan's Shared names and point starts: carry the current ones through,
    // so a relation append leaves them as they are.
    {
        const auto current = capture_relations(project);
        declaration.shared = current.shared;
        declaration.starts = current.starts;
    }
    append_aliases(aliases, names, paths, alias_ids, declaration);
    append_constraints(constraints, constraint_ids, declaration);
    validate_declaration(project, aliases, constraints, declaration);
    // Parameter-state list is intentionally empty. The actual editor's completion
    // derives dependents; the actual RelationsUndo capture records what changed.
    // Restoring makes no undo step of its own; this adds rows, so it names what it changes (ADR-0149).
    return Edit::restore_relations(project, std::move(declaration)).within(Footprint::relations());
}
} // namespace edi::assistant::detail
