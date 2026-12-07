// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

#include "edi/edit.hpp"
#include "edi/io.hpp"
#include "edi/symmetry.hpp"

namespace {

constexpr std::array families{"displacive", "occupancy", "strain"};
constexpr auto print_half_step = 5e-6;
const auto fixtures = std::filesystem::path(__FILE__).parent_path() / "../../fixtures";

struct Scratch {
    std::filesystem::path root =
        std::filesystem::temp_directory_path() /
        ("edi-mode-parent-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Scratch() { std::filesystem::create_directory(root); }
    ~Scratch() { std::filesystem::remove_all(root); }
};

std::string read(const std::filesystem::path& path) {
    std::ifstream stream(path);
    REQUIRE_MESSAGE(stream.good(), "The independent CoSiO input exists");
    return {std::istreambuf_iterator<char>{stream}, {}};
}

edi::Project measured_child(const Scratch& scratch,
                            const std::string& capture = "cosio-isodistort-child.cif") {
    const auto source = fixtures / "symmetry_mode_fitting" / capture;
    const auto input = scratch.root / "input";
    std::filesystem::create_directories(input / "structures");
    std::filesystem::create_directories(input / "experiments");
    std::ofstream(input / "project.edi") << "_edi.schema_version 3\n_metadata.name CoSiO\n";
    std::ofstream(input / "structures/child.edi")
        << read(source)
        << "\n_parent_space_group.name_H-M_alt 'Pnma'\n"
           "_parent_space_group.IT_number 62\n"
           "_parent_space_group.child_transform_Pp_abc 'a,b,c;0,0,0'\n"
           "loop_\n_parent_propagation_vector.id\n"
           "_parent_propagation_vector.kxkykz\n1 0,0,0\n";
    std::string bank = read(fixtures / "magnetic_pnma/experiment.edi");
    const auto link = bank.find("\ncosio ");
    REQUIRE_MESSAGE(link != std::string::npos, "The captured D20 experiment links the CoSiO sample");
    bank.replace(link + 1, 5, "isodistort-output");
    std::ofstream(input / "experiments/d20.edi") << bank;
    return edi::load_project(input.string());
}

edi::Structure parent() {
    auto result =
        edi::load_structure_file((fixtures / "magnetic_pnma/nuclear.edi").string());
    result.name = "reference-parent";
    return result;
}

edi::AtomSite& site(edi::Structure& structure, const std::string& id) {
    const auto found = std::ranges::find_if(
        structure.atom_sites, [&](const auto& row) { return row->id.value() == id; });
    REQUIRE_MESSAGE(found != structure.atom_sites.end(), "The independent site ID is present");
    return **found;
}

edi::Structure alternate() {
    auto result = parent();
    result.name = "alternate-parent";
    result.cell.length_a.value = 10.321064;
    site(result, "Co2_1").fract_x.value = 0.2819;
    site(result, "O1_1").occupancy.value = 0.99;
    return result;
}

edi::Parameter& amplitude(edi::Structure& structure, const std::string& id) {
    const auto found = std::ranges::find_if(
        structure.mode_amplitudes, [&](const auto& row) { return row->id.value() == id; });
    REQUIRE_MESSAGE(found != structure.mode_amplitudes.end(),
                    "The published basis supplies the specified numbered amplitude");
    return (*found)->value;
}

auto values(const edi::Parameter& parameter) {
    return std::tuple{parameter.value.get(), parameter.free.get(), parameter.uncertainty.get()};
}

auto starts(const edi::Parameter& parameter) {
    return std::pair{parameter.start_value.get(), parameter.start_uncertainty.get()};
}

auto state(const edi::Structure& structure) {
    using ParameterState = decltype(values(edi::Parameter{}));
    std::vector<std::tuple<std::string, ParameterState, decltype(starts(edi::Parameter{}))>> rows;
    for (const auto& row : structure.mode_amplitudes) {
        rows.emplace_back(row->id.value(), values(row->value), starts(row->value));
    }
    return std::tuple{rows, structure.magnetic->kept_iso, structure.mode_parents};
}

auto geometry(const edi::Structure& structure) {
    std::vector<double> coordinates{structure.cell.length_a.value.get(),
                                    structure.cell.length_b.value.get(),
                                    structure.cell.length_c.value.get(),
                                    structure.cell.angle_alpha.value.get(),
                                    structure.cell.angle_beta.value.get(),
                                    structure.cell.angle_gamma.value.get()};
    for (const auto& atom : structure.atom_sites) {
        coordinates.insert(coordinates.end(),
                           {atom->fract_x.value.get(), atom->fract_y.value.get(),
                            atom->fract_z.value.get(), atom->occupancy.value.get()});
    }
    return coordinates;
}

void check_geometry(const edi::Structure& structure, const std::vector<double>& expected) {
    const auto actual = geometry(structure);
    REQUIRE_MESSAGE(actual.size() == expected.size(), "Reparenting preserves the physical sites");
    for (std::size_t i = 0; i < actual.size(); ++i) {
        CAPTURE(i);
        const double delta = actual[i] - expected[i];
        const bool position = i >= 6 && (i - 6) % 4 != 3;
        CHECK_MESSAGE(std::abs(position ? std::remainder(delta, 1.0) : delta) < 1e-10,
                      "Replacement preserves physical parameters modulo lattice translations");
    }
}

void check_refusal(edi::Structure& child, const std::string& family,
                   const edi::Structure& rejected, const std::string& reason) {
    const auto before = state(child);
    const auto positions = geometry(child);
    std::string message;
    try {
        edi::Edit::mode_based(child, family, true, &rejected)();
    } catch (const std::invalid_argument& error) {
        message = error.what();
    }
    CAPTURE(message);
    CHECK_MESSAGE(message.find(reason) != std::string::npos,
                  "Replacement refuses the independently incompatible parent");
    CHECK_MESSAGE(state(child) == before,
                  "Refusal preserves the choice, basis, values, Free flags and standard uncertainties");
    check_geometry(child, positions);
}

void add_relation(edi::Project& project, const edi::Parameter& mode, std::size_t point_index,
                  const std::string& id, const std::string& expression) {
    const auto mode_name = edi::named_parameter(project, &mode, 256);
    const auto point_name =
        edi::named_parameter(project, &project.experiment().background[point_index]->intensity, 256);
    REQUIRE_MESSAGE((mode_name && point_name), "The two relation operands have persisted identities");
    edi::ParameterAlias alias;
    alias.id = id;
    alias.parameter_unique_name = *mode_name;
    project.aliases.push_back(std::move(alias));
    edi::ParameterAlias point;
    point.id = id + "_background";
    point.parameter_unique_name = *point_name;
    project.aliases.push_back(std::move(point));
    edi::ParameterConstraint constraint;
    constraint.id = id + "_constraint";
    constraint.expression = id + "_background = " + expression + " + 50 * " + id;
    project.constraints.push_back(std::move(constraint));
}

}  // namespace

TEST_CASE("Mode parent replacement is atomic and one edit Undo restores the previous basis") {
    const Scratch scratch;
    auto project = measured_child(scratch);
    const auto reference = parent();
    const auto changed = alternate();
    auto wrong_group = reference;
    wrong_group.space_group.name_h_m = "P 1";
    wrong_group.space_group.coord_system_code = "";
    auto wrong_sites = reference;
    site(wrong_sites, "Co1_1").type_symbol = "Ni";
    site(wrong_sites, "Co2_1").type_symbol = "Ni";
    const auto physical = geometry(project.structure());
    for (const std::string family : families) {
        CAPTURE(family);
        auto& child = project.structure();
        edi::Edit::mode_based(child, family, true, &reference)();
        auto& seeded = amplitude(child, family + ".1");
        seeded.free = true;
        seeded.uncertainty = 0.001;
        check_refusal(child, family, wrong_group, "parent structure's space group");
        check_refusal(child, family, wrong_sites, "an atom of its species in the parent");
        const auto before = state(child);
        const auto history = edi::capture_structure_edit(project);
        edi::Edit::mode_based(child, family, true, &changed)();
        CHECK_MESSAGE(child.mode_parents.at(family) != std::get<2>(before).at(family),
                      "Successful replacement records the new selected reference");
        CHECK_MESSAGE(child.magnetic->kept_iso != std::get<1>(before),
                      "The independently changed parent offsets give a different basis");
        check_geometry(child, physical);
        edi::Edit::restore_structures(project, history)();
        CHECK_MESSAGE(state(project.structure()) == before,
                      "One edit Undo restores the basis, selection, signed values, Free flags and s.u.");
        check_geometry(project.structure(), physical);
    }
}

TEST_CASE("Changing a mode reference cannot leave fit Undo or relations in the old basis") {
    const Scratch scratch;
    auto project = measured_child(scratch);
    const auto reference = parent();
    const auto changed = alternate();
    auto& child = project.structure();
    edi::Edit::mode_based(child, "occupancy", true, &reference)();
    edi::Edit::mode_based(child, "strain", true, &reference)();
    auto& affected = amplitude(child, "strain.1");
    auto& sibling = amplitude(child, "occupancy.4");
    affected.free = true;
    affected.uncertainty = 0.003;
    sibling.free = true;
    sibling.uncertainty = 0.005;
    add_relation(project, affected, 3, "cell", "470");
    add_relation(project, sibling, 4, "occ", "740");
    (void)project.fit();
    REQUIRE_MESSAGE(project.fit_result.held(), "The native fit retains a real fit record");
    const auto old_affected = starts(amplitude(child, "strain.1"));
    const auto old_sibling = starts(amplitude(child, "occupancy.4"));
    REQUIRE_MESSAGE((old_affected.first && old_affected.second && old_sibling.first &&
                     old_sibling.second), "The fit records both independent starts and their s.u.");
    const double held = amplitude(child, "strain.1").value.get();
    const double dependent = project.experiment().background[3]->intensity.value.get();
    const auto sibling_state = values(amplitude(child, "occupancy.4"));
    const auto fitted_state = state(child);
    const auto edit_history = edi::capture_structure_edit(project);
    const auto fitted_output = scratch.root / "fitted";
    edi::save_project(project, fitted_output.string());
    const auto original_file = read(fitted_output / "analysis/analysis.edi");
    constexpr auto sibling_fit_id = "structure.iso_occupancymode.4.value";
    CHECK_MESSAGE(original_file.find(sibling_fit_id) != std::string::npos,
                  "Saving before reparenting records the original fitted sibling start");

    edi::Edit::mode_based(child, "strain", true, &changed)();
    auto& moved = amplitude(child, "strain.1");
    // The diagonal Gamma strain is child a / parent a - 1. Its value and any
    // retained fit start must therefore be transported with the same affine map.
    constexpr double ratio = 10.308064 / 10.321064;
    const auto transport = [](double value) { return (1 + value) * ratio - 1; };
    CHECK_MESSAGE(std::abs(moved.value.get() - transport(held)) < 1e-10,
                  "The fitted cell is represented in the independently shifted strain basis");
    const auto moved_start = starts(moved);
    CHECK_MESSAGE(!moved_start.first, "Reparenting discards the start measured in the old strain basis");
    CHECK_MESSAGE(!moved_start.second,
                  "Reparenting discards the old-basis fit start standard uncertainty");
    CHECK_MESSAGE(moved.uncertainty.get().value_or(0) == 0,
                  "The new strain amplitude cannot inherit the old-basis fitted uncertainty");
    CHECK_MESSAGE(!std::ranges::any_of(project.aliases,
                                      [](const auto& alias) { return alias->id.value() == "cell"; }),
                  "The changed family's old alias is removed before it can bind to its replacement");
    CHECK_MESSAGE(starts(amplitude(child, "occupancy.4")) == old_sibling,
                  "An equal-count reparent retains the untouched occupancy fit history");
    CHECK_MESSAGE(values(amplitude(child, "occupancy.4")) == sibling_state,
                  "An equal-count reparent preserves the untouched occupancy parameter");

    project.calculate();
    CHECK_MESSAGE(std::abs(project.experiment().background[3]->intensity.value.get() -
                           dependent) < 1e-8,
                  "The old amplitude alias cannot silently drive a different dependent value");
    CHECK_MESSAGE(project.experiment().background[4]->intensity.dependence ==
                      edi::Dependence::Constrained,
                  "An unchanged sibling relation remains bound after the reparent");
    const auto output = scratch.root / "reparented";
    edi::save_project(project, output.string());
    const auto persisted = read(output / "analysis/analysis.edi");
    CHECK_MESSAGE(persisted.find(sibling_fit_id) != std::string::npos,
                  "The saved analysis retains the fitted sibling's original fit-start identifier");
    auto reopened = edi::load_project(output.string());
    CHECK_MESSAGE(starts(amplitude(reopened.structure(), "occupancy.4")) == old_sibling,
                  "The unchanged fit history survives the mixed-family save and reopen");
    const auto undo = edi::undo_fit(reopened);
    CHECK_MESSAGE(!undo.was_no_op, "Fit Undo still acts on the untouched fitted sibling");
    CHECK_MESSAGE(std::abs(amplitude(reopened.structure(), "occupancy.4").value.get() -
                           *old_sibling.first) < print_half_step,
                  "Fit Undo restores the untouched sibling's original value");
    CHECK_MESSAGE(std::abs(amplitude(reopened.structure(), "strain.1").value.get() -
                           transport(held)) < print_half_step,
                  "Fit Undo cannot apply a raw old-basis fit start after reopening");
    edi::Edit::restore_structures(project, edit_history)();
    CHECK_MESSAGE(state(project.structure()) == fitted_state,
                  "Edit Undo restores the previous basis and its matching fit state together");
    CHECK_MESSAGE(project.constraints.size() == 2,
                  "Edit Undo restores the relation removed with the previous basis");
}

TEST_CASE("Clearing and restoring one mode family preserves a fitted sibling history") {
    const Scratch scratch;
    auto project = measured_child(scratch);
    const auto reference = parent();
    auto& child = project.structure();
    edi::Edit::mode_based(child, "strain", true, &reference)();
    auto& fitted = amplitude(child, "strain.1");
    fitted.free = true;
    fitted.uncertainty = 0.005;
    (void)project.fit();
    REQUIRE_MESSAGE(project.fit_result.held(), "The sibling fit is kept through the native route");
    const auto start = starts(amplitude(child, "strain.1"));
    REQUIRE_MESSAGE((start.first && start.second), "The unchanged strain fit has a value and s.u. start");
    const auto current = values(amplitude(child, "strain.1"));
    edi::Edit::mode_based(child, "displacive", false, nullptr)();
    CHECK_MESSAGE(starts(amplitude(child, "strain.1")) == start,
                  "Clearing a family preserves every sibling fit start");
    edi::Edit::mode_based(child, "displacive", true, &reference)();
    CHECK_MESSAGE(starts(amplitude(child, "strain.1")) == start,
                  "Restoring a family preserves every sibling fit start");
    CHECK_MESSAGE(values(amplitude(child, "strain.1")) == current,
                  "Changing the number of mode rows preserves an unchanged sibling parameter");
    const auto output = scratch.root / "mixed";
    edi::save_project(project, output.string());
    auto reopened = edi::load_project(output.string());
    CHECK_MESSAGE(starts(amplitude(reopened.structure(), "strain.1")) == start,
                  "The sibling's fit start round trips after the mode count changes");
    const auto undo = edi::undo_fit(reopened);
    CHECK_MESSAGE(!undo.was_no_op, "The unchanged sibling supplies a real fit Undo after reload");
    CHECK_MESSAGE(std::abs(amplitude(reopened.structure(), "strain.1").value.get() -
                           *start.first) < print_half_step,
                  "Fit Undo restores the unchanged sibling after a different family is rebuilt");
}


TEST_CASE("A parent replacement that expands a mode basis preserves sibling fit history") {
    const Scratch scratch;
    auto project = measured_child(scratch, "cosio-reduced-displacive.cif");
    const auto reference = parent();
    const auto changed = alternate();
    auto& child = project.structure();
    const auto count = [&child] {
        return std::ranges::count_if(child.mode_amplitudes,
                                    [](const auto& row) { return row->type() == "displacive"; });
    };
    REQUIRE_MESSAGE(count() == 10, "The projected external input has only ten displacive columns");
    auto& sibling = amplitude(child, "strain.1");
    sibling.free = true;
    sibling.uncertainty = 0.005;
    (void)project.fit();
    const auto before = starts(amplitude(child, "strain.1"));
    REQUIRE_MESSAGE((project.fit_result.held() && before.first && before.second),
                    "The unchanged strain family holds a real fitted start and s.u.");
    edi::Edit::mode_based(child, "displacive", true, &changed)();
    REQUIRE_MESSAGE(count() == 11, "The explicit parent restores the missing canonical direction");
    CHECK_MESSAGE(starts(amplitude(child, "strain.1")) == before,
                  "Replacing a parent with a different column count preserves the sibling fit start");
}

TEST_CASE("Clearing a displacive family preserves the fitted magnetic sibling") {
    const Scratch scratch;
    const auto control = fixtures / "symmetry_mode_fitting/d1b/Sequential-Modes" /
                         "HoBaCuO-HT_y0modes-symmetric.pcr";
    auto project = edi::load_project(control.string());
    auto& child = *project.structures[0];
    const auto phase = child.name.value();
    const auto chosen = std::ranges::find_if(child.mode_amplitudes, [](const auto& row) {
        return row->type() == "magnetic" && row->value.free.get();
    });
    REQUIRE_MESSAGE(chosen != child.mode_amplitudes.end(),
                    "The independent D1B control carries a free magnetic mode");
    const auto number = (*chosen)->id.value();
    auto& fitted = (*chosen)->value;
    for (const auto& slot : edi::named_slots(project)) slot.parameter->free = false;
    fitted.free = true;
    fitted.uncertainty = 0.005;
    project.minimizer_max_iterations = 2;
    (void)project.fit();
    const auto start = starts(amplitude(child, number));
    REQUIRE_MESSAGE((project.fit_result.held() && start.first && start.second),
                    "The one-variable D1B fit retains its magnetic value and s.u. start");
    edi::Edit::mode_based(child, "displacive", false, nullptr)();
    CHECK_MESSAGE(starts(amplitude(child, number)) == start,
                  "Clearing a different family retains the magnetic fit history");
    const auto output = scratch.root / "d1b";
    edi::save_project(project, output.string());
    auto reopened = edi::load_project(output.string());
    const auto phase_after = std::ranges::find_if(
        reopened.structures, [&](const auto& structure) { return structure->name.value() == phase; });
    REQUIRE_MESSAGE(phase_after != reopened.structures.end(),
                    "The saved multi-phase project reopens the original magnetic phase");
    auto& restored = amplitude(**phase_after, number);
    CHECK_MESSAGE(starts(restored) == start,
                  "The preserved magnetic history survives saving the mixed project");
    const auto undo = edi::undo_fit(reopened);
    CHECK_MESSAGE(!undo.was_no_op, "Fit Undo restores the unaffected magnetic sibling");
    CHECK_MESSAGE(std::abs(amplitude(**phase_after, number).value.get() -
                           *start.first) < print_half_step,
                  "Fit Undo uses the start in the still-active magnetic basis");
}
