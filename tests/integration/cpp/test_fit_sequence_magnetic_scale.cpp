// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

#include "../../unit/cpp/e04_t9_support.hpp"
#include "assistant_relation_edits.hpp"
#include "edi/background_estimate.hpp"
#include "edi/categories.hpp"
#include "edi/edit.hpp"
#include "edi/fit_job.hpp"
#include "edi/fit_sequence.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/symmetry.hpp"

namespace {
edi::Project magnetic_example(std::string_view name) {
    const auto directory = std::filesystem::path(__FILE__).parent_path() / "../../fixtures/projects" / name / "project";
    auto project = edi::load_project(directory.string());
    project.path.clear();
    project.metadata.path.clear();
    for (const auto& entry : edi::parameter_entries(project))
        if (entry.parameter) entry.parameter->free = false;
    return project;
}

struct FixtureDirectory {
    std::filesystem::path path = std::filesystem::temp_directory_path() /
        ("edi-magnetic-scale-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    FixtureDirectory() {
        REQUIRE_MESSAGE(std::filesystem::create_directory(path), "The save and reopen has a private folder");
    }
    ~FixtureDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

edi::Project reopen_fixture(const edi::Project& project) {
    const FixtureDirectory scratch;
    const auto path = (scratch.path / "project").string();
    edi::save_project(project, path);
    auto reopened = edi::load_project(path);
    reopened.path.clear();
    reopened.metadata.path.clear();
    return reopened;
}

void constant_background(edi::ExperimentBase& bank, double value) {
    bank.background_type = "polynomial";
    bank.background_origin = 1.0;
    bank.background.clear();
    bank.background_terms.clear();
    edi::PolynomialTerm constant;
    constant.coef.value = value;
    bank.background_terms.push_back(std::move(constant));
}

std::string path_of(edi::Project& project, const edi::Parameter& parameter) {
    const auto entries = edi::parameter_entries(project);
    const auto found = std::ranges::find(entries, &parameter, &edi::ParameterEntry::parameter);
    if (found == entries.end()) throw std::logic_error("The fixture parameter has no path");
    return found->path;
}

edi::Parameter& scale_of(edi::ExperimentBase& bank, std::string_view name) {
    const auto link = std::ranges::find_if(bank.linked_structures, [&](const auto& row) { return row->structure_id.value() == name; });
    if (link == bank.linked_structures.end()) throw std::logic_error("The fixture phase has no scale");
    return (*link)->scale;
}

double orthogonal_volume(const edi::Structure& phase) {
    return phase.cell.length_a.value.get() * phase.cell.length_b.value.get() * phase.cell.length_c.value.get();
}

double tied_scale(const edi::Structure& parent, const edi::Structure& child, double leader) {
    const double ratio = orthogonal_volume(parent) / orthogonal_volume(child);
    return leader * ratio * ratio;
}

void observed_profile(edi::Project& project, double residual = 0.0) {
    project.calculate(edi::DueEstimates::Defer);
    for (auto& bank : project.experiments) {
        auto& pattern = bank->data.value();
        const auto& calculated = pattern.intensity_calc.values();
        auto measured = pattern.intensity_meas.get();
        REQUIRE_MESSAGE((calculated.size() == measured.size() && !measured.empty()), "The fixture calculates the measured grid");
        for (std::size_t i = 0; i < measured.size(); ++i)
            if (pattern.calc_status[i] == "incl")
                measured[i] = residual == 0.0 ? calculated[i] : calculated[i] + (i % 2 == 0 ? residual : -residual);
        pattern.intensity_meas = std::move(measured);
    }
}

double residual_sum(const edi::PdDataBase& pattern) {
    double sum = 0.0;
    for (std::size_t i = 0; i < pattern.intensity_meas.size(); ++i) {
        if (pattern.calc_status[i] != "incl") continue;
        const double residual = (pattern.intensity_meas[i] - pattern.intensity_calc[i]) / pattern.intensity_meas_su[i];
        sum += residual * residual;
    }
    return sum;
}

struct CheckedFit {
    std::shared_ptr<edi::Project> project;
    edi::FitSequenceReport report;
    std::set<std::string> free;
    long long calculations_at_first_fit = 0;
};

CheckedFit check_first_fit(edi::FitSequenceRun& run, edi::Project& project) {
    CheckedFit checked;
    edi::FitSequenceCallbacks callbacks;
    callbacks.on_counts = [&](const edi::FitSequenceCounts&) {
        const auto inputs = run.next_inputs();
        REQUIRE(inputs.has_value());
        checked = {inputs->project, run.report(), inputs->free, edi::engine_calculations().load()};
    };
    callbacks.should_cancel = [&] { return checked.project != nullptr; };
    run.run_fit(project, callbacks);
    REQUIRE(checked.project != nullptr);
    return checked;
}

void check_unchecked(const edi::FitSequenceRun& run, const edi::FitSequenceInputs& inputs,
                     const std::string& path, double entered, std::string_view phase,
                     std::string_view bank, std::string_view parent) {
    const std::string sentence = "The scale of " + std::string(phase) + " in " + std::string(bank) +
        " follows the scale of " + std::string(parent) +
        " if chi-square after setting the tie is no more than 2 % higher than at the start in any dataset, else it stays as it is.";
    CHECK(std::ranges::find(inputs.notes, sentence) != inputs.notes.end());
    CHECK_MESSAGE(std::ranges::any_of(run.plan().held, [&](const auto& row) {
        return row.path == path && row.rule == "structure.scale:magnetic_scale_relation_unchecked" && row.value == entered;
    }), "The shown held row records the unchecked tie and its opening value");
    CHECK(!inputs.free.contains(path));
}

void check_given_back(edi::FitJob& job) {
    CHECK(job.sequence_finished());
    CHECK(job.sequence_given_back());
    CHECK(job.sequence_trial() == edi::FitTrial::None);
    CHECK(!job.sequence_accepted());
    CHECK(!job.sequence_free());
    CHECK(job.sequence_values().empty());
    CHECK(!job.sequence_back().has_value());
    CHECK(!job.show_sequence_stage());
}

edi::Project ceb6_with_parent() {
    auto project = magnetic_example("pd-neut-cwl_ceb6-d20");
    project.structures.front()->scattering_lengths_fm = std::map<std::string, double>{{"B", 6.65}, {"Ce", 4.84}};
    project.experiment().linked_structures.front()->enabled = true;
    return project;
}

edi::Parameter& add_second_ceb6_link(edi::Project& project) {
    auto second = std::make_shared<edi::Structure>(*project.structures.back());
    second->name = "second";
    project.structures.push_back(second);
    auto link = std::make_shared<edi::LinkedStructure>();
    link->structure_id = "second";
    project.experiment().linked_structures.push_back(link);
    return link->scale;
}

edi::Project nio_with_parent() {
    auto project = magnetic_example("pd-neut-cwl_nio-d20_synthetic");
    // Make the signed directions independent of the shipped user's Mz = -2 My relation.
    project.constraints.clear();
    project.aliases.clear();
    edi::complete_relations(project);
    auto& magnetic = *project.structures.front();
    magnetic.scattering_lengths_fm = std::map<std::string, double>{{"Ni", 0.0}, {"O", 0.0}};
    auto parent = std::make_shared<edi::Structure>(edi::structure_from_edi_text(R"(data_parent
_edi.schema_version 3
_space_group.IT_number 225
_space_group.name_H-M_alt 'F m -3 m'
_cell.length_a 4.175
_cell.length_b 4.175
_cell.length_c 4.175
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
Ni Ni 0 0 0 1 0.3 Biso
O O 0.5 0.5 0.5 1 0.4 Biso
)", "parent.edi"));
    project.structures.push_back(parent);
    auto link = std::make_shared<edi::LinkedStructure>();
    link->structure_id = "parent";
    link->scale.value = 6.4;
    project.experiment().linked_structures.push_back(link);
    return project;
}
}  // namespace

TEST_CASE("Magnetic scale checks start NiO moments at the inverse square root of the scale change") {
    for (const std::string_view form : {"signed", "spherical", "held zero", "limited", "constraint on", "constraint off"}) {
        CAPTURE(form);
        auto project = nio_with_parent();
        auto& child = *project.structures.front();
        auto& moment = *child.atom_site_moment.front();
        const bool spherical = form == "spherical", held_zero = form == "held zero", limited = form == "limited";
        const bool constrained = form.starts_with("constraint");
        moment.spherical_form = spherical;
        moment.crystalaxis_x.value = 0.5;
        moment.crystalaxis_y.value = 0.5;
        moment.crystalaxis_z.value = limited ? -7.0 : held_zero ? 0.0 : -1.0;
        moment.crystalaxis_z.uncertainty = edi::Uncertainty::known(0.125);
        edi::complete_relations(project);
        auto& scale = scale_of(project.experiment(), "nio");
        const auto follower = path_of(project, scale);
        const double tied = tied_scale(*project.structures.back(), child, 6.4);
        const double entered = tied * (limited ? 4.0 : 0.25);
        const double multiplier = 1.0 / std::sqrt(tied / entered);
        scale.value = entered;
        edi::FitSequenceOptions options;
        options.shown = true;
        options.subset = {follower};
        if (spherical) {
            options.subset.push_back(path_of(project, moment.spherical_modulus));
        } else {
            for (const auto* component : moment.parameters())
                if (component->value.get() != 0 && component->dependence == edi::Dependence::Independent)
                    options.subset.push_back(path_of(project, *component));
        }
        if (constrained) {
            const auto background = path_of(project, project.experiment().background.front()->intensity);
            const auto affected = path_of(project, moment.crystalaxis_z);
            edi::assistant::detail::prepare_relation_append(project, {{"affected_moment", affected}, {"knot", background}},
                {{"keep_moment", "knot = 80 + affected_moment", form == "constraint on"}})();
        }
        // For inadmissible compensation, the observations prefer the tied scale
        // with the initial moments. In the admissible rows the observed profile is the one at the opening.
        if (limited || constrained) scale.value = tied;
        observed_profile(project);
        scale.value = entered;
        project.calculate(edi::DueEstimates::Defer);
        const auto before = edi::project_edi_files(project);
        const double initial_x = moment.crystalaxis_x.value.get();
        const double initial_y = moment.crystalaxis_y.value.get();
        const double initial_z = moment.crystalaxis_z.value.get();
        const double initial_modulus = moment.spherical_modulus.value.get();
        const double polar = moment.spherical_polar.value.get();
        const double azimuth = moment.spherical_azimuthal.value.get();

        edi::FitSequenceRun run(project, options);
        run.begin();
        const auto next = run.next_inputs();
        REQUIRE_MESSAGE(next.has_value(), "The shown sequence waits before fitting the selected moments");
        const bool deferred = limited || constrained;
        CHECK(run.report().relations_added.size() == (deferred ? 0u : 1u));
        if (deferred) {
            CHECK(scale_of(next->project->experiment(), "nio").value.get() == entered);
            check_unchecked(run, *next, follower, entered, "nio", project.experiment().name.value(), "parent");
        }
        CHECK_MESSAGE(edi::project_edi_files(project) == before, "Listing leaves the live project unchanged");
        const auto checked = deferred ? check_first_fit(run, project) : CheckedFit{next->project, run.report(), next->free};
        REQUIRE_MESSAGE(checked.report.relations_added.size() == 1, "The relation passes before the solver starts");
        auto& prepared = *checked.project;
        const auto& started = *prepared.structures.front()->atom_site_moment.front();
        const double by = limited || constrained ? 1.0 : multiplier;
        CHECK_MESSAGE(scale_of(prepared.experiment(), "nio").value.get() == doctest::Approx(tied),
                      "The magnetic scale follows the two opening cell volumes");
        CHECK_MESSAGE(started.crystalaxis_z.value.get() == doctest::Approx(initial_z * by),
                      "An eligible signed component rescales while a zero, constrained or limited component keeps its value");
        if (spherical) {
            CHECK_MESSAGE(started.spherical_modulus.value.get() == doctest::Approx(initial_modulus * by),
                          "The spherical modulus rescales in the same proportion");
            CHECK_MESSAGE((started.spherical_polar.value.get() == doctest::Approx(polar) &&
                          started.spherical_azimuthal.value.get() == doctest::Approx(azimuth)),
                          "The moment direction stays put");
        } else {
            CHECK_MESSAGE((started.crystalaxis_x.value.get() == doctest::Approx(initial_x * by) &&
                           started.crystalaxis_y.value.get() == doctest::Approx(initial_y * by)),
                          "The transverse components keep the same direction and sign");
            CHECK_MESSAGE(started.crystalaxis_z.uncertainty.get().number() ==
                          std::optional(0.125 * (held_zero ? 1.0 : by)),
                          "Known uncertainty on a held zero or unscaled component stays as opened");
        }
        prepared.calculate(edi::DueEstimates::Defer);
        CHECK_MESSAGE(residual_sum(prepared.experiment().data.value()) < 1e-8,
                      "The prepared profile reproduces the independent reference before solving");
        CHECK_MESSAGE(edi::project_edi_files(project) == before,
                      "Preparation and its checks leave the live project unchanged");
    }
}

TEST_CASE("Magnetic scale checks preserve the CeB6 mode pattern before the first shown fit") {
    for (const bool constrained : {false, true}) {
        CAPTURE(constrained);
        auto project = ceb6_with_parent();
        auto& child = *project.structures.back();
        auto& scale = scale_of(project.experiment(), "ceb6_55_360");
        const double tied = tied_scale(*project.structures.front(), child, scale_of(project.experiment(), "ceb6").value.get());
        const double entered = tied / 4.0;
        scale.value = constrained ? tied : entered;
        observed_profile(project);
        if (constrained) {
            const auto entries = edi::parameter_entries(project);
            const auto component = std::ranges::find_if(entries, [](const auto& entry) {
                return entry.parameter && entry.category == "atom_site_moment" && entry.parameter->computed &&
                       entry.parameter->value.get() != 0;
            });
            REQUIRE_MESSAGE(component != entries.end(), "A fitted amplitude supplies a nonzero derived component");
            const auto background = path_of(project, project.experiment().background.front()->intensity);
            edi::assistant::detail::prepare_relation_append(project, {{"derived_component", component->path}, {"knot", background}},
                {{"keep_component", "knot = 80 + derived_component", false}})();
        }
        scale.value = entered;
        edi::FitSequenceOptions options;
        options.shown = true;
        options.subset = {path_of(project, scale)};
        std::map<std::string, double> amplitudes;
        for (const auto& entry : edi::parameter_entries(project))
            if (entry.parameter && entry.category == "iso_magneticmode") {
                options.subset.push_back(entry.path);
                amplitudes.emplace(entry.path, entry.parameter->value.get());
            }
        REQUIRE_MESSAGE(!amplitudes.empty(), "The shipped CeB6 structure refines its magnetic amplitudes");
        edi::FitSequenceRun run(project, options);
        run.begin();
        const auto next = run.next_inputs();
        REQUIRE(next.has_value());
        CHECK(run.report().relations_added.size() == (constrained ? 0u : 1u));
        if (constrained) {
            CHECK(scale_of(next->project->experiment(), "ceb6_55_360").value.get() == entered);
            check_unchecked(run, *next, options.subset.front(), entered, "ceb6_55_360", project.experiment().name.value(), "ceb6");
        }
        const auto checked = constrained ? check_first_fit(run, project) : CheckedFit{next->project, run.report(), next->free};
        REQUIRE_MESSAGE(checked.report.relations_added.size() == 1, "The tie passes before the mode solver starts");
        auto& prepared = *checked.project;
        CHECK_MESSAGE(scale_of(prepared.experiment(), "ceb6_55_360").value.get() == doctest::Approx(tied),
                      "The prepared scale is set by the two opening cell volumes");
        for (const auto& entry : edi::parameter_entries(prepared))
            if (const auto opened = amplitudes.find(entry.path); opened != amplitudes.end()) {
                CAPTURE(entry.path);
                CHECK_MESSAGE(entry.parameter->value.get() == doctest::Approx(opened->second * (constrained ? 1.0 : 0.5)),
                              "Each eligible signed amplitude rescales; a declared constraint blocks the phase's compensation");
            }
        prepared.calculate(edi::DueEstimates::Defer);
        CHECK_MESSAGE(residual_sum(prepared.experiment().data.value()) < 1e-8,
                      "Scaling the amplitudes preserves the entire opening profile");
    }
}

TEST_CASE("A ticked magnetic scale is fitted with held moments on the CeB6 difference pattern") {
    auto project = magnetic_example("pd-neut-cwl_ceb6-d20");
    auto& bank = project.experiment();
    auto& scale = scale_of(bank, "ceb6_55_360");
    const double reference_scale = scale.value.get();
    project.calculate(edi::DueEstimates::Defer);
    const auto reference_profile = bank.data->intensity_calc.values();
    const double entered = 0.8 * reference_scale;
    scale.value = entered;
    project.calculate(edi::DueEstimates::Defer);

    // At fixed moments the scale enters the profile linearly. Solve its one-column weighted least-squares
    // equation against the shipped observations, which retain a nonzero residual at the optimum.
    const auto& pattern = bank.data.value();
    double projection = 0.0, signal = 0.0;
    for (std::size_t i = 0; i < pattern.intensity_meas.size(); ++i) {
        if (pattern.calc_status[i] != "incl") continue;
        const double change = (reference_profile[i] - pattern.intensity_calc[i]) / pattern.intensity_meas_su[i];
        const double residual = (pattern.intensity_meas[i] - pattern.intensity_calc[i]) / pattern.intensity_meas_su[i];
        projection += change * residual;
        signal += change * change;
    }
    REQUIRE_MESSAGE(signal > 0.0, "The measured grid sees the scale of the held magnetic moments");
    const double measured_scale = entered + (reference_scale - entered) * projection / signal;
    CAPTURE(entered);
    REQUIRE_MESSAGE(measured_scale > entered, "The observations require a scale change from the entry");
    scale.free = true;
    const auto selected = path_of(project, scale);
    const auto report = edi::run_fit_sequence(project, {});
    REQUIRE_MESSAGE((report.status == "completed" && report.result), report.status << ": " << report.reason);
    CHECK_MESSAGE((report.relations_added.empty() && scale.dependence == edi::Dependence::Independent),
                  "A pure neutron difference pattern cannot supply a nuclear parent");
    REQUIRE_MESSAGE((report.n_free == 1 && report.parameters.size() == 1), "Only the ticked scale varies");
    CHECK(report.parameters.front().path == selected);
    CHECK_MESSAGE(scale.value.get() == doctest::Approx(measured_scale).epsilon(1e-5),
                  "The known held moments tell the entered measurement scale");
}

TEST_CASE("Joint Show actions keeps the X-ray scale independent of the neutron magnetic tie") {
    auto project = ceb6_with_parent();
    auto& neutron = project.experiment();
    neutron.name = "neutron";
    auto xray = std::make_shared<edi::BraggPdExperiment>(neutron);
    xray->name = "xray";
    xray->experiment_type.radiation_probe = edi::RadiationProbeEnum::XRAY;
    project.experiments.push_back(xray);
    project.fitting_mode = "joint";
    auto& neutron_scale = scale_of(neutron, "ceb6_55_360");
    auto& xray_scale = scale_of(*xray, "ceb6_55_360");
    const double tied = tied_scale(*project.structures.front(), *project.structures.back(), scale_of(neutron, "ceb6").value.get());
    neutron_scale.value = tied;
    const double xray_opened = 3.0 * tied;
    xray_scale.value = xray_opened;
    observed_profile(project);
    const auto xray_path = path_of(project, xray_scale);
    edi::FitSequenceOptions options;
    options.shown = true;
    options.subset = {path_of(project, neutron_scale), xray_path};
    edi::FitSequenceRun run(project, options);
    run.begin();
    const auto next = run.next_inputs();
    REQUIRE(next.has_value());
    CHECK(run.report().relations_added.empty());
    CHECK(scale_of(*next->project->experiments[0], "ceb6_55_360").dependence == edi::Dependence::Independent);
    CHECK(next->free.contains(xray_path));
    check_unchecked(run, *next, options.subset.front(), tied, "ceb6_55_360", "neutron", "ceb6");
    const auto checked = check_first_fit(run, project);
    REQUIRE(checked.report.relations_added.size() == 1);
    auto& prepared_neutron = scale_of(*checked.project->experiments[0], "ceb6_55_360");
    auto& prepared_xray = scale_of(*checked.project->experiments[1], "ceb6_55_360");
    CHECK_MESSAGE(prepared_neutron.dependence == edi::Dependence::Constrained, "The neutron scale follows its parent");
    CHECK_MESSAGE((checked.free.contains(xray_path) && prepared_xray.dependence == edi::Dependence::Independent &&
                  prepared_xray.value.get() == xray_opened), "The X-ray scale starts from its own value and stays refinable");
}

namespace {
struct WishCase {
    edi::Project project;
    edi::FitSequenceOptions options;
    std::size_t points;
};

WishCase wish_with_parent() {
    // The WISH Ho2BaCuO5 project is the shipped magnetic Auto fit example with the most measured points.
    // Keep all four banks and add the declared Pnma parent so each bank exercises a real magnetic tie.
    auto project = magnetic_example("pd-neut-tof_ho2bacuo5-wish");
    constexpr std::string_view child_name = "Ho2BaCuO5";
    const auto child = std::ranges::find_if(project.structures, [child_name](const auto& phase) { return phase->name.value() == child_name; });
    REQUIRE_MESSAGE(child != project.structures.end(), "The WISH example contains its magnetic oxide");
    (*child)->scattering_lengths_fm = std::map<std::string, double>{{"Ba", 0.0}, {"Cu", 0.0}, {"Ho", 0.0}, {"O", 0.0}};
    auto parent = std::make_shared<edi::Structure>(edi::structure_from_edi_text(R"(data_parent
_edi.schema_version 3
_space_group.IT_number 62
_space_group.name_H-M_alt Pnma
_cell.length_a 12.1614
_cell.length_b 5.65405
_cell.length_c 7.11298
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
Cu Cu 0.66 0.25 0.71 1 1.15 Biso
)", "parent.edi"));
    edi::FitSequenceOptions options;
    options.shown = true;
    REQUIRE_MESSAGE(project.experiments.size() == 4, "All four shipped bank pairs must participate");
    std::size_t points = 0;
    for (auto& bank : project.experiments) {
        points += bank->data->intensity_meas.size();
        // The child's explicit zero scattering lengths replace the bank's named table.
        bank->neutron_scattering_length.reset();
        auto link = std::make_shared<edi::LinkedStructure>();
        link->structure_id = "parent";
        link->scale.value = 4.0;
        bank->linked_structures.push_back(link);
        auto& scale = scale_of(*bank, child_name);
        scale.value = tied_scale(*parent, **child, 4.0);
    }
    REQUIRE_MESSAGE(points == 16319, "The four shipped WISH grids contain 4,187, 3,972, 4,044 and 4,116 observations");
    project.structures.push_back(parent);
    for (auto& bank : project.experiments)
        options.subset.push_back(path_of(project, scale_of(*bank, child_name)));
    auto& knots = project.experiment().background;
    REQUIRE(!knots.empty());
    options.subset.push_back(path_of(project, knots[knots.size() / 2]->intensity));
    return {std::move(project), std::move(options), points};
}

void observe_wish_for_actions(edi::Project& project) {
    observed_profile(project);
    for (auto& bank : project.experiments) {
        auto& scale = scale_of(*bank, "Ho2BaCuO5");
        scale.value = 0.95 * scale.value.get();
    }
}
}  // namespace

TEST_CASE("Show actions lists the full WISH example within half a second and leaves ties for First Fit") {
    auto [project, options, points] = wish_with_parent();
    observe_wish_for_actions(project);
    const auto calculations = edi::engine_calculations().load();
    const auto start = std::chrono::steady_clock::now();
    edi::FitSequenceRun run(project, options);
    run.begin();
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::cout << "WISH Ho2BaCuO5 Show actions preparation, " << points << " observations in four banks: " << seconds << " s\n";
    const auto listed = run.next_inputs();
    REQUIRE(listed.has_value());
    CHECK(edi::engine_calculations().load() == calculations);
    CHECK_MESSAGE(run.report().relations_added.empty(), "The list leaves all four unchecked ties out");
    for (std::size_t i = 0; i < project.experiments.size(); ++i) {
        const auto& scale = scale_of(*listed->project->experiments[i], "Ho2BaCuO5");
        CHECK(scale.dependence == edi::Dependence::Independent);
        const auto& bank = *project.experiments[i];
        const double entered = scale_of(*project.experiments[i], "Ho2BaCuO5").value.get();
        CHECK(scale.value.get() == entered);
        check_unchecked(run, *listed, options.subset[i], entered, "Ho2BaCuO5", bank.name.value(), "parent");
    }
    CHECK_MESSAGE(seconds < 0.5, "Show actions must finish within 0.5 s, took " << seconds << " s");
    auto control = project;
    const auto checked = check_first_fit(run, project);
    const auto with_ties = edi::engine_calculations().load() - calculations;
    REQUIRE_MESSAGE(checked.report.relations_added.size() == 4, "First Fit checks and sets all four ties");
    for (auto& bank : checked.project->experiments)
        CHECK(scale_of(*bank, "Ho2BaCuO5").dependence == edi::Dependence::Constrained);

    auto control_options = options;
    control_options.subset = {options.subset.back()};
    const auto control_start = edi::engine_calculations().load();
    edi::FitSequenceRun control_run(control, control_options);
    control_run.begin();
    REQUIRE_MESSAGE(edi::engine_calculations().load() == control_start, "The control also lists actions without calculating");
    const auto unchecked = check_first_fit(control_run, control);
    const auto without_ties = edi::engine_calculations().load() - control_start;
    CHECK_MESSAGE(unchecked.report.relations_added.empty(), "The background-only control adds no ties");
    CHECK_MESSAGE(unchecked.free == std::set<std::string>{options.subset.back()},
                  "The control offers only the selected background term to the solver");
    CHECK_MESSAGE(checked.free == unchecked.free, "Both First Fit calls present the same free terms to the solver");
    // The preliminary fit also publishes its pattern, even when the fit is stopped at the first count.
    const auto added = with_ties - without_ties;
    CHECK_MESSAGE(added == 4, "The rule adds one calculation per checked WISH bank");
    CHECK_MESSAGE(checked.calculations_at_first_fit - calculations -
                  (unchecked.calculations_at_first_fit - control_start) == added,
                  "All additional calculations are before the solver, during the tie checks");
    std::cout << "WISH First Fit calculations with/without tie checks: " << with_ties << '/' << without_ties
              << " (" << added << " added)\n";
}

TEST_CASE("With extinction, First Fit keeps only the bank within the magnetic tie allowance") {
    auto fixture = wish_with_parent();
    auto& [project, options, points] = fixture;
    // Use the loaded values without the shipped profile ties, some of which name the removed banks.
    project.constraints.clear();
    project.aliases.clear();
    while (project.experiments.size() > 2)
        edi::Edit::erase_experiment(project, project.experiments.size() - 1)();
    edi::complete_relations(project);
    project = reopen_fixture(project);
    REQUIRE_MESSAGE(project.experiments.size() == 2, "Both extinction banks survive opening the saved fixture");
    constexpr std::string_view child = "Ho2BaCuO5";
    const auto child_phase = std::ranges::find_if(project.structures, [child](const auto& phase) {
        return phase->name.value() == child;
    });
    const auto parent_phase = std::ranges::find_if(project.structures, [](const auto& phase) {
        return phase->name.value() == "parent";
    });
    REQUIRE_MESSAGE((child_phase != project.structures.end() && parent_phase != project.structures.end()),
                    "Both phases survive opening the saved fixture");
    options.subset.clear();
    for (auto& bank : project.experiments) {
        auto& scale = scale_of(*bank, child);
        scale.value = tied_scale(**parent_phase, **child_phase, scale_of(*bank, "parent").value.get());
        options.subset.push_back(path_of(project, scale));
    }
    auto& knots = project.experiment().background;
    REQUIRE_MESSAGE(!knots.empty(), "The saved fixture has another term for First Fit");
    options.subset.push_back(path_of(project, knots[knots.size() / 2]->intensity));
    project.calculate(edi::DueEstimates::Defer);
    const auto tied_banks = project;
    std::vector<double> entered;
    for (auto& bank : project.experiments) {
        REQUIRE(std::ranges::any_of(bank->linked_structures, [&](const auto& link) {
            return link->structure_id.value() == child && link->has_extinction();
        }));
        auto& scale = scale_of(*bank, child);
        entered.push_back(0.95 * scale.value.get());
        scale.value = entered.back();
    }
    project.calculate(edi::DueEstimates::Defer);
    auto proposed = tied_banks;
    for (std::size_t i = 0; i < project.experiments.size(); ++i) {
        auto& opening = project.experiments[i]->data.value();
        auto& tied = proposed.experiments[i]->data.value();
        const double ratio = i == 0 ? 1.0199 : 1.0201;
        const double fraction = 1.0 / (1.0 + std::sqrt(ratio));
        auto measured = opening.intensity_meas.get();
        for (std::size_t point = 0; point < measured.size(); ++point)
            if (opening.calc_status[point] == "incl")
                measured[point] = std::lerp(opening.intensity_calc[point], tied.intensity_calc[point], fraction);
        opening.intensity_meas = measured;
        tied.intensity_meas = std::move(measured);
        const double opening_sum = residual_sum(opening);
        const double tied_sum = residual_sum(tied);
        CAPTURE(i);
        REQUIRE(opening_sum > 0.0);
        REQUIRE(tied_sum / opening_sum == doctest::Approx(ratio).epsilon(1e-8));
        const auto included = std::ranges::count(opening.calc_status.values(), std::string("incl"));
        const double limit = 1.02 * opening_sum + 1e-9 * static_cast<double>(included);
        REQUIRE_MESSAGE((tied_sum <= limit) == (i == 0),
                        "The bank residuals lie on opposite sides of the allowance including rounding");
        std::cout << project.experiments[i]->name.value() << " magnetic tie WSS " << opening_sum
                  << " -> " << tied_sum << ", ratio " << tied_sum / opening_sum << '\n';
    }
    std::map<std::string, double> moments;
    for (const auto& entry : edi::parameter_entries(project))
        if (entry.parameter && entry.category == "atom_site_moment")
            moments.emplace(entry.path, entry.parameter->value.get());
    REQUIRE(!moments.empty());
    const auto before = edi::project_edi_files(project);
    edi::FitSequenceRun run(project, options);
    run.begin();
    const auto listed = run.next_inputs();
    REQUIRE(listed.has_value());
    CHECK(run.report().relations_added.empty());
    for (std::size_t i = 0; i < project.experiments.size(); ++i)
        check_unchecked(run, *listed, options.subset[i], entered[i], child, project.experiments[i]->name.value(), "parent");

    const auto checked = check_first_fit(run, project);
    REQUIRE(checked.report.relations_added.size() == 1);
    const auto& kept = scale_of(*checked.project->experiments[0], child);
    const auto& held = scale_of(*checked.project->experiments[1], child);
    CHECK(kept.dependence == edi::Dependence::Constrained);
    CHECK(kept.value.get() == doctest::Approx(scale_of(*proposed.experiments[0], child).value.get()));
    CHECK(held.dependence == edi::Dependence::Independent);
    CHECK(held.value.get() == entered[1]);
    CHECK(std::ranges::any_of(checked.report.held, [&](const auto& row) {
        return row.path == options.subset[1] && row.rule == "structure.scale:magnetic_scale_relation_dearer" &&
               row.value == entered[1];
    }));
    for (const auto& entry : edi::parameter_entries(*checked.project)) {
        const auto opened = moments.find(entry.path);
        if (opened == moments.end()) continue;
        CAPTURE(entry.path);
        CHECK(entry.parameter->value.get() == opened->second);
        CHECK(!checked.free.contains(entry.path));
    }
    CHECK(edi::project_edi_files(project) == before);
}

TEST_CASE("Shared neutron patterns compensate moments only when they all change the scale alike") {
    for (const std::string_view choice : {"matching", "matching broken", "unequal", "out of scope", "zero leader", "negative leader"}) {
        CAPTURE(choice);
        const bool matching = choice.starts_with("matching");
        const bool out_of_scope = choice == "out of scope";
        const bool zero_leader = choice == "zero leader";
        const bool negative_leader = choice == "negative leader";
        const bool nonpositive = zero_leader || negative_leader;
        auto project = nio_with_parent();
        project.experiment().name = "east";
        auto west = std::make_shared<edi::BraggPdExperiment>(project.experiment());
        west->name = "west";
        project.experiments.push_back(west);
        project.fitting_mode = "joint";
        auto& east_scale = scale_of(project.experiment(), "nio");
        auto& west_scale = scale_of(*west, "nio");
        auto& moment = *project.structures.front()->atom_site_moment.front();
        if (zero_leader) scale_of(*west, "parent").value = 0.0;
        const double tied = tied_scale(*project.structures.back(), *project.structures.front(), 6.4);
        const double west_opened = matching || out_of_scope || nonpositive ? tied / 4.0 : tied / 2.0;
        east_scale.value = matching ? tied / 4.0 : tied;
        west_scale.value = matching || out_of_scope || nonpositive ? west_opened : tied;
        observed_profile(project);
        if (choice == "matching broken") {
            west->peak.broad_gauss_u->value = 0.0;
            west->peak.broad_gauss_v->value = 0.0;
            west->peak.broad_gauss_w->value = -10.0;
            auto uncalculable = project;
            REQUIRE_THROWS(uncalculable.calculate(edi::DueEstimates::Defer));
        }
        if (negative_leader) scale_of(*west, "parent").value = -1.0;
        east_scale.value = tied / 4.0;
        west_scale.value = west_opened;
        edi::FitSequenceOptions options;
        options.shown = true;
        options.subset.push_back(path_of(project, east_scale));
        if (out_of_scope) options.experiments = {"east"};
        else options.subset.push_back(path_of(project, west_scale));
        for (const auto* component : moment.parameters())
            if (component->value.get() != 0 && component->dependence == edi::Dependence::Independent)
                options.subset.push_back(path_of(project, *component));

        const double opened_z = moment.crystalaxis_z.value.get();
        const auto calculations = edi::engine_calculations().load();
        edi::FitSequenceRun run(project, options);
        run.begin();
        const auto next = run.next_inputs();
        REQUIRE_MESSAGE(next.has_value(), "The sequence waits for the selected moment fit");
        CHECK(edi::engine_calculations().load() == calculations);
        CHECK(run.report().relations_added.size() == (matching ? 2u : 0u));
        if (!matching) {
            CHECK(scale_of(*next->project->experiments[0], "nio").dependence == edi::Dependence::Independent);
            check_unchecked(run, *next, options.subset.front(), tied / 4.0, "nio", "east", "parent");
        }
        const auto checked = matching ? CheckedFit{next->project, run.report(), next->free} : check_first_fit(run, project);
        auto& prepared = *checked.project;
        if (!negative_leader) {
            CHECK_MESSAGE(checked.report.relations_added.size() == (out_of_scope || zero_leader ? 1u : 2u),
                          "Each selected and comparable bank with a positive leader gets its tie");
            CHECK_MESSAGE(scale_of(*prepared.experiments[0], "nio").value.get() == doctest::Approx(tied),
                          "The positive leader in east sets its own bank's scale");
        }
        CHECK_MESSAGE(scale_of(*prepared.experiments[1], "nio").value.get() ==
                      doctest::Approx(out_of_scope || nonpositive ? west_opened : tied),
                      "West follows only when selected and its leader is positive");
        CHECK_MESSAGE(prepared.structures.front()->atom_site_moment.front()->crystalaxis_z.value.get() ==
                      doctest::Approx(opened_z * (matching ? 0.5 : 1.0)),
                      "Only matching factors for both neutron banks can rescale the shared moment");
        if (nonpositive)
            CHECK_MESSAGE(std::ranges::any_of(checked.report.held, [](const auto& row) {
                return row.path.find("west") != std::string::npos && row.rule.ends_with("_leader");
            }), "The refused tie names the bank whose leader is not positive");
    }
}

TEST_CASE("Magnetic scale checks discard only the second tie when their cumulative cost crosses the limit") {
    auto project = ceb6_with_parent();
    auto& bank = project.experiment();
    const double tied = tied_scale(*project.structures.front(), *project.structures.back(), scale_of(bank, "ceb6").value.get());
    auto& second_scale = add_second_ceb6_link(project);
    auto& first = scale_of(bank, "ceb6_55_360");
    const double entered = tied / 3.0;
    first.value = second_scale.value = entered;
    project.calculate(edi::DueEstimates::Defer);
    const auto opened = bank.data->intensity_calc.values();
    first.value = tied;
    project.calculate(edi::DueEstimates::Defer);
    const auto first_tie = bank.data->intensity_calc.values();
    auto measured = bank.data->intensity_meas.get();
    const double fraction = 1.0 / (1.0 + std::sqrt(1.0199));
    for (std::size_t i = 0; i < measured.size(); ++i)
        if (bank.data->calc_status[i] == "incl") measured[i] = std::lerp(opened[i], first_tie[i], fraction);
    bank.data->intensity_meas = measured;
    project.calculate(edi::DueEstimates::Defer);
    const double after_first = residual_sum(bank.data.value());
    second_scale.value = tied;
    project.calculate(edi::DueEstimates::Defer);
    const double after_both = residual_sum(bank.data.value());
    first.value = second_scale.value = entered;
    project.calculate(edi::DueEstimates::Defer);
    const double after_neither = residual_sum(bank.data.value());
    REQUIRE_MESSAGE((after_neither > 0.0 && after_first / after_neither == doctest::Approx(1.0199)),
                    "The first tie independently costs just under 2 percent");
    REQUIRE_MESSAGE(after_both > 1.02 * after_neither, "Both ties together must exceed the allowance");

    edi::FitSequenceOptions options;
    options.shown = true;
    options.subset = {path_of(project, first), path_of(project, second_scale), path_of(project, bank.background[7]->intensity)};
    edi::FitSequenceRun run(project, options);
    run.begin();
    const auto listed = run.next_inputs();
    REQUIRE(listed.has_value());
    CHECK(run.report().relations_added.empty());
    check_unchecked(run, *listed, options.subset[0], entered, "ceb6_55_360", bank.name.value(), "ceb6");
    check_unchecked(run, *listed, options.subset[1], entered, "second", bank.name.value(), "ceb6");
    run.run_fit(project);
    const auto& report = run.finish(project);
    REQUIRE_MESSAGE((report.status == "completed" && report.result), report.status << ": " << report.reason);
    CHECK_MESSAGE(report.relations_added.size() == 1, "Only the first checked relation survives");
    CHECK_MESSAGE(first.value.get() == doctest::Approx(tied), "The first accepted relation is kept");
    CHECK_MESSAGE(second_scale.value.get() == entered, "The rejected second scale stays at its opening value");
    CHECK_MESSAGE(std::ranges::any_of(report.scale_warnings, [&](const auto& warning) {
        return warning.find("second") != std::string::npos && warning.find(bank.name.value()) != std::string::npos &&
               warning.find("2 %") != std::string::npos;
    }), "The refusal names the rejected phase, its dataset and the failed limit");
}

TEST_CASE("Magnetic scale checks use the per-point rounding allowance when the opening residual is zero") {
    for (const double multiple : {0.9, 1.1}) {
        CAPTURE(multiple);
        auto project = ceb6_with_parent();
        auto& bank = project.experiment();
        auto& scale = scale_of(bank, "ceb6_55_360");
        const double tied = tied_scale(*project.structures.front(), *project.structures.back(), scale_of(bank, "ceb6").value.get());
        scale.value = tied;
        observed_profile(project);
        const double probe_difference = tied * 0.01;
        scale.value = tied + probe_difference;
        project.calculate(edi::DueEstimates::Defer);
        const auto& pattern = bank.data.value();
        const auto points = std::ranges::count(pattern.calc_status.values(), std::string("incl"));
        const double probe_sum = residual_sum(pattern);
        REQUIRE_MESSAGE((points > 0 && probe_sum > 0.0), "The observations tell the scale through the magnetic peaks");
        const double allowance = 1e-9 * static_cast<double>(points);
        const double entered = tied + probe_difference * std::sqrt(multiple * allowance / probe_sum);
        scale.value = entered;
        observed_profile(project);
        scale.value = tied;
        project.calculate(edi::DueEstimates::Defer);
        CHECK_MESSAGE(residual_sum(pattern) / allowance == doctest::Approx(multiple).epsilon(0.001),
                      "The independently calculated tied residual falls on the intended side of the rounding allowance");
        scale.value = entered;
        const auto before = edi::project_edi_files(project);
        edi::FitSequenceOptions options;
        options.shown = true;
        options.subset = {path_of(project, scale), path_of(project, bank.background[7]->intensity)};
        edi::FitSequenceRun run(project, options);
        run.begin();
        const auto listed = run.next_inputs();
        REQUIRE(listed.has_value());
        check_unchecked(run, *listed, options.subset.front(), entered, "ceb6_55_360", bank.name.value(), "ceb6");
        const auto checked = check_first_fit(run, project);
        const auto& prepared_scale = scale_of(checked.project->experiment(), "ceb6_55_360");
        if (multiple < 1.0) {
            CHECK_MESSAGE(checked.report.relations_added.size() == 1, "The rounding allowance admits this tie before the solver");
            CHECK(prepared_scale.value.get() == doctest::Approx(tied));
            CHECK(prepared_scale.dependence == edi::Dependence::Constrained);
        } else {
            CHECK_MESSAGE((checked.report.relations_added.empty() && prepared_scale.value.get() == entered),
                          "A rise over the allowance refuses the tie and keeps the entered scale");
            CHECK(std::ranges::any_of(checked.report.held, [&](const auto& row) {
                return row.path == options.subset.front() && row.rule == "structure.scale:magnetic_scale_relation_dearer";
            }));
        }
        CHECK(edi::project_edi_files(project) == before);
    }
}

TEST_CASE("First Fit holds a magnetic scale whose tie would worsen the pattern") {
    auto project = ceb6_with_parent();
    auto& bank = project.experiment();
    auto& scale = scale_of(bank, "ceb6_55_360");
    const double tied = tied_scale(*project.structures.front(), *project.structures.back(), scale_of(bank, "ceb6").value.get());
    const double entered = tied * 4.0;
    scale.value = entered;
    observed_profile(project);
    auto& knot = bank.background[7]->intensity;
    knot.value = knot.value.get() + 0.1;
    auto& held_knot = bank.background[8]->intensity;
    held_knot.value = held_knot.value.get() - 0.1;
    project.calculate(edi::DueEstimates::Defer);
    const double opening = residual_sum(bank.data.value());
    auto tied_copy = project;
    scale_of(tied_copy.experiment(), "ceb6_55_360").value = tied;
    tied_copy.calculate(edi::DueEstimates::Defer);
    const double proposed = residual_sum(tied_copy.experiment().data.value());
    REQUIRE_MESSAGE((opening > 0.0 && proposed > 1.02 * opening),
                    "The independently calculated tied residual exceeds the opening allowance");

    const auto path = path_of(project, scale);
    edi::FitSequenceOptions options;
    options.shown = true;
    options.subset = {path, path_of(project, knot)};
    edi::FitSequenceRun run(project, options);
    run.begin();
    const auto listed = run.next_inputs();
    REQUIRE(listed.has_value());
    check_unchecked(run, *listed, path, entered, "ceb6_55_360", bank.name.value(), "ceb6");
    CHECK(run.report().relations_added.empty());
    CHECK(run.report().scale_warnings.empty());
    bool inspected = false;
    edi::FitSequenceCallbacks callbacks;
    callbacks.on_counts = [&](const edi::FitSequenceCounts&) {
        const auto inputs = run.next_inputs();
        REQUIRE(inputs.has_value());
        CHECK(!inputs->free.contains(path));
        CHECK(scale_of(inputs->project->experiment(), "ceb6_55_360").value.get() == entered);
        inspected = true;
    };
    run.run_fit(project, callbacks);
    REQUIRE(inspected);
    const auto& report = run.finish(project);
    REQUIRE_MESSAGE((report.status == "completed" && report.result), report.status << ": " << report.reason);
    CHECK(report.relations_added.empty());
    CHECK(scale.value.get() == entered);
    CHECK_MESSAGE(std::ranges::any_of(report.held, [&](const auto& held) {
        return held.path == path && held.rule.ends_with("_dearer") && held.value == entered;
    }), "The reported hold records the opening value and the rejected tie");
    const std::string warning = "The scale of ceb6_55_360 in " + std::string(bank.name.value()) +
        " does not follow its nuclear phase: " + std::string(bank.name.value()) + " would fit more than 2 % worse.";
    CHECK(std::ranges::find(report.scale_warnings, warning) != report.scale_warnings.end());
}

TEST_CASE("Show actions refuses a run whose only selected scales would be tied") {
    auto project = ceb6_with_parent();
    auto& bank = project.experiment();
    auto& scale = scale_of(bank, "ceb6_55_360");
    const double tied = tied_scale(*project.structures.front(), *project.structures.back(), scale_of(bank, "ceb6").value.get());
    auto& second_scale = add_second_ceb6_link(project);
    scale.value = second_scale.value = tied;
    observed_profile(project);
    const double entered = tied / 3.0;
    scale.value = second_scale.value = entered;
    scale.free = second_scale.free = true;
    const auto before = edi::project_edi_files(project);
    edi::FitSequenceOptions options;
    options.shown = true;
    const auto calculations = edi::engine_calculations().load();
    edi::FitSequenceRun run(project, options);
    run.begin();
    REQUIRE(run.finished());
    CHECK(!run.next_inputs().has_value());
    const auto& report = run.report();
    CHECK(report.status == "refused");
    CHECK(report.reason == "no_eligible_parameter");
    CHECK(report.relations_added.empty());
    CHECK(!report.result);
    CHECK(report.stages.empty());
    for (const auto* follower : {&scale, &second_scale}) {
        const auto path = path_of(project, *follower);
        CHECK(std::ranges::any_of(report.held, [&](const auto& held) {
            return held.path == path && held.rule == "structure.scale:magnetic_scale_relation_alone" &&
                   held.value == entered;
        }));
    }
    run.begin();
    CHECK(!run.next_inputs().has_value());
    CHECK(edi::project_edi_files(project) == before);
    CHECK(edi::engine_calculations().load() == calculations);
}

TEST_CASE("A shown First Fit preserves the engine refusal and gives the opening project back") {
    auto project = nio_with_parent();
    project.experiment().name = "east";
    auto west = std::make_shared<edi::BraggPdExperiment>(project.experiment());
    west->name = "broken_west";
    project.experiments.push_back(west);
    project.fitting_mode = "joint";
    const double tied = tied_scale(*project.structures.back(), *project.structures.front(), 6.4);
    scale_of(project.experiment(), "nio").value = scale_of(*west, "nio").value = tied;
    observed_profile(project);
    west->peak.broad_gauss_u->value = 0.0;
    west->peak.broad_gauss_v->value = 0.0;
    west->peak.broad_gauss_w->value = -10.0;
    project = reopen_fixture(project);
    REQUIRE_MESSAGE(project.experiments.size() == 2, "The rejected bank still opens alongside the sound bank");
    auto& east = *project.experiments[0];
    auto& reopened_west = *project.experiments[1];
    REQUIRE_MESSAGE((east.name.value() == "east" && reopened_west.name.value() == "broken_west"),
                    "Both reopened banks keep their names and order");
    REQUIRE_MESSAGE(!east.background.empty(), "The sound bank supplies a background term for the joint first fit");
    const auto before = edi::project_edi_files(project);
    edi::FitSequenceOptions options;
    options.shown = true;
    options.subset = {path_of(project, scale_of(east, "nio")), path_of(project, scale_of(reopened_west, "nio")),
                      path_of(project, east.background.front()->intensity)};
    edi::FitSequenceRun run(project, options);
    run.begin();
    const auto listed = run.next_inputs();
    REQUIRE(listed.has_value());
    check_unchecked(run, *listed, options.subset[0], scale_of(east, "nio").value.get(), "nio", "east", "parent");
    check_unchecked(run, *listed, options.subset[1], scale_of(reopened_west, "nio").value.get(), "nio", "broken_west", "parent");
    unsigned kept = 0;
    bool started = false;
    edi::FitSequenceCallbacks callbacks;
    callbacks.on_kept = [&](const edi::Project&) { ++kept; };
    callbacks.on_counts = [&](const edi::FitSequenceCounts&) {
        if (started) return;
        started = true;
        const auto inputs = run.next_inputs();
        REQUIRE(inputs.has_value());
        CHECK(scale_of(*inputs->project->experiments[0], "nio").dependence == edi::Dependence::Constrained);
        CHECK(scale_of(*inputs->project->experiments[1], "nio").dependence == edi::Dependence::Independent);
        CHECK(std::ranges::any_of(run.report().held, [&](const auto& held) {
            return held.path == options.subset[1] && held.rule == "structure.scale:magnetic_scale_relation_unknown";
        }));
    };
    run.run_fit(project, callbacks);
    REQUIRE(started);
    const auto& report = run.finish(project, callbacks);
    CAPTURE(report.reason);
    CHECK(report.status == "refused");
    CHECK(report.reason.starts_with("engine_refusal: "));
    CHECK(report.reason.find("Gaussian width") != std::string::npos);
    CHECK(report.project_restored);
    CHECK(report.relations_added.empty());
    CHECK(!report.result);
    CHECK(!run.trial());
    CHECK(kept == 0);
    CHECK(!std::isfinite(report.reduced_chi_square_start));
    CHECK(edi::project_edi_files(project) == before);

    e04_t9::OwnerQueue queue;
    edi::work::Worker worker([&](auto delivery) { queue.post(std::move(delivery)); });
    edi::FitJob job(project, worker, {});
    REQUIRE(job.begin_sequence(options));
    REQUIRE(job.sequence_inputs().has_value());
    while (!job.sequence_finished()) {
        bool ended = false;
        REQUIRE(job.start_sequence_fit([&](const std::vector<edi::FitSequenceStageOutcome>&) { ended = true; }));
        while (!ended) queue.one();
        CHECK(!job.show_sequence_stage());
        CHECK(!job.sequence_shown());
        CHECK(edi::project_edi_files(project) == before);
    }
    REQUIRE(job.sequence_report());
    CHECK(job.sequence_report()->reason == report.reason);
    CHECK(job.sequence_report()->relations_added.empty());
}

TEST_CASE("A refused final pattern calculation gives back a shown fit with its own reason") {
    auto project = ceb6_with_parent();
    project.experiment().name = "measured";
    constant_background(project.experiment(), 5.0);
    // A small residual gives the synthetic fit a positive uncertainty before the rollback is tested.
    observed_profile(project, 0.01);
    auto outside = std::make_shared<edi::BraggPdExperiment>(project.experiment());
    outside->name = "outside";
    outside->peak.broad_gauss_u->value = 0.0;
    outside->peak.broad_gauss_v->value = 0.0;
    outside->peak.broad_gauss_w->value = -10.0;
    project.experiments.push_back(outside);
    project.fitting_mode = "joint";
    project = reopen_fixture(project);
    REQUIRE_MESSAGE(project.experiments.size() == 2, "The out-of-scope bank survives a save and reopen");
    REQUIRE_MESSAGE((project.experiment().name.value() == "measured" &&
                     project.experiments[1]->name.value() == "outside" &&
                     project.experiments[1]->data.has_value()),
                    "Both reopened banks have their data and their authored order");
    auto& terms = project.experiment().background_terms;
    REQUIRE_MESSAGE(terms.size() == 1, "The reopened measured bank retains its constant background");
    auto& scale = scale_of(project.experiment(), "ceb6");
    const double observed_scale = scale.value.get();
    const double entered = 0.9 * observed_scale;
    scale.value = entered;
    edi::FitSequenceOptions options;
    options.shown = true;
    options.experiments = {"measured"};
    options.subset = {path_of(project, scale)};
    const auto before = edi::project_edi_files(project);

    auto solver_only = project;
    const auto fitted = edi::run_fit_sequence(solver_only, options);
    REQUIRE_MESSAGE((fitted.status == "completed" && fitted.result), fitted.status << ": " << fitted.reason);
    CHECK(fitted.n_free == 1);
    const double fitted_scale = scale_of(solver_only.experiment(), "ceb6").value.get();
    REQUIRE_MESSAGE(std::abs(fitted_scale - observed_scale) < std::abs(entered - observed_scale),
                    "The measured bank's fit moves its nuclear scale toward the observations");
    std::string calculation_reason;
    try {
        solver_only.calculate(edi::DueEstimates::Defer);
    } catch (const std::exception& error) {
        calculation_reason = error.what();
    }
    REQUIRE_MESSAGE(calculation_reason.find("Gaussian width") != std::string::npos,
                    "The full pattern calculation reaches the reopened out-of-scope bank: " << calculation_reason);

    e04_t9::OwnerQueue queue;
    edi::work::Worker worker([&](auto delivery) { queue.post(std::move(delivery)); });
    std::optional<edi::FitReport> completion;
    edi::FitJob::Hooks hooks;
    hooks.finished = [&](const edi::FitReport& ended) { completion = ended; };
    edi::FitJob job(project, worker, std::move(hooks));
    REQUIRE(job.begin_sequence(options));
    std::string pattern_refusal;
    while (!job.sequence_finished()) {
        REQUIRE(job.sequence_inputs().has_value());
        bool ended = false;
        REQUIRE(job.start_sequence_fit([&](const std::vector<edi::FitSequenceStageOutcome>& outcomes) {
            const auto failure = std::ranges::find(outcomes, std::string("error"), &edi::FitSequenceStageOutcome::status);
            if (failure != outcomes.end()) pattern_refusal = failure->reason;
            ended = true;
        }));
        while (!ended) queue.one();
    }
    REQUIRE_MESSAGE(pattern_refusal == "internal_error: " + calculation_reason,
                    "The kept trial's final pattern reports the out-of-scope bank's width failure: " << pattern_refusal);
    check_given_back(job);
    CHECK(edi::project_edi_files(project) == before);
    REQUIRE(job.finish_sequence());
    while (!completion) queue.one();
    REQUIRE(completion->sequence);
    CHECK(completion->status == edi::FitStatus::ERROR);
    CHECK(!completion->adopted());
    CHECK(!completion->result);
    CHECK(completion->sequence->status == "refused");
    CHECK(completion->sequence->reason == pattern_refusal);
    CHECK(completion->sequence->project_restored);
    CHECK(edi::project_edi_files(project) == before);
}

TEST_CASE("Stopping during the magnetic scale check leaves the opening project intact") {
    std::size_t banks = 1;
    SUBCASE("Stop during the only dataset's check") {}
    SUBCASE("Stop after the first dataset and before the second") { banks = 2; }
    auto project = ceb6_with_parent();
    constant_background(project.experiment(), 5.0);
    if (banks == 2) {
        auto second = std::make_shared<edi::BraggPdExperiment>(project.experiment());
        second->name = "second";
        project.experiments.push_back(second);
        project.fitting_mode = "joint";
    }
    project = reopen_fixture(project);
    REQUIRE_MESSAGE(project.experiments.size() == banks, "All Stop fixture banks survive a save and reopen");
    for (auto& bank : project.experiments) {
        const double nuclear = scale_of(*bank, "ceb6").value.get();
        scale_of(*bank, "ceb6_55_360").value = tied_scale(*project.structures.front(), *project.structures.back(), nuclear);
    }
    // A small residual gives the synthetic fit a positive uncertainty before the rollback is tested.
    observed_profile(project, 0.01);
    edi::FitSequenceOptions options;
    options.shown = true;
    for (auto& bank : project.experiments) {
        auto& scale = scale_of(*bank, "ceb6_55_360");
        scale.value = scale.value.get() / 3.0;
        scale.free = true;
        scale.uncertainty = edi::Uncertainty::known(0.004);
        options.subset.push_back(path_of(project, scale));
    }
    REQUIRE_MESSAGE(project.experiment().background_terms.size() == 1,
                    "The reopened Stop fixture retains its constant background");
    auto& nuclear = scale_of(project.experiment(), "ceb6");
    const double observed_scale = nuclear.value.get();
    const double entered = 0.9 * observed_scale;
    nuclear.value = entered;
    options.subset.push_back(path_of(project, nuclear));
    auto stopped = project;
    const auto before = edi::project_edi_files(stopped);
    const auto unstopped = edi::run_fit_sequence(project, options);
    REQUIRE_MESSAGE((unstopped.relations_added.size() == banks && unstopped.result),
                    "Without Stop these data approve every tie and fit: " << unstopped.status << ": " << unstopped.reason);
    REQUIRE_MESSAGE(unstopped.n_free == 1, "The unstopped fit keeps one independent scale");
    const double fitted_scale = scale_of(project.experiment(), "ceb6").value.get();
    REQUIRE_MESSAGE(std::abs(fitted_scale - observed_scale) < std::abs(entered - observed_scale),
                    "The fitted nuclear scale moves toward the scale used to make the observations");
    const auto calculations = edi::engine_calculations().load();
    edi::FitSequenceRun run(stopped, options);
    run.begin();
    const auto listed = run.next_inputs();
    REQUIRE(listed.has_value());
    for (std::size_t i = 0; i < banks; ++i) {
        auto& bank = *stopped.experiments[i];
        check_unchecked(run, *listed, options.subset[i], scale_of(bank, "ceb6_55_360").value.get(),
                        "ceb6_55_360", bank.name.value(), "ceb6");
    }
    REQUIRE(edi::engine_calculations().load() == calculations);
    edi::FitSequenceCallbacks callbacks;
    callbacks.should_cancel = [&] { return edi::engine_calculations().load() > calculations; };
    callbacks.on_start = [](const edi::FitPreamble&) { FAIL("Stop must precede any solver call"); };
    run.run_fit(stopped, callbacks);
    const auto& report = run.finish(stopped, callbacks);
    CHECK_MESSAGE(edi::engine_calculations().load() - calculations == 1,
                  "Stop is observed after the first check, before any second bank's calculation");
    CHECK_MESSAGE((report.status == "cancelled" && report.project_restored && report.relations_added.empty()),
                  "A stopped check publishes neither a fit nor its relation");
    CHECK_MESSAGE(edi::project_edi_files(stopped) == before,
                  "Stop preserves all values, uncertainties, flags and relation declarations");
}

TEST_CASE("A magnetic scale named by slot ID can drive a background without being tied") {
    auto project = ceb6_with_parent();
    auto& bank = project.experiment();
    auto& scale = scale_of(bank, "ceb6_55_360");
    auto& knot = bank.background[7]->intensity;
    const auto slot = [&] {
        const auto slots = edi::named_slots(project);
        const auto found = std::ranges::find(slots, &scale, &edi::NamedSlot::parameter);
        REQUIRE(found != slots.end());
        return *found;
    }();
    REQUIRE(!slot.id.empty());
    REQUIRE(slot.id != slot.unique_name);
    REQUIRE(edi::ActiveView(project).resolve(slot.id) == &scale);
    const auto scale_path = path_of(project, scale);
    const auto knot_path = path_of(project, knot);
    const double tied = tied_scale(*project.structures.front(), *project.structures.back(), scale_of(bank, "ceb6").value.get());
    // The calculated observations would accept a tie. The user relation takes precedence even then.
    scale.value = tied;
    edi::assistant::detail::prepare_relation_append(project, {{"mag_scale", scale_path}, {"driven_knot", knot_path}},
        {{"my_background", "driven_knot = 80 + mag_scale", true}})();
    auto& alias = *project.aliases.front();
    REQUIRE(alias.id.value() == "mag_scale");
    alias.parameter_unique_name = slot.id;
    edi::complete_relations(project);
    REQUIRE(knot.dependence == edi::Dependence::Constrained);
    REQUIRE(knot.value.get() == doctest::Approx(80.0 + tied));
    observed_profile(project);
    auto& free_knot = bank.background[8]->intensity;
    free_knot.value = free_knot.value.get() + 0.05;
    edi::FitSequenceOptions options;
    options.shown = true;
    options.subset = {scale_path, path_of(project, free_knot)};
    edi::FitSequenceRun run(project, options);
    const auto calculations = edi::engine_calculations().load();
    run.begin();
    const auto listed = run.next_inputs();
    REQUIRE(listed.has_value());
    CHECK(edi::engine_calculations().load() == calculations);
    CHECK(run.report().relations_added.empty());
    CHECK(std::ranges::none_of(run.plan().held, [&](const auto& row) {
        return row.path == scale_path && row.rule == "structure.scale:magnetic_scale_relation_unchecked";
    }));
    run.run_fit(project);
    const auto& report = run.finish(project);
    REQUIRE_MESSAGE((report.status == "completed" && report.result), report.status << ": " << report.reason);
    CHECK(report.relations_added.empty());
    CHECK(scale.dependence == edi::Dependence::Independent);
    REQUIRE(project.constraints.size() == 1);
    CHECK(project.constraints.front()->expression.value() == "driven_knot = 80 + mag_scale");
    CHECK(project.aliases.front()->parameter_unique_name.value() == slot.id);
    CHECK(knot.value.get() == doctest::Approx(80.0 + scale.value.get()));
}

TEST_CASE("A tied fit reports the opening residual with the degrees of freedom of the result it kept") {
    auto project = ceb6_with_parent();
    auto& bank = project.experiment();
    auto& follower = scale_of(bank, "ceb6_55_360");
    auto& leader = scale_of(bank, "ceb6");
    auto& background = bank.background[7]->intensity;
    follower.value = tied_scale(*project.structures.front(), *project.structures.back(), leader.value.get());
    observed_profile(project);
    leader.value = 0.9 * leader.value.get();
    follower.value = 0.9 * follower.value.get();
    background.value = background.value.get() + 0.2;
    project.calculate(edi::DueEstimates::Defer);
    const auto& pattern = bank.data.value();
    const double opening = residual_sum(pattern);
    const auto observations = static_cast<std::size_t>(std::ranges::count(pattern.calc_status.values(), std::string("incl")));
    REQUIRE_MESSAGE((opening > 0.0 && observations > 2), "The residual and the number of included observations come from the opening profile");
    edi::FitSequenceOptions options;
    options.subset = {path_of(project, follower), path_of(project, leader), path_of(project, background)};
    std::size_t first_free = 0;
    int active_free = 0, refused = 0;
    edi::FitSequenceCallbacks callbacks;
    callbacks.on_start = [&](const edi::FitPreamble& preamble) { first_free = preamble.n_free; };
    callbacks.on_counts = [&](const edi::FitSequenceCounts& counts) { active_free = counts.free; };
    callbacks.on_iteration = [&](const edi::IterationRecord&) {
        if (active_free < 2) return;
        ++refused;
        throw std::runtime_error("The test refuses the combined directions so one group can be kept");
    };
    const auto report = edi::run_fit_sequence(project, options, callbacks);
    REQUIRE_MESSAGE((report.status == "completed" && report.result), report.status << ": " << report.reason);
    REQUIRE_MESSAGE((first_free == 2 && refused > 0 && report.n_free == 1),
                    "The first solver attempt varies two terms but only a one-term group is kept");
    REQUIRE_MESSAGE((report.start_as_opened && report.relations_added.size() == 1 && report.n_points == observations),
                    "The tied result compares with the same observations before the tie");
    CHECK_MESSAGE(report.reduced_chi_square_start == doctest::Approx(opening / static_cast<double>(observations - 1)),
                  "The opening sum is divided by the kept, rather than the attempted, degrees of freedom");
}

TEST_CASE("A tied fit explains an estimated background when it changes the opening comparison") {
    for (const auto [entered_points, give_back] : {std::pair{0u, false}, {1u, false}, {1u, true}}) {
        CAPTURE(entered_points);
        CAPTURE(give_back);
        auto project = ceb6_with_parent();
        auto& bank = project.experiment();
        auto& leader = scale_of(bank, "ceb6");
        auto& follower = scale_of(bank, "ceb6_55_360");
        const double measured_leader = leader.value.get();
        follower.value = tied_scale(*project.structures.front(), *project.structures.back(), measured_leader);
        observed_profile(project);
        while (bank.background.size() > entered_points) bank.background.erase_at(bank.background.size() - 1);
        leader.value = 0.9 * measured_leader;
        follower.value = tied_scale(*project.structures.front(), *project.structures.back(), leader.value.get());
        project.calculate(edi::DueEstimates::Defer);
        const double opened_sum = residual_sum(bank.data.value());
        REQUIRE(bank.background.size() == entered_points);
        edi::FitSequenceOptions options;
        options.subset = {path_of(project, follower), path_of(project, leader)};
        auto with_estimate = project;
        auto& estimated_bank = with_estimate.experiment();
        const auto settings = edi::background_estimate_options(estimated_bank);
        const auto estimate = edi::estimate_background(estimated_bank, settings);
        edi::apply_background_estimate(estimated_bank, estimate, settings);
        with_estimate.calculate(edi::DueEstimates::Defer);
        const double estimated_sum = residual_sum(estimated_bank.data.value());
        const auto before = edi::project_edi_files(project);
        if (give_back) {
            options.shown = true;
            edi::FitSequenceRun run(project, options);
            run.begin();
            const auto next = run.next_inputs();
            REQUIRE(next.has_value());
            REQUIRE(next->project->experiment().background.size() > entered_points);
            edi::FitSequenceCallbacks callbacks;
            callbacks.on_iteration = [](const edi::IterationRecord&) { throw std::runtime_error("background fit refused"); };
            run.run_fit(project, callbacks);
            const auto& report = run.finish(project, callbacks);
            CHECK(report.status == "refused");
            CHECK(report.reason == "engine_refusal: background fit refused");
            CHECK(report.project_restored);
            CHECK(report.background_note.empty());
            CHECK(!std::isfinite(report.reduced_chi_square_start));
            const auto text = edi::fit_sequence_report_text(report);
            CHECK(text.find("was estimated first") == std::string::npos);
            CHECK(text.find("an estimated one took its place") == std::string::npos);
            CHECK(text.find("Reduced chi-square at the start") == std::string::npos);
            CHECK(edi::project_edi_files(project) == before);
            continue;
        }
        const auto report = edi::run_fit_sequence(project, options);
        REQUIRE_MESSAGE((report.status == "completed" && report.result && report.start_as_opened),
                        report.status << ": " << report.reason);
        REQUIRE_MESSAGE(bank.background.size() > entered_points, "Auto fit estimated the background knots");
        REQUIRE_MESSAGE(report.n_points > report.n_free, "There are observations for an opening reduced chi-square");
        const double dof = static_cast<double>(report.n_points - report.n_free);
        const std::string notice = (entered_points == 0
            ? std::string("The project had no background: it was estimated first.")
            : "The background had a single point: an estimated one took its place.") +
            " The reduced chi-square at the start is with the estimated background.";
        CHECK(report.background_note == notice);
        CHECK(report.reduced_chi_square_start == doctest::Approx(estimated_sum / dof));
        CHECK(report.reduced_chi_square_start != doctest::Approx(opened_sum / dof));
        const auto reported = std::ranges::find(report.hints, notice);
        CHECK(reported != report.hints.end());
        CHECK(edi::fit_sequence_report_text(report).find(notice) != std::string::npos);
        std::cout << "CeB6 opening reduced chi-square " << opened_sum / dof << ", after estimation "
                  << report.reduced_chi_square_start << ". "
                  << (reported == report.hints.end() ? "Estimate notice missing." : *reported) << '\n';
    }
}
