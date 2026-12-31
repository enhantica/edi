// SPDX-License-Identifier: BSD-3-Clause
// ADR-0087: the "Same for all experiments" and "Phase ratios shared" switches. They write ordinary alias and
// constraint rows and read the switch's state back from those rows' exact text; crysta parses the expressions and
// decides what follows what (ADR-0024).
#include "edi/sharing.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#include "crysta/expression.hpp"
#include "edi/categories.hpp"
#include "edi/data_load.hpp"
#include "edi/io.hpp"
#include "edi/symmetry.hpp"
#include "moment_edit.hpp"

namespace edi {

namespace {

std::string block_of(const std::string& name) { return datablock_key(name, "experiment"); }

const BraggPdExperiment* experiment_named(const Project& project, const std::string& name) {
    for (const auto& experiment : project.experiments) {
        if (block_of(experiment->name) == block_of(name)) {
            return experiment.get();
        }
    }
    return nullptr;
}

// The alias id the switch gives a unique name: `same_<name>` with its dots as underscores.
std::string base_alias(const std::string& unique_name) {
    std::string id = "same_" + unique_name;
    std::replace(id.begin(), id.end(), '.', '_');
    return id;
}

// The alias naming `unique_name`, or empty.
std::string alias_naming(const Project& project, const std::string& unique_name) {
    for (const auto& alias : project.aliases) {
        if (alias->parameter_unique_name.value() == unique_name) {
            return alias->id.value();
        }
    }
    return {};
}

bool alias_taken(const Project& project, const std::string& id) {
    return std::any_of(project.aliases.begin(), project.aliases.end(),
                       [&id](const auto& alias) { return alias->id.value() == id; });
}

// The rows one switch added, so a refusal can take them back.
struct Added {
    std::vector<std::string> aliases;
    std::vector<std::string> constraints;
};

// An alias for `unique_name`: the one that already names it, else a new one with the switch's id.
std::string ensure_alias(Project& project, const std::string& unique_name, Added& added) {
    if (std::string held = alias_naming(project, unique_name); !held.empty()) {
        return held;
    }
    const std::string base = base_alias(unique_name);
    std::string id = base;
    for (int n = 2; alias_taken(project, id); ++n) {
        id = base + "_" + std::to_string(n);
    }
    ParameterAlias alias;
    alias.id = id;
    alias.parameter_unique_name = unique_name;
    project.aliases.push_back(alias);
    added.aliases.push_back(id);
    return id;
}

const ParameterConstraint* constraint_with(const Project& project, const std::string& expression) {
    for (const auto& constraint : project.constraints) {
        if (constraint->expression.value() == expression && constraint->enabled.get()) {
            return constraint.get();
        }
    }
    return nullptr;
}

void add_constraint(Project& project, const std::string& lhs, const std::string& expression, Added& added) {
    if (constraint_with(project, expression) != nullptr) {
        return;
    }
    std::string id = lhs;
    for (int n = 2; std::any_of(project.constraints.begin(), project.constraints.end(),
                                [&id](const auto& c) { return c->id.value() == id; });
         ++n) {
        id = lhs + "_" + std::to_string(n);
    }
    ParameterConstraint constraint;
    constraint.id = id;
    constraint.expression = expression;
    project.constraints.push_back(constraint);
    added.constraints.push_back(id);
}

// crysta checks the rows and marks every parameter; the dependents take their values. A refusal takes back
// exactly the rows this switch added and propagates.
void settle(Project& project, const Added& added) {
    try {
        refresh_relations(project);
    } catch (...) {
        for (const std::string& id : added.constraints) {
            for (std::size_t i = 0; i < project.constraints.size(); ++i) {
                if (project.constraints[i]->id.value() == id) {
                    project.constraints.erase_at(i);
                    break;
                }
            }
        }
        for (const std::string& id : added.aliases) {
            for (std::size_t i = 0; i < project.aliases.size(); ++i) {
                if (project.aliases[i]->id.value() == id) {
                    project.aliases.erase_at(i);
                    break;
                }
            }
        }
        refresh_relations(project);
        throw;
    }
    apply_relations(project);
}

void remove_constraint(Project& project, const std::string& expression) {
    for (std::size_t i = 0; i < project.constraints.size(); ++i) {
        if (project.constraints[i]->expression.value() == expression) {
            project.constraints.erase_at(i);
            return;
        }
    }
}

// A switch's alias no constraint uses any more goes with it.
void remove_unused_alias(Project& project, const std::string& id) {
    if (id.rfind("same_", 0) != 0) {
        return;  // an alias the user made stays
    }
    for (const auto& constraint : project.constraints) {
        const std::string& text = constraint->expression.value();
        if (text.find(id) != std::string::npos) {
            return;
        }
    }
    for (std::size_t i = 0; i < project.aliases.size(); ++i) {
        if (project.aliases[i]->id.value() == id) {
            project.aliases.erase_at(i);
            return;
        }
    }
}

// Turns a switch off: `remove` takes its rows out. Tried on a copy first, as the relations that stay can be refused,
// and then no row may be gone.
template <typename Remove>
void remove_switch(Project& project, const Remove& remove) {
    Project trial = project;
    remove(trial);
    refresh_relations(trial);
    remove(project);
    refresh_relations(project);
}

bool has_parameter(const Project& project, const std::string& unique_name) {
    for (const NamedParameter& parameter : named_parameters(project)) {
        if (parameter.unique_name == unique_name) {
            return true;
        }
    }
    return !alias_naming(project, unique_name).empty();
}

// The structures every member links, in the leader's order, enabled ones only.
std::vector<std::string> linked_ids(const BraggPdExperiment& experiment) {
    std::vector<std::string> ids;
    for (const auto& link : experiment.linked_structures) {
        if (link->enabled.get()) {
            ids.push_back(link->structure_id.value());
        }
    }
    return ids;
}

std::string scale_name(const std::string& experiment, const std::string& structure) {
    return block_of(experiment) + ".linked_structure." + structure + ".scale";
}

// The leader's reference structure: its first enabled link with a scale other than zero.
std::optional<std::string> reference_structure(const BraggPdExperiment& leader) {
    for (const auto& link : leader.linked_structures) {
        if (link->enabled.get() && link->scale.value != 0.0) {
            return link->structure_id.value();
        }
    }
    return std::nullopt;
}

// The expression the phase-ratio switch writes for member `e`, structure `p`, leader `a`, reference `r`.
std::string ratio_expression(const std::string& lhs, const std::string& er, const std::string& ap,
                             const std::string& ar) {
    return lhs + " = " + er + " * " + ap + " / " + ar;
}

// The constraint that makes `member` the same as `leader`.
std::string same_as(const std::string& member, const std::string& leader) {
    std::string equation = member;
    equation.append(" = ").append(leader);
    return equation;
}

}  // namespace

std::vector<std::string> sharing_scope(const Project& project, const std::string& experiment) {
    if (experiment_named(project, experiment) == nullptr) {
        throw std::invalid_argument("no experiment '" + experiment + "' in the project");
    }
    for (const auto& member : project.experiment_set_members) {
        if (block_of(member->experiment_id.value()) != block_of(experiment)) {
            continue;
        }
        std::string leader;
        for (const auto& set : project.experiment_sets) {
            if (set->id.value() == member->set_id.value()) {
                leader = set->template_experiment_id.value();
            }
        }
        std::vector<std::string> scope{leader};
        for (const auto& other : project.experiment_set_members) {
            if (other->set_id.value() == member->set_id.value() &&
                block_of(other->experiment_id.value()) != block_of(leader)) {
                scope.push_back(other->experiment_id.value());
            }
        }
        return scope;
    }
    std::vector<std::string> scope;
    for (const auto& held : project.experiments) {
        scope.push_back(held->name);
    }
    return scope;
}

bool shared_across_experiments(const Project& project, const std::string& experiment, const std::string& path) {
    const std::vector<std::string> scope = sharing_scope(project, experiment);
    if (scope.size() < 2) {
        return false;
    }
    const std::string leader = alias_naming(project, block_of(scope.front()) + "." + path);
    if (leader.empty()) {
        return false;
    }
    for (std::size_t i = 1; i < scope.size(); ++i) {
        const std::string member = alias_naming(project, block_of(scope[i]) + "." + path);
        if (member.empty() || constraint_with(project, same_as(member, leader)) == nullptr) {
            return false;
        }
    }
    return true;
}

void share_across_experiments(Project& project, const std::string& experiment, const std::string& path) {
    const std::vector<std::string> scope = sharing_scope(project, experiment);
    for (const std::string& member : scope) {
        if (!has_parameter(project, block_of(member) + "." + path)) {
            std::string message = "experiment '" + member;
            message.append("' has no parameter '").append(path).append("', so it cannot be the same for all experiments");
            throw std::invalid_argument(message);
        }
    }
    Added added;
    const std::string leader = ensure_alias(project, block_of(scope.front()) + "." + path, added);
    for (std::size_t i = 1; i < scope.size(); ++i) {
        const std::string member = ensure_alias(project, block_of(scope[i]) + "." + path, added);
        add_constraint(project, member, same_as(member, leader), added);
    }
    settle(project, added);
}

void unshare_across_experiments(Project& project, const std::string& experiment, const std::string& path) {
    const std::vector<std::string> scope = sharing_scope(project, experiment);
    const std::string leader = alias_naming(project, block_of(scope.front()) + "." + path);
    if (leader.empty()) {
        return;
    }
    remove_switch(project, [&](Project& target) {
        for (std::size_t i = 1; i < scope.size(); ++i) {
            const std::string member = alias_naming(target, block_of(scope[i]) + "." + path);
            if (!member.empty()) {
                remove_constraint(target, same_as(member, leader));
                remove_unused_alias(target, member);
            }
        }
        remove_unused_alias(target, leader);
    });
}

bool phase_ratios_shared(const Project& project, const std::string& experiment) {
    const std::vector<std::string> scope = sharing_scope(project, experiment);
    const BraggPdExperiment* leader = experiment_named(project, scope.front());
    if (scope.size() < 2 || leader == nullptr) {
        return false;
    }
    const std::vector<std::string> phases = linked_ids(*leader);
    if (phases.size() < 2) {
        return false;
    }
    // The reference is the structure whose leader scale every ratio divides by.
    for (const std::string& reference : phases) {
        const std::string ar = alias_naming(project, scale_name(scope.front(), reference));
        bool all = !ar.empty();
        for (std::size_t i = 1; i < scope.size() && all; ++i) {
            const std::string er = alias_naming(project, scale_name(scope[i], reference));
            for (const std::string& phase : phases) {
                if (phase == reference) {
                    continue;
                }
                const std::string ep = alias_naming(project, scale_name(scope[i], phase));
                const std::string ap = alias_naming(project, scale_name(scope.front(), phase));
                all = all && !er.empty() && !ep.empty() && !ap.empty() &&
                      constraint_with(project, ratio_expression(ep, er, ap, ar)) != nullptr;
            }
        }
        if (all) {
            return true;
        }
    }
    return false;
}

void share_phase_ratios(Project& project, const std::string& experiment, bool on) {
    const std::vector<std::string> scope = sharing_scope(project, experiment);
    const BraggPdExperiment* leader = experiment_named(project, scope.front());
    const std::vector<std::string> phases = linked_ids(*leader);
    if (!on) {
        remove_switch(project, [&](Project& target) {
            // Every ratio constraint the switch wrote in the scope, whatever reference it was turned on with.
            for (const std::string& reference : phases) {
                const std::string ar = alias_naming(target, scale_name(scope.front(), reference));
                for (std::size_t i = 1; i < scope.size() && !ar.empty(); ++i) {
                    const std::string er = alias_naming(target, scale_name(scope[i], reference));
                    for (const std::string& phase : phases) {
                        const std::string ep = alias_naming(target, scale_name(scope[i], phase));
                        const std::string ap = alias_naming(target, scale_name(scope.front(), phase));
                        if (phase != reference && !er.empty() && !ep.empty() && !ap.empty()) {
                            remove_constraint(target, ratio_expression(ep, er, ap, ar));
                        }
                    }
                }
            }
            for (const std::string& member : scope) {
                for (const std::string& phase : phases) {
                    const std::string id = alias_naming(target, scale_name(member, phase));
                    if (!id.empty()) {
                        remove_unused_alias(target, id);
                    }
                }
            }
        });
        return;
    }
    if (phases.size() < 2) {
        throw std::invalid_argument("experiment '" + scope.front() +
                                    "' links one structure, so there are no phase ratios to share");
    }
    for (std::size_t i = 1; i < scope.size(); ++i) {
        const BraggPdExperiment* member = experiment_named(project, scope[i]);
        if (member == nullptr || linked_ids(*member) != phases) {
            throw std::invalid_argument("the experiments link different structures, so their phase ratios "
                                        "cannot be shared");
        }
    }
    const std::optional<std::string> reference = reference_structure(*leader);
    if (!reference) {
        throw std::invalid_argument("Give a phase of the template a starting scale first");
    }
    Added added;
    const std::string ar = ensure_alias(project, scale_name(scope.front(), *reference), added);
    for (std::size_t i = 1; i < scope.size(); ++i) {
        const std::string er = ensure_alias(project, scale_name(scope[i], *reference), added);
        for (const std::string& phase : phases) {
            if (phase == *reference) {
                continue;
            }
            const std::string ep = ensure_alias(project, scale_name(scope[i], phase), added);
            const std::string ap = ensure_alias(project, scale_name(scope.front(), phase), added);
            add_constraint(project, ep, ratio_expression(ep, er, ap, ar), added);
        }
    }
    settle(project, added);
}

void detail::rename_alias_in_constraints(Project& project, const std::string& from, const std::string& to) {
    // A name no expression can hold stays out of them: the check of the relations then says what is wrong.
    std::vector<std::string> names;
    crysta::rewrite_identifiers(to, crysta::IdentifierForm::Plain, [&names](const std::string& name) {
        names.push_back(name);
        return name;
    });
    if (names != std::vector{to} || crysta::is_reserved_expression_name(to)) return;
    std::vector<std::string> expressions;
    for (const auto& constraint : project.constraints) {
        expressions.push_back(crysta::rewrite_identifiers(
            constraint->expression.value(), crysta::IdentifierForm::Plain,
            [&](const std::string& name) { return name == from ? to : name; }));
    }
    for (std::size_t at = 0; at < expressions.size(); ++at) {
        ParameterConstraint& constraint = *project.constraints[at];
        if (expressions[at] != constraint.expression.value()) constraint.expression = expressions[at];
    }
}

namespace {

std::optional<std::string> unique_name_of(const Project& project, const Parameter& parameter) {
    for (const NamedParameter& named : named_parameters(project)) {
        if (named.parameter == &parameter) {
            return named.unique_name;
        }
    }
    return std::nullopt;
}

}  // namespace

namespace {

std::optional<std::size_t> shared_row(const Project& project, const std::string& name) {
    for (std::size_t i = 0; i < project.sequential_fit.shared.size(); ++i) {
        if (project.sequential_fit.shared[i]->parameter_unique_name.value() == name) {
            return i;
        }
    }
    return std::nullopt;
}

// The experiment that owns a parameter, by the slot walk, and the rest of its unique name after the experiment's
// datablock.
struct ExperimentPart {
    const ExperimentBase* experiment = nullptr;
    std::string path;
};

// None for a parameter outside every experiment (a structure's). `slot` is a NamedParameter or a NamedSlot.
template <typename Slot>
std::optional<ExperimentPart> experiment_part(const Slot& slot) {
    if (slot.experiment == nullptr) return std::nullopt;
    const std::string block = KeyTraits<BraggPdExperiment>::canonical(slot.experiment->name.value());
    return ExperimentPart{slot.experiment, slot.unique_name.substr(block.size() + 1)};
}

// The same of the parameter `named` lists under `name`; none when it lists no such name.
std::optional<ExperimentPart> experiment_part(const std::vector<NamedParameter>& named, const std::string& name) {
    const auto found = std::find_if(named.begin(), named.end(),
                                    [&](const NamedParameter& each) { return each.unique_name == name; });
    return found == named.end() ? std::nullopt : experiment_part(*found);
}

// ADR-0116: the shared names take effect in the parametric fit of a scan and in a joint fit; in every other mode they
// are kept and do nothing.
bool active(const Project& project) {
    return project.fitting_mode == "joint";
}

// ADR-0129: a phase's isotropic TOF term (`<experiment>.microstructure.<phase>.<term>`) is shared across
// the phases of its experiment, in every fit. Each member, with whether a relation sets it and whether its link takes
// part.
struct PhaseMember {
    std::string name;
    const Parameter* parameter = nullptr;
    bool dependent = false;
    bool participates = false;
};
// The phases that use the term `name` is one of; all of them while none does.
std::optional<std::vector<PhaseMember>> phase_group(const Project& project, const std::string& name) {
    if (name.find("." + std::string(edi::microstructure::kCategory) + ".") == std::string::npos) return std::nullopt;
    std::vector<NamedParameter> all = named_parameters(project);
    const std::size_t independents = all.size();
    for (NamedParameter& dependent : named_dependents(project)) all.push_back(std::move(dependent));
    for (const auto& experiment : project.experiments) {
        for (Parameter SampleBroadening::*term : kIsotropicTerms) {
            std::vector<PhaseMember> members;
            std::vector<PhaseMember> used;
            bool holds = false;
            for (const auto& row : experiment->sample_broadening) {
                const Parameter* parameter = &((*row).*term);
                for (std::size_t i = 0; i < all.size(); ++i) {
                    if (all[i].parameter != parameter) continue;
                    const std::string key = datablock_key(row->structure_id.value(), "structure");
                    const bool participates = std::any_of(
                        experiment->linked_structures.begin(), experiment->linked_structures.end(),
                        [&key](const auto& link) {
                            return link->enabled.get() && datablock_key(link->structure_id.value(), "structure") == key;
                        });
                    members.push_back({all[i].unique_name, parameter, i >= independents, participates});
                    if (uses_isotropic_term(*row, term)) used.push_back(members.back());
                    holds = holds || all[i].unique_name == name;
                }
            }
            if (holds) return used.empty() ? members : used;
        }
    }
    return std::nullopt;
}

// The member that leads a group listed under `listed` in a fit: the listed one, or the first that takes part while the
// listed one's phase is off. Null when none takes part.
const PhaseMember* leading_member(const std::vector<PhaseMember>& members, const std::string& listed) {
    const auto takes_part = [](const PhaseMember& member) { return !member.dependent && member.participates; };
    const auto own = std::ranges::find(members, listed, &PhaseMember::name);
    if (own != members.end() && takes_part(*own)) return &*own;
    const auto first = std::ranges::find_if(members, takes_part);
    return first == members.end() ? nullptr : &*first;
}

// How many phases the experiment links.
std::size_t linked_phases(const ExperimentBase& experiment) {
    std::set<std::string> keys;
    for (const auto& link : experiment.linked_structures) keys.insert(datablock_key(link->structure_id.value(), "structure"));
    return keys.size();
}

// Whether the one member left of a phase group waits for another phase: one the experiment links takes the group's value
// when its model uses the term again.
bool waits_for_a_phase(const Project& project, const std::vector<PhaseMember>& members) {
    if (members.size() != 1 || members.front().dependent) return false;
    return std::ranges::any_of(project.experiments, [&](const auto& experiment) {
        return linked_phases(*experiment) > 1 && std::ranges::any_of(experiment->sample_broadening, [&](const auto& row) {
                   return std::ranges::any_of(kIsotropicTerms, [&](const auto term) {
                       return &((*row).*term) == members.front().parameter && uses_isotropic_term(*row, term);
                   });
               });
    });
}

// Whether a listed group takes effect: a phase group always, any other in a joint fit.
bool takes_effect(const Project& project, const std::string& key) {
    return active(project) || phase_group(project, key).has_value();
}

// ADR-0116: in a scan a name is its own group (the points repeat it); in a joint fit the group is the same path in every
// experiment, kept under the first experiment in project order holding it as an independent parameter.
std::string group_key(const Project& project, const std::vector<NamedParameter>& named, const std::string& name) {
    // A phase group is kept under its listed member, else its first phase's copy.
    if (const auto members = phase_group(project, name)) {
        for (const PhaseMember& member : *members) {
            if (!member.dependent && shared_row(project, member.name)) return member.name;
        }
        for (const PhaseMember& member : *members) {
            if (!member.dependent) return member.name;
        }
        return name;
    }
    if (project.sequential_fit.declared()) {
        return name;
    }
    const auto part = experiment_part(named, name);
    if (!part) {
        return name;
    }
    // A group is the parameter Shared was ticked on: it keeps the name it is listed under
    // while that copy exists, in every mode.
    for (const auto& row : project.sequential_fit.shared) {
        const std::string& listed = row->parameter_unique_name.value();
        const auto other = experiment_part(named, listed);
        if (other && other->path == part->path) return listed;
    }
    for (const NamedParameter& each : named) {  // in project order
        const auto other = experiment_part(each);
        if (other && other->path == part->path) return each.unique_name;
    }
    return name;
}

using Writes = std::vector<std::pair<Parameter*, double>>;

// The refusal of `writes` as assign_value makes them: each value's range and entry rule (a wavelength above 0), then
// what every experiment they reach needs of its calibration items together (value_write_refusal). Empty when all are
// accepted, so a writer that checks here first never stops part way.
std::string assignment_refusal(const Project& project, const Writes& writes) {
    ValueWrites checked;
    for (const auto& [parameter, value] : writes) {
        try {
            check_enterable(parameter->spec, value);
            check_admissible(parameter->spec, value, parameter->spec != nullptr ? parameter->spec->name : "value");
        } catch (const std::exception& refusal) {
            return refusal.what();
        }
        checked.emplace_back(parameter, value);
    }
    return value_write_refusal(&project, checked);
}

// Sharing writes `source`'s value to every other member.
void add_peer_writes(Writes& writes, const std::vector<Parameter*>& members, const Parameter& source) {
    for (Parameter* member : members)
        if (member != &source) writes.emplace_back(member, source.value.get());
}

std::vector<Parameter*> group_members(Project& project, const std::string& key) {
    std::vector<Parameter*> members;
    if (const auto group = phase_group(project, key)) {
        for (const PhaseMember& member : *group) {
            // The project is the caller's to change: a member is one of its parameters.
            if (!member.dependent) members.push_back(const_cast<Parameter*>(member.parameter));
        }
        return members;
    }
    const auto part =
        project.sequential_fit.declared() ? std::nullopt : experiment_part(named_parameters(project), key);
    for (const NamedSlot& slot : named_slots(project)) {
        if (slot.parameter->dependence != Dependence::Independent) {
            continue;
        }
        const auto own = part ? experiment_part(slot) : std::nullopt;
        if (part ? own.has_value() && own->path == part->path : slot.unique_name == key) {
            members.push_back(slot.parameter);
        }
    }
    return members;
}

}  // namespace

namespace {

// One Shared declaration as the settle step judges it: whether the project still names the parameter, the group it is
// kept under, and, in a joint fit, why the group cannot be shared (empty when it can).
struct SharedAdmission {
    bool held = false;
    std::string key;
    std::string refusal;
};

SharedAdmission admit_shared(const Project& project, const std::vector<NamedParameter>& named, const std::string& name) {
    SharedAdmission out;
    out.held = std::any_of(named.begin(), named.end(), [&](const NamedParameter& each) { return each.unique_name == name; });
    if (!out.held) return out;
    out.key = group_key(project, named, name);
    // A joint group is admitted whole or not at all: a copy missing from an experiment,
    // or one a user constraint or symmetry sets, drops it, and no copy is changed.
    const auto phases = phase_group(project, name);
    if (phases && waits_for_a_phase(project, *phases)) return out;
    if (!project.sequential_fit.declared() || phases) {
        const Parameter* listed = nullptr;
        for (const NamedParameter& each : named) {
            if (each.unique_name == out.key) listed = each.parameter;
        }
        out.refusal = listed != nullptr ? share_refusal(project, *listed) : "it is not in the project";
    }
    return out;
}

}  // namespace

std::vector<std::string> shared_group_problems(const Project& project) {
    std::vector<std::string> problems;
    const std::vector<NamedParameter> named = named_parameters(project);
    for (const auto& row : project.sequential_fit.shared) {
        const std::string& name = row->parameter_unique_name.value();
        const SharedAdmission admission = admit_shared(project, named, name);
        std::string reason = admission.held ? admission.refusal : "it is not in the project or is set by a relation";
        if (!reason.empty()) problems.push_back(std::string("Shared '").append(name).append("': ").append(reason));
    }
    return problems;
}

namespace {

// A parameter as the walk names it, a dependent's included.
std::optional<NamedParameter> named_entry(const Project& project, const Parameter& parameter) {
    for (const std::vector<NamedParameter>& list : {named_parameters(project), named_dependents(project)}) {
        for (const NamedParameter& named : list) {
            if (named.parameter == &parameter) return named;
        }
    }
    return std::nullopt;
}

// How many experiments hold `path` (a unique name without its datablock), as a parameter or a dependent.
std::size_t holders_of(const Project& project, const std::string& path) {
    std::set<const ExperimentBase*> experiments;
    for (const std::vector<NamedParameter>& list : {named_parameters(project), named_dependents(project)}) {
        for (const NamedParameter& named : list) {
            const auto part = experiment_part(named);
            if (part && part->path == path) experiments.insert(part->experiment);
        }
    }
    return experiments.size();
}

// The id of the user constraint that sets `name` (its left-hand alias names it), or empty.
std::string constraint_setting(const Project& project, const std::string& name) {
    const auto trimmed = [](const std::string& text) {
        const auto first = text.find_first_not_of(" \t");
        const auto last = text.find_last_not_of(" \t");
        return first == std::string::npos ? std::string() : text.substr(first, last - first + 1);
    };
    for (const auto& constraint : project.constraints) {
        if (!constraint->enabled.get()) continue;
        const std::string& text = constraint->expression.value();
        const auto equals = text.find('=');
        if (equals == std::string::npos) continue;
        const std::string lhs = trimmed(text.substr(0, equals));
        for (const auto& alias : project.aliases) {
            if (alias->id.value() == lhs && alias->parameter_unique_name.value() == name) return constraint->id.value();
        }
    }
    return {};
}

// Why a dependent cannot be shared: the constraint that sets it, or symmetry.
std::string dependent_reason(const Project& project, const std::string& name) {
    const std::string id = constraint_setting(project, name);
    return id.empty() ? "set by symmetry" : "set by the constraint '" + id + "'";
}

// Why a phase group cannot be shared, empty when it can.
std::string phase_group_refusal(const Project& project, const std::vector<PhaseMember>& members) {
    if (members.size() < 2) return "already one value for the experiment's phases";
    for (const PhaseMember& member : members) {
        if (member.dependent) return dependent_reason(project, member.name);
    }
    return {};
}

}  // namespace

std::string share_refusal(const Project& project, const Parameter& parameter) {
    const std::optional<NamedParameter> entry = named_entry(project, parameter);
    if (!entry) return "only a parameter a fit can vary can be shared";
    if (const auto members = phase_group(project, entry->unique_name)) return phase_group_refusal(project, *members);
    if (project.sequential_fit.declared()) {
        return parameter.dependence == Dependence::Independent ? std::string() : dependent_reason(project, entry->unique_name);
    }
    const auto part = experiment_part(*entry);
    if (!part || holders_of(project, part->path) < 2) return "already one value for all experiments";
    // No pair, no Shared: every experiment must have the parameter.
    if (holders_of(project, part->path) < project.experiments.size()) return "not in every experiment";
    // Shared never changes a user constraint (owner, 2026-11-26): a copy any of them sets keeps the whole group out.
    for (const NamedParameter& dependent : named_dependents(project)) {
        const auto other = experiment_part(dependent);
        if (other && other->path == part->path) return dependent_reason(project, dependent.unique_name);
    }
    return {};
}

std::unordered_map<const Parameter*, std::string> share_refusals(const Project& project) {
    const std::vector<NamedParameter> parameters = named_parameters(project);
    const std::vector<NamedParameter> dependents = named_dependents(project);
    std::unordered_map<const Parameter*, std::string> refusals;
    refusals.reserve(parameters.size() + dependents.size());
    // The phase groups first, in every mode, as share_refusal reads them; the rules below leave them as they are.
    std::unordered_map<const Parameter*, std::pair<const NamedParameter*, bool>> listed;
    for (const auto* list : {&parameters, &dependents})
        for (const NamedParameter& named : *list) listed.try_emplace(named.parameter, &named, list == &dependents);
    for (const auto& experiment : project.experiments) {
        for (Parameter SampleBroadening::*term : kIsotropicTerms) {
            std::vector<PhaseMember> members;
            std::vector<PhaseMember> used;
            for (const auto& row : experiment->sample_broadening) {
                const Parameter* parameter = &((*row).*term);
                const auto found = listed.find(parameter);
                if (found == listed.end()) continue;
                members.push_back({found->second.first->unique_name, parameter, found->second.second, false});
                if (uses_isotropic_term(*row, term)) used.push_back(members.back());
            }
            if (members.empty()) continue;
            const std::string refusal = phase_group_refusal(project, used.empty() ? members : used);
            for (const PhaseMember& member : members) refusals.emplace(member.parameter, refusal);
        }
    }
    if (project.sequential_fit.declared()) {
        for (const auto* list : {&parameters, &dependents})
            for (const NamedParameter& named : *list)
                if (!refusals.contains(named.parameter))
                    refusals.emplace(named.parameter, named.parameter->dependence == Dependence::Independent
                                                          ? std::string()
                                                          : dependent_reason(project, named.unique_name));
        return refusals;
    }
    // The experiments holding each path, and the first dependent a constraint or symmetry sets at each path, in the
    // order share_refusal reads them.
    std::unordered_map<std::string, std::set<const ExperimentBase*>> holders;
    std::unordered_map<std::string, std::string> set_at;
    std::unordered_map<const Parameter*, std::optional<ExperimentPart>> parts;
    for (const auto* list : {&parameters, &dependents}) {
        for (const NamedParameter& named : *list) {
            auto part = experiment_part(named);
            if (part) {
                holders[part->path].insert(part->experiment);
                if (list == &dependents) set_at.try_emplace(part->path, named.unique_name);
            }
            parts.try_emplace(named.parameter, std::move(part));
        }
    }
    // NOLINTNEXTLINE(bugprone-nondeterministic-pointer-iteration-order): each parameter is emplaced once, so the order cannot change the result
    for (const auto& [parameter, part] : parts) {
        const std::size_t held = part ? holders[part->path].size() : 0;
        std::string refusal;
        if (!part || held < 2) refusal = "already one value for all experiments";
        else if (held < project.experiments.size()) refusal = "not in every experiment";
        else if (const auto found = set_at.find(part->path); found != set_at.end())
            refusal = dependent_reason(project, found->second);
        refusals.emplace(parameter, std::move(refusal));
    }
    return refusals;
}

bool parametric_shared(const Project& project, const Parameter& parameter) {
    if (project.sequential_fit.shared.empty()) {
        return false;
    }
    const std::vector<NamedParameter> named = named_parameters(project);
    for (const NamedParameter& each : named) {
        if (each.parameter == &parameter) {
            return shared_row(project, group_key(project, named, each.unique_name)).has_value();
        }
    }
    return false;
}

std::vector<Parameter*> shared_group(Project& project, Parameter& parameter) {
    const std::vector<NamedParameter> named = named_parameters(project);
    for (const NamedParameter& each : named) {
        if (each.parameter == &parameter) {
            const std::string key = group_key(project, named, each.unique_name);
            if (takes_effect(project, key) && shared_row(project, key)) {
                return group_members(project, key);
            }
        }
    }
    return {&parameter};
}

const Parameter* shared_listed(const Project& project, const Parameter& parameter) {
    if (project.sequential_fit.shared.empty()) {
        return nullptr;
    }
    const std::vector<NamedParameter> named = named_parameters(project);
    for (const NamedParameter& each : named) {
        if (each.parameter != &parameter) continue;
        const std::string key = group_key(project, named, each.unique_name);
        if (!shared_row(project, key) || !takes_effect(project, key)) return nullptr;
        for (const NamedParameter& other : named) {
            if (other.unique_name == key) return other.parameter;
        }
        return nullptr;
    }
    return nullptr;
}

const Parameter* shared_leader(const Project& project, const Parameter& parameter) {
    const Parameter* listed = shared_listed(project, parameter);
    if (listed == nullptr) return nullptr;
    // Only read: the hidden parameters and a group's copies are listed from a project that can be changed.
    auto& held = const_cast<Project&>(project);
    const std::vector<const Parameter*> off = held.hidden_parameters();
    const auto takes_part = [&off](const Parameter* copy) {
        return !copy->fit_method_idle && std::find(off.begin(), off.end(), copy) == off.end();
    };
    if (takes_part(listed)) return listed;
    const std::vector<Parameter*> copies = shared_group(held, const_cast<Parameter&>(*listed));
    const auto first = std::find_if(copies.begin(), copies.end(), takes_part);
    return first != copies.end() ? *first : listed;
}

std::unordered_map<const Parameter*, SharedMark> shared_marks(const Project& project) {
    std::unordered_map<const Parameter*, SharedMark> marks;
    if (project.sequential_fit.shared.empty()) return marks;
    const std::vector<NamedParameter> named = named_parameters(project);
    std::unordered_map<const Parameter*, const std::string*> names;
    for (const NamedParameter& each : named) names.try_emplace(each.parameter, &each.unique_name);
    // Only read, as in shared_leader.
    auto& held = const_cast<Project&>(project);
    std::unordered_map<std::string, SharedMark> groups;
    // A shared parameter is a member of the group of one of the listed names.
    for (const auto& row : project.sequential_fit.shared) {
        for (const Parameter* member : group_members(held, row->parameter_unique_name.value())) {
            const auto name = names.find(member);
            if (name == names.end() || marks.contains(member)) continue;
            const std::string key = group_key(project, named, *name->second);
            if (!shared_row(project, key)) continue;
            auto group = groups.find(key);
            if (group == groups.end()) {
                const std::size_t copies = shared_group(held, const_cast<Parameter&>(*member)).size();
                group = groups.emplace(key, SharedMark{shared_leader(project, *member), copies}).first;
            }
            marks.emplace(member, group->second);
        }
    }
    return marks;
}

namespace {

// A group a Shared action creates: the copy it was ticked on, the name it is listed under, and its copies.
struct NewGroup {
    Parameter* source;
    std::string key;
    std::vector<Parameter*> members;
};

// The writes of `groups` that take a value, without the one at `skip`: each group's source value to its other copies.
Writes group_writes(const std::vector<NewGroup>& groups, std::size_t skip = static_cast<std::size_t>(-1)) {
    Writes writes;
    for (std::size_t i = 0; i < groups.size(); ++i)
        if (i != skip && groups[i].source != nullptr) add_peer_writes(writes, groups[i].members, *groups[i].source);
    return writes;
}

// Which group to give up when the writes of `groups` together are refused: the first, in order, whose removal leaves the
// rest accepted; otherwise the first whose writes are refused alone; otherwise the first that writes. The groups are
// decided together, so a calibration pair two groups write is accepted whatever their order (edi ADR-0126).
std::size_t refused_group(const Project& project, const std::vector<NewGroup>& groups) {
    for (std::size_t i = 0; i < groups.size(); ++i)
        if (groups[i].source != nullptr && assignment_refusal(project, group_writes(groups, i)).empty()) return i;
    for (std::size_t i = 0; i < groups.size(); ++i) {
        if (groups[i].source == nullptr) continue;
        Writes alone;
        add_peer_writes(alone, groups[i].members, *groups[i].source);
        if (!assignment_refusal(project, alone).empty()) return i;
    }
    for (std::size_t i = 0; i < groups.size(); ++i)
        if (groups[i].source != nullptr) return i;
    return 0;
}

std::invalid_argument share_refused(const Project& project, const Parameter& parameter, const std::string& reason) {
    const std::optional<NamedParameter> any = named_entry(project, parameter);
    return std::invalid_argument((any ? any->unique_name : std::string("parameter")) + " cannot be shared: " + reason);
}

// Everything one Shared action does, decided before anything changes: every parameter passes the entry rules, and the
// values all the new groups write to their copies are checked together once every group is known, so a calibration
// pair two groups write is checked as the whole action leaves it, in any order (edi ADR-0126). A refusal throws and
// nothing has changed.
std::vector<NewGroup> plan_sharing(Project& project, const std::vector<Parameter*>& parameters) {
    std::vector<NewGroup> plan;
    for (Parameter* parameter : parameters) {
        if (const std::string refusal = share_refusal(project, *parameter); !refusal.empty())
            throw share_refused(project, *parameter, refusal);
        const std::optional<std::string> name = unique_name_of(project, *parameter);
        if (!name) throw std::invalid_argument("only a parameter of the project that a fit can vary can be shared");
        // A group already shared stays as it is: ticking Shared again, or on another of its copies, takes no value from
        // the copy. The same holds for a group this action shares on an earlier copy.
        if (shared_row(project, group_key(project, named_parameters(project), *name))) continue;
        const bool planned = std::any_of(plan.begin(), plan.end(), [parameter](const NewGroup& group) {
            return std::find(group.members.begin(), group.members.end(), parameter) != group.members.end();
        });
        if (planned) continue;
        // A new group is listed under the row Shared was ticked on, which then carries it.
        plan.push_back({parameter, *name, group_members(project, *name)});
    }
    // One value for each group where sharing takes effect: the ticked copy's.
    std::vector<NewGroup> effective;
    for (const NewGroup& group : plan)
        if (takes_effect(project, group.key)) effective.push_back(group);
    if (!effective.empty()) {
        const auto writes = group_writes(effective);
        if (const std::string refusal = assignment_refusal(project, writes); !refusal.empty())
            throw share_refused(project, *effective[refused_group(project, effective)].source, refusal);
        detail::check_related_value_writes(project, writes);
    }
    return plan;
}

void erase_starts(Project& project, const std::string& key) {
    for (std::size_t i = project.sequential_fit.starts.size(); i-- > 0;) {
        if (project.sequential_fit.starts[i]->parameter_unique_name.value() == key) {
            project.sequential_fit.starts.erase_at(i);
        }
    }
}

// A copy that joins a group takes the value of `source`, and with another number the uncertainty that goes with it.
void join_value(Parameter& member, const Parameter& source) {
    const bool same = same_number(member, source.value.get());
    assign_value(member, source.value.get());
    if (!same) member.uncertainty = source.uncertainty.get();
    member.given = source.given;
}

// A planned group: its row, and, where sharing takes effect, the ticked copy's value and one free flag, free if any
// copy was free (ADR-0116). Checked by plan_sharing, so no write here is refused.
void create_group(Project& project, const NewGroup& group) {
    ParametricSharedParameter row;
    row.parameter_unique_name = group.key;
    project.sequential_fit.shared.push_back(row);
    // A shared parameter has one value, the template's: the points' own starts for it go (Undo keeps them).
    erase_starts(project, group.key);
    if (!takes_effect(project, group.key)) return;
    bool free = group.source->free.get();
    for (const Parameter* member : group.members) free = free || member->free.get();
    for (Parameter* member : group.members) {
        if (member != group.source) join_value(*member, *group.source);
        if (member->free.get() != free) member->free = free;
    }
    if (group.source->free.get() != free) group.source->free = free;
}

}  // namespace

std::vector<Parameter*> share_parameters(Project& project, const std::vector<Parameter*>& parameters) {
    const std::vector<NewGroup> plan = plan_sharing(project, parameters);
    std::vector<Parameter*> sources;
    for (const NewGroup& group : plan) {
        create_group(project, group);
        forget_fitted(project, shared_group(project, *group.source));
        sources.push_back(group.source);
    }
    return sources;
}

void forget_fitted(Project& project, const std::vector<Parameter*>& parameters) {
    if (project.fit_result.members.empty()) return;
    std::set<std::string> names;
    for (const NamedSlot& slot : named_slots(project))
        if (std::ranges::find(parameters, slot.parameter) != parameters.end()) names.insert(slot.unique_name);
    project.fit_result.forget_members([&names](const std::string& name) { return names.contains(name); });
}

void set_parametric_shared(Project& project, Parameter& parameter, bool shared) {
    if (shared) {
        (void)share_parameters(project, {&parameter});
        return;
    }
    const std::optional<std::string> name = unique_name_of(project, parameter);
    if (!name) return;
    const std::string key = group_key(project, named_parameters(project), *name);
    if (const std::optional<std::size_t> row = shared_row(project, key)) {
        forget_fitted(project, shared_group(project, parameter));
        project.sequential_fit.shared.erase_at(*row);
        // The group's start was the whole series' one; unshared it would become one point's, so it goes.
        erase_starts(project, key);
    }
}

bool set_group_free(Project& project, Parameter& parameter, bool free) {
    const std::vector<Parameter*> group = shared_group(project, parameter);
    // A copy a fit leaves out (its phase is off) keeps the group's flag for later, as it keeps its own; it stops the
    // group only when no copy can be fitted.
    const bool fitted = std::any_of(group.begin(), group.end(), [](const Parameter* member) {
        return member->dependence == Dependence::Independent && free_refusal(*member).empty();
    });
    bool done = true;
    for (Parameter* member : group) {
        if (fitted && member->fit_idle) member->free = free;
        else done = set_free(*member, free) && done;
    }
    return done;
}

void set_group_value(Project& project, Parameter& parameter, double value) {
    std::vector<std::pair<Parameter*, double>> writes;
    for (Parameter* member : shared_group(project, parameter)) writes.emplace_back(member, value);
    write_values(project, writes);
}

void write_values(Project& project, const std::vector<std::pair<Parameter*, double>>& writes) {
    if (const std::string refusal = assignment_refusal(project, writes); !refusal.empty())
        throw std::invalid_argument(refusal);
    detail::check_related_value_writes(project, writes);
    struct PreviousValue {
        Parameter* parameter;
        double value = 0.0;
        bool placeholder = false;
        crysta::Uncertainty uncertainty;
        std::string given;
    };
    std::vector<PreviousValue> before;
    before.reserve(writes.size());
    for (const auto& [parameter, value] : writes) {
        before.push_back({parameter, parameter->value.get(), parameter->placeholder, parameter->uncertainty.get(),
                          parameter->given});
    }
    std::vector<Structure*> spherical;
    for (const auto& structure : project.structures) {
        for (const auto& moment : structure->atom_site_moment) {
            if (!moment->spherical_form.get()) continue;
            const auto components = moment->parameters();
            const auto inputs = moment->spherical_parameters();
            for (const auto& [parameter, value] : writes) {
                if (std::ranges::find(components, parameter) != components.end()) {
                    throw std::invalid_argument(
                        "Edit the spherical modulus or angles for this moment");
                }
                if (std::ranges::find(inputs, parameter) != inputs.end() &&
                    std::ranges::find(spherical, structure.get()) == spherical.end()) {
                    spherical.push_back(structure.get());
                }
            }
        }
    }
    // A symmetry-mode amplitude moves what it describes at once; one crysta refuses puts every write back.
    std::vector<Structure*> moved;
    for (auto& structure : project.structures) {
        for (const auto& item : structure->mode_amplitudes) {
            for (const auto& [parameter, value] : writes) {
                if (parameter == &item->value && std::find(moved.begin(), moved.end(), structure.get()) == moved.end())
                    moved.push_back(structure.get());
            }
        }
    }
    try {
        for (const auto& [parameter, value] : writes) assign_value(*parameter, value);
        for (const Structure* structure : spherical) check_spherical_moments(*structure);
        for (Structure* structure : moved) (void)follow_mode_amplitudes(*structure);
    } catch (const std::exception&) {
        for (const auto& [parameter, value, placeholder, uncertainty, given] : before) {
            parameter->value = value;
            parameter->given = given;
            parameter->uncertainty = uncertainty;
            parameter->placeholder = placeholder;
        }
        for (Structure* structure : moved) {
            try {
                (void)follow_mode_amplitudes(*structure);
            } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) the values it had were the structure's
            }
        }
        throw;
    }
    for (Structure* structure : spherical) (void)follow_spherical_moments(*structure);
}

