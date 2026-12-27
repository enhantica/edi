// SPDX-License-Identifier: BSD-3-Clause
#include "edi/row_entry.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <stdexcept>
#include <unordered_map>

#include "edi/categories.hpp"
#include "edi/fit_notes.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"

namespace edi {
namespace {

// A value written with six digits is off by five in a million at most.
constexpr double kRounding = 1e-5;

std::string trimmed(const std::string& text) {
    const auto first = text.find_first_not_of(" \t");
    return first == std::string::npos ? std::string() : text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

std::string six_digits(double value) {
    std::array<char, 32> text{};
    const auto written = std::to_chars(text.data(), text.data() + text.size(), value, std::chars_format::general, 6);
    return {text.data(), written.ptr};
}

// The shown aliases no constraint sets, the second one first and the first one last, and all shown ones in their order.
struct Aliases {
    std::vector<const ParameterAlias*> shown, open;
};
Aliases aliases_of(const Project& project) {
    std::set<std::string> set;
    for (const auto& row : project.constraints) {
        const std::string& text = row->expression.value();
        if (const auto equals = text.find('='); equals != std::string::npos) set.insert(trimmed(text.substr(0, equals)));
    }
    Aliases found;
    const ActiveView view(project);
    for (const auto& alias : project.aliases)
        if (view.shown(*alias)) found.shown.push_back(alias.get());
    found.open = found.shown;
    if (!found.open.empty()) std::rotate(found.open.begin(), found.open.begin() + 1, found.open.end());
    std::erase_if(found.open, [&](const auto* alias) { return set.contains(alias->id.value()); });
    return found;
}

// Values that may be set equal to one another: the lengths of a cell, its angles, coordinates, occupancies, B values, U
// values; otherwise the same item. Empty for a parameter the project does not have.
std::string kind_of(const Project& project, const Parameter* parameter) {
    if (!parameter || !parameter->spec) return {};
    const std::string category = parameter->spec->category, name = parameter->spec->name;
    const std::string group = name.substr(0, name.rfind('_'));
    if (category == "cell" || group == "fract" || group == "crystalaxis") return category + "." + group;
    if (category == "atom_site_aniso" && group == "adp" && name.size() == 6)
        return category + (name[4] == name[5] ? ".adp_diagonal" : ".adp_mixed");
    if (category == "atom_site")
        for (const auto& structure : project.structures)
            for (const auto& site : structure->atom_sites)
                if (&site->adp_iso == parameter) return category + "." + name + " " + std::string(site->adp_type.value());
    return category + "." + name;
}

}  // namespace

bool constraint_possible(const Project& project, std::string* reason) {
    const Aliases aliases = aliases_of(project);
    if (reason) *reason = aliases.shown.empty() ? "Add an alias first: a constraint names aliases" : aliases.open.empty() ? "Every alias has a constraint already" : "";
    return !aliases.open.empty();
}

std::string suggested_constraint(const Project& project) {
    const Aliases aliases = aliases_of(project);
    if (aliases.open.empty()) return {};
    Project candidate = project;
    std::map<std::string, double> values;
    std::map<std::string, std::string> kinds;
    for (const NamedSlot& named : named_slots(candidate)) {
        values.emplace(named.unique_name, named.parameter->value.get());
        kinds.emplace(named.unique_name, kind_of(candidate, named.parameter));
    }
    std::set<std::string> taken;
    for (const auto& row : candidate.constraints) taken.insert(row->id.value());
    auto row = std::make_shared<ParameterConstraint>();
    std::string id = "constraint";
    while (taken.contains(id)) id += "_";
    row->id = id;
    row->enabled = true;
    // A refusal leaves the candidate as it was, so one copy serves every try.
    const auto holds = [&](const std::string& expression) {
        row->expression = expression;
        candidate.constraints.push_back(std::make_shared<ParameterConstraint>(*row));
        try {
            complete_relations(candidate);
            return true;
        } catch (const std::exception&) {
            candidate.constraints.erase_at(candidate.constraints.size() - 1);
            return false;
        }
    };
    const auto kind = [&](const ParameterAlias* alias) {
        const auto found = kinds.find(alias->parameter_unique_name.value());
        return found == kinds.end() ? std::string() : found->second;
    };
    // The first two of one kind, the later set by the earlier; then of one kind either way; then any two.
    enum class Pair : std::uint8_t { InOrder, SameKind, Any };
    for (const Pair pair : {Pair::InOrder, Pair::SameKind, Pair::Any})
        for (const auto* alias : aliases.open)
            for (const auto* source : aliases.shown) {
                if (source == alias && pair == Pair::InOrder) break;  // only those before it
                if (source->parameter_unique_name.value() == alias->parameter_unique_name.value()) continue;
                if (pair != Pair::Any && (kind(alias).empty() || kind(alias) != kind(source))) continue;
                if (const std::string link = alias->id.value() + " = " + source->id.value(); holds(link)) return link;
            }
    for (const auto* alias : aliases.open) {
        const auto own = values.find(alias->parameter_unique_name.value());
        if (own == values.end()) continue;
        if (const std::string fixed = alias->id.value() + " = " + six_digits(own->second); holds(fixed)) return fixed;
    }
    return {};
}

std::vector<ConstraintEffect> constraint_effects(const Project& project, const std::function<void(Project&)>& change) {
    struct State {
        double value;
        bool free;
    };
    Project candidate = project;
    std::map<std::string, State> before;
    for (const NamedSlot& named : named_slots(candidate))
        before.emplace(named.unique_name, State{named.parameter->value.get(), named.parameter->free.get()});
    change(candidate);
    complete_relations(candidate);
    std::vector<ConstraintEffect> effects;
    for (const NamedSlot& named : named_slots(candidate)) {
        if (named.parameter->dependence != Dependence::Constrained || named.parameter->computed) continue;
        const auto was = before.find(named.unique_name);
        if (was == before.end()) continue;
        ConstraintEffect effect{named.unique_name, was->second.value, named.parameter->value.get(), was->second.free && !named.parameter->free.get(), false};
        effect.changes_value = std::abs(effect.after - effect.before) > kRounding * std::max(std::abs(effect.after), std::abs(effect.before));
        if (effect.ends_free || effect.changes_value) effects.push_back(std::move(effect));
    }
    return effects;
}

std::string constraint_question(const Project& project, const std::string& expression, const std::vector<ConstraintEffect>& effects,
                                const std::function<std::string(const Parameter&)>& short_name,
                                const std::function<std::string(const Parameter&, double)>& number) {
    if (effects.empty()) return {};
    auto& read = const_cast<Project&>(project);  // only read
    std::unordered_map<const Parameter*, std::string> paths;
    for (const ParameterEntry& entry : parameter_entries(read))
        if (entry.parameter) paths.emplace(entry.parameter, entry.path);
    std::map<std::string, const Parameter*> parameters;
    for (const NamedSlot& named : named_slots(read)) parameters.emplace(named.unique_name, named.parameter);
    const FitWords words(fit_terms(project, short_name));
    const auto name = [&](const ConstraintEffect& effect) {
        const auto parameter = parameters.find(effect.unique_name);
        const auto path = parameter == parameters.end() ? paths.end() : paths.find(parameter->second);
        return path == paths.end() ? effect.unique_name : words.in_sentence(path->second);
    };
    const auto from_to = [&](const ConstraintEffect& effect) {
        const auto parameter = parameters.find(effect.unique_name);
        const auto text = [&](double value) { return number && parameter != parameters.end() ? number(*parameter->second, value) : six_digits(value); };
        return "from " + text(effect.before) + " to " + text(effect.after);
    };
    const std::string constraint = "The constraint " + trimmed(expression);
    if (effects.size() == 1) {
        const ConstraintEffect& one = effects.front();
        if (!one.ends_free) return constraint + " will set the value of " + name(one) + " " + from_to(one) + ".";
        std::string lead = name(one);
        return lead + " is free now. " + constraint + " will set its value" + (one.changes_value ? " " + from_to(one) : "") + ", so it will no longer be free.";
    }
    std::string text = constraint + " will change these parameters:";
    for (const ConstraintEffect& one : effects)
        text += "\n" + name(one) + ": " + (one.changes_value ? from_to(one) : "") + (one.changes_value && one.ends_free ? ", " : "") + (one.ends_free ? "no longer free" : "");
    return text;
}

std::string excluded_region_problem(const ExperimentBase& experiment, std::optional<std::size_t> row, double start, double end) {
    if (!std::isfinite(start) || !std::isfinite(end)) return "start and end must be numbers";
    if (!is_excluded_range(start, end)) return "the end, " + six_digits(end) + ", is before the start, " + six_digits(start);
    // A single crystal's region is on an axis of its own; without data there is nothing to leave out.
    if (experiment.reflections || !experiment.data || experiment.data->two_theta.has_value() == experiment.data->time_of_flight.has_value()) return {};
    const std::vector<double>& axis = experiment.data->axis();
    if (axis.empty()) return {};
    std::vector<std::pair<double, double>> ranges{{start, end}};
    for (std::size_t at = 0; at < experiment.excluded_regions.size(); ++at)
        if (!row || *row != at) ranges.emplace_back(experiment.excluded_regions[at]->first.get(), experiment.excluded_regions[at]->second.get());
    if (std::ranges::any_of(axis, [&](double x) { return !in_excluded_ranges(ranges, x); })) return {};
    const auto [low, high] = std::ranges::minmax(axis);
    return "it leaves no point of the pattern (" + six_digits(low) + " to " + six_digits(high) + ")";
}

}  // namespace edi
