// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_EDIT_HPP
#define EDI_EDIT_HPP

// ADR-0020 §8: an edit, as the app's one write door takes it (LivePreview::apply).
//
// An Edit is one model operation that is all-or-nothing: it throws its refusal having written
// nothing, or it completes. The door therefore has nothing to undo, and it promises no undo: it takes
// an Edit and nothing else. An undo is itself an Edit, built from a record taken before the change:
// undo_fit from a fit's start state, restore_relations from an edit of the relations (RelationsUndo).
// An Edit is made only by the operations below — it cannot be made from a callable — so a change that
// writes and then throws cannot be passed to the door. The set is closed
// and lives here; an operation the app needs is added here, with the rule that makes it whole:
//   - one assignment (`assign`): it cannot fail;
//   - a validated setter (the named ones, the ids' among them): it checks first, with the library's
//     rule and message;
//   - one collection mutator (`append`, `erase`): a mutator that throws leaves the collection as it
//     was (ADR-0016 §2);
//   - several objects at once (`add_experiments`, `erase_experiments`): everything is checked, then one
//     mutation.
// No operation is a template: each names the model's own field, row and value types, so the only
// code an Edit runs is edi's and the standard library's. A value a caller converts is converted at
// the call, before the Edit exists, and a row is copied by its model type's own copy. An id is
// written only while its item is held by the model's own collection of that item type, whose rename
// rule is edi's (KeyTraits), never one a caller's keyed type would supply.
// Outside the claim: an allocation failing inside an operation's write.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <functional>
#include <tuple>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <type_traits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "crysta/expression.hpp"
#include "edi/history.hpp"
#include "edi/magnetic_cell.hpp"
#include "edi/background_estimate.hpp"
#include "edi/calculation.hpp"
#include "edi/edits.hpp"
#include "edi/instrument_file.hpp"
#include "edi/io.hpp"
#include "edi/model.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/selectors.hpp"
#include "edi/sharing.hpp"
#include "edi/symmetry.hpp"
#include "edi/categories.hpp"

namespace edi {

namespace detail {
struct ScanViewValue {
    std::string unique_name;
    double value = 0.0;
    Uncertainty uncertainty;
    // The value the fit of this dataset started from, for the Start and Change columns, as crysta saved it with the
    // dataset's results row; none where the row records none (an older file, a refused fit, a pending edit).
    std::optional<double> start;
    // Its value and s.u. are the dataset's stored fit result, not the template's or a pending edit
    // (FitResultRecord::shown_fitted_names).
    bool fitted = false;
    bool undetermined = false;  // and that fit gave it no s.u. at all, not 0: the data could not tell it apart
};
// The values a scan's dataset is shown with and how the fit they come from ended, one object: whoever shows them shows
// them with that outcome.
struct ScanViewValues {
    std::vector<ScanViewValue> each;
    bool fitted = false;  // they come from the dataset's results row, not from the template
    bool not_physical = false;
    void push_back(ScanViewValue value) { each.push_back(std::move(value)); }
    auto begin() { return each.begin(); }
    auto end() { return each.end(); }
    auto begin() const { return each.begin(); }
    auto end() const { return each.end(); }
};
// The existing scan-view operation split at its real write boundary. Scan Undo
// prepares it before reversing files; ordinary Edit still resolves at execution.
struct PreparedScanView {
    struct Target { Parameter* parameter = nullptr; double value = 0.0; Uncertainty uncertainty; std::optional<double> start; };
    ExperimentBase* experiment = nullptr;
    std::optional<PdDataBase> data;
    std::vector<Target> targets;
    FitResultRecord* record = nullptr;
    std::vector<std::string> fitted;  // the shown values the stored fit gave, by unique name
    std::vector<std::string> undetermined{};  // of them, those it gave no s.u.
    void commit() noexcept {
        static_assert(std::is_nothrow_move_assignable_v<std::optional<PdDataBase>>);
        experiment->data = std::move(data);
        experiment->calculation_only = false;
        for (const auto& target : targets) {
            target.parameter->value = target.value;
            target.parameter->uncertainty = target.uncertainty;
            target.parameter->start_value = target.start;
        }
        if (record != nullptr) {
            record->forget_fitted();  // the project's own fit is not the one shown
            record->shown_fitted_names = std::move(fitted);
            record->rank_undetermined = std::move(undetermined);
        }
    }
};
inline PreparedScanView prepare_scan_view(Project& project, ExperimentBase& experiment,
                                         const std::vector<ScanViewValue>& values, PdDataBase data) {
    PreparedScanView prepared{&experiment, std::move(data), {}, &project.fit_result, {}};
    std::map<std::string, NamedSlot> by_name;
    for (NamedSlot& slot : named_slots(project)) by_name.emplace(slot.unique_name, slot);
    prepared.targets.reserve(values.size());
    for (const auto& value : values) {
        const auto found = by_name.find(value.unique_name);
        if (found == by_name.end()) continue;
        const NamedSlot& slot = found->second;
        prepared.targets.push_back({slot.parameter, value.value, value.uncertainty, value.start});
        if (value.fitted) prepared.fitted.push_back(value.unique_name);
        if (value.undetermined) prepared.undetermined.push_back(value.unique_name);
    }
    // The values the dataset is shown with, over its grid, are held to the profile's domain as any
    // grid's arrival is, on a copy: the live parameters keep their values and write identities.
    for (std::size_t at = 0; at < project.experiments.size(); ++at) {
        const BraggPdExperiment& live = *project.experiments[at];
        if (static_cast<const ExperimentBase*>(&live) != &experiment ||
            (live.instrument.calib_d_to_tof_linear.value == 0.0 &&
             live.instrument.calib_d_to_tof_quadratic.value == 0.0))
            continue;
        Project detached(project);
        std::map<std::string, Parameter*> detached_by_name;
        for (const NamedSlot& slot : named_slots(detached))
            detached_by_name.emplace(slot.unique_name, slot.parameter);
        for (const auto& value : values)
            if (const auto found = detached_by_name.find(value.unique_name);
                found != detached_by_name.end())
                found->second->value = value.value;
        refuse_ikeda_carpenter_grid(*detached.experiments[at], *prepared.data,
                                    experiment.name.value());
    }
    return prepared;
}
} // namespace detail

// edi ADR-0024: an edit of the declared relations, as undo restores it. The alias and constraint rows
// before the edit, and the state then of every parameter the edit changed (a dependent's implied value,
// a free flag a new relation cleared, an uncertainty), each by its unique name. Taken with
// capture_relations before the edit and narrowed with keep_changed after it, as undo_fit's capture is
// taken at a fit's start.
struct RelationsUndo {
    struct ParameterState {
        std::string unique_name;
        double value = 0.0;
        Uncertainty uncertainty;
        bool free = false;
        bool placeholder = false;  // not yet supplied (edi ADR-0126): Undo of a confirmation restores it
        std::string given;         // Parameter::given
    };
    std::vector<ParameterAlias> aliases;
    std::vector<ParameterConstraint> constraints;
    std::vector<ParameterState> parameters;
    // ADR-0116: the shared names, which a Shared edit and a relation edit both change, and the points' own starts,
    // which a Shared edit and a point's value edit change.
    std::vector<std::string> shared;
    struct Start {
        std::string point;
        std::string unique_name;
        double value = 0.0;
        std::uint64_t serial = next_fit_start_serial();  // the edit's own: put back, it stays before or after a fit
    };
    std::vector<Start> starts;
    // What the last fit varied: a parameter shared or constrained since is no longer in it.
    std::optional<std::vector<FittedParameter>> fitted;
};

inline RelationsUndo capture_relations(Project& project) {
    RelationsUndo before;
    before.fitted = project.fit_result.fitted().members;
    for (const auto& alias : project.aliases) {
        before.aliases.push_back(*alias);
    }
    for (const auto& constraint : project.constraints) {
        before.constraints.push_back(*constraint);
    }
    for (const auto& row : project.sequential_fit.shared) {
        before.shared.push_back(row->parameter_unique_name.value());
    }
    for (const auto& row : project.sequential_fit.starts) {
        before.starts.push_back(
            {row->point.value(), row->parameter_unique_name.value(), row->value.get(), row->serial});
    }
    for (const NamedSlot& slot : named_slots(project)) {
        before.parameters.push_back({slot.unique_name, slot.parameter->value.get(),
                                     slot.parameter->uncertainty.get(), slot.parameter->free.get(),
                                     slot.parameter->placeholder, slot.parameter->given});
    }
    return before;
}

inline auto prepare_scan_relations(const RelationsUndo& before) {
    std::vector<std::shared_ptr<ParametricSharedParameter>> shared_rows;
    for (const std::string& name : before.shared) {
        auto row = std::make_shared<ParametricSharedParameter>();
        row->parameter_unique_name = name;
        shared_rows.push_back(std::move(row));
    }
    ItemVec<ParametricSharedParameter> prepared_shared(std::move(shared_rows));
    std::vector<std::shared_ptr<ParametricFitStart>> start_rows;
    for (const RelationsUndo::Start& start : before.starts) {
        auto row = std::make_shared<ParametricFitStart>();
        row->point = start.point;
        row->parameter_unique_name = start.unique_name;
        row->value = start.value;
        row->serial = start.serial;
        start_rows.push_back(std::move(row));
    }
    ItemVec<ParametricFitStart> prepared_starts(std::move(start_rows));
    return std::pair(std::move(prepared_shared), std::move(prepared_starts));
}

// After the edit: keeps only the parameters whose state it changed.
inline void keep_changed(RelationsUndo& before, Project& project) {
    std::map<std::string, const Parameter*> now;
    for (const NamedSlot& slot : named_slots(project)) {
        now.emplace(slot.unique_name, slot.parameter);
    }
    std::erase_if(before.parameters, [&now](const RelationsUndo::ParameterState& state) {
        const auto found = now.find(state.unique_name);
        return found != now.end() && found->second->value.get() == state.value &&
               found->second->uncertainty.get() == state.uncertainty &&
               found->second->free.get() == state.free && found->second->placeholder == state.placeholder &&
               found->second->given == state.given;
    });
}

// The structures as they were before Create or Remove structure, with every experiment's links and texture rows,
// which undo puts back (restore_structures). Taken with capture_structures.
struct StructuresUndo {
    struct ExperimentRows {
        const ExperimentBase* experiment = nullptr;
        std::vector<LinkedStructure> links;
        std::vector<PrefOrient> texture;
        // The structures' extracted intensities (edi ADR-0114), which a switch of method or a removal changes.
        std::vector<ExtractedIntensity> extracted{};
        // Each structure's size and strain rows (ADR-0129), which a removal changes.
        std::vector<SampleBroadening> broadening{};
        std::vector<MicrostructureShape> shape{};
        std::vector<SizeCoefficient> size{};
        std::vector<StrainCoefficient> strain{};
    };
    std::vector<Structure> structures;
    std::vector<ExperimentRows> experiments;
    // The aliases and shared names, which a removal moves to the next phase (remove_structure_phases).
    std::vector<ParameterAlias> aliases{};
    std::vector<std::string> shared{};
    // Present only for ordinary structure metadata/site edits. Their linked
    // aliases/results and still-live experiment dependents must follow Undo too.
    std::optional<RelationsUndo> related;
    std::optional<FitResultRecord> fit_result;
};

inline StructuresUndo capture_structures(const Project& project) {
    StructuresUndo before;
    for (const auto& structure : project.structures) {
        before.structures.push_back(*structure);
    }
    for (const auto& experiment : project.experiments) {
        StructuresUndo::ExperimentRows rows{experiment.get(), {}, {}};
        for (const auto& link : experiment->linked_structures) {
            rows.links.push_back(*link);
        }
        for (const auto& row : experiment->preferred_orientation) {
            rows.texture.push_back(*row);
        }
        for (const auto& row : experiment->extracted_intensities) {
            rows.extracted.push_back(*row);
        }
        for (const auto& row : experiment->sample_broadening) rows.broadening.push_back(*row);
        for (const auto& row : experiment->microstructure_shape) rows.shape.push_back(*row);
        for (const auto& row : experiment->size_coefficients) rows.size.push_back(*row);
        for (const auto& row : experiment->strain_coefficients) rows.strain.push_back(*row);
        before.experiments.push_back(std::move(rows));
    }
    for (const auto& alias : project.aliases) before.aliases.push_back(*alias);
    for (const auto& row : project.sequential_fit.shared) before.shared.push_back(row->parameter_unique_name.value());
    return before;
}

// Same structures Undo, with the coupled scientific footprint of symmetry/site
// edits. Structures, links and texture already own their complete parameter
// images; retain only the other experiment values in the original relations
// state, so restore never writes through pointers it is about to replace.
inline StructuresUndo capture_structure_edit(Project& project) {
    auto before = capture_structures(project);
    before.related = capture_relations(project);
    before.fit_result = project.fit_result;
    std::set<const Parameter*> replaced;
    for (const auto& structure : project.structures)
        for (const auto* parameter : structure->parameters()) replaced.insert(parameter);
    for (const auto& experiment : project.experiments) {
        for (const auto& link : experiment->linked_structures) replaced.insert(&link->scale);
        for (const auto& row : experiment->preferred_orientation)
            for (const auto* parameter : row->parameters()) replaced.insert(parameter);
        for (const auto& row : experiment->sample_broadening)
            for (const auto* parameter : row->parameters()) replaced.insert(parameter);
        for (const auto& row : experiment->microstructure_shape)
            for (const auto* parameter : row->parameters()) replaced.insert(parameter);
        for (const auto& row : experiment->size_coefficients) replaced.insert(&row->value);
        for (const auto& row : experiment->strain_coefficients) replaced.insert(&row->value);
    }
    std::set<std::string> retained;
    for (const auto& slot : named_slots(project))
        if (!replaced.contains(slot.parameter)) retained.insert(slot.unique_name);
    std::erase_if(before.related->parameters, [&retained](const auto& state) { return !retained.contains(state.unique_name); });
    return before;
}

// Narrow original experiment-control history: no measured-data/model copy.
struct ExperimentControlsUndo {
    const ExperimentBase* experiment=nullptr;
    std::optional<PeakBase> peak;
    std::optional<std::vector<ExcludedRegion>> regions;
    std::optional<std::vector<LinkedStructure>> links;
    // With the links: the background rows, so a point the common scale started is undone with the phase change.
    std::optional<std::vector<LineSegment>> background;
    // And the phases' size and strain rows and the shared names, which the change carries along (append_phase).
    std::optional<std::vector<SampleBroadening>> broadening;
    std::optional<std::vector<MicrostructureShape>> shape;
    std::optional<std::vector<SizeCoefficient>> size;
    std::optional<std::vector<StrainCoefficient>> strain;
    std::optional<std::vector<std::string>> shared;
    std::optional<AbsorptionBase> absorption;
    std::optional<ExtinctionBase> extinction;
    std::optional<double> cutoff_fwhm, dataset_weight;
    std::optional<RelationsUndo> related;
    std::optional<FitResultRecord> fit_result;
};
inline ExperimentControlsUndo capture_experiment_controls(Project& project,ExperimentBase& experiment,bool profile) {
    ExperimentControlsUndo before;before.experiment=&experiment;
    if(profile) {
        before.peak.emplace(experiment.peak);before.related=capture_relations(project);before.fit_result=project.fit_result;
        const auto replaced=experiment.peak.parameters();
        std::set<std::string> retained;
        for(const auto& slot:named_slots(project))
            if(std::find(replaced.begin(),replaced.end(),slot.parameter)==replaced.end())retained.insert(slot.unique_name);
        std::erase_if(before.related->parameters,[&](const auto& state){return !retained.contains(state.unique_name);});
    } else {
        before.regions.emplace();
        for(const auto& row:experiment.excluded_regions)before.regions->push_back(*row);
    }
    return before;
}

// The original link table's complete narrow history; replaced scales are restored
// in their owning row images, never through a handle the restore will retire.
inline ExperimentControlsUndo capture_experiment_links(Project& project,ExperimentBase& experiment) {
    ExperimentControlsUndo before;before.experiment=&experiment;before.links.emplace();
    for(const auto& row:experiment.linked_structures)before.links->push_back(*row);
    before.background.emplace();
    for(const auto& row:experiment.background)before.background->push_back(*row);
    before.broadening.emplace();before.shape.emplace();before.size.emplace();before.strain.emplace();before.shared.emplace();
    for(const auto& row:experiment.sample_broadening)before.broadening->push_back(*row);
    for(const auto& row:experiment.microstructure_shape)before.shape->push_back(*row);
    for(const auto& row:experiment.size_coefficients)before.size->push_back(*row);
    for(const auto& row:experiment.strain_coefficients)before.strain->push_back(*row);
    for(const auto& row:project.sequential_fit.shared)before.shared->push_back(row->parameter_unique_name.value());
    before.related=capture_relations(project);before.fit_result=project.fit_result;
    std::set<const Parameter*> replaced;
    for(const auto& row:experiment.linked_structures)replaced.insert(&row->scale);
    for(const auto& row:experiment.sample_broadening)for(const auto* parameter:row->parameters())replaced.insert(parameter);
    for(const auto& row:experiment.microstructure_shape)for(const auto* parameter:row->parameters())replaced.insert(parameter);
    for(const auto& row:experiment.size_coefficients)replaced.insert(&row->value);
    for(const auto& row:experiment.strain_coefficients)replaced.insert(&row->value);
    std::set<std::string> retained;
    for(const auto& slot:named_slots(project))if(!replaced.contains(slot.parameter))retained.insert(slot.unique_name);
    std::erase_if(before.related->parameters,[&](const auto& state){return !retained.contains(state.unique_name);});
    return before;
}

enum class ExperimentScalarControl { Absorption, Extinction, CutoffFwhm, DatasetWeight };
inline ExperimentControlsUndo capture_experiment_scalar(Project& project,ExperimentBase& experiment,ExperimentScalarControl control) {
    ExperimentControlsUndo before;before.experiment=&experiment;before.fit_result=project.fit_result;
    if(control==ExperimentScalarControl::CutoffFwhm)before.cutoff_fwhm=experiment.peak.cutoff_fwhm;
    else if(control==ExperimentScalarControl::DatasetWeight)before.dataset_weight=experiment.dataset_weight;
    else if(control==ExperimentScalarControl::Extinction) {
        before.extinction.emplace(experiment.extinction);before.related=capture_relations(project);
        const auto replaced=experiment.extinction.parameters();std::set<std::string> retained;
        for(const auto& slot:named_slots(project))
            if(std::find(replaced.begin(),replaced.end(),slot.parameter)==replaced.end())retained.insert(slot.unique_name);
        std::erase_if(before.related->parameters,[&](const auto& state){return !retained.contains(state.unique_name);});
    } else {
        before.absorption.emplace(experiment.absorption);before.related=capture_relations(project);
        const auto replaced=experiment.absorption.parameters();std::set<std::string> retained;
        for(const auto& slot:named_slots(project))
            if(std::find(replaced.begin(),replaced.end(),slot.parameter)==replaced.end())retained.insert(slot.unique_name);
        std::erase_if(before.related->parameters,[&](const auto& state){return !retained.contains(state.unique_name);});
    }
    return before;
}

/// The project's report settings (ADR-0036 §7) as one value: what an edit of one of them changes, and what its Undo
/// puts back.
struct ReportSettingsState {
    std::optional<bool> html, pdf, cif, html_offline;
    std::optional<std::string> excluded;
    std::optional<double> correlation_threshold;
    std::optional<std::string> pattern_x_axis;
    std::optional<bool> evolution_error_bars;
    std::optional<std::string> evolution_range;
    bool operator==(const ReportSettingsState&) const = default;
};

inline ReportSettingsState report_settings_state(const Project& project) {
    return {project.report_html,    project.report_pdf,           project.report_cif,     project.report_html_offline,
            project.report_excluded, project.correlation_threshold, project.pattern_x_axis,
            project.evolution_error_bars, project.evolution_range};
}

// Same-owner completion is deliberately not a general merge/replacement. These
// borrowed checks allocate no scientific copy and preserve all metadata/settings/path.
inline bool empty_population_fit(const FitResultRecord& fit) {
    const FitResultRecord pristine;
    static_assert(std::tuple_size_v<decltype(FitResultCategory::columns)> > 0);
    return std::apply([&](auto... field) { return ((fit.*field == pristine.*field) && ...); },
        FitResultCategory::columns) && fit.correlations.empty() && fit.scan_results.empty();
}
inline bool empty_for_population(const Project& project) {
    const auto& scan = project.sequential_fit;
    return project.structures.empty() && project.experiments.empty() && project.aliases.empty() &&
        project.constraints.empty() && project.report_files.empty() && project.scan_data_root.empty() &&
        (project.fitting_mode.empty() || project.fitting_mode == "single" || project.fitting_mode == "joint") &&
        scan.data_dir.empty() && scan.file_pattern == "*" && !scan.reverse && scan.template_file.empty() && scan.extract.empty() &&
        empty_population_fit(project.fit_result);
}

// Owned complete scientific addition prepared before either live collection is
// touched. No metadata, project assignment or observer runs in the dual commit.
class EmptyProjectPopulation {
 public:
    static std::shared_ptr<EmptyProjectPopulation> prepare(Project candidate) {
        if (candidate.structures.size() != 1 || candidate.experiments.size() != 1 ||
            !candidate.aliases.empty() || !candidate.constraints.empty())
            throw std::invalid_argument("empty-project completion requires one validated phase and measured bank");
        auto result = std::make_shared<EmptyProjectPopulation>();
        result->structures_ = std::move(candidate.structures);
        result->experiments_ = std::move(candidate.experiments);
        result->structure_ = result->structures_.front();
        result->experiment_ = result->experiments_.front();
        return result;
    }
    bool committed() const noexcept { return committed_; }
 private:
    friend class Edit;
    ItemVec<Structure> structures_;
    ItemVec<BraggPdExperiment> experiments_;
    std::shared_ptr<Structure> structure_;
    std::shared_ptr<BraggPdExperiment> experiment_;
    bool committed_ = false, undone_ = false;
};

/// An explicit operation on one line-segment anchor in native measured-axis units.
/// App callers admit IDs/rows before constructing this input; it never selects a bank.
struct BackgroundPointInput {
    enum class Action { Add, Update, Remove } action = Action::Add;
    std::string id;
    double position = 0, intensity = 0;
    bool free = false;
};
/// Exact shared rows before/after one background operation, retained for ordinary Undo.
/// Only the updated/new row is copied. Other rows and all project data retain identity.
struct BackgroundPointChange {
    ExperimentBase* experiment = nullptr;
    std::vector<ItemVec<LineSegment>::Ptr> before, after;
    const PdDataBase* data = nullptr;
    std::uint64_t stamp = 0, data_stamp = 0, alias_stamp = 0, constraint_stamp = 0;
    std::uint64_t theta_stamp = 0, tof_stamp = 0, intensity_stamp = 0, sigma_stamp = 0;
    BeamModeEnum mode = BeamModeEnum::CONSTANT_WAVELENGTH;
    std::optional<LineSegment> original, replacement;
    static bool same_point(const LineSegment& a, const LineSegment& b) noexcept {
        const auto& x = a.intensity; const auto& y = b.intensity;
        return a.id.value() == b.id.value() && a.position.get() == b.position.get() && x.value.get() == y.value.get() &&
            x.uncertainty.get() == y.uncertainty.get() && x.free.get() == y.free.get() && x.spec == y.spec &&
            x.start_value.get() == y.start_value.get() && x.start_uncertainty.get() == y.start_uncertainty.get() && x.dependence == y.dependence;
    }
    bool native_request = false, calculation_only = false;
    bool same_source(const ExperimentBase& bank) const noexcept {
        if (bank.background_type != "line-segment" || bank.calculation_only != calculation_only ||
            bank.effective_beam_mode() != mode || bool(bank.data) != (data != nullptr)) return false;
        if (!bank.data) return !native_request;
        return (!native_request || !bank.calculation_only) && &*bank.data == data && bank.data->written.value() == data_stamp &&
            bank.data->two_theta.written() == theta_stamp && bank.data->time_of_flight.written() == tof_stamp &&
            bank.data->intensity_meas.written() == intensity_stamp && bank.data->intensity_meas_su.written() == sigma_stamp;
    }
    bool committed = false, undone = false;
};
namespace detail {
// Refuses an unknown operation, a bank the edit cannot work on, and more than the caller admits.
inline void require_background_admission(
    const Project& project, const ExperimentBase& experiment, const BackgroundPointInput& input, std::size_t max_points, std::size_t max_text, std::size_t max_aliases, bool native_request) {
    if (input.action != BackgroundPointInput::Action::Add && input.action != BackgroundPointInput::Action::Update &&
        input.action != BackgroundPointInput::Action::Remove) throw std::invalid_argument("unknown background operation");
    const auto owned = std::find_if(project.experiments.begin(), project.experiments.end(),
        [&](const auto& e) { return e.get() == &experiment; });
    if (owned == project.experiments.end() || experiment.background_type != "line-segment")
        throw std::invalid_argument("background editing requires an owned line-segment experiment");
    if (native_request && (!experiment.data || experiment.calculation_only))
        throw std::invalid_argument("native background editing requires measured data");
    if (!max_points || experiment.background.size() > max_points ||
        (input.action == BackgroundPointInput::Action::Add && experiment.background.size() == max_points))
        throw std::length_error("background collection exceeds its admitted capacity");
    if (!max_text || input.id.size() > max_text || experiment.name.value().size() > max_text)
        throw std::length_error("background identity exceeds its admitted capacity");
    for (const auto& row : experiment.background) if (row->id.value().size() > max_text)
        throw std::length_error("background identity exceeds its admitted capacity");
    (void)KeyTraits<LineSegment>::canonical(input.id);
    if (project.aliases.size() > max_aliases)
        throw std::length_error("background relation collection exceeds its admitted capacity");
    for (const auto& alias : project.aliases) if (alias->parameter_unique_name.value().size() > max_text)
        throw std::length_error("background relation identity exceeds its admitted capacity");
}
// The lowest and highest measured position; refuses an axis that is unusable or not of the bank's mode.
inline std::pair<double, double> measured_background_domain(const ExperimentBase& experiment, std::size_t max_samples) {
    double low = 0, high = 0;
    if (!experiment.data) throw std::invalid_argument("the measured background axis is unavailable");
    const auto& axis = experiment.data->axis();
    if (axis.size() > max_samples) throw std::length_error("background source exceeds its admitted capacity");
    if (bool(experiment.data->two_theta) != (experiment.effective_beam_mode() == BeamModeEnum::CONSTANT_WAVELENGTH))
        throw std::invalid_argument("the measured axis does not match this experiment's mode");
    if (axis.empty() || axis.size() != experiment.data->intensity_meas.size())
        throw std::invalid_argument("the measured background axis is unavailable");
    low = high = axis.front();
    for (const double x : axis) {
        if (!std::isfinite(x)) throw std::invalid_argument("the measured axis is nonfinite");
        low = std::min(low, x); high = std::max(high, x);
    }
    return {low, high};
}
// Refuses a point that is absent, taken, out of place or owned by a relation; `found` is its present row.
inline void require_background_request(
    const Project& project, const ExperimentBase& experiment, const BackgroundPointInput& input,
    ItemVec<LineSegment>::const_iterator found, bool native_request, double low, double high) {
    if ((input.action == BackgroundPointInput::Action::Add) != (found == experiment.background.end()))
        throw std::invalid_argument("the background ID is already present or no longer exists");
    if (input.action != BackgroundPointInput::Action::Remove &&
        (!std::isfinite(input.position) || !std::isfinite(input.intensity) ||
         (native_request && (input.position < low || input.position > high))))
        throw std::invalid_argument("the background point is not finite or lies outside the measured range");
    if (input.action == BackgroundPointInput::Action::Remove) {
        const auto name = detail::background_parameter_name(experiment, input.id);
        for (const auto& alias : project.aliases) if (alias->parameter_unique_name.value() == name)
            throw std::invalid_argument("a declared alias still names this background intensity");
    } else if (input.action == BackgroundPointInput::Action::Update && (*found)->intensity.dependence != Dependence::Independent &&
        ((*found)->intensity.value.get() != input.intensity || (*found)->intensity.free.get() != input.free))
        throw std::invalid_argument("a relation owns this background intensity or free flag");
}
// The change as it starts: the bank, its pattern and rows as they stand, which the edit and Undo compare with.
inline std::shared_ptr<BackgroundPointChange> record_background_source(
    Project& project, ExperimentBase& experiment, ItemVec<LineSegment>::const_iterator found, bool native_request) {
    auto prepared = std::make_shared<BackgroundPointChange>();
    prepared->experiment = &experiment; prepared->stamp = experiment.background.category_stamp();
    prepared->native_request = native_request; prepared->calculation_only = experiment.calculation_only;
    if (experiment.data) {
        prepared->data = &*experiment.data; prepared->data_stamp = experiment.data->written.value();
        prepared->theta_stamp = experiment.data->two_theta.written(); prepared->tof_stamp = experiment.data->time_of_flight.written();
        prepared->intensity_stamp = experiment.data->intensity_meas.written(); prepared->sigma_stamp = experiment.data->intensity_meas_su.written();
    }
    prepared->mode = experiment.effective_beam_mode();
    if (found != experiment.background.end()) prepared->original.emplace(**found);
    prepared->alias_stamp = project.aliases.category_stamp(); prepared->constraint_stamp = project.constraints.category_stamp();
    prepared->before.assign(experiment.background.begin(), experiment.background.end());
    return prepared;
}
// The rows after the operation: the other rows are shared, the added or updated one is a new row.
inline void make_background_rows(
    const std::shared_ptr<BackgroundPointChange>& prepared, const ExperimentBase& experiment, const BackgroundPointInput& input,
    ItemVec<LineSegment>::const_iterator found, bool native_request) {
    prepared->after.reserve(prepared->before.size() + (input.action == BackgroundPointInput::Action::Add ? 1 : 0));
    for (const auto& point : prepared->before) if (point->id.value() != input.id) prepared->after.push_back(point);
    if (input.action != BackgroundPointInput::Action::Remove) {
        auto point = input.action == BackgroundPointInput::Action::Update ? std::make_shared<LineSegment>(**found) : std::make_shared<LineSegment>();
        point->id = input.id; point->position = input.position;
        if (input.action == BackgroundPointInput::Action::Add || point->intensity.value.get() != input.intensity)
            assign_value(point->intensity, input.intensity);
        point->intensity.free = input.free;
        prepared->replacement.emplace(*point);
        if (!native_request && input.action == BackgroundPointInput::Action::Update)
            prepared->after.insert(prepared->after.begin() + std::distance(experiment.background.begin(), found), std::move(point));
        else prepared->after.push_back(std::move(point));
    }
}
// Sorts the new rows by position; refuses two at one position.
inline void order_measured_background_rows(const std::shared_ptr<BackgroundPointChange>& prepared) {
    std::sort(prepared->after.begin(), prepared->after.end(), [](const auto& a, const auto& b) { return a->position.get() < b->position.get(); });
    std::optional<double> previous;
    for (const auto& point : prepared->after) {
        const double x = point->position.get();
        // Only the point written must lie in the measured range: the others may stand beyond its ends.
        if (previous && x <= *previous)
            throw std::invalid_argument("background points need distinct finite ordered positions");
        previous = x;
    }
}
} // namespace detail
/// Prepare a bounded, validated line-segment add/update/remove without live writes.
/// Native callers require a measured bank, finite and distinct anchors, and a written point inside the measured range.
/// Ordinary manual callers retain simulation, extrapolation and stored-row ordering.
/// Removing an alias target refuses; changing dependent intensity/free flags refuses.
/// @param project Borrowed live owner; it must outlive execution and Undo.
/// @param experiment Borrowed bank owned by project; measured data is required for native callers.
/// @param input Caller-owned exact operation/ID and native-axis scientific values.
/// @param max_points Inclusive caller admission for the complete result collection.
/// @param max_text Inclusive caller byte admission for IDs and named relation targets.
/// @param max_samples Inclusive borrowed-axis traversal admission.
/// @param max_aliases Inclusive borrowed alias collection admission.
/// @param native_request Apply native measured/domain policy; false preserves ordinary manual semantics.
/// @return Owned preparation retaining the original shared rows; no live values change.
/// Call on the model's owner thread without concurrent model mutation.
/// @throws std::invalid_argument Invalid source, shape or scientific input.
/// @throws std::length_error A declared caller capacity was exceeded.
inline std::shared_ptr<BackgroundPointChange> prepare_background_point(
    Project& project, ExperimentBase& experiment, const BackgroundPointInput& input, std::size_t max_points, std::size_t max_text, std::size_t max_samples, std::size_t max_aliases, bool native_request) {
    require_background_edit(experiment);
    detail::require_background_admission(project, experiment, input, max_points, max_text, max_aliases, native_request);
    double low = 0, high = 0;
    if (native_request) std::tie(low, high) = detail::measured_background_domain(experiment, max_samples);
    const auto found = std::find_if(experiment.background.begin(), experiment.background.end(),
        [&](const auto& p) { return p->id.value() == input.id; });
    detail::require_background_request(project, experiment, input, found, native_request, low, high);
    auto prepared = detail::record_background_source(project, experiment, found, native_request);
    detail::make_background_rows(prepared, experiment, input, found, native_request);
    for (const auto& point : prepared->after) if (!std::isfinite(point->position.get()) || !std::isfinite(point->intensity.value.get()))
        throw std::invalid_argument("background anchors must be finite");
    if (native_request) detail::order_measured_background_rows(prepared);
    return prepared;
}

/// The shown point's pending starts in the model itself, whose values the edit just wrote: no s.u., Start or mark of an
/// earlier fit stays beside them, as overlay_point_starts leaves none in a view built from the files (edi ADR-0026).
void show_point_starts(Project& project, const std::string& point);

/// The starts typed for `point` after the one numbered `last`, in the model again: over a fit of the point shown again.
void put_later_starts(Project& project, const std::string& point, std::uint64_t last);

class Edit {
   public:
    /// Add one prepared scientific graph to the SAME empty project. Collection
    /// moves are nonthrowing and keep target host linkage. All other fields stay.
    static Edit populate_empty_project(Project& project, std::shared_ptr<EmptyProjectPopulation> prepared) {
        return Edit(Footprint::loaded(), [&project, prepared = std::move(prepared)] {
            if (!prepared || prepared->committed_ || !empty_for_population(project) ||
                prepared->structures_.size() != 1 || prepared->experiments_.size() != 1)
                throw std::invalid_argument("the original current project is no longer empty");
            static_assert(std::is_nothrow_move_assignable_v<ItemVec<Structure>>);
            static_assert(std::is_nothrow_move_assignable_v<ItemVec<BraggPdExperiment>>);
            project.structures = std::move(prepared->structures_);
            project.experiments = std::move(prepared->experiments_);
            project.adopt_experiments();
            prepared->committed_ = true; // adjacent actual latch, before any preview/UI callback
        });
    }
    /// Undo only this addition, with exact row identity; never restore a whole
    /// old Project over unrelated metadata/settings or a later scientific owner.
    static Edit undo_empty_population(Project& project, std::shared_ptr<EmptyProjectPopulation> prepared) {
        return Edit(Footprint::none(), [&project, prepared = std::move(prepared)] {
            if (!prepared || !prepared->committed_ || prepared->undone_ ||
                project.structures.size() != 1 || project.experiments.size() != 1 ||
                project.structures.front() != prepared->structure_ || project.experiments.front() != prepared->experiment_ ||
                !project.aliases.empty() || !project.constraints.empty() || !project.report_files.empty() ||
                !empty_population_fit(project.fit_result))
                throw std::invalid_argument("undo: the added scientific graph has been replaced or has dependent results/relations");
            ItemVec<Structure> structures;
            ItemVec<BraggPdExperiment> experiments;
            project.structures = std::move(structures);
            project.experiments = std::move(experiments);
            project.adopt_experiments();
            prepared->undone_ = true;
        });
    }