bool shared_by_phases(const Project& project, const std::string& name) { return phase_group(project, name).has_value(); }

std::vector<std::vector<std::string>> phase_ties(const Project& project) {
    std::vector<std::vector<std::string>> out;
    for (const auto& row : project.sequential_fit.shared) {
        const auto members = phase_group(project, row->parameter_unique_name.value());
        if (!members) continue;
        const PhaseMember* leader = leading_member(*members, row->parameter_unique_name.value());
        if (leader == nullptr) continue;
        std::vector<std::string> names{leader->name};
        for (const PhaseMember& member : *members) {
            if (&member != leader && !member.dependent && member.participates) names.push_back(member.name);
        }
        if (names.size() > 1) out.push_back(std::move(names));
    }
    return out;
}

std::map<std::string, std::string> phase_redirects(const Project& project) {
    std::map<std::string, std::string> out;
    for (const auto& row : project.sequential_fit.shared) {
        const auto members = phase_group(project, row->parameter_unique_name.value());
        if (!members) continue;
        const PhaseMember* leader = leading_member(*members, row->parameter_unique_name.value());
        if (leader == nullptr) continue;
        for (const PhaseMember& member : *members) {
            if (!member.dependent && !member.participates) out.emplace(member.name, leader->name);
        }
    }
    return out;
}

