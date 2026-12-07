// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "edi/edit.hpp"
#include "edi/io.hpp"
#include "edi/project_import.hpp"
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
    constexpr double physical_cell_su = 0.065;
    amplitude(child, "strain.1").uncertainty =
        physical_cell_su / reference.cell.length_a.value.get();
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
    const auto propagated = moved.uncertainty.get();
    REQUIRE_MESSAGE(propagated.has_value(), "Replacement propagates the current cell s.u.");
    CHECK_MESSAGE(std::abs(*propagated - physical_cell_su / changed.cell.length_a.value.get()) <
                      1e-10,
                  "Diagonal strain scales the current cell s.u. by the inverse new parent length");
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

namespace {

edi::Structure& named_structure(edi::Project& project, const std::string& name) {
    const auto found = std::ranges::find_if(
        project.structures, [&](const auto& row) { return row->name.value() == name; });
    REQUIRE_MESSAGE(found != project.structures.end(), "The named phase exists in the project");
    return **found;
}

void fix_all(edi::Project& project) {
    for (auto* parameter : project.parameters()) parameter->free = false;
    project.minimizer_max_iterations = 2;
}

std::size_t count_family(const edi::Structure& structure, const std::string& family) {
    return static_cast<std::size_t>(std::ranges::count_if(
        structure.mode_amplitudes, [&](const auto& row) { return row->type() == family; }));
}

auto magnetic_amplitudes(const edi::Structure& structure) {
    std::map<std::string,
             std::pair<decltype(values(edi::Parameter{})), decltype(starts(edi::Parameter{}))>> rows;
    for (const auto& row : structure.mode_amplitudes) {
        if (row->type() == "magnetic") {
            rows.emplace(row->id.value(), std::pair{values(row->value), starts(row->value)});
        }
    }
    return rows;
}

auto moment_components(const edi::Structure& structure) {
    std::map<std::string, std::array<double, 3>> rows;
    for (const auto& row : structure.atom_site_moment) {
        rows.emplace(row->id.value(),
                     std::array{row->crystalaxis_x.value.get(), row->crystalaxis_y.value.get(),
                                row->crystalaxis_z.value.get()});
    }
    return rows;
}

}  // namespace

