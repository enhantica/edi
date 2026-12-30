// SPDX-License-Identifier: BSD-3-Clause
#include "edi/ascii_text.hpp"
#include "edi/assistant.hpp"

#include <atomic>
#include <chrono>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <type_traits>
#include <utility>

#include "assistant_json.hpp"
#include "assistant_parameter_edits.hpp"
#include "assistant_capabilities.hpp"
#include "assistant_skills.hpp"
#include "edi/calculation.hpp"
#include "edi/fittability.hpp"
#include "edi/background_estimate.hpp"
#include "edi/categories.hpp"
#include "edi/display.hpp"
#include "edi/fit_job.hpp"
#include "edi/io.hpp"
#include "edi/online_link.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/version.hpp"
#include "edi/selectors.hpp"
#include "fit_inputs.hpp"
#include "program_export.hpp"

namespace edi::assistant {
using namespace detail;
namespace {
const char* dependence(Dependence value) {
    switch (value) {
        case Dependence::Independent: return "independent";
        case Dependence::SymmetryFixed: return "symmetry_fixed";
        case Dependence::SymmetryTied: return "symmetry_tied";
        case Dependence::Constrained: return "constrained";
    }
    return "unknown";
}
// Sampled backgrounds can have thousands of held anchors. Keep every free or dependent anchor in the context.
struct BackgroundContext {
    std::set<const Parameter*> omitted;

    explicit BackgroundContext(const Project* project) {
        if (!project) return;
        constexpr std::size_t inline_fixed_anchors = 128;
        for (const auto& experiment : project->experiments) {
            std::vector<const Parameter*> fixed;
            for (const auto& point : experiment->background) {
                const auto& intensity = point->intensity;
                if (!intensity.free.get() && intensity.dependence == Dependence::Independent)
                    fixed.push_back(&intensity);
            }
            if (fixed.size() > inline_fixed_anchors) omitted.insert(fixed.begin(), fixed.end());
        }
    }