    // Runs the operation: its refusal, with nothing written, or the whole write.
    struct AppliedResult {
        const Structure* structure = nullptr;
        const ExperimentBase* experiment = nullptr;
        const AtomSite* atom = nullptr;
        const ExcludedRegion* exclusion = nullptr;
        const LinkedStructure* linked_structure = nullptr;
        const ParameterConstraint* constraint = nullptr;
        // Every experiment a composite load produced, `experiment` (its target) first (edi ADR-0069).
        std::vector<const ExperimentBase*> experiments{};
        // Filled only by the original LivePreview editor door around its closed
        // application/note_edit, before trace/hooks. Epochs are identities, not counts.
        std::shared_ptr<const detail::EditRecord> editor_before{}, editor_after{};
        std::uint64_t editor_before_epoch=0, editor_after_epoch=0;
    };
    // The aliases and constraints this edit took along when it ran; null when there are none.
    const RemovedNames* removed_names() const { return removed_names_->empty() ? nullptr : removed_names_.get(); }
    // Executes this same closed operation once. The result is an identity fact,
    // not a getter or a grant to use a row after its owner has retired.
    // What leaves the model takes the aliases of its parameters with it, and the constraints that use them (edi
    // ADR-0024 point 11): here, for every edit that may remove a parameter, in the same step. `project` is the one the
    // edit is made on, for an edit that cannot tell by itself.
    AppliedResult apply_result(Project* project = nullptr) const {
        *removed_names_ = {};
        if (project == nullptr) project = project_of_edit();
        if (in_place_ || as_held_ || project == nullptr || !footprint_.everywhere().has(Section::Relations)) return run();
        AppliedResult result;
        *removed_names_ = remove_with_names(*project, [this, &result] { result = run(); });
        return result;
    }
    void operator()() const { (void)apply_result(); }
    // The parts of the project this edit may change: Undo keeps them from before it (edi ADR-0149).
    const Footprint& footprint() const noexcept { return footprint_; }
    // The same edit, known to write only these parts: a plain field's edit (`assign`) cannot tell whose field it is.
    Edit within(Footprint footprint) && {
        footprint_ = std::move(footprint);
        return std::move(*this);
    }
    // The same edit, known to change only the value, the Free flag or a plain setting of what the project holds: no row
    // comes, goes or gets another name, and no alias or constraint changes. While a fit is shown step by step the user
    // can make only these (edi ADR-0149), so a kind of edit that does not say so waits for its end.
    Edit in_place() && {
        in_place_ = true;
        return std::move(*this);
    }
    bool is_in_place() const noexcept { return in_place_; }
    // The same edit, putting back a project as it was held or read: its aliases and constraints are its own, and none
    // is taken along.
    Edit as_held() && {
        as_held_ = true;
        return std::move(*this);
    }

    // --- One assignment ---------------------------------------------------------------------------
    // `field = value`, for the model's plain fields: a flag, recorded or plain, a number, a text, an
    // optional integer and a text that records its writes. None can refuse. A recorded number has no
    // `assign`: a parameter's value is written by `value`, under its range, and a background point's
    // position by `background_position`.
    static Edit assign(bool& field, bool value) {
        return Edit(Footprint::document(), [&field, value] { field = value; });
    }
    static Edit assign(detail::Written<bool>& field, bool value) {
        return Edit(Footprint::document(), [&field, value] { field = value; });
    }
    // One linked structure of an experiment enabled and every other one disabled, in one edit.
    static Edit solo_link(ExperimentBase& experiment, const LinkedStructure* kept) {
        return Edit(Footprint::experiment(experiment), [&experiment, kept] {
            for (const auto& link : experiment.linked_structures) link->enabled = link.get() == kept;
        });
    }
    // Free or fix several parameters, by unique name, all or none (the parameter table's "free" header; the owner,
    // 2026-10-11): every name is resolved before any flag is written. A shared parameter's group takes the flag
    // whole, its hidden copies included (ADR-0116). Its undo is the same edit with the flags as they were.
    static Edit set_free(Project& project, std::vector<std::pair<std::string, bool>> flags) {
        return Edit(Footprint::parameters(), [&project, flags = std::move(flags)] {
            std::map<std::string, Parameter*> by_name;
            for (const NamedSlot& slot : named_slots(project)) {
                by_name.emplace(slot.unique_name, slot.parameter);
            }
            std::vector<std::pair<Parameter*, bool>> resolved;
            for (const auto& [name, free] : flags) {
                const auto found = by_name.find(name);
                if (found == by_name.end()) {
                    throw std::invalid_argument("'" + name + "' is not a refinable parameter of this project");
                }
                resolved.emplace_back(found->second, free);
            }
            check_relation_change(project, [&](Project& candidate) {
                for (const NamedSlot& slot : named_slots(candidate)) {
                    const auto found = std::ranges::find(flags, slot.unique_name, &std::pair<std::string, bool>::first);
                    if (found == flags.end()) continue;
                    for (Parameter* member : shared_group(candidate, *slot.parameter)) member->free = found->second;
                }
            });
            std::vector<const Parameter*> changed;
            for (const auto& [parameter, free] : resolved) {
                if (parameter->free.get() != free) changed.push_back(parameter);
                for (Parameter* member : shared_group(project, *parameter)) member->free = free;
            }
            follow_free_flags(project, changed);
        }).in_place();
    }
    static Edit assign(double& field, double value) {
        return Edit(Footprint::document(), [&field, value] { field = value; });
    }
    static Edit assign(std::string& field, std::string value) {
        return Edit(Footprint::document(), [&field, value = std::move(value)] { field = value; });
    }
    // The structure view the project saves: its settings are edits like any other (edi ADR-0149).
    static Edit structure_view(Project& project, std::map<std::string, std::string> view) {
        return Edit(Footprint::project({Section::StructureView}),
                    [&project, view = std::move(view)] { project.structure_view = view; }).in_place();
    }
    // Every report setting at once, as `state` holds them (an Undo of one of them).
    static Edit report_settings(Project& project, ReportSettingsState state) {
        return Edit(Footprint::project({Section::Report, Section::Charts}), [&project, state = std::move(state)] {
            project.report_html = state.html;
            project.report_pdf = state.pdf;
            project.report_cif = state.cif;
            project.report_html_offline = state.html_offline;
            project.report_excluded = state.excluded;
            project.correlation_threshold = state.correlation_threshold;
            project.pattern_x_axis = state.pattern_x_axis;
            project.evolution_error_bars = state.evolution_error_bars;
            project.evolution_range = state.evolution_range;
        });
    }
    // The project's report settings (ADR-0036 §7), each absent until stated.
    static Edit assign(std::optional<bool>& field, std::optional<bool> value) {
        return Edit(Footprint::document(), [&field, value] { field = value; });
    }
    static Edit assign(std::optional<double>& field, std::optional<double> value) {
        return Edit(Footprint::document(), [&field, value] { field = value; });
    }
    static Edit assign(std::optional<std::string>& field, std::optional<std::string> value) {
        return Edit(Footprint::document(), [&field, value = std::move(value)] { field = value; });
    }
    static Edit assign(std::optional<int>& field, std::optional<int> value) {
        return Edit(Footprint::document(), [&field, value] { field = value; });
    }
    // A structure's bond cutoffs (`_geom`), which record their writes.
    static Edit assign(detail::Written<std::optional<double>>& field, std::optional<double> value) {
        return Edit(Footprint::document(), [&field, value] { field = value; });
    }
    static Edit assign(detail::WrittenText& field, std::string value) {
        return Edit(Footprint::document(), [&field, value = std::move(value)] { field = value; });
    }
    // A parameter's value, under its admissible range (assign_value).
    // `text`: the value as typed, which a save then writes (give_text).
    static Edit value(Parameter& parameter, double value, std::string text = {}) {
        return Edit(Footprint::parameters(), [&parameter, value, text = std::move(text)] {
            assign_value(parameter, value);
            give_text(parameter, text);
        }).in_place();
    }
    // Several parameters' values in one edit, each under its admissible range: a moment edited in another form (edi
    // ADR-0078), whose free components change together.
    static Edit values(std::vector<std::pair<Parameter*, double>> writes,
                       Project* project = nullptr) {
        return Edit(Footprint::parameters(), [writes = std::move(writes), project] {
            if (project != nullptr) {
                write_values(*project, writes);
            } else {
                for (const auto& [parameter, value] : writes) assign_value(*parameter, value);
            }
        }).in_place();
    }
    /// Assign a whole validated assistant batch, resolving and checking every path before the first write.
    static Edit parameter_values(Project& project, std::vector<std::pair<std::string, double>> values) {
        return Edit(Footprint::parameters(), [&project, values = std::move(values)] {
            std::map<std::string, Parameter*> by_name;
            for (const NamedSlot& slot : named_slots(project)) by_name.emplace(slot.unique_name, slot.parameter);
            std::vector<std::pair<Parameter*, double>> targets;
            std::set<std::string> seen;
            for (const auto& [name, value] : values) {
                const auto found = by_name.find(name);
                if (found == by_name.end() || !seen.insert(name).second || !std::isfinite(value))
                    throw std::invalid_argument("Invalid or duplicate parameter: " + name);
                for (const auto& experiment : project.experiments) {
                    const auto owned = estimated_background_values(*experiment);
                    if (std::find(owned.begin(), owned.end(), found->second) != owned.end())
                        require_background_edit(*experiment);
                }
                Parameter copy = *found->second;
                assign_value(copy, value);
                targets.emplace_back(found->second, value);
            }
            write_values(project, targets);
        }).in_place();
    }
    /// Adopt an isolated fit's parameter/result state without replacing the live model's identity-bearing rows.
    static Edit assistant_result(Project& project, std::shared_ptr<const Project> fitted) {
        return Edit(Footprint::none(), [&project, fitted = std::move(fitted)] {
            const auto targets = named_slots(project);
            auto source = std::make_shared<Project>(*fitted);
            const auto sources = named_slots(*source);
            if (targets.size() != sources.size() || project.experiments.size() != source->experiments.size())
                throw std::invalid_argument("The trial no longer names this project's parameters");
            for (std::size_t i = 0; i < targets.size(); ++i) {
                if (targets[i].unique_name != sources[i].unique_name)
                    throw std::invalid_argument("The trial's parameter identities changed");
                Parameter checked = *sources[i].parameter;
                assign_value(checked, checked.value.get());
                targets[i].parameter->given.reserve(sources[i].parameter->given.size());
            }
            detail::check_mode_amplitude_edit(project, *source);
            for (std::size_t i = 0; i < targets.size(); ++i) {
                Parameter& to = *targets[i].parameter;
                const Parameter& from = *sources[i].parameter;
                to.value = from.value.get(); to.uncertainty = from.uncertainty.get();
                to.free = from.free.get(); to.start_value = from.start_value.get();
                to.start_uncertainty = from.start_uncertainty.get();
                to.given = from.given;
            }
            static_assert(std::is_nothrow_move_assignable_v<FitResultRecord>);
            project.fit_result = std::move(source->fit_result);
            for (std::size_t i = 0; i < project.experiments.size(); ++i) {
                copy_fit_share(*project.experiments[i], *source->experiments[i]);
                record_fitted_background(*project.experiments[i]);
            }
        });
    }
    // A background point's fixed position: one recorded assignment, which cannot fail.
    static Edit background_position(LineSegment& point, double position) {
        return Edit(Footprint::document(), [&point, position] { point.position = position; }).in_place();
    }

