// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_SHARING_HPP
#define EDI_SHARING_HPP

#include <functional>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "edi/model.hpp"

namespace edi {

/// ADR-0087: the experiments a switch ties together, the leader first: the members of the experiment set the
/// experiment belongs to, its template leading, or every experiment of the project, the first leading, when it
/// belongs to none. Throws std::invalid_argument for an experiment the project does not hold.
std::vector<std::string> sharing_scope(const Project& project, const std::string& experiment);

/// "Same for all experiments": whether every other experiment of `experiment`'s scope follows the leader's
/// parameter `path` (a unique name without its datablock, `instrument_profile.broad_gauss_sigma_2`) through the alias and
/// constraint rows the switch writes, in that form.
bool shared_across_experiments(const Project& project, const std::string& experiment, const std::string& path);

/// Turns the switch on: for every other member an alias for its parameter, an alias for the leader's, and the
/// constraint `<member alias> = <leader alias>`; ids `same_<experiment>_<path>` with the path's dots as
/// underscores, a numeric suffix when taken. Refuses, writing nothing, when a member has no such parameter.
void share_across_experiments(Project& project, const std::string& experiment, const std::string& path);

/// Turns it off: removes exactly the rows the switch wrote for `path` in the scope.
void unshare_across_experiments(Project& project, const std::string& experiment, const std::string& path);

/// "Phase ratios shared": whether every other member's linked scales follow the leader's ratios, for each
/// structure `p` other than the reference `r`: `s(e,p) = s(e,r) * s(a,p) / s(a,r)`.
bool phase_ratios_shared(const Project& project, const std::string& experiment);

/// Turns the phase-ratio switch on or off. The reference is the leader's first enabled linked structure whose
/// scale is not zero. Refuses, writing nothing, when every leader scale is zero or the members link different
/// structures.
void share_phase_ratios(Project& project, const std::string& experiment, bool on);

/// ADR-0116: whether the parametric fit gives `parameter` one value for every point of the scan. False for a
/// parameter the project does not name.
bool parametric_shared(const Project& project, const Parameter& parameter);

/// ADR-0116: why `parameter` cannot be shared, empty when it can. In a joint fit (no scan declared) a parameter with no
/// copy in another experiment (a structure's, or one only one experiment holds) is already one value for all
/// experiments. Sharing never changes a user constraint: a parameter any of whose copies a constraint sets cannot be
/// shared, and the reason names that constraint.
std::string share_refusal(const Project& project, const Parameter& parameter);
/// share_refusal for every parameter and dependent the project names, from one walk of the project: a table of many
/// parameters asks once instead of once per parameter. A parameter it does not list is not named.
std::unordered_map<const Parameter*, std::string> share_refusals(const Project& project);

/// ADR-0116: each Shared group the project declares that it cannot keep, as "Shared '<name>': <reason>": a parameter
/// no longer in the project, or one sharing now refuses (share_refusal).
std::vector<std::string> shared_group_problems(const Project& project);

/// ADR-0116: shares or unshares `parameter` in the parametric fit: one value for every point, fixed or free. The free
/// flag is left as it is. Refuses (std::invalid_argument) a dependent and a parameter the project does not name.
void set_parametric_shared(Project& project, Parameter& parameter, bool shared);
/// Ends what the last fit's list says of `parameters`: they are shared or set by another rule now (ADR-0152).
void forget_fitted(Project& project, const std::vector<Parameter*>& parameters);

/// ADR-0116: shares every parameter of `parameters` in one action. The whole action is checked before anything changes
/// (edi ADR-0126): each parameter's entry rules, and every value a new group writes to its copies, together. A refusal
/// throws std::invalid_argument and nothing has changed. Returns the copies new groups take their value from, in order.
std::vector<Parameter*> share_parameters(Project& project, const std::vector<Parameter*>& parameters);

/// ADR-0116: the parameters sharing one value with `parameter`: in a joint fit (no scan declared) the same path in every
/// experiment, when shared; otherwise the parameter alone.
std::vector<Parameter*> shared_group(Project& project, Parameter& parameter);

/// The parameter `parameter`'s shared group is listed under where sharing takes effect: the one Shared was ticked on,
/// whose name the project's file and a scan's pending starts keep; null when it is not shared.
const Parameter* shared_listed(const Project& project, const Parameter& parameter);

/// The parameter that carries `parameter`'s shared group: the one a joint fit varies and the one row the Analysis page
/// shows. It is the listed one, or, while a fit leaves that one out (its phase is off), the first copy that takes part.
/// Null when it is not shared.
const Parameter* shared_leader(const Project& project, const Parameter& parameter);

/// What the table shows of a shared parameter: its shared_leader and the size of its shared_group.
struct SharedMark {
    const Parameter* leader = nullptr;
    std::size_t copies = 1;
};
/// The marks of every parametric_shared parameter: a table of many parameters asks once instead of once per parameter.
/// A parameter it does not list is not shared.
std::unordered_map<const Parameter*, SharedMark> shared_marks(const Project& project);

/// ADR-0116: one free flag per shared group: sets it on every member, one of a switched-off phase included when
/// another can be fitted. Returns false when a member is a dependent.
bool set_group_free(Project& project, Parameter& parameter, bool free);

/// ADR-0116: one value per shared group: writes it to every member through write_values.
void set_group_value(Project& project, Parameter& parameter, double value);

/// The app's value writer (edi ADR-0126): checks every write together (value_write_refusal), then assigns each under
/// its range (assign_value, which marks it supplied). A refusal throws before the first write.
void write_values(Project& project, const std::vector<std::pair<Parameter*, double>>& writes);

/// ADR-0089 point 1: the experiment parameters an enabled equality constraint ties across experiments (`<member alias> =
/// <leader alias>`, both aliases naming the same path, as "Same for all experiments" writes them), each once: its path
/// without the datablock and the leader's place in `project.experiments`.
std::vector<std::pair<std::string, std::size_t>> experiment_shared_paths(const Project& project);

/// ADR-0129: each listed group of a time-of-flight experiment's isotropic size or strain term across its
/// phases, as one fit ties it: the unique names of the members whose link takes part, the leader first. Only groups
/// with more than one such member.
std::vector<std::vector<std::string>> phase_ties(const Project& project);

/// Whether a listed name is a size or strain term shared by the phases of one experiment.
bool shared_by_phases(const Project& project, const std::string& name);

/// Each listed phase group's members whose link takes no part, mapped to the group's leader for that fit: a relation
/// reading one of them reads the leader instead. Nothing for a group no member of which takes part.
std::map<std::string, std::string> phase_redirects(const Project& project);

/// ADR-0129: a change of an experiment's links that keeps each phase's size and strain with it.
/// Appending links `link`; a phase of an experiment whose terms are shared starts at the groups' values. Retargeting
/// is a removal that keeps the link and its texture: the new structure starts with no size or strain model, as its class
/// may not allow the old one. Removing drops the phase's rows, its texture included.
/// A listed group named after a copy that goes is renamed after the next phase's copy, and an alias reading it
/// reads that copy; an alias reading any other parameter that goes refuses the change, naming it.
void append_phase(Project& project, ExperimentBase& experiment, const LinkedStructure& link);
void retarget_phase(Project& project, ExperimentBase& experiment, LinkedStructure& link, const std::string& id);
void remove_phase(Project& project, ExperimentBase& experiment, std::size_t index);
/// A change that removes `going` (a size or strain model's coefficients, say), admitted as a phase's removal is: an
/// alias reading one of them refuses, naming it, before anything changes; the returned step, run after the change,
/// drops a listed group of a parameter that went and follows renamed names.
std::function<void()> admit_parameter_removal(Project& project, const std::set<const Parameter*>& going);
/// After a phase's model stopped using the isotropic terms `left`: a shared group listed under one of them is listed
/// under the first phase that still uses the term, so those phases keep sharing it. A group no phase uses any more goes.
void leave_phase_groups(Project& project, const std::set<const Parameter*>& left);
/// The parameter that leads the shared group of the isotropic `term` among the experiment's phases other than
/// `structure`: a phase whose model starts to use the term takes its value and Free state. Null without such a group.
const Parameter* phase_group_leader(const Project& project, const ExperimentBase& experiment, const std::string& structure,
                                    Parameter SampleBroadening::*term);
/// After links were changed by other means (the Python collection): the rows of a structure no longer linked go, as a
/// removal takes them; an alias that only they held is left for the calculation to name.
void settle_phase_rows(Project& project, ExperimentBase& experiment);
/// Whether the structure id of a link, or of a row kept for one, means the structure `name`: a blank id means the
/// project's only structure (ADR-0079).
bool names_structure(const Project& project, const std::string& id, const std::string& name);
/// Admits a change that takes experiments or structures away or puts others in their place, by the names left after it;
/// `change` makes it on a copy. A joint fit's group listed under a name that goes goes on under the next experiment's copy
/// while every experiment holds it, with the aliases reading it. An alias reading any other name that goes refuses,
/// naming it, before anything changes. The returned step, run after the change, makes the shared names and aliases follow.
/// The experiment `from` read again as `to` keeps its names: they follow to the same parameters of `to`.
std::function<void()> admit_names(Project& project, const std::function<void(Project&)>& change, const std::string& from = {},
                                  const std::string& to = {});
/// The project's experiments, or structures, become `next` under admit_names. A structure an experiment links stays.
void replace_experiments(Project& project, std::vector<ItemVec<BraggPdExperiment>::Ptr> next, const std::string& from = {},
                         const std::string& to = {});
void replace_structures(Project& project, std::vector<ItemVec<Structure>::Ptr> next);
/// The structure removed with every experiment's link to it, as remove_phase removes one; an alias of its own parameters
/// refuses too.
void remove_structure(Project& project, std::size_t index);

/// After a fit: every member of each such group takes its leader's value, a phase whose link took no part included.
void equalize_phase_groups(Project& project);

/// ADR-0116, at load: a name the project does not hold, or a dependent's, is dropped; a listed parameter keeps the free
/// flag its value's spelling gives. Returns a note for each dropped name.
std::vector<std::string> settle_parametric_shared(Project& project);

}  // namespace edi

#endif  // EDI_SHARING_HPP