    std::vector<const LineSegment*> anchors(const ExperimentBase& experiment) const {
        std::vector<const LineSegment*> rows;
        for (const auto& point : experiment.background)
            if (!omitted.contains(&point->intensity)) rows.push_back(point.get());
        return rows;
    }
};

J parameters(Project& project, const std::set<const Parameter*>& omitted = {}) {
    std::map<const Parameter*, std::string> names;
    for (const auto& slot : named_slots(project)) names[slot.parameter] = slot.unique_name;
    A rows;
    // A disabled linked structure's or link's parameter is in no view: edi::ActiveView.
    const ActiveView shown(project);
    for (const auto& entry : parameter_entries(project)) {
        if (omitted.contains(entry.parameter) || !shown.shown(entry.parameter)) continue;
        const Parameter& p = *entry.parameter;
        const auto named = names.find(&p);
        const std::string unique_name = named == names.end() ? std::string() : named->second;
        J row = O{{"path", entry.path}, {"unique_name", unique_name}, {"value", p.value.get()},
                            {"uncertainty", p.uncertainty.get().is_known() ? J(*p.uncertainty.get()) : J(nullptr)},
                            {"free", p.free.get()}, {"dependence", dependence(p.dependence)},
                            {"refinable",entry.refinable},{"fittable",independently_fittable(entry)},
                            {"fit_reason",p.fit_reason},
                            {"unit", !p.spec ? std::string("dimensionless")
                                     : entry.coefficient_label.empty() ? std::string(p.spec->units)
                                     : units_label(uid_of(*p.spec), entry.coefficient_label)}};
        rows.push_back(std::move(row));
    }
    return rows;
}
// Exact borrowed-value admission through the existing JSON writer's byte rules.
std::uint64_t encoded_text(std::string_view text, bool identity = false) {
    if ((identity && text.size() > Limits::id_bytes) || !utf8(text))
        refuse(identity && text.size() > Limits::id_bytes ? "resource_exhausted" : "invalid_argument", "Invalid or oversized project metadata text");
    try { return json::encoded_string_size(text); }
    catch (const std::length_error&) { refuse("resource_exhausted", "Project metadata text exceeds context capacity"); }
}
std::uint64_t encoded_fields(std::initializer_list<std::pair<std::string_view, std::uint64_t>> fields) {
    std::uint64_t total = 2;
    bool comma = false;
    for (const auto& [key, value] : fields) {
        const auto prefix = encoded_text(key) + 1 + (comma ? 1 : 0);
        total += prefix + value; comma = true;
    }
    return total;
}
template<class Range, class Size>
std::uint64_t encoded_rows(const Range& rows, Size size) {
    std::uint64_t total = 2;
    bool comma = false;
    for (const auto& row : rows) {
        const auto value = size(row);
        const std::uint64_t prefix = comma ? 1 : 0;
        total += prefix + value; comma = true;
    }
    return total;
}
std::uint64_t encoded_finite(double value) {
    if (!std::isfinite(value)) refuse("invalid_argument", "Project metadata contains a nonfinite scientific value");
    return payload_size(J(value));
}
std::uint64_t encoded_optional(const std::optional<double>& value) { return value ? encoded_finite(*value) : 4; }
std::string_view metadata_key(const ItemKey& value, std::string_view fallback) {
    const auto& raw = value.value();
    (void)encoded_text(raw, true);
    return raw.empty() ? fallback : std::string_view(raw);
}

struct MeasurementFacts {
    bool powder = false, has_axis = false;
    std::string_view status = "absent", weighting = "unavailable", kind, unit;
    std::size_t count = 0, intensities = 0, uncertainties = 0;
    std::optional<double> minimum, maximum;
};
MeasurementFacts measurement_facts(const BraggPdExperiment& experiment) {
    MeasurementFacts out;
    out.powder = experiment.experiment_type.effective_sample_form() == SampleFormEnum::POWDER;
    if (!holds_measured_data(experiment) && !online::data_link(experiment).empty()) {
        out.status = "linked_pending";
        return out;
    }
    if (!out.powder) {
        if (!experiment.reflections) return out;
        const auto& data = *experiment.reflections;
        out.has_axis = true; out.kind = "miller_indices"; out.unit = "dimensionless";
        out.count = data.index_h.size(); out.intensities = data.intensity_meas.size();
        out.uncertainties = data.intensity_meas_su.size();
        bool valid = !experiment.data && data.rectangular();
        for (const auto value : data.intensity_meas.get()) valid = valid && std::isfinite(value);
        for (const auto value : data.intensity_meas_su.get()) valid = valid && std::isfinite(value) && value > 0;
        for (const auto value : data.wavelength.get()) valid = valid && std::isfinite(value) && value > 0;
        out.status = valid ? "present" : "invalid";
        if (valid && out.intensities && !experiment.calculation_only)
            out.weighting = "measured_standard_uncertainty";
        return out;
    }
    if (!experiment.data) return out;
    const auto& data = *experiment.data;
    const auto& theta = data.two_theta.get(); const auto& tof = data.time_of_flight.get();
    out.intensities = data.intensity_meas.size(); out.uncertainties = data.intensity_meas_su.size();
    out.status = "invalid";
    if (bool(theta) == bool(tof)) return out;
    const auto& values = theta ? *theta : *tof;
    bool valid = !experiment.reflections;
    for (const auto value : values) valid = valid && std::isfinite(value);
    for (const auto value : data.intensity_meas.get()) valid = valid && std::isfinite(value);
    bool usable_su = out.uncertainties == values.size() && out.uncertainties != 0;
    // What a fit weighs: the points outside the excluded ones, of which some must be left. An excluded point that was not
    // measured has a zero.
    if (usable_su) {
        const std::vector<double>& su = data.intensity_meas_su.get();
        const std::vector<bool> excluded = program_export::excluded_points(values, experiment);
        for (std::size_t i = 0; i < su.size(); ++i)
            usable_su = usable_su && std::isfinite(su[i]) && (su[i] > 0 || (su[i] == 0 && excluded[i]));
        usable_su = usable_su && std::find(excluded.begin(), excluded.end(), false) != excluded.end();
    }
    const bool measured = out.intensities == values.size() && (out.uncertainties == 0 || usable_su);
    const bool mode_matches = bool(theta) == (experiment.effective_beam_mode() == BeamModeEnum::CONSTANT_WAVELENGTH);
    const bool observations_valid = experiment.calculation_only ? out.intensities == 0 && out.uncertainties == 0 : measured;
    if (valid && mode_matches && observations_valid) out.status = "present";
    if (valid) {
        out.has_axis = true; out.kind = theta ? "two_theta" : "time_of_flight";
        out.unit = theta ? "degrees" : "µs"; out.count = values.size();
        if (!values.empty()) {const auto bounds = std::minmax_element(values.begin(), values.end());out.minimum=*bounds.first;out.maximum=*bounds.second;}
    }
    if (valid && mode_matches && observations_valid && !experiment.calculation_only && usable_su)
        out.weighting = "measured_standard_uncertainty";
    return out;
}

// Which of a single crystal's reflections the fit uses, as crysta's admission counts them; null for a powder or a
// single crystal without measured reflections. The metadata and its size both read this one object.
J reflection_admission_summary(const Project& project, const ExperimentBase& experiment) {
    std::size_t index = project.experiments.size();
    for (std::size_t i = 0; i < project.experiments.size(); ++i)
        if (project.experiments[i].get() == &experiment) index = i;
    std::optional<ReflectionAdmission> reduced;
    try {
        reduced = reflection_admission(project, index);
    } catch (const std::exception&) {
        return J(nullptr);  // a project crysta cannot take yet has no admission
    }
    if (!reduced) return J(nullptr);
    const auto ratio = [](const std::optional<double>& value) -> J {
        return value && std::isfinite(*value) ? J(*value) : J(nullptr);
    };
    A omitted;
    for (const auto& row : experiment.excluded_reflections)
        omitted.push_back(O{{"id", row->id.value()}, {"index_h", static_cast<double>(row->index_h.get())},
                            {"index_k", static_cast<double>(row->index_k.get())}, {"index_l", static_cast<double>(row->index_l.get())}});
    return O{{"merge", experiment.reflns_merge.value_or("none")}, {"absences", experiment.reflns_absences.value_or("include")},
             {"measured", static_cast<double>(reduced->measured)}, {"unique", static_cast<double>(reduced->unique)},
             {"used", static_cast<double>(reduced->used)}, {"excluded", static_cast<double>(reduced->excluded)},
             {"absent", static_cast<double>(reduced->absent)}, {"r_int", ratio(reduced->r_int)}, {"r_sigma", ratio(reduced->r_sigma)},
             {"absent_mean_i_over_sigma", ratio(reduced->absent_mean_i_over_sigma)}, {"excluded_reflections", std::move(omitted)}};
}

std::uint64_t project_metadata_size(const Project* project, const BackgroundContext& background) {
    if (!project) return encoded_fields({{"structures", 2}, {"datasets", 2},
        {"relations", encoded_fields({{"aliases", 2}, {"constraints", 2}})}});
    // The scientific context shows what the user's views show (edi::ActiveView): no disabled phase, and only
    // enabled links. The size below and the payload in project_metadata walk the same rows.
    const ActiveView shown(*project);
    const auto structures = encoded_rows(shown.structures(), [](const auto& structure) {
        const auto sites = encoded_rows(structure->atom_sites, [](const auto& site) {
            return encoded_fields({{"id", encoded_text(site->id.value(), true)}, {"type_symbol", encoded_text(site->type_symbol.value())},
                {"wyckoff", encoded_text(site->wyckoff_letter.value())}, {"adp_type", encoded_text(site->adp_type.value())}});
        });
        const auto anisotropic = encoded_rows(structure->atom_site_aniso, [](const auto& site) { return encoded_text(site->id.value(), true); });
        const auto& sg = structure->space_group;
        return encoded_fields({{"id", encoded_text(metadata_key(structure->name, "structure"), true)},
            {"space_group", encoded_fields({{"hm", encoded_text(sg.name_h_m.value())}, {"setting", encoded_text(sg.coord_system_code.value())},
                {"it_number", sg.it_number ? payload_size(J(*sg.it_number)) : 4}})},
            {"sites", sites}, {"anisotropic_site_ids", anisotropic}});
    });
    const auto datasets = encoded_rows(project->experiments, [project, &background](const auto& experiment) {
        const auto facts = measurement_facts(*experiment);
        std::uint64_t profile_options=2;bool profile_comma=false;
        if (facts.powder) visit_supported_peak_profiles(experiment->effective_beam_mode(),[&](const std::string& token) {
            const auto size=encoded_text(token)+(profile_comma?1:0);
            profile_options+=size;profile_comma=true;
        });
        const auto absorption_tokens=facts.powder ? supported_absorption_families(experiment->effective_beam_mode()) : std::vector<std::string>{};
        const auto absorption_options=encoded_rows(absorption_tokens,[](const auto& token){return encoded_text(token);});
        const auto extinction_tokens=facts.powder ? std::vector<std::string>{} : extinction_type_tokens();
        const auto distribution_tokens=!facts.powder && experiment->extinction.mosaic_distribution ? mosaic_distribution_tokens() : std::vector<std::string>{};
        const auto extinction_options=encoded_rows(extinction_tokens,[](const auto& token){return encoded_text(token);});
        const auto distribution_options=encoded_rows(distribution_tokens,[](const auto& token){return encoded_text(token);});
        const auto exclusions = encoded_rows(experiment->excluded_regions, [](const auto& region) {
            return encoded_fields({{"id", encoded_text(region->id.value(), true)}, {"first", encoded_finite(region->first.get())}, {"second", encoded_finite(region->second.get())}});
        });
        const auto phases = encoded_rows(ActiveView(*project).links(*experiment), [](const auto& phase) {
            return encoded_fields({{"structure_id", encoded_text(metadata_key(phase->structure_id, "structure"), true)}, {"enabled", phase->enabled.get() ? 4 : 5}});
        });
        const auto visible_anchors = background.anchors(*experiment);
        const auto anchors = encoded_rows(visible_anchors, [](const auto* point) {
            return encoded_fields({{"id", encoded_text(point->id.value(), true)}, {"position", encoded_finite(point->position.get())},
                {"intensity", encoded_finite(point->intensity.value.get())}, {"uncertainty", encoded_optional(point->intensity.uncertainty.get().number())},
                {"free", point->intensity.free.get() ? 4 : 5}, {"dependence", encoded_text(dependence(point->intensity.dependence))}});
        });
        const auto axis_size = facts.has_axis ? encoded_fields({{"kind",encoded_text(facts.kind)},{"unit",encoded_text(facts.unit)},
            {"count",payload_size(J(static_cast<double>(facts.count)))},{"min",encoded_optional(facts.minimum)},{"max",encoded_optional(facts.maximum)}}) : 4;
        const auto terms = encoded_rows(experiment->background_terms, [](const auto& term) {
            return encoded_fields({{"id",encoded_text(term->id.value(),true)},{"order",payload_size(J(term->order.get()))},
                {"coefficient",encoded_finite(term->coef.value.get())},{"uncertainty",encoded_optional(term->coef.uncertainty.get().number())},
                {"free",term->coef.free.get()?4:5},{"dependence",encoded_text(dependence(term->coef.dependence))}});
        });
        const auto options = facts.powder ? background_estimate_options(*experiment) : BackgroundEstimateOptions{};
        const auto estimate = encoded_fields({{"mode",encoded_text(facts.powder ? background_estimate_mode(*experiment) : std::string{})},{"method",encoded_text(options.method)},
            {"width",encoded_optional(options.width)},{"smoothness",encoded_optional(options.smoothness)},{"n_points",encoded_optional(options.n_points)},
            {"tolerance",encoded_optional(options.tolerance)},{"in_peaks",encoded_text(options.in_peaks)},
            {"use_model",encoded_text(options.use_model)},{"max_terms",encoded_optional(options.max_terms)}});
        return encoded_fields({{"id", encoded_text(metadata_key(experiment->name, "experiment"), true)},
            {"sample_form",encoded_text(token(experiment->experiment_type.effective_sample_form()))},
            {"beam_mode", encoded_text(token(experiment->effective_beam_mode()))}, {"probe", encoded_text(token(experiment->experiment_type.effective_radiation_probe()))},
            {"calculation_only", experiment->calculation_only ? 4 : 5}, {"data_status", encoded_text(facts.status)}, {"axis", axis_size},
            {"observations", encoded_fields({{"intensity_count", payload_size(J(static_cast<double>(facts.intensities)))},
                {"sigma_count", payload_size(J(static_cast<double>(facts.uncertainties)))}, {"weighting", encoded_text(facts.weighting)}})},
            {"peak_profile",facts.powder ? encoded_text(effective_peak_type(*experiment)) : 4},
            {"peak_profile_options",profile_options},
            {"absorption_type",facts.powder ? encoded_text(experiment->absorption.type?std::string_view(*experiment->absorption.type):std::string_view("none")) : 4},
            {"absorption_type_options",absorption_options},
            {"extinction_type",facts.powder ? 4 : encoded_text(experiment->extinction.type.value_or("none"))},
            {"extinction_type_options",extinction_options},
            {"mosaic_distribution",!facts.powder && experiment->extinction.mosaic_distribution ? encoded_text(*experiment->extinction.mosaic_distribution) : 4},
            {"mosaic_distribution_options",distribution_options},{"cutoff_widths",facts.powder ? encoded_finite(experiment->peak.cutoff_fwhm) : 4},
            {"dataset_weight", encoded_finite(experiment->dataset_weight)}, {"excluded_regions", exclusions}, {"phases", phases},
            {"background", facts.powder ? encoded_fields({{"type", encoded_text(experiment->background_type)}, {"origin", encoded_optional(experiment->background_origin)},
                {"x_min", encoded_optional(experiment->background_x_min)}, {"x_max", encoded_optional(experiment->background_x_max)},
                {"anchors", anchors},
                {"fixed_anchors_omitted", payload_size(J(static_cast<double>(experiment->background.size() - visible_anchors.size())))},
                {"terms",terms},{"estimate",estimate}}) : 4},
            {"reflection_admission", payload_size(reflection_admission_summary(*project, *experiment))}});
    });
    // The relations the user's views show (ActiveView, reviews 31 and 32): a disabled phase's stay out of the context
    // and of its size alike.
    const ActiveView view(*project);
    const auto aliases = encoded_rows(view.aliases(), [](const auto& alias) {
        return encoded_fields({{"id", encoded_text(alias->id.value(), true)}, {"parameter_unique_name", encoded_text(alias->parameter_unique_name.value(), true)}});
    });
    const auto constraints = encoded_rows(view.constraints(), [](const auto& constraint) {
        return encoded_fields({{"id", encoded_text(constraint->id.value(), true)}, {"expression", encoded_text(constraint->expression.value())}, {"enabled", constraint->enabled.get() ? 4 : 5}});
    });
    return encoded_fields({{"structures", structures}, {"datasets", datasets}, {"relations", encoded_fields({{"aliases", aliases}, {"constraints", constraints}})}});
}

// Construction follows complete borrowed-value preflight; no nested value is charged twice.
J project_metadata(const Project* project, const BackgroundContext& background) {
    A structures, datasets, aliases, constraints;
    const auto append = [](A& target, J row) { target.push_back(std::move(row)); };
    const auto finite = [](double value) -> J {
        if (!std::isfinite(value)) refuse("invalid_argument", "Project metadata contains a nonfinite scientific value");
        return value;
    };
    const auto optional = [&](const std::optional<double>& value) -> J { return value ? finite(*value) : J(nullptr); };
    if (project) {
        const ActiveView scientific(*project);  // as project_metadata_size
        for (const Structure* structure : scientific.structures()) {
            A sites, anisotropic;
            for (const auto& site : structure->atom_sites)
                append(sites, O{{"id", site->id.value()}, {"type_symbol", site->type_symbol.value()},
                                {"wyckoff", site->wyckoff_letter.value()}, {"adp_type", site->adp_type.value()}});
            for (const auto& site : structure->atom_site_aniso) append(anisotropic, site->id.value());
            const auto& sg = structure->space_group;
            append(structures, O{{"id", KeyTraits<Structure>::canonical(structure->name.value())},
                {"space_group", O{{"hm", sg.name_h_m.value()}, {"setting", sg.coord_system_code.value()},
                                 {"it_number", sg.it_number ? J(*sg.it_number) : J(nullptr)}}},
                {"sites", std::move(sites)}, {"anisotropic_site_ids", std::move(anisotropic)}});
        }
        for (const auto& experiment : project->experiments) {
            A exclusions, phases, anchors;
            for (const auto& region : experiment->excluded_regions)
                append(exclusions, O{{"id", region->id.value()}, {"first", finite(region->first.get())}, {"second", finite(region->second.get())}});
            for (const LinkedStructure* phase : scientific.links(*experiment))
                append(phases, O{{"structure_id", KeyTraits<Structure>::canonical(phase->structure_id.value())}, {"enabled", phase->enabled.get()}});
            const auto visible_anchors = background.anchors(*experiment);
            for (const auto* point : visible_anchors)
                append(anchors, O{{"id", point->id.value()}, {"position", finite(point->position.get())},
                    {"intensity", finite(point->intensity.value.get())}, {"uncertainty", optional(point->intensity.uncertainty.get().number())},
                    {"free", point->intensity.free.get()}, {"dependence", dependence(point->intensity.dependence)}});
            const auto facts = measurement_facts(*experiment);
            J axis;
            if (facts.has_axis) axis=O{{"kind",std::string(facts.kind)},{"unit",std::string(facts.unit)},
                {"count",static_cast<double>(facts.count)},{"min",optional(facts.minimum)},{"max",optional(facts.maximum)}};
            A terms;
            for (const auto& term : experiment->background_terms)
                append(terms,O{{"id",term->id.value()},{"order",term->order.get()},{"coefficient",finite(term->coef.value.get())},
                    {"uncertainty",optional(term->coef.uncertainty.get().number())},{"free",term->coef.free.get()},{"dependence",dependence(term->coef.dependence)}});
            const auto options=facts.powder ? background_estimate_options(*experiment) : BackgroundEstimateOptions{};
            J estimate=O{{"mode",facts.powder ? background_estimate_mode(*experiment) : std::string{}},{"method",options.method},{"width",optional(options.width)},
                {"smoothness",optional(options.smoothness)},{"n_points",optional(options.n_points)},{"tolerance",optional(options.tolerance)},
                {"in_peaks",options.in_peaks},{"use_model",options.use_model},{"max_terms",optional(options.max_terms)}};
            A absorption_options;
            if (facts.powder) for(const auto& token:supported_absorption_families(experiment->effective_beam_mode()))append(absorption_options,J(token));
            A extinction_options,distribution_options;
            if(!facts.powder)for(const auto& value:extinction_type_tokens())append(extinction_options,J(value));
            if(!facts.powder && experiment->extinction.mosaic_distribution)for(const auto& value:mosaic_distribution_tokens())append(distribution_options,J(value));
            A profile_options;
            if (facts.powder) visit_supported_peak_profiles(experiment->effective_beam_mode(),[&](const std::string& token){append(profile_options,J(token));});
            append(datasets, O{{"id", KeyTraits<BraggPdExperiment>::canonical(experiment->name.value())},
                {"sample_form",token(experiment->experiment_type.effective_sample_form())},
                {"beam_mode", token(experiment->effective_beam_mode())}, {"probe", token(experiment->experiment_type.effective_radiation_probe())},
                {"calculation_only", experiment->calculation_only}, {"data_status",std::string(facts.status)}, {"axis", std::move(axis)},
                {"observations", O{{"intensity_count", static_cast<double>(facts.intensities)}, {"sigma_count", static_cast<double>(facts.uncertainties)}, {"weighting",std::string(facts.weighting)}}},
                {"peak_profile",facts.powder ? J(effective_peak_type(*experiment)) : J(nullptr)},{"peak_profile_options",std::move(profile_options)},
                {"absorption_type",facts.powder ? (experiment->absorption.type?J(*experiment->absorption.type):J("none")) : J(nullptr)},{"absorption_type_options",std::move(absorption_options)},
                {"extinction_type",facts.powder ? J(nullptr) : J(experiment->extinction.type.value_or("none"))},{"extinction_type_options",std::move(extinction_options)},
                {"mosaic_distribution",!facts.powder && experiment->extinction.mosaic_distribution ? J(*experiment->extinction.mosaic_distribution) : J(nullptr)},
                {"mosaic_distribution_options",std::move(distribution_options)},
                {"cutoff_widths",facts.powder ? finite(experiment->peak.cutoff_fwhm) : J(nullptr)},{"dataset_weight", finite(experiment->dataset_weight)}, {"excluded_regions", std::move(exclusions)}, {"phases", std::move(phases)},
                {"background",facts.powder ? J(O{{"type", experiment->background_type}, {"origin", optional(experiment->background_origin)},
                                 {"x_min", optional(experiment->background_x_min)}, {"x_max", optional(experiment->background_x_max)},
                                 {"anchors", std::move(anchors)},
                                 {"fixed_anchors_omitted", static_cast<double>(experiment->background.size() - visible_anchors.size())},
                                 {"terms",std::move(terms)},{"estimate",std::move(estimate)}}) : J(nullptr)},
                {"reflection_admission", reflection_admission_summary(*project, *experiment)}});
        }
        const ActiveView view(*project);  // as the size accounting above
        for (const ParameterAlias* alias : view.aliases()) append(aliases, O{{"id", alias->id.value()}, {"parameter_unique_name", alias->parameter_unique_name.value()}});
        for (const ParameterConstraint* constraint : view.constraints())
            append(constraints, O{{"id", constraint->id.value()}, {"expression", constraint->expression.value()}, {"enabled", constraint->enabled.get()}});
    }
    return O{{"structures", std::move(structures)}, {"datasets", std::move(datasets)},
             {"relations", O{{"aliases", std::move(aliases)}, {"constraints", std::move(constraints)}}}};
}

J diagnostics(Project* project) {
    A rows;
    if (project) {
        const ActiveView shown(*project);  // a disabled phase's parameters are no diagnostic
        for (const auto& entry : parameter_entries(*project)) {
            if (!shown.shown(entry.parameter)) continue;
            const auto& p = *entry.parameter;
            if (!std::isfinite(p.value.get()) || (p.spec && (p.value.get() < p.spec->range.min || p.value.get() > p.spec->range.max)))
                rows.emplace_back(O{{"code", "edi.assistant.parameter_range"}, {"severity", "error"},
                                    {"path", entry.path}, {"message", "Parameter is outside its physical range"},
                                    {"params", O{}}, {"source", "edi_core"}});
        }
        rows.emplace_back(O{{"code", "edi.assistant.diagnostics_unavailable"}, {"severity", "info"},
                            {"path", ""}, {"message", "A general engine diagnostic/action catalog is not available"},
                            {"params", O{}}, {"source", "edi_core"}});
    }
    return rows;
}

void selected_id(const std::string& value) {
    if (value.size() > Limits::id_bytes) refuse("resource_exhausted", "Selected-file identity exceeds limit");
    if (value.empty() || !utf8(value) || value.find('\0') != std::string::npos)
        refuse("invalid_argument", "Invalid selected-file identity");
}
void selected_name(const std::string& value) {
    if (value.size() > SelectedFileLimits::name_bytes) refuse("resource_exhausted", "Selected-file name exceeds limit");
    if (value.empty() || !utf8(value) || value.front() == '/' || value.find('\\') != std::string::npos ||
        value.find(':') != std::string::npos || value.find('\0') != std::string::npos)
        refuse("invalid_argument", "Invalid relative selected-file name");
    for (std::size_t start = 0; start <= value.size();) {
        const auto end = value.find('/', start);
        const auto part = std::string_view(value).substr(start, end == std::string::npos ? value.size() - start : end - start);
        if (part.empty() || part == "." || part == "..") refuse("invalid_argument", "Selected-file name escapes its collection");
        if (end == std::string::npos) break;
        start = end + 1;
    }
}
std::string_view selected_text(const SelectedFile& file) {
    if (file.bytes.empty()) return {};
    return {reinterpret_cast<const char*>(file.bytes.data()), file.bytes.size()};
}
std::string_view selected_format(const SelectedFile& file) {
    // GPX is never unpickled or executed, even if a particular byte sequence happens to be UTF-8.
    const auto name = ascii_lower(file.relative_name);
    const auto text = selected_text(file);
    if (name.ends_with(".gpx") || text.find('\0') != std::string_view::npos) return selected_binary_format;
    if (utf8(text)) return selected_utf8_format;
    return windows_1252_text(text) ? selected_windows_1252_format : selected_binary_format;
}
J selected_descriptor(const SelectedFile& file) {
    const auto format = selected_format(file);
    return O{{"id", file.id}, {"name", file.relative_name}, {"bytes", static_cast<double>(file.bytes.size())},
             {"text_readable", format != selected_binary_format}, {"format", std::string(format)}};
}

J manifest() {
    A tools;
    const auto add = [&](const char* name, const char* description, O properties, A required, bool mutates = false) {
        if (mutates) { properties.emplace_back("plan_id", O{{"type", "string"}}); required.emplace_back("plan_id"); }
        tools.emplace_back(O{{"name", name}, {"description", description},
                             {"input_schema", O{{"type", "object"}, {"properties", std::move(properties)},
                                                {"required", std::move(required)}, {"additionalProperties", false}}}});
    };
    const J text = O{{"type", "string"}}, num = O{{"type", "number"}}, integer = O{{"type", "integer"}, {"minimum", 1}};
    const auto object = [](O fields, A required) -> J {
        return O{{"type", "object"}, {"properties", std::move(fields)}, {"required", std::move(required)},
                 {"additionalProperties", false}};
    };
    const auto array = [](J items) -> J { return O{{"type", "array"}, {"items", std::move(items)}}; };
    add("inspect_project", "Read the open project and parameter context", {}, {});
    add("list_parameters", "Read parameter paths, values, units and dependence", {}, {});
    add("diagnostics", "Read available physical diagnostics", {}, {});
    add("propose_plan", "Show a bounded refinement plan for explicit user approval",
        {{"summary", text}, {"groups", array(object({{"id", text}, {"paths", array(text)}}, {"id", "paths"}))},
         {"budget", object({{"max_trials", integer}, {"max_iterations", integer}, {"max_elapsed_ms", integer}},
                           {"max_trials", "max_iterations", "max_elapsed_ms"})},
         {"objective", object({{"absolute_tolerance", num}, {"relative_tolerance", num}},
                              {"absolute_tolerance", "relative_tolerance"})}},
        {"summary", "groups", "budget", "objective"});
    add("ask_question", "Ask the real user for scientific choices; wait for their answer before continuing",
        {{"text", text}, {"options", array(object({{"id", text}, {"label", text}, {"description", text}}, {"id", "label", "description"}))},
         {"recommended", O{{"type", A{"string", "null"}}}}, {"allow_free_text", O{{"type", "boolean"}}}},
        {"text", "options", "recommended", "allow_free_text"});
    add("set_parameters", "Set approved independent parameter values",
        {{"values", array(object({{"path", text}, {"value", num}}, {"path", "value"}))}}, {"values"}, true);
    add("set_free", "Choose the approved independent free flags",
        {{"flags", array(object({{"path", text}, {"free", O{{"type", "boolean"}}}}, {"path", "free"}))}}, {"flags"}, true);
    add("begin_trial", "Create one isolated candidate from the accepted state", {{"group_id", text}}, {"group_id"}, true);
    for (const char* name : {"fit_trial", "evaluate_trial", "discard_trial"})
        add(name, "Operate on the one owned refinement trial", {{"trial_id", text}}, {"trial_id"}, true);
    return tools;
}
}

struct Controller::State : std::enable_shared_from_this<Controller::State> {
    work::Worker& worker;
    Hooks hooks;
    Project* live = nullptr;
    Revision version;
    Revision request_version;
    std::uint64_t serial = 0, event_serial = 0;
    bool open = true, ready = false, response_done = false, had_tools = false;
    enum class OutputFailure { none, interrupted, resource };
    OutputFailure output_failure = OutputFailure::none;
    bool user_scope_committed = false;
    std::string conversation, request_trial;
    std::string phase = "disconnected", connection, turn, request, model, effort, text, active_job, question;
    J capabilities = A{}, history = A{}, attachments = A{};
    std::string selected_skill_id = "project-assistance";
    J question_record;
    SelectedFiles selected;
    J selected_manifest; // bounded descriptors only; canonical bytes live once in selected.files
    std::set<std::string> consumed_selected; // Message consumption, independent of retained task bytes.
    std::string selected_consumption_request;
    void clear_selected() noexcept { selected = SelectedFiles{}; selected_manifest = J{}; consumed_selected.clear(); selected_consumption_request.clear(); }
    J selection() const {
        if (!selected_manifest.is_null()) return selected_manifest;
        return O{{"collection_id", ""}, {"generation", "0"}, {"files", A{}}};
    }
    std::string question_call;
    using AnswerMap = std::map<std::string, std::pair<std::string, Reply>>;
    AnswerMap answers;
    AnswerMap::node_type pending_answer;
    struct Plan {
        std::string id;
        J description;
        std::map<std::string, std::set<std::string>> groups;
        std::set<std::string> allowed;
        std::uint64_t max_trials = 0, max_iterations = 0, max_ms = 0, started = 0, trials = 0;
        double absolute = 0, relative = 0;
        bool approved = false;
        WorkStamps stamps;
        edi::detail::FitInputs inputs;
    };
    std::optional<Plan> plan;
    struct Trial {
        std::string id, group, call_id, job_id;
        J scope;
        std::shared_ptr<Project> project, accepted;
        WorkStamps accepted_stamps, fitted_stamps;
        edi::detail::FitInputs accepted_inputs, fitted_inputs;
        work::Ticket baseline_ticket = 0;
        bool quarantined = false;
        std::uint64_t revision = 0;
        double baseline = std::numeric_limits<double>::quiet_NaN();
        // Borrowed only from this owned FitJob, or this Trial's local refusal.
        const FitReport* report = nullptr;
        std::optional<FitReport> local_report;
        std::unique_ptr<FitJob> job;
    };
    std::shared_ptr<Trial> trial;
    struct Cached { std::string binding; Reply reply; };
    std::uint64_t history_used = 2, cache_used = 2;
    std::string admitting_call, active_call;
    J admitting_event;
    struct Hold { std::uint64_t history = 0, cache = 0; };
    std::map<std::string, Hold> holds;
    using CallMap = std::map<std::string, Cached>;
    using HoldMap = std::map<std::string, Hold>;
    CallMap calls;
    struct Retention {
        std::unique_ptr<TerminalRetention> lease;
        bool quarantined = false;
    };
    using RetentionMap = std::map<std::string, Retention>;
    RetentionMap retentions;
    struct Admission {
        Reply result;
        J history;
        CallMap::node_type call;
        HoldMap::node_type hold;
        RetentionMap::node_type retention;
        std::uint64_t history_bytes = 0, cache_bytes = 0;
        // A question can fail publication after admission. Prepare its complete
        // interrupted alternative before exposing the pending question.
        J interrupted_history;
        CallMap::node_type interrupted_call;
        std::uint64_t interrupted_history_bytes = 0, interrupted_cache_bytes = 0;
    };
    std::optional<Admission> admission;
    Reply admitted() {
        if (!admission) throw std::logic_error("No prepared assistant admission");
        return std::move(admission->result);
    }
    Reply output_refusal() const {
        return output_failure == OutputFailure::resource
            ? failure("resource_exhausted", "Assistant output could not be retained")
            : failure("interrupted", "Assistant publication was interrupted");
    }
    void publication_failed(OutputFailure reason) noexcept {
        output_failure = reason;
        interrupt_output();
    }