void equalize_phase_groups(Project& project) {
    for (const auto& row : project.sequential_fit.shared) {
        const auto members = phase_group(project, row->parameter_unique_name.value());
        if (!members) continue;
        // The leader of the fit just run, else the listed one.
        const PhaseMember* led = leading_member(*members, row->parameter_unique_name.value());
        const Parameter* leader = led != nullptr ? led->parameter : nullptr;
        for (const PhaseMember& member : *members) {
            if (leader == nullptr && member.name == row->parameter_unique_name.value()) leader = member.parameter;
        }
        if (leader == nullptr) continue;
        for (const PhaseMember& member : *members) {
            auto* parameter = const_cast<Parameter*>(member.parameter);  // one of the project's own parameters
            if (!member.dependent && parameter != leader && parameter->value.get() != leader->value.get()) {
                parameter->value = leader->value.get();
                parameter->given = leader->given;
            }
        }
    }
}

std::vector<std::string> settle_parametric_shared(Project& project) {
    std::vector<std::string> notes;
    const std::vector<NamedParameter> named = named_parameters(project);
    std::vector<std::string> keys;
    for (std::size_t i = 0; i < project.sequential_fit.shared.size(); ++i) {
        const std::string name = project.sequential_fit.shared[i]->parameter_unique_name.value();
        const SharedAdmission admission = admit_shared(project, named, name);
        if (!admission.held) {
            notes.push_back("shared parameter '" + name + "' is not in the project or is set by a relation; dropped");
            continue;
        }
        const std::string& key = admission.key;
        if (!admission.refusal.empty()) {
            notes.push_back("shared parameter '" + name + "' dropped: " + admission.refusal);
            continue;
        }
        if (key != name) {
            std::string note = "shared parameter '";
            note += name;
            note += "' is kept under its group's first experiment, '";
            note += key;
            note += "'";
            notes.push_back(std::move(note));
        }
        if (std::find(keys.begin(), keys.end(), key) == keys.end()) {
            keys.push_back(key);
        }
    }
    // Every group's value writes are decided before any row or value changes, all of them together, so a calibration pair
    // two groups write is checked as they leave it whatever the rows' order (edi ADR-0126). While they are refused, the
    // group refused_group names is dropped, with its note, and no copy of it is changed.
    std::vector<NewGroup> admitted;
    for (const std::string& key : keys) {
        const std::vector<Parameter*> members = group_members(project, key);
        // The listed parameter is the member whose name the group is kept under.
        Parameter* listed = nullptr;
        for (const NamedParameter& each : named) {
            if (each.unique_name != key) continue;
            for (Parameter* member : members) {
                if (member == each.parameter) listed = member;
            }
        }
        const bool takes_value = takes_effect(project, key) && members.size() > 1 && listed != nullptr;
        admitted.push_back({takes_value ? listed : nullptr, key, members});
    }
    for (std::string refusal = assignment_refusal(project, group_writes(admitted)); !refusal.empty();
         refusal = assignment_refusal(project, group_writes(admitted))) {
        const std::size_t dropped = refused_group(project, admitted);
        // The reason this group is refused, as far as it alone can say; the joint one otherwise.
        Writes alone;
        if (admitted[dropped].source != nullptr) add_peer_writes(alone, admitted[dropped].members, *admitted[dropped].source);
        const std::string own = assignment_refusal(project, alone);
        notes.push_back("shared parameter '" + admitted[dropped].key + "' dropped: " + (own.empty() ? refusal : own));
        admitted.erase(admitted.begin() + static_cast<std::ptrdiff_t>(dropped));
    }
    while (!project.sequential_fit.shared.empty()) {
        project.sequential_fit.shared.erase_at(project.sequential_fit.shared.size() - 1);
    }
    for (const NewGroup& group : admitted) {
        ParametricSharedParameter row;
        row.parameter_unique_name = group.key;
        project.sequential_fit.shared.push_back(row);
        // The group takes the listed parameter's value, and is free if any copy is, where sharing takes effect.
        if (group.source == nullptr) continue;
        bool free = false;
        for (const Parameter* member : group.members) free = free || member->free.get();
        const double value = group.source->value.get();
        for (const Parameter* member : group.members) {
            if (member->free.get() != free || member->value.get() != value) {
                notes.push_back("shared parameter '" + group.key + "': every experiment takes its value and free flag");
                break;
            }
        }
        for (Parameter* member : group.members) {
            if (member != group.source) join_value(*member, *group.source);
            member->free = free;
        }
    }
    // ADR-0116: a start for a name the project does not hold or a dependent's is dropped. A shared parameter's start is
    // kept: it is the whole series' one start.
    for (std::size_t i = project.sequential_fit.starts.size(); i-- > 0;) {
        const std::string name = project.sequential_fit.starts[i]->parameter_unique_name.value();
        bool held = false;
        for (const NamedParameter& each : named) held = held || each.unique_name == name;
        const char* why = !held ? "is not in the project or is set by a relation" : nullptr;
        if (why != nullptr) {
            notes.push_back("start for '" + name + "' at point '" + project.sequential_fit.starts[i]->point.value() +
                            "' dropped: it " + why);
            project.sequential_fit.starts.erase_at(i);
        }
    }
    return notes;
}

