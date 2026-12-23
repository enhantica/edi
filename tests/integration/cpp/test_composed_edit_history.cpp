// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "edi/data_source.hpp"
#include "edi/edit.hpp"
#include "edi/history.hpp"
#include "edi/io.hpp"

namespace {

edi::History record(edi::Project& project, const edi::Edit& edit) {
    const auto before = edi::capture(project, edit.footprint());
    edit();
    edi::History history;
    edi::History::Step step;
    step.changes = edi::changed_slots(before, edi::capture(project, edit.footprint()));
    step.folder = edi::link_folder(project);
    history.commit(std::move(step));
    return history;
}

void undo(edi::Project& project, edi::History& history) {
    if (const auto* step = history.next_undo()) {
        edi::restore_slots(project, step->changes, edi::Side::Before, step->folder);
        history.undone(step->id);
    }
}

void redo(edi::Project& project, edi::History& history) {
    const auto* step = history.next_redo();
    REQUIRE_MESSAGE(step != nullptr, "Undo makes the combined action available for one Redo");
    edi::restore_slots(project, step->changes, edi::Side::After, step->folder);
    history.redone(step->id);
}

}  // namespace

TEST_CASE("Undo and Redo loading a measured pattern with a common scale") {
    const auto input = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() /
                       "fixtures/e04_t1/editable-project";
    auto project = edi::load_project(input.string());
    // The Text fixture declares La alone. This measured pattern needs the built-in
    // neutron table for all four elements before a common scale can be estimated.
    project.structure().scattering_lengths_fm = edi::Edit::Lengths{};
    auto measured = project.experiment();
    measured.name = "measured";
    const auto measured_columns = edi::columns_digest(edi::measured_columns(measured));
    REQUIRE_MESSAGE((measured.data && !measured.data->intensity_meas.get().empty()),
                    "The replacement contains real measured intensities");
    project.experiment() = edi::without_columns(project.experiment());
    project.experiment().calculation_only = true;
    project.experiment().name = "simulation";
    const std::vector<double> grid{10.0, 10.5, 11.0};
    project.experiment().data.emplace().two_theta = grid;
    const auto original_scale = project.experiment().linked_structure().scale.value.get();
    const auto original = edi::capture(project, edi::Footprint::loaded());

    const auto scaled = std::make_shared<edi::CommonScaleOutcome>();
    auto load = edi::Edit::load_data(project, project.experiment(), std::move(measured));
    auto history = record(
        project, edi::Edit::rescaled(project, project.experiment(), std::move(load), scaled));
    CHECK_MESSAGE(project.experiment().name.value() == "measured",
                  "Loading takes the measured experiment's name");
    CHECK_MESSAGE(
        edi::columns_digest(edi::measured_columns(project.experiment())) == measured_columns,
        "Loading installs the measured axis, intensities and uncertainties");
    REQUIRE_MESSAGE(scaled->applied, "The loaded pattern admits a common scale estimate");
    const auto edited_scale = project.experiment().linked_structure().scale.value.get();
    REQUIRE_MESSAGE(edited_scale != original_scale,
                    "The measured pattern triggers a material change to the phase scale");
    const auto edited = edi::capture(project, edi::Footprint::loaded());

    undo(project, history);
    const auto& restored = project.experiment();
    const auto& restored_data = restored.data;
    CHECK_MESSAGE(restored.name.value() == "simulation",
                  "Undo restores the experiment's name before the load");
    CHECK_MESSAGE(
        (restored.calculation_only && restored_data && restored_data->two_theta.get() == grid &&
         restored_data->intensity_meas.get().empty()),
        "Undo removes measured data and restores the calculation-only grid");
    CHECK_MESSAGE(restored.linked_structure().scale.value.get() == original_scale,
                  "Undo also restores the phase scale from before the load");
    CHECK_MESSAGE(
        edi::changed_slots(original, edi::capture(project, edi::Footprint::loaded())).empty(),
        "Undo restores every project value that the load and estimate changed");

    redo(project, history);
    CHECK_MESSAGE(
        edi::changed_slots(edited, edi::capture(project, edi::Footprint::loaded())).empty(),
        "Redo restores the loaded pattern and its new phase scale together");
}

TEST_CASE("Undo and Redo entering Manual magnetic reflection mode") {
    edi::Project project;
    project.structure().name = "phase";
    auto& phase = project.experiment().linked_structure();
    phase.structure_id = "phase";
    const double starting_limit = 2.75;
    auto history = record(
        project,
        edi::Edit::then(edi::Edit::assign(phase.magnetic_d_min, std::optional{starting_limit}),
                        edi::Edit::assign(phase.magnetic_d_min_mode, std::string("manual"))));

    const auto check_limit = [&](const char* mode, std::optional<double> limit,
                                 const char* requirement) {
        const auto& current = project.experiment().linked_structure();
        CHECK_MESSAGE(
            (current.magnetic_d_min_mode.value() == mode && current.magnetic_d_min.get() == limit),
            "The magnetic mode and cutoff must change together", requirement);
    };
    check_limit("manual", starting_limit, "Entering Manual records the starting d-spacing");
    undo(project, history);
    check_limit("auto", std::nullopt, "Undo restores Auto and removes the inserted cutoff");
    redo(project, history);
    check_limit("manual", starting_limit, "Redo enters Manual with the same starting cutoff");
}