    State(work::Worker& runner, Hooks services) : worker(runner), hooks(std::move(services)) {
        if (!hooks.monotonic_ms) hooks.monotonic_ms = [] {
            return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count());
        };
    }
    std::string id(const char* kind) {
        static std::atomic<std::uint64_t> next{0};
        auto value = next.load();
        do {
            if (value == UINT64_MAX) refuse("resource_exhausted", "Assistant identity limit exceeded");
        } while (!next.compare_exchange_weak(value, value + 1));
        return std::string(kind) + '-' + std::to_string(value + 1);
    }
    J state() const {
        return O{{"state", phase.empty() ? (ready ? "idle" : "disconnected") : phase}, {"project_id", version.project_id}, {"revision", std::to_string(version.revision)},
                 {"active_turn_id", turn}, {"active_job_id", active_job},
                 {"pending_plan_id", plan && !plan->approved ? plan->id : ""},
                 {"pending_question_id", question}, {"can_cancel", !turn.empty() || !active_job.empty() || !question_call.empty()}};
    }
    // The scientific part has no size limit (edi ADR-0057): only the selected files and the workflow are bounded.
    J context(std::string_view prospective_skill = {}) const {
        const auto selected_id = prospective_skill.empty() ? std::string_view(selected_skill_id) : prospective_skill;
        if (live) refresh_fittability(*live);
        const BackgroundContext background(live);
        const auto metadata_bytes = project_metadata_size(live, background);
        // Prior-art owning arrays have their own admitted bounded roles; borrow
        // them when charging the complete context, then move only after it fits.
        auto parameter_context = live ? parameters(*live, background.omitted) : J(A{});
        auto diagnostic_context = diagnostics(live);
        J empty_selection;
        const J* selection_value = &selected_manifest;
        if (selected_manifest.is_null()) { empty_selection = O{{"collection_id", ""}, {"generation", "0"}, {"files", A{}}}; selection_value = &empty_selection; }
        const auto revision_text = std::to_string(version.revision);
        const auto project_bytes = live ? encoded_fields({{"id", encoded_text(version.project_id, true)}, {"revision", encoded_text(revision_text)},
            {"name", encoded_text(live->metadata.name)}, {"fitting_mode", encoded_text(live->fitting_mode)}}) : 4;
        // metadata_bytes already includes braces and all three metadata members.
        // Adding siblings replaces no child budget and counts each member once.
        auto complete = metadata_bytes;
        const auto member_size = [&](std::string_view key, std::uint64_t size) {
            const auto prefix = encoded_text(key) + 2; // comma + colon
            complete += prefix + size;
        };
        member_size("schema", encoded_text("edi.assistant.context/1")); member_size("project", project_bytes);
        member_size("parameters", payload_size(parameter_context));
        member_size("diagnostics", payload_size(diagnostic_context));
        (void)payload_size(*selection_value, Limits::context_bytes);
        auto workflow = skill_context(selected_id, manifest(), Limits::context_bytes);
        member_size("skills", payload_size(workflow));
        auto result = project_metadata(live, background);
        J project;
        if (live) project = O{{"id", version.project_id}, {"revision", revision_text}, {"name", live->metadata.name}, {"fitting_mode", live->fitting_mode}};
        set(result, "schema", "edi.assistant.context/1"); set(result, "project", std::move(project));
        set(result, "parameters", std::move(parameter_context)); set(result, "diagnostics", std::move(diagnostic_context));
        set(result, "selected_files", *selection_value); set(result, "skills", std::move(workflow));
        return result;
    }

    void check_files_request(const std::string& collection_id, std::uint64_t expected_generation,
                             const std::vector<SelectedFile>& added, const std::vector<std::string>& removed) const {
        selected_id(collection_id);
        if (!turn.empty() || !active_job.empty() || !question_call.empty() ||
            (plan && plan->approved) || !holds.empty() || !retentions.empty() || trial)
            refuse("busy", "Finish the current assistant operation before changing selected files");
        if (selected.collection_id.empty()) {
            if (expected_generation != 0) refuse("stale_revision", "Selected collection changed");
        } else if (collection_id != selected.collection_id || expected_generation != selected.generation)
            refuse("stale_revision", "Selected collection changed");
        if (added.size() > SelectedFileLimits::files || removed.size() > SelectedFileLimits::files)
            refuse("resource_exhausted", "Selected-file count exceeds limit");
    }
    /// The positions of the selected files that stay, once the whole change is allowed.
    std::vector<std::size_t> kept_files(const std::vector<SelectedFile>& added, const std::vector<std::string>& removed) const {
        std::set<std::string> old_ids, remove_ids, final_names, new_ids;
        for (const auto& file : selected.files) old_ids.insert(file.id);
        for (const auto& id : removed) {
            selected_id(id);
            if (!old_ids.count(id) || !remove_ids.insert(id).second)
                refuse("invalid_argument", "Unknown or duplicate removed selected-file ID");
        }
        std::vector<std::size_t> kept;
        kept.reserve(selected.files.size());
        std::size_t total = 0;
        const auto add_bytes = [&](const SelectedFile& file) {
            if (file.bytes.size() > SelectedFileLimits::file_bytes ||
                file.bytes.size() > SelectedFileLimits::collection_bytes - total)
                refuse("resource_exhausted", "Selected-file byte limit exceeded");
            total += file.bytes.size();
        };
        for (std::size_t i = 0; i < selected.files.size(); ++i) {
            const auto& file = selected.files[i];
            if (!remove_ids.count(file.id)) {
                kept.push_back(i); final_names.insert(file.relative_name); add_bytes(file);
            }
        }
        if (added.size() > SelectedFileLimits::files - kept.size())
            refuse("resource_exhausted", "Selected-file count exceeds limit");
        for (const auto& file : added) {
            selected_id(file.id); selected_name(file.relative_name);
            if (old_ids.count(file.id) || !new_ids.insert(file.id).second || !final_names.insert(file.relative_name).second)
                refuse("invalid_argument", "Conflicting selected-file identity or name");
            add_bytes(file);
        }
        return kept;
    }
    /// The files that stay and were already sent; the others wait for the next message together with the new ones.
    std::set<std::string> kept_consumption(const std::vector<std::size_t>& kept, std::size_t added) const {
        std::size_t pending = added;
        std::set<std::string> next_consumed;
        for (const auto index : kept) {
            const auto& id = selected.files[index].id;
            if (consumed_selected.count(id)) next_consumed.insert(id);
            else ++pending;
        }
        if (pending > SelectedFileLimits::message_files)
            refuse("invalid_argument", "A message can include at most six pending attachments");
        return next_consumed;
    }
    J changed_manifest(const std::string& collection_id, std::uint64_t generation,
                       const std::vector<std::size_t>& kept, const std::vector<SelectedFile>& added) const {
        A rows; rows.reserve(kept.size() + added.size());
        for (const auto index : kept) rows.push_back(selected_descriptor(selected.files[index]));
        for (const auto& file : added) rows.push_back(selected_descriptor(file));
        J next_manifest = O{{"collection_id", collection_id}, {"generation", std::to_string(generation)}, {"files", std::move(rows)}};
        // Only the files themselves decide whether they fit, whatever the open project holds.
        (void)payload_size(next_manifest, Limits::context_bytes);
        return next_manifest;
    }
    Reply update_files(std::string collection_id, std::uint64_t expected_generation,
                       std::vector<SelectedFile> added, const std::vector<std::string>& removed) {
        check_files_request(collection_id, expected_generation, added, removed);
        const auto kept = kept_files(added, removed);
        auto next_consumed = kept_consumption(kept, added.size());
        if (added.empty() && removed.empty()) return success(selection());
        if (selected.generation == UINT64_MAX) refuse("resource_exhausted", "Selected-file generation exhausted");
        const auto generation = selected.generation + 1;
        J next_manifest = changed_manifest(collection_id, generation, kept, added);
        auto reply = success(next_manifest);
        SelectedFiles next{std::move(collection_id), generation, {}};
        next.files.reserve(kept.size() + added.size());
        // All throwing validation, metadata, reply and storage allocation precedes this first live move.
        static_assert(std::is_nothrow_move_constructible_v<SelectedFile>);
        static_assert(std::is_nothrow_move_assignable_v<SelectedFiles>);
        static_assert(std::is_nothrow_move_assignable_v<J>);
        for (const auto index : kept) next.files.push_back(std::move(selected.files[index]));
        for (auto& file : added) next.files.push_back(std::move(file));
        selected = std::move(next); selected_manifest = std::move(next_manifest); consumed_selected = std::move(next_consumed);
        return reply;
    }

