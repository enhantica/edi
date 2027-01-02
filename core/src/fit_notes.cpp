// SPDX-License-Identifier: BSD-3-Clause
#include "edi/fit_notes.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <initializer_list>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <string_view>
#include <unordered_map>
#include <utility>

#include "edi/display.hpp"
#include "edi/fit_reading.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/report.hpp"
#include "edi/report_model.hpp"
#include "edi/su_text.hpp"

namespace edi {
namespace {

// ---- The words ------------------------------------------------------------------------------------

// The kinds of note. A new kind is a row here and the lines that find it.
struct NoteKind {
    const char* id;
    const char* title;
    bool serious;
};
constexpr NoteKind kNotPhysical{"not_physical", "Not physical", true};
constexpr NoteKind kHeld{"held", "Held at 0", false};
constexpr NoteKind kNotDetermined{"not_determined", "Not determined", false};
constexpr NoteKind kStart{"start", "Start changed", false};

// What may be missing when a displacement is below zero.
constexpr const char* kDisplacementMissing = " Something may be missing: absorption, surface roughness, atom type.";
std::string displacement_reason(double value, const std::optional<double>& su) {
    const bool clearly = !su || !(std::isfinite(*su) && *su > 0) || value <= -2 * *su;
    return clearly ? kDisplacementMissing : " Zero within its uncertainty.";
}

// What a value outside its limits is, by the name of the check that finds it (fit_value_failures).
constexpr std::array<std::pair<std::string_view, const char*>, 5> kOutside{{
    {"scale", "a scale is above zero"},
    {"adp_iso", "a displacement is not below zero"},
    {"occupancy", "an occupancy is between 0 and 1"},
    {"extinction", "extinction is not below zero"},
    {"non_finite", "it is not a number"},
}};

// What a step frees. A row says its group's title, or the category's own (nullptr), with the parameters' names after it
// when `named`; with an empty title it is the names alone. In the order a name lists them.
struct StageWords {
    const char* category = nullptr;
    std::initializer_list<const char*> terms;  // what a parameter's name starts with; none: every one
    const char* title = nullptr;               // nullptr: the category's own
    bool named = false;
    const char* titled_as = nullptr;           // the category whose title the row shows instead of its own
};
const StageWords kStageWords[] = {
    {"linked_structure", {"scale"}, "", true},
    {"cell", {}, nullptr, false},
    {"instrument", {}, "", true},
    {"background", {}, nullptr, false},
    {"instrument_profile", {"broad_"}, "Peak broadening", true},
    {"peak_profile", {"broad_"}, "Peak broadening", true},
    {"peak_profile", {"mixing_"}, "Peak mixing", true},
    {"instrument_profile", {"asym_", "rise_", "decay_"}, "Peak asymmetry", true},
    {"peak_profile", {"asym_", "rise_", "decay_"}, "Peak asymmetry", true},
    {"absorption", {}, nullptr, false},
    {"extinction", {}, nullptr, false},
    {"atom_site", {"fract_"}, "Atomic coordinates", false},
    {"atom_site", {"occupancy"}, "Atomic occupancies", false},
    {"atom_site", {"adp_"}, nullptr, false, "atom_site_aniso"},
    {"atom_site_aniso", {}, nullptr, false},
};

// A step by its id.
const std::map<std::string, const char*, std::less<>>& stage_ids() {
    static const std::map<std::string, const char*, std::less<>> known{
        {"first_fit", "All selected parameters at once"},
        {"profile.cell", "Cell, background and peak widths"},
        {"profile.widths", "Size and strain"},
        {"profile.shape", "Peak shape"},
        {"profile.pulse", "Rise and decay"},
        {"structure.scale", "Scale and background"},
        {"structure.coordinates", "Atomic coordinates"},
        {"structure.effects", "Corrections"},
        {"structure.displacements", "Atomic displacements"},
        {"everything", "All parameters at once"},
        {"weak_terms", "Weakly determined parameters"},
        {"physical_values", "Physical values only"},
        // Steps of earlier versions, which only their saved reports name.
        {"profile", "Peak shape"},
        {"asymmetry", "Peak asymmetry"},
        {"asymmetry_release", "Peak asymmetry"},
        {"coordinates", "Atomic coordinates"},
        {"closing", "Remaining parameters"},
        {"reintroduction", "Held parameters"},
        {"plateau", "All kept parameters"},
        {"refit", "All kept parameters, again"},
        {"one_fit", "All parameters at once"},
    };
    return known;
}

// The rules and reasons.
const std::map<std::string, const char*, std::less<>>& rule_words() {
    static const std::map<std::string, const char*, std::less<>> known{
        {"undetermined", "not determined by the data"},
        {"negative", "fitted below zero"},
        {"not_lower", "did not lower χ²"},
        {"objective_rose", "χ² rose"},
        {"correlated", "strongly correlated"},
        {"correlation", "strongly correlated"},
        {"correlation_after_retry", "still strongly correlated after a retry"},
        {"scale", "scale not above zero"},
        {"adp_iso", "atomic displacement below zero"},
        {"adp_tensor", "displacement tensor not positive definite"},
        {"coordinate", "far from its start and not told by the data"},
        {"occupancy", "occupancy outside 0 to 1"},
        {"extinction", "extinction below zero"},
        {"cell", "cell not possible"},
        {"width", "peak width not above zero"},
        {"width_gauss", "peak width not above zero"},
        {"non_finite", "not a number"},
        {"non_finite_objective", "χ² is not a number"},
        {"component_degraded", "this dataset fits worse"},
        {"component_metric", "this dataset's agreement could not be compared"},
        {"objective", "χ² could not be compared"},
        {"cell_anchor", "this dataset's cell could not be checked"},
        {"missing_covariance", "the uncertainties could not be calculated"},
        {"engine_refusal", "the fit could not run"},
        {"max_iterations", "stopped at the iteration limit"},
        {"not_converged", "did not converge"},
        {"cancelled", "stopped"},
        {"no_remaining_subset", "nothing left to fit"},
        {"nothing_to_fit", "nothing left to fit"},
        {"no_eligible_parameter", "no parameter to fit"},
        {"fitted_population_changed", "the fitted points changed"},
        {"mixed_site_relation_refused", "the constraint of the shared site could not be set"},
        {"fcj_relation_refused", "the constraint of the peak asymmetry could not be set"},
        {"magnetic_scale_relation_refused", "the constraint of the magnetic scale could not be set"},
        {"magnetic_scale_relation_alone", "stays as it is: there is nothing to fit"},
        {"magnetic_scale_relation_leader", "held: the scale of its nuclear phase is not above zero"},
        {"magnetic_scale_relation_dearer", "held: following the nuclear phase makes the agreement worse by more than 2 %"},
        {"magnetic_scale_relation_unknown", "held: the agreement with and without following the nuclear phase could not be compared"},
        {"magnetic_scale_relation_unchecked", "follows the scale of its nuclear phase if χ² after setting the tie is no more than 2 % higher than at the start in any dataset, else it stays as it is"},
        {"no_tie", "no constraint to release"},
        {"same_selection", "the same parameters as before"},
        {"user_fixed", "fixed by the user"},
        {"no_anchor", "needs a fixed cell or another dataset"},
        {"user_apertures", "both apertures are given"},
        {"difference_pattern", "not fitted with a difference pattern"},
        {"no_parent_phase", "held with its moments: no single nuclear phase has its parent space group"},
        {"no_data", "not fitted: no data in the fitted range"},
        {"dense_background", "not fitted: more than one background point for ten data points"},
        {"not_planned", "not part of Auto fit"},
        {"unsupported_fit_kind", "this kind of fit is not supported"},
        {"first_fit", "one fit of everything selected was enough"},
        {"everything", "one fit of everything ended it"},
        {"groups", "fitted group by group: the fit of everything at once was undone"},
        {"ticked_groups", "fitted group by group: the fit of everything selected at once was undone"},
        {"too_many_fits", "Auto fit had reached its limit of fits"},
        {"only_suggested", "improves the fit: check whether your sample has it"},
        {"too_many_iterations", "stopped: it took more iterations than it may"},
        {"phase_not_seen", "the data do not show this phase"},
        {"no_structure", "no structure to fit"},
        {"widths_from_instrument_file", "none to fit: the peak widths stay those of the instrument file"},
        {"higher_end", "the other fit of the same parameters ended lower"},
        {"mixing_outside", "the pseudo-Voigt mixing is outside 0 to 1"},
        {"group_split", "tried again in two parts"},
        {"phase_scales", "scales and background alone, to see which phases are there"},
        {"scales_first", "scales alone, to begin from"},
        {"no_real_improvement", "no real improvement: off again"},
        {"value_not_physical", "value not physical: off again"},
        {"no_sign", "not tried: nothing points to it"},
        {"modes_keep_it", "fixed by the parent space group of the magnetic modes"},
    };
    return known;
}

// ---- Text -----------------------------------------------------------------------------------------

std::string joined(const std::vector<std::string>& parts, std::string_view separator = ", ") {
    std::string text;
    for (const auto& part : parts) text.append(text.empty() ? "" : separator).append(part);
    return text;
}
// "a, b and c"
std::string listed(const std::vector<std::string>& parts) {
    std::string text;
    for (std::size_t i = 0; i < parts.size(); ++i) text.append(i == 0 ? "" : i + 1 == parts.size() ? " and " : ", ").append(parts[i]);
    return text;
}
// A list in a sentence names at most three.
std::string listed_short(const std::vector<std::string>& parts) {
    if (parts.size() <= 3) return listed(parts);
    return parts[0] + ", " + parts[1] + " and " + std::to_string(parts.size() - 2) + " more";
}
void add_once(std::vector<std::string>& to, std::string text) {
    if (std::ranges::find(to, text) == to.end()) to.push_back(std::move(text));
}
bool ascii_lower(char c) { return c >= 'a' && c <= 'z'; }
void capital(std::string& text) {
    if (!text.empty() && ascii_lower(text[0])) text[0] = static_cast<char>(text[0] - 'a' + 'A');
}
std::string spaced(std::string text) {
    std::ranges::replace(text, '_', ' ');
    return text;
}
std::vector<std::string> split(std::string_view text, std::string_view separator) {
    std::vector<std::string> parts;
    while (!text.empty()) {
        const auto at = text.find(separator);
        if (at != 0) parts.emplace_back(text.substr(0, at));
        if (at == std::string_view::npos) break;
        text.remove_prefix(at + separator.size());
    }
    return parts;
}
bool word(std::string_view text) {
    return !text.empty() && std::ranges::all_of(text, [](unsigned char c) { return std::isalnum(c) != 0 || c == '_'; });
}
// "….category[row].name"
struct PathParts {
    std::string category, row, name;
};
PathParts parts_of(std::string_view path) {
    const auto dot = path.rfind('.');
    if (dot == std::string_view::npos || !word(path.substr(dot + 1))) return {};
    PathParts parts;
    parts.name = path.substr(dot + 1);
    auto before = path.substr(0, dot);
    if (before.ends_with(']')) {
        const auto open = before.rfind('[');
        if (open == std::string_view::npos) return {};
        parts.row = before.substr(open + 1, before.size() - open - 2);
        before = before.substr(0, open);
    }
    parts.category = before.substr(before.rfind('.') == std::string_view::npos ? 0 : before.rfind('.') + 1);
    if (!word(parts.category)) return {};
    if (parts.category == "atom_sites" || parts.category == "linked_structures") parts.category.pop_back();
    return parts;
}
std::string label_or_name(const std::string& category, const std::string& name) {
    try {
        return label(category + "." + name);
    } catch (const std::exception&) {
        return spaced(name);
    }
}
std::string chi_text(double value) { return shown_text("fit_result.reduced_chi_square", value); }
std::string value_text(const Project& project, double value, const std::optional<double>& su) {
    std::string text = su && std::isfinite(*su) && *su > 0 ? value_su_text(value, *su, project.su_rule) : undetermined_text(value);
    if (text.starts_with('-')) text.replace(0, 1, "\u2212");  // the minus sign, as in the app's tables
    return text;
}

}  // namespace

// ---- Names ---------------------------------------------------------------------------------------

std::vector<FitTerm> fit_terms(const Project& project, const ShortName& short_name) {
    std::vector<FitTerm> terms;
    std::unordered_map<const Parameter*, const char*> symbols;
    for (const auto& structure : project.structures)
        for (const auto& atom : structure->atom_sites)
            symbols.emplace(&atom->adp_iso, std::string(atom->adp_type).starts_with("U") ? "U" : "B");
    std::unordered_map<const Parameter*, std::string> places;
    std::unordered_map<const Parameter*, double> positions;
    for (const auto& experiment : project.experiments) {
        const std::string units = experiment->data && !experiment->data->two_theta.has_value() ? " µs" : "°";
        for (const auto& point : experiment->background) {
            places.emplace(&point->intensity, "background point at " + sentence_text(point->position.get()) + units);
            positions.emplace(&point->intensity, point->position.get());
        }
        for (const auto& one : experiment->background_terms) places.emplace(&one->coef, "background term " + one->id.value());
    }
    for (const ParameterEntry& entry : parameter_entries(const_cast<Project&>(project))) {  // only read
        if (!entry.parameter) continue;
        // A size or strain coefficient is known by its basis label, S400, as in every table.
        std::string shown = !entry.coefficient_label.empty() ? entry.coefficient_label : short_name ? short_name(*entry.parameter) : std::string();
        if (shown.empty()) shown = label_or_name(entry.category, entry.name);
        terms.push_back({entry.path, entry.category, entry.name, std::move(shown), entry.row_label, entry.block_name, entry.block_kind == "experiment", {}});
        if (const auto symbol = symbols.find(entry.parameter); symbol != symbols.end()) terms.back().symbol = symbol->second;
        if (const auto place = places.find(entry.parameter); place != places.end()) terms.back().place = place->second;
        if (const auto at = positions.find(entry.parameter); at != positions.end()) terms.back().position = at->second;
    }
    return terms;
}

FitTerm FitWords::term(const std::string& path) const {
    if (const auto found = std::ranges::find(terms_, path, &FitTerm::path); found != terms_.end()) return *found;
    const PathParts parts = parts_of(path);
    if (parts.category.empty()) return {};
    return {path, parts.category, parts.name, label_or_name(parts.category, parts.name), parts.row, {}, false, {}};
}

std::string FitWords::item(const std::string& path) const {
    const FitTerm one = term(path);
    if (one.category.empty()) return path;
    std::vector<std::string> parts;
    std::set<std::string_view> blocks;
    for (const auto& other : terms_)
        if (other.experiment == one.experiment) blocks.insert(other.block);
    if (blocks.size() > 1 && !one.block.empty()) parts.push_back(one.block);
    if (!one.row.empty()) parts.push_back(one.row);
    if (!one.shown.empty()) parts.push_back(one.shown);
    return joined(parts, " ");
}

std::string FitWords::items(const std::vector<std::string>& paths) const {
    std::vector<std::string> names;
    for (const auto& path : paths) add_once(names, item(path));
    return joined(names);
}

std::string FitWords::weak(const FitSequenceStageOutcome& note, bool single_crystal) const {
    const char* factor = "fit_result.prof_wr_factor";
    const std::string form = single_crystal ? token(SampleFormEnum::SINGLE_CRYSTAL) : std::string();
    std::string text = items(note.tried) + " (χ² ";
    if (std::isfinite(note.chi_square_before)) text += chi_text(note.chi_square_before) + " without, ";
    text += chi_text(note.chi_square_after) + " with";
    if (note.rwp) text += ", " + label(factor, form) + " " + shown_text(factor, *note.rwp, form) + " " + units_label(factor, form);
    if (!note.reason.empty()) text += "; without: " + reason(note.reason);
    return text + ")";
}

std::string FitWords::in_sentence(const std::string& path) const {
    const FitTerm one = term(path);
    if (one.category.empty()) return path;
    std::string text = one.symbol.empty() ? one.shown : one.symbol;
    // A letter alone says little: "peak broadening γ₀".
    if (one.experiment && one.row.empty())
        if (auto with_group = group({path}, false); with_group.find(one.shown) != std::string::npos) text = std::move(with_group);
    if (!one.place.empty()) text = one.place;
    else if (!one.row.empty()) text += " of " + one.row;
    std::set<std::string_view> blocks;
    for (const auto& other : terms_)
        if (other.experiment == one.experiment) blocks.insert(other.block);
    if (blocks.size() > 1 && !one.block.empty()) text += " in " + one.block;
    return text;
}

// ---- Steps in words ------------------------------------------------------------------------------

std::string FitWords::group(const std::vector<std::string>& paths, bool sentence) const {
    struct Part {
        std::size_t order = 0;
        std::string title;
        bool named = true;
        std::vector<std::string> names;
    };
    std::vector<Part> parts;
    for (const auto& path : paths) {
        const FitTerm one = term(path);
        if (one.category.empty()) continue;
        const auto row = std::ranges::find_if(kStageWords, [&](const auto& words) {
            return one.category == words.category &&
                   (words.terms.size() == 0 || std::ranges::any_of(words.terms, [&](const char* start) { return one.name.starts_with(start); }));
        });
        const bool known = row != std::end(kStageWords);
        const std::string title = known && row->title ? row->title : category_label(known && row->titled_as ? row->titled_as : one.category);
        const auto order = static_cast<std::size_t>(row - std::begin(kStageWords));
        // Two rows of one title, such as the widths of the instrument and of the profile, are one group.
        auto part = std::ranges::find_if(parts, [&](const auto& other) { return other.title == title && (!title.empty() || other.order == order); });
        if (part == parts.end()) part = parts.insert(parts.end(), Part{order, title, !known || row->named, {}});
        add_once(part->names, one.shown);
    }
    std::ranges::stable_sort(parts, {}, &Part::order);
    std::vector<std::string> shown;
    for (const auto& part : parts) {
        // A long list of terms says less than its group.
        const std::string names = part.named && (part.title.empty() || part.names.size() <= 4) ? joined(part.names) : std::string();
        std::string text = part.title.empty() ? names : names.empty() ? part.title : part.title + " " + names;
        if (text.empty()) continue;
        // A capital first when it begins a name, and small ones after it but for a name such as TOF.
        if (sentence && shown.empty()) capital(text);
        else if (text.size() > 1 && ascii_lower(text[1]) && text[0] >= 'A' && text[0] <= 'Z') text[0] = static_cast<char>(text[0] - 'A' + 'a');
        shown.push_back(std::move(text));
    }
    return joined(shown);
}

std::string FitWords::stage_id(std::string id) {
    std::string key = id;
    std::ranges::replace(key, ' ', '_');
    if (const auto found = stage_ids().find(key); found != stage_ids().end()) return found->second;
    // Steps named by what the dictionary already names.
    if (key == "structure.moments") return category_label("atom_site_moment");
    if (key.starts_with("effect.")) return category_label(key.substr(7));
    // The same for steps of earlier versions.
    if (key == "adp") return category_label("atom_site_aniso");
    if (key == "magnetic") return category_label("atom_site_moment");
    if (key == "wavelength_ratio") return label("instrument.setup_wavelength_2_to_1_ratio");
    id = spaced(std::move(id));
    capital(id);
    return id;
}

std::string FitWords::stage(const std::string& id, const std::vector<std::string>& added) const {
    std::string text;
    // The last three are steps of earlier versions.
    const bool whole = id == "first_fit" || id == "everything" || id == "one_fit" || id == "plateau" || id == "refit";
    if (!whole) text = group(added, true);
    return text.empty() ? stage_id(id) : text;
}

std::string FitWords::rule(std::string token) {
    // What went before the reason itself, and a held parameter's step.
    for (const std::string_view lead : {"reduced_set_failed:", "check_failed:", "check_unavailable:", "physical_check:"})
        if (token.starts_with(lead)) token.erase(0, lead.size());
    const auto text = [](const std::string& key) {
        const auto found = rule_words().find(key);
        return found == rule_words().end() ? std::string() : std::string(found->second);
    };
    if (auto whole = text(token); !whole.empty()) return whole;
    const auto colon = token.find(':');
    const std::string head = token.substr(0, colon);
    std::string rest = colon == std::string::npos ? std::string() : token.substr(colon + 1);
    while (rest.starts_with(' ')) rest.erase(0, 1);
    // not_converged:max_iterations, calibration:no_anchor
    if (auto inner = text(rest); !inner.empty()) return inner;
    if (auto said = text(head); !said.empty() && !rest.empty()) {
        if (head == "not_converged") return said;
        if (head == "engine_refusal") return said + ": " + rest;
        // An atom by its label, a dataset or a structure by its name.
        if (rest.ends_with(']') && rest.rfind('[') != std::string::npos) rest = rest.substr(rest.rfind('[') + 1, rest.size() - rest.rfind('[') - 2);
        return rest + ": " + said;
    }
    return spaced(std::move(token));
}

std::string FitWords::held(const std::string& path, const std::string& reason, const std::string& otherwise) const {
    if (!zero_offset_path(path)) return item(path);
    std::string why = otherwise;
    for (const auto& clause : split(reason, "; ")) {
        const auto at = clause.find(":" + path.substr(0, path.find('[')));
        if (at == std::string::npos) continue;
        const std::string token = clause.substr(0, at);
        const auto paths = split(std::string_view(clause).substr(at + 1), " ");
        // Of two that cannot be told apart the offset, then the other one.
        const bool pair = token.ends_with("correlated");
        if (pair ? paths.front() != path : std::ranges::find(paths, path) == paths.end()) continue;
        why = rule(token) + (pair && paths.size() > 1 ? " with " + item(paths[1]) : std::string());
        break;
    }
    return why.empty() ? item(path) : item(path) + " (" + why + ")";
}

std::string FitWords::reason(const std::string& reason) const {
    std::vector<std::pair<std::string, std::vector<std::string>>> parts;
    for (const auto& clause : split(reason, "; ")) {
        std::string token = clause;
        std::vector<std::string> names;
        for (auto colon = clause.find(':'); colon != std::string::npos && names.empty(); colon = clause.find(':', colon + 1)) {
            for (const auto& path : split(std::string_view(clause).substr(colon + 1), " ")) {
                // Its last part is a parameter's; an atom's or a dataset's own rule is said by `rule`.
                const bool ours = path.starts_with("structure") || path.starts_with("experiment");
                if (!ours || path.ends_with(']') || parts_of(path).name.empty()) break;
                names.push_back(item(path));
            }
            if (!names.empty()) token = clause.substr(0, colon);
        }
        const std::string text = rule(token);
        const auto same = std::ranges::find_if(parts, [&](const auto& part) { return part.first == text; });
        if (same == parts.end()) parts.emplace_back(text, names);
        else for (const auto& name : names) add_once(same->second, name);
    }
    std::vector<std::string> shown;
    shown.reserve(parts.size());
    for (const auto& [text, names] : parts) shown.push_back(names.empty() ? text : joined(names) + ": " + text);
    return joined(shown, "; ");
}

// ---- The notes -----------------------------------------------------------------------------------

std::string FitNotes::more() const {
    return notes.size() > shown() ? "and " + std::to_string(notes.size() - shown()) + " more" : std::string();
}

std::string fit_notes_text(const FitNotes& notes) {
    std::string text;
    for (std::size_t i = 0; i < notes.shown(); ++i) text += notes.notes[i].title + ": " + notes.notes[i].text + "\n";
    if (const auto more = notes.more(); !more.empty()) text += more + "\n";
    return text;
}

namespace {

// What the notes are made from.
struct Notes {
    const Project& project;
    Project& read;  // the same: the walks that only read take it without const
    const FitSequenceReport* sequence = nullptr;
    FitWords words;
    std::vector<ParameterEntry> entries;
    std::set<std::string> varied;
    std::vector<FitNote> found;