std::vector<std::pair<std::string, std::size_t>> experiment_shared_paths(const Project& project) {
    std::vector<std::pair<std::string, std::size_t>> found;
    std::vector<NamedParameter> named = named_parameters(project);
    for (NamedParameter& dependent : named_dependents(project)) named.push_back(std::move(dependent));
    const auto trimmed = [](const std::string& text) {
        const auto first = text.find_first_not_of(" \t");
        const auto last = text.find_last_not_of(" \t");
        return first == std::string::npos ? std::string() : text.substr(first, last - first + 1);
    };
    const auto aliased = [&project](const std::string& id) -> std::optional<std::string> {
        for (const auto& alias : project.aliases) {
            if (alias->id.value() == id) return alias->parameter_unique_name.value();
        }
        return std::nullopt;
    };
    for (const auto& constraint : project.constraints) {
        if (!constraint->enabled.get()) continue;
        const std::string& text = constraint->expression.value();
        const auto equals = text.find('=');
        if (equals == std::string::npos) continue;
        const auto lhs = aliased(trimmed(text.substr(0, equals)));
        const auto rhs = aliased(trimmed(text.substr(equals + 1)));
        if (!lhs || !rhs) continue;
        const auto member = experiment_part(named, *lhs);
        const auto leader = experiment_part(named, *rhs);
        if (!member || !leader || member->experiment == leader->experiment || member->path != leader->path) continue;
        bool listed = false;
        for (const auto& [path, place] : found) listed = listed || path == leader->path;
        if (listed) continue;
        for (std::size_t i = 0; i < project.experiments.size(); ++i) {
            if (project.experiments[i].get() == leader->experiment) found.emplace_back(leader->path, i);
        }
    }
    return found;
}