    void emit(const std::string& type, O fields = {}, const J* scope = nullptr) {
        if (!open || !hooks.event) return;
        fields.emplace_back("schema", "edi.assistant/1"); fields.emplace_back("type", type);
        fields.emplace_back("event_id", std::to_string(++event_serial));
        fields.emplace_back("connection_id", scope ? scope->at("connection_id") : J(connection));
        fields.emplace_back("turn_id", scope ? scope->at("turn_id") : J(turn));
        fields.emplace_back("request_id", scope ? scope->at("request_id") : J(request));
        fields.emplace_back("project_id", scope ? scope->at("project_id") : J(version.project_id));
        fields.emplace_back("revision", scope ? scope->at("revision") : J(std::to_string(version.revision)));
        const auto wire = json::write(fields);
        hooks.event(wire);
    }
    template <typename Fields>
    bool safe_emit(std::string_view type, Fields&& fields, const J* scope = nullptr) noexcept {
        if (output_failure != OutputFailure::none) return false;
        try { emit(std::string(type), fields(), scope); return true; }
        catch (const std::bad_alloc&) { publication_failed(OutputFailure::resource); }
        catch (const std::length_error&) { publication_failed(OutputFailure::resource); }
        catch (const Refusal& error) { publication_failed(error.code == "resource_exhausted" ? OutputFailure::resource : OutputFailure::interrupted); }
        catch (...) { publication_failed(OutputFailure::interrupted); }
        return false;
    }
    bool status(std::string_view next) noexcept {
        if (output_failure != OutputFailure::none) return false;
        try { phase.assign(next); emit("state_changed", {{"state", state()}}); return true; }
        catch (const std::bad_alloc&) { publication_failed(OutputFailure::resource); }
        catch (const std::length_error&) { publication_failed(OutputFailure::resource); }
        catch (const Refusal& error) { publication_failed(error.code == "resource_exhausted" ? OutputFailure::resource : OutputFailure::interrupted); }
        catch (...) { publication_failed(OutputFailure::interrupted); }
        return false;
    }
    std::uint64_t held_history() const { std::uint64_t n = 0; for (const auto& row : holds) n += row.second.history; return n; }
    std::uint64_t held_cache() const { std::uint64_t n = 0; for (const auto& row : holds) n += row.second.cache; return n; }
    void check_history(std::initializer_list<const J*> items, std::uint64_t future = 0, const std::string& settling = {}) const {
        (void)future;(void)settling;
        for(const auto* item:items)(void)payload_size(*item); // Actual data validation, no cumulative work reservation.
    }
    void history_item(J item) {
        check_history({&item});
        auto& rows = std::get<A>(history.data);
        history_used += payload_size(item) + (rows.empty() ? 0 : 1);
        rows.push_back(std::move(item));
    }
    J invocation(const J& event) const {
        J arguments = event.at("arguments");
        if (has(event, "plan_id")) set(arguments, "plan_id", event.at("plan_id"));
        return O{{"type", "tool_call"}, {"call_id", string(event, "call_id")}, {"name", string(event, "name")}, {"arguments", arguments}};
    }
    J result_row(const std::string& call, const Reply& result, bool pending = false, const J* scope = nullptr) const {
        // Build independently owned fields in stages. Move the parsed result into
        // the envelope instead of copying its whole recursive JSON tree through
        // an initializer_list while constructing the surrounding temporary.
        auto value = parse(result.value);
        O row;
        row.reserve(12);
        row.emplace_back("schema", "edi.assistant/1"); row.emplace_back("type", "tool_result"); row.emplace_back("call_id", call);
        row.emplace_back("ok", result.ok); row.emplace_back("code", result.code);
        row.emplace_back("result", std::move(value)); row.emplace_back("pending", pending);
        row.emplace_back("connection_id", scope ? scope->at("connection_id").string("connection_id") : connection);
        row.emplace_back("turn_id", scope ? scope->at("turn_id").string("turn_id") : turn);
        row.emplace_back("request_id", scope ? scope->at("request_id").string("request_id") : request);
        row.emplace_back("project_id", scope ? scope->at("project_id").string("project_id") : version.project_id);
        row.emplace_back("revision", scope ? scope->at("revision").string("revision") : std::to_string(version.revision));
        return row;
    }
    std::uint64_t cache_size(const J& event, const Reply& result) const {
        auto binding = canonical(event);
        auto reply = result_row(string(event, "call_id"), result, false, &event);
        O row; row.reserve(2);
        row.emplace_back("binding", std::move(binding)); row.emplace_back("reply", std::move(reply));
        return payload_size(std::move(row));
    }
    std::uint64_t terminal_cache_capacity(const J& event) const {
        O row; row.reserve(2);
        row.emplace_back("binding", canonical(event)); row.emplace_back("reply", O{});
        return payload_size(std::move(row)) - 2 + Limits::message_bytes;
    }
    void preflight(const Reply& result, bool pending = false) {
        if (admitting_call.empty()) return;
        const auto call_row = invocation(admitting_event);
        const auto reply_row = result_row(admitting_call, result, pending, &admitting_event);
        (void)payload_size(reply_row);
        const auto cache = cache_size(admitting_event, result) + (calls.empty() ? 0 : 1);

        std::uint64_t reserve = 0;
        if (pending) {
            reserve = Limits::message_bytes + 1;
        }
        check_history({&call_row, &reply_row}, reserve);
        Admission prepared;
        prepared.result = result;
        prepared.history = history;
        auto& next_rows = std::get<A>(prepared.history.data);
        next_rows.reserve(next_rows.size() + 2);
        next_rows.push_back(call_row); next_rows.push_back(reply_row);
        prepared.history_bytes = payload_size(prepared.history);
        prepared.cache_bytes = cache_used + cache;
        CallMap staged_call;
        staged_call.emplace(admitting_call, Cached{json::write(canonical(admitting_event)), result});
        prepared.call = staged_call.extract(admitting_call);
        if (pending) {
            const auto terminal_history = Limits::message_bytes + 1;
            const auto next_cache = terminal_cache_capacity(admitting_event);
            const auto previous_cache = cache_size(admitting_event, result);
            HoldMap staged_hold;
            staged_hold.emplace(admitting_call, Hold{terminal_history, next_cache > previous_cache ? next_cache - previous_cache : 0});
            prepared.hold = staged_hold.extract(admitting_call);
        }
        if (pending && string(admitting_event, "name") == "ask_question") {
            const auto interrupted = failure("interrupted", "The question was interrupted before an answer");
            prepared.interrupted_history = prepared.history;
            std::get<A>(prepared.interrupted_history.data).push_back(result_row(admitting_call, interrupted, false, &admitting_event));
            prepared.interrupted_history_bytes = payload_size(prepared.interrupted_history);
            prepared.interrupted_cache_bytes = cache_used + cache_size(admitting_event, interrupted) + (calls.empty() ? 0 : 1);

            CallMap staged_interrupted;
            staged_interrupted.emplace(admitting_call, Cached{json::write(canonical(admitting_event)), interrupted});
            prepared.interrupted_call = staged_interrupted.extract(admitting_call);
        }
        if (pending && hooks.reserve_terminal) {
            J activity;
            const auto generated = parse(result.value);
            if (string(admitting_event, "name") == "fit_trial") {
                activity = O{{"type", "fit"}, {"job_id", generated.at("job_id")}, {"trial_id", trial->id}};
            } else {
                J shown = admitting_event.at("arguments");
                for (const auto* key : {"connection_id", "turn_id", "request_id", "project_id", "revision", "call_id"})
                    set(shown, key, admitting_event.at(key));
                set(shown, "question_id", generated.at("question_id"));
                O row; row.reserve(2); row.emplace_back("type", "question"); row.emplace_back("question", std::move(shown));
                activity = std::move(row);
            }
            O prospective; prospective.reserve(4);
            prospective.emplace_back("schema", "edi.assistant.terminal-retention/1");
            prospective.emplace_back("call", admitting_event);
            prospective.emplace_back("pending_result", reply_row);
            prospective.emplace_back("activity", std::move(activity));
            const auto input = json::write(prospective);
            std::unique_ptr<TerminalRetention> lease;
            try { lease = hooks.reserve_terminal(input); }
            catch (...) { refuse("resource_exhausted", "The host could not reserve complete terminal capacity"); }
            if (!lease) refuse("resource_exhausted", "The host cannot retain the complete terminal");
            RetentionMap staged; staged.emplace(admitting_call, Retention{std::move(lease), false});
            prepared.retention = staged.extract(admitting_call);
        }
        admission.emplace(std::move(prepared));
    }
    void commit_admission(bool interrupted_question = false) noexcept {
        if (!admission) return;
        if (interrupted_question && !admission->interrupted_call.empty()) {
            history = std::move(admission->interrupted_history); history_used = admission->interrupted_history_bytes;
            cache_used = admission->interrupted_cache_bytes; calls.insert(std::move(admission->interrupted_call));
        } else {
            history = std::move(admission->history); history_used = admission->history_bytes;
            cache_used = admission->cache_bytes; calls.insert(std::move(admission->call));
            if (!admission->hold.empty()) holds.insert(std::move(admission->hold));
            if (!admission->retention.empty()) retentions.insert(std::move(admission->retention));
        }
        admission.reset();
    }
    void quarantine_retention(const std::string& call) noexcept {
        const auto found = retentions.find(call);
        if (found != retentions.end()) {
            if (!found->second.quarantined) {
                found->second.quarantined = true;
                found->second.lease->quarantine();
            }
        }
    }
    bool finish_call(const std::string& call, const Reply& result) {
        const auto old = calls.find(call);
        if (old == calls.end()) return false;
        const auto hold = holds.find(call);
        if (hold == holds.end()) return true; // A completed outcome cannot be replaced by interruption.
        const auto event = parse(old->second.binding, old->second.binding.size());
        auto row = result_row(call, result, false, &event);
        (void)payload_size(row);
        const auto previous = cache_size(event, old->second.reply), next = cache_size(event, result);
        const auto used = cache_used - previous;

        check_history({&row}, 0, call);
        Reply prepared = result;
        auto& rows = std::get<A>(history.data);
        const auto bytes = history_used + payload_size(row) + (rows.empty() ? 0 : 1);
        rows.reserve(rows.size() + 1);
        auto value = parse(result.value);
        O shown; shown.reserve(5);
        shown.emplace_back("call_id", call); shown.emplace_back("ok", result.ok);
        shown.emplace_back("code", result.code); shown.emplace_back("result", std::move(value));
        shown.emplace_back("pending", false);
        const auto terminal_wire = json::write(row);
        const auto retained = retentions.find(call);
        if (retained != retentions.end() && !retained->second.lease->settle(terminal_wire)) {
            quarantine_retention(call);
            // No core receipt or hold has changed. Explicit recovery retries the real outcome.
            refuse("resource_exhausted", "The host could not retain the complete terminal");
        }
        // All throwing preparation precedes consuming the hold or changing the
        // pending receipt. A failed Stop can retry this same correlated call.
        static_assert(std::is_nothrow_move_constructible_v<J>);
        old->second.reply = std::move(prepared); rows.push_back(std::move(row));
        history_used = bytes; cache_used = used + next; holds.erase(call);
        if (retained != retentions.end()) retentions.erase(retained);
        return safe_emit("tool_result", [&] { return std::move(shown); }, &event);
    }
    bool finish_question(const Reply& interrupted) {
        const auto& result = pending_answer.empty() ? interrupted : pending_answer.mapped().second;
        if (!finish_call(question_call, result)) return false;
        if (!pending_answer.empty()) answers.insert(std::move(pending_answer));
        question.clear(); question_record = J{}; question_call.clear();
        return true;
    }
    void settle_fit(const std::string& job_id, const FitReport& report) noexcept {
        const auto candidate = trial;
        if (!open || !candidate || candidate->job_id != job_id ||
            (active_job != job_id && !holds.count(candidate->call_id))) return;
        // FitJob owns this reference through the next admitted start/destruction;
        // local baseline/start refusals instead live in candidate->local_report.
        candidate->report = &report;
        try {
            candidate->fitted_stamps = work_stamps(*candidate->project);
            candidate->fitted_inputs = edi::detail::inputs_of(*candidate->project);
            const auto status_text = [](FitStatus value) {
                switch (value) {
                    case FitStatus::DONE: return "done";
                    case FitStatus::MAX_ITER: return "max_iter";
                    case FitStatus::NO_STEP: return "no_step";
                    case FitStatus::NOT_PHYSICAL: return "not_physical";
                    case FitStatus::CANCELLED: return "cancelled";
                    case FitStatus::SUPERSEDED: return "superseded";
                    case FitStatus::UNAVAILABLE: return "unavailable";
                    default: return "error";
                }
            };
            // One fit, whole: a scan's is the one it is judged by.
            const FitResultBase* const fit = report.result ? &report.result->whole() : nullptr;
            O values, uncertainties;
            if (fit) {
                for (const auto& item : fit->values) values.emplace_back(item.first, item.second);
                for (const auto& item : fit->uncertainty) uncertainties.emplace_back(item.first, item.second);
            }
            const auto& record = candidate->project->fit_result;
            const bool adopted = report.result.has_value() && report.adopted();
            // A number the fit does not have is null, never a zero.
            const auto known = [](double value) { return std::isfinite(value) ? J(value) : J(nullptr); };
            const auto counted = [](std::size_t count) { return count > 0 ? J(static_cast<double>(count)) : J(nullptr); };
            O fields; fields.reserve(21);
            fields.emplace_back("job_id", job_id); fields.emplace_back("trial_id", candidate->id);
            fields.emplace_back("status", status_text(report.status)); fields.emplace_back("message", report.refusal);
            fields.emplace_back("candidate_adopted", adopted); fields.emplace_back("live_adopted", false);
            fields.emplace_back("converged", fit && fit->converged);
            // The dataset or experiment that decided the ending, and the one whose values are listed.
            fields.emplace_back("where", fit && !fit->where.empty() ? J(fit->where) : J(nullptr));
            fields.emplace_back("values_of", fit && !fit->values_of.empty() ? J(fit->values_of) : J(nullptr));
            fields.emplace_back("objective_name", "chi_square");
            fields.emplace_back("objective", adopted && record.objective_value ? known(*record.objective_value) : J(nullptr));
            fields.emplace_back("baseline_objective", std::isfinite(candidate->baseline) ? J(candidate->baseline) : J(nullptr));
            fields.emplace_back("reduced_chi_square", fit ? known(fit->reduced_chi_square) : J(nullptr));
            fields.emplace_back("rwp", fit ? known(fit->rwp) : J(nullptr));
            fields.emplace_back("iterations", fit ? fit->iterations : 0);
            fields.emplace_back("n_points_fitted", fit ? counted(fit->n_points_fitted) : J(nullptr));
            fields.emplace_back("n_free_parameters", fit ? counted(free_count(*fit)) : J(nullptr));
            fields.emplace_back("values", std::move(values)); fields.emplace_back("uncertainties", std::move(uncertainties));
            fields.emplace_back("diagnostics", diagnostics(candidate->project.get()));
            J outcome = std::move(fields);
            const bool complete = report.status != FitStatus::ERROR && report.status != FitStatus::SUPERSEDED &&
                report.status != FitStatus::CANCELLED && report.status != FitStatus::UNAVAILABLE;
            Reply terminal{complete, complete ? "" : "edi.assistant.interrupted", json::write(outcome)};
            if (!finish_call(candidate->call_id, terminal)) return;
            active_job.clear();
            if (!safe_emit("job_finished", [&] {
                O shown; shown.reserve(5);
                shown.emplace_back("job_id", job_id); shown.emplace_back("result", std::move(outcome));
                shown.emplace_back("status", status_text(report.status));
                shown.emplace_back("candidate_adopted", adopted); shown.emplace_back("live_adopted", false);
                return shown;
            }, &candidate->scope)) return;
            if (candidate->quarantined) { phase = "interrupted"; return; }
            if (turn.empty()) { trial.reset(); status(ready ? "idle" : "disconnected"); }
            else if (status("streaming")) continue_turn();
        } catch (const std::bad_alloc&) { candidate->quarantined = true; publication_failed(OutputFailure::resource); }
        catch (const std::length_error&) { candidate->quarantined = true; publication_failed(OutputFailure::resource); }
        catch (const Refusal& error) {
            candidate->quarantined = true;
            publication_failed(error.code == "resource_exhausted" ? OutputFailure::resource : OutputFailure::interrupted);
        } catch (...) { candidate->quarantined = true; publication_failed(OutputFailure::interrupted); }
    }
    void local_fit_failure(const std::string& job_id, FitStatus status, const char* message) noexcept {
        const auto candidate = trial;
        if (!open || !candidate || candidate->job_id != job_id || candidate->report) return;
        static_assert(std::is_nothrow_default_constructible_v<FitReport>);
        candidate->local_report.emplace();
        candidate->local_report->status = status;
        try { candidate->local_report->refusal = message; } catch (...) {}
        settle_fit(job_id, *candidate->local_report);
    }
    // Explicit scope retirement differs from ordinary Stop: the old owner is
    // leaving, so its capacity/report cannot depend on a renderer accepting it.
    // Fence first; queued deliveries carry candidate/request identities and become inert.
    void retire_scope() noexcept {
        turn.clear(); request.clear(); response_done = true; had_tools = false;
        plan.reset(); question.clear(); question_call.clear(); question_record = J{};
        if (trial) {
            try { if (trial->baseline_ticket) worker.cancel(trial->baseline_ticket); } catch (...) {}
            try { if (trial->job) trial->job->cancel(); } catch (...) {}
        }
        retentions.clear(); holds.clear(); admission.reset(); pending_answer = {};
        trial.reset(); active_job.clear(); active_call.clear(); request_trial.clear();
        history = A{}; history_used = 2; calls.clear(); cache_used = 2;
        answers.clear(); conversation.clear(); admitting_call.clear(); admitting_event = J{};
        output_failure = OutputFailure::none;
        phase.clear(); // state() reports nonexecuting idle/disconnected without allocating here.
    }
    void reset_conversation() {
        // This is an observed, validated native retirement, not a rejected new
        // owner proposal: revoke before preparing any replacement identity.
        retire_scope(); ready = false; connection.clear(); capabilities = A{};
        conversation = id("conversation");
    }
    // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
    void interrupt_output() noexcept {
        plan.reset(); response_done = true; turn.clear(); request.clear();
        // Revoke human-answer authority immediately, but retain the correlated
        // call/record until its terminal really commits (or explicit teardown).
        question.clear();
        for (auto& [call, retained] : retentions) {
            if (!retained.quarantined) { retained.quarantined = true; retained.lease->quarantine(); }
            (void)call;
        }
        if (trial) {
            trial->quarantined = true;
            try { if (trial->baseline_ticket) worker.cancel(trial->baseline_ticket); } catch (...) {}
            try { if (trial->job) trial->job->cancel(); } catch (...) {}
        }
        if (!question_call.empty()) {
            try {
                const auto retained = retentions.find(question_call);
                if (retained == retentions.end() || !retained->second.quarantined)
                    finish_question(failure("interrupted", "The question was interrupted"));
            } catch (...) { /* Keep the call and hold available for a later Stop/recovery. */ }
        }
        phase = "interrupted";
        try { emit("state_changed", {{"state", state()}}); } catch (...) {}
    }
    bool stop() noexcept {
        output_failure = OutputFailure::none;
        try {
            // Revocation precedes every allocating terminal operation. A Stop
            // failure never restores permission to answer, execute or continue.
            turn.clear(); request.clear(); plan.reset();
            if (!question_call.empty()) {
                const bool answered = !pending_answer.empty();
                const auto question_id = answered ? pending_answer.key() : std::move(question);
                const auto answer = answered ? pending_answer.mapped().first : std::string();
                question.clear();
                if (!finish_question(failure("interrupted", "The question was interrupted before an answer"))) return false;
                if (answered) {
                    if (!safe_emit("question_answered", [&] { return O{{"question_id", question_id}, {"answer", answer}}; })) return false;
                } else if (!safe_emit("question_invalidated", [&] { return O{{"question_id", question_id}}; })) return false;
            }
            if (trial && trial->report && holds.count(trial->call_id)) {
                settle_fit(trial->job_id, *trial->report);
                if (trial && holds.count(trial->call_id)) return false;
            }
            if (trial && trial->baseline_ticket) worker.cancel(trial->baseline_ticket);
            if (trial && (trial->baseline_ticket || (trial->job && trial->job->running()))) {
                if (trial->job) trial->job->cancel();
                return status("cancelling");
            }
            if (!trial || !trial->quarantined || (trial->report && !holds.count(trial->call_id))) trial.reset();
            active_job.clear(); return status(ready ? "idle" : "disconnected");
        } catch (const std::bad_alloc&) { publication_failed(OutputFailure::resource); }
        catch (const std::length_error&) { publication_failed(OutputFailure::resource); }
        catch (const Refusal& error) { publication_failed(error.code == "resource_exhausted" ? OutputFailure::resource : OutputFailure::interrupted); }
        catch (...) { publication_failed(OutputFailure::interrupted); }
        return false;
    }
    void require_stopped() {
        if (!stop()) refuse(output_failure == OutputFailure::resource ? "resource_exhausted" : "interrupted",
                             "Assistant cancellation could not be retained");
    }
    void stamps() { if (plan && live) { plan->stamps = work_stamps(*live); plan->inputs = edi::detail::inputs_of(*live); } }
    void current() {
        if (plan && (!unchanged_since(*live, plan->stamps) || edi::detail::inputs_of(*live) != plan->inputs)) {
            require_stopped(); refuse("stale_revision", "The project changed outside the approved action");
        }
    }
    void approved(const J& event) {
        if (!plan || !plan->approved || !has(event, "plan_id") || string(event, "plan_id") != plan->id)
            refuse("approval_required", "Approve this plan in the assistant before execution");
        current();
        if (!plan) refuse("approval_required", "Approve this plan in the assistant before execution");
        if (const auto now = hooks.monotonic_ms(); now < plan->started || now - plan->started >= plan->max_ms) {
            require_stopped(); refuse("out_of_scope", "The approved elapsed-time budget is exhausted");
        }
    }
    J request_payload(const std::string& next_turn, const std::string& next_request,
                      const std::string& next_conversation, const std::string& next_text,
                      const std::string& next_model, const std::string& next_effort, const J& next_history) const {
        const auto project_context = context(); (void)payload_size(project_context);
        O out{{"schema", "edi.assistant/1"}, {"type", "request"}, {"connection_id", connection},
              {"turn_id", next_turn}, {"request_id", next_request}, {"conversation_id", next_conversation},
              {"model", next_model}, {"text", next_text}, {"attachments", A{}},
              {"context", project_context}, {"history", next_history}, {"tools", manifest()}};
        if (!next_effort.empty()) out.emplace_back("effort", next_effort);
        (void)payload_size(out); return out;
    }
    bool dispatch_request(const JsonText& outgoing) noexcept {
        try {
            if (hooks.provider_request) hooks.provider_request(outgoing);
            return true;
        } catch (const std::bad_alloc&) { publication_failed(OutputFailure::resource); }
        catch (const std::length_error&) { publication_failed(OutputFailure::resource); }
        catch (...) { publication_failed(OutputFailure::interrupted); }
        return false;
    }
    bool send_request() noexcept {
        // Every continuation caller uses this boundary: an undelivered request
        // cannot leave approval/answer/fit outcomes committed but chat still busy.
        try {
            const auto next_request = id("request");
            const auto outgoing = json::write(request_payload(turn, next_request, conversation, text, model, effort, history));
            auto captured = version;
            request_version = std::move(captured);
            request_trial = trial ? trial->id : "";
            request = next_request; response_done = false; had_tools = false;
            if (!status("streaming")) return false;
            return dispatch_request(outgoing);
        } catch (const std::bad_alloc&) { publication_failed(OutputFailure::resource); }
        catch (const std::length_error&) { publication_failed(OutputFailure::resource); }
        catch (const Refusal& error) {
            publication_failed(error.code == "resource_exhausted" ? OutputFailure::resource : OutputFailure::interrupted);
        } catch (...) { publication_failed(OutputFailure::interrupted); }
        return false;
    }
    bool continue_turn() {
        if (output_failure != OutputFailure::none) return false;
        if (!response_done || !active_job.empty() || !question.empty() || (plan && !plan->approved)) return true;
        if (had_tools && !turn.empty()) return send_request();
        turn.clear(); request.clear(); return status(ready ? "idle" : "disconnected");
    }
    std::map<std::string, std::pair<Parameter*, std::string>> paths(Project& project) {
        std::map<const Parameter*, std::string> names;
        for (const auto& slot : named_slots(project)) names[slot.parameter] = slot.unique_name;
        std::map<std::string, std::pair<Parameter*, std::string>> rows;
        // Only what the user's views show can be named by the assistant (edi::ActiveView).
        const ActiveView shown(project);
        for (const auto& row : parameter_entries(project)) {
            if (!shown.shown(row.parameter)) continue;
            const auto named = names.find(row.parameter);
            if (named != names.end()) rows[row.path] = {row.parameter, named->second};
        }
        return rows;
    }
    void apply(const Edit& edit, bool structural = false) {
        if (!hooks.apply) refuse("apply_refused", "No project edit host is attached");
        if (version.revision == UINT64_MAX) refuse("resource_exhausted", "Project revision identity limit exceeded");
        const auto message = hooks.apply(edit, structural);
        if (!message.empty()) refuse("apply_refused", message);
        ++version.revision;
        try { stamps(); }
        catch (const std::bad_alloc&) { publication_failed(OutputFailure::resource); }
        catch (const std::length_error&) { publication_failed(OutputFailure::resource); }
        catch (...) { publication_failed(OutputFailure::interrupted); }
    }
    Reply tool_begin_trial(const J& args, Plan& active_plan) {
        shape(args, {"group_id"}); const auto group = string(args, "group_id");
        if (trial || !active_job.empty()) refuse("busy", "A trial already exists");
        if (!active_plan.groups.count(group)) refuse("out_of_scope", "Unknown parameter group");
        if (active_plan.trials >= active_plan.max_trials) refuse("out_of_scope", "Trial budget exhausted");
        auto next = std::make_shared<Trial>();
        next->id = id("trial"); next->group = group; next->project = std::make_shared<Project>(*live);
        refresh_relations(*next->project);
        refresh_fittability(*next->project);
        const auto candidate_paths = paths(*next->project);
        const auto group_paths = active_plan.groups.at(group);
        std::map<std::string, ParameterEntry> metadata;
        for (const auto& row : parameter_entries(*next->project)) metadata.emplace(row.path, row);
        for (auto* parameter : next->project->parameters()) parameter->free = false;
        for (const auto& path : group_paths) {
            const auto& row = metadata.at(path);
            if (row.parameter->dependence != Dependence::Independent)
                refuse("out_of_scope", "The selected group contains a dependent parameter");
            // Editable approved setup values need not be optimizer variables.
            if (row.refinable && row.parameter->fit_blocker == FitBlocker::None)
                candidate_paths.at(path).first->free = true;
        }
        next->accepted = std::make_shared<Project>(*live);
        next->accepted_stamps = work_stamps(*live); next->accepted_inputs = edi::detail::inputs_of(*live);
        preflight(success(O{{"trial_id", next->id}}));
        auto next_trial = next->id;
        trial = std::move(next); request_trial = std::move(next_trial); ++active_plan.trials;
        return admitted();
    }
    Reply tool_set_parameters(const std::string& name, const J& args, Plan& active_plan) {
        if (!active_job.empty()) refuse("busy", "A fit is running");
        if (trial && trial->report) refuse("invalid_argument", "Discard the fitted trial before changing its setup");
        Project& target = trial ? *trial->project : *live;
        const auto& allowed = trial ? active_plan.groups.at(trial->group) : active_plan.allowed;
        const bool values = name == "set_parameters";
        shape(args, {values ? "values" : "flags"});
        std::vector<std::pair<std::string, double>> edits;
        std::vector<std::pair<std::string, bool>> flags;
        for (const J& row : args.at(values ? "values" : "flags").array("parameter batch")) {
            shape(row, {"path", values ? "value" : "free"});
            if (values) edits.emplace_back(string(row, "path"), number(row, "value"));
            else flags.emplace_back(string(row, "path"), row.at("free").boolean("free"));
        }
        const Edit change = values ? prepare_parameter_edit(target, edits, &allowed) : prepare_parameter_edit(target, flags, &allowed);
        O predicted{{"revision", std::to_string(version.revision + (trial ? 0 : 1))}};
        if (trial) { predicted.emplace_back("trial_id", trial->id); predicted.emplace_back("candidate_revision", std::to_string(trial->revision + 1)); }
        preflight(success(predicted));
        if (trial) { change(); ++trial->revision; }
        else apply(change);
        return admitted();
    }
    Reply tool_evaluate_trial(const Plan& active_plan) {
        if (!trial->report) refuse("busy", "Fit the trial before evaluating it");
        const auto candidate = trial;
        const auto& report = *candidate->report;
        bool accepted = report.status == FitStatus::DONE && report.result && report.result->converged;
        if (!unchanged_since(*live, candidate->accepted_stamps) || edi::detail::inputs_of(*live) != candidate->accepted_inputs ||
            !unchanged_since(*candidate->project, candidate->fitted_stamps) || edi::detail::inputs_of(*candidate->project) != candidate->fitted_inputs)
            refuse("stale_revision", "The fit evidence no longer describes the accepted and candidate states");
        const auto& record = candidate->project->fit_result;
        const double objective = record.objective_value.value_or(std::numeric_limits<double>::quiet_NaN());
        accepted = accepted && record.held() && record.objective_name == "chi_square" && std::isfinite(objective);
        if (std::isfinite(candidate->baseline))
            accepted = accepted && objective < candidate->baseline - std::max(active_plan.absolute, std::abs(candidate->baseline) * active_plan.relative);
        else accepted = false;
        for (const auto& row : parameter_entries(*candidate->project)) {
            const Parameter& p = *row.parameter;
            accepted = accepted && std::isfinite(p.value.get()) && (!p.spec || (p.value.get() >= p.spec->range.min && p.value.get() <= p.spec->range.max));
        }
        const std::string reason = accepted ? "Converged comparable improvement" :
            (std::isfinite(candidate->baseline) ? "The trial did not meet the approved acceptance criteria" : "The accepted project needs a baseline objective before automatic adoption");
        O result{{"accepted", accepted}, {"reason", reason}, {"trial_id", candidate->id},
                 {"revision", std::to_string(version.revision + (accepted ? 1 : 0))}, {"diagnostics", diagnostics(candidate->project.get())}};
        preflight(success(result));
        if (accepted) apply(Edit::assistant_result(*live, candidate->project));
        if (!safe_emit("trial_finished", [&] { return O{{"result", result}}; })) return admitted();
        trial.reset();
        return admitted();
    }
    Reply tool_read(const std::string& name, const J& args) {
        shape(args, {});
        if (name == "inspect_project") return success(context());
        if (name == "diagnostics") return success(O{{"diagnostics", diagnostics(live)}});
        refresh_fittability(*live);
        return success(O{{"parameters", parameters(*live)}});
    }
    Reply tool_propose_plan(const J& args) {
        shape(args, {"summary", "groups", "budget", "objective"});
        string(args, "summary");
        Plan next;
        next.id = id("plan"); next.description = args;
        const auto rows = paths(*live);
        for (const J& group : args.at("groups").array("groups")) {
            shape(group, {"id", "paths"});
            const auto group_id = string(group, "id");
            if (next.groups.count(group_id)) refuse("invalid_argument", "Duplicate group ID");
            std::set<std::string> group_paths;
            for (const J& path : group.at("paths").array("paths")) {
                const auto& key = path.string("path");
                if (!rows.count(key) || !group_paths.insert(key).second) refuse("invalid_argument", "Unknown or duplicate parameter path: " + key);
                next.allowed.insert(key);
            }
            if (group_paths.empty()) refuse("invalid_argument", "A parameter group is empty");
            next.groups.emplace(group_id, std::move(group_paths));
        }
        if (next.groups.empty()) refuse("invalid_argument", "A plan requires a parameter group");
        const J& budget = args.at("budget"); shape(budget, {"max_trials", "max_iterations", "max_elapsed_ms"});
        next.max_trials = positive(budget, "max_trials"); next.max_iterations = positive(budget, "max_iterations");
        if (next.max_iterations > static_cast<std::uint64_t>(std::numeric_limits<int>::max())) refuse("invalid_argument", "Iteration budget is too large");
        next.max_ms = positive(budget, "max_elapsed_ms");
        const J& objective = args.at("objective"); shape(objective, {"absolute_tolerance", "relative_tolerance"});
        next.absolute = number(objective, "absolute_tolerance"); next.relative = number(objective, "relative_tolerance");
        if (next.absolute < 0 || next.relative < 0) refuse("invalid_argument", "Negative objective tolerance");
        if (trial || !active_job.empty()) refuse("busy", "Finish the current trial first");
        next.stamps = work_stamps(*live); next.inputs = edi::detail::inputs_of(*live);
        J shown = args; set(shown, "plan_id", next.id);
        preflight(success(O{{"plan_id", next.id}}));
        plan = std::move(next);
        if (!safe_emit("plan_proposed", [&] { return O{{"plan", shown}, {"plan_id", plan ? plan->id : ""}}; })) return admitted();
        status("awaiting_approval");
        return admitted();
    }
    Reply tool_ask_question(const J& event, const J& args) {
        shape(args, {"text", "options", "recommended", "allow_free_text"});
        if (!question.empty() || !active_job.empty() || (plan && !plan->approved)) refuse("busy", "Another human decision or fit is pending");
        const auto checked_text = [](const J& object, const char* key, std::uint64_t limit) {
            const auto value = string(object, key);
            if (value.find_first_not_of(" \t\r\n") == std::string::npos) refuse("invalid_argument", "Question text must not be blank");
            if (value.size() > limit) refuse("resource_exhausted", "Question text exceeds its limit");
        };
        checked_text(args, "text", Limits::question_text_bytes);
        const auto& options = args.at("options").array("options");
        if (options.size() > Limits::question_options) refuse("resource_exhausted", "Too many question options");
        if (options.size() == 1) refuse("invalid_argument", "Supply zero or at least two options");
        std::set<std::string> ids;
        for (const auto& option : options) {
            shape(option, {"id", "label", "description"});
            const auto option_id = string(option, "id");
            if (option_id.empty() || option_id.size() > 32 || option_id.front() < 'a' || option_id.front() > 'z' ||
                !std::all_of(option_id.begin(), option_id.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; }) || !ids.insert(option_id).second)
                refuse("invalid_argument", "Invalid or duplicate question option ID");
            checked_text(option, "label", Limits::question_option_label_bytes);
            checked_text(option, "description", Limits::question_option_description_bytes);
        }
        const bool free_text = args.at("allow_free_text").boolean("allow_free_text");
        if (options.empty()) {
            if (!free_text || !args.at("recommended").is_null()) refuse("invalid_argument", "A text question requires free text and no recommendation");
        } else if (args.at("recommended").is_null() || !ids.count(args.at("recommended").string("recommended")))
            refuse("invalid_argument", "Recommendation must name an offered option");
        const auto next = id("question");
        J shown = args;
        for (const auto* key : {"connection_id", "turn_id", "request_id", "project_id", "revision", "call_id"}) set(shown, key, event.at(key));
        set(shown, "question_id", next);
        auto question_id = next; auto call = admitting_call; J stored = shown;
        preflight(success(O{{"question_id", next}, {"pending", true}}), true);
        question = std::move(question_id); question_record = std::move(stored); question_call = std::move(call);
        if (!safe_emit("question", [&] { return O{{"question", shown}}; })) return admitted();
        status("awaiting_answer");
        return admitted();
    }
    Reply tool_fit_trial(const J& event, Plan& active_plan) {
        if (trial->report) refuse("invalid_argument", "This trial has already been fitted");
        const auto mode = fit_kind(*trial->project);
        if (is_scan_fitting_mode(mode))
            refuse("out_of_scope", "Assistant scan trials require the pending checked result-artifact unit");
        const auto max_iterations = static_cast<int>(active_plan.max_iterations);
        const auto job_id = id("job"); preflight(success(O{{"job_id", job_id}}), true);
        auto next_call = admitting_call; auto next_scope = event;
        auto next_job = job_id; auto next_candidate_job = job_id; auto next_active_call = admitting_call;
        const auto self = shared_from_this();
        FitJob::Hooks callbacks;
        // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
        callbacks.iterated = [self, job_id](const IterationRecord& iteration) {
            if (self->open && self->active_job == job_id)
                self->safe_emit("job_progress", [&] { return O{{"job_id", job_id}, {"objective", iteration.objective_value ? J(*iteration.objective_value) : J(nullptr)}, {"reduced_chi_square", iteration.reduced_chi_square}}; }, self->trial ? &self->trial->scope : nullptr);
        };
        // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
        callbacks.finished = [self, job_id](const FitReport& report) noexcept { self->settle_fit(job_id, report); };
        const auto now = hooks.monotonic_ms();
        const auto elapsed = now >= active_plan.started ? now - active_plan.started : active_plan.max_ms;
        const auto remaining = active_plan.max_ms - std::min(active_plan.max_ms, elapsed);
        const auto wall_start = std::chrono::steady_clock::now();
#if EDI_WORKER_OWNER_THREAD
        // The owner-thread build also stops at the policy clock's limit.
        const auto policy_start = hooks.monotonic_ms();
        const auto clock = hooks.monotonic_ms;
#endif
        const auto expired = [=]() noexcept {
            try {
#if EDI_WORKER_OWNER_THREAD
            const auto value = clock();
            if (value < policy_start || value - policy_start >= remaining) return true;
#endif
            return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - wall_start).count() >= static_cast<std::int64_t>(std::min<std::uint64_t>(remaining, INT64_MAX));
            } catch (...) { return true; }
        };
        auto prepared_job = std::make_unique<FitJob>(*trial->project, worker, std::move(callbacks), FitJob::Seams{}, expired);
        auto baseline = std::make_shared<Project>(*trial->accepted);
        const auto candidate_slots = named_slots(*trial->project);
        const auto baseline_slots = named_slots(*baseline);
        if (candidate_slots.size() != baseline_slots.size()) refuse("stale_revision", "Baseline parameter identities changed");
        for (std::size_t i = 0; i < candidate_slots.size(); ++i) {
            if (candidate_slots[i].unique_name != baseline_slots[i].unique_name) refuse("stale_revision", "Baseline parameter identities changed");
            baseline_slots[i].parameter->free = candidate_slots[i].parameter->free.get();
        }
        const auto candidate_id = trial->id;
        struct BaselineEvidence { std::optional<double> objective; bool error = false, cancelled = false; };
        auto evidence = std::make_shared<BaselineEvidence>();
        // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
        work::Delivery completion = [self, candidate_id, job_id, evidence]() noexcept {
            if (!self->open || !self->trial || self->trial->id != candidate_id || self->trial->job_id != job_id) return;
            auto& candidate = *self->trial; candidate.baseline_ticket = 0;
            if (!evidence->objective || !std::isfinite(*evidence->objective) || evidence->error || self->turn.empty() || evidence->cancelled) {
                self->local_fit_failure(job_id, self->turn.empty() || evidence->cancelled ? FitStatus::CANCELLED : FitStatus::ERROR,
                    evidence->error ? "The accepted baseline could not be evaluated" : "The baseline was interrupted or unavailable");
                return;
            }
            candidate.baseline = *evidence->objective;
            try {
                if (!candidate.job->start()) {
                    if (candidate.job->running()) {
                        candidate.quarantined = true; self->publication_failed(OutputFailure::interrupted);
                    } else self->local_fit_failure(job_id, FitStatus::ERROR, "The candidate fit could not start");
                }
            } catch (...) {
                if (candidate.job->running()) {
                    candidate.quarantined = true; self->publication_failed(OutputFailure::interrupted);
                } else self->local_fit_failure(job_id, FitStatus::ERROR, "The candidate fit could not be prepared");
            }
        };
        const auto baseline_ticket = worker.submit("assistant-baseline",
            // NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
            [baseline, evidence, expired, mode, completion = std::move(completion)](const work::CancelToken& token, const work::Emit&) mutable -> work::Delivery {
                try {
                    evidence->cancelled = token.cancelled() || expired();
                    if (!evidence->cancelled) {
                        const auto started = [&evidence](const FitPreamble& facts) { evidence->objective = facts.pre_fit.objective_value; };
                        if (mode == "joint") baseline->fit_joint(IterationCallback{}, started, [] { return true; });
                        else baseline->fit(IterationCallback{}, started, [] { return true; });
                    }
                } catch (...) { evidence->error = true; }
                return std::move(completion);
            });
        trial->call_id = std::move(next_call); trial->scope = std::move(next_scope); trial->job_id = std::move(next_candidate_job);
        trial->job = std::move(prepared_job); trial->baseline_ticket = baseline_ticket;
        if (trial->project->minimizer_max_iterations == 0 || trial->project->minimizer_max_iterations > max_iterations)
            trial->project->minimizer_max_iterations = max_iterations;
        active_job = std::move(next_job); active_call = std::move(next_active_call);
        if (!safe_emit("job_started", [&] { return O{{"job_id", job_id}, {"trial_id", trial->id}}; })) return admitted();
        status("executing");
        return admitted();
        // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks) — std::function's own storage, freed by its destructor
    }
    Reply tool(const J& event) {
        const auto name = string(event, "name");
        const J& args = event.at("arguments"); args.object("arguments");
        if (name == "inspect_project" || name == "list_parameters" || name == "diagnostics")
            return tool_read(name, args);
        if (name == "propose_plan") return tool_propose_plan(args);
        if (name == "ask_question") return tool_ask_question(event, args);
        static const std::set<std::string> mutations{"set_parameters", "set_free", "begin_trial", "fit_trial", "evaluate_trial", "discard_trial"};
        if (!mutations.count(name)) refuse("unknown_tool", "Unknown tool: " + name);
        approved(event);
        if (!plan) refuse("approval_required", "Approve this plan in the assistant before execution");
        Plan& active_plan = *plan;
        if (request_trial != (trial ? trial->id : "")) refuse("stale_revision", "This request belongs to another candidate generation");
        if (name == "set_parameters" || name == "set_free") return tool_set_parameters(name, args, active_plan);
        if (name == "begin_trial") return tool_begin_trial(args, active_plan);
        shape(args, {"trial_id"});
        if (!trial || string(args, "trial_id") != trial->id) refuse("unknown_trial", "Unknown trial");
        if (!active_job.empty()) refuse("busy", "Wait for the fit to settle");
        if (name == "discard_trial") { preflight(success(O{{"discarded", true}})); trial.reset(); return admitted(); }
        if (name == "fit_trial") return tool_fit_trial(event, active_plan);
        return tool_evaluate_trial(active_plan);
        // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks) — std::function's own storage, freed by its destructor
    }
    Reply user_select_skill(const J& command) {
        shape(command, {"schema", "type", "id"});
        if (!turn.empty() || !active_job.empty() || !question_call.empty() || (plan && plan->approved) ||
            !holds.empty() || !retentions.empty() || trial)
            refuse("busy", "Finish the current assistant operation before changing workflow");
        const auto& proposed = command.at("id").string("id");
        if (proposed.empty()) refuse("invalid_argument", "Workflow identity is empty");
        (void)encoded_text(proposed, true);
        auto next = proposed;
        const auto prospective = context(next);
        auto result = success(O{{"selected_id", next}});
        selected_skill_id = std::move(next);
        return result;
    }
    Reply user_approve_plan(const J& command) {
        shape(command, {"schema", "type", "plan_id", "project_id", "revision"});
        if (string(command, "project_id") != version.project_id) refuse("stale_project", "Project changed");
        if (detail::revision(command) != version.revision) refuse("stale_revision", "Project revision changed");
        if (!plan || string(command, "plan_id") != plan->id) refuse("approval_required", "Plan is no longer pending");
        if (plan->approved) {
            const std::string plan_id = plan->id;
            approved(command);
            return success(O{{"plan_id", plan_id}});
        }
        current(); const auto started = hooks.monotonic_ms();
        if (!plan) refuse("approval_required", "Plan is no longer pending");
        user_scope_committed = true;
        plan->approved = true; plan->started = started;
        if (!safe_emit("plan_approved", [&] { return O{{"plan_id", plan ? plan->id : ""}}; }) ||
            !status("streaming") || !continue_turn()) return output_refusal();
        return success();
    }
    bool check_answer(const std::string& answer) const {
        bool listed = false;
        for (const auto& option : question_record.at("options").array("options")) if (string(option, "id") == answer) listed = true;
        if (!listed && (!question_record.at("allow_free_text").boolean("allow_free_text") || answer.find_first_not_of(" \t\r\n") == std::string::npos))
            refuse("invalid_argument", "Choose an offered option or provide permitted free text");
        if (string(question_record, "connection_id") != connection || string(question_record, "project_id", true) != version.project_id || detail::revision(question_record) != version.revision)
            refuse("invalid_argument", "Question scope changed");
        return listed;
    }
    Reply user_answer(const J& command) {
        shape(command, {"schema", "type", "question_id", "answer"});
        const auto question_id = string(command, "question_id"); const auto answer = string(command, "answer");
        if (const auto old = answers.find(question_id); old != answers.end()) {
            if (old->second.first != answer) refuse("invalid_argument", "This question was already answered differently");
            return old->second.second;
        }
        if (!pending_answer.empty()) {
            if (pending_answer.key() != question_id || pending_answer.mapped().first != answer)
                refuse("invalid_argument", "This question already has a pending different answer");
            Reply result = pending_answer.mapped().second;
            user_scope_committed = true;
            if (!finish_question(result)) return output_refusal();
            if (!continue_turn()) return output_refusal();
            return result;
        }
        if (question.empty() || question_id != question) refuse("invalid_argument", "No matching live question");
        if (answer.size() > Limits::question_answer_bytes) refuse("resource_exhausted", "Question answer exceeds limit");
        const bool listed = check_answer(answer);
        auto result = success(O{{"question_id", question}, {"answer", answer}, {"selected_option_id", listed ? J(answer) : J(nullptr)}});

        AnswerMap staged; staged.emplace(question, std::make_pair(answer, result));
        user_scope_committed = true;
        pending_answer = staged.extract(question);
        if (!finish_question(result)) return output_refusal();
        if (!safe_emit("question_answered", [&] { return O{{"question_id", question_id}, {"answer", answer}}; })) return output_refusal();
        if (!continue_turn()) return output_refusal();
        return result;
    }
    void check_model(const std::string& model_id, const std::string& selected_effort) const {
        bool supported = false;
        const auto mapped_model = openai_efforts(model_id);
        if (mapped_model.array("efforts").empty()) refuse("invalid_argument", "Model has no reviewed capability mapping");
        for (const J& item : capabilities.array("capabilities")) if (string(item, "id") == model_id) {
            supported = selected_effort.empty();
            for (const J& option : item.at("efforts").array("efforts")) if (option.string("effort") == selected_effort) supported = true;
        }
        if (!supported) refuse("invalid_argument", "Model or effort is not available");
    }
    Reply user_message(const J& command) {
        shape(command, {"schema", "type", "text", "connection_id", "model"}, {"effort", "attachments"});
        if (!ready || string(command, "connection_id") != connection) refuse("connection_required", "Connect a provider first");
        // An interrupted question whose terminal still could not be retained
        // must settle before a new conversation action can replace its identity.
        if (question.empty() && !question_call.empty()) require_stopped();
        if (!turn.empty() || !active_job.empty()) refuse("busy", "A conversation turn is running");
        auto model_id = string(command, "model");
        auto selected_effort = has(command, "effort") ? string(command, "effort") : "";
        check_model(model_id, selected_effort);
        if (has(command, "attachments") && !command.at("attachments").array("attachments").empty())
            refuse("out_of_scope", "Attachment transfer requires the pending selected-handle unit");
        // Selected handles are already admitted context, not a new attachments wire.
        // Literal empty text carries no scientific instruction of its own.
        auto next_consumed = consumed_selected;
        std::size_t pending = 0;
        for (const auto& file : this->selected.files) {
            if (!consumed_selected.count(file.id)) ++pending;
            next_consumed.insert(file.id);
        }
        if (pending > SelectedFileLimits::message_files)
            refuse("invalid_argument", "A message can include at most six pending attachments");
        auto next_text = string(command, "text", pending != 0);
        const auto selected_collection = this->selected.collection_id;
        const auto selected_generation = this->selected.generation;
        auto next_turn = id("turn"), next_request = id("request");
        auto next_consumption_request = next_request;
        const auto consumption_request = next_request;
        auto next_conversation = conversation.empty() ? id("conversation") : conversation;
        const J user_row = O{{"type", "message"}, {"role", "user"}, {"text", next_text}, {"turn_id", next_turn}, {"request_id", ""}};
        check_history({&user_row});
        J next_history = history; std::get<A>(next_history.data).push_back(user_row);
        const auto outgoing = json::write(request_payload(next_turn, next_request, next_conversation, next_text, model_id, selected_effort, next_history));
        const auto growth = payload_size(user_row) + (history.array("history").empty() ? 0 : 1);
        auto admitted_message = success(O{{"turn_id", next_turn}, {"request_id", next_request}});
        auto next_trial = trial ? trial->id : std::string();
        auto captured = version;
        // All context/history/wire/return construction succeeded before admission commits.
        user_scope_committed = true;
        text = std::move(next_text); model = std::move(model_id); effort = std::move(selected_effort); attachments = A{};
        turn = std::move(next_turn); request = std::move(next_request); conversation = std::move(next_conversation);
        history_used += growth;
        history = std::move(next_history); request_trial = std::move(next_trial); request_version = std::move(captured); response_done = false; had_tools = false;
        // Consume before observable dispatch: a synchronous completed provider
        // callback cannot submit these same retained files as another empty draft.
        consumed_selected.swap(next_consumed);
        selected_consumption_request.swap(next_consumption_request);
        if (!status("streaming") || !dispatch_request(outgoing)) {
            if (this->selected.collection_id == selected_collection && this->selected.generation == selected_generation &&
                selected_consumption_request == consumption_request) {
                consumed_selected.swap(next_consumed);
                selected_consumption_request.swap(next_consumption_request);
            }
            return output_refusal();
        }
        return admitted_message;
    }
    Reply user(const J& command) {
        output_failure = OutputFailure::none;
        envelope(command); const auto type = string(command, "type");
        if (type == "skill_catalog") {
            shape(command, {"schema", "type"});
            return success(skill_catalog(selected_skill_id, !selected.files.empty(), manifest()));
        }
        if (type == "select_skill") return user_select_skill(command);
        if (type == "cancel") {
            shape(command, {"schema", "type"}); user_scope_committed = true;
            return stop() ? success() : output_refusal();
        }
        if (type == "approve_plan") return user_approve_plan(command);
        if (type == "answer") return user_answer(command);
        if (type != "message") refuse("invalid_argument", "Unknown user command");
        return user_message(command);
    }
    static void check_capabilities(const J& event) {
        bounded(event.at("capabilities"), Limits::http_json_bytes, Limits::models);
        std::set<std::string> model_ids;
        for (const auto& item : event.at("capabilities").array("capabilities")) {
            shape(item, {"id", "display_name", "efforts", "attachment_types"}); string(item, "id"); string(item, "display_name");
            if (!model_ids.insert(string(item, "id")).second) refuse("invalid_argument", "Duplicate model ID");
            bounded(item.at("efforts"), Limits::http_json_bytes, Limits::model_options);
            bounded(item.at("attachment_types"), Limits::http_json_bytes, Limits::model_options);
            const auto mapped = openai_efforts(string(item, "id"));
            if (mapped.array("efforts").empty()) refuse("invalid_argument", "Model has no reviewed capability mapping");
            for (const J& option : item.at("efforts").array("efforts")) {
                const auto& tag = option.string("effort");
                if (!effort_tag(tag)) refuse("invalid_argument", "Unsupported reasoning effort tag");
                if (!mapped.array("efforts").empty() && std::none_of(mapped.array("efforts").begin(), mapped.array("efforts").end(), [&](const J& x) { return x.string("effort") == tag; }))
                    refuse("invalid_argument", "Unsupported model effort combination");
            }
            for (const J& attachment : item.at("attachment_types").array("attachment_types")) attachment.string("attachment type");
        }
    }
    Reply provider_connection(const J& event) {
        shape(event, {"schema", "type", "connection_id", "status", "capabilities"});
        const auto state = string(event, "status");
        if (state != "ready" && state != "disconnected" && state != "expired") refuse("invalid_argument", "Invalid connection status");
        check_capabilities(event);
        // Validate by reference: copying a valid new identity is itself
        // fallible and must not precede mandatory old-scope retirement.
        const auto& next = event.at("connection_id").string("connection_id");
        if (next.empty()) refuse("invalid_argument", "connection_id is empty");
        if (next.size() > Limits::id_bytes) refuse("resource_exhausted", "Assistant identifier exceeds limit");
        if (next != connection || state != "ready") reset_conversation();
        auto next_connection = next;
        auto next_capabilities = event.at("capabilities");
        connection = std::move(next_connection); capabilities = std::move(next_capabilities);
        ready = state == "ready";
        if (!status(ready ? "idle" : "disconnected")) return output_refusal();
        return success();
    }
    Reply provider_text_delta(const J& event) {
        if (response_done) refuse("interrupted", "Text arrived after response completion");
        const auto delta = string(event, "text", true);
        auto& rows = std::get<A>(history.data);
        if (!rows.empty() && rows.back().get("type").string("type") == "message" && rows.back().get("role").string("role") == "assistant" &&
            rows.back().get("turn_id").string("turn_id") == turn && rows.back().get("request_id").string("request_id") == request) {
            const auto& previous = rows.back().at("text").string("text");
            const auto growth = payload_size(J(delta)) - 2;

            J next = rows.back(); set(next, "text", previous + delta); rows.back() = std::move(next); history_used += growth;
        } else history_item(O{{"type", "message"}, {"role", "assistant"}, {"text", delta}, {"turn_id", turn}, {"request_id", request}});
        emit("message_delta", {{"text", delta}}); return success();
    }
    Reply provider_turn_finished(const J& event) {
        if (response_done) refuse("interrupted", "Response is already terminal");
        const auto result = string(event, "status");
        if (result != "completed" && result != "failed" && result != "interrupted") refuse("invalid_argument", "Invalid terminal status");
        if (result != "completed") {
            const auto message = has(event, "message") ? string(event, "message", true) : std::string();
            interrupt_output();
            return failure("interrupted", message.empty() ? "Provider turn did not complete" : message);
        }
        response_done = true;
        if (!continue_turn()) return output_refusal();
        return success();
    }
    Reply stale_tool_call(const J& event, const std::string& call, std::uint64_t captured_revision) {
        // A later call from this exact authenticated request remains an
        // invocation even when an earlier call advanced the live revision.
        // Record a correlated refusal; never execute it under a fresh stamp.
        // Foreign/arbitrary stale inputs keep their ordinary hard refusal.
        if (captured_revision != request_version.revision || string(event, "project_id", true) != request_version.project_id)
            refuse("stale_revision", "Project revision changed");
        event.at("arguments").object("arguments");
        auto result = failure("stale_revision", "An earlier action changed the project; inspect the current context before proposing another edit");
        admitting_call = call; admitting_event = event; admission.reset();
        preflight(result); commit_admission(); admitting_call.clear(); had_tools = true;
        if (!safe_emit("tool_result", [&] { return O{{"call_id", call}, {"ok", result.ok}, {"code", result.code}, {"result", parse(result.value)}, {"pending", false}}; }, &event))
            return output_refusal();
        return result;
    }
    Reply provider_tool_call(const J& event) {
        const auto call = string(event, "call_id");
        const auto binding = json::write(canonical(event));
        if (const auto old = calls.find(call); old != calls.end()) {
            if (old->second.binding != binding) refuse("invalid_argument", "Call ID reused with different content");
            return old->second.reply;
        }
        if (response_done) refuse("interrupted", "Tool arrived after response completion");
        if (!question.empty()) refuse("busy", "Answer the pending question before another tool");
        const bool no_project_question = (string(event, "name") == "ask_question") && !live && string(event, "project_id", true).empty();
        if (!no_project_question && (!live || string(event, "project_id") != version.project_id)) refuse("stale_project", "Project changed");
        const auto captured_revision = detail::revision(event);
        if (captured_revision != version.revision) {
            return stale_tool_call(event, call, captured_revision);
        }
        const auto name = string(event, "name");
        admitting_call = call; admitting_event = event; admission.reset();
        Reply result;
        try { result = tool(event); }
        catch (const Refusal& error) {
            admission.reset();
            if (error.code == "resource_exhausted") throw;
            result = failure(error.code, error.what());
        }
        // All potentially throwing fit preparation precedes successful baseline
        // submission; admitted() moves its prepared Reply. Abort provisional host
        // ownership on every preparation escape before outer interruption/reporting.
        catch (const std::bad_alloc&) { admission.reset(); throw; }
        catch (const std::length_error&) { admission.reset(); throw; }
        catch (const std::exception& error) { admission.reset(); result = failure("invalid_argument", error.what()); }
        catch (...) { admission.reset(); throw; }
        const bool pending = result.ok && (name == "fit_trial" || name == "ask_question");
        if (!admission) preflight(result, pending);
        const bool failed_publication = output_failure != OutputFailure::none;
        commit_admission(failed_publication && name == "ask_question");
        admitting_call.clear();
        if (failed_publication) { quarantine_retention(call); return output_refusal(); }
        if (pending) {
            const auto retained = retentions.find(call);
            if (retained != retentions.end() && !retained->second.lease->started()) {
                quarantine_retention(call); publication_failed(OutputFailure::resource);
                return output_refusal();
            }
        }
        had_tools = true;
        if (!safe_emit("tool_result", [&] { return O{{"call_id", call}, {"ok", result.ok}, {"code", result.code}, {"result", parse(result.value)}, {"pending", pending}}; }, &event))
            return output_refusal();
        return result;
    }
    Reply provider(const J& event) {
        output_failure = OutputFailure::none;
        envelope(event); const auto type = string(event, "type");
        if (type == "connection") return provider_connection(event);
        if (type != "text_delta" && type != "tool_call" && type != "turn_finished") refuse("invalid_argument", "Unknown provider event");
        if (type == "text_delta") shape(event, {"schema", "type", "connection_id", "turn_id", "request_id", "text"});
        else if (type == "turn_finished") shape(event, {"schema", "type", "connection_id", "turn_id", "request_id", "status"}, {"message"});
        else shape(event, {"schema", "type", "connection_id", "turn_id", "request_id", "call_id", "name", "project_id", "revision", "arguments"}, {"plan_id"});
        if (!ready || string(event, "connection_id") != connection) refuse("connection_required", "Connection changed");
        if (turn.empty() || string(event, "turn_id") != turn || string(event, "request_id") != request)
            refuse(type == "tool_call" && !turn.empty() ? "invalid_argument" : "interrupted", "Provider event does not belong to the active request");
        if (type == "text_delta") return provider_text_delta(event);
        if (type == "turn_finished") return provider_turn_finished(event);
        return provider_tool_call(event);
    }
};