    void add(const NoteKind& kind, std::string text, std::vector<std::string> paths, std::string title = {}) {
        found.push_back({kind.id, title.empty() ? kind.title : std::move(title), std::move(text), kind.serious, std::move(paths)});
    }
    const ParameterEntry* entry(const std::string& path) const {
        const auto at = std::ranges::find_if(entries, [&](const auto& one) { return one.path == path || edi_name_of(one) == path; });
        return at == entries.end() ? nullptr : &*at;
    }
    std::optional<double> su(const ParameterEntry& one) const { return one.parameter->uncertainty.get().number(); }
    // "B of Si and O1"
    std::string displacement(const ParameterEntry& one, const std::vector<std::string>& atoms) const {
        if (atoms.size() <= 1) return words.in_sentence(one.path);
        std::string text = words.term(one.path).symbol + " of " + listed_short(atoms);
        if (project.structures.size() > 1) text += " in " + one.block_name;
        return text;
    }
};

// Whether the user holds a value: neither fitted nor held by the run, nor set by a constraint.
bool users_own(const Notes& at, const ParameterEntry& one) {
    if (!at.sequence || one.parameter->dependence == Dependence::Constrained) return false;
    return !at.varied.contains(one.path) && !at.varied.contains(edi_name_of(one)) &&
           std::ranges::none_of(at.sequence->held, [&](const auto& row) { return row.path == one.path; });
}

void add_not_physical(Notes& at, const JudgedWidths* widths) {
    std::set<std::string> told;
    // Atoms that follow one value are one note.
    std::set<std::string> judged = at.varied;
    if (at.sequence)
        for (const auto& row : at.sequence->held) judged.insert(row.path);
    for (const FitValueWarning& row : negative_displacements(at.read, judged, false)) {
        const auto* one = at.entry(row.path);
        if (!one || users_own(at, *one)) continue;
        at.add(kNotPhysical, at.displacement(*one, row.atoms) + " is " + value_text(at.project, row.value, row.su) + "." + displacement_reason(row.value, row.su), row.paths);
        told.insert(row.paths.begin(), row.paths.end());
    }
    for (const std::string& failure : fit_value_failures(at.read)) {
        const auto colon = failure.find(':');
        const std::string check = failure.substr(0, colon), path = failure.substr(colon + 1);
        const auto* one = at.entry(path);
        const auto why = std::ranges::find_if(kOutside, [&](const auto& row) { return row.first == check; });
        if (!one || why == kOutside.end() || told.contains(path) || users_own(at, *one)) continue;
        const double number = one->parameter->value.get();
        std::string value = check == "non_finite" ? std::string(why->second) : "is " + value_text(at.project, number, at.su(*one));
        // One a constraint sets is said as a fitted one above.
        if (check == "adp_iso") value += "." + displacement_reason(number, at.su(*one));
        else value += (check == "non_finite" ? "" : std::string(", but ") + why->second) + ".";
        at.add(kNotPhysical, check == "non_finite" ? at.words.in_sentence(path) + ": " + value : at.words.in_sentence(path) + " " + value, {path});
        told.insert(path);
    }
    for (const std::string& width : fit_width_check(at.read, at.varied, widths)) {
        const auto colon = width.find(':');
        const std::string kind = width.substr(0, colon);
        if (kind != "width_gauss" && kind != "width_lorentz" && kind != "width") continue;
        std::string bank, phase;
        std::vector<std::string> names, paths;
        for (const auto& word_of : split(std::string_view(width).substr(colon + 1), " ")) {
            if (word_of.starts_with("bank:")) bank = word_of.substr(5);
            else if (word_of.starts_with("phase:")) phase = word_of.substr(6);
            else if (at.entry(word_of)) {
                add_once(names, at.words.term(word_of).shown);
                paths.push_back(word_of);
            }
        }
        std::string text = kind == "width_gauss" ? "the Gaussian peak width" : kind == "width_lorentz" ? "the Lorentzian peak width" : "a peak width";
        if (at.project.experiments.size() > 1 && !bank.empty()) text += " of " + bank;
        if (at.project.structures.size() > 1 && !phase.empty()) text += " for " + phase;
        text += " is not above zero everywhere in the fitted range";
        at.add(kNotPhysical, text + (names.empty() ? "." : ". Look at " + listed_short(names) + "."), std::move(paths));
    }
    for (const auto& warning : adp_definiteness_warnings(at.project))
        for (const auto& structure : at.project.structures)
            for (const auto& tensor : structure->atom_site_aniso)
                if (&*tensor == warning.tensor)
                    at.add(kNotPhysical, "the displacement tensor of " + std::string(tensor->id.value()) + (at.project.structures.size() > 1 ? " in " + std::string(structure->name.value()) : std::string()) + " is not positive." + kDisplacementMissing, {});
    if (at.sequence)
        for (const auto& warning : at.sequence->warnings)
            if (warning.kind == "mixing_outside")
                at.add(kNotPhysical, "the pseudo-Voigt mixing" + (at.project.experiments.size() > 1 && at.entry(warning.path) ? " of " + at.entry(warning.path)->block_name : std::string()) + " is " + display_text("peak_profile.mixing_eta_0", warning.value) + ", outside 0 to 1.", {warning.path});
}

void add_held(Notes& at) {
    if (!at.sequence) return;
    for (const auto& row : at.sequence->held) {
        if (!row.fitted) continue;
        const auto* one = at.entry(row.path);
        const std::string name = at.words.in_sentence(row.path), would_be = value_text(at.project, *row.fitted, row.fitted_su);
        if (row.rule == "physical_check:width_gauss" && row.value != 0) {
            // Held where the smallest width is just above zero, so not at 0.
            at.add(kHeld, name + ", so that every peak width stays above zero.", {row.path}, "Held just above its limit");
            continue;
        }
        if (row.value != 0 && row.value != 1) continue;
        if (one && one->parameter->value.get() != row.value) continue;  // changed since the fit
        const bool displacement = one && one->category == "atom_site" && one->name == "adp_iso";
        std::string text = name;
        text.append(", it would be ").append(would_be).append(".");
        if (displacement) text += displacement_reason(*row.fitted, row.fitted_su);
        at.add(kHeld, text, {row.path}, row.value == 1 ? "Held at 1" : "");
    }
}

void add_not_determined(Notes& at, const ShortName& short_name) {
    std::vector<std::string> names, paths;
    const auto marks = su_marks(at.project);
    const auto take = [&](const ParameterEntry& one) {
        if (std::ranges::find(paths, one.path) != paths.end()) return;
        paths.push_back(one.path);
        add_once(names, at.words.in_sentence(one.path));
    };
    for (const auto& one : at.entries)
        if (const auto mark = marks.find(one.parameter); mark != marks.end() && mark->second.poorly_determined) take(one);
    if (paths.size() == 1) at.add(kNotDetermined, "the uncertainty of " + names[0] + " is larger than its value.", paths);
    else if (paths.size() <= 3 && !paths.empty()) at.add(kNotDetermined, "the uncertainties of " + listed(names) + " are larger than their values.", paths);
    else if (!paths.empty()) at.add(kNotDetermined, "the uncertainty of " + std::to_string(paths.size()) + " parameters is larger than their value.", paths);
    // Those without an uncertainty. Where the fit's rank shows why, as many as it leaves open must be fixed.
    const UndeterminedNames without = undetermined_names(at.project, [&](const Parameter& one) {
        std::string shown = short_name ? short_name(one) : std::string();
        return !shown.empty() || !one.spec ? shown : label_or_name(one.spec->category, one.spec->name);
    });
    for (const std::string& note : rank_notes(without, at.project.fit_result.rank_deficiency)) at.add(kNotDetermined, note, {});
    if (!without.others.empty()) at.add(kNotDetermined, "the fit gave no uncertainty for " + listed_short(without.others) + ".", {});
}

// Moments typed so small that the fit started them anew. A start at exactly 0 is only in the report.
void add_start(Notes& at) {
    for (const std::string& moved : at.project.fit_result.start_adjustments)
        if (moved.find(" moments from (") != std::string::npos)
            at.add(kStart, moved + ", as the data could not tell them from zero.", {});
}

}  // namespace

FitNotes fit_notes(const Project& project, const FitSequenceReport* sequence, const ShortName& short_name,
                   const JudgedWidths* widths) {
    // A run that kept no fit, as it only added a tie or was undone, left the record of an earlier one: what it tells itself is
    // in its report and steps.
    if (sequence && (sequence->project_restored || !sequence->result)) return {};
    // A scan's values here are its start values, and each dataset has its own.
    if (recorded_fit(project).of != FitReading::Of::own_values) return {};
    Project& read = const_cast<Project&>(project);  // only read
    Notes at{project, read, sequence, FitWords(fit_terms(project, short_name)), parameter_entries(read), varied_by_fit(read), {}};
    if (sequence)
        for (const auto& row : sequence->parameters) at.varied.insert(row.path);
    add_not_physical(at, widths);
    add_held(at);
    add_not_determined(at, short_name);
    add_start(at);
    std::ranges::stable_sort(at.found, [](const auto& a, const auto& b) { return a.serious && !b.serious; });
    return {std::move(at.found)};
}

// ---- The steps -----------------------------------------------------------------------------------

std::vector<FitStep> fit_steps(const Project& project, const FitSequenceReport& report, const ShortName& short_name) {
    const FitWords words(fit_terms(project, short_name));
    std::vector<FitStep> steps;
    for (const auto* stage : report.in_order()) {
        if (stage->kept_weak && !steps.empty()) {
            auto& reason = steps.back().reason;
            reason += (reason.empty() ? "Weak, but needed: " : "; weak, but needed: ") + words.weak(*stage, report.single_crystal());
        }
        if (!stage->is_step()) continue;
        FitStep step;
        step.number = static_cast<int>(steps.size()) + 1;
        const bool kept = stage->status == "accepted" || stage->status == "reduced";
        step.mark = kept ? "kept" : "taken_back";
        step.text = words.stage(stage->name, stage->added.empty() ? stage->tried : stage->added);
        if (stage->name.starts_with("effect.")) step.text = FitWords::stage_id(stage->name) + ", tried";
        // Everything is fitted a second time from the start; with ticked boxes the scales go first then.
        const bool after_first = std::ranges::any_of(report.stages, [&](const auto& other) { return &other != stage && other.name == "first_fit" && other.part != 2; });
        const bool again = ((stage->name == "first_fit" || stage->name == "everything") && stage->part == 2) || (stage->name == "structure.scale" && after_first && steps.size() == 1);
        if (again) step.text = stage->name == "structure.scale" ? "Second attempt, scales first" : after_first ? "Second attempt, then everything" : "Second attempt from the start";
        // The same step again: another axis of a preferred orientation, else another attempt.
        const auto same = std::ranges::count_if(steps, [&](const auto& other) { return other.text == step.text || other.text.starts_with(step.text + ", another ") || other.text.starts_with(step.text + ", second "); });
        if (same > 0 && !again) step.text += stage->name == "effect.preferred_orientation" ? ", another axis" : same == 1 ? ", second attempt" : ", another attempt";
        if (std::isfinite(stage->chi_square_after)) {
            step.chi_square = chi_text(stage->chi_square_after);
            if (steps.empty() && kept && std::isfinite(stage->chi_square_before)) step.chi_square = chi_text(stage->chi_square_before) + " → " + step.chi_square;
        } else step.chi_square = "–";
        if (kept && stage->name == "physical_values") {
            step.mark = "held";
            std::vector<std::string> names, values;
            bool zero = true;
            for (const auto& row : report.held) {
                if (!row.fitted || std::ranges::find(stage->retry_removed, row.path) == stage->retry_removed.end()) continue;
                names.push_back(words.in_sentence(row.path));
                values.push_back(value_text(project, *row.fitted, row.fitted_su));
                zero = zero && row.value == 0;
            }
            if (!names.empty()) {
                step.text = listed_short(names) + (zero ? " held at 0" : names.size() == 1 ? " held at its limit" : " held at their limits");
                step.reason = names.size() == 1 ? "It would be " + values[0] : names.size() <= 3 ? "They would be " + listed(values) : std::string();
            }
        } else if (kept) {
            if (!stage->retry_removed.empty()) {
                std::vector<std::string> names;
                std::size_t points = 0;
                for (const auto& path : stage->retry_removed)
                    if (words.term(path).category == "background") ++points;
                    else {
                        const auto row = std::ranges::find(report.held, path, &FitSequenceHeld::path);
                        add_once(names, words.held(path, stage->reason, row == report.held.end() ? std::string() : FitWords::rule(row->rule)));
                    }
                if (points > 0) names.push_back(points == 1 ? std::string("1 background point") : std::to_string(points) + " background points");
                step.reason = "Held: " + listed_short(names);
            }
        } else {
            step.reason = stage->reason.ends_with("higher_end") ? "not better, not used" : words.reason(stage->reason);
            if (stage->effect_off == "uncertain") step.reason = "not determined well enough: off again";
            else if (stage->effect_off == "small") step.reason = "too small to matter: off again";
            else if (stage->effect_off == "below_zero") step.reason = "a displacement stays below zero with it: off again";
            capital(step.reason);
        }
        steps.push_back(std::move(step));
    }
    // Every step is without an offset the user holds: the first one names it.
    if (!steps.empty())
        for (const auto& row : report.held)
            if (zero_offset_path(row.path) && row.rule.ends_with(":user_fixed")) {
                std::string text = "held: " + words.item(row.path) + " (" + FitWords::rule(row.rule) + ")";
                auto& reason = steps.front().reason;
                if (reason.empty()) capital(text);
                else reason += "; ";
                reason += text;
            }
    return steps;
}

}  // namespace edi
