// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_PROJECT_EDITOR_HPP
#define EDI_APP_PROJECT_EDITOR_HPP

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <variant>

#include "edi/background_estimate.hpp"
#include "edi/edit.hpp"
#include "edi/fittability.hpp"

namespace edi_app {

// Why the user may not edit the experiment's background points or terms: in auto mode the estimate owns them
// (ADR-0040), so the pages show them locked and a write that reaches the model anyway refuses before anything changes.
// Freeing or fixing one stays allowed. Empty in manual mode.
inline QString estimated_background_refusal(const edi::ExperimentBase& experiment) {
    return edi::background_estimate_mode(experiment) == "auto"
               ? QObject::tr("the background is estimated automatically; choose the manual estimation mode to edit it")
               : QString();
}

// A time-of-flight single crystal without reflections or a link to them. It simulates nothing: each reflection has a
// wavelength of its own, so no resolution limit stands in for them (edi ADR-0049).
inline bool awaits_reflections(const edi::ExperimentBase& experiment) {
    return experiment.reflections && experiment.reflections->size() == 0 &&
           experiment.effective_beam_mode() == edi::BeamModeEnum::TIME_OF_FLIGHT && experiment.data_path.empty() &&
           experiment.data_url.empty() && experiment.collection_id.empty();
}

// An experiment that should hold measured data and has none: no pattern, no reflections, no link to a file, scan or
// download, and no calculation range, which makes it a simulation.
inline bool lacks_measured_data(const edi::Project& project, const edi::ExperimentBase& experiment) {
    if (awaits_reflections(experiment)) return true;
    return !experiment.data && !experiment.reflections && !experiment.calculation_only && experiment.data_path.empty() &&
           experiment.data_url.empty() && experiment.collection_id.empty() && !project.sequential_fit.declared();
}

inline QStringList unmeasured_experiments(const edi::Project& project) {
    QStringList names;
    for (const auto& experiment : project.experiments)
        if (lacks_measured_data(project, *experiment)) names.append(QString::fromStdString(experiment->name.value()));
    return names;
}

// An experiment whose measured data is linked online and not downloaded yet.
inline bool awaits_download(const edi::ExperimentBase& experiment) {
    return !experiment.data && (!experiment.reflections || experiment.reflections->size() == 0) &&
           !experiment.calculation_only && (!experiment.data_url.empty() || !experiment.collection_id.empty());
}

// Why the experiments with measured data are not calculated while others lack theirs. Empty when none does, and beside
// a single crystal, whose own refusal the missing data would hide, unless one waits for its reflections.
inline QString uncalculated_notice(const edi::Project& project) {
    const auto& experiments = project.experiments;
    if (std::ranges::any_of(experiments, [](const auto& experiment) { return experiment->reflections.has_value(); }) &&
        std::ranges::none_of(experiments, [](const auto& experiment) { return awaits_reflections(*experiment); }))
        return {};
    const QStringList names = unmeasured_experiments(project);
    if (names.isEmpty()) {
        QStringList awaited;
        for (const auto& experiment : project.experiments)
            if (awaits_download(*experiment)) awaited.append(QString::fromStdString(experiment->name.value()));
        if (awaited.isEmpty()) return {};
        return QObject::tr("Not calculated until the data of %1 is downloaded").arg(awaited.join(QStringLiteral(", ")));
    }
    return (names.size() == 1 ? QObject::tr("Not calculated until %1 has measured data")
                              : QObject::tr("Not calculated until %1 have measured data"))
        .arg(names.join(QStringLiteral(", ")));
}

// What a project still being built lacks: a structure, and a link of each experiment that has none.
inline int missing_parts(const edi::Project& project) {
    int missing = project.structures.empty() ? 1 : 0;
    for (const auto& experiment : project.experiments)
        if (experiment->linked_structures.empty()) ++missing;
    return missing;
}

// Every atom's displacement type, by its structure and label.
using DisplacementTypes = std::map<std::pair<std::string, std::string>, std::string>;
inline DisplacementTypes displacement_types(const edi::Project& project) {
    DisplacementTypes types;
    for (const auto& structure : project.structures)
        for (const auto& site : structure->atom_sites)
            types[{structure->name.value(), site->id.value()}] = site->adp_type.value();
    return types;
}
// Whether an atom of both has another type now: one added, removed or renamed has not.
inline bool changed_type(const DisplacementTypes& before, const DisplacementTypes& now) {
    return std::ranges::any_of(before, [&now](const auto& atom) {
        const auto same = now.find(atom.first);
        return same != now.end() && same->second != atom.second;
    });
}

// Whether a calculation was refused only for what the project still lacks: the experiments that link a structure, and
// have the reflections they need, calculate without the others.
inline bool refused_as_incomplete(const edi::Project& project) {
    if (project.structures.empty()) return true;
    edi::Project linked(project);
    std::vector<edi::ItemVec<edi::BraggPdExperiment>::Ptr> kept;
    for (const auto& experiment : linked.experiments)
        if (!experiment->linked_structures.empty() && !awaits_reflections(*experiment)) kept.push_back(experiment);
    if (kept.size() == project.experiments.size()) return false;
    if (kept.empty()) return true;
    linked.experiments.assign(std::move(kept));
    linked.adopt_experiments();
    // Their values are applied; a relation may name an experiment left out.
    linked.constraints.clear();
    linked.aliases.clear();
    try {
        linked.calculate();
    } catch (const std::exception&) {
        return false;
    }
    return true;
}

// The same for a calculation refused with `refusal`: empty when it was refused for anything else.
inline QString uncalculated_notice(const edi::Project& project, const std::string& refusal) {
    const auto unmeasured_crystal = [&refusal](const auto& experiment) {
        return awaits_reflections(*experiment) &&
               refusal.starts_with("experiment '" + std::string(experiment->name.value()) +
                                   "': a single crystal holds no reflections");
    };
    const bool waits = refusal.starts_with("edi calculate: experiment carries no data node") ||
                       std::ranges::any_of(project.experiments, unmeasured_crystal);
    return waits ? uncalculated_notice(project) : QString();
}

// Names the experiments lacking measured data, as Messages and Fit say it. Empty when none does.
inline QString measured_data_notice(const edi::Project& project) {
    const QStringList names = unmeasured_experiments(project);
    if (names.isEmpty()) return {};
    return names.size() == 1
               ? QObject::tr("%1 has no measured data: load data to calculate or fit it").arg(names.constFirst())
               : QObject::tr("%1 have no measured data: load data to calculate or fit them")
                     .arg(names.join(QStringLiteral(", ")));
}

// Why a single fit of the shown experiment cannot run: it has no measured data and none to download, while another
// experiment has (edi ADR-0081 point 5). Empty otherwise.
inline QString unfittable_shown_notice(const edi::Project& project) {
    const auto shown = edi::single_fit_index(project);
    if (!shown) return {};
    const edi::ExperimentBase& experiment = *project.experiments[*shown];
    if (awaits_download(experiment) || (!experiment.calculation_only && !lacks_measured_data(project, experiment)))
        return {};
    return QObject::tr("%1 has no measured data: load its data, or select another experiment to fit")
        .arg(QString::fromStdString(experiment.name.value()));
}

// Some experiment of the project holds measured data; without any there is nothing to fit (edi ADR-0046).
inline bool has_measured_data(const edi::Project& project) {
    for (const auto& experiment : project.experiments) {
        if (!experiment->calculation_only) {
            return true;
        }
    }
    return false;
}

// The one door every write goes through: run a core call, then publish what it changed. The call is
// an edi::Edit (edi ADR-0020 §8): one core operation that refuses before it writes, or completes. The
// door takes no callable, so a change that writes and then throws cannot be passed to it.
// `structural` says the set of shown parameters or rows may have changed (a profile switch, an added
// row), so the pages' lists are re-derived; a plain value write only publishes differences.
class ProjectEditor {
   public:
    virtual ~ProjectEditor() = default;
    /// Why an edit was refused before it reached the project; the control that asked for it shows this.
    virtual void setLastError(const QString& /*reason*/) {}
    // Empty after an actual edit (a later presentation failure remains a held app
    // warning); nonempty only for a refusal before the core operation writes.
    // Native callers use ProjectViewModel's explicit applied/published outcome.
    virtual QString apply(const edi::Edit& change, bool structural) = 0;
    // The same for a load that replaces many values at once: the project takes one Undo step back.
    virtual QString apply_undoable(const edi::Edit& change) { return apply(change, true); }
    // The same, for a change whose new values a scan's template takes too: `to_template` makes the change there.
    virtual QString apply_undoable(const edi::Edit& change, const std::function<void(edi::Project&)>& to_template) {
        (void)to_template;
        return apply_undoable(change);
    }
    virtual QString apply_mode_edit(const edi::Edit& change, const QStringList& = {}) {
        return apply(change, true);
    }
    virtual void announce_mode_reference_change(const QStringList&) {}
    // A group change that replaced the parent space group, for Messages.
    virtual void announce_replaced_parent(const QString&) {}
    // The same closed typed writes used by genuine parameter widgets. A native
    // recorded-input scope may own their Undo without replacing widget events.
    // `text`: the value as typed, which a save writes; empty for a number nobody typed as text.
    virtual QString assign_parameter_value(edi::Parameter& parameter, double value, const std::string& text = {}) {
        return apply(edi::Edit::value(parameter, value, text), false);
    }
    struct BackgroundOutcome { bool applied = false, published = false; QString message; };
    virtual BackgroundOutcome edit_background_point(edi::ExperimentBase&, const edi::BackgroundPointInput&) {
        return {false, false, QStringLiteral("Defined background editing is unavailable for this editor")};
    }
    virtual QString rename_background_point(edi::ExperimentBase&, edi::LineSegment& point, const std::string& id) {
        return apply(edi::Edit::background_id(point, id), true);
    }
    virtual QString assign_parameter_free(edi::Parameter& parameter, bool free) {
        return apply(edi::Edit::assign(parameter.free, free).in_place(), false);
    }
    // ADR-0116: whether the parametric fit shares the parameter, and the edit that shares or unshares it.
    virtual bool parameter_shared(const edi::Parameter&) const { return false; }
    virtual const edi::Parameter* parameter_shared_leader(const edi::Parameter&) const { return nullptr; }
    // Why the parameter cannot be shared, empty when it can (edi ADR-0116).
    virtual QString parameter_share_refusal(const edi::Parameter&) const { return {}; }
    // How many values one shared value stands for: its copies in a joint fit, a scan's datasets; 0 when not shared.
    virtual int parameter_share_count(const edi::Parameter&) const { return 0; }
    virtual QString assign_parameter_shared(edi::Parameter&, bool) {
        return QStringLiteral("Sharing is unavailable for this editor");
    }
    // An edit of the declared relations (edi ADR-0024): applied as `apply` does, and recorded, so the
    // app bar's Undo restores the rows and every parameter state it changed.
    struct RelationAction {
        enum class Kind { Other, AliasAppend, AliasId, AliasParameter, ConstraintAppend, ConstraintId, ConstraintExpression, ConstraintEnabled, AliasRemove, ConstraintRemove };
        Kind kind = Kind::Other;
        const void* row = nullptr;
        QString text{};
        bool enabled = false;
        QString expression{};
    };
    struct RelationOutcome { bool applied = false, published = false; QString message; const edi::ParameterConstraint* constraint = nullptr; };
    // The row a click on Add was prepared with; null for a user's own click.
    virtual const RelationAction* prepared_append() const { return nullptr; }
    virtual RelationOutcome append_constraint(edi::Project&, edi::ParameterConstraint&&, const RelationAction&) {
        return {false, false, QStringLiteral("A constraint cannot be added in this editor")};
    }
    // Whether one control of a table is being worked by the assistant, whose edit is then made at once and not when
    // the row is left.
    virtual bool control_prepared() const { return false; }
    // A row typed into a table began or stopped waiting.
    virtual void rows_waiting_changed() {}
    // Why the last edit was refused; empty when it was made.
    virtual QString last_refusal() const { return {}; }
    virtual QString apply_relation_edit(const edi::Edit& change) = 0;
    virtual QString apply_relation_control(const edi::Edit& change, const RelationAction&) {
        return apply_relation_edit(change);
    }
    // Original creation-row controls expose finite semantic metadata, just as
    // the original alias/constraint controls do. No provider callable/edit exists.
    struct CreationAction {
        enum class Kind { ExperimentAppend, ExperimentType, ExperimentName, PeakProfile, AbsorptionType, ExtinctionType, MosaicDistribution, CutoffFwhm, DatasetWeight, ExclusionAppend, ExclusionStart, ExclusionEnd, ExclusionRemove, StructureAppend, StructureName, SpaceGroupName, SpaceGroupNumber, SpaceGroupSetting, AtomAppend, AtomText, AtomRemove, AtomAdpType, PhaseAppend, PhaseRetarget, PhaseEnabled, PhaseRemove, PhaseScale, PhaseSolo };
        Kind kind{};
        const void* row = nullptr;
        QString field{}, text{};
        double number = 0;
    };
    virtual QString apply_creation_control(const edi::Edit& change, bool structural, const CreationAction&) {
        return apply(change, structural);
    }
    // An edit of a setting of the whole project (its fitting mode, its minimizer settings, its name), applied as
    // `apply` does. In a scan project it changes the template as it is: it never makes a shown dataset the template.
    virtual QString apply_setting(const edi::Edit& change) { return apply(change, false); }
    // An edit of a scan's extraction rules: a setting of the project as above, and recorded, so Undo puts the rules back.
    virtual QString apply_extract_rules(const edi::Edit& change) { return apply_setting(change); }
    // An edit the app makes of itself after another edit (a fitting mode that no longer applies).
    virtual void apply_follow_up(const std::function<void()>& edit) { edit(); }
    // An edit of a setting no calculation reads (a single crystal's observed threshold, which changes only the
    // observed counts and R(gt)): applied and published as `apply` does, but the published patterns stay current, so
    // nothing is recalculated and no chart is redrawn.
    virtual QString apply_unread(const edi::Edit& change) { return apply(change, false); }
    // Why a user may not set this parameter's value, before anything is written: empty when they may. An auto-mode
    // background's point intensities and term coefficients refuse (estimated_background_refusal).
    virtual QString value_refusal(const edi::Parameter& /*parameter*/) const { return {}; }
    // Why no parameter may be set free or fixed now: empty when they may. A project with no measured data in any
    // experiment has nothing to fit, so it refuses (edi ADR-0046).
    virtual QString free_refusal() const { return {}; }
    // The open project, for a reader of its fit record (the moments' covariance); none outside a project.
    virtual const edi::Project* currentProject() const { return nullptr; }
    // An edit of an experiment's background rows (an id, position or order, a row added or removed, the rows named):
    // refused in auto mode (estimated_background_refusal), else applied as `apply` does.
    virtual QString apply_background_edit(const edi::ExperimentBase& experiment, const edi::Edit& change,
                                          bool structural) {
        const QString refusal = estimated_background_refusal(experiment);
        return refusal.isEmpty() ? apply(change, structural) : refusal;
    }
    // A structure's calculation method (edi::Edit::calc_method): applied as `apply` does and recorded with the scale
    // starts a switch to Rietveld gives, so one Undo puts back the method, the scales and the extracted intensities.
    virtual QString apply_calc_method(edi::Structure& /*structure*/, const std::string& /*token*/) {
        return QStringLiteral("The calculation method cannot be changed here");
    }
    // A structure's or an experiment's name, which every name of its parameters follows: applied as `apply` does, and
    // recorded, so Undo names it back the same way.
    virtual QString rename_structure(edi::Structure& structure, const std::string& name) {
        return apply(edi::Edit::structure_name(structure, name), true);
    }
    virtual QString rename_experiment(edi::Project& project, edi::ExperimentBase& experiment, const std::string& name) {
        return apply(edi::Edit::rename_experiment(project, experiment, name), true);
    }
};

// A file of the project's current save, by its path relative to the project directory (D7); throws
// the writer's refusal. `discovered` gives the file as a save of a copy writes it: nothing calculates, so the
// categories only a calculation writes are left out.
struct SavedFile {
    std::function<std::string(const std::string& relative)> computed;
    std::function<std::string(const std::string& relative)> discovered;
    std::string operator()(const std::string& relative) const { return computed(relative); }
};

// A fresh name "<stem><n>" not among `taken`, for an appended or duplicated row.
template <typename Taken>
std::string unused_name(const std::string& stem, Taken taken) {
    for (int n = 1;; ++n) {
        const std::string candidate = stem + std::to_string(n);
        if (!taken(candidate)) {
            return candidate;
        }
    }
}

// The ParameterItem of a core parameter, as a model role value (null when the parameter is not
// shown). Defined in parameter_registry.cpp.
class ParameterRegistry;
QVariant parameter_role(const ParameterRegistry& registry, const void* parameter);

}  // namespace edi_app

#endif  // EDI_APP_PROJECT_EDITOR_HPP