Controller::Controller(work::Worker& worker, Hooks hooks) : state_(std::make_shared<State>(worker, std::move(hooks))) {}
Controller::~Controller() {
    state_->open = false;
    state_->retire_scope();
}
Reply Controller::attach(Project* project, std::string project_id) {
    try {
        if ((project == nullptr) != project_id.empty()) return failure("invalid_argument", "A project requires a session ID");
        if (project && project_id == state_->version.project_id) {
            if (project != state_->live) return failure("stale_project", "A replacement project requires a fresh session ID");
            return success();
        }
        if (!project) {
            // Explicit detach must retire even when allocating a fresh ID or
            // publishing its final state is impossible. A later message can
            // prepare its new conversation transactionally.
            state_->retire_scope(); state_->clear_selected(); state_->live = nullptr;
            state_->version.project_id.clear(); state_->version.revision = 0;
        } else {
            // A rejected new-owner preparation leaves the old owner intact.
            auto next_conversation = state_->id("conversation");
            state_->retire_scope();
            state_->clear_selected();
            state_->live = project; state_->version = {std::move(project_id), 0};
            state_->conversation = std::move(next_conversation);
        }
        if (!state_->safe_emit("state_changed", [&] { return O{{"state", state_->state()}}; })) return state_->output_refusal();
        return success();
    } catch (const std::bad_alloc&) { return failure("resource_exhausted", "Project owner publication could not be retained"); }
    catch (const std::length_error&) { return failure("resource_exhausted", "Project owner publication exceeds its capacity"); }
    catch (const Refusal& error) { return failure(error.code, error.what()); }
    catch (...) { return failure("interrupted", "Project owner publication was interrupted"); }
}