    // The bank of a prepared change. Refuses a change already made or taken back, and a bank, pattern, relation or
    // row that is not as the change left it.
    static BraggPdExperiment& require_current_background_change(
        const Project& project, const std::shared_ptr<BackgroundPointChange>& prepared, bool undo) {
        if (!prepared || !prepared->experiment || (undo ? !prepared->committed || prepared->undone : prepared->committed))
            throw std::invalid_argument("the background operation is no longer current");
        const auto owner = std::find_if(project.experiments.begin(), project.experiments.end(),
            [&](const auto& e) { return e.get() == prepared->experiment; });
        if (owner == project.experiments.end()) throw std::invalid_argument("the background experiment was replaced");
        require_background_edit(**owner);
        const auto& rows = (*owner)->background;
        if (!prepared->same_source(**owner) || (!undo && (rows.category_stamp() != prepared->stamp ||
            project.aliases.category_stamp() != prepared->alias_stamp || project.constraints.category_stamp() != prepared->constraint_stamp)))
            throw std::invalid_argument("the prepared background input changed before its edit");
        const auto& expected = undo ? prepared->after : prepared->before;
        if (rows.size() != expected.size() || !std::equal(rows.begin(), rows.end(), expected.begin()))
            throw std::invalid_argument("the exact background rows were replaced");
        // The affected detached/live row must still have the exact prepared state;
        // unrelated surviving rows are shared and never copied back by Undo.
        const auto matches = [](const auto& held, const auto& state) {
            if (!state) return true;
            const auto row = std::find_if(held.begin(), held.end(), [&](const auto& p) { return p->id.value() == state->id.value(); });
            return row != held.end() && BackgroundPointChange::same_point(**row, *state);
        };
        if (!matches(prepared->before, prepared->original) || !matches(prepared->after, prepared->replacement))
            throw std::invalid_argument("the affected background row changed outside its prepared edit");
        return **owner;
    }
    // The rows the edit writes: the prepared ones, checked once more, or for Undo those from before.
    static std::vector<ItemVec<LineSegment>::Ptr> background_rows_to_commit(const BackgroundPointChange& prepared, bool undo) {
        // A new native result is strict, but Undo restores the captured
        // lawful manual arrangement, including its order/extrapolation.
        // Surviving unrelated rows stay shared, never copied back.
        auto candidate = undo ? prepared.before : prepared.after;
        for (const auto& point : candidate) if (!std::isfinite(point->position.get()) || !std::isfinite(point->intensity.value.get()))
            throw std::invalid_argument("background anchors must be finite");
        if (prepared.native_request && !undo) {
            std::sort(candidate.begin(), candidate.end(), [](const auto& a, const auto& b) { return a->position.get() < b->position.get(); });
            std::optional<double> previous;
            for (const auto& point : candidate) {
                const auto x = point->position.get();
                if (previous && x <= *previous)
                    throw std::invalid_argument("background positions must remain distinct");
                previous = x;
            }
        }
        return candidate;
    }
    /// Commit one exact preparation, or restore its shared-row Undo, on the owner thread.
    /// Project and its original bank are borrowed and must outlive execution.
    /// The Edit owns prepared; no callbacks run inside its closed model mutation.
    /// Throws invalid_argument for stale/conflicting input; allocation may throw
    /// before ItemVec's all-or-none commit. A committed latch precedes publication.
    static Edit background_point(Project& project, std::shared_ptr<BackgroundPointChange> prepared, bool undo = false) {
        return Edit(Footprint::document(), [&project, prepared = std::move(prepared), undo] {
            auto& bank = require_current_background_change(project, prepared, undo);
            auto& rows = bank.background;
            if (undo && !prepared->original && prepared->replacement) {
                const auto name = detail::background_parameter_name(bank, prepared->replacement->id.value());
                for (const auto& alias : project.aliases) if (alias->parameter_unique_name.value() == name)
                    throw std::invalid_argument("a current alias still names the added background point");
            }
            auto candidate = background_rows_to_commit(*prepared, undo);
            // Copies/admission precede the single live collection commit.
            rows.assign(std::move(candidate));
            if (undo) prepared->undone = true; else prepared->committed = true;
        });
    }