namespace {

using Names = std::map<const Parameter*, std::string>;

Names names_by_parameter(Project& project) {
    Names out;
    for (const NamedSlot& slot : named_slots(project)) out.emplace(slot.parameter, slot.unique_name);
    return out;
}

std::string phase_key(const std::string& structure) { return datablock_key(structure, "structure"); }

// The refusal of a change that takes away the parameter an alias reads.
std::invalid_argument alias_loses_target(const ParameterAlias& alias) {
    return std::invalid_argument("the alias '" + alias.id.value() + "' reads '" + alias.parameter_unique_name.value() +
                                 "', which this change removes; change or remove that alias first");
}

// The parameters of the phase `key` in the experiment: its size and strain rows and its shape, and with `link` its
// scale, its extinction and its texture.
std::set<const Parameter*> phase_parameters(const ExperimentBase& experiment, const std::string& key, bool link) {
    std::set<const Parameter*> out;
    for (const auto& row : experiment.sample_broadening)
        if (phase_key(row->structure_id.value()) == key)
            for (const Parameter* parameter : row->parameters()) out.insert(parameter);
    for (const auto& row : experiment.size_coefficients)
        if (phase_key(row->structure_id.value()) == key) out.insert(&row->value);
    for (const auto& row : experiment.strain_coefficients)
        if (phase_key(row->structure_id.value()) == key) out.insert(&row->value);
    for (const auto& row : experiment.microstructure_shape)
        if (phase_key(row->structure_id.value()) == key)
            for (const Parameter* parameter : row->parameters()) out.insert(parameter);
    if (!link) return out;
    for (const auto& row : experiment.linked_structures)
        if (phase_key(row->structure_id.value()) == key) out.insert({&row->scale, &row->extinction});
    for (const auto& row : experiment.preferred_orientation)
        if (phase_key(row->structure_id.value()) == key)
            for (const Parameter* parameter : row->parameters()) out.insert(parameter);
    return out;
}

// Whether a listed phase group holds the name.
bool in_listed_group(const Project& project, const std::string& name) {
    for (const auto& row : project.sequential_fit.shared) {
        const auto members = phase_group(project, row->parameter_unique_name.value());
        if (!members) continue;
        // The group is listed under this phase, whether or not its model uses the term.
        if (row->parameter_unique_name.value() == name) return true;
        for (const PhaseMember& member : *members)
            if (member.name == name) return true;
    }
    return false;
}

// What removing phases changes outside their own rows, collected before anything is written: a refusal, from whichever
// experiment, then leaves the project as it was.
struct PhaseRemoval {
    explicit PhaseRemoval(const Project& project)
        : constraints(project.constraints.begin(), project.constraints.end()),
          aliases(project.aliases.begin(), project.aliases.end()) {}