Reply Controller::update_selected_files(std::string collection_id, std::uint64_t expected_generation,
                                        std::vector<SelectedFile> added, const std::vector<std::string>& removed) {
    try { return state_->update_files(std::move(collection_id), expected_generation, std::move(added), removed); }
    catch (const Refusal& error) { return failure(error.code, error.what()); }
    catch (const std::bad_alloc&) { return failure("resource_exhausted", "Selected-file admission could not be prepared"); }
    catch (const std::length_error&) { return failure("resource_exhausted", "Selected-file admission exceeds its capacity"); }
    catch (...) { return failure("interrupted", "Selected-file admission was interrupted"); }
}

Reply Controller::consume_selected_files(const std::string& collection_id, std::uint64_t expected_generation,
                                          const std::vector<std::string>& file_ids) {
    try {
        if(collection_id!=state_->selected.collection_id || expected_generation!=state_->selected.generation)
            refuse("stale_revision", "The acknowledged selected-file collection changed");
        if(file_ids.size()>SelectedFileLimits::message_files)
            refuse("invalid_argument", "A message can include at most six pending attachments");
        auto next=state_->consumed_selected;
        std::set<std::string> unique;
        for(const auto& id:file_ids) {
            if(!unique.insert(id).second || std::none_of(state_->selected.files.begin(),state_->selected.files.end(),
                [&](const auto& file){return file.id==id;}))
                refuse("invalid_argument", "The acknowledged attachment is not an original admitted handle");
            next.insert(id);
        }
        auto result=success(); // Complete all fallible preparation before consumption.
        state_->consumed_selected.swap(next);
        return result;
    } catch(const Refusal& error) {return failure(error.code,error.what());}
    catch(...) {return failure("resource_exhausted", "Attachment acknowledgment could not be retained; selected bytes are preserved");}
}