    // --- Validated settings -----------------------------------------------------------------------
    static Edit project_name(Project& project, std::string name) {
        return Edit(Footprint::project({Section::Metadata}), [&project, name = std::move(name)] { project.metadata.name = validated_project_name(name); });
    }
    static Edit standard_uncertainty_rule(Project& project, std::string rule) {
        return Edit(Footprint::project({Section::Settings}), [&project, rule = std::move(rule)] {
            if (rule == project.su_rule) return;
            if (detail::has_magnetic_mode_families(project)) {
                Project candidate = project;
                candidate.su_rule = rule;
                detail::check_mode_amplitude_edit(project, candidate);
            }
            project.su_rule = rule;
        });
    }
    // Both construction times at once (the demo's pinned timestamps): two assignments that cannot fail.
    static Edit timestamps(Project& project, std::string time) {
        return Edit(Footprint::none(), [&project, time = std::move(time)] {
            project.metadata.created = time;
            project.metadata.last_modified = time;
        });
    }
    // One side of a step of the history put back (edi ADR-0149). The history holds the change already.
    static Edit restore_step(Project& project, std::vector<Slot> changes, Side side, std::string folder) {
        return Edit(Footprint::none(), [&project, changes = std::move(changes), side, folder = std::move(folder)] {
            restore_slots(project, changes, side, folder);
            project.adopt_experiments();
        });
    }
    // Two edits as one: the second runs right after the first, under the one publication an Undo of a batch needs.
    static Edit then(Edit first, Edit second) {
        Footprint footprint = first.footprint_ | second.footprint_;  // before the captures below take the edits
        const bool in_place = first.in_place_ && second.in_place_;
        const auto owner = first.owner_ ? first.owner_ : second.owner_;
        // Both edits are captured by value. MSVC's std::function points into itself, and its move re-points it.
        // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks,clang-analyzer-core.StackAddressEscape): the std::function owns both.
        Edit both(std::move(footprint), [first = std::move(first), second = std::move(second)] {
            first.run();
            second.run();
        });
        both.in_place_ = in_place;
        both.owner_ = owner;
        return both;
    }
    // Joint over a declared scan fits every pattern of the scan as one fit. An empty `mode` makes the project's mode
    // undeclared again (its default applies), the state an Undo gives back to a project that never declared one.
    static Edit fitting_mode(Project& project, std::string mode) {
        return Edit(Footprint::document(), [&project, mode = std::move(mode)] {
            const auto change = [&](Project& target) { switch_fitting_mode(target, mode); };
            check_relation_change(project, change);
            change(project);
        });
    }
    // A Sequential scan's parallel fits (1: the chain); it changes the results, so it is saved and undone as a setting.
    static Edit parallel_fits(Project& project, int count) {
        if (count < 1 || count > 1024) throw std::invalid_argument("parallel fits must be a whole number from 1 to 1024");
        return Edit(Footprint::project({Section::Scan}), [&project, count] { project.sequential_fit.parallel_fits = count; }).in_place();
    }
    // Whether the next fit of the scan saves each fitted pattern as CSV (ADR-0145).
    static Edit save_patterns(Project& project, bool on) {
        return Edit(Footprint::project({Section::Scan}), [&project, on] { project.sequential_fit.save_patterns = on; }).in_place();
    }
    // A value entered while a scan has results is the shown point's own start for the next Fit: the shown value and
    // the point's pending start for the name; the template keeps
    // its value. A shared parameter's start is the whole series' one start: the group takes the value, and a start for
    // the name at any other point goes.
    static Edit point_start(Project& project, Parameter& parameter, std::string point, std::string unique_name,
                            double value, bool shared, std::string text = {}) {
        return Edit(Footprint::relations(), [&project, &parameter, point = std::move(point), unique_name = std::move(unique_name), value,
                     shared, text = std::move(text)] {
            if (shared) {
                set_group_value(project, parameter, value);
                for (Parameter* member : shared_group(project, parameter)) give_text(*member, text);
            } else {
                write_values(project, {{&parameter, value}});
                give_text(parameter, text);
            }
            auto& starts = project.sequential_fit.starts;
            for (std::size_t i = starts.size(); i-- > 0;) {
                if (starts[i]->parameter_unique_name.value() == unique_name &&
                    (starts[i]->point.value() == point || shared)) {
                    starts.erase_at(i);
                }
            }
            ParametricFitStart row;
            row.point = point;
            row.parameter_unique_name = unique_name;
            row.value = value;
            starts.push_back(std::move(row));
            show_point_starts(project, point);
        }).in_place();
    }
    // ADR-0116: share or unshare parameters, by unique name, in one edit: a row's Shared box and the Shared header menu
    // alike; the free flags are left as they are.
    // `at` (the shown point), while the scan has results: a newly shared group takes the shown copy's value as the
    // whole series' one start.
    static Edit parameters_shared(Project& project, std::vector<std::string> names, bool shared,
                                  std::optional<std::string> at = std::nullopt) {
        return Edit(Footprint::relations(), [&project, names = std::move(names), shared, at = std::move(at)] {
            std::vector<Parameter*> parameters;
            for (const std::string& name : names) {
                for (const NamedSlot& slot : named_slots(project)) {
                    if (slot.unique_name != name) continue;
                    parameters.push_back(slot.parameter);
                    break;
                }
            }
            if (!shared) {
                for (Parameter* parameter : parameters) set_parametric_shared(project, *parameter, false);
                return;
            }
            std::vector<double> shown;
            shown.reserve(parameters.size());
            for (const Parameter* parameter : parameters) shown.push_back(parameter->value.get());
            // Every group is checked before the first changes (share_parameters), so a refused one leaves none.
            const std::vector<Parameter*> sources = share_parameters(project, parameters);
            if (!at) return;
            for (Parameter* source : sources) {
                const auto index = std::find(parameters.begin(), parameters.end(), source) - parameters.begin();
                const Parameter* leader = shared_listed(project, *source);
                for (const NamedSlot& listed : named_slots(project)) {
                    if (listed.parameter != leader) continue;
                    ParametricFitStart row;
                    row.point = *at;
                    row.parameter_unique_name = listed.unique_name;
                    row.value = shown[static_cast<std::size_t>(index)];
                    project.sequential_fit.starts.push_back(std::move(row));
                }
            }
            show_point_starts(project, *at);
        });
    }
    // ADR-0116: a shared group's free flag and value, set on every member in one edit.
    static Edit group_free(Project& project, Parameter& parameter, bool free) {
        return Edit(Footprint::parameters(), [&project, &parameter, free] {
            check_relation_change(project, [&](Project& candidate) {
                const auto live = named_slots(project);
                const auto found = std::ranges::find(live, &parameter, &NamedSlot::parameter);
                if (found == live.end()) throw std::invalid_argument("The edited parameter is not in this project");
                const auto copied = named_slots(candidate);
                (void)set_group_free(candidate, *copied.at(static_cast<std::size_t>(found - live.begin())).parameter, free);
            });
            const bool was = parameter.free.get();
            (void)set_group_free(project, parameter, free);
            if (was != free) follow_free_flags(project, {&parameter});
        }).in_place();
    }
    static Edit group_value(Project& project, Parameter& parameter, double value, std::string text = {}) {
        return Edit(Footprint::parameters(), [&project, &parameter, value, text = std::move(text)] {
            set_group_value(project, parameter, value);
            for (Parameter* member : shared_group(project, parameter)) give_text(*member, text);
        }).in_place();
    }
    static Edit descent(Project& project, std::string id) {
        return Edit(Footprint::project({Section::Settings}), [&project, id = std::move(id)] { set_descent(project, id); }).in_place();
    }
    static Edit max_iterations(Project& project, int bound) {
        return Edit(Footprint::project({Section::Settings}), [&project, bound] { set_minimizer_max_iterations(project, bound); }).in_place();
    }
    static Edit chi_square_tolerance(Project& project, double tolerance) {
        return Edit(Footprint::project({Section::Settings}), [&project, tolerance] { set_minimizer_chi_square_tolerance(project, tolerance); }).in_place();
    }
    static Edit stop_rules(Project& project, std::string rules) {
        return Edit(Footprint::project({Section::Settings}), [&project, rules = std::move(rules)] { set_minimizer_stop_rules(project, rules); }).in_place();
    }
    static Edit shift_tolerance(Project& project, double tolerance) {
        return Edit(Footprint::project({Section::Settings}), [&project, tolerance] { set_minimizer_shift_tolerance(project, tolerance); }).in_place();
    }
    static Edit moments_near_zero(Project& project, std::string option) {
        return Edit(Footprint::project({Section::Settings}), [&project, option = std::move(option)] { set_minimizer_moments_near_zero(project, option); }).in_place();
    }
    // The facility and instrument that measured an experiment (ADR-0054), both at once, as a change of facility
    // may also clear the instrument. "?" states an unknown one.
    static Edit instrument_description(ExperimentBase& experiment, std::string facility, std::string instrument) {
        return Edit(Footprint::experiment(experiment), [&experiment, facility = std::move(facility), instrument = std::move(instrument)] {
            experiment.instrument.facility = facility;
            experiment.instrument.name = instrument;
        }).in_place();
    }
    // ADR-0129: one bank of an instrument file taken into the experiment (apply_instrument_file).
    static Edit instrument_file(ExperimentBase& experiment, std::shared_ptr<const InstrumentFile> file, std::string bank) {
        return Edit(Footprint::experiment(experiment), [&experiment, file = std::move(file), bank = std::move(bank)] {
            load_initial_instrument(experiment, *file, bank);
        });
    }
    static Edit instrument_banks(std::vector<InstrumentBankLoad> loads, std::shared_ptr<const InstrumentFile> file) {
        return Edit(Footprint::document(), [loads = std::move(loads), file = std::move(file)] { load_instrument_banks(loads, *file); });
    }
    static Edit peak_profile(ExperimentBase& experiment, std::string token) {
        return Edit(Footprint::experiment(experiment), [&experiment, token = std::move(token)] { select_peak_profile(experiment, token); });
    }
    // edi ADR-0143: combined or separate widths (set_width_model, which refuses what it cannot add exactly).
    static Edit width_model(ExperimentBase& experiment, std::string token) {
        return Edit(Footprint::experiment(experiment), [&experiment, token = std::move(token)] { set_width_model(experiment, token); });
    }
    // ADR-0129: a linked structure's size model, strain model and crystallite shape
    // (select_sample_broadening, which refuses what the structure's Laue class does not offer). Isotropic terms the new
    // model does not take over go to 0 and fixed: the Undo of the choice brings them back.
    static Edit size_model(ExperimentBase& experiment, Structure& structure, std::string token) {
        return Edit(Footprint::experiment(experiment), [&experiment, &structure, token = std::move(token)] {
            select_sample_broadening(experiment, structure, "size_model", token, LeftTerms::SetToZero);
        });
    }
    static Edit strain_model(ExperimentBase& experiment, Structure& structure, std::string token) {
        return Edit(Footprint::experiment(experiment), [&experiment, &structure, token = std::move(token)] {
            select_sample_broadening(experiment, structure, "strain_model", token, LeftTerms::SetToZero);
        });
    }
    static Edit crystallite_shape(ExperimentBase& experiment, Structure& structure, std::string token) {
        return Edit(Footprint::experiment(experiment), [&experiment, &structure, token = std::move(token)] {
            select_sample_broadening(experiment, structure, "shape", token);
        });
    }
    // Any other size and strain choice, an orthorhombic cylinder's axis say.
    static Edit sample_broadening(ExperimentBase& experiment, Structure& structure, std::string item,
                                  std::string token) {
        return Edit(Footprint::experiment(experiment), [&experiment, &structure, item = std::move(item), token = std::move(token)] {
            select_sample_broadening(experiment, structure, item, token);
        });
    }
    static Edit absorption(ExperimentBase& experiment, std::string token) {
        return Edit(Footprint::experiment(experiment), [&experiment, token = std::move(token)] { select_absorption(experiment, token); });
    }
    static Edit surface_roughness(ExperimentBase& experiment, std::string token) {
        return Edit(Footprint::experiment(experiment), [&experiment, token = std::move(token)] { select_surface_roughness(experiment, token); });
    }
    static Edit extinction(ExperimentBase& experiment, std::string token) {
        return Edit(Footprint::experiment(experiment), [&experiment, token = std::move(token)] { select_extinction(experiment, token); });
    }
    static Edit mosaic_distribution(ExperimentBase& experiment, std::string token) {
        return Edit(Footprint::experiment(experiment), [&experiment, token = std::move(token)] { select_mosaic_distribution(experiment, token); }).in_place();
    }
    // A single crystal's observed threshold and a fit's cutoff (edi ADR-0050); empty clears.
    static Edit reflns_threshold_sigma(ExperimentBase& experiment, std::optional<double> sigma) {
        return Edit(Footprint::experiment(experiment), [&experiment, sigma] { set_reflns_threshold_sigma(experiment, sigma); }).in_place();
    }
    static Edit reflns_threshold_basis(ExperimentBase& experiment, std::optional<std::string> basis) {
        return Edit(Footprint::experiment(experiment), [&experiment, basis = std::move(basis)] { set_reflns_threshold_basis(experiment, basis); }).in_place();
    }
    static Edit refine_ls_threshold_sigma(Project& project, std::optional<double> sigma) {
        return Edit(Footprint::project({Section::Settings}), [&project, sigma] { set_refine_ls_threshold_sigma(project, sigma); }).in_place();
    }
    // The background model, the old type's rows and constants removed (select_background_type).
    static Edit background_type(ExperimentBase& experiment, std::string token) {
        return Edit(Footprint::experiment(experiment), [&experiment, token = std::move(token)] { select_background_type(experiment, token); });
    }
    // A polynomial or Chebyshev background's terms: one appended at the lowest free order, a term's order, the
    // polynomial's origin and an end of the Chebyshev domain, each under its rule.
    static Edit background_point_ids(ExperimentBase& experiment, std::vector<std::string> ids) {
        return Edit(Footprint::experiment(experiment), [&experiment, ids = std::move(ids)] { set_background_point_ids(experiment, ids); });
    }
    static Edit background_term_ids(ExperimentBase& experiment, std::vector<std::string> ids) {
        return Edit(Footprint::experiment(experiment), [&experiment, ids = std::move(ids)] { set_background_term_ids(experiment, ids); });
    }
    // ADR-0040: an estimate's points, recorded as what the estimate with `options` wrote (the estimate is
    // computed before the Edit exists); and the points with the mode and their record as they were, which its
    // Undo puts back. Each is one collection assignment, which checks the ids first, then assignments.
    static Edit background_estimate(ExperimentBase& experiment, BackgroundEstimate estimate,
                                    BackgroundEstimateOptions options) {
        return Edit(Footprint::experiment(experiment), [&experiment, estimate = std::make_shared<BackgroundEstimate>(std::move(estimate)),
                     options = std::move(options)] { apply_background_estimate(experiment, *estimate, options); });
    }
    static Edit restore_background(ExperimentBase& experiment, BackgroundState state) {
        return Edit(Footprint::none(), [&experiment, state = std::make_shared<BackgroundState>(std::move(state))] {
            edi::restore_background(experiment, *state);
        });
    }
    // The estimate settings, each under its rule (ADR-0040).
    static Edit background_estimate_mode(ExperimentBase& experiment, std::string mode) {
        return Edit(Footprint::experiment(experiment), [&experiment, mode = std::move(mode)] { set_background_estimate_mode(experiment, mode); });
    }
    static Edit background_estimate_method(ExperimentBase& experiment, std::string method) {
        return Edit(Footprint::experiment(experiment), [&experiment, method = std::move(method)] { set_background_estimate_method(experiment, method); });
    }
    static Edit background_estimate_width(ExperimentBase& experiment, std::optional<double> width) {
        return Edit(Footprint::experiment(experiment), [&experiment, width] { set_background_estimate_width(experiment, width); });
    }
    static Edit background_estimate_smoothness(ExperimentBase& experiment, std::optional<double> smoothness) {
        return Edit(Footprint::experiment(experiment), [&experiment, smoothness] { set_background_estimate_smoothness(experiment, smoothness); });
    }
    static Edit background_estimate_n_points(ExperimentBase& experiment, std::optional<int> n_points) {
        return Edit(Footprint::experiment(experiment), [&experiment, n_points] { set_background_estimate_n_points(experiment, n_points); });
    }
    static Edit background_estimate_tolerance(ExperimentBase& experiment, std::optional<double> tolerance) {
        return Edit(Footprint::experiment(experiment), [&experiment, tolerance] { set_background_estimate_tolerance(experiment, tolerance); });
    }
    static Edit background_estimate_in_peaks(ExperimentBase& experiment, std::string in_peaks) {
        return Edit(Footprint::experiment(experiment), [&experiment, in_peaks = std::move(in_peaks)] { set_background_estimate_in_peaks(experiment, in_peaks); });
    }
    static Edit background_estimate_max_terms(ExperimentBase& experiment, std::optional<int> max_terms) {
        return Edit(Footprint::experiment(experiment), [&experiment, max_terms] { set_background_estimate_max_terms(experiment, max_terms); });
    }
    static Edit background_estimate_use_model(ExperimentBase& experiment, std::string use_model) {
        return Edit(Footprint::experiment(experiment), [&experiment, use_model = std::move(use_model)] {
            set_background_estimate_use_model(experiment, use_model);
        });
    }
    // Every auto-mode experiment brought up to date (refresh_background_estimates): an estimate the engine
    // refuses throws before its experiment is written.
    static Edit refresh_background_estimates(Project& project,
                                             std::vector<std::pair<std::string, std::string>>* reasons = nullptr) {
        return Edit(Footprint::every({Section::Background}), [&project, reasons] { edi::refresh_background_estimates(project, reasons); });
    }
    static Edit append_background_term(ExperimentBase& experiment) {
        return Edit(Footprint::experiment(experiment), [&experiment] { experiment.background_terms.push_back(next_background_term(experiment)); });
    }
    static Edit background_term_order(ExperimentBase& experiment, PolynomialTerm& term, int order) {
        return Edit(Footprint::experiment(experiment), [&experiment, &term, order] { set_background_term_order(experiment, term, order); });
    }
    static Edit background_origin(ExperimentBase& experiment, double origin) {
        return Edit(Footprint::experiment(experiment), [&experiment, origin] { set_background_origin(experiment, origin); });
    }
    static Edit background_domain(ExperimentBase& experiment, bool end, double value) {
        return Edit(Footprint::experiment(experiment), [&experiment, end, value] { set_background_domain(experiment, end, value); });
    }
    static Edit scattering_source(ExperimentBase& experiment, ScatteringSourceItem item, std::string token) {
        return Edit(Footprint::experiment(experiment), 
            [&experiment, item, token = std::move(token)] { select_scattering_source(experiment, item, token); });
    }
    // A site's ADP type, its values converted (change_adp_type): crysta computes the new values on a
    // copy, so a refusal writes nothing.
    static Edit adp_type(Structure& structure, AtomSite& site, std::string type) {
        return Edit(structure_footprint(structure), [&structure, &site, type = std::move(type)] { change_adp_type(structure, site, type); });
    }
    // A magnetic space group from crysta's table, its operators replacing the structure's (set_magnetic_space_group).
    static Edit magnetic_space_group(Structure& structure, std::string number_bns) {
        return Edit(structure_footprint(structure), [&structure, number_bns = std::move(number_bns)] { set_magnetic_space_group(structure, number_bns); });
    }
    // A structure's calculation method (select_calc_method) with the scale starts a switch to Rietveld gives its links,
    // one step to undo (edi ADR-0114 §2). `outcome`, when given, receives which links took a start.
    static Edit calc_method(Project& project, Structure& structure, std::string token,
                            const std::shared_ptr<CalcMethodOutcome>& outcome = nullptr) {
        return Edit(Footprint::document(), [&project, &structure, token = std::move(token), outcome] {
            CalcMethodOutcome done = select_calc_method(project, structure, token);
            if (outcome) *outcome = std::move(done);
        });
    }
    // Crystal or Magnetic (set_structure_magnetic).
    static Edit structure_magnetic(Structure& structure, bool magnetic) {
        return Edit(axes_footprint(structure), [&structure, magnetic] { set_structure_magnetic(structure, magnetic); });
    }
    // A Mode-based structure's amplitude: the values follow it (follow_mode_amplitudes).
    static Edit mode_amplitude(Structure& structure, ModeAmplitude& row, double value) {
        return Edit(structure_footprint(structure), [&structure, &row, value] {
            check_finite_mode_amplitude(row.value.spec, value);
            const double before = row.value.value.get();
            const Uncertainty before_uncertainty = row.value.uncertainty.get();
            const std::string before_text = row.value.given;
            put_value(row.value, value);
            try {
                (void)follow_mode_amplitudes(structure);
            } catch (const std::exception&) {
                // A refused amplitude leaves the structure as it was, and the refusal is the edit's.
                row.value.value = before;
                row.value.uncertainty = before_uncertainty;
                row.value.given = before_text;
                try {
                    (void)follow_mode_amplitudes(structure);
                } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) the value it had was the structure's
                }
                throw;
            }
        }).in_place();
    }
    // Change the enabled families in one edit, using this structure's parent record.
    static Edit mode_families(Structure& structure, std::vector<std::string> families,
                              std::vector<std::string>* changed_references = nullptr) {
        return Edit(Footprint::document(), [&structure, families = std::move(families), changed_references] {
            set_structure_mode_families(structure, families, changed_references);
        });
    }
    // The transform to the BNS standard (set_magnetic_setting).
    static Edit magnetic_setting(Structure& structure, std::string transform) {
        return Edit(axes_footprint(structure), [&structure, transform = std::move(transform)] { set_magnetic_setting(structure, transform); });
    }
    // The propagation vectors, checked as a whole (set_propagation_vectors).
    static Edit propagation_vectors(Structure& structure, std::vector<std::pair<std::string, std::string>> rows) {
        return Edit(structure_footprint(structure), [&structure, rows = std::move(rows)] { set_propagation_vectors(structure, rows); });
    }
    // Whether a site carries a magnetic moment (edi ADR-0078): marking it adds its moment row, all three
    // components zero; unmarking removes the row.
    // A site's element (set_site_type): its moment and the magnetic form factors follow it.
    static Edit site_type(Structure& structure, AtomSite& site, std::string type_symbol) {
        return Edit(structure_footprint(structure), [&structure, &site, type_symbol = std::move(type_symbol)] {
            check_structure_change(structure, [&](Structure& candidate) {
                set_site_type(candidate, candidate_site(candidate, site), type_symbol);
            });
            set_site_type(structure, site, type_symbol);
        });
    }
    static Edit moment_site(Structure& structure, const AtomSite& site, bool magnetic) {
        return removing(structure_footprint(structure), [&structure] { return structure.atom_sites.host(); },
                        [&structure, &site, magnetic] {
            const std::string form = magnetic ? new_moment_form(structure, site) : std::string();
            const auto update = [&](Structure& target) {
                auto& moments = target.atom_site_moment;
                const auto found = std::ranges::find_if(moments, [&](const auto& row) {
                    return row->id.value() == site.id.value();
                });
                if (magnetic && found == moments.end()) {
                    AtomSiteMoment moment;
                    moment.id = site.id.value();
                    moment.symmform = form;
                    moments.push_back(moment);
                } else if (!magnetic && found != moments.end()) {
                    moments.erase_at(static_cast<std::size_t>(found - moments.begin()));
                }
            };
            check_structure_change(structure, update);
            update(structure);
        });
    }
    // The magnetic ion of an atom type, whose form factor its moments take; empty: the type's default ion. The
    // type's form-factor row is added for an ion, and removed with its ion when nothing else in it is set.
    static Edit magnetic_ion(Structure& structure, std::string type_symbol, std::string ion) {
        return Edit(structure_footprint(structure), [&structure, type_symbol = std::move(type_symbol), ion = std::move(ion)] {
            MagneticFormFactor& row = form_factor_row(structure, type_symbol);
            row.ion = ion;
            fix_unusable_coefficients(structure, type_symbol);
            drop_default_form_factor(structure, type_symbol);
        });
    }
    // The form-factor approximation of an atom type: `j0`, `dipole` or `beyond_dipole`.
    static Edit magnetic_approximation(Structure& structure, std::string type_symbol, std::string approximation) {
        return Edit(structure_footprint(structure), [&structure, type_symbol = std::move(type_symbol), approximation = std::move(approximation)] {
            if (approximation != "j0" && approximation != "dipole" && approximation != "beyond_dipole") {
                throw std::invalid_argument("magnetic form-factor approximation '" + approximation +
                                            "' is none of j0, dipole and beyond_dipole");
            }
            form_factor_row(structure, type_symbol).approximation = approximation;
            // An unused coefficient keeps its value but no longer fits, in the same undo step.
            fix_unusable_coefficients(structure, type_symbol);
            drop_default_form_factor(structure, type_symbol);
        });
    }
    // The form-factor row of an atom type, added with the defaults when the structure has none.
    static MagneticFormFactor& form_factor_row(Structure& structure, const std::string& type_symbol) {
        for (const auto& row : structure.magnetic_form_factors) {
            if (row->id.value() == type_symbol) {
                return *row;
            }
        }
        MagneticFormFactor added;
        added.id = type_symbol;
        structure.magnetic_form_factors.push_back(added);
        return *structure.magnetic_form_factors.back();
    }
    // Removes an atom type's form-factor row when it holds only defaults: no ion, `j0`, every coefficient 0 and
    // fixed. Such a row means what no row means.
    static void drop_default_form_factor(Structure& structure, const std::string& type_symbol) {
        for (std::size_t at = 0; at < structure.magnetic_form_factors.size(); ++at) {
            MagneticFormFactor& row = *structure.magnetic_form_factors[at];
            if (row.id.value() != type_symbol) {
                continue;
            }
            const std::vector<Parameter*> coefficients = row.parameters();
            const bool plain = std::all_of(coefficients.begin(), coefficients.end(), [](const Parameter* c) {
                const double value = c->value;
                const bool free = c->free;
                return value == 0.0 && !free;
            });
            if (row.ion.value().empty() && row.approximation.value() == "j0" && plain) {
                structure.magnetic_form_factors.erase_at(at);
            }
            return;
        }
    }
    static Edit texture_axis_component(PrefOrient& row, detail::Written<int> PrefOrient::*component, int value) {
        return Edit(Footprint::document(), [&row, component, value] { set_texture_axis_component(row, component, value); });
    }

    // --- Renames ----------------------------------------------------------------------------------
    // An id (ItemKey) is refused by its collection before it is written.
    static Edit rename_experiment(Project& project, ExperimentBase& experiment, std::string name) {
        return Edit(Footprint::document(), [&project, &experiment, name = std::move(name)] {
            require_model_owner<BraggPdExperiment>(experiment.name, "the experiment");
            edi::rename_experiment(project, experiment, name);
        });
    }
    static Edit rename_atom_site(Structure& structure, AtomSite& site, std::string id) {
        return Edit(Footprint::document(), [&structure, &site, id = std::move(id)] {
            require_model_owner<AtomSite>(site.id, "the atom site");
            check_structure_change(structure, [&](Structure& candidate) {
                edi::rename_atom_site(candidate, candidate_site(candidate, site), id);
            });
            edi::rename_atom_site(structure, site, id);
        });
    }
    static Edit structure_name(Structure& structure, std::string name) {
        return Edit(Footprint::document(), [&structure, name = std::move(name)] {
            require_model_owner<Structure>(structure.name, "the structure");
            structure.name = name;
        });
    }
    // The structure a texture row corrects, which keys the row in its experiment's collection.
    static Edit texture_structure(PrefOrient& row, std::string id) {
        return Edit(Footprint::document(), [&row, id = std::move(id)] {
            require_model_owner<PrefOrient>(row.structure_id, "the texture row");
            row.structure_id = id;
        });
    }
    // The structure a linked-structure row names, which keys the row in its experiment's collection.
    static Edit link_structure(LinkedStructure& row, std::string id) {
        return Edit(Footprint::document(), [&row, id = std::move(id)] {
            require_model_owner<LinkedStructure>(row.structure_id, "the linked structure");
            row.structure_id = id;
        });
    }
    // A link added, retargeted or removed with its phase's size and strain rows, shared groups and aliases
    // (append_phase, retarget_phase, remove_phase).
    static Edit append_phase(Project& project, ExperimentBase& experiment, const LinkedStructure& link) {
        // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks): the std::function owns the capture.
        return Edit(Footprint::document(), [&project, &experiment, link = std::make_shared<LinkedStructure>(link)] {
            edi::append_phase(project, experiment, *link);
        });
    }
    static Edit retarget_phase(Project& project, ExperimentBase& experiment, LinkedStructure& row, std::string id) {
        return Edit(Footprint::document(), [&project, &experiment, &row, id = std::move(id)] {
            require_model_owner<LinkedStructure>(row.structure_id, "the linked structure");
            edi::retarget_phase(project, experiment, row, id);
        });
    }
    static Edit remove_phase(Project& project, ExperimentBase& experiment, std::size_t index) {
        return removing(Footprint::document(), [&project] { return &project; },
                        [&project, &experiment, index] { edi::remove_phase(project, experiment, index); });
    }
    // An alias's or a constraint's id, which keys it in the project's collection.
    static Edit rename_alias(ParameterAlias& alias, std::string id) {
        if (const auto* owner = alias.id.owner(); owner != nullptr && owner->host() != nullptr) {
            return change_relation_row(*owner->host(), &Project::aliases, alias,
                                       [id = std::move(id)](ParameterAlias& row) { row.id = id; });
        }
        return Edit(Footprint::relations(), [&alias, id = std::move(id)] {
            require_model_owner<ParameterAlias>(alias.id, "the alias");
            alias.id = id;
        });
    }
    static Edit alias_parameter(Project& project, ParameterAlias& alias, std::string name) {
        return Edit(Footprint::relations(), [&project, &alias, name = std::move(name)] {
            std::size_t at = 0;
            while (at < project.aliases.size() && project.aliases[at].get() != &alias) ++at;
            if (at == project.aliases.size()) throw std::invalid_argument("The alias is no longer in this project");
            if (!project.constraints.empty() && !project.structures.empty()) {
                Project candidate = project;
                candidate.aliases[at]->parameter_unique_name = name;
                complete_changed(project, candidate);
                readmit_shared(project, candidate);
            }
            alias.parameter_unique_name = name;
        });
    }
    static Edit rename_constraint(ParameterConstraint& constraint, std::string id) {
        if (const auto* owner = constraint.id.owner(); owner != nullptr && owner->host() != nullptr) {
            return change_relation_row(*owner->host(), &Project::constraints, constraint,
                                       [id = std::move(id)](ParameterConstraint& row) { row.id = id; });
        }
        return Edit(Footprint::relations(), [&constraint, id = std::move(id)] {
            require_model_owner<ParameterConstraint>(constraint.id, "the constraint");
            constraint.id = id;
        });
    }
    static Edit append_alias(Project& project, const ParameterAlias& alias) {
        // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks): the std::function owns the capture.
        return Edit(Footprint::relations(), [&project, alias = std::make_shared<ParameterAlias>(alias)] {
            check_relation_change(project, [&](Project& candidate) { candidate.aliases.push_back(*alias); });
            project.aliases.push_back(*alias);
        });
    }
    static Edit erase_alias(Project& project, std::size_t index) {
        return Edit(Footprint::relations(), [&project, index] {
            check_relation_change(project, [&](Project& candidate) { candidate.aliases.erase_at(index); });
            project.aliases.erase_at(index);
        });
    }
    // The free marks a constraint ended, back after it no longer sets them; one still set by a relation loses its mark
    // again when the relations are applied.
    static void free_again(Project& project, const std::vector<std::string>& names) {
        if (names.empty()) return;
        for (const NamedSlot& slot : named_slots(project))
            if (std::ranges::find(names, slot.unique_name) != names.end()) slot.parameter->free = true;
    }
    static Edit erase_constraint(Project& project, std::size_t index, std::vector<std::string> freed) {
        return Edit(Footprint::relations(), [&project, index, freed = std::move(freed)] {
            check_relation_change(project, [&](Project& candidate) { candidate.constraints.erase_at(index); });
            project.constraints.erase_at(index);
            free_again(project, freed);
        });
    }
    static Edit erase_constraint(Project& project, std::size_t index) {
        return Edit(Footprint::relations(), [&project, index] {
            check_relation_change(project, [&](Project& candidate) { candidate.constraints.erase_at(index); });
            project.constraints.erase_at(index);
        });
    }
    // A scan's extraction rules: a row added, removed or changed, its target and pattern checked first
    // (check_extract_target, check_extract_pattern). A required rule is a plain `assign`.
    static Edit append_extract_rule(Project& project, const SequentialExtractRule& row) {
        // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks): the std::function owns the capture.
        return Edit(Footprint::project({Section::Scan}), [&project, row = std::make_shared<SequentialExtractRule>(row)] {
            check_extract_target(project, nullptr, row->target);
            check_extract_pattern(row->pattern);
            project.sequential_fit.extract.push_back(std::make_shared<SequentialExtractRule>(*row));
        });
    }
    static Edit erase_extract_rule(Project& project, std::size_t index) {
        return erasing(project.sequential_fit.extract, index);
    }
    static Edit rename_extract_rule(SequentialExtractRule& rule, std::string id) {
        return Edit(Footprint::project({Section::Scan}), [&rule, id = std::move(id)] {
            require_model_owner<SequentialExtractRule>(rule.id, "the extraction rule");
            rule.id = id;
        });
    }
    static Edit extract_rule_target(Project& project, SequentialExtractRule& rule, std::string target) {
        return Edit(Footprint::project({Section::Scan}), [&project, &rule, target = std::move(target)] {
            check_extract_target(project, &rule, target);
            rule.target = target;
        });
    }
    static Edit extract_rule_pattern(SequentialExtractRule& rule, std::string pattern) {
        return Edit(Footprint::project({Section::Scan}), [&rule, pattern = std::move(pattern)] {
            check_extract_pattern(pattern);
            rule.pattern = pattern;
        });
    }
    // The rules as they were (an undo of one of these): the whole collection is built before it replaces the live one.
    static Edit restore_extract_rules(Project& project, std::vector<SequentialExtractRule> rows) {
        return Edit(Footprint::none(), [&project, rows = std::move(rows)] {
            std::vector<std::shared_ptr<SequentialExtractRule>> items;
            items.reserve(rows.size());
            for (const SequentialExtractRule& row : rows) items.push_back(std::make_shared<SequentialExtractRule>(row));
            ItemVec<SequentialExtractRule> prepared(std::move(items));
            project.sequential_fit.extract = std::move(prepared);
        });
    }
    // ADR-0087's switches, each the alias and constraint rows it writes or removes (edi/sharing.hpp): "Phase ratios
    // shared" for `experiment`'s set, and "Same for all experiments" for the leader's parameter `path`.
    static Edit phase_ratios_shared(Project& project, std::string experiment, bool on) {
        return Edit(Footprint::relations(), [&project, experiment = std::move(experiment), on] {
            check_relation_change(project, [&](Project& candidate) { share_phase_ratios(candidate, experiment, on); });
            share_phase_ratios(project, experiment, on);
        });
    }
    static Edit same_for_all_experiments(Project& project, std::string experiment, std::string path, bool on) {
        return Edit(Footprint::relations(), [&project, experiment = std::move(experiment), path = std::move(path), on] {
            const auto update = [&](Project& target) {
                if (on) share_across_experiments(target, experiment, path);
                else unshare_across_experiments(target, experiment, path);
            };
            check_relation_change(project, update);
            update(project);
        });
    }
    static Edit rename_scattering_length(Structure& structure, std::string from, std::string to) {
        return Edit(structure_footprint(structure), [&structure, from = std::move(from), to = std::move(to)] {
            edi::rename_scattering_length(structure, from, to);
        });
    }

    // --- Rows -------------------------------------------------------------------------------------
    // One row added to, or removed from, one of the model's collections, by its own row type: atom
    // sites, background points, texture rows, linked structures, aliases and constraints are added;
    // those, structures and experiments are removed. `erase` refuses a row that is not there.
    static Edit append(ItemVec<AtomSite>& rows, const AtomSite& row) { return appending(rows, row); }
    static Edit append(ItemVec<LineSegment>& rows, const LineSegment& row) { return appending(rows, row); }
    static Edit append(ItemVec<PrefOrient>& rows, const PrefOrient& row) { return appending(rows, row); }
    static Edit append(ItemVec<LinkedStructure>& rows, const LinkedStructure& row) { return appending(rows, row); }
    // A structure's size and strain row and its models' coefficients (ADR-0129); the tokens are assign edits.
    static Edit append(ItemVec<SampleBroadening>& rows, const SampleBroadening& row) { return appending(rows, row); }
    static Edit append(ItemVec<SizeCoefficient>& rows, const SizeCoefficient& row) { return appending(rows, row); }
    static Edit append(ItemVec<StrainCoefficient>& rows, const StrainCoefficient& row) { return appending(rows, row); }
    static Edit append(ItemVec<ParameterAlias>& rows, const ParameterAlias& row) {
        if (Project* project = rows.host()) return append_alias(*project, row);
        return appending(rows, row);
    }
    static Edit append(ItemVec<ParameterConstraint>& rows, const ParameterConstraint& row) {
        if (Project* project = rows.host()) {
            // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks): the std::function owns the capture.
            return Edit(Footprint::document(), [project, row = std::make_shared<ParameterConstraint>(row)] {
                check_relation_change(*project, [&](Project& candidate) { candidate.constraints.push_back(*row); });
                project->constraints.push_back(*row);
            });
        }
        return appending(rows, row);
    }
    // A site of a structure goes with its tensor row (erase_atom_site); any other row alone.
    static Edit erase(ItemVec<AtomSite>& rows, std::size_t index) {
        if (Structure* structure = rows.holder()) {
            return erase_atom_site(*structure, index);
        }
        return erasing(rows, index);
    }
    // A copy of a site under a new id, with a copy of its tensor row when it has one.
    static Edit duplicate_atom_site(Structure& structure, const AtomSite& source, std::string id) {
        return Edit(Footprint::document(), [&structure, &source, id = std::move(id)] {
            for (const auto& existing : structure.atom_sites) {
                if (existing->id.value() == id) {
                    throw std::invalid_argument("an atom site labelled '" + detail::printable_id(id) +
                                                "' is already in the structure");
                }
            }
            AtomSite site = source;
            site.id = id;
            std::optional<AtomSiteAniso> tensor;
            for (const auto& row : structure.atom_site_aniso) {
                if (row->id.value() == source.id.value()) {
                    tensor = *row;
                    tensor->id = id;
                }
            }
            const auto append_site = [&](Structure& target) {
                target.atom_sites.push_back(site);
                if (tensor) target.atom_site_aniso.push_back(*tensor);
            };
            check_structure_change(structure, append_site);
            append_site(structure);
        });
    }
    // An atom site and, when it is anisotropic, its tensor row: the row would otherwise name no site.
    static Edit erase_atom_site(Structure& structure, std::size_t index) {
        return removing(Footprint::document(), [&structure] { return structure.atom_sites.host(); }, [&structure, index] {
            if (index >= structure.atom_sites.size()) {
                throw std::out_of_range("no atom site at row " + std::to_string(index));
            }
            const std::string id = structure.atom_sites[index]->id.value();
            std::optional<std::size_t> tensor;
            for (std::size_t row = 0; row < structure.atom_site_aniso.size(); ++row) {
                if (structure.atom_site_aniso[row]->id.value() == id) {
                    tensor = row;
                }
            }
            std::optional<std::size_t> moment;
            for (std::size_t row = 0; row < structure.atom_site_moment.size(); ++row) {
                if (structure.atom_site_moment[row]->id.value() == id) {
                    moment = row;
                }
            }
            const auto erase_site = [&](Structure& target) {
                target.atom_sites.erase_at(index);
                if (tensor) target.atom_site_aniso.erase_at(*tensor);
                if (moment) target.atom_site_moment.erase_at(*moment);
            };
            check_structure_change(structure, erase_site);
            erase_site(structure);
        });
    }
    static Edit erase(ItemVec<LineSegment>& rows, std::size_t index) { return erasing(rows, index); }
    static Edit erase(ItemVec<PolynomialTerm>& rows, std::size_t index) { return erasing(rows, index); }
    static Edit erase(ItemVec<PrefOrient>& rows, std::size_t index) { return erasing(rows, index); }
    static Edit erase(ItemVec<SampleBroadening>& rows, std::size_t index) { return erasing(rows, index); }
    static Edit erase(ItemVec<SizeCoefficient>& rows, std::size_t index) { return erasing(rows, index); }
    static Edit erase(ItemVec<StrainCoefficient>& rows, std::size_t index) { return erasing(rows, index); }
    static Edit erase(ItemVec<LinkedStructure>& rows, std::size_t index) { return erasing(rows, index); }
    static Edit erase(ItemVec<ParameterAlias>& rows, std::size_t index) {
        if (Project* project = rows.host()) return erase_alias(*project, index);
        return erasing(rows, index);
    }
    static Edit erase(ItemVec<ParameterConstraint>& rows, std::size_t index) {
        if (Project* project = rows.host()) return erase_constraint(*project, index);
        return erasing(rows, index);
    }
    static Edit erase(ItemVec<Structure>& rows, std::size_t index) { return erasing(rows, index); }
    // A row-level removal cannot see the project's scan declaration: the app removes experiments through
    // erase_experiment, which keeps a scan's one template experiment.
    static Edit erase(ItemVec<BraggPdExperiment>& rows, std::size_t index) { return erasing(rows, index); }
    /// Rename a background row under its collection's uniqueness rule.
    static Edit background_id(LineSegment& point, std::string id) {
        return Edit(Footprint::document(), [&point, id = std::move(id)] { point.id = id; });
    }
    static Edit background_id(PolynomialTerm& term, std::string id) {
        return Edit(Footprint::document(), [&term, id = std::move(id)] { term.id = id; });
    }
    /// Rename an exclusion row under its collection's uniqueness rule.
    static Edit excluded_region_id(ExcludedRegion& region, std::string id) {
        return Edit(Footprint::document(), [&region, id = std::move(id)] { region.id = id; });
    }
    static Edit append_excluded_region(ExperimentBase& experiment, double start, double end) {
        return appending(experiment.excluded_regions, ExcludedRegion(start,end));
    }
    // Several regions at once, one edit and so one Undo step (a time-of-flight pattern's two detected ends, edi ADR-0126).
    static Edit append_excluded_regions(ExperimentBase& experiment, std::vector<std::pair<double, double>> regions) {
        return Edit(Footprint::experiment(experiment), ResultOperation{}, [&experiment, regions = std::move(regions)] {
            ExcludedRegion* last = nullptr;
            for (const auto& [start, end] : regions) {
                auto inserted = std::make_shared<ExcludedRegion>(start, end);
                experiment.excluded_regions.push_back(inserted);
                last = inserted.get();
            }
            return AppliedResult{nullptr, nullptr, nullptr, last};
        });
    }
    static Edit erase_excluded_region(ExperimentBase& experiment, std::size_t row) {
        return Edit(Footprint::experiment(experiment), [&experiment, row] { require_region(experiment, row); experiment.excluded_regions.erase_at(row); });
    }
    static Edit excluded_region_bound(ExperimentBase& experiment, std::size_t row, bool end, double value) {
        return Edit(Footprint::experiment(experiment), [&experiment, row, end, value] {
            require_region(experiment, row);
            auto& region = *experiment.excluded_regions[row];
            (end ? region.second : region.first) = value;
        });
    }
    // A single crystal's region is on its d or sin(theta)/lambda axis, named on every row.
    static Edit append_excluded_region(ExperimentBase& experiment, double start, double end, const std::string& axis) {
        ExcludedRegion region(start, end);
        region.axis = check_excluded_region_axis(experiment, axis);
        return appending(experiment.excluded_regions, region);
    }
    // A whole row as it was entered, one edit and so one Undo step: at `row`, or added after the last one.
    static Edit excluded_region_row(ExperimentBase& experiment, std::optional<std::size_t> row, ExcludedRegion entered) {
        if (experiment.reflections || !entered.axis.value().empty()) entered.axis = check_excluded_region_axis(experiment, entered.axis.value());
        if (!row) return appending(experiment.excluded_regions, entered);
        return Edit(Footprint::experiment(experiment), [&experiment, at = *row, id = entered.id.value(), first = entered.first.get(), second = entered.second.get(), axis = entered.axis.value()] {
            require_region(experiment, at);
            auto& region = *experiment.excluded_regions[at];
            if (region.id.value() != id) region.id = id;  // the one part that can be refused
            region.first = first;
            region.second = second;
            if (!axis.empty()) region.axis = axis;
        });
    }
    static Edit excluded_region_axis(ExperimentBase& experiment, std::size_t row, std::string axis) {
        return Edit(Footprint::experiment(experiment), [&experiment, row, axis = std::move(axis)] {
            require_region(experiment, row);
            const std::string checked = check_excluded_region_axis(experiment, axis);
            experiment.excluded_regions[row]->axis = checked;
        });
    }
    // A single crystal's reflection left out by its indices, or put back, by the class the admission groups it in
    // (its merge mode's equivalents; the signed indices themselves without merging): every stored exclusion of that
    // class is erased, whatever representative it was written as, and when none is the clicked indices are added.
    static Edit toggle_excluded_reflection(Project& project, ExperimentBase& experiment, int h, int k, int l) {
        return Edit(Footprint::document(), [&project, &experiment, h, k, l] {
            if (!experiment.reflections) {
                throw std::invalid_argument("only a single crystal leaves out reflections by their indices");
            }
            std::size_t index = project.experiments.size();
            for (std::size_t i = 0; i < project.experiments.size(); ++i) {
                if (project.experiments[i].get() == &experiment) index = i;
            }
            if (index == project.experiments.size()) {
                throw std::invalid_argument("the experiment is not in the project");
            }
            // Every class is found before anything is written, so a refusal changes nothing.
            const auto clicked = reflection_class(project, index, {h, k, l});
            std::vector<std::size_t> matching;
            for (std::size_t row = 0; row < experiment.excluded_reflections.size(); ++row) {
                const auto& held = *experiment.excluded_reflections[row];
                if (reflection_class(project, index, {held.index_h.get(), held.index_k.get(), held.index_l.get()}) ==
                    clicked) {
                    matching.push_back(row);
                }
            }
            if (matching.empty()) {
                experiment.excluded_reflections.push_back(std::make_shared<ExcludedReflection>(h, k, l));
                return;
            }
            for (auto row = matching.rbegin(); row != matching.rend(); ++row) {
                experiment.excluded_reflections.erase_at(*row);
            }
        });
    }
    static Edit erase_excluded_reflection(ExperimentBase& experiment, std::size_t row) {
        return Edit(Footprint::experiment(experiment), [&experiment, row] {
            if (row >= experiment.excluded_reflections.size()) {
                throw std::out_of_range("the experiment has no excluded reflection " + std::to_string(row));
            }
            experiment.excluded_reflections.erase_at(row);
        });
    }
    // A single crystal's merge mode and absences setting; empty clears.
    static Edit reflns_merge(ExperimentBase& experiment, std::optional<std::string> mode) {
        return Edit(Footprint::experiment(experiment), [&experiment, mode = std::move(mode)] { set_reflns_merge(experiment, mode); }).in_place();
    }
    static Edit reflns_absences(ExperimentBase& experiment, std::optional<std::string> absences) {
        return Edit(Footprint::experiment(experiment), [&experiment, absences = std::move(absences)] { set_reflns_absences(experiment, absences); }).in_place();
    }
    // An edit followed by the experiment's common scale factor: its enabled phase scales multiplied by the factor
    // that brings its calculation to its data's level, so the two are one step to undo. `experiment` names the
    // target unless the edit reports the experiment it produced (Load data replaces it).
    // `scaled`, when given, receives what the factor did (applied, a background point started, the peaks' overlap).
    static Edit rescaled(Project& project, const ExperimentBase& experiment, Edit change,
                         const std::shared_ptr<CommonScaleOutcome>& scaled = nullptr) {
        Footprint footprint = change.footprint_ | Footprint::every({Section::Links, Section::Background});  // before the capture takes it
        // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks): the std::function owns the lambda; the analyzer does not follow libc++'s release of it
        Edit edit(std::move(footprint), ResultOperation{}, [&project, &experiment, change = std::move(change), scaled] {
            AppliedResult applied = change.run();
            const ExperimentBase* target = applied.experiment != nullptr ? applied.experiment : &experiment;
            CommonScaleOutcome done;
            for (std::size_t index = 0; index < project.experiments.size(); ++index) {
                if (project.experiments[index].get() == target) {
                    done = apply_common_scale(project, index);
                    break;
                }
            }
            if (scaled) *scaled = done;
            return applied;
        });
        edit.owner_ = [&project] { return &project; };
        return edit;
    }
    // No change of its own: the common scale alone (the Estimate beside Add linked structure), wrapped by rescaled.
    static Edit unchanged() { return Edit(Footprint::none(), [] {}); }
    // A space-group setting chosen whole (assign_space_group_setting): name, code and IT number never contradict
    // one another. Validate the magnetic edit before updating the derived reflection and broadening rows.
    static Edit space_group_setting(SpaceGroup& group, SpaceGroupSettingName setting, bool declare_number) {
        return space_group_change(group, [setting = std::move(setting), declare_number](SpaceGroup& next) {
            assign_space_group_setting(next, setting, declare_number);
        });
    }
    static Edit space_group_name(SpaceGroup& group, std::string name) {
        return space_group_change(group, [name = std::move(name)](SpaceGroup& next) { next.name_h_m = name; });
    }
    static Edit space_group_code(SpaceGroup& group, std::string code) {
        return space_group_change(group, [code = std::move(code)](SpaceGroup& next) { next.coord_system_code = code; });
    }
    static Edit space_group_number(SpaceGroup& group, std::optional<int> number) {
        return space_group_change(group, [number](SpaceGroup& next) { next.it_number = number; });
    }
    static Edit wyckoff_letter(Structure& structure, AtomSite& site, std::string letter) {
        return Edit(structure_footprint(structure), [&structure, &site, letter = std::move(letter)] {
            check_structure_change(structure, [&](Structure& candidate) {
                candidate_site(candidate, site).wyckoff_letter = letter;
            });
            site.wyckoff_letter = letter;
        });
    }
    // A structure's declared scattering length: set (declaring it when it is new) or removed. The map is
    // one recorded field, written through its `modify`. Setting refuses, before any change, a length that would give
    // deuterium two values under its two spellings; removing cannot refuse.
    using Lengths = std::map<std::string, double>;
    static Edit scattering_length(Structure& structure, std::string symbol, double length) {
        return Edit(structure_footprint(structure), [&structure, symbol = std::move(symbol), length] {
            Lengths next = structure.scattering_lengths_fm;
            next[symbol] = length;
            check_deuterium_lengths(next, "the scattering-length table");
            structure.scattering_lengths_fm.modify([&symbol, length](Lengths& lengths) { lengths[symbol] = length; });
        });
    }
    static Edit erase_scattering_length(Structure& structure, std::string symbol) {
        return Edit(structure_footprint(structure), [&structure, symbol = std::move(symbol)] {
            structure.scattering_lengths_fm.modify([&symbol](Lengths& lengths) { lengths.erase(symbol); });
        });
    }

    // A structure's bond rule for one element pair: declared, replacing any rule the pair had, or removed (`rule`
    // empty), which returns the pair to the automatic rule. Declaring refuses, before any change, a rule crysta
    // refuses; removing cannot refuse.
    static Edit bond_rule(Structure& structure, ElementPair pair, std::optional<BondRule> rule) {
        return Edit(structure_footprint(structure), [&structure, pair = std::move(pair), rule] {
            if (rule) {
                if (const std::string why = bond_rule_refusal(pair, *rule); !why.empty()) {
                    throw std::invalid_argument("bond rule: " + why);
                }
            }
            structure.geom.bond_rules.modify([&pair, &rule](std::map<ElementPair, BondRule>& rules) {
                if (rule) {
                    rules[pair] = *rule;
                } else {
                    rules.erase(pair);
                }
            });
        });
    }

    // --- Loaded blocks ----------------------------------------------------------------------------
    // A loaded structure added (add_loaded_structure's rule: its name is not taken).
    static Edit add_structure(Project& project, const Structure& structure) {
        return Edit(Footprint::document(), ResultOperation{}, [&project, structure = std::make_shared<Structure>(structure)] {
            add_loaded_structure(project, *structure);
            const auto* inserted=project.structures.back().get();
            return AppliedResult{inserted, nullptr,
                inserted->atom_sites.size()==1?inserted->atom_sites[0].get():nullptr};
        });
    }
    // The magnetic popup's Add (edi ADR-0078): the prepared candidate structures, each powder experiment's links to
    // them with only the first enabled, its parent's link disabled, and the carried texture rows and isotropic size and strain terms, all or none.
    // The parent link's free scale and texture move to the first child: free there, fixed on the parent (owner,
    // 2026-11-27), and Undo restores both.
    static Edit add_magnetic_candidates(Project& project, std::shared_ptr<const PreparedMagneticCandidates> prepared) {
        return Edit(Footprint::document(), [&project, prepared = std::move(prepared)] {
            validate_magnetic_add(project, *prepared);
            place_magnetic_candidates(project, *prepared);
        });
    }

    // Validate a snapshot off the owner thread. The returned edit still checks the live model before writing.
    static std::function<Edit(Project&)> prepare_magnetic_add(const WorkSnapshot& snapshot,
                                                             const PreparedMagneticCandidates& batch) {
        auto prepared = std::make_shared<const PreparedMagneticCandidates>(batch);
        validate_magnetic_add(snapshot.project, *prepared);
        return [stamps = snapshot.stamps, prepared = std::move(prepared)](Project& project) {
            return Edit(Footprint::document(), [&project, stamps, prepared] {
                if (!unchanged_since(project, stamps))
                    throw std::invalid_argument("the project changed during magnetic preparation; add again");
                place_magnetic_candidates(project, *prepared);
            });
        };
    }

    static void validate_magnetic_add(const Project& project, const PreparedMagneticCandidates& prepared) {
        check_magnetic_candidates(project, prepared);  // the whole batch, before any of it lands
        // The whole resulting constraint graph, by the validator a user's edit is checked with: every problem
        // crysta reports, compared with the project's own as a multiset, so a new problem behind a
        // retained one still counts. A problem the project already had is the user's to repair and does not
        // block Add.
        Project probe(project);
        place_magnetic_candidates(probe, prepared);
        const std::vector<std::string> added = added_problems(relation_problems(project), relation_problems(probe));
        if (!added.empty()) {
            throw std::invalid_argument("The aliases and constraints would no longer hold: " + added.front());
        }
        // The relations the batch adds or changes, checked on their own whatever the old ones' state: a copy of the
        // prospective project keeping only the affected declarations must compile and complete in crysta. Affected
        // are the new aliases, the old ones the batch binds (an alias left unresolved by a removed child that this
        // Add brings back), every alias bound to a parameter one of those names, and every constraint naming any of
        // them. A copied self-cycle or a parameter with two writers refuses here, with nothing changed; an
        // unrelated original error names none of them and stays for the user to repair.
        {
            const auto named_by = [](const std::string& expression) {
                std::vector<std::string> out;
                try {
                    const crysta::ConstraintStatement statement = crysta::parse_constraint(expression);
                    out.push_back(statement.lhs);
                    out.insert(out.end(), statement.rhs.references().begin(), statement.rhs.references().end());
                } catch (const std::invalid_argument&) {
                }
                return out;
            };
            std::set<std::string> old_aliases, old_constraints;
            for (const auto& alias : project.aliases) old_aliases.insert(alias->id.value());
            for (const auto& constraint : project.constraints) old_constraints.insert(constraint->id.value());
            const ActiveView before_view(project), after_view(probe);
            std::set<std::string> affected;
            std::set<const Parameter*> touched;
            for (const auto& alias : probe.aliases) {
                const std::string& id = alias->id.value();
                const Parameter* now = after_view.resolve(alias->parameter_unique_name.value());
                const bool fresh = !old_aliases.contains(id);
                const bool bound = !fresh && now != nullptr &&
                                   before_view.resolve(alias->parameter_unique_name.value()) == nullptr;
                if (fresh || bound) {
                    affected.insert(id);
                    if (now != nullptr) touched.insert(now);
                }
            }
            // Every rule downstream or upstream of an affected alias, to a fixed point: a rule naming an
            // affected alias makes every alias it names affected, and each of those brings the aliases bound to
            // its parameter and the rules naming them, so a value computed from a rebound alias through retained
            // rules is evaluated too.
            std::vector<ItemVec<ParameterConstraint>::Ptr> checked;
            std::set<std::string> named;
            std::set<std::string> taken;
            for (bool grew = true; grew;) {
                grew = false;
                for (const auto& alias : probe.aliases)
                    if (!affected.contains(alias->id.value()) &&
                        touched.contains(after_view.resolve(alias->parameter_unique_name.value()))) {
                        affected.insert(alias->id.value());
                        grew = true;
                    }
                for (const auto& constraint : probe.constraints) {
                    if (taken.contains(constraint->id.value())) continue;
                    // An inactive rule produces and consumes no value in the evaluated graph: the
                    // walk follows active rules only; the saved inactive rows stay as they are, and the whole
                    // graph's diagnostics above still see them.
                    if (!constraint->enabled.get()) continue;
                    const bool fresh = !old_constraints.contains(constraint->id.value());
                    const std::vector<std::string> aliases = named_by(constraint->expression.value());
                    if (fresh && aliases.empty())
                        throw std::invalid_argument("the added structures' texture constraint '" + constraint->id.value() +
                                                    "' does not parse");
                    const bool relevant = fresh || std::any_of(aliases.begin(), aliases.end(), [&](const std::string& id) {
                                                       return affected.contains(id);
                                                   });
                    if (!relevant) continue;
                    taken.insert(constraint->id.value());
                    checked.push_back(std::make_shared<ParameterConstraint>(*constraint));  // the delta's own rows
                    named.insert(aliases.begin(), aliases.end());
                    for (const std::string& id : aliases) {
                        if (!affected.insert(id).second) continue;
                        grew = true;
                        for (const auto& alias : probe.aliases)
                            if (alias->id.value() == id)
                                if (const Parameter* on = after_view.resolve(alias->parameter_unique_name.value()))
                                    touched.insert(on);
                    }
                }
            }
            std::vector<ItemVec<ParameterAlias>::Ptr> kept;
            for (const auto& alias : probe.aliases)
                if (affected.contains(alias->id.value()) || named.contains(alias->id.value()))
                    kept.push_back(std::make_shared<ParameterAlias>(*alias));
            if (!checked.empty() || !affected.empty()) {
                Project delta(probe);
                delta.aliases.assign(std::move(kept));
                delta.constraints.assign(std::move(checked));
                try {
                    complete_relations(delta);
                } catch (const std::exception& broken) {
                    throw std::invalid_argument(std::string("the added structures' texture relations would not hold: ") +
                                                broken.what());
                }
            }
        }
        if (detail::has_magnetic_mode_families(project) || detail::has_magnetic_mode_families(probe)) {
            (void)apply_relations(probe);
            detail::check_mode_amplitude_edit(project, probe);
        }
    }
    static void place_magnetic_candidates(Project& project, const PreparedMagneticCandidates& prepared) {
        std::vector<ItemVec<Structure>::Ptr> structures(project.structures.begin(), project.structures.end());
        for (const auto& structure : prepared.children()) structures.push_back(std::make_shared<Structure>(*structure));
        std::vector<std::vector<ItemVec<LinkedStructure>::Ptr>> links;
        std::vector<std::vector<ItemVec<PrefOrient>::Ptr>> texture;
        std::vector<std::vector<ItemVec<SampleBroadening>::Ptr>> broadening;
        // A link or texture row with no id is the parent's while the parent is the project's one structure; it is
        // written with the parent's id before the children make that ambiguous.
        const bool lone = project.structures.size() == 1 && project.structures.front()->name.value() == prepared.parent;
        const auto parents = [&](const std::string& id) { return id == prepared.parent || (id.empty() && lone); };
        for (std::size_t e = 0; e < project.experiments.size(); ++e) {
            const auto& experiment = project.experiments[e];
            auto& kept_links = links.emplace_back();
            for (const auto& link : experiment->linked_structures) {
                auto row = std::make_shared<LinkedStructure>(*link);
                if (parents(row->structure_id.value())) {
                    row->structure_id = prepared.parent;
                    row->enabled = false;
                    row->scale.free = false;
                }
                kept_links.push_back(std::move(row));
            }
            for (const auto& add : prepared.links) {
                if (add.experiment != e) continue;
                auto row = std::make_shared<LinkedStructure>();
                row->structure_id = add.structure;
                row->scale.value = add.scale;
                row->scale.free = add.scale_free;
                row->enabled = add.enabled;
                kept_links.push_back(std::move(row));
            }
            auto& kept_texture = texture.emplace_back();
            for (const auto& held : experiment->preferred_orientation) {
                auto row = std::make_shared<PrefOrient>(*held);
                if (parents(row->structure_id.value())) {
                    row->structure_id = prepared.parent;
                    row->march_r.free = false;
                    row->march_random_fract.free = false;
                }
                kept_texture.push_back(std::move(row));
            }
            for (const auto& add : prepared.textures) {
                if (add.experiment != e) continue;
                auto row = std::make_shared<PrefOrient>();
                row->structure_id = add.structure;
                row->march_r.value = add.march_r;
                row->march_r.free = add.march_r_free;
                row->march_random_fract.value = add.march_random_fract;
                row->march_random_fract.free = add.march_random_fract_free;
                row->march_r.uncertainty = add.march_r_uncertainty;
                row->march_random_fract.uncertainty = add.march_random_fract_uncertainty;
                row->index_h = add.axis[0];
                row->index_k = add.axis[1];
                row->index_l = add.axis[2];
                kept_texture.push_back(std::move(row));
            }
            // The sample is the same one, so each child has the parent's isotropic size and strain (ADR-0129); the
            // other models refused at preparation. A term shared with other phases stays as free as they are.
            auto& kept_broadening = broadening.emplace_back();
            std::vector<ItemVec<SampleBroadening>::Ptr> added_broadening;
            for (const auto& held : experiment->sample_broadening) {
                auto row = std::make_shared<SampleBroadening>(*held);
                if (parents(row->structure_id.value())) {
                    row->structure_id = prepared.parent;
                    for (const auto& add : prepared.links) {
                        if (add.experiment != e) continue;
                        added_broadening.push_back(std::make_shared<SampleBroadening>(*held));
                        added_broadening.back()->structure_id = add.structure;
                    }
                    for (const auto term : kIsotropicTerms)
                        if (!parametric_shared(project, (*held).*term)) ((*row).*term).free = false;
                }
                kept_broadening.push_back(std::move(row));
            }
            kept_broadening.insert(kept_broadening.end(), added_broadening.begin(), added_broadening.end());
        }
        // The parent's own texture, size and strain parameters, by identity: an alias is the parent's only when it
        // resolves to one.
        std::set<const Parameter*> carried;
        for (const auto& experiment : project.experiments) {
            for (const auto& row : experiment->preferred_orientation)
                if (parents(row->structure_id.value())) {
                    carried.insert(&row->march_r);
                    carried.insert(&row->march_random_fract);
                }
            for (const auto& row : experiment->sample_broadening)
                if (parents(row->structure_id.value()))
                    for (const auto term : kIsotropicTerms) carried.insert(&((*row).*term));
        }
        carry_phase_relations(project, prepared, carried);
        for (std::size_t i = 0; i < project.experiments.size(); ++i) {
            project.experiments[i]->linked_structures.assign(std::move(links[i]));
            project.experiments[i]->preferred_orientation.assign(std::move(texture[i]));
            project.experiments[i]->sample_broadening.assign(std::move(broadening[i]));
        }
        project.structures.assign(std::move(structures));
    }
    // The relations of the parent's texture, size and strain, carried to each child's own parameters. Only a
    // constraint that sets one of the parent's is copied, as one setting the child's: its target is
    // then a new parameter, so no target gains a second writer. One that the parent's value drives elsewhere stays
    // single. An alias's parameter keeps its experiment and field; only the phase part names the child.
    static void carry_phase_relations(Project& project, const PreparedMagneticCandidates& prepared,
                                      const std::set<const Parameter*>& carried) {
        const auto split = [](const std::string& text) {
            std::vector<std::string> parts;
            std::size_t start = 0;
            for (std::size_t dot; (dot = text.find('.', start)) != std::string::npos; start = dot + 1)
                parts.push_back(text.substr(start, dot - start));
            parts.push_back(text.substr(start));
            return parts;
        };
        std::vector<std::string> children;
        for (const auto& link : prepared.links)
            if (std::find(children.begin(), children.end(), link.structure) == children.end())
                children.push_back(link.structure);
        std::map<std::string, std::vector<std::string>> parent_aliases;  // alias id -> its parameter name's parts
        const ActiveView view(project);
        for (const auto& alias : project.aliases) {
            // Only an alias that resolves to one of the parent's carried parameters is the parent's: one naming a missing
            // bank or anything else is left as it is, never multiplied.
            if (!carried.contains(view.resolve(alias->parameter_unique_name.value()))) continue;
            const std::vector<std::string> parts = split(alias->parameter_unique_name.value());
            // The phase part is the structure's name (the long form) or its datablock key (the short form).
            if (parts.size() >= 2 &&
                (parts[parts.size() - 2] == prepared.parent ||
                 parts[parts.size() - 2] == datablock_key(prepared.parent, "structure")))
                parent_aliases[alias->id.value()] = parts;
        }
        if (parent_aliases.empty() || children.empty()) return;
        const auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; };
        // The tokens of an expression: identifiers (dots allowed) and the characters between them.
        const auto tokens = [&word](const std::string& text) {
            std::vector<std::pair<std::string, bool>> out;
            for (std::size_t i = 0; i < text.size();) {
                if (!word(text[i])) {
                    out.emplace_back(std::string(1, text[i++]), false);
                    continue;
                }
                std::size_t end = i;
                while (end < text.size() && (word(text[end]) || text[end] == '.')) ++end;
                out.emplace_back(text.substr(i, end - i), true);
                i = end;
            }
            return out;
        };
        // The constraints that set a carried parameter: the first identifier, before '=', is its alias. Only a
        // sound rule is copied: every alias it names exists and resolves to a parameter. A rule that names an
        // undeclared or unresolved alias stays the user's to repair and is never multiplied.
        std::map<std::string, const ParameterAlias*> declared;
        for (const auto& alias : project.aliases) declared[alias->id.value()] = alias.get();
        const auto sound = [&](const std::string& expression) {
            // crysta's own grammar: an unknown function or a malformed rule does not parse.
            std::vector<std::string> named;
            try {
                const crysta::ConstraintStatement statement = crysta::parse_constraint(expression);
                named.push_back(statement.lhs);
                named.insert(named.end(), statement.rhs.references().begin(), statement.rhs.references().end());
            } catch (const std::invalid_argument&) {
                return false;
            }
            for (const std::string& alias : named) {
                const auto found = declared.find(alias);
                if (found == declared.end() || view.resolve(found->second->parameter_unique_name.value()) == nullptr)
                    return false;
            }
            return true;
        };
        std::vector<const ParameterConstraint*> setting;
        for (const auto& constraint : project.constraints) {
            for (const auto& [token, is_name] : tokens(constraint->expression.value())) {
                if (!is_name) continue;
                if (parent_aliases.contains(token) && sound(constraint->expression.value()))
                    setting.push_back(constraint.get());
                break;
            }
        }
        std::set<std::string> taken;
        for (const auto& alias : project.aliases) taken.insert(alias->id.value());
        for (const auto& constraint : project.constraints) taken.insert(constraint->id.value());
        // An identifier the expression grammar reads: letters, digits and underscores, as a phase name may hold other
        // characters.
        const auto safe_id = [](std::string text) {
            for (char& c : text)
                if (!(std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_')) c = '_';
            return text;
        };
        const auto fresh = [&taken](const std::string& base) {
            std::string id = base;
            for (int n = 2; taken.contains(id); ++n) id = base + "_" + std::to_string(n);
            taken.insert(id);
            return id;
        };
        std::vector<ItemVec<ParameterAlias>::Ptr> aliases(project.aliases.begin(), project.aliases.end());
        std::vector<ItemVec<ParameterConstraint>::Ptr> constraints(project.constraints.begin(), project.constraints.end());
        for (const std::string& child : children) {
            std::map<std::string, std::string> renamed;  // parent alias id -> the child's
            for (const auto& [id, parts] : parent_aliases) {
                std::string spelled;
                // The child's phase part in the same form as the parent's.
                const std::string phase =
                    parts[parts.size() - 2] == prepared.parent ? child : datablock_key(child, "structure");
                for (std::size_t i = 0; i < parts.size(); ++i)
                    spelled += (i ? "." : "") + (i + 2 == parts.size() ? phase : parts[i]);
                auto alias = std::make_shared<ParameterAlias>();
                const std::string child_id = fresh(id + "_" + safe_id(child));
                renamed[id] = child_id;
                alias->id = child_id;
                alias->parameter_unique_name = spelled;
                aliases.push_back(std::move(alias));
            }
            for (const ParameterConstraint* constraint : setting) {
                std::string out;
                for (const auto& [token, is_name] : tokens(constraint->expression.value())) {
                    const auto hit = is_name ? renamed.find(token) : renamed.end();
                    out += hit != renamed.end() ? hit->second : token;
                }
                auto copy = std::make_shared<ParameterConstraint>(*constraint);
                copy->id = fresh(constraint->id.value() + "_" + safe_id(child));
                copy->expression = out;
                constraints.push_back(std::move(copy));
            }
        }
        project.aliases.assign(std::move(aliases));
        project.constraints.assign(std::move(constraints));
    }
    // A structure removed with every experiment's link to it and texture row for it, all or none.
    static Edit remove_structure(Project& project, std::size_t index) {
        return removing(Footprint::document(), [&project] { return &project; }, [&project, index] {
            if (index >= project.structures.size()) {
                throw std::out_of_range("the project has no structure " + std::to_string(index));
            }
            const std::string name = spelled_structure(project.structures[index]->name.value());
            // Its phases' shared groups and the aliases reading them move to the next phase first.
            remove_structure_phases(project, project.structures[index]->name.value());
            std::vector<ItemVec<Structure>::Ptr> structures(project.structures.begin(), project.structures.end());
            structures.erase(structures.begin() + static_cast<std::ptrdiff_t>(index));
            std::vector<std::vector<ItemVec<LinkedStructure>::Ptr>> links;
            std::vector<std::vector<ItemVec<PrefOrient>::Ptr>> texture;
            std::vector<std::vector<ItemVec<ExtractedIntensity>::Ptr>> extracted;
            std::vector<std::vector<ItemVec<SampleBroadening>::Ptr>> broadening;
            std::vector<std::vector<ItemVec<MicrostructureShape>::Ptr>> shape;
            std::vector<std::vector<ItemVec<SizeCoefficient>::Ptr>> size;
            std::vector<std::vector<ItemVec<StrainCoefficient>::Ptr>> strain;
            for (const auto& experiment : project.experiments) {
                auto& kept_links = links.emplace_back();
                for (const auto& link : experiment->linked_structures) {
                    if (spelled_structure(link->structure_id.value()) != name) {
                        kept_links.push_back(link);
                    }
                }
                auto& kept_texture = texture.emplace_back();
                for (const auto& row : experiment->preferred_orientation) {
                    if (spelled_structure(row->structure_id.value()) != name) {
                        kept_texture.push_back(row);
                    }
                }
                // Its extracted intensities go with it.
                auto& kept_rows = extracted.emplace_back();
                for (const auto& row : experiment->extracted_intensities) {
                    if (spelled_structure(row->structure_id.value()) != name) {
                        kept_rows.push_back(row);
                    }
                }
                // So do its size and strain rows.
                auto& kept_broadening = broadening.emplace_back();
                for (const auto& row : experiment->sample_broadening)
                    if (spelled_structure(row->structure_id.value()) != name) kept_broadening.push_back(row);
                auto& kept_shape = shape.emplace_back();
                for (const auto& row : experiment->microstructure_shape)
                    if (spelled_structure(row->structure_id.value()) != name) kept_shape.push_back(row);
                auto& kept_size = size.emplace_back();
                for (const auto& row : experiment->size_coefficients)
                    if (spelled_structure(row->structure_id.value()) != name) kept_size.push_back(row);
                auto& kept_strain = strain.emplace_back();
                for (const auto& row : experiment->strain_coefficients)
                    if (spelled_structure(row->structure_id.value()) != name) kept_strain.push_back(row);
            }
            for (std::size_t i = 0; i < project.experiments.size(); ++i) {
                project.experiments[i]->linked_structures.assign(std::move(links[i]));
                project.experiments[i]->preferred_orientation.assign(std::move(texture[i]));
                if (broadening[i].size() != project.experiments[i]->sample_broadening.size())
                    project.experiments[i]->sample_broadening.assign(std::move(broadening[i]));
                if (shape[i].size() != project.experiments[i]->microstructure_shape.size())
                    project.experiments[i]->microstructure_shape.assign(std::move(shape[i]));
                if (size[i].size() != project.experiments[i]->size_coefficients.size())
                    project.experiments[i]->size_coefficients.assign(std::move(size[i]));
                if (strain[i].size() != project.experiments[i]->strain_coefficients.size())
                    project.experiments[i]->strain_coefficients.assign(std::move(strain[i]));
                if (extracted[i].size() != project.experiments[i]->extracted_intensities.size()) {
                    project.experiments[i]->extracted_intensities.assign(std::move(extracted[i]));
                }
            }
            project.structures.assign(std::move(structures));
        });
    }
    // The whole project replaced by `replacement`, a project read as an open reads it (a Text tab's apply,
    // project_with_file_text; edi ADR-0017 §7), and its undo, the project as it was: every block is a new one.
    // A structure or an experiment of the same name stays the same object, its content replaced, so what shows it
    // keeps showing it; a new one is added and one no longer there removed, as Create and Remove do.
    static Edit replace_project(Project& project, Project replacement) {
        auto next = std::make_shared<const Project>(std::move(replacement));
        Edit edit(Footprint::loaded(), [&project, next] { replace_into(project, Project(*next)); });  // a copy each time: it runs again
        edit.owner_ = [&project] { return &project; };
        return edit;
    }
    // The same replacement, admitting a file of several datasets: its result names the experiments at `produced`
    // (indices into `replacement`'s experiments), the first the load's target, as members of the project after it.
    static Edit replace_project(Project& project, Project replacement, const std::vector<std::size_t>& produced) {
        auto next = std::make_shared<const Project>(std::move(replacement));
        // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
        Edit edit(Footprint::loaded(), ResultOperation{}, [&project, next, produced] {
            for (const std::size_t index : produced)
                if (index >= next->experiments.size()) throw std::out_of_range("a produced experiment is not there");
            replace_into(project, Project(*next));
            AppliedResult result;
            for (const std::size_t index : produced) result.experiments.push_back(project.experiments[index].get());
            if (!result.experiments.empty()) result.experiment = result.experiments.front();
            return result;
        });
        edit.owner_ = [&project] { return &project; };
        return edit;
    }
    static void replace_into(Project& project, Project read) {
        if (detail::has_magnetic_mode_families(project) || detail::has_magnetic_mode_families(read)) {
            (void)apply_relations(read);
            detail::check_mode_amplitude_edit(project, read);
        }
        const std::vector<ItemVec<Structure>::Ptr> structures_before(project.structures.begin(),
                                                                    project.structures.end());
        const std::vector<ItemVec<BraggPdExperiment>::Ptr> experiments_before(project.experiments.begin(),
                                                                             project.experiments.end());
        const auto kept = [](const auto& before, const auto& item) {
            const auto found = std::find_if(before.begin(), before.end(), [&item](const auto& held) {
                return held->name.value() == item->name.value();
            });
            return found != before.end() ? *found : nullptr;
        };
        std::vector<ItemVec<Structure>::Ptr> structures;
        for (const auto& structure : read.structures) {
            auto same = kept(structures_before, structure);
            structures.push_back(same ? same : structure);
        }
        std::vector<ItemVec<BraggPdExperiment>::Ptr> experiments;
        for (const auto& experiment : read.experiments) {
            auto same = kept(experiments_before, experiment);
            experiments.push_back(same ? same : experiment);
        }
        // The read blocks' content goes into the kept objects once they have left the project.
        std::vector<std::pair<ItemVec<Structure>::Ptr, Structure>> structure_content;
        for (std::size_t i = 0; i < structures.size(); ++i) {
            if (structures[i] != read.structures[i]) {
                structure_content.emplace_back(structures[i], *read.structures[i]);
            }
        }
        std::vector<std::pair<ItemVec<BraggPdExperiment>::Ptr, BraggPdExperiment>> experiment_content;
        for (std::size_t i = 0; i < experiments.size(); ++i) {
            if (experiments[i] != read.experiments[i]) {
                experiment_content.emplace_back(experiments[i], *read.experiments[i]);
            }
        }
        project = std::move(read);
        for (auto& [held, content] : structure_content) {
            *held = content;
        }
        for (auto& [held, content] : experiment_content) {
            *held = std::move(content);
        }
        project.structures.assign(std::move(structures));
        project.experiments.assign(std::move(experiments));
    }
    // The experiments `before` holds rows of, each found by identity. Refuses one no longer in the project, and an
    // undo that holds only one of the related values and the fit result.
    static std::vector<ExperimentBase*> experiments_to_restore(const Project& project, const StructuresUndo& before) {
        if (before.related.has_value() != before.fit_result.has_value())
            throw std::invalid_argument("undo: the structure scientific history is incomplete");
        std::vector<ExperimentBase*> experiments;
        for (const StructuresUndo::ExperimentRows& rows : before.experiments) {
            const auto found = std::find_if(project.experiments.begin(), project.experiments.end(),
                                            [&rows](const auto& held) { return held.get() == rows.experiment; });
            if (found == project.experiments.end())
                throw std::invalid_argument("undo: an experiment the structures were linked to is no longer in the project");
            experiments.push_back(found->get());
        }
        return experiments;
    }
    // Each experiment's rows of its structures, made anew from an undo, in the undo's order of experiments.
    struct RestoredPhaseRows {
        std::vector<ItemVec<LinkedStructure>> links;
        std::vector<ItemVec<PrefOrient>> textures;
        std::vector<ItemVec<ExtractedIntensity>> extracted;
        std::vector<ItemVec<SampleBroadening>> broadenings;
        std::vector<ItemVec<MicrostructureShape>> shapes;
        std::vector<ItemVec<SizeCoefficient>> sizes;
        std::vector<ItemVec<StrainCoefficient>> strains;
    };
    static RestoredPhaseRows restored_phase_rows(const StructuresUndo& before) {
        RestoredPhaseRows restored;
        auto& [links, textures, extracted, broadenings, shapes, sizes, strains] = restored;
        const std::size_t count = before.experiments.size();
        links.reserve(count); textures.reserve(count); extracted.reserve(count);
        broadenings.reserve(count); sizes.reserve(count); strains.reserve(count);
        for (const auto& rows : before.experiments) {
            std::vector<ItemVec<LinkedStructure>::Ptr> linked;
            linked.reserve(rows.links.size());
            for (const auto& row : rows.links) linked.push_back(std::make_shared<LinkedStructure>(row));
            links.emplace_back(std::move(linked));
            std::vector<ItemVec<PrefOrient>::Ptr> texture;
            texture.reserve(rows.texture.size());
            for (const auto& row : rows.texture) texture.push_back(std::make_shared<PrefOrient>(row));
            textures.emplace_back(std::move(texture));
            std::vector<ItemVec<ExtractedIntensity>::Ptr> intensities;
            intensities.reserve(rows.extracted.size());
            for (const auto& row : rows.extracted) intensities.push_back(std::make_shared<ExtractedIntensity>(row));
            extracted.emplace_back(std::move(intensities));
            const auto copied = [](const auto& held, auto& into) {
                using Row = typename std::decay_t<decltype(held)>::value_type;
                std::vector<std::shared_ptr<Row>> out;
                out.reserve(held.size());
                for (const auto& row : held) out.push_back(std::make_shared<Row>(row));
                into.emplace_back(std::move(out));
            };
            copied(rows.broadening, broadenings);
            copied(rows.shape, shapes);
            copied(rows.size, sizes);
            copied(rows.strain, strains);
        }
        return restored;
    }
    // The experiment parameters `related` holds, each with its saved state. Refuses one no longer in the project, and
    // one whose row or structure is itself put back.
    static std::vector<std::pair<Parameter*,const RelationsUndo::ParameterState*>> related_experiment_parameters(
        Project& project, const RelationsUndo& related, const std::vector<ExperimentBase*>& experiments) {
        std::vector<std::pair<Parameter*,const RelationsUndo::ParameterState*>> targets;
        std::map<std::string,Parameter*> named;
        for (const auto& slot : named_slots(project)) named.emplace(slot.unique_name,slot.parameter);
        std::set<const Parameter*> replaced;
        for (const auto& structure : project.structures)
            for (const auto* parameter : structure->parameters()) replaced.insert(parameter);
        for (const auto* experiment : experiments) {
            for (const auto& link : experiment->linked_structures) replaced.insert(&link->scale);
            for (const auto& row : experiment->preferred_orientation)
                for (const auto* parameter : row->parameters()) replaced.insert(parameter);
            for (const auto& row : experiment->sample_broadening)
                for (const auto* parameter : row->parameters()) replaced.insert(parameter);
            for (const auto& row : experiment->microstructure_shape)
                for (const auto* parameter : row->parameters()) replaced.insert(parameter);
            for (const auto& row : experiment->size_coefficients) replaced.insert(&row->value);
            for (const auto& row : experiment->strain_coefficients) replaced.insert(&row->value);
        }
        std::set<const Parameter*> admitted;
        for (auto* experiment : experiments)
            for (const auto* parameter : experiment->parameters())
                if (!replaced.contains(parameter)) admitted.insert(parameter);
        for (const auto& state : related.parameters) {
            const auto found=named.find(state.unique_name);
            if (found==named.end() || replaced.contains(found->second) || !admitted.contains(found->second))
                throw std::invalid_argument("undo: a related experiment parameter is no longer in the project");
            targets.emplace_back(found->second,&state);
        }
        return targets;
    }
    // The relation rows, the fit result and the experiment parameters an undo of a structure change puts back, the
    // rows made anew. Without the related values: the aliases and the shared names alone.
    struct RestoredRelations {
        std::vector<std::pair<Parameter*,const RelationsUndo::ParameterState*>> targets;
        ItemVec<ParameterAlias> aliases;
        ItemVec<ParameterConstraint> constraints;
        std::optional<FitResultRecord> fit_result;
        ItemVec<ParametricSharedParameter> shared;
        ItemVec<ParametricFitStart> starts;
    };
    static RestoredRelations restored_relations(Project& project, const StructuresUndo& before,
                                                const std::vector<ExperimentBase*>& experiments) {
        RestoredRelations restored;
        auto& [targets, aliases, constraints, fit_result, shared, starts] = restored;
        if (before.related) {
            targets = related_experiment_parameters(project, *before.related, experiments);
            std::vector<ItemVec<ParameterAlias>::Ptr> alias_rows;
            for (const auto& row : before.related->aliases) alias_rows.push_back(std::make_shared<ParameterAlias>(row));
            aliases=ItemVec<ParameterAlias>(std::move(alias_rows));
            std::vector<ItemVec<ParameterConstraint>::Ptr> constraint_rows;
            for (const auto& row : before.related->constraints) constraint_rows.push_back(std::make_shared<ParameterConstraint>(row));
            constraints=ItemVec<ParameterConstraint>(std::move(constraint_rows));
            auto [prepared_shared, prepared_starts] = prepare_scan_relations(*before.related);
            shared = std::move(prepared_shared);
            starts = std::move(prepared_starts);
            fit_result=before.fit_result;
        } else {
            std::vector<ItemVec<ParameterAlias>::Ptr> alias_rows;
            alias_rows.reserve(before.aliases.size());
            for (const auto& row : before.aliases) alias_rows.push_back(std::make_shared<ParameterAlias>(row));
            aliases=ItemVec<ParameterAlias>(std::move(alias_rows));
            std::vector<ItemVec<ParametricSharedParameter>::Ptr> shared_rows;
            for (const auto& name : before.shared) {
                auto row = std::make_shared<ParametricSharedParameter>();
                row->parameter_unique_name = name;
                shared_rows.push_back(std::move(row));
            }
            shared = ItemVec<ParametricSharedParameter>(std::move(shared_rows));
        }
        return restored;
    }
    // With a magnetic mode family in the project or in the structures put back: the project as the undo would leave
    // it, made as a copy and checked.
    static void check_restored_modes(Project& project, const StructuresUndo& before,
                                     const std::vector<ExperimentBase*>& experiments,
                                     const ItemVec<Structure>& prepared_structures, const RestoredPhaseRows& rows,
                                     const RestoredRelations& relations) {
        if (detail::has_magnetic_mode_families(project) ||
            std::ranges::any_of(prepared_structures, [](const auto& structure) {
                return !structure->magnetic->kept_iso.empty();
            })) {
            Project candidate = project;
            candidate.structures = prepared_structures;
            for (std::size_t i = 0; i < experiments.size(); ++i) {
                const auto found = std::ranges::find_if(candidate.experiments, [&](const auto& row) {
                    return row->name.value() == experiments[i]->name.value();
                });
                (*found)->linked_structures = rows.links[i];
                (*found)->preferred_orientation = rows.textures[i];
                (*found)->extracted_intensities = rows.extracted[i];
                (*found)->sample_broadening = rows.broadenings[i];
                (*found)->microstructure_shape = rows.shapes[i];
                (*found)->size_coefficients = rows.sizes[i];
                (*found)->strain_coefficients = rows.strains[i];
            }
            candidate.aliases = relations.aliases;
            candidate.sequential_fit.shared = relations.shared;
            if (before.related) {
                candidate.constraints = relations.constraints;
                candidate.sequential_fit.starts = relations.starts;
                if (relations.fit_result) candidate.fit_result = *relations.fit_result;
                for (const NamedSlot& slot : named_slots(candidate)) {
                    const auto found = std::ranges::find(before.related->parameters, slot.unique_name,
                                                        &RelationsUndo::ParameterState::unique_name);
                    if (found == before.related->parameters.end()) continue;
                    slot.parameter->value = found->value;
                    slot.parameter->uncertainty = found->uncertainty;
                    slot.parameter->free = found->free;
                    slot.parameter->placeholder = found->placeholder;
                    slot.parameter->given = found->given;
                }
            }
            (void)apply_relations(candidate);
            detail::check_mode_amplitude_edit(project, candidate);
        }
    }
    // The structures, links and texture rows put back as `before` holds them (an undo of Create or Remove
    // structure): each experiment is found by identity first, so one removed since refuses with nothing written.
    static Edit restore_structures(Project& project, StructuresUndo before) {
        // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks): the std::function owns the capture.
        return Edit(Footprint::none(), [&project, before = std::make_shared<StructuresUndo>(std::move(before))] {
            const std::vector<ExperimentBase*> experiments = experiments_to_restore(project, *before);
            std::vector<ItemVec<Structure>::Ptr> structures;
            for (const auto& structure : before->structures) structures.push_back(std::make_shared<Structure>(structure));
            ItemVec<Structure> prepared_structures(std::move(structures));
            RestoredPhaseRows rows = restored_phase_rows(*before);
            RestoredRelations relations = restored_relations(project, *before, experiments);
            check_restored_modes(project, *before, experiments, prepared_structures, rows, relations);
            // All owners, columns and target identities are prepared BEFORE the
            // first live replacement. ItemVec moves are its original noexcept
            // commit; remaining parameter writes are the original scalar roles.
            static_assert(std::is_nothrow_move_assignable_v<FitResultRecord>);
            project.structures=std::move(prepared_structures);
            project.aliases = std::move(relations.aliases);
            project.sequential_fit.shared=std::move(relations.shared);
            for (std::size_t i=0;i<experiments.size();++i) {
                experiments[i]->linked_structures=std::move(rows.links[i]);
                experiments[i]->preferred_orientation=std::move(rows.textures[i]);
                experiments[i]->extracted_intensities=std::move(rows.extracted[i]);
                experiments[i]->sample_broadening=std::move(rows.broadenings[i]);
                experiments[i]->microstructure_shape=std::move(rows.shapes[i]);
                experiments[i]->size_coefficients=std::move(rows.sizes[i]);
                experiments[i]->strain_coefficients=std::move(rows.strains[i]);
            }
            if (before->related) {
                project.constraints=std::move(relations.constraints);
                project.fit_result=std::move(*relations.fit_result);
                project.sequential_fit.starts = std::move(relations.starts);
                for (const auto& [parameter,state] : relations.targets) {
                    parameter->value=state->value;parameter->uncertainty=state->uncertainty;
                    parameter->free=state->free;parameter->placeholder=state->placeholder;
                }
            }
        });
    }

    // Refuses an undo that does not hold exactly one control with what belongs to it: the related values for a
    // `family` (profile, absorption, extinction or links), the fit result for all but the excluded regions.
    static void require_one_control(const ExperimentControlsUndo& before,bool family) {
        const int owners=int(before.peak.has_value())+int(before.regions.has_value())+int(before.absorption.has_value())+int(before.extinction.has_value())+
            int(before.cutoff_fwhm.has_value())+int(before.dataset_weight.has_value())+int(before.links.has_value());
        if(owners!=1 || family!=before.related.has_value() || (!before.regions.has_value())!=before.fit_result.has_value())
            throw std::invalid_argument("undo: incomplete experiment-control footprint");
    }
    // The rows an undo of a phase change puts back, made anew: the links, and the background and the size and strain
    // rows with the shared names when the undo holds them.
    struct RestoredLinkRows {
        ItemVec<LinkedStructure> links;ItemVec<LineSegment> background;
        std::optional<ItemVec<SampleBroadening>> broadening;std::optional<ItemVec<MicrostructureShape>> shape;
        std::optional<ItemVec<SizeCoefficient>> size;
        std::optional<ItemVec<StrainCoefficient>> strain;std::optional<ItemVec<ParametricSharedParameter>> shared;
    };
    static RestoredLinkRows restored_link_rows(const ExperimentControlsUndo& before) {
        RestoredLinkRows restored;
        auto& [links,background,broadening,shape,size,strain,shared]=restored;
        if(!before.links)throw std::logic_error("undo: the saved links are missing");
        std::vector<ItemVec<LinkedStructure>::Ptr> rows;rows.reserve(before.links->size());
        for(const auto& row:*before.links)rows.push_back(std::make_shared<LinkedStructure>(row));
        links=ItemVec<LinkedStructure>(std::move(rows));
        if(before.background) {
            std::vector<ItemVec<LineSegment>::Ptr> points;points.reserve(before.background->size());
            for(const auto& row:*before.background)points.push_back(std::make_shared<LineSegment>(row));
            background=ItemVec<LineSegment>(std::move(points));
        }
        if(before.broadening && before.shape && before.size && before.strain && before.shared) {
            const auto copied=[](const auto& held,auto& into) {
                using Row=typename std::decay_t<decltype(held)>::value_type;
                std::vector<std::shared_ptr<Row>> copies;copies.reserve(held.size());for(const auto& row:held)copies.push_back(std::make_shared<Row>(row));
                into.emplace(std::move(copies));
            };
            copied(*before.broadening,broadening);copied(*before.shape,shape);copied(*before.size,size);copied(*before.strain,strain);
            std::vector<ItemVec<ParametricSharedParameter>::Ptr> names;
            for(const auto& name:*before.shared){auto row=std::make_shared<ParametricSharedParameter>();row->parameter_unique_name=name;names.push_back(std::move(row));}
            shared.emplace(std::move(names));
        }
        return restored;
    }
    // The parameters the undo holds beside its control, each with its saved state. Refuses one no longer in the
    // project, and one that the control itself puts back.
    static std::vector<std::pair<Parameter*,const RelationsUndo::ParameterState*>> related_control_parameters(
        Project& project,ExperimentBase& experiment,const ExperimentControlsUndo& before) {
        std::vector<std::pair<Parameter*,const RelationsUndo::ParameterState*>> targets;
        std::map<std::string,Parameter*> named;
        for(const auto& slot:named_slots(project))named.emplace(slot.unique_name,slot.parameter);
        auto replaced=before.peak?experiment.peak.parameters():before.absorption?experiment.absorption.parameters():before.extinction?experiment.extinction.parameters():std::vector<Parameter*>{};
        if(before.links)for(const auto& row:experiment.linked_structures)replaced.push_back(&row->scale);
        if(before.broadening) {
            for(const auto& row:experiment.sample_broadening)for(auto* parameter:row->parameters())replaced.push_back(parameter);
            for(const auto& row:experiment.microstructure_shape)for(auto* parameter:row->parameters())replaced.push_back(parameter);
            for(const auto& row:experiment.size_coefficients)replaced.push_back(&row->value);
            for(const auto& row:experiment.strain_coefficients)replaced.push_back(&row->value);
        }
        if(!before.related)throw std::logic_error("undo: the saved parameters are missing");
        for(const auto& saved:before.related->parameters) {
            const auto at=named.find(saved.unique_name);
            if(at==named.end() || std::find(replaced.begin(),replaced.end(),at->second)!=replaced.end())
                throw std::invalid_argument("undo: a related parameter is no longer in the project");
            targets.emplace_back(at->second,&saved);
        }
        return targets;
    }
    static Edit restore_experiment_controls(Project& project,ExperimentControlsUndo state) {
        auto before=std::make_shared<const ExperimentControlsUndo>(std::move(state));
        return Edit(Footprint::none(), [&project,before] {
            const auto found=std::find_if(project.experiments.begin(),project.experiments.end(),[&](const auto& member){return member.get()==before->experiment;});
            if(found==project.experiments.end())throw std::invalid_argument("undo: experiment control owner is no longer in the project");
            const bool family=before->peak.has_value() || before->absorption.has_value() || before->extinction.has_value() || before->links.has_value();
            require_one_control(*before,family);
            auto& experiment=**found;
            std::unique_ptr<detail::PreparedPeakRestore> peak;
            std::unique_ptr<detail::PreparedAbsorptionRestore> absorption;
            std::unique_ptr<detail::PreparedExtinctionRestore> extinction;
            ItemVec<ExcludedRegion> regions;RestoredLinkRows link_rows;
            std::vector<std::pair<Parameter*,const RelationsUndo::ParameterState*>> targets;
            ItemVec<ParameterAlias> aliases;ItemVec<ParameterConstraint> constraints;
            std::optional<FitResultRecord> fit_result;
            if(family) {
                if(before->peak)peak=std::make_unique<detail::PreparedPeakRestore>(experiment.peak,*before->peak);
                else if(before->absorption)absorption=std::make_unique<detail::PreparedAbsorptionRestore>(experiment.absorption,*before->absorption);
                else if(before->extinction)extinction=std::make_unique<detail::PreparedExtinctionRestore>(experiment.extinction,*before->extinction);
                else link_rows=restored_link_rows(*before);
                targets=related_control_parameters(project,experiment,*before);
                std::vector<ItemVec<ParameterAlias>::Ptr> a;for(const auto& row:before->related->aliases)a.push_back(std::make_shared<ParameterAlias>(row));
                std::vector<ItemVec<ParameterConstraint>::Ptr> c;for(const auto& row:before->related->constraints)c.push_back(std::make_shared<ParameterConstraint>(row));
                aliases=ItemVec<ParameterAlias>(std::move(a));constraints=ItemVec<ParameterConstraint>(std::move(c));fit_result=before->fit_result;
            } else if(before->regions) {
                std::vector<ItemVec<ExcludedRegion>::Ptr> rows;
                for(const auto& row:*before->regions)rows.push_back(std::make_shared<ExcludedRegion>(row));
                regions=ItemVec<ExcludedRegion>(std::move(rows));
            }
            if(family) {
                // Every allocation/target validation above precedes these original no-throw transfers.
                static_assert(std::is_nothrow_move_assignable_v<ItemVec<LinkedStructure>>);
                static_assert(std::is_nothrow_move_assignable_v<ItemVec<LineSegment>>);
                static_assert(std::is_nothrow_move_assignable_v<FitResultRecord>);
                if(peak)peak->commit();else if(absorption)absorption->commit();else if(extinction)extinction->commit();else {
                    experiment.linked_structures=std::move(link_rows.links);if(before->background)experiment.background=std::move(link_rows.background);
                    if(link_rows.broadening){experiment.sample_broadening=std::move(*link_rows.broadening);experiment.microstructure_shape=std::move(*link_rows.shape);
                        experiment.size_coefficients=std::move(*link_rows.size);
                        experiment.strain_coefficients=std::move(*link_rows.strain);project.sequential_fit.shared=std::move(*link_rows.shared);}
                }
                project.aliases=std::move(aliases);project.constraints=std::move(constraints);project.fit_result=std::move(*fit_result);
                for(const auto& [parameter,saved]:targets){parameter->value=saved->value;parameter->uncertainty=saved->uncertainty;parameter->free=saved->free;}
            } else if(before->regions)experiment.excluded_regions=std::move(regions);
            else {
                // Own the result image before either live scalar or result changes.
                auto restored=*before->fit_result;
                static_assert(std::is_nothrow_move_assignable_v<FitResultRecord>);
                if(before->cutoff_fwhm)experiment.peak.cutoff_fwhm=*before->cutoff_fwhm;
                else experiment.dataset_weight=*before->dataset_weight;
                project.fit_result=std::move(restored);
            }
        });
    }

    // ADR-0134: an experiment of several datasets is saved under its name, so a dataset may take that name only as one of
    // its own datasets (the first after an append keeps it). `self` is the dataset being replaced, if any; `extra` the
    // rows a batch brings.
    static void require_free_group_name(const Project& project, const std::string& name, const ExperimentBase* self,
                                        const std::vector<ExperimentDataset>& extra = {}) {
        const std::string key = KeyTraits<BraggPdExperiment>::canonical(name);
        const std::string own = self ? KeyTraits<BraggPdExperiment>::canonical(self->name) : key;
        bool grouped = false;
        bool member = false;
        const auto note = [&](const ExperimentDataset& row) {
            if (KeyTraits<BraggPdExperiment>::canonical(row.experiment_id.value()) != key) return;
            grouped = true;
            const std::string dataset = KeyTraits<BraggPdExperiment>::canonical(row.dataset_id.value());
            member = member || dataset == own || dataset == key;
        };
        for (const auto& row : project.experiment_datasets) note(*row);
        for (const ExperimentDataset& row : extra) note(row);
        if (grouped && !member) {
            throw IoError("an experiment of several datasets named '" + detail::printable_id(name) +
                          "' is already in the project");
        }
    }

    // Loaded experiments added, all or none: every name is checked against the project and against
    // the others, and every linked structure against the project's (add_loaded_experiment's rules
    // and messages), then the collection takes them in one mutation.
    // With `members`: the membership rows of the experiments of several datasets the batch brings (ADR-0134).
    static Edit add_experiments(Project& project, std::vector<BraggPdExperiment> experiments,
                                std::vector<ExperimentDataset> members = {}) {
        auto batch = std::make_shared<std::vector<BraggPdExperiment>>(std::move(experiments));
        return Edit(Footprint::loaded(), [&project, batch, members = std::move(members)] {
            require_scan_template(project, project.experiments.size() + batch->size());
            std::vector<ItemVec<BraggPdExperiment>::Ptr> all(project.experiments.begin(), project.experiments.end());
            for (const BraggPdExperiment& experiment : *batch) {
                require_held_links(project, experiment);
                const std::string key = KeyTraits<BraggPdExperiment>::canonical(experiment.name);
                for (const auto& held : all) {
                    if (KeyTraits<BraggPdExperiment>::canonical(held->name) == key) {
                        throw IoError("an experiment named '" + detail::printable_id(experiment.name) +
                                      "' is already in the project");
                    }
                }
                require_free_group_name(project, experiment.name, nullptr, members);
                all.push_back(std::make_shared<BraggPdExperiment>(experiment));
            }
            project.experiments.assign(std::move(all));
            for (const ExperimentDataset& member : members) project.experiment_datasets.push_back(member);
        });
    }

    // A new experiment without measured data (simulation_experiment) added at the end: its name is checked
    // against the project's. It may join experiments with measured data: a fit skips it.
    static Edit create_experiment(Project& project, BraggPdExperiment experiment) {
        auto created = std::make_shared<BraggPdExperiment>(std::move(experiment));
        return Edit(Footprint::loaded(), ResultOperation{}, [&project, created] {
            require_scan_template(project, project.experiments.size() + 1);
            const std::string key = KeyTraits<BraggPdExperiment>::canonical(created->name);
            for (const auto& held : project.experiments) {
                if (KeyTraits<BraggPdExperiment>::canonical(held->name) == key) {
                    throw IoError("an experiment named '" + detail::printable_id(created->name) +
                                  "' is already in the project");
                }
            }
            require_free_group_name(project, created->name, nullptr);
            auto inserted = std::make_shared<BraggPdExperiment>(*created);
            project.experiments.push_back(inserted);
            return AppliedResult{nullptr, inserted.get()};
        });
    }
    // A type change builds a new grid and instrument before either measurements or calibration are installed.
    static Edit replace_experiment(Project& project, const ExperimentBase& experiment, BraggPdExperiment replacement) {
        auto next = std::make_shared<BraggPdExperiment>(std::move(replacement));
        return replacing(project, [&project, &experiment, next] {
            if (const std::string refusal = experiment_type_refusal(experiment); !refusal.empty()) {
                throw std::invalid_argument(refusal);
            }
            std::vector<ItemVec<BraggPdExperiment>::Ptr> all(project.experiments.begin(), project.experiments.end());
            const auto found = std::find_if(all.begin(), all.end(), [&experiment](const auto& held) {
                return held.get() == &experiment;
            });
            if (found == all.end()) {
                throw std::invalid_argument("the experiment is not in the project");
            }
            auto inserted = std::make_shared<BraggPdExperiment>(*next);
            inserted->entity.take(experiment.entity.value());
            *found = inserted;
            project.experiments.assign(std::move(all));
            return AppliedResult{nullptr, inserted.get()};
        });
    }
    // An experiment made with Create experiment replaced in its place by `replacement`: the same experiment with
    // measured data read from a file (Load data), or as it was before (its undo). The new name is checked against
    // the other experiments'. A `mode` is the project's fitting mode from then on, as fitting_mode takes it.
    static Edit load_data(Project& project, const ExperimentBase& experiment, BraggPdExperiment replacement,
                          std::optional<std::string> mode = std::nullopt) {
        auto next = std::make_shared<BraggPdExperiment>(std::move(replacement));
        return replacing(project, [&project, &experiment, next, mode = std::move(mode)] {
            std::vector<ItemVec<BraggPdExperiment>::Ptr> all(project.experiments.begin(), project.experiments.end());
            const auto found = std::find_if(all.begin(), all.end(), [&experiment](const auto& held) {
                return held.get() == &experiment;
            });
            if (found == all.end()) {
                throw std::invalid_argument("the experiment is not in the project");
            }
            const std::string key = KeyTraits<BraggPdExperiment>::canonical(next->name);
            for (const auto& held : all) {
                if (held.get() != &experiment && KeyTraits<BraggPdExperiment>::canonical(held->name) == key) {
                    throw IoError("an experiment named '" + detail::printable_id(next->name) +
                                  "' is already in the project");
                }
            }
            require_free_group_name(project, next->name, &experiment);
            auto inserted = std::make_shared<BraggPdExperiment>(*next);
            inserted->entity.take(experiment.entity.value());
            // What names a parameter of the old experiment names the same one of the new, as after a rename.
            if (experiment.name.owner() != nullptr && experiment.name.value() != inserted->name.value())
                experiment.name.owner()->rename_references(experiment.name, inserted->name.value());
            // The replacement stays in its experiment under its own name (ADR-0134).
            const std::string before = KeyTraits<BraggPdExperiment>::canonical(experiment.name);
            *found = inserted;
            project.experiments.assign(std::move(all));
            for (const auto& member : project.experiment_datasets) {
                if (KeyTraits<BraggPdExperiment>::canonical(member->dataset_id.value()) == before) {
                    member->dataset_id = inserted->name.value();
                }
            }
            // A fit describes the data it was made on.
            if (!project.fit_result.result_kind.empty()) clear_fit_result(project);
            if (mode) switch_fitting_mode(project, *mode);
            return AppliedResult{nullptr, inserted.get()};
        });
    }
    // The calculation grid of an experiment without measured data: `start` to `end` by `step`, as the
    // loader generates a `_data_range` grid, and under the same rule (step > 0, end > start). Refused for an
    // experiment with measured data, whose points are its data's, and above `kMaximumGridPoints`.
    static constexpr std::size_t kMaximumGridPoints = 1000000;
    static Edit data_range(ExperimentBase& experiment, double start, double end, double step) {
        return Edit(Footprint::experiment(experiment, kExperimentSections | Sections{Section::Data}), [&experiment, start, end, step] {
            if (!experiment.calculation_only) {
                throw std::invalid_argument("the experiment '" + experiment.name +
                                            "' holds measured data, whose points set its range");
            }
            // A range a save can declare again: finite, at least two points.
            if (!std::isfinite(start) || !std::isfinite(end) || !std::isfinite(step) || !(step > 0.0) ||
                !(end > start)) {
                throw std::invalid_argument("a calculation range needs finite values, step > 0 and end > start");
            }
            // An end that is a whole number of steps away belongs to the range, also where the division falls just
            // short of that number: (21.2 - 20.3) / 0.05 is 17.99999999999997.
            const double steps = (end - start) / step;
            const double nearest = std::round(steps);
            const double intervals = std::abs(steps - nearest) < 1e-6 ? nearest : std::floor(steps);
            if (intervals < 1.0) {
                throw std::invalid_argument("a calculation range needs a step no larger than its span, so it holds "
                                            "at least two points");
            }
            if (!(intervals < static_cast<double>(kMaximumGridPoints))) {
                throw std::invalid_argument("a calculation range holds at most " +
                                            std::to_string(kMaximumGridPoints) + " points");
            }
            std::vector<double> axis(static_cast<std::size_t>(intervals) + 1);
            for (std::size_t index = 0; index < axis.size(); ++index) {
                // Multiply, then add, in two statements, as the loader generates a declared range: a fused
                // multiply-add differs in the last bit, and a save then finds no range that regenerates it.
                const double offset = static_cast<double>(index) * step;
                axis[index] = start + offset;
                // Every point distinct, as the saved declaration regenerates them: a step too small for
                // the range's values leaves two points equal.
                if (index > 0 && !(axis[index] > axis[index - 1])) {
                    throw std::invalid_argument("a calculation range needs a step large enough for its values: "
                                                "two of its points would coincide");
                }
            }
            PdDataBase generated;
            (experiment.effective_beam_mode() == BeamModeEnum::CONSTANT_WAVELENGTH ? generated.two_theta
                                                                                  : generated.time_of_flight) =
                std::move(axis);
            experiment.data = std::move(generated);
        });
    }
    // One experiment removed; a scan project keeps its template experiment.
    static Edit erase_experiment(Project& project, std::size_t index) {
        return removing(Footprint::loaded(), [&project] { return &project; }, [&project, index] {
            if (index >= project.experiments.size()) {
                throw std::out_of_range("the project has no experiment " + std::to_string(index));
            }
            require_scan_template(project, project.experiments.size() - 1);
            project.experiments.erase_at(index);
            settle_experiment_datasets(project);
        });
    }
    // Experiments removed, all or none (an undo of their addition): each is found by identity first, so one
    // removed since refuses with nothing written.
    static Edit erase_experiments(Project& project, std::vector<const ExperimentBase*> experiments) {
        return removing(Footprint::loaded(), [&project] { return &project; }, [&project, experiments = std::move(experiments)] {
            std::vector<ItemVec<BraggPdExperiment>::Ptr> kept(project.experiments.begin(), project.experiments.end());
            for (const ExperimentBase* gone : experiments) {
                const auto found = std::find_if(kept.begin(), kept.end(),
                                                [gone](const auto& held) { return held.get() == gone; });
                if (found == kept.end()) {
                    throw std::invalid_argument("undo: an added experiment is no longer in the project");
                }
                kept.erase(found);
            }
            require_scan_template(project, kept.size());
            project.experiments.assign(std::move(kept));
            settle_experiment_datasets(project);
        });
    }

    // A scan dataset shown in the model (the app's dataset view): the experiment's measured data replaced by the
    // dataset's, and each named parameter given its value and uncertainty (a fitted dataset's results row, or the
    // template's). Every name is resolved first; one the model does not have is left out, as a results column of
    // a parameter the template no longer has. The writes are assignments, which cannot fail.
    // A Le Bail or Pawley scan's point also gives each experiment its extracted intensities, `intensities` in project
    // order (scan_point_intensities; none: the rows stay), put after the values, which name the template's rows
    // (edi ADR-0114 §6).
    using ScanValue = detail::ScanViewValue;
    using ScanValues = detail::ScanViewValues;
    using ScanIntensities = std::optional<std::vector<std::vector<ExtractedIntensity>>>;
    static Edit scan_view(Project& project, ExperimentBase& experiment, ScanValues values, PdDataBase data,
                          ScanIntensities intensities = std::nullopt) {
        auto shown = std::make_shared<PdDataBase>(std::move(data));
        auto rows = std::make_shared<const ScanIntensities>(std::move(intensities));
        return Edit(Footprint::none(), [&project, &experiment, values = std::move(values), shown, rows] {
            auto prepared = detail::prepare_scan_view(project, experiment, values.each, *shown);
            prepared.commit();
            project.fitted_dataset.clear();
            project.shown_dataset = values.fitted;
            project.shown_not_physical = values.not_physical;
            put_scan_intensities(project, *rows);
        });
    }

    // A scan dataset shown again as its own single fit left it: `fitted`, the scan's template with that fit's values,
    // over the dataset's measured data. The dataset's results row, of an earlier run, says nothing then. A start typed
    // for the dataset stands beside the template, so those after `last_start`, the fit's, are put over its values.
    static Edit fitted_view(Project& project, ExperimentBase& experiment, std::shared_ptr<const Project> fitted,
                            PdDataBase data, std::string file, std::uint64_t last_start) {
        auto shown = std::make_shared<PdDataBase>(std::move(data));
        return Edit(Footprint::none(), [&project, &experiment, fitted = std::move(fitted), shown, file = std::move(file),
                                        last_start] {
            const Footprint parts = Footprint::every(kParameterSections | Sections{Section::FitShare, Section::FitRecord});
            Project held(*fitted);
            // On the copy first, with the dataset's data: a start the model refuses leaves the project as it is.
            held.sequential_fit.starts = project.sequential_fit.starts;
            for (std::size_t at = 0; at < std::min(project.experiments.size(), held.experiments.size()); ++at)
                if (&*project.experiments[at] == &experiment) held.experiments[at]->data = *shown;
            put_later_starts(held, file, last_start);
            restore_slots(project, changed_slots(capture(project, parts), capture(held, parts)), Side::After,
                          link_folder(project));
            experiment.data = std::move(*shown);
            experiment.calculation_only = false;
            project.fitted_dataset = file;
            project.shown_dataset = false;
            project.shown_not_physical = false;
            put_later_starts(project, file, last_start);
        });
    }

    // A series of joint fits' point shown in the model (ADR-0088): each experiment's measured data replaced by its
    // file of the point, `data` in project order, and each named parameter given its value. All are prepared before
    // any is written, so a point that does not match the project's experiments writes nothing.
    static Edit series_view(Project& project, ScanValues values, std::vector<PdDataBase> data,
                            ScanIntensities intensities = std::nullopt) {
        auto shown = std::make_shared<std::vector<PdDataBase>>(std::move(data));
        auto rows = std::make_shared<const ScanIntensities>(std::move(intensities));
        return Edit(Footprint::none(), [&project, values = std::move(values), shown, rows] {
            if (shown->size() != project.experiments.size()) {
                throw std::invalid_argument("a series point has " + std::to_string(shown->size()) +
                                            " datasets for " + std::to_string(project.experiments.size()) +
                                            " experiments");
            }
            std::vector<detail::PreparedScanView> prepared;
            prepared.reserve(shown->size());
            for (std::size_t at = 0; at < shown->size(); ++at) {
                prepared.push_back(detail::prepare_scan_view(project, *project.experiments[at], values.each,
                                                             (*shown)[at]));
            }
            for (detail::PreparedScanView& point : prepared) {
                point.commit();
            }
            project.shown_dataset = values.fitted;
            project.shown_not_physical = values.not_physical;
            put_scan_intensities(project, *rows);
        });
    }
    static void put_scan_intensities(Project& project, const ScanIntensities& intensities) {
        if (!intensities) return;
        for (std::size_t at = 0; at < project.experiments.size() && at < intensities->size(); ++at) {
            copy_extracted_intensities(*project.experiments[at], (*intensities)[at]);
        }
    }

    // An edit of the relations undone (edi ADR-0024): the alias and constraint rows as they were, and each
    // parameter the edit changed back to its state then. Every parameter is resolved first, so one whose
    // row was removed since refuses with nothing written. Both complete ItemVec replacements
    // (keys, table columns and memberships) are admitted before either live move commit;
    // numeric/optional/flag writes and those moves cannot fail. The door's completion then
    // re-derives every mark and implied value.
    static Edit restore_relations(Project& project, RelationsUndo before) {
        return Edit(Footprint::none(), [&project, before = std::move(before)] {
            std::map<std::string, Parameter*> by_name;
            for (const NamedSlot& slot : named_slots(project)) {
                by_name.emplace(slot.unique_name, slot.parameter);
            }
            std::vector<std::pair<Parameter*, const RelationsUndo::ParameterState*>> targets;
            for (const RelationsUndo::ParameterState& state : before.parameters) {
                const auto found = by_name.find(state.unique_name);
                if (found == by_name.end()) {
                    throw std::invalid_argument("undo: the parameter '" + state.unique_name +
                                                "' is no longer in the project");
                }
                found->second->given.reserve(state.given.size());  // so that writing it back cannot fail
                targets.emplace_back(found->second, &state);
            }
            std::vector<std::shared_ptr<ParameterAlias>> aliases;
            aliases.reserve(before.aliases.size());
            for (const ParameterAlias& row : before.aliases) {
                aliases.push_back(std::make_shared<ParameterAlias>(row));
            }
            std::vector<std::shared_ptr<ParameterConstraint>> constraints;
            constraints.reserve(before.constraints.size());
            for (const ParameterConstraint& row : before.constraints) {
                constraints.push_back(std::make_shared<ParameterConstraint>(row));
            }
            // ItemVec admission builds the columns, keys and memberships. Prepare BOTH
            // collections before either live write; their move commits cannot throw.
            ItemVec<ParameterAlias> prepared_aliases(std::move(aliases));
            ItemVec<ParameterConstraint> prepared_constraints(std::move(constraints));
            auto [prepared_shared, prepared_starts] = prepare_scan_relations(before);
            const auto restore = [](Parameter& parameter, const RelationsUndo::ParameterState& state) {
                parameter.value = state.value;
                parameter.uncertainty = state.uncertainty;
                parameter.free = state.free;
                parameter.placeholder = state.placeholder;
                parameter.given = state.given;
            };
            check_relation_change(project, [&](Project& candidate) {
                candidate.aliases = prepared_aliases;
                candidate.constraints = prepared_constraints;
                candidate.sequential_fit.shared = prepared_shared;
                candidate.sequential_fit.starts = prepared_starts;
                for (const NamedSlot& slot : named_slots(candidate)) {
                    const auto state = std::ranges::find(before.parameters, slot.unique_name,
                                                         &RelationsUndo::ParameterState::unique_name);
                    if (state != before.parameters.end()) restore(*slot.parameter, *state);
                }
            });
            const auto estimated = recorded_backgrounds(project);
            project.aliases = std::move(prepared_aliases);
            project.constraints = std::move(prepared_constraints);
            project.sequential_fit.shared = std::move(prepared_shared);
            project.sequential_fit.starts = std::move(prepared_starts);
            if (before.fitted) project.fit_result.set_members(*before.fitted);
            for (const auto& [parameter, state] : targets) {
                restore(*parameter, *state);
            }
            // An automatic background put back is the background again, not one edited by hand (ADR-0040).
            for (ExperimentBase* experiment : estimated) record_fitted_background(*experiment);
        });
    }

    // ADR-0116: a relation edit admits the stored shared groups again on the completed candidate: a group a user
    // constraint now sets a copy of is dropped from the live project too (Undo restores the rows with the relations).
    static void readmit_shared(Project& live, Project& candidate) {
        (void)settle_parametric_shared(candidate);
        if ((detail::has_magnetic_moments(live) || detail::has_magnetic_mode_families(live)) &&
            (relation_problems(live).empty() || relation_problems(candidate).empty())) {
            detail::complete_edit_relations(candidate);
            detail::check_mode_amplitude_edit(live, candidate);
        }
        std::set<std::string> kept;
        for (const auto& row : candidate.sequential_fit.shared) kept.insert(row->parameter_unique_name.value());
        for (std::size_t i = live.sequential_fit.shared.size(); i-- > 0;) {
            if (!kept.contains(live.sequential_fit.shared[i]->parameter_unique_name.value())) {
                live.sequential_fit.shared.erase_at(i);
            }
        }
    }

    // Completes `candidate`, a changed copy of `live`. A project whose constraints do not hold already refuses only what
    // the change adds, so several can be put right one after another.
    static void complete_changed(const Project& live, Project& candidate) {
        const std::vector<std::string> before = relation_problems(live);
        const std::vector<std::string> after = before.empty() ? before : relation_problems(candidate);
        if (const std::vector<std::string> added = added_problems(before, after); !added.empty())
            throw std::invalid_argument("The aliases and constraints would no longer hold: " + added.front());
        if (after.empty()) complete_relations(candidate);
    }

    // FIRST ordinary relation edits: complete the prospective declaration inside
    // serialized execution, after Input observers and BEFORE the live assignment.
    static Edit constraint_append(Project& project, const ParameterConstraint& complete) {
        // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks): the std::function owns the capture.
        return Edit(Footprint::relations(), ResultOperation{}, [&project, complete = std::make_shared<ParameterConstraint>(complete)] {
            {
                Project candidate = project;
                candidate.constraints.push_back(std::make_shared<ParameterConstraint>(*complete));
                if (complete->enabled.get() && candidate.structures.empty())
                    throw std::invalid_argument("An active constraint requires a structure");
                complete_changed(project, candidate);
                readmit_shared(project, candidate);
            }
            auto inserted = std::make_shared<ParameterConstraint>(*complete);
            project.constraints.push_back(inserted);
            AppliedResult result; result.constraint = inserted.get(); return result;
        });
    }
    static Edit constraint_expression(Project& project, ParameterConstraint& member, std::string text) {
        return Edit(Footprint::relations(), [&project, &member, text = std::move(text)] {
            std::size_t at = 0;
            while (at < project.constraints.size() && project.constraints[at].get() != &member) ++at;
            if (at == project.constraints.size()) throw std::invalid_argument("The constraint is no longer in this project");
            {
                Project candidate = project;
                candidate.constraints[at]->expression = text;
                if (candidate.constraints[at]->enabled.get() && candidate.structures.empty())
                    throw std::invalid_argument("An active constraint requires a structure");
                complete_changed(project, candidate);
                readmit_shared(project, candidate);
            }
            member.expression = text;
        });
    }
    // Its id and its text together, as the row was entered.
    static Edit constraint_row(Project& project, ParameterConstraint& member, std::string id, std::string text, std::vector<std::string> freed = {}) {
        return Edit(Footprint::relations(), [&project, &member, id = std::move(id), text = std::move(text), freed = std::move(freed)] {
            std::size_t at = 0;
            while (at < project.constraints.size() && project.constraints[at].get() != &member) ++at;
            if (at == project.constraints.size()) throw std::invalid_argument("The constraint is no longer in this project");
            {
                Project candidate = project;
                if (candidate.constraints[at]->id.value() != id) candidate.constraints[at]->id = id;
                candidate.constraints[at]->expression = text;
                if (candidate.constraints[at]->enabled.get() && candidate.structures.empty())
                    throw std::invalid_argument("An active constraint requires a structure");
                complete_changed(project, candidate);
                readmit_shared(project, candidate);
            }
            if (member.id.value() != id) member.id = id;
            member.expression = text;
            free_again(project, freed);
        });
    }
    static Edit constraint_enabled(Project& project, ParameterConstraint& member, bool enabled, std::vector<std::string> freed = {}) {
        return Edit(Footprint::relations(), [&project, &member, enabled, freed = std::move(freed)] {
            std::size_t at = 0;
            while (at < project.constraints.size() && project.constraints[at].get() != &member) ++at;
            if (at == project.constraints.size()) throw std::invalid_argument("The constraint is no longer in this project");
            {
                Project candidate = project;
                candidate.constraints[at]->enabled = enabled;
                if (enabled && candidate.structures.empty())
                    throw std::invalid_argument("An active constraint requires a structure");
                complete_changed(project, candidate);
                readmit_shared(project, candidate);
            }
            member.enabled = enabled;
            free_again(project, freed);
        });
    }

    // The last fit undone — undo_fit's restore, without its calculation (the door's own calculation
    // follows). It is worked out on a copy, which may refuse with nothing written, and the restored
    // parameters are then written: assignments, which cannot fail.
    static Edit undo_fit(Project& project) {
        return Edit(Footprint::none(), [&project] {
            Project restored = project;
            restore_fit_start(restored);
            detail::check_mode_amplitude_edit(project, restored);
            if (!copy_parameter_states(project, restored)) {
                throw std::logic_error("undo: the restored copy does not match the project");
            }
            copy_fit_result(project, restored);  // assignments too: cleared when the undo restored anything
        });
    }

    // The last fit undone back to the accepted state before it, for the assistant's Undo of a rejected trial (edi
    // ADR-0055). `accepted` is the project as the previous adopted fit left it and `before` the project as the undone
    // fit started; the first of them whose experiments and parameters still match the project is the target, and
    // everything it holds that a fit or a trial's setup changes comes back from it: every parameter's value, s.u.,
    // free flag and saved fit start, the relations, and the fit record (results, R factors, report). With neither,
    // this is undo_fit. Worked out on a copy, and the relations prepared, before anything live is written.
    static Edit undo_fit_to(Project& project, std::shared_ptr<const Project> before,
                            std::shared_ptr<const Project> accepted) {
        return Edit(Footprint::none(), [&project, before = std::move(before), accepted = std::move(accepted)] {
            Project restored = project;
            const bool undone = !restore_fit_start(restored).was_no_op;
            restore_kept_state(project, std::move(restored), undone ? accepted : nullptr, undone ? before : nullptr);
        });
    }
   private:
    // undo_fit_to's write: the first of `first` and `second` whose experiments and parameters
    // match `restored` gives every parameter's value, s.u., free flag and saved fit start, the relations and the fit
    // record; `restored` is then written onto `project`. Answers whether a state was found.
    static bool restore_kept_state(Project& project, Project restored, const std::shared_ptr<const Project>& first,
                                   const std::shared_ptr<const Project>& second) {
        const auto matches = [&restored](Project& kept) {
            if (kept.experiments.size() != restored.experiments.size()) return false;
            for (std::size_t i = 0; i < kept.experiments.size(); ++i)
                if (kept.experiments[i]->name.value() != restored.experiments[i]->name.value()) return false;
            const auto to = parameter_entries(restored);
            const auto from = parameter_entries(kept);
            if (to.size() != from.size()) return false;
            for (std::size_t i = 0; i < to.size(); ++i)
                if (to[i].path != from[i].path || !to[i].parameter || !from[i].parameter) return false;
            return true;
        };
        std::optional<Project> target;
        for (const auto& candidate : {first, second}) {
            if (target || !candidate) continue;
            Project kept = *candidate;
            if (matches(kept)) target = std::move(kept);
        }
        std::vector<bool> flags;
        std::optional<ItemVec<ParameterAlias>> aliases;
        std::optional<ItemVec<ParameterConstraint>> constraints;
        if (target) {
            const auto to = parameter_entries(restored);
            const auto from = parameter_entries(*target);
            for (std::size_t i = 0; i < to.size(); ++i) {
                Parameter& into = *to[i].parameter;
                const Parameter& kept = *from[i].parameter;
                into.value = kept.value.get();
                into.uncertainty = kept.uncertainty.get();
                into.start_value = kept.start_value.get();
                into.start_uncertainty = kept.start_uncertainty.get();
                into.given = kept.given;
                flags.push_back(kept.free.get());
            }
            std::vector<std::shared_ptr<ParameterAlias>> alias_rows;
            for (const auto& row : target->aliases) alias_rows.push_back(std::make_shared<ParameterAlias>(*row));
            std::vector<std::shared_ptr<ParameterConstraint>> constraint_rows;
            for (const auto& row : target->constraints)
                constraint_rows.push_back(std::make_shared<ParameterConstraint>(*row));
            aliases.emplace(std::move(alias_rows));
            constraints.emplace(std::move(constraint_rows));
            copy_fit_result(restored, *target);
        }
        detail::check_mode_amplitude_edit(project, restored);
        if (!copy_parameter_states(project, restored)) {
            throw std::logic_error("undo: the restored copy does not match the project");
        }
        if (target) {
            const auto live = parameter_entries(project);
            for (std::size_t i = 0; i < live.size() && i < flags.size(); ++i)
                live[i].parameter->free = static_cast<bool>(flags[i]);
            project.aliases = std::move(*aliases);
            project.constraints = std::move(*constraints);
        }
        copy_fit_result(project, restored);
        return target.has_value();
    }
    struct ResultOperation {};
    static AtomSite& candidate_site(Structure& candidate, const AtomSite& site) {
        const auto found = std::ranges::find_if(candidate.atom_sites, [&](const auto& row) {
            return row->id.value() == site.id.value();
        });
        if (found == candidate.atom_sites.end()) throw std::invalid_argument("The atom site is no longer in this structure");
        return **found;
    }

    template <typename Change>
    static Edit space_group_change(SpaceGroup& group, Change change) {
        return Edit(Footprint::every(kStructureSections | Sections{Section::Links, Section::FitShare}), [&group, change = std::move(change)] {
            Structure* structure = group.holder.structure;
            const auto complete = [](Structure& target) {
                if (!target.magnetic->space_group_declared) {
                    target.magnetic.modify([](MagneticDescription& magnetic) { magnetic.space_group_declared = true; });
                }
                complete_atom_site_moments(target);
            };
            const bool magnetic = structure != nullptr && !structure->magnetic->operations.empty();
            if (magnetic) {
                Structure candidate = *structure;
                change(candidate.space_group);
                complete(candidate);
                detail::check_structure_mode_edit(*structure, candidate);
            } else if (structure != nullptr) {
                check_structure_change(*structure, [&](Structure& candidate) { change(candidate.space_group); });
            }
            change(group);
            if (magnetic) complete(*structure);
            if (structure != nullptr) {
                rekey_extracted_intensities(*structure);
                rekey_sample_broadening(*structure);
            }
        });
    }

    // The form a site's symmetry gives a new moment, as opening the saved project would. Empty without a magnetic
    // group, or for a structure crysta refuses, which its calculation reports.
    static std::string new_moment_form(const Structure& structure, const AtomSite& site) {
        if (structure.magnetic->operations.empty()) return {};
        Structure alone = structure;
        while (!alone.atom_site_moment.empty()) alone.atom_site_moment.erase_at(0);
        AtomSiteMoment moment;
        moment.id = site.id.value();
        alone.atom_site_moment.push_back(moment);
        try {
            complete_atom_site_moments(alone, true);
        } catch (const std::exception&) {
            return {};
        }
        return alone.atom_site_moment[0]->symmform.value();
    }

    template <typename Change>
    static void check_structure_change(Structure& structure, Change&& change) {
        const Project* project = structure.atom_sites.host();
        if (structure.magnetic->kept_iso.empty() &&
            structure.atom_site_moment.empty() &&
            (project == nullptr || (!detail::has_magnetic_moments(*project) &&
                                    !detail::has_magnetic_mode_families(*project)))) return;
        Structure candidate = structure;
        change(candidate);
        detail::check_structure_mode_edit(structure, candidate);
    }

    template <typename Change>
    static void check_relation_change(Project& project, Change&& change) {
        if (!detail::has_magnetic_moments(project) && !detail::has_magnetic_mode_families(project)) return;
        Project candidate = project;
        change(candidate);
        detail::complete_edit_relations(candidate);
        detail::check_mode_amplitude_edit(project, candidate);
    }

    template <typename Row, typename Change>
    static Edit change_relation_row(Project& project, ItemVec<Row> Project::* collection, Row& row, Change change) {
        return Edit(Footprint::relations(), [&project, collection, &row, change = std::move(change)] {
            const auto& rows = project.*collection;
            const auto found = std::ranges::find_if(rows, [&](const auto& member) { return member.get() == &row; });
            if (found == rows.end()) throw std::invalid_argument("The relation row is no longer in this project");
            const auto index = static_cast<std::size_t>(found - rows.begin());
            check_relation_change(project, [&](Project& candidate) { change(*(candidate.*collection)[index]); });
            change(row);
        });
    }

    // Every factory names what it may change, so one that names nothing does not compile (edi ADR-0149).
    Edit(Footprint footprint, std::function<void()> operation)
        : footprint_(std::move(footprint)), operation_(std::move(operation)) {}
    Edit(Footprint footprint, ResultOperation /*tag*/, std::function<AppliedResult()> operation)
        : footprint_(std::move(footprint)), result_operation_(std::move(operation)) {}

    // A structure's own parts, and the rows its experiments keep for it, which follow its space group and method.
    static Footprint structure_footprint(const Structure& structure) {
        return Footprint::structure(structure) | Footprint::every({Section::Links, Section::FitShare});
    }
    // The same for an edit that may change the axes, which carries the special reflections' indices with them.
    static Footprint axes_footprint(const Structure& structure) {
        return structure_footprint(structure) | Footprint::every({Section::Reflections});
    }
    // A row does not know whose it is. Only an experiment brings data.
    template <typename Row>
    static Footprint row_footprint() {
        return std::is_same_v<Row, BraggPdExperiment> ? Footprint::loaded() : Footprint::document();
    }

    // The row factories' one body each, for the model row types above only: nothing outside this
    // class names them.
    template <typename Row>
    static Edit appending(ItemVec<Row>& rows, const Row& row) {
        // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks): the std::function owns the capture.
        return Edit(row_footprint<Row>(), ResultOperation{}, [&rows, row = std::make_shared<Row>(row)] {
            auto inserted=std::make_shared<Row>(*row);
            if constexpr (std::is_same_v<Row, AtomSite>) {
                if (Structure* structure = rows.holder()) {
                    check_structure_change(*structure, [&](Structure& candidate) {
                        candidate.atom_sites.push_back(*inserted);
                    });
                }
            }
            rows.push_back(inserted);
            if constexpr (std::is_same_v<Row,AtomSite>) return AppliedResult{nullptr,nullptr,inserted.get()};
            else if constexpr (std::is_same_v<Row,ExcludedRegion>) return AppliedResult{nullptr,nullptr,nullptr,inserted.get()};
            else if constexpr (std::is_same_v<Row,LinkedStructure>) return AppliedResult{nullptr,nullptr,nullptr,nullptr,inserted.get()};
            else return AppliedResult{};
        });
    }
    template <typename Row>
    static Edit erasing(ItemVec<Row>& rows, std::size_t index) {
        return removing(row_footprint<Row>(), [&rows] { return rows.host(); }, [&rows, index] { rows.erase_at(index); });
    }
    // What goes out of the model takes the aliases of its parameters with it, and the constraints that use them
    // (edi ADR-0024 point 11), in the same step.
    static Edit removing(Footprint footprint, std::function<Project*()> owner, std::function<void()> removal) {
        Edit edit(std::move(footprint), std::move(removal));
        edit.owner_ = std::move(owner);
        return edit;
    }
    // An experiment put in another's place: the names of what the new one does not have go in the same way.
    static Edit replacing(Project& project, std::function<AppliedResult()> change) {
        Edit edit(Footprint::loaded(), ResultOperation{}, std::move(change));
        edit.owner_ = [&project] { return &project; };
        return edit;
    }
    // A project that declares a scan fits its one template experiment against each file (edi ADR-0017 §19): an
    // edit that would leave it another number of experiments is refused.
    static void require_scan_template(const Project& project, std::size_t experiments) {
        if (project.sequential_fit.declared() && experiments != 1) {
            throw std::invalid_argument(
                "this project declares a scan (_sequential_fit), which fits one template experiment against each "
                "file: an edit leaving it " + std::to_string(experiments) + " experiments is refused");
        }
    }
    // A structure's name as links spell it: an empty one is `structure` (the loader's rule).
    static std::string spelled_structure(const std::string& id) { return id.empty() ? std::string("structure") : id; }
    // An empty mode is the undeclared one.
    static void switch_fitting_mode(Project& project, const std::string& mode) {
        if (mode.empty()) project.fitting_mode.clear();
        else set_fitting_mode(project, mode);
        // Stored groups take effect in the new mode (ADR-0116).
        (void)settle_parametric_shared(project);
    }
    static void require_region(const ExperimentBase& experiment, std::size_t row) {
        if (row >= experiment.excluded_regions.size()) {
            throw std::out_of_range("the experiment has no excluded region " + std::to_string(row));
        }
    }
    // Refuses an id whose item a collection other than the model's own ItemVec<Item> holds: a
    // caller's keyed type derived from a model type would bring its own rename rule (KeyTraits),
    // which could write and then throw. A detached id has no rule to run.
    template <typename Item>
    static void require_model_owner(const ItemKey& id, const char* what) {
        if (id.owner() != nullptr && dynamic_cast<const ItemVec<Item>*>(id.owner()) == nullptr) {
            throw std::invalid_argument(std::string(what) + " is not held by the model's own collection");
        }
    }

    AppliedResult run() const {
        if (result_operation_) return result_operation_();
        operation_();
        return {};
    }
    Project* project_of_edit() const {
        if (owner_) return owner_();
        if (const Structure* structure = footprint_.named_structure()) return structure->atom_sites.host();
        if (const ExperimentBase* experiment = footprint_.named_experiment()) return experiment->background.host();
        return nullptr;
    }

    Footprint footprint_;
    bool in_place_ = false;
    bool as_held_ = false;
    std::function<void()> operation_;
    std::function<AppliedResult()> result_operation_;
    std::function<Project*()> owner_;
    std::shared_ptr<RemovedNames> removed_names_ = std::make_shared<RemovedNames>();
};

}  // namespace edi

#endif  // EDI_EDIT_HPP