    // The name of a shared copy that goes, mapped to the copy that takes its place.
    std::map<std::string, std::string> successor;
    // The copy that takes a recorded fit start, and the copy that gives it.
    std::vector<std::pair<Parameter*, const Parameter*>> starts;
    // The rows that stay.
    std::vector<std::shared_ptr<ParameterConstraint>> constraints;
    std::vector<std::shared_ptr<ParameterAlias>> aliases;
};

// Adds the phase `key` of the experiment to `removal`: each of its shared isotropic copies' names, mapped to the same
// term's copy in the next phase with a row, if there is one. An alias reading another of its parameters refuses.
// Without `link` its scale, extinction and texture stay, as for a link given another structure.
void plan_phase_removal(const Project& project, const ExperimentBase& experiment, const std::string& key,
                        const Names& names, PhaseRemoval& removal, bool strict = true, bool with_link = true) {
    std::vector<SampleBroadening*> others;
    const SampleBroadening* going = nullptr;
    std::set<std::string> staying;
    for (const auto& link : experiment.linked_structures)
        if (phase_key(link->structure_id.value()) != key) staying.insert(phase_key(link->structure_id.value()));
    for (const auto& row : experiment.sample_broadening) {
        if (phase_key(row->structure_id.value()) == key) going = row.get();
        else if (staying.contains(phase_key(row->structure_id.value()))) others.push_back(row.get());
    }
    std::map<std::string, std::string> out;
    if (going != nullptr && !others.empty()) {
        for (Parameter SampleBroadening::*term : kIsotropicTerms) {
            // The first phase that uses the term takes the group over; without one the group ends.
            const auto user = std::ranges::find_if(others, [&](const SampleBroadening* row) { return uses_isotropic_term(*row, term); });
            if (user == others.end()) continue;
            SampleBroadening* const next = *user;
            const auto from = names.find(&((*going).*term));
            const auto to = names.find(&((*next).*term));
            if (from != names.end() && to != names.end() && in_listed_group(project, from->second)) {
                out.emplace(from->second, to->second);
                // The group's recorded fit start goes with its name, so a saved fit row follows it.
                removal.starts.emplace_back(&((*next).*term), &((*going).*term));
            }
        }
    }
    const std::set<const Parameter*> goes = phase_parameters(experiment, key, with_link);
    const auto reads_going = [&](const std::string& target) {
        return std::any_of(goes.begin(), goes.end(), [&](const Parameter* parameter) {
            const auto name = names.find(parameter);
            return name != names.end() && name->second == target;
        });
    };
    // An older project's relation and its copies for the other phases (group_legacy_isotropic: `<id>_<phase>[_n]`,
    // each reading one phase's aliases) are one family. The member reading only this phase goes with it, with the
    // aliases only such members read, when another member still carries the relation: the phases that stay keep their
    // own copies, so what they fit is unchanged. Without such a member the strict refusal below stands.
    std::set<std::string> mirrors;
    std::set<std::string> mirrored;
    if (strict) {
        std::map<std::string, std::string> target_of;
        for (const auto& alias : removal.aliases) target_of.emplace(alias->id.value(), alias->parameter_unique_name.value());
        const auto aliases_in = [&](const std::string& text) {
            std::set<std::string> out_ids;
            crysta::rewrite_identifiers(text, crysta::IdentifierForm::Plain, [&](const std::string& token) {
                if (target_of.contains(token)) out_ids.insert(token);
                return token;
            });
            return out_ids;
        };
        std::set<std::string> ids;
        for (const auto& row : removal.constraints) ids.insert(row->id.value());
        std::vector<std::string> phases;
        for (const auto& link : experiment.linked_structures) phases.push_back(phase_key(link->structure_id.value()));
        // A copy's family is the relation it repeats; any other row is its own family.
        const auto family = [&](const std::string& id) {
            for (const std::string& phase : phases) {
                for (std::size_t at = id.find("_" + phase); at != std::string::npos && at > 0;
                     at = id.find("_" + phase, at + 1)) {
                    const std::string tail = id.substr(at + phase.size() + 1);
                    if (!tail.empty() && (tail[0] != '_' || tail.size() == 1 ||
                                          tail.find_first_not_of("0123456789", 1) != std::string::npos))
                        continue;
                    if (ids.contains(id.substr(0, at))) return id.substr(0, at);
                }
            }
            return id;
        };
        const auto only_going = [&](const std::set<std::string>& read) {
            return !read.empty() &&
                   std::all_of(read.begin(), read.end(), [&](const std::string& alias) { return reads_going(target_of[alias]); });
        };
        for (const auto& row : removal.constraints) {
            const std::set<std::string> read = aliases_in(row->expression.value());
            if (!only_going(read)) continue;
            const std::string own = family(row->id.value());
            const bool carried = std::any_of(removal.constraints.begin(), removal.constraints.end(), [&](const auto& other) {
                if (other.get() == row.get() || family(other->id.value()) != own) return false;
                const std::set<std::string> other_read = aliases_in(other->expression.value());
                return !other_read.empty() && std::none_of(other_read.begin(), other_read.end(), [&](const std::string& alias) {
                    return reads_going(target_of[alias]);
                });
            });
            if (!carried) continue;
            mirrors.insert(row->id.value());
            mirrored.insert(read.begin(), read.end());
        }
        for (const auto& row : removal.constraints) {
            if (mirrors.contains(row->id.value())) continue;
            for (const std::string& alias : aliases_in(row->expression.value())) mirrored.erase(alias);
        }
    }
    for (const auto& alias : removal.aliases) {
        const std::string target = alias->parameter_unique_name.value();
        if (strict && reads_going(target) && !out.contains(target) && !mirrored.contains(alias->id.value()))
            throw alias_loses_target(*alias);
    }
    std::erase_if(removal.constraints, [&](const auto& row) { return mirrors.contains(row->id.value()); });
    std::erase_if(removal.aliases, [&](const auto& alias) { return mirrored.contains(alias->id.value()); });
    removal.successor.merge(out);
}

// Writes what the plan holds; nothing here is refused. The phases' own rows are dropped after it.
void write_phase_removal(Project& project, const PhaseRemoval& removal) {
    for (const auto& [kept, leaving] : removal.starts) {
        if (leaving->start_value.get() && !kept->start_value.get()) {
            kept->start_value = leaving->start_value.get();
            kept->start_uncertainty = leaving->start_uncertainty.get();
        }
    }
    if (removal.constraints.size() != project.constraints.size()) project.constraints.assign(removal.constraints);
    if (removal.aliases.size() != project.aliases.size()) project.aliases.assign(removal.aliases);
}

// After the change: every listed name and alias target in `renamed` takes its new name, and a listed name in `gone` goes.
// So does one whose group the change ended: a phase group with one phase left, or a joint fit's group that not every
// experiment holds any more (ADR-0116 point 4).
void follow_names(Project& project, const std::map<std::string, std::string>& renamed, const std::set<std::string>& gone) {
    const Names after = names_by_parameter(project);
    const std::vector<NamedParameter> named = named_parameters(project);
    const auto left_some = [&](const std::string& name) {
        if (project.sequential_fit.declared() || phase_group(project, name)) return false;
        const auto part = experiment_part(named, name);
        return part && holders_of(project, part->path) < std::max<std::size_t>(2, project.experiments.size());
    };
    // A phase's isotropic term is shared across its experiment's phases, so with one phase left its listing goes.
    std::set<std::string> alone;
    for (const auto& experiment : project.experiments) {
        if (linked_phases(*experiment) > 1) continue;
        for (const auto& row : experiment->sample_broadening) {
            for (Parameter SampleBroadening::*term : kIsotropicTerms) {
                if (const auto name = after.find(&((*row).*term)); name != after.end()) alone.insert(name->second);
            }
        }
    }
    std::vector<std::shared_ptr<ParametricSharedParameter>> shared;
    std::set<std::string> listed;
    bool changed = false;
    for (const auto& row : project.sequential_fit.shared) {
        std::string name = row->parameter_unique_name.value();
        if (const auto to = renamed.find(name); to != renamed.end()) {
            name = to->second;
            changed = true;
        } else if (gone.contains(name)) {
            changed = true;
            continue;
        }
        if (alone.contains(name) || left_some(name)) {
            changed = true;
            continue;
        }
        if (!listed.insert(name).second) {
            changed = true;
            continue;
        }
        auto copy = std::make_shared<ParametricSharedParameter>(*row);
        copy->parameter_unique_name = name;
        shared.push_back(std::move(copy));
    }
    if (changed) project.sequential_fit.shared.assign(std::move(shared));
    for (const auto& alias : project.aliases) {
        if (const auto to = renamed.find(alias->parameter_unique_name.value()); to != renamed.end())
            alias->parameter_unique_name = to->second;
    }
}

// The same, each parameter that is still there followed to its new name, and one that went to its given successor.
void follow_names(Project& project, const Names& before, const std::map<std::string, std::string>& successor) {
    const Names after = names_by_parameter(project);
    std::map<std::string, std::string> renamed;
    std::set<std::string> gone;
    for (const auto& [parameter, name] : before) {
        if (const auto now = after.find(parameter); now != after.end()) {
            if (now->second != name) renamed.emplace(name, now->second);
        } else if (const auto next = successor.find(name); next != successor.end()) {
            renamed.emplace(name, next->second);
        } else {
            gone.insert(name);
        }
    }
    follow_names(project, renamed, gone);
}

}  // namespace