Revision Controller::revision() const { return state_->version; }
void Controller::notify_changed() { ++state_->version.revision; state_->stop(); }
Reply Controller::user_command(const JsonText& command) {
    state_->user_scope_committed = false;
    try { return state_->user(parse(command)); }
    catch (const Refusal& error) {
        if (error.code == "resource_exhausted" && state_->user_scope_committed) state_->interrupt_output();
        return failure(error.code, error.what());
    }
    catch (const std::bad_alloc&) { if (state_->user_scope_committed) state_->interrupt_output(); return failure("resource_exhausted", "Assistant publication could not be retained"); }
    catch (const std::length_error&) { if (state_->user_scope_committed) state_->interrupt_output(); return failure("resource_exhausted", "Assistant publication exceeds its capacity"); }
    catch (const std::exception& error) { return failure("invalid_argument", error.what()); }
}
Reply Controller::provider_event(const JsonText& event) {
    bool bound = false;
    try {
        const auto input = parse(event);
        bound = !state_->turn.empty() && has(input, "connection_id") && has(input, "turn_id") && has(input, "request_id") &&
            string(input, "connection_id") == state_->connection && string(input, "turn_id") == state_->turn && string(input, "request_id") == state_->request;
        return state_->provider(input);
    }
    catch (const Refusal& error) {
        if (bound && error.code == "resource_exhausted") state_->interrupt_output();
        return failure(error.code, error.what());
    }
    catch (const std::length_error&) { if (bound) state_->interrupt_output(); return failure("resource_exhausted", "A retaining host exhausted its payload capacity"); }
    catch (const std::bad_alloc&) { if (bound) state_->interrupt_output(); return failure("resource_exhausted", "Assistant output could not be retained"); }
    catch (const std::exception& error) { return failure("invalid_argument", error.what()); }
}
JsonText Controller::state() const { return json::write(state_->state()); }
JsonText Controller::context() const {
    try { const auto context = state_->context(); (void)payload_size(context); return json::write(context); }
    catch (const Refusal& error) { return json::write(O{{"schema", "edi.assistant.context/1"}, {"error", O{{"code", "edi.assistant." + error.code}, {"message", error.code == "resource_exhausted" ? "Project context exceeds the assistant limit." : "Project context contains invalid or unsupported metadata."}}}}); }
    catch (...) { return json::write(O{{"schema", "edi.assistant.context/1"}, {"error", O{{"code", "edi.assistant.resource_exhausted"}, {"message", "Project context exceeds the assistant limit."}}}}); }
}
JsonText Controller::selected_file_context() const {
    const auto selection = state_->selection();
    (void)payload_size(selection, Limits::context_bytes);
    return json::write(selection);
}
void Controller::poll() {
    if (state_->plan && state_->plan->approved) {
        const auto now = state_->hooks.monotonic_ms();
        if (now < state_->plan->started || now - state_->plan->started >= state_->plan->max_ms) state_->stop();
    }
}
void Controller::cancel() { state_->stop(); }