TEST_CASE("WISH restores each distortion family while preserving fitted magnetic moments") {
    const Scratch scratch;
    const auto input = fixtures / "symmetry_mode_fitting/wish";
    auto project = edi::import_project((input / "source/Ho2BaCuO5_1p5K_modes.pcr").string());
    auto& child = named_structure(project, "Ho2BaCuO5");
    auto reference_structure = edi::load_structure_file((input / "reference-parent.cif").string());
    reference_structure.name = "wish-reference-parent";
    project.structures.push_back(std::move(reference_structure));
    auto& reference = named_structure(project, "wish-reference-parent");
    // Retain both indexed magnetic peak windows in the first FullProf bank's
    // fixed-per-bank PLT (about 79,000 and 89,000 microseconds). The separate
    // WISH parity gate fits every archive bank and its full window together.
    project.constraints.clear();
    project.aliases.clear();
    for (std::size_t i = project.experiments.size(); i > 1; --i) project.experiments.erase_at(i - 1);
    auto& experiment = *project.experiments.front();
    REQUIRE_MESSAGE(experiment.data.has_value(), "The captured WISH bank has observed counts");
    auto& data = *experiment.data;
    const auto& tof = data.axis();
    const auto first = std::ranges::lower_bound(tof, 78'000.0) - tof.begin();
    const auto last = std::ranges::upper_bound(tof, 90'000.0) - tof.begin();
    REQUIRE_MESSAGE(last > first, "The WISH bank covers both indexed magnetic peak windows");
    const auto window = [first, last](const std::vector<double>& column) {
        return std::vector<double>(column.begin() + first, column.begin() + last);
    };
    data.intensity_meas = window(data.intensity_meas.get());
    data.intensity_meas_su = window(data.intensity_meas_su.get());
    data.time_of_flight = window(tof);
    fix_all(project);
    amplitude(child, "magnetic.2").free = true;
    amplitude(child, "magnetic.2").uncertainty = 0.01;
    amplitude(child, "displacive.1").free = true;
    project.fit_joint();
    const auto fitted = magnetic_amplitudes(child);
    const auto moments = moment_components(child);
    const auto magnetic_start = starts(amplitude(child, "magnetic.2"));
    REQUIRE_MESSAGE((fitted.size() == 18 && !moments.empty() && magnetic_start.first &&
                     magnetic_start.second), "The bank fit retains a magnetic value and s.u. start");
    for (const auto* id : {"magnetic.2", "displacive.1"}) {
        const auto persisted = edi::named_parameter(project, &amplitude(child, id), 256);
        REQUIRE_MESSAGE(persisted.has_value(), "The fitted WISH mode has a persisted name");
        edi::ParameterAlias alias;
        alias.id = id == std::string_view{"magnetic.2"} ? "moment_mode" : "position_mode";
        alias.parameter_unique_name = *persisted;
        project.aliases.push_back(std::move(alias));
    }
    const auto wish_with_fit = edi::capture_structure_edit(project);
    // The undoubled Pnma parent has 18 child sites with 54 positional and 18
    // occupation directions. The monoclinic child has four strain directions.
    constexpr std::array<std::size_t, 3> counts{54, 18, 4};
    for (std::size_t i = 0; i < families.size(); ++i) {
        const auto family = families[i];
        CAPTURE(family);
        edi::Edit::mode_based(child, family, false, nullptr)();
        REQUIRE_MESSAGE(count_family(child, family) == 0, "The cleared family has no mode rows");
        edi::Edit::mode_parent(child, family, &reference)();
        for (int repeat = 0; repeat < 2; ++repeat) {
            REQUIRE_NOTHROW_MESSAGE(edi::Edit::mode_based(child, family, true, &reference)(),
                                    "The explicit Pnma parent restores and can replace this family");
            CHECK_MESSAGE(count_family(child, family) == counts[i],
                          "The restored WISH family spans its expected physical directions");
            CHECK_MESSAGE(magnetic_amplitudes(child) == fitted,
                          "Restoring a distortion preserves magnetic values, Free flags, s.u. and starts");
        }
    }
    project.calculate();
    const auto restored_moments = moment_components(child);
    REQUIRE_MESSAGE(restored_moments.size() == moments.size(),
                    "Restoring nuclear mode families preserves the WISH moment sites");
    for (const auto& [id, components] : moments) {
        REQUIRE_MESSAGE(restored_moments.contains(id), "The same magnetic site is still present");
        for (std::size_t axis = 0; axis < components.size(); ++axis) {
            CAPTURE(id);
            CAPTURE(axis);
            CHECK_MESSAGE(std::abs(components[axis] - restored_moments.at(id)[axis]) < 1e-8,
                          "The recalculated WISH moment component stays at its fitted value");
        }
    }
    const auto output = scratch.root / "wish";
    edi::save_project(project, output.string());
    auto reopened = edi::load_project(output.string());
    auto& saved = named_structure(reopened, "Ho2BaCuO5");
    for (std::size_t i = 0; i < families.size(); ++i) {
        CAPTURE(families[i]);
        CHECK_MESSAGE(count_family(saved, families[i]) == counts[i],
                      "Every restored WISH distortion family survives reopen");
    }
    CHECK_MESSAGE(starts(amplitude(saved, "magnetic.2")) == magnetic_start,
                  "The WISH magnetic fit history survives reopen with all restored families");
    CHECK_MESSAGE(!edi::undo_fit(reopened).was_no_op, "Fit Undo uses the surviving magnetic start");
    CHECK_MESSAGE(std::abs(amplitude(saved, "magnetic.2").value.get() - *magnetic_start.first) <
                      1e-8, "Fit Undo restores the original magnetic amplitude");

    edi::Edit::restore_structures(project, wish_with_fit)();
    auto& mixed = named_structure(project, "Ho2BaCuO5");
    const auto positions = geometry(mixed);
    const auto before_kind = state(mixed);
    REQUIRE_MESSAGE((count_family(mixed, "magnetic") == 18 && count_family(mixed, "displacive") > 0),
                    "The original fitted WISH phase is mixed");
    edi::Edit::structure_magnetic(mixed, false)();
    CHECK_MESSAGE((!edi::structure_magnetic(mixed) && mixed.atom_site_moment.empty() &&
                   mixed.mode_amplitudes.empty()),
                  "Crystal materializes WISH's displaced sites when its old basis no longer fits");
    check_geometry(mixed, positions);
    CHECK_MESSAGE(project.aliases.empty(),
                  "Crystal removes aliases for the materialized magnetic and distortion modes");
    project.calculate();
    mixed.cell.length_a.free = true;
    project.fit_joint();
    CHECK_MESSAGE(project.fit_result.n_free_parameters == 1,
                  "After materialization the cell length fits without orphan mode variables");
    const auto crystal = scratch.root / "wish-crystal";
    edi::save_project(project, crystal.string());
    auto nonmagnetic = edi::load_project(crystal.string());
    auto& nuclear = named_structure(nonmagnetic, "Ho2BaCuO5");
    CHECK_MESSAGE((!edi::structure_magnetic(nuclear) && nuclear.mode_amplitudes.empty()),
                  "The Crystal file reopens with no orphan mode rows");
    edi::Edit::structure_magnetic(nuclear, true)();
    CHECK_MESSAGE((edi::structure_magnetic(nuclear) && nuclear.mode_amplitudes.empty()),
                  "Switching the materialized structure to Grey adds no stale mode rows");
    nonmagnetic.calculate();
    edi::Edit::restore_structures(project, wish_with_fit)();
    auto& restored = named_structure(project, "Ho2BaCuO5");
    CHECK_MESSAGE(state(restored) == before_kind,
                  "One Edit Undo restores the original mixed basis and its fitted parameter state");
    CHECK_MESSAGE(project.aliases.size() == 2,
                  "One Edit Undo recovers both original mode aliases");
    edi::Edit::mode_based(restored, "displacive", false, nullptr)();
    REQUIRE_MESSAGE(restored.mode_amplitudes.size() == 18,
                    "Removing the distortion leaves only WISH's magnetic modes");
    edi::Edit::structure_magnetic(restored, false)();
    CHECK_MESSAGE((!edi::structure_magnetic(restored) && restored.mode_amplitudes.empty()),
                  "Crystal drops magnetic-only mode rows and reaches Atom-based");
}

TEST_CASE("Fixed mode uncertainties propagate through conversion and project reopen") {
    const Scratch scratch;
    const auto reference = parent();
    const auto replacement = alternate();
    for (const std::string family : {"displacive", "occupancy", "strain", "magnetic"}) {
        CAPTURE(family);
        const bool magnetic = family == "magnetic";
        auto project = measured_child(scratch, magnetic ? "../magnetic_modes/cosio-nonzero-algebraic.mcif"
                                                        : "cosio-isodistort-child.cif");
        auto& child = project.structure();
        const auto physical_parameters = [&](edi::Structure& structure) {
            std::vector<edi::Parameter*> physical;
            if (family == "strain") {
                physical.push_back(&structure.cell.length_a);
            } else if (magnetic) {
                for (const auto& moment : structure.atom_site_moment) {
                    physical.push_back(&moment->crystalaxis_y);
                }
            } else {
                for (const auto& atom : structure.atom_sites) {
                    physical.push_back(family == "displacive" ? &atom->fract_x : &atom->occupancy);
                }
            }
            return physical;
        };
        edi::Edit::mode_based(child, family, false, nullptr)();
        const auto physical = physical_parameters(child);
        REQUIRE_MESSAGE(!physical.empty(), "The chosen family has independently measured physical targets");
        constexpr double target_su = 0.0065;
        for (auto* parameter : physical) parameter->uncertainty = target_su;

        const auto informed = [&](const edi::Structure& structure) {
            return std::ranges::find_if(structure.mode_amplitudes, [&](const auto& row) {
                return row->type() == family && row->value.uncertainty.get().value_or(0) > 0.0;
            });
        };
        edi::Edit::mode_based(child, family, true, magnetic ? nullptr : &reference)();
        const auto first = informed(child);
        REQUIRE_MESSAGE(first != child.mode_amplitudes.end(),
                        "Decomposing the physical targets gives this family a positive s.u.");
        const auto stale_value = (*first)->value.value.get() + 0.25;
        (*first)->value.start_value = stale_value;
        (*first)->value.start_uncertainty = 0.8;

        edi::Edit::mode_based(child, family, true, magnetic ? nullptr : &replacement)();
        const auto moved = informed(child);
        REQUIRE_MESSAGE(moved != child.mode_amplitudes.end(),
                        "Freshly propagated uncertainty is retained on a replacement basis");
        const auto id = (*moved)->id.value();
        const auto sigma = *(*moved)->value.uncertainty.get();
        if (family == "strain") {
            CHECK_MESSAGE(std::abs(sigma - target_su / replacement.cell.length_a.value.get()) <
                              1e-10, "The new diagonal strain s.u. follows the parent length");
        }
        CHECK_MESSAGE((!(*moved)->value.free.get() && !starts((*moved)->value).first &&
                       !starts((*moved)->value).second && sigma < 0.8),
                      "A newly decomposed fixed amplitude has current s.u. and no old fit start");
        project.calculate();
        const auto output = scratch.root / family;
        edi::save_project(project, output.string());
        auto reopened = edi::load_project(output.string());
        auto& saved = reopened.structure();
        const auto& fixed = amplitude(saved, id);
        CHECK_MESSAGE((fixed.uncertainty.get().value_or(0) == sigma && !fixed.free.get() &&
                       !starts(fixed).first && !starts(fixed).second),
                      "The saved fixed amplitude restores the fresh positive s.u. and no fit start");
        edi::Edit::mode_based(saved, family, false, nullptr)();
        CHECK_MESSAGE(std::ranges::any_of(physical_parameters(saved), [](const auto* parameter) {
                          return parameter->uncertainty.get().value_or(0) > 0.0;
                      }), "Clearing the mode family propagates s.u. back to its physical targets");
    }
}

TEST_CASE("Text Apply preserves session parent choices and reconciles changed mode bases") {
    const Scratch scratch;
    auto project = measured_child(scratch);
    auto& child = project.structure();
    const auto phase = child.name.value();
    project.structures.push_back(parent());
    project.structures.push_back(alternate());
    auto& reference = named_structure(project, "reference-parent");
    auto& replacement = named_structure(project, "alternate-parent");
    edi::Edit::mode_parent(child, "strain", &replacement)();
    edi::Edit::remove_structure(project, 2)();
    REQUIRE_MESSAGE(child.mode_parents.at("strain") == 0,
                    "Removing the selected parent leaves the session's Choose parent state");
    project.structures.push_back(alternate());
    edi::Edit::mode_parent(child, "displacive", &reference)();
    edi::Edit::mode_parent(child, "occupancy", &reference)();
    edi::Edit::mode_based(child, "displacive", true, &reference)();
    edi::Edit::mode_based(child, "occupancy", true, &reference)();
    fix_all(project);
    for (const auto* id : {"displacive.1", "occupancy.4"}) {
        auto& parameter = amplitude(child, id);
        parameter.free = true;
        parameter.uncertainty = 0.003;
    }
    project.fit();
    const auto changed_start = starts(amplitude(child, "displacive.1"));
    const auto sibling_start = starts(amplitude(child, "occupancy.4"));
    REQUIRE_MESSAGE((changed_start.first && changed_start.second && sibling_start.first &&
                     sibling_start.second), "Both families have real fit starts before Text Apply");
    const auto original_identity = child.mode_identity;
    const auto original_parents = child.mode_parents;
    const auto sibling = values(amplitude(child, "occupancy.4"));
    edi::ParameterAlias alias;
    alias.id = "position_mode";
    const auto position_name = edi::named_parameter(project, &amplitude(child, "displacive.1"), 256);
    REQUIRE_MESSAGE(position_name.has_value(), "The active position mode has a persisted name");
    alias.parameter_unique_name = *position_name;
    project.aliases.push_back(alias);

    const auto experiment_name = project.experiment().name.value();
    auto experiment = edi::block_edi_text(project, edi::BlockKind::EXPERIMENT, experiment_name);
    constexpr std::string_view old_wavelength = "_instrument.setup_wavelength 1.87";
    const auto found = experiment.find(old_wavelength);
    REQUIRE_MESSAGE(found != std::string::npos, "The captured D20 experiment prints wavelength 1.87");
    experiment.replace(found, old_wavelength.size(), "_instrument.setup_wavelength 1.872");
    auto parsed = edi::project_with_file_text(
        project, edi::entity_path("", "experiment", experiment_name), experiment);
    edi::Edit::replace_project(project, std::move(parsed))();
    auto& retained = named_structure(project, phase);
    CHECK_MESSAGE((&retained == &child && retained.mode_identity == original_identity &&
                   retained.mode_parents == original_parents),
                  "An unrelated Text Apply preserves the live child and both chosen and missing parents");
    CHECK_MESSAGE(starts(amplitude(retained, "displacive.1")) == changed_start,
                  "An unrelated Text Apply preserves the existing fit start");
    const auto& wavelength = project.experiment().instrument.setup_wavelength;
    CHECK_MESSAGE((wavelength && wavelength->value.get() == 1.872),
                  "Text Apply installs the edited D20 wavelength");

    auto alternate_project = project;
    auto& alternate_child = named_structure(alternate_project, phase);
    edi::Edit::mode_based(alternate_child, "displacive", true,
                          &named_structure(alternate_project, "alternate-parent"))();
    const auto replacement_text =
        edi::block_edi_text(alternate_project, edi::BlockKind::STRUCTURE, phase);
    const auto before_replacement = project;
    const auto same_count = count_family(retained, "displacive");
    std::vector<std::string> changed_modes;
    auto edited = edi::project_with_file_text(project, edi::entity_path("", "structure", phase),
                                             replacement_text, edi::WarningSink{}, &changed_modes);
    CHECK_MESSAGE(changed_modes == std::vector<std::string>{"displacive"},
                  "Text Apply detects the changed basis even though its column count is unchanged");
    edi::Edit::replace_project(project, std::move(edited))();
    auto& after = named_structure(project, phase);
    CHECK_MESSAGE((after.mode_identity == original_identity &&
                   after.mode_parents.at("displacive") == 0 &&
                   after.mode_parents.at("occupancy") == original_parents.at("occupancy") &&
                   after.mode_parents.at("strain") == 0 && count_family(after, "displacive") == same_count),
                  "Text replacement updates only the changed family's session parent choice");
    CHECK_MESSAGE((!starts(amplitude(after, "displacive.1")).first &&
                   !starts(amplitude(after, "displacive.1")).second &&
                   std::ranges::none_of(project.aliases, [](const auto& row) {
                       return row->id.value() == "position_mode";
                   })), "Text replacement removes the old basis fit start and alias");
    CHECK_MESSAGE((starts(amplitude(after, "occupancy.4")) == sibling_start &&
                   values(amplitude(after, "occupancy.4")) == sibling),
                  "Text replacement preserves the unaffected occupancy state");

    const auto output = scratch.root / "text-reopen";
    edi::save_project(project, output.string());
    auto reopened = edi::load_project(output.string());
    auto& saved = named_structure(reopened, phase);
    const auto held = amplitude(saved, "displacive.1").value.get();
    CHECK_MESSAGE(saved.mode_parents.empty(), "Opening a saved project starts a fresh parent session");
    CHECK_MESSAGE(!edi::undo_fit(reopened).was_no_op, "Fit Undo restores an unaffected fitted sibling");
    CHECK_MESSAGE((amplitude(saved, "displacive.1").value.get() == held &&
                   std::abs(amplitude(saved, "occupancy.4").value.get() - *sibling_start.first) <
                       print_half_step), "Fit Undo restores only amplitudes with starts in the live basis");
    edi::Edit::replace_project(project, before_replacement)();
    auto& undone = named_structure(project, phase);
    CHECK_MESSAGE((undone.mode_parents == original_parents &&
                   starts(amplitude(undone, "displacive.1")) == changed_start),
                  "One Edit Undo restores the previous parent choices and matching fit start");
}

TEST_CASE("Spherical-only and component-only moment fits persist their starts for Fit Undo") {
    const Scratch scratch;
    for (const bool spherical : {true, false}) {
        CAPTURE(spherical);
        const auto label = std::string(spherical ? "spherical" : "component");
        auto project =
            edi::load_project((fixtures / "symmetry_mode_fitting/crysta-spherical-fit").string());
        auto& moment = *project.structure().atom_site_moment.front();
        moment.spherical_form = spherical;
        fix_all(project);
        // A kept uncertainty on a fixed parameter can also create a fit start
        // when a fit clears that uncertainty. Start with a moment-only snapshot.
        for (const auto& slot : edi::named_slots(project)) {
            slot.parameter->uncertainty = std::nullopt;
            slot.parameter->start_value = std::nullopt;
            slot.parameter->start_uncertainty = std::nullopt;
        }
        project.fit_result = edi::FitResultRecord{};
        auto& fitted = spherical ? moment.spherical_modulus : moment.crystalaxis_x;
        constexpr double initial_su = 0.0125;
        fitted.free = true;
        fitted.uncertainty = initial_su;
        const double initial_value = fitted.value.get();
        project.calculate();
        const auto empty = scratch.root / ("empty-" + label);
        edi::save_project(project, empty.string());
        const auto initial_analysis = read(empty / "analysis/analysis.edi");
        REQUIRE_MESSAGE(initial_analysis.find("_fit_parameter.id") == std::string::npos,
                        "A project with no fit starts omits the fit-parameter loop");
        auto no_fit = edi::load_project(empty.string());
        const auto empty_round_trip = scratch.root / ("empty-round-trip-" + label);
        edi::save_project(no_fit, empty_round_trip.string());
        CHECK_MESSAGE(read(empty_round_trip / "analysis/analysis.edi") == initial_analysis,
                      "An empty fit snapshot is byte-stable through reopen and resave");
        project.fit();
        REQUIRE_MESSAGE((project.fit_result.held() && project.fit_result.n_free_parameters == 1),
                        "Only the selected moment representation participates in this fit");
        const auto start = starts(fitted);
        REQUIRE_MESSAGE((start.first && start.second), "Moment-only fit captures a value and s.u. start");
        CHECK_MESSAGE((*start.first == initial_value && *start.second == initial_su),
                      "The fit records the selected parameter's supplied start and s.u.");
        const std::array moment_slots{&moment.crystalaxis_x, &moment.crystalaxis_y,
                                      &moment.crystalaxis_z, &moment.spherical_modulus,
                                      &moment.spherical_polar, &moment.spherical_azimuthal};
        for (const auto& slot : edi::named_slots(project)) {
            if (std::ranges::find(moment_slots, slot.parameter) == moment_slots.end()) {
                REQUIRE_MESSAGE(!slot.parameter->start_value.get(),
                                "No non-moment parameter can trigger the fit snapshot writer");
            }
        }
        const auto output = scratch.root / label;
        edi::save_project(project, output.string());
        auto reopened = edi::load_project(output.string());
        auto& saved = *reopened.structure().atom_site_moment.front();
        CHECK_MESSAGE(saved.spherical_form.get() == spherical,
                      "Reopen selects the fitted moment representation");
        const auto& active = spherical ? saved.spherical_modulus : saved.crystalaxis_x;
        const auto restored = starts(active);
        CHECK_MESSAGE((restored.first && std::abs(*restored.first - *start.first) < 1e-10 &&
                       restored.second == start.second),
                      "Reopen restores the fitted moment representation's start and s.u.");
        const auto fit_analysis = read(output / "analysis/analysis.edi");
        const auto fit_id = "." + saved.id.value() +
                            (spherical ? ".spherical_modulus " : ".crystalaxis_x ");
        CHECK_MESSAGE(fit_analysis.find(fit_id) != std::string::npos,
                      "The analysis file records the parameter in the selected representation");
        CHECK_MESSAGE(!edi::undo_fit(reopened).was_no_op, "Fit Undo acts on the reopened moment start");
        CHECK_MESSAGE((std::abs(active.value.get() - initial_value) < 1e-10 &&
                       active.uncertainty.get().value_or(0) == initial_su),
                      "Fit Undo restores the original moment value and s.u.");
    }
}

TEST_CASE("Crystal and Grey preserve a compatible nuclear mode basis") {
    const Scratch scratch;
    auto project = measured_child(scratch);
    auto& child = project.structure();
    const auto reference = parent();
    for (const auto* family : families) edi::Edit::mode_based(child, family, true, &reference)();
    const auto expected = state(child);
    const auto positions = geometry(child);
    for (const bool grey : {true, false}) {
        CAPTURE(grey);
        edi::Edit::structure_magnetic(child, grey)();
        CHECK_MESSAGE(edi::structure_magnetic(child) == grey, "The requested Kind is selected");
        CHECK_MESSAGE(std::get<0>(state(child)) == std::get<0>(expected),
                      "The compatible nuclear rows retain their values, Free flags, s.u. and starts");
        project.calculate();
        check_geometry(child, positions);
        const auto output = scratch.root / (grey ? "grey" : "crystal");
        edi::save_project(project, output.string());
        auto reopened = edi::load_project(output.string());
        CHECK_MESSAGE(edi::structure_magnetic(reopened.structure()) == grey,
                      "The saved Kind is recovered on reopen");
        for (const auto* family : families) {
            CAPTURE(family);
            CHECK_MESSAGE((count_family(child, family) > 0 &&
                           count_family(reopened.structure(), family) == count_family(child, family)),
                          "Each compatible nuclear family retains its mode rows in the saved file");
        }
        check_geometry(reopened.structure(), positions);
    }
}

namespace {

void replace_iso_loop(std::string& text, const std::string& last_tag,
                      const auto& edit_rows) {
    const std::string header = "\n" + last_tag + "\n";
    const auto tag = text.find(header);
    REQUIRE_MESSAGE(tag != std::string::npos, "The written structure includes the expected ISO loop");
    const auto first = tag + header.size();
    const auto last = text.find("\n\n", first);
    REQUIRE_MESSAGE(last != std::string::npos, "The ISO loop has a complete body");
    std::istringstream input(text.substr(first, last - first));
    std::vector<std::string> rows;
    for (std::string line; std::getline(input, line);) {
        const auto start = line.find_first_not_of(" \t");
        const auto end = line.find_last_not_of(" \t");
        REQUIRE_MESSAGE(start != std::string::npos, "The ISO loop supplies a row of tokens");
        rows.push_back(line.substr(start, end - start + 1));
    }
    REQUIRE_MESSAGE(rows.size() == 4, "The external CoSiO magnetic basis has four rows");
    edit_rows(rows);
    std::string replacement;
    for (const auto& row : rows) {
        if (!replacement.empty()) replacement += '\n';
        replacement += row;
    }
    text.replace(first, last - first, replacement);
}

void change_magnetic_mapping(std::string& text, bool swap_targets) {
    // The CoSiO ISODISTORT capture has a diagonal matrix and rows 2 and 4
    // have norm 1/12 on b = 6 Å. Both give a y moment of A/2.
    if (swap_targets) {
        replace_iso_loop(text, "_iso_deltamoment_value", [](auto& rows) {
            REQUIRE_MESSAGE((rows[1].starts_with("2 ") && rows[3].starts_with("4 ") &&
                             rows[1].find("Co1_1_dmy") != std::string::npos &&
                             rows[3].find("Co2_1_dmy") != std::string::npos),
                            "The two captured delta rows address the distinct equivalent y directions");
            std::swap(rows[1], rows[3]);
            rows[1][0] = '2';
            rows[3][0] = '4';
        });
    } else {
        replace_iso_loop(text, "_iso_magneticmodematrix_value", [](auto& rows) {
            std::istringstream diagonal(rows[1]);
            int row = 0;
            int column = 0;
            double entry = 0;
            diagonal >> row >> column >> entry;
            REQUIRE_MESSAGE((row == 2 && column == 2 && entry == 1.0),
                            "The captured matrix has a positive unit diagonal for mode two");
            rows[1] = "2 2 -1";
        });
    }
    replace_iso_loop(text, "_iso_magneticmode_value", [swap_targets](auto& rows) {
        const auto number = [](const std::string& row) {
            const auto first = row.find_last_of(" \t") + 1;
            const auto bracket = row.find('(', first);
            return std::pair{first, row.substr(first, bracket - first)};
        };
        const auto [first_two, two] = number(rows[1]);
        const auto [first_four, four] = number(rows[3]);
        REQUIRE_MESSAGE(std::abs(std::stod(two) - std::stod(four)) > 1e-4,
                        "The fitted CoSiO modes have distinct written amplitudes");
        rows[1].replace(first_two, two.size(),
                        swap_targets ? four : (two.starts_with('-') ? two.substr(1) : "-" + two));
        if (swap_targets) rows[3].replace(first_four, four.size(), two);
    });
}

void check_magnetic_targets(edi::Project project, const std::string& phase,
                            const std::string& target, double expected) {
    // Compare materialized values on both sides of the perturbation.
    project.calculate();
    auto& child = named_structure(project, phase);
    const auto before = moment_components(child);
    auto& mode = amplitude(child, "magnetic.2");
    mode.value = mode.value.get() + 0.4;
    project.calculate();
    const auto moved = moment_components(child);
    const auto* held = target == "Co1_1" ? "Co2_1" : "Co1_1";
    CHECK_MESSAGE(std::abs(moved.at(target)[1] - before.at(target)[1] - expected) < 1e-8,
                  "The edited column acts on its independently mapped physical y component");
    CHECK_MESSAGE(std::abs(moved.at(held)[1] - before.at(held)[1]) < 1e-8,
                  "The other y component is unaffected by a mode-two perturbation");
}

}  // namespace

TEST_CASE("Magnetic Text Apply reconciles target swaps and signed matrix edits") {
    const Scratch scratch;
    auto project = measured_child(scratch, "../magnetic_modes/cosio-nonzero-algebraic.mcif");
    auto& child = project.structure();
    const auto phase = child.name.value();
    project.structures.push_back(parent());
    auto& reference = named_structure(project, "reference-parent");
    edi::Edit::mode_parent(child, "occupancy", &reference)();
    edi::Edit::mode_based(child, "occupancy", true, &reference)();
    fix_all(project);
    for (const auto* id : {"magnetic.2", "occupancy.4"}) {
        auto& parameter = amplitude(child, id);
        parameter.free = true;
        parameter.uncertainty = 0.003;
    }
    add_relation(project, amplitude(child, "magnetic.2"), 3, "moment", "470");
    add_relation(project, amplitude(child, "occupancy.4"), 4, "occ", "740");
    project.fit();
    const auto magnetic = starts(amplitude(child, "magnetic.2"));
    const auto occupancy = starts(amplitude(child, "occupancy.4"));
    REQUIRE_MESSAGE((magnetic.first && magnetic.second && occupancy.first && occupancy.second),
                    "The D20 fit retains starts for both independent families");
    const auto parents = child.mode_parents;
    const auto identity = child.mode_identity;
    const auto sibling = values(amplitude(child, "occupancy.4"));
    const auto has_relation = [](const edi::Project& model, const std::string& id) {
        return std::ranges::any_of(model.constraints,
                                   [&](const auto& row) { return row->id.value() == id; });
    };
    const auto has_alias = [](const edi::Project& model, const std::string& id) {
        return std::ranges::any_of(model.aliases,
                                   [&](const auto& row) { return row->id.value() == id; });
    };
    const auto experiment = project.experiment().name.value();
    auto bank = edi::block_edi_text(project, edi::BlockKind::EXPERIMENT, experiment);
    const auto wavelength = bank.find("_instrument.setup_wavelength 1.87");
    REQUIRE_MESSAGE(wavelength != std::string::npos, "The D20 bank prints its measured wavelength");
    bank.replace(wavelength, std::string_view{"_instrument.setup_wavelength 1.87"}.size(),
                 "_instrument.setup_wavelength 1.872");
    auto unchanged = edi::project_with_file_text(
        project, edi::entity_path("", "experiment", experiment), bank);
    edi::Edit::replace_project(project, std::move(unchanged))();
    auto& retained = named_structure(project, phase);
    CHECK_MESSAGE((retained.mode_parents == parents && retained.mode_identity == identity &&
                   starts(amplitude(retained, "magnetic.2")) == magnetic &&
                   has_alias(project, "moment") && has_relation(project, "moment_constraint")),
                  "An unrelated Text edit preserves the magnetic history, relation and parent");
    check_magnetic_targets(project, phase, "Co1_1", 0.2);
    const auto written = edi::block_edi_text(project, edi::BlockKind::STRUCTURE, phase);
    // The written amplitudes carry five decimal places.
    const auto before_moments = moment_components(retained);
    for (const bool swap_targets : {true, false}) {
        CAPTURE(swap_targets);
        auto stimulus = written;
        change_magnetic_mapping(stimulus, swap_targets);
        auto model = project;
        std::vector<std::string> changed;
        auto replacement = edi::project_with_file_text(
            model, edi::entity_path("", "structure", phase), stimulus, edi::WarningSink{}, &changed);
        CHECK_MESSAGE(changed == std::vector<std::string>{"magnetic"},
                      "The magnetic family is the only changed basis");
        edi::Edit::replace_project(model, std::move(replacement))();
        auto& after = named_structure(model, phase);
        CHECK_MESSAGE((after.mode_identity == identity && after.mode_parents == parents),
                      "Editing the magnetic basis preserves the sibling session parent and child");
        CHECK_MESSAGE((starts(amplitude(after, "occupancy.4")) == occupancy &&
                       values(amplitude(after, "occupancy.4")) == sibling &&
                       has_alias(model, "occ") && has_relation(model, "occ_constraint")),
                      "The unaffected occupancy family retains values, s.u., history and relations");
        for (const auto& [id, components] : moment_components(after)) {
            CAPTURE(id);
            CHECK_MESSAGE(std::abs(components[1] - before_moments.at(id)[1]) < print_half_step,
                          "The basis edit leaves the independently equivalent current moments intact");
        }
        check_magnetic_targets(model, phase, swap_targets ? "Co2_1" : "Co1_1",
                               swap_targets ? 0.2 : -0.2);
        const auto invalidated = starts(amplitude(after, "magnetic.2"));
        CHECK_MESSAGE((!invalidated.first && !invalidated.second && !has_alias(model, "moment") &&
                       !has_relation(model, "moment_constraint")),
                      "A changed magnetic mapping loses both old starts and its old relation");
        const auto output = scratch.root / (swap_targets ? "row-label-swap" : "matrix-sign-change");
        edi::save_project(model, output.string());
        auto reopened = edi::load_project(output.string());
        auto& saved = named_structure(reopened, phase);
        const double held = amplitude(saved, "magnetic.2").value.get();
        CHECK_MESSAGE(!edi::undo_fit(reopened).was_no_op, "Fit Undo restores the unaffected occupancy fit");
        CHECK_MESSAGE((amplitude(saved, "magnetic.2").value.get() == held &&
                       std::abs(amplitude(saved, "occupancy.4").value.get() - *occupancy.first) <
                           print_half_step), "Fit Undo applies only starts in the live basis");
        edi::Edit::replace_project(model, project)();
        auto& undone = named_structure(model, phase);
        CHECK_MESSAGE((undone.mode_parents == parents && undone.mode_identity == identity &&
                       starts(amplitude(undone, "magnetic.2")) == magnetic &&
                       has_alias(model, "moment") && has_relation(model, "moment_constraint")),
                      "One Edit Undo restores the previous fit history, relation and parent");
        check_magnetic_targets(model, phase, "Co1_1", 0.2);
    }
}

TEST_CASE("Fixed amplitude uncertainties distinguish absent zero and positive across Edi save") {
    const Scratch scratch;
    auto project = measured_child(scratch, "../magnetic_modes/cosio-nonzero-algebraic.mcif");
    auto& child = project.structure();
    const auto phase = child.name.value();
    const auto reference = parent();
    for (const auto* family : families) edi::Edit::mode_based(child, family, true, &reference)();
    for (const auto& row : child.mode_amplitudes) {
        row->value.free = false;
        row->value.uncertainty = std::nullopt;
    }
    constexpr std::array all_families{"magnetic", "displacive", "occupancy", "strain"};
    constexpr double positive_su = 0.03125;
    const auto structure_file = edi::entity_path("", "structure", phase);
    for (int stage = 0; stage <= 2; ++stage) {
        CAPTURE(stage);
        for (const std::string family : all_families) {
            if (stage == 1) amplitude(child, family + ".1").uncertainty = 0.0;
            if (stage == 2) amplitude(child, family + ".2").uncertainty = positive_su;
        }
        const auto output = scratch.root / ("fixed-state-" + std::to_string(stage));
        edi::save_project(project, output.string());
        auto reopened = edi::load_project(output.string());
        auto& saved = reopened.structure();
        const auto written = read(output / structure_file);
        for (const std::string family : all_families) {
            CAPTURE(family);
            const auto tag = "_iso_" + family + "mode_uncertainty";
            CHECK_MESSAGE((written.find(tag) != std::string::npos) == (stage != 0),
                          "The fixed s.u. column is present when zero or positive s.u. is supplied");
            for (const auto& row : child.mode_amplitudes) {
                if (row->type() != family) continue;
                CAPTURE(row->id.value());
                const auto& original = row->value;
                const auto& restored = amplitude(saved, row->id.value());
                CHECK_MESSAGE(restored.uncertainty.get() == original.uncertainty.get(),
                              "Edi reopens the exact optional s.u. for each fixed mode");
                CHECK_MESSAGE((!restored.free.get() && !original.free.get()),
                              "Edi keeps every fixed amplitude fixed irrespective of its s.u.");
                CHECK_MESSAGE(std::abs(restored.value.get() - original.value.get()) < print_half_step,
                              "The saved amplitude value stays at its original file precision");
            }
        }
        if (stage == 0) {
            const auto repeat = scratch.root / "all-absent-repeat";
            edi::save_project(reopened, repeat.string());
            CHECK_MESSAGE(read(repeat / structure_file) == written,
                          "An all-absent fixed mode s.u. structure is byte-stable on resave");
        }
    }
}