void append_phase(Project& project, ExperimentBase& experiment, const LinkedStructure& link) {
    const std::string key = phase_key(link.structure_id.value());
    // The groups' values, read before the link is added: a shared term's listed copy in this experiment.
    std::array<std::optional<std::pair<double, bool>>, 4> start;
    for (const auto& row : experiment.sample_broadening) {
        for (std::size_t t = 0; t < kIsotropicTerms.size(); ++t) {
            const Parameter& copy = (*row).*kIsotropicTerms[t];
            for (const auto& listed : project.sequential_fit.shared) {
                const auto members = phase_group(project, listed->parameter_unique_name.value());
                if (!start[t] && members && std::any_of(members->begin(), members->end(), [&copy](const auto& member) {
                        return member.parameter == &copy;
                    }))
                    start[t] = std::pair{copy.value.get(), copy.free.get()};
            }
        }
    }
    const bool has_row = std::any_of(experiment.sample_broadening.begin(), experiment.sample_broadening.end(),
                                     [&key](const auto& row) { return phase_key(row->structure_id.value()) == key; });
    experiment.linked_structures.push_back(link);
    if (has_row || std::none_of(start.begin(), start.end(), [](const auto& term) { return term.has_value(); })) return;
    auto row = std::make_shared<SampleBroadening>();
    row->structure_id = experiment.linked_structures.back()->structure_id.value();
    for (std::size_t t = 0; t < kIsotropicTerms.size(); ++t) {
        const auto& term = start[t];
        if (!term) continue;
        ((*row).*kIsotropicTerms[t]).value = term->first;
        ((*row).*kIsotropicTerms[t]).free = term->second;
    }
    experiment.sample_broadening.push_back(std::move(row));
}

namespace {

void drop_phase_rows(ExperimentBase& experiment, const std::string& key) {
    const auto keep = [&key](auto& rows) {
        using Ptr = typename std::decay_t<decltype(rows)>::Ptr;
        std::vector<Ptr> kept;
        for (const auto& row : rows)
            if (phase_key(row->structure_id.value()) != key) kept.push_back(row);
        if (kept.size() != rows.size()) rows.assign(std::move(kept));
    };
    keep(experiment.sample_broadening);
    keep(experiment.microstructure_shape);
    keep(experiment.size_coefficients);
    keep(experiment.strain_coefficients);
    keep(experiment.preferred_orientation);
    keep(experiment.extracted_intensities);
}

}  // namespace

std::function<void()> admit_parameter_removal(Project& project, const std::set<const Parameter*>& going) {
    Names before = names_by_parameter(project);
    for (const auto& alias : project.aliases) {
        const std::string target = alias->parameter_unique_name.value();
        for (const Parameter* parameter : going) {
            const auto name = before.find(parameter);
            if (name != before.end() && name->second == target) throw alias_loses_target(*alias);
        }
    }
    return [&project, before = std::move(before)] { follow_names(project, before, {}); };
}

void leave_phase_groups(Project& project, const std::set<const Parameter*>& left) {
    for (std::size_t i = project.sequential_fit.shared.size(); i-- > 0;) {
        ParametricSharedParameter& row = *project.sequential_fit.shared[i];
        const std::string listed = row.parameter_unique_name.value();
        const auto members = phase_group(project, listed);
        if (!members) continue;
        const auto slots = named_slots(project);
        const auto slot = std::ranges::find(slots, listed, &NamedSlot::unique_name);
        if (slot == slots.end() || !left.contains(slot->parameter)) continue;
        // The phase left its own group, so a group that still holds it is the one of a term no phase uses.
        if (std::ranges::find(*members, listed, &PhaseMember::name) != members->end()) {
            project.sequential_fit.shared.erase_at(i);
        } else {
            row.parameter_unique_name = members->front().name;
        }
    }
}