namespace detail {
std::string_view instructions_data();
std::string_view model_defaults_data();
}

std::string instructions() {
    static constexpr std::string_view commit_field = "{{build_commit}}";
    std::string text(detail::instructions_data());
    for (auto at = text.find(commit_field); at != std::string::npos; at = text.find(commit_field, at))
        text.replace(at, commit_field.size(), build_commit());
    return text;
}

std::optional<ModelDefault> default_model(std::string_view provider) {
    static const std::vector<std::pair<std::string, ModelDefault>> table = [] {
        const auto value = detail::parse(std::string(detail::model_defaults_data()));
        detail::shape(value, {"schema", "providers"});
        if (detail::string(value, "schema") != "edi.assistant.model-defaults/1")
            throw std::logic_error("Invalid shipped model defaults");
        std::vector<std::pair<std::string, ModelDefault>> rows;
        for (const auto& row : value.at("providers").array("providers")) {
            detail::shape(row, {"provider", "model", "names", "effort", "basis"});
            ModelDefault entry{detail::string(row, "model"), {}, detail::string(row, "effort", true)};
            for (const auto& name : row.at("names").array("names")) entry.names.push_back(name.string("names"));
            if (!entry.effort.empty() && !detail::effort_tag(entry.effort)) throw std::logic_error("Invalid shipped model defaults");
            rows.emplace_back(detail::string(row, "provider"), std::move(entry));
        }
        return rows;
    }();
    for (const auto& [key, entry] : table)
        if (key == provider) return entry;
    return std::nullopt;
}
}  // namespace edi::assistant