const Parameter* phase_group_leader(const Project& project, const ExperimentBase& experiment, const std::string& structure,
                                    Parameter SampleBroadening::*term) {
    for (const auto& row : project.sequential_fit.shared) {
        const auto members = phase_group(project, row->parameter_unique_name.value());
        if (!members) continue;
        std::vector<PhaseMember> others;
        for (const auto& phase : experiment.sample_broadening) {
            const auto member = std::ranges::find(*members, &((*phase).*term), &PhaseMember::parameter);
            if (member != members->end() && phase_key(phase->structure_id.value()) != phase_key(structure)) others.push_back(*member);
        }
        if (others.empty()) continue;
        const PhaseMember* leader = leading_member(others, row->parameter_unique_name.value());
        return leader != nullptr ? leader->parameter : others.front().parameter;
    }
    return nullptr;
}

void retarget_phase(Project& project, ExperimentBase& experiment, LinkedStructure& link, const std::string& id) {
    const std::string from = phase_key(link.structure_id.value());
    if (from == phase_key(id)) {
        link.structure_id = id;
        return;
    }
    const Names before = names_by_parameter(project);
    PhaseRemoval removal(project);
    plan_phase_removal(project, experiment, from, before, removal, true, false);
    // A link, a size and strain row or a texture row the new structure already has here refuses too.
    if (const auto* links = link.structure_id.owner()) links->admit_rename(link.structure_id, id);
    const auto admit = [&from, &id](const auto& rows) {
        for (const auto& row : rows)
            if (phase_key(row->structure_id.value()) == from) rows.admit_rename(row->structure_id, id);
    };
    admit(experiment.sample_broadening);
    admit(experiment.preferred_orientation);
    write_phase_removal(project, removal);
    link.structure_id = id;
    for (const auto& row : experiment.preferred_orientation)
        if (phase_key(row->structure_id.value()) == from) row->structure_id = id;
    drop_phase_rows(experiment, from);
    follow_names(project, before, removal.successor);
}

void remove_phase(Project& project, ExperimentBase& experiment, std::size_t index) {
    if (index >= experiment.linked_structures.size()) {
        throw std::out_of_range("the experiment has no linked structure " + std::to_string(index));
    }
    const std::string key = phase_key(experiment.linked_structures[index]->structure_id.value());
    const Names before = names_by_parameter(project);
    PhaseRemoval removal(project);
    plan_phase_removal(project, experiment, key, before, removal);
    write_phase_removal(project, removal);
    std::vector<ItemVec<LinkedStructure>::Ptr> links(experiment.linked_structures.begin(),
                                                    experiment.linked_structures.end());
    links.erase(links.begin() + static_cast<std::ptrdiff_t>(index));
    experiment.linked_structures.assign(std::move(links));
    drop_phase_rows(experiment, key);
    follow_names(project, before, removal.successor);
}

void settle_phase_rows(Project& project, ExperimentBase& experiment) {
    std::set<std::string> linked;
    for (const auto& link : experiment.linked_structures) linked.insert(phase_key(link->structure_id.value()));
    std::set<std::string> going;
    const auto leave = [&](const auto& rows) {
        for (const auto& row : rows)
            if (const std::string key = phase_key(row->structure_id.value()); !linked.contains(key)) going.insert(key);
    };
    leave(experiment.sample_broadening);
    leave(experiment.microstructure_shape);
    leave(experiment.size_coefficients);
    leave(experiment.strain_coefficients);
    leave(experiment.preferred_orientation);
    leave(experiment.extracted_intensities);
    if (going.empty()) return;
    const Names before = names_by_parameter(project);
    PhaseRemoval removal(project);
    for (const std::string& key : going) plan_phase_removal(project, experiment, key, before, removal, false);
    write_phase_removal(project, removal);
    for (const std::string& key : going) drop_phase_rows(experiment, key);
    follow_names(project, before, removal.successor);
}

std::function<void()> admit_names(Project& project, const std::function<void(Project&)>& change, const std::string& from,
                                  const std::string& to) {
    if (project.aliases.empty() && project.sequential_fit.shared.empty()) return [] {};
    Project after(project);
    change(after);
    std::set<std::string> kept;
    std::map<std::string, std::vector<std::string>> copies;
    for (const NamedSlot& slot : named_slots(after)) {
        kept.insert(slot.unique_name);
        if (const auto part = experiment_part(slot)) copies[part->path].push_back(slot.unique_name);
    }
    // A joint fit's groups hold one parameter of every experiment. A phase group is its own experiment's.
    std::set<std::string> joint;
    const std::vector<NamedParameter> named = named_parameters(project);
    for (const auto& row : project.sequential_fit.shared) {
        const std::string& listed = row->parameter_unique_name.value();
        if (project.sequential_fit.declared() || phase_group(project, listed)) continue;
        if (const auto part = experiment_part(named, listed)) joint.insert(part->path);
    }
    struct Start {
        std::string name;
        std::optional<double> value;
        crysta::Uncertainty uncertainty;
    };
    std::vector<Start> starts;
    std::map<std::string, std::string> successor;
    std::set<std::string> gone;
    std::set<std::string> lost;
    for (const NamedSlot& slot : named_slots(project)) {
        if (kept.contains(slot.unique_name)) continue;
        const auto part = experiment_part(slot);
        if (part && !from.empty() && slot.unique_name.starts_with(from + ".") && kept.contains(to + "." + part->path)) {
            successor.emplace(slot.unique_name, to + "." + part->path);
            continue;
        }
        // The group goes on while every experiment still holds its parameter; the last one's is that value too.
        const auto heirs = part && joint.contains(part->path) ? copies.find(part->path) : copies.end();
        if (heirs == copies.end() || heirs->second.size() != after.experiments.size()) {
            gone.insert(slot.unique_name);
            lost.insert(slot.unique_name);
            continue;
        }
        successor.emplace(slot.unique_name, heirs->second.front());
        starts.push_back({heirs->second.front(), slot.parameter->start_value.get(), slot.parameter->start_uncertainty.get()});
        // Outside a joint fit the copies hold their own values, so an alias does not move to another.
        if (!active(project)) lost.insert(slot.unique_name);
    }
    for (const auto& alias : project.aliases)
        if (lost.contains(alias->parameter_unique_name.value())) throw alias_loses_target(*alias);
    return [&project, starts = std::move(starts), successor = std::move(successor), gone = std::move(gone)] {
        for (const NamedSlot& slot : named_slots(project)) {
            const auto start = std::ranges::find(starts, slot.unique_name, &Start::name);
            if (start == starts.end() || !start->value || slot.parameter->start_value.get()) continue;
            slot.parameter->start_value = start->value;
            slot.parameter->start_uncertainty = start->uncertainty;
        }
        follow_names(project, successor, gone);
    };
}

namespace {

// Puts copies of `next` in the place of a trial project's rows.
template <typename Rows, typename Ptr>
void assign_copies(Rows& rows, const std::vector<Ptr>& next) {
    std::vector<Ptr> copies;
    for (const Ptr& each : next) copies.push_back(std::make_shared<typename Ptr::element_type>(*each));
    rows.assign(std::move(copies));
}

}  // namespace

void replace_experiments(Project& project, std::vector<ItemVec<BraggPdExperiment>::Ptr> next, const std::string& from,
                         const std::string& to) {
    const auto settle = admit_names(project, [&next](Project& after) { assign_copies(after.experiments, next); }, from, to);
    project.experiments.assign(std::move(next));
    settle();
}

void replace_structures(Project& project, std::vector<ItemVec<Structure>::Ptr> next) {
    for (const auto& structure : project.structures) {
        const std::string& name = structure->name.value();
        if (std::ranges::any_of(next, [&](const auto& each) { return phase_key(each->name.value()) == phase_key(name); })) continue;
        for (const auto& experiment : project.experiments)
            for (const auto& link : experiment->linked_structures)
                if (names_structure(project, link->structure_id.value(), name))
                    throw std::invalid_argument("structure '" + name + "' is linked by experiment '" +
                                                experiment->name.value() + "'; remove that link first");
    }
    const auto settle = admit_names(project, [&next](Project& after) { assign_copies(after.structures, next); });
    project.structures.assign(std::move(next));
    settle();
}

void remove_structure(Project& project, std::size_t index) {
    if (index >= project.structures.size()) {
        throw std::out_of_range("the project has no structure " + std::to_string(index));
    }
    const ItemVec<Structure>::Ptr going = project.structures[index];
    const std::string name = going->name.value();
    std::set<std::string> keys{phase_key(name)};
    if (names_structure(project, {}, name)) keys.insert(phase_key({}));
    const Names before = names_by_parameter(project);
    PhaseRemoval removal(project);
    for (const auto& experiment : project.experiments)
        for (const std::string& key : keys) plan_phase_removal(project, *experiment, key, before, removal);
    std::set<std::string> own;
    for (const NamedSlot& slot : named_slots(project))
        if (slot.experiment == nullptr && slot.unique_name.starts_with(phase_key(name) + ".")) own.insert(slot.unique_name);
    for (const auto& alias : removal.aliases)
        if (own.contains(alias->parameter_unique_name.value())) throw alias_loses_target(*alias);
    write_phase_removal(project, removal);
    for (const auto& experiment : project.experiments) {
        std::vector<ItemVec<LinkedStructure>::Ptr> links;
        for (const auto& link : experiment->linked_structures)
            if (!keys.contains(phase_key(link->structure_id.value()))) links.push_back(link);
        experiment->linked_structures.assign(std::move(links));
        for (const std::string& key : keys) drop_phase_rows(*experiment, key);
    }
    project.structures.erase_at(index);
    follow_names(project, before, removal.successor);
}

}  // namespace edi
