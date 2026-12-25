// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <map>
#include <numbers>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "crysta/cif_import.hpp"
#include "crysta/model.hpp"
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

edi::Project load_spherical_fit_copy(const Scratch& scratch, const std::string& label) {
    const auto source = fixtures / "symmetry_mode_fitting/crysta-spherical-fit";
    const auto input = scratch.root / ("source-" + label);
    // Calculation and fitting can publish results into the project's own analysis directory.
    std::filesystem::copy(source, input, std::filesystem::copy_options::recursive);
    return edi::load_project(input.string());
}

std::string read(const std::filesystem::path& path) {
    std::ifstream stream(path);
    REQUIRE_MESSAGE(stream.good(), "The independent input or saved structure is readable");
    return {std::istreambuf_iterator<char>{stream}, {}};
}

constexpr auto cubic_child = "parent-record-control";
constexpr auto magnetic_capture = "../magnetic_modes/cosio-nonzero-algebraic.mcif";

edi::Project measured_child(const Scratch& scratch,
                            const std::string& capture = "cosio-isodistort-child.cif",
                            const std::string& phase = "isodistort-output",
                            const std::string& extra = {}) {
    const auto source = fixtures / "symmetry_mode_fitting" / capture;
    const auto input = scratch.root / "input";
    std::filesystem::create_directories(input / "structures");
    std::filesystem::create_directories(input / "experiments");
    std::ofstream(input / "project.edi") << "_edi.schema_version 3\n_metadata.name CoSiO\n";
    auto structure = read(source);
    if (structure.find("_parent_space_group.name_H-M_alt") == std::string::npos) {
        structure += "\n_parent_space_group.name_H-M_alt 'Pnma'\n"
                     "_parent_space_group.IT_number 62\n"
                     "_parent_space_group.child_transform_Pp_abc 'a,b,c;0,0,0'\n"
                     "loop_\n_parent_propagation_vector.id\n"
                     "_parent_propagation_vector.kxkykz\n1 0,0,0\n";
    }
    if (capture == magnetic_capture && !extra.empty()) {
        constexpr std::string_view empty_occupancy = "_iso_occupancymode_number    0";
        const auto token = structure.find(empty_occupancy);
        REQUIRE_MESSAGE(token != std::string::npos, "The magnetic capture has an empty occupancy declaration");
        structure.erase(token, empty_occupancy.size());
    }
    std::ofstream(input / "structures/child.edi") << structure << extra;
    std::string bank = read(fixtures / "magnetic_pnma/experiment.edi");
    const auto link = bank.find("\ncosio ");
    REQUIRE_MESSAGE(link != std::string::npos, "The captured D20 experiment links the test sample");
    bank.replace(link + 1, 5, phase);
    std::ofstream(input / "experiments/d20.edi") << bank;
    return edi::load_project(input.string());
}

edi::Project parent_record_project(const Scratch& scratch, const std::string& extra = {}) {
    return measured_child(scratch, "parent-record.cif", cubic_child, extra);
}

void set_families(edi::Structure& structure, std::vector<std::string> tokens) {
    edi::Edit::mode_families(structure, std::move(tokens))();
}

std::string mode_token(std::string_view family) {
    if (family == "displacive") return "displ";
    if (family == "occupancy") return "occ";
    if (family == "magnetic") return "mag";
    return std::string(family);
}

void select_family(edi::Structure& structure, const std::string& family, bool enabled) {
    std::vector<std::string> tokens;
    for (const auto& row : structure.mode_amplitudes) {
        if (row->type() == family) continue;
        const auto token = mode_token(row->type());
        if (std::ranges::find(tokens, token) == tokens.end()) tokens.push_back(token);
    }
    if (enabled) tokens.push_back(mode_token(family));
    set_families(structure, std::move(tokens));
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
    return std::tuple{rows, structure.magnetic->kept_iso, structure.magnetic->parent};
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

double cubic_traceless_su(const edi::Structure& structure, double parent_length) {
    const double a = structure.cell.length_a.uncertainty.get().number().value_or(0.0);
    const double b = structure.cell.length_b.uncertainty.get().number().value_or(0.0);
    const double c = structure.cell.length_c.uncertainty.get().number().value_or(0.0);
    return std::sqrt((4 * a * a + b * b + c * c) / 6) / parent_length;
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

void check_refusal(edi::Structure& child, std::vector<std::string> requested,
                   const std::string& reason) {
    const auto before = state(child);
    const auto positions = geometry(child);
    std::string message;
    try {
        set_families(child, std::move(requested));
    } catch (const std::invalid_argument& error) {
        message = error.what();
    }
    CAPTURE(message);
    CHECK_MESSAGE(message.find(reason) != std::string::npos,
                  "The complete family request refuses for the expected reason");
    CHECK_MESSAGE(state(child) == before,
                  "Refusal preserves the parent record, basis, values, Free flags and uncertainties");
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

TEST_CASE("Parent-record family selection converts all nuclear targets atomically") {
    const Scratch scratch;
    auto project = parent_record_project(scratch);
    auto& child = project.structure();
    const auto before = state(child);
    const auto physical = geometry(child);
    const double cubic_length = std::sqrt((4.1 * 4.1 + 4.0 * 4.0 + 3.9 * 3.9) / 3);
    const auto atom = edi::capture_structure_edit(project);
    set_families(child, {"displ", "occ", "strain"});
    REQUIRE_MESSAGE(child.mode_amplitudes.size() == 14,
                    "The cubic parent gives six displacement, two occupancy and six strain columns");
    check_geometry(child, physical);
    const std::array diagonal{4.1 / cubic_length - 1, 4.0 / cubic_length - 1,
                              3.9 / cubic_length - 1};
    // The cubic diagonal basis is the two traceless directions (2,-1,-1)
    // and (0,1,-1), followed by the trace direction (1,1,1).
    const std::array expected{(2 * diagonal[0] - diagonal[1] - diagonal[2]) / std::sqrt(6.0),
                              (diagonal[1] - diagonal[2]) / std::numbers::sqrt2,
                              (diagonal[0] + diagonal[1] + diagonal[2]) / std::numbers::sqrt3};
    const std::array ids{"strain.1", "strain.2", "strain.6"};
    for (std::size_t i = 0; i < ids.size(); ++i) {
        CAPTURE(ids[i]);
        CHECK_MESSAGE(std::abs(amplitude(child, ids[i]).value.get() - expected[i]) < 1e-10,
                      "The signed amplitude is the independent cubic strain projection");
    }
    amplitude(child, "strain.1").free = true;
    amplitude(child, "strain.1").uncertainty = crysta::Uncertainty::known(0.003);
    const auto fitted = state(child);
    const auto active = edi::capture_structure_edit(project);
    check_refusal(child, {"displ", "strain", "unknown-family"}, "unknown-family");
    check_refusal(child, {"mag"}, "magnetic structure");
    set_families(child, {});
    REQUIRE_MESSAGE(child.mode_amplitudes.empty(), "The empty selection clears every nuclear mode row");
    check_geometry(child, physical);
    edi::Edit::restore_structures(project, active)();
    CHECK_MESSAGE(state(project.structure()) == fitted,
                  "One Edit Undo restores all active amplitude rows with their signed values, Free and s.u.");
    edi::Edit::restore_structures(project, atom)();
    CHECK_MESSAGE(state(project.structure()) == before,
                  "One Edit Undo restores the original atom-based parameter and parent record state");
    auto fixed = measured_child(scratch, "fixed-sites.cif", "fixed-sites");
    auto& no_displacement = fixed.structure();
    set_families(no_displacement, {"occ"});
    amplitude(no_displacement, "occupancy.1").free = true;
    amplitude(no_displacement, "occupancy.1").uncertainty = crysta::Uncertainty::known(0.003);
    check_refusal(no_displacement, {"displ"}, "no displacive modes");

}

TEST_CASE("Clearing and restoring strain keeps sibling fit history in the parent-record basis") {
    const Scratch scratch;
    auto project = parent_record_project(scratch);
    auto& child = project.structure();
    set_families(child, {"occ", "strain"});
    auto& affected = amplitude(child, "strain.1");
    auto& sibling = amplitude(child, "occupancy.1");
    affected.free = true;
    affected.uncertainty = crysta::Uncertainty::known(0.003);
    sibling.free = true;
    sibling.uncertainty = crysta::Uncertainty::known(0.005);
    add_relation(project, affected, 3, "cell", "470");
    add_relation(project, sibling, 4, "occ", "740");
    (void)project.fit();
    REQUIRE_MESSAGE(project.fit_result.held(), "The native fit retains a real fit record");
    const auto old_affected = starts(affected);
    const auto old_sibling = starts(sibling);
    REQUIRE_MESSAGE((old_affected.first && old_affected.second.is_known() && old_sibling.first &&
                     old_sibling.second.is_known()),
                    "The fit records both independent starts and their s.u.");
    const auto sibling_state = values(sibling);
    const auto history = edi::capture_structure_edit(project);
    const auto fitted_state = state(child);
    const double dependent = project.experiment().background[3]->intensity.value.get();
    const double signed_fitted_strain = affected.value.get();
    select_family(child, "strain", false);
    child.cell.length_a.uncertainty = crysta::Uncertainty::known(0.065);
    // The parent record projects the original 4.1, 4.0, 3.9 Å cell onto a cube.
    const double parent_length = std::sqrt((4.1 * 4.1 + 4.0 * 4.0 + 3.9 * 3.9) / 3);
    const double predicted_su = cubic_traceless_su(child, parent_length);
    select_family(child, "strain", true);
    auto& moved = amplitude(child, "strain.1");
    const auto held = moved.value.get();
    CHECK_MESSAGE(std::abs(held - signed_fitted_strain) < 1e-10,
                  "An uncertainty-only edit retains the signed coefficient in the fitted basis");
    const auto propagated = moved.uncertainty.get();
    REQUIRE_MESSAGE(propagated.has_value(), "The new strain amplitude receives the current cell s.u.");
    CHECK_MESSAGE(std::abs(*propagated - predicted_su) < 1e-10,
                  "The edited strain s.u. follows the independent derivative in the retained cubic basis");
    CHECK_MESSAGE((!starts(moved).first && starts(moved).second.is_none()),
                  "The reactivated strain drops both old fit starts");
    CHECK_MESSAGE((starts(sibling) == old_sibling && values(sibling) == sibling_state),
                  "The live sibling retains its identity, values, Free, s.u. and fit history");
    CHECK_MESSAGE(std::ranges::none_of(project.aliases, [](const auto& row) {
                      return row->id.value() == "cell";
                  }), "A retired strain alias cannot bind to the newly built basis");
    project.calculate();
    CHECK_MESSAGE(std::abs(project.experiment().background[3]->intensity.value.get() -
                           dependent) < 1e-8, "Discarding the old alias preserves the dependent value");
    CHECK_MESSAGE(project.experiment().background[4]->intensity.dependence ==
                      edi::Dependence::Constrained, "An unchanged sibling relation remains bound");
    const auto output = scratch.root / "recreated-strain";
    edi::save_project(project, output.string());
    // The projected s.u. is in [0.010, 0.099], so iucr_99 uses a 0.001 step.
    REQUIRE_MESSAGE((predicted_su >= 0.010 && predicted_su <= 0.099),
                    "The independent strain s.u. exercises the thousandths place");
    const double saved_strain = std::round(held * 1000) / 1000;
    const auto su_digits = static_cast<int>(std::ceil(predicted_su * 1000));
    const double saved_su = su_digits / 1000.0;
    std::ostringstream strain_token;
    strain_token << std::fixed << std::setprecision(3) << saved_strain << '(' << su_digits << ')';
    CHECK_MESSAGE(read(output / "structures/parent-record-control.edi").find(strain_token.str()) !=
                      std::string::npos, "ADR-0092 iucr_99 writes the strain value and its two-digit s.u.");
    auto reopened = edi::load_project(output.string());
    auto& reopened_strain = amplitude(reopened.structure(), "strain.1");
    CHECK_MESSAGE((reopened_strain.value.get() == saved_strain &&
                   reopened_strain.uncertainty.get() == saved_su),
                  "The reopened strain reads back the independently rounded value and s.u.");
    CHECK_MESSAGE(starts(amplitude(reopened.structure(), "occupancy.1")) == old_sibling,
                  "The sibling fit history survives reopening the selected families");
    CHECK_MESSAGE(!edi::undo_fit(reopened).was_no_op, "Fit Undo restores the unaffected occupancy start");
    CHECK_MESSAGE(std::abs(amplitude(reopened.structure(), "occupancy.1").value.get() -
                           *old_sibling.first) < print_half_step,
                  "Fit Undo restores the sibling's original value");
    CHECK_MESSAGE(reopened_strain.value.get() == saved_strain,
                  "Fit Undo keeps the persisted strain value in the new basis");
    moved.uncertainty = crysta::Uncertainty::none();
    for (const bool free : {false, true}) {
        CAPTURE(free);
        moved.free = free;
        const auto exact_output = scratch.root / (free ? "free-strain" : "fixed-strain");
        edi::save_project(project, exact_output.string());
        auto exact = edi::load_project(exact_output.string());
        const auto& exact_strain = amplitude(exact.structure(), "strain.1");
        CHECK_MESSAGE(
            (exact_strain.value.get() == held && exact_strain.uncertainty.get().is_none() &&
             exact_strain.free.get() == free),
            "Strain without s.u. reopens exactly and retains its Free state");
    }
    edi::Edit::restore_structures(project, history)();
    CHECK_MESSAGE((state(project.structure()) == fitted_state && project.constraints.size() == 2),
                  "Edit Undo restores the original fitting state and relations together");
}

TEST_CASE("Clearing and restoring one mode family preserves a fitted sibling history") {
    const Scratch scratch;
    auto project = parent_record_project(scratch);
    auto& child = project.structure();
    set_families(child, {"displ", "strain"});
    auto& strain = amplitude(child, "strain.1");
    strain.free = true;
    strain.uncertainty = crysta::Uncertainty::known(0.003);
    (void)project.fit();
    const auto before = starts(strain);
    REQUIRE_MESSAGE((before.first && before.second.is_known()),
                    "The measured strain fit retains a value and s.u.");
    const auto physical = geometry(child);
    select_family(child, "displacive", false);
    check_geometry(child, physical);
    select_family(child, "displacive", true);
    check_geometry(child, physical);
    CHECK_MESSAGE(starts(strain) == before,
                  "Clearing and restoring positions leaves the live strain sibling and its starts intact");
    const auto output = scratch.root / "restored-displacement";
    edi::save_project(project, output.string());
    auto reopened = edi::load_project(output.string());
    CHECK_MESSAGE(starts(amplitude(reopened.structure(), "strain.1")) == before,
                  "The preserved sibling start survives file reopen");
    CHECK_MESSAGE(!edi::undo_fit(reopened).was_no_op, "Fit Undo restores the sibling after reopen");
    CHECK_MESSAGE(std::abs(amplitude(reopened.structure(), "strain.1").value.get() -
                           *before.first) < print_half_step,
                  "Fit Undo uses the unchanged strain basis");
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
    fitted.uncertainty = crysta::Uncertainty::known(0.005);
    project.minimizer_max_iterations = 2;
    (void)project.fit();
    const auto start = starts(amplitude(child, number));
    REQUIRE_MESSAGE((project.fit_result.held() && start.first && start.second.is_known()),
                    "The one-variable D1B fit retains its magnetic value and s.u. start");
    select_family(child, "displacive", false);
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

void clear_fit_state(edi::Project& project) {
    for (auto* parameter : project.parameters()) {
        parameter->free = false;
        parameter->start_value = std::nullopt;
        parameter->start_uncertainty = crysta::Uncertainty::none();
    }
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

TEST_CASE("WISH reactivates all distortion families from its authored reference after reopen") {
    const Scratch scratch;
    const auto input = fixtures / "symmetry_mode_fitting/wish";
    for (const auto& source : std::filesystem::directory_iterator(input / "source")) {
        if (source.path().extension() != ".pcr") {
            std::filesystem::copy_file(source.path(), scratch.root / source.path().filename());
        }
    }
    auto control = read(input / "fixed/input.pcr");
    constexpr std::string_view count = "0 !Number of varied parameters";
    const auto count_at = control.find(count);
    REQUIRE_MESSAGE(count_at != std::string::npos, "The fixed WISH control declares zero varied parameters");
    // Match the source PCR's parameter-count comment, as in wish_reference.py.
    control.replace(count_at, count.size(), "0 !Number of refined parameters");
    const auto staged = scratch.root / "wish.pcr";
    std::ofstream(staged) << control;
    auto project = edi::import_project(staged.string());
    project.su_rule = "iucr_99";
    auto& child = named_structure(project, "Ho2BaCuO5");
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
    amplitude(child, "magnetic.2").uncertainty = crysta::Uncertainty::known(0.01);
    amplitude(child, "displacive.1").free = true;
    project.fit_joint();
    const auto fitted = magnetic_amplitudes(child);
    const auto fitted_moments = moment_components(child);
    const auto magnetic_start = starts(amplitude(child, "magnetic.2"));
    REQUIRE_MESSAGE((fitted.size() == 18 && !fitted_moments.empty() && magnetic_start.first &&
                     magnetic_start.second.is_known()),
                    "The bank fit retains a magnetic value and s.u. start");
    for (const auto* id : {"magnetic.2", "displacive.1"}) {
        const auto persisted = edi::named_parameter(project, &amplitude(child, id), 256);
        REQUIRE_MESSAGE(persisted.has_value(), "The fitted WISH mode has a persisted name");
        edi::ParameterAlias alias;
        alias.id = id == std::string_view{"magnetic.2"} ? "moment_mode" : "position_mode";
        alias.parameter_unique_name = *persisted;
        project.aliases.push_back(std::move(alias));
    }
    const auto& magnetic = amplitude(child, "magnetic.2");
    const auto su = magnetic.uncertainty.get();
    REQUIRE_MESSAGE((su.is_known() && std::isfinite(*su) && *su > 0),
                    "The free magnetic amplitude has a positive fitted s.u. for save rounding");
    // ADR-0092 iucr_99 rounds the s.u. up to two digits and the value to that decimal place.
    double place = std::pow(10.0, std::floor(std::log10(*su)) - 1.0);
    if (std::ceil(*su / place) >= 100.0) {
        place *= 10.0;
    }
    const double rounded = std::round(magnetic.value.get() / place) * place;
    REQUIRE_MESSAGE((rounded != 0.0 && rounded != magnetic.value.get()),
                    "WISH exercises nonzero rounding of the fitted magnetic amplitude");
    // Change only the fitted coefficient in a copy, independent of the save/load path.
    auto rounded_reference = project;
    auto& reference_child = named_structure(rounded_reference, "Ho2BaCuO5");
    amplitude(reference_child, "magnetic.2").value = rounded;
    rounded_reference.calculate();
    const auto expected_moments = moment_components(reference_child);
    const auto wish_with_fit = edi::capture_structure_edit(project);
    const auto fitted_geometry = geometry(child);
    set_families(child, {"mag"});
    CHECK_MESSAGE(magnetic_amplitudes(child) == fitted,
                  "Clearing all nuclear families keeps the fitted magnetic amplitudes and flags");
    for (const auto* family : families) {
        CAPTURE(family);
        CHECK_MESSAGE(count_family(child, family) == 0,
                      "The complete list clears every nuclear family before saving");
    }
    const auto output = scratch.root / "wish-cleared";
    edi::save_project(project, output.string());
    auto reopened = edi::load_project(output.string());
    auto& saved = named_structure(reopened, "Ho2BaCuO5");
    REQUIRE_MESSAGE(starts(amplitude(saved, "magnetic.2")) == magnetic_start,
                    "The real magnetic fit history survives the cleared structure's save and reopen");
    CHECK_MESSAGE(std::abs(amplitude(saved, "magnetic.2").value.get() - rounded) < 1e-12,
                  "The reopened WISH amplitude matches the expected ADR-0092 rounding");
    reopened.calculate();
    const auto reopened_moments = moment_components(saved);
    REQUIRE_MESSAGE(reopened_moments.size() == fitted_moments.size(),
                    "Reopening preserves the independently identified WISH moment sites");
    REQUIRE_MESSAGE(expected_moments.size() == fitted_moments.size(),
                    "Rounding the fitted amplitude preserves the original magnetic site count");
    for (const auto& [id, components] : reopened_moments) {
        CAPTURE(id);
        REQUIRE_MESSAGE(fitted_moments.contains(id), "Reopening retains the original magnetic site");
        REQUIRE_MESSAGE(expected_moments.contains(id), "The rounded reference retains that site");
        for (std::size_t axis = 0; axis < components.size(); ++axis) {
            CAPTURE(axis);
            CHECK_MESSAGE(std::abs(components[axis] - expected_moments.at(id)[axis]) <
                              2 * print_half_step,
                          "Save and reopen preserve the fitted moment with ADR-0092 rounding");
        }
    }
    const auto reopened_magnetic = magnetic_amplitudes(saved);
    const auto reopened_geometry = geometry(saved);
    // The full orthogonal Cartesian, occupancy and monoclinic-cell dimensions
    // of the captured 18-site child are 54, 18 and 4 respectively.
    constexpr std::array<std::size_t, 3> sizes{54, 18, 4};
    for (std::size_t i = 0; i < families.size(); ++i) {
        CAPTURE(std::string_view(families[i]));
        REQUIRE_NOTHROW_MESSAGE(select_family(saved, families[i], true),
                                "The reopened WISH structure reactivates this family from its authored reference");
        CHECK_MESSAGE(count_family(saved, families[i]) == sizes[i],
                      "The reactivated family spans the independently counted physical directions");
        CHECK_MESSAGE(magnetic_amplitudes(saved) == reopened_magnetic,
                      "Reactivating one nuclear family preserves magnetic values, flags, s.u. and fit starts");
        check_geometry(saved, reopened_geometry);
    }
    reopened.calculate();
    const auto restored_moments = moment_components(saved);
    REQUIRE_MESSAGE(restored_moments.size() == reopened_moments.size(),
                    "Reactivation preserves the independently identified WISH moment sites");
    for (const auto& [id, components] : reopened_moments) {
        CAPTURE(id);
        REQUIRE_MESSAGE(restored_moments.contains(id), "The reopened magnetic site survives reactivation");
        for (std::size_t axis = 0; axis < components.size(); ++axis) {
            CAPTURE(axis);
            CHECK_MESSAGE(std::abs(components[axis] - restored_moments.at(id)[axis]) < 2 * print_half_step,
                          "All three reactivations preserve the reopened magnetic moment component");
        }
    }
    CHECK_MESSAGE(!edi::undo_fit(reopened).was_no_op, "Fit Undo uses the surviving magnetic start");
    CHECK_MESSAGE(std::abs(amplitude(saved, "magnetic.2").value.get() - *magnetic_start.first) <
                      1e-8, "Fit Undo restores the original magnetic amplitude");

    edi::Edit::restore_structures(project, wish_with_fit)();
    auto& mixed = named_structure(project, "Ho2BaCuO5");
    check_geometry(mixed, fitted_geometry);
    const auto positions = geometry(mixed);
    const auto before_kind = state(mixed);
    REQUIRE_MESSAGE((count_family(mixed, "magnetic") == 18 && count_family(mixed, "displacive") > 0),
                    "The original fitted WISH phase is mixed");
    // The atoms' own space group needs other axes, and a held fit is not carried into them.
    CHECK_THROWS_WITH_AS_MESSAGE(edi::Edit::structure_magnetic(mixed, false)(),
                                 doctest::Contains("the structure holds a fit's state"), std::invalid_argument,
                                 "Crystal in other axes is refused while the structure holds a fit");
    CHECK_MESSAGE((edi::structure_magnetic(mixed) && state(mixed) == before_kind && project.aliases.size() == 2),
                  "The refused switch leaves the fitted structure and its aliases as they were");
    check_geometry(mixed, positions);
    clear_fit_state(project);
    // The pattern without moments, from the magnetic structure itself.
    auto without_moments = project;
    for (const auto& row : named_structure(without_moments, "Ho2BaCuO5").mode_amplitudes) {
        if (row->type() == "magnetic") row->value.value = 0.0;
    }
    without_moments.calculate();
    const auto& nuclear_pattern_column = without_moments.experiments.front()->data->intensity_calc;
    const std::vector<double> nuclear_pattern(nuclear_pattern_column.begin(), nuclear_pattern_column.end());
    const auto sites = mixed.atom_sites.size();
    edi::Edit::structure_magnetic(mixed, false)();
    CHECK_MESSAGE((!edi::structure_magnetic(mixed) && mixed.atom_site_moment.empty() &&
                   mixed.mode_amplitudes.empty()),
                  "Crystal materializes WISH's displaced sites when its old basis no longer fits");
    CHECK_MESSAGE(mixed.atom_sites.size() == sites, "The new axes keep every displaced site");
    CHECK_MESSAGE(project.aliases.empty(),
                  "Crystal removes aliases for the materialized magnetic and distortion modes");
    project.calculate();
    const auto& crystal_pattern_column = project.experiments.front()->data->intensity_calc;
    const std::vector<double> crystal_pattern(crystal_pattern_column.begin(), crystal_pattern_column.end());
    REQUIRE_MESSAGE((!nuclear_pattern.empty() && crystal_pattern.size() == nuclear_pattern.size()),
                    "Both descriptions of the crystal calculate the measured window");
    const double highest = *std::ranges::max_element(nuclear_pattern);
    double largest = 0;
    for (std::size_t i = 0; i < nuclear_pattern.size(); ++i)
        largest = std::max(largest, std::abs(crystal_pattern[i] - nuclear_pattern[i]));
    CHECK_MESSAGE(largest <= 1e-6 * highest,
                  "The crystal in its own axes gives the pattern of the structure without moments");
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
    select_family(restored, "displacive", false);
    REQUIRE_MESSAGE(restored.mode_amplitudes.size() == 18,
                    "Removing the distortion leaves only WISH's magnetic modes");
    clear_fit_state(project);
    edi::Edit::structure_magnetic(restored, false)();
    CHECK_MESSAGE((!edi::structure_magnetic(restored) && restored.mode_amplitudes.empty()),
                  "Crystal drops magnetic-only mode rows and reaches Atom-based");
}

TEST_CASE("Fixed mode uncertainties propagate through conversion and project reopen") {
    const Scratch scratch;
    for (const std::string family : {"displacive", "occupancy", "strain", "magnetic"}) {
        CAPTURE(family);
        const bool magnetic = family == "magnetic";
        auto project = magnetic ? measured_child(scratch, magnetic_capture) : parent_record_project(scratch);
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
        select_family(child, family, false);
        const auto physical = physical_parameters(child);
        REQUIRE_MESSAGE(!physical.empty(), "The chosen family has independently measured physical targets");
        constexpr double target_su = 0.0065;
        for (auto* parameter : physical) parameter->uncertainty = target_su;
        // The cubic parent of the authored 4.1, 4.0, 3.9 Å fixture has the RMS edge.
        // Project the authored target s.u. once. The later suspension exposes cell s.u.
        // propagated from these same coefficients and supplies no independent new inputs.
        const double parent_length = std::sqrt((4.1 * 4.1 + 4.0 * 4.0 + 3.9 * 3.9) / 3);
        const double predicted_su = cubic_traceless_su(child, parent_length);

        const auto informed = [&](const edi::Structure& structure) {
            return std::ranges::find_if(structure.mode_amplitudes, [&](const auto& row) {
                return row->type() == family &&
                       row->value.uncertainty.get().number().value_or(0) > 0.0;
            });
        };
        select_family(child, family, true);
        const auto first = informed(child);
        REQUIRE_MESSAGE(first != child.mode_amplitudes.end(),
                        "Decomposing the physical targets gives this family a positive s.u.");
        const auto original_id = (*first)->id.value();
        const auto original_coefficient = (*first)->value.value.get();
        const auto original_su = (*first)->value.uncertainty.get();
        if (family == "strain") {
            CHECK_MESSAGE(std::abs(*original_su - predicted_su) < 1e-10,
                          "The authored cell s.u. follows the independent cubic derivative");
        }
        (*first)->value.start_value = original_coefficient + 0.25;
        (*first)->value.start_uncertainty = crysta::Uncertainty::known(0.8);

        select_family(child, family, false);
        select_family(child, family, true);
        const auto& moved = amplitude(child, original_id);
        CHECK_MESSAGE(std::abs(moved.value.get() - original_coefficient) < 1e-10,
                      "An unchanged inverse restores the same signed coefficient in every family");
        const auto sigma = moved.uncertainty.get();
        CHECK_MESSAGE(sigma == original_su,
                      "An unchanged inverse restores the same optional coefficient s.u.");
        CHECK_MESSAGE((!moved.free.get() && !starts(moved).first &&
                       starts(moved).second.is_none() && sigma.number().value_or(0.8) < 0.8),
                      "The reactivated fixed amplitude has current s.u. and no old fit start");
        project.calculate();
        const auto output = scratch.root / family;
        edi::save_project(project, output.string());
        auto reopened = edi::load_project(output.string());
        auto& saved = reopened.structure();
        const auto& fixed = amplitude(saved, original_id);
        CHECK_MESSAGE(
            (fixed.uncertainty.get() == sigma && !fixed.free.get() && !starts(fixed).first &&
             starts(fixed).second.is_none()),
            "The saved fixed amplitude restores the fresh positive s.u. and no fit start");
        select_family(saved, family, false);
        CHECK_MESSAGE(
            std::ranges::any_of(physical_parameters(saved),
                                [](const auto* parameter) {
                                    return parameter->uncertainty.get().number().value_or(0) > 0.0;
                                }),
            "Clearing the mode family propagates s.u. back to its physical targets");
    }
}

TEST_CASE("Text Apply keeps the embedded parent and invalidates only an edited basis") {
    const Scratch scratch;
    auto project = parent_record_project(scratch);
    auto& child = project.structure();
    const auto phase = child.name.value();
    set_families(child, {"occ", "strain"});
    amplitude(child, "strain.6").value = 0.0;
    project.calculate();
    fix_all(project);
    for (const auto* id : {"strain.1", "occupancy.1"}) {
        auto& parameter = amplitude(child, id);
        parameter.free = true;
        parameter.uncertainty = crysta::Uncertainty::known(0.003);
    }
    project.fit();
    const auto changed_start = starts(amplitude(child, "strain.1"));
    const auto sibling_start = starts(amplitude(child, "occupancy.1"));
    REQUIRE_MESSAGE((changed_start.first && changed_start.second.is_known() &&
                     sibling_start.first && sibling_start.second.is_known()),
                    "Both selected families have real starts before Text Apply");
    const auto parent_record = child.magnetic->parent;
    const auto sibling = values(amplitude(child, "occupancy.1"));
    add_relation(project, amplitude(child, "strain.1"), 3, "cell", "470");
    auto experiment_edit = edi::block_edi_text(project, edi::BlockKind::EXPERIMENT, "d20");
    constexpr std::string_view old_wavelength = "_instrument.setup_wavelength 1.87";
    const auto wavelength = experiment_edit.find(old_wavelength);
    REQUIRE_MESSAGE(wavelength != std::string::npos, "The D20 bank prints its measured wavelength");
    experiment_edit.replace(wavelength, old_wavelength.size(), "_instrument.setup_wavelength 1.872");
    auto parsed = edi::project_with_file_text(project, "experiments/d20.edi", experiment_edit);
    edi::Edit::replace_project(project, std::move(parsed))();
    auto& retained = project.structure();
    CHECK_MESSAGE((&retained == &child && retained.magnetic->parent == parent_record &&
                   starts(amplitude(retained, "strain.1")) == changed_start),
                  "An unrelated Text Apply preserves the child, embedded parent and strain start");
    CHECK_MESSAGE((project.experiment().instrument.setup_wavelength &&
                   project.experiment().instrument.setup_wavelength->value.get() == 1.872),
                  "Text Apply installs the actual experiment edit");

    std::string replacement = edi::block_edi_text(project, edi::BlockKind::STRUCTURE, phase);
    // Flip every coefficient of the first traceless direction, then
    // reverse its signed amplitude to keep the independent cell unchanged.
    const auto data_row = [](std::string_view text, const std::string& tag) {
        const auto header = text.find(tag + "\n");
        REQUIRE_MESSAGE(header != std::string_view::npos, "The selected strain has a written basis table");
        auto row = header + tag.size() + 1;
        while (text[row] == '_') row = text.find('\n', row) + 1;
        return row;
    };
    const auto toggle_sign = [](std::string& text, std::size_t token) {
        if (text[token] == '-') text.erase(token, 1);
        else text.insert(token, "-");
    };
    std::size_t changed_coefficients = 0;
    for (auto row = data_row(replacement, "_iso_strainmodematrix_value");
         replacement[row] != '\n'; row = replacement.find('\n', row) + 1) {
        const auto end = replacement.find('\n', row);
        std::istringstream tokens(replacement.substr(row, end - row));
        int index = 0;
        int column = 0;
        tokens >> index >> column;
        if (column == 1) {
            toggle_sign(replacement, replacement.find_last_of(" \t", end - 1) + 1);
            ++changed_coefficients;
        }
    }
    REQUIRE_MESSAGE(changed_coefficients == 3,
                    "The first cubic traceless column has three diagonal coefficients");
    const auto amplitude_row = data_row(replacement, "_iso_strainmode_value");
    const auto end = replacement.find('\n', amplitude_row);
    auto value_last = replacement.find_last_not_of(" \t", end - 1);
    const auto value_header = replacement.find("_iso_strainmode_value\n");
    if (replacement.substr(value_header, amplitude_row - value_header).find("_uncertainty") !=
        std::string::npos) {
        const auto su_first = replacement.find_last_of(" \t", value_last);
        value_last = replacement.find_last_not_of(" \t", su_first);
    }
    toggle_sign(replacement, replacement.find_last_of(" \t", value_last) + 1);

    const auto previous = project;
    const auto physical = geometry(retained);
    std::vector<std::string> changed_modes;
    auto edited = edi::project_with_file_text(project, edi::entity_path("", "structure", phase),
                                             replacement, edi::WarningSink{}, &changed_modes);
    CHECK_MESSAGE(changed_modes == std::vector<std::string>{"strain"},
                  "The same-count signed basis edit changes strain alone");
    edi::Edit::replace_project(project, std::move(edited))();
    auto& after = project.structure();
    CHECK_MESSAGE(after.magnetic->parent == parent_record,
                  "Replacing the basis preserves the structure's own parent record");
    CHECK_MESSAGE(
        (!starts(amplitude(after, "strain.1")).first &&
         starts(amplitude(after, "strain.1")).second.is_none() && project.constraints.empty()),
        "Text replacement drops the changed family's start and its old relation");
    CHECK_MESSAGE((starts(amplitude(after, "occupancy.1")) == sibling_start &&
                   values(amplitude(after, "occupancy.1")) == sibling),
                  "Text replacement preserves the unaffected occupancy state");
    project.calculate();
    for (std::size_t axis = 0; axis < 3; ++axis) {
        CAPTURE(axis);
        CHECK_MESSAGE(std::abs(geometry(after)[axis] - physical[axis]) < 3e-5,
                      "Compensating the basis sign preserves cell lengths to file precision");
    }
    const auto output = scratch.root / "text-reopen";
    edi::save_project(project, output.string());
    auto reopened = edi::load_project(output.string());
    auto& saved = reopened.structure();
    const auto held = amplitude(saved, "strain.1").value.get();
    CHECK_MESSAGE(saved.magnetic->parent == parent_record,
                  "Reopen uses the unchanged embedded parent record");
    CHECK_MESSAGE(!edi::undo_fit(reopened).was_no_op, "Fit Undo restores an unaffected fitted sibling");
    CHECK_MESSAGE((amplitude(saved, "strain.1").value.get() == held &&
                   std::abs(amplitude(saved, "occupancy.1").value.get() - *sibling_start.first) <
                       print_half_step), "Fit Undo restores only amplitudes with starts in the live basis");
    edi::Edit::replace_project(project, previous)();
    CHECK_MESSAGE((project.structure().magnetic->parent == parent_record &&
                   starts(amplitude(project.structure(), "strain.1")) == changed_start &&
                   project.constraints.size() == 1),
                  "Edit Undo restores the previous basis, matching fit start and relation");

    auto reduced = edi::block_edi_text(project, edi::BlockKind::STRUCTURE, phase);
    const auto count = reduced.find("_iso_strainmode_number 6");
    REQUIRE_MESSAGE(count != std::string::npos, "The cubic witness prints six strain columns");
    reduced[count + std::string_view{"_iso_strainmode_number "}.size()] = '5';
    REQUIRE_MESSAGE(std::abs(amplitude(project.structure(), "strain.6").value.get()) < 1e-10,
                    "The held trace column is zero and can be dropped without moving the cell");
    for (const std::string tag : {"_iso_strainmode_value", "_iso_strainmodenorm_value",
                                  "_iso_strainmodematrix_value"}) {
        const auto header = reduced.find(tag + "\n");
        REQUIRE_MESSAGE(header != std::string::npos, "The independent strain loop is written");
        auto row = header + tag.size() + 1;
        bool erased = false;
        while (row < reduced.size() && reduced[row] != '\n') {
            const auto end = reduced.find('\n', row);
            std::istringstream tokens(reduced.substr(row, end - row));
            int number = 0;
            tokens >> number;
            if (tag == "_iso_strainmodematrix_value") tokens >> number;
            if (number == 6) {
                reduced.erase(row, end - row + 1);
                erased = true;
            } else {
                row = end + 1;
            }
        }
        REQUIRE_MESSAGE(erased, "The written loop contains the independently zero sixth column");
    }
    auto shrunk = edi::project_with_file_text(project, edi::entity_path("", "structure", phase),
                                             reduced);
    CHECK_MESSAGE(count_family(shrunk.structure(), "strain") == 5,
                  "Text accepts an independently changed number of basis columns");
    CHECK_MESSAGE(starts(amplitude(shrunk.structure(), "occupancy.1")) == sibling_start,
                  "A changed column count keeps an unaffected sibling fit start");
    CHECK_MESSAGE(!starts(amplitude(shrunk.structure(), "strain.1")).first,
                  "A changed column count invalidates the old strain start");
}

TEST_CASE("Spherical-only and component-only moment fits persist their starts for Fit Undo") {
    const Scratch scratch;
    for (const bool spherical : {true, false}) {
        CAPTURE(spherical);
        const auto label = std::string(spherical ? "spherical" : "component");
        auto project = load_spherical_fit_copy(scratch, label);
        auto& moment = *project.structure().atom_site_moment.front();
        moment.spherical_form = spherical;
        fix_all(project);
        // A kept uncertainty on a fixed parameter can also create a fit start
        // when a fit clears that uncertainty. Start with a moment-only snapshot.
        for (const auto& slot : edi::named_slots(project)) {
            slot.parameter->uncertainty = crysta::Uncertainty::none();
            slot.parameter->start_value = std::nullopt;
            slot.parameter->start_uncertainty = crysta::Uncertainty::none();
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
        REQUIRE_MESSAGE((start.first && start.second.is_known()),
                        "Moment-only fit captures a value and s.u. start");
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
                       active.uncertainty.get() == crysta::Uncertainty::known(initial_su)),
                      "Fit Undo restores the original moment value and s.u.");
    }
}

TEST_CASE("Crystal and Grey preserve a compatible nuclear mode basis") {
    const Scratch scratch;
    auto project = parent_record_project(scratch);
    auto& child = project.structure();
    set_families(child, {"displ", "occ", "strain"});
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
    // An independent one-site occupancy basis on the O1 mirror orbit.
    // The four equivalent sites give a norm of 1/2 for the unit column.
    auto project = measured_child(scratch, magnetic_capture, "isodistort-output", R"(
_iso_occupancymode_number 1
loop_
_iso_occupancymode_ID
_iso_occupancymode_label
_iso_occupancymode_value
1 O1-occupancy 0
loop_
_iso_occupancymodenorm_ID
_iso_occupancymodenorm_value
1 0.5
loop_
_iso_deltaoccupancy_ID
_iso_deltaoccupancy_label
_iso_deltaoccupancy_value
1 O1_1_do 0
loop_
_iso_occupancy_label
_iso_occupancy_formula
O1_1_occ '1 + O1_1_do'
loop_
_iso_occupancymodematrix_row
_iso_occupancymodematrix_col
_iso_occupancymodematrix_value
1 1 1
)");
    auto& child = project.structure();
    const auto phase = child.name.value();
    fix_all(project);
    for (const auto* id : {"magnetic.2", "occupancy.1"}) {
        auto& parameter = amplitude(child, id);
        parameter.free = true;
        parameter.uncertainty = crysta::Uncertainty::known(0.003);
    }
    add_relation(project, amplitude(child, "magnetic.2"), 3, "moment", "470");
    add_relation(project, amplitude(child, "occupancy.1"), 4, "occ", "740");
    project.fit();
    const auto magnetic = starts(amplitude(child, "magnetic.2"));
    const auto occupancy = starts(amplitude(child, "occupancy.1"));
    REQUIRE_MESSAGE((magnetic.first && magnetic.second.is_known() && occupancy.first &&
                     occupancy.second.is_known()),
                    "The D20 fit retains starts for both independent families");
    const auto parent_record = child.magnetic->parent;
    const auto sibling = values(amplitude(child, "occupancy.1"));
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
    CHECK_MESSAGE((retained.magnetic->parent == parent_record &&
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
        CHECK_MESSAGE((after.magnetic->parent == parent_record),
                      "Editing the magnetic basis preserves the sibling embedded parent record");
        CHECK_MESSAGE((starts(amplitude(after, "occupancy.1")) == occupancy &&
                       values(amplitude(after, "occupancy.1")) == sibling &&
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
        CHECK_MESSAGE((!invalidated.first && invalidated.second.is_none() &&
                       !has_alias(model, "moment") && !has_relation(model, "moment_constraint")),
                      "A changed magnetic mapping loses both old starts and its old relation");
        const auto output = scratch.root / (swap_targets ? "row-label-swap" : "matrix-sign-change");
        edi::save_project(model, output.string());
        auto reopened = edi::load_project(output.string());
        auto& saved = named_structure(reopened, phase);
        const double held = amplitude(saved, "magnetic.2").value.get();
        CHECK_MESSAGE(!edi::undo_fit(reopened).was_no_op, "Fit Undo restores the unaffected occupancy fit");
        CHECK_MESSAGE((amplitude(saved, "magnetic.2").value.get() == held &&
                       std::abs(amplitude(saved, "occupancy.1").value.get() - *occupancy.first) <
                           print_half_step), "Fit Undo applies only starts in the live basis");
        edi::Edit::replace_project(model, project)();
        auto& undone = named_structure(model, phase);
        CHECK_MESSAGE((undone.magnetic->parent == parent_record &&
                       starts(amplitude(undone, "magnetic.2")) == magnetic &&
                       has_alias(model, "moment") && has_relation(model, "moment_constraint")),
                      "One Edit Undo restores the previous fit history, relation and parent");
        check_magnetic_targets(model, phase, "Co1_1", 0.2);
    }
}

namespace {

void check_fixed_amplitude_uncertainties() {
    const Scratch scratch;
    for (bool magnetic : {false, true}) {
        CAPTURE(magnetic);
        auto project = magnetic ? measured_child(scratch, magnetic_capture) : parent_record_project(scratch);
        auto& child = project.structure();
        const auto phase = child.name.value();
        if (!magnetic) set_families(child, {"displ", "occ", "strain"});
        for (const auto& row : child.mode_amplitudes) {
            row->value.free = false;
            row->value.uncertainty = crysta::Uncertainty::none();
        }
        const std::vector<std::string> all_families = magnetic
            ? std::vector<std::string>{"magnetic"}
            : std::vector<std::string>{"displacive", "occupancy", "strain"};
        constexpr double positive_su = 0.03125;
        const auto structure_file = edi::entity_path("", "structure", phase);
        for (int stage = 0; stage <= 2; ++stage) {
            CAPTURE(stage);
            for (const std::string family : all_families) {
                if (stage == 1)
                    amplitude(child, family + ".1").uncertainty = crysta::Uncertainty::known(0.0);
                if (stage == 2) amplitude(child, family + ".2").uncertainty = positive_su;
            }
            const auto output = scratch.root / (phase + "-fixed-state-" + std::to_string(stage));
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
                const auto repeat = scratch.root / (phase + "-all-absent-repeat");
                edi::save_project(reopened, repeat.string());
                CHECK_MESSAGE(read(repeat / structure_file) == written,
                              "An all-absent fixed mode s.u. structure is byte-stable on resave");
            }
        }
    }
}

enum class CompanionFields { Absent, Mixed, Blank, BlankCell, BlankSite, OneCell, OneSite };

std::filesystem::path fixed_target_input(const Scratch& scratch, const std::string& name, bool raw,
                                         CompanionFields fields) {
    const auto structure_file = edi::entity_path("", "structure", "companions");
    const auto directory = scratch.root / name;
    std::filesystem::create_directories(directory / "structures");
    std::filesystem::create_directories(directory / "experiments");
    std::ofstream(directory / "project.edi")
        << "_edi.schema_version 3\n_metadata.name Companions\n";
    auto bank = read(fixtures / "magnetic_pnma/experiment.edi");
    const auto phase = bank.find("\ncosio ");
    const auto grid = bank.find("\nloop_\n_data.two_theta");
    REQUIRE_MESSAGE((phase != std::string::npos && grid != std::string::npos),
                    "The D20 control contains a measured bank and its declared phase");
    bank.resize(grid);
    bank.replace(phase + 1, 5, "companions");
    bank +=
        "\nloop_\n_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n"
        "20 100 10\n30 100 10\n40 100 10\n50 100 10\n60 100 10\n";
    std::ofstream(directory / "experiments/d20.edi") << bank;
    std::ofstream structure(directory / structure_file);
    structure << "data_companions\n";
    if (raw) {
        structure << R"(_space_group_name_H-M_alt 'P 1'
_cell_length_a 4
_cell_length_b 5
_cell_length_c 6
_cell_angle_alpha 90
_cell_angle_beta 90
_cell_angle_gamma 90
)";
    } else {
        structure << R"(_edi.schema_version 3
_space_group.name_h_m 'P 1'
_cell.length_a 4
_cell.length_b 5
_cell.length_c 6
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
)";
    }
    const bool declared = fields != CompanionFields::Absent;
    const bool mixed = fields == CompanionFields::Mixed;
    const bool site_fields = declared && fields != CompanionFields::BlankCell;
    if (declared) structure << "_edi_structure.mode_families .\n";
    if (declared && fields != CompanionFields::BlankSite) {
        structure << "_edi_cell.length_a_uncertainty "
                  << (mixed || fields == CompanionFields::OneCell ? ".0125" : ".") << '\n'
                  << "_edi_cell.length_b_uncertainty " << (mixed ? "0" : ".") << '\n';
    }
    if (raw) {
        structure << R"(loop_
_atom_site_label
_atom_site_type_symbol
_atom_site_fract_x
_atom_site_fract_y
_atom_site_fract_z
_atom_site_occupancy
_atom_site_U_iso_or_equiv
)";
    } else {
        structure << R"(loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
)";
    }
    if (site_fields) {
        structure << "_edi_atom_site.occupancy_uncertainty\n"
                     "_edi_atom_site.fract_x_uncertainty\n";
    }
    const auto* adp_type = raw ? "" : " Uiso";
    const auto* first_su = mixed                                ? " .0625 .0025"
                           : fields == CompanionFields::OneSite ? " .0625 ."
                                                                : " . .";
    structure << "C1 C .21 .22 .23 .8 .01" << adp_type << (site_fields ? first_su : "") << '\n'
              << "O1 O .31 .32 .33 .9 .01" << adp_type
              << (site_fields ? (mixed ? " 0 0" : " . .") : "") << '\n'
              << "O2 O .41 .42 .43 .95 .01" << adp_type << (site_fields ? " . ." : "") << '\n';
    return directory;
}

void check_fixed_companions_without_modes() {
    const Scratch scratch;
    const auto structure_file = edi::entity_path("", "structure", "companions");
    const auto check_companions = [](edi::Project& project) {
        const auto& structure = project.structure();
        CHECK_MESSAGE((structure.mode_families.empty() && structure.mode_amplitudes.empty()),
                      "The project stays atom-based without an active or held basis");
        CHECK_MESSAGE(
            (structure.cell.length_a.uncertainty.get() == crysta::Uncertainty::known(0.0125) &&
             structure.cell.length_b.uncertainty.get() == crysta::Uncertainty::known(0.0) &&
             !structure.cell.length_a.free.get() && !structure.cell.length_b.free.get()),
            "Fixed scalar cell companions preserve independent positive and zero values");
        const std::array expected_values{0.8, 0.9, 0.95};
        const std::array expected_su{crysta::Uncertainty::known(0.0625),
                                     crysta::Uncertainty::known(0.0), crysta::Uncertainty::none()};
        const std::array coordinate_su{crysta::Uncertainty::known(0.0025),
                                       crysta::Uncertainty::known(0.0),
                                       crysta::Uncertainty::none()};
        REQUIRE_MESSAGE(structure.atom_sites.size() == expected_values.size(),
                        "The project retains all three independently authored sites");
        for (std::size_t i = 0; i < expected_values.size(); ++i) {
            CAPTURE(i);
            const auto& site = *structure.atom_sites[i];
            const auto& parameter = site.occupancy;
            CHECK_MESSAGE(
                (!site.fract_x.free.get() && site.fract_x.uncertainty.get() == coordinate_su[i]),
                "Fixed coordinate companions preserve independent positive, zero and absent "
                "values");
            CHECK_MESSAGE((parameter.value.get() == expected_values[i] && !parameter.free.get()),
                          "The authored occupancy and its fixed state survive the route");
            CHECK_MESSAGE(parameter.uncertainty.get() == expected_su[i],
                          "Positive, explicit zero and absent fixed occupancies stay distinct");
        }
    };
    const auto companion = "_edi_atom_site.occupancy_uncertainty";
    for (const bool raw : {false, true}) {
        const std::string format = raw ? "raw" : "native";
        CAPTURE(format);
        const auto source = fixed_target_input(scratch, format, raw, CompanionFields::Mixed);
        auto opened = edi::load_project(source.string());
        check_companions(opened);

        edi::save_project(opened, source.string());
        const auto ordinary_text = read(source / structure_file);
        CHECK_MESSAGE(ordinary_text.find(companion) != std::string::npos,
                      "Ordinary Save writes the admitted fixed companion column");
        auto ordinary = edi::load_project(source.string());
        check_companions(ordinary);

        const auto destination = scratch.root / (format + "-save-as");
        edi::save_project_as(opened, destination.string());
        CHECK_MESSAGE(std::filesystem::path(opened.path) == destination,
                      "Save As adopts the distinct destination");
        CHECK_MESSAGE(read(destination / structure_file).find(companion) != std::string::npos,
                      "Save As writes the admitted fixed companion column");
        auto copied = edi::load_project(destination.string());
        check_companions(copied);

        std::string text = edi::block_edi_text(opened, edi::BlockKind::STRUCTURE, "companions");
        CHECK_MESSAGE(text.find(companion) != std::string::npos,
                      "Text readback includes the admitted fixed companions before editing");
        const auto length_tag = text.find("_cell.length_c ");
        REQUIRE_MESSAGE(length_tag != std::string::npos,
                        "The editable structure writes its independent cell length");
        text.replace(length_tag, text.find('\n', length_tag) - length_tag, "_cell.length_c 6.125");
        auto edited = edi::project_with_file_text(opened, structure_file, text);
        edi::Edit::replace_project(opened, std::move(edited))();
        CHECK_MESSAGE(opened.structure().cell.length_c.value.get() == 6.125,
                      "An unrelated Text edit installs the new cell length");
        check_companions(opened);
        edi::save_project(opened, destination.string());
        auto edited_reopen = edi::load_project(destination.string());
        check_companions(edited_reopen);
    }

    const auto unreported =
        fixed_target_input(scratch, "unreported", false, CompanionFields::Absent);
    auto control = edi::load_project(unreported.string());
    edi::save_project(control, unreported.string());
    const auto first = read(unreported / structure_file);
    CHECK_MESSAGE(
        first.find(companion) == std::string::npos,
        "An ordinary atom-based structure without reported s.u. emits no companion column");
    auto reopened = edi::load_project(unreported.string());
    const auto repeat = scratch.root / "unreported-repeat";
    edi::save_project_as(reopened, repeat.string());
    CHECK_MESSAGE(read(repeat / structure_file) == first,
                  "The no-companion atom-based structure remains byte-stable on resave");
}

void check_blank_fixed_companions() {
    const Scratch scratch;
    const auto structure_file = edi::entity_path("", "structure", "companions");
    const auto check_absent = [](const edi::Project& project, std::string_view stage,
                                 CompanionFields fields = CompanionFields::Blank) {
        CAPTURE(stage);
        const auto& structure = project.structure();
        CHECK_MESSAGE((structure.mode_families.empty() && structure.mode_amplitudes.empty()),
                      "The companion route keeps every mode family off");
        if (fields != CompanionFields::BlankSite) {
            CHECK_MESSAGE(
                (structure.cell.length_a.uncertainty.get().is_none() &&
                 structure.cell.length_b.uncertainty.get().is_none() &&
                 !structure.cell.length_a.free.get() && !structure.cell.length_b.free.get()),
                "Blank scalar companions stay absent and fixed");
        }
        REQUIRE_MESSAGE(structure.atom_sites.size() == 3,
                        "The three authored sites remain present");
        if (fields != CompanionFields::BlankCell) {
            for (const auto& site : structure.atom_sites) {
                CAPTURE(site->id.value());
                CHECK_MESSAGE((site->occupancy.uncertainty.get().is_none() &&
                               site->fract_x.uncertainty.get().is_none() &&
                               !site->occupancy.free.get() && !site->fract_x.free.get()),
                              "Blank site companions stay absent and fixed at every site");
            }
        }
    };
    for (const bool raw : {false, true}) {
        const std::string format = raw ? "raw" : "native";
        CAPTURE(format);
        for (const auto& [label, fields] :
             {std::pair{"-blank", CompanionFields::Blank},
              std::pair{"-blank-cell", CompanionFields::BlankCell},
              std::pair{"-blank-site", CompanionFields::BlankSite}}) {
            CAPTURE(label);
            const auto input = fixed_target_input(scratch, format + label, raw, fields);
            auto opened = edi::load_project(input.string());
            check_absent(opened, "open authored blank declarations", fields);
            edi::save_project(opened, input.string());
            check_absent(edi::load_project(input.string()), "reopen ordinary save", fields);
            const auto copied = scratch.root / (format + label + "-copy");
            edi::save_project_as(opened, copied.string());
            check_absent(edi::load_project(copied.string()), "reopen Save As", fields);
        }

        for (const auto field : {CompanionFields::OneCell, CompanionFields::OneSite}) {
            const bool scalar = field == CompanionFields::OneCell;
            CAPTURE(scalar);
            const auto directory = fixed_target_input(
                scratch, format + (scalar ? "-last-cell" : "-last-site"), raw, field);
            auto project = edi::load_project(directory.string());
            const auto& structure = project.structure();
            const auto& target =
                scalar ? structure.cell.length_a : structure.atom_sites[0]->occupancy;
            const auto expected = scalar ? 0.0125 : 0.0625;
            REQUIRE_MESSAGE(
                target.uncertainty.get() == expected,
                "The editable input starts with the authored last reported uncertainty");
            auto text = edi::block_edi_text(project, edi::BlockKind::STRUCTURE, "companions");
            const auto tag =
                scalar ? "_edi_cell.length_a_uncertainty" : "_edi_atom_site.occupancy_uncertainty";
            const auto declaration = text.find(tag);
            REQUIRE_MESSAGE(declaration != std::string::npos,
                            "The Text source exposes the remaining reported companion");
            // Fixed site companions occupy separate columns, so the sole positive token identifies
            // the target.
            const auto number = scalar ? "0.0125" : "0.0625";
            const auto value = text.find(number, declaration);
            REQUIRE_MESSAGE(value != std::string::npos,
                            "The last reported uncertainty is present in the actual Text source");
            text.replace(value, std::string_view(number).size(), ".");
            auto edited = edi::project_with_file_text(project, structure_file, text);
            edi::Edit::replace_project(project, std::move(edited))();
            check_absent(project, "Text clears the last reported entry");
            edi::save_project(project, directory.string());
            check_absent(edi::load_project(directory.string()),
                         "fresh open after Text clears the last entry");
        }

        const auto control =
            fixed_target_input(scratch, format + "-no-declarations", raw, CompanionFields::Absent);
        auto plain = edi::load_project(control.string());
        edi::save_project(plain, control.string());
        const auto bytes = read(control / structure_file);
        CHECK_MESSAGE((bytes.find("_edi_cell.length_a_uncertainty") == std::string::npos &&
                       bytes.find("_edi_atom_site.occupancy_uncertainty") == std::string::npos),
                      "The no-declarations control writes no optional companion marker");
        auto reopened = edi::load_project(control.string());
        edi::save_project_as(reopened, (scratch.root / (format + "-control-copy")).string());
        CHECK_MESSAGE(
            read(scratch.root / (format + "-control-copy") / structure_file) == bytes,
            "A no-declarations structure stays byte-stable through the same save routes");
    }
}

}  // namespace

TEST_CASE("Fixed amplitude uncertainties distinguish absent zero and positive across Edi save") {
    SUBCASE("Active amplitudes keep reported uncertainties") {
        check_fixed_amplitude_uncertainties();
    }
    SUBCASE("Inactive families keep physical companions") {
        check_fixed_companions_without_modes();
    }
    SUBCASE("Blank physical companions stay absent") { check_blank_fixed_companions(); }
}

TEST_CASE("The saved family key and external ISO loops select the same families") {
    const Scratch scratch;
    const auto list = "\n_edi_structure.mode_families 'displ occ strain'\n";
    auto listed = parent_record_project(scratch, list);
    auto& selected = listed.structure();
    REQUIRE_MESSAGE(selected.mode_amplitudes.size() == 14,
                    "The stored family key alone activates every embedded cubic basis");
    const auto output = scratch.root / "listed";
    edi::save_project(listed, output.string());
    const auto text = read(output / edi::entity_path("", "structure", cubic_child));
    CHECK_MESSAGE(text.find("_edi_structure.mode_families") != std::string::npos,
                  "Save publishes the per-structure family key");
    auto reopened = edi::load_project(output.string());
    CHECK_MESSAGE(reopened.structure().mode_amplitudes.size() == selected.mode_amplitudes.size(),
                  "Save and reopen preserve every selected family");
    auto legacy = measured_child(scratch);
    constexpr std::array<std::size_t, 3> sizes{11, 6, 3};
    for (std::size_t i = 0; i < families.size(); ++i) {
        CAPTURE(families[i]);
        CHECK_MESSAGE(count_family(legacy.structure(), families[i]) == sizes[i],
                      "A legacy external ISO loop selects its family without a list key");
    }
    auto reduced = measured_child(scratch, "cosio-reduced-displacive.cif");
    CHECK_MESSAGE(count_family(reduced.structure(), "displacive") == 10,
                  "A reduced external loop activates only its ten independent columns");
    CHECK_MESSAGE(count_family(legacy.structure(), "rotational") == 0,
                  "Held rotations remain outside the list's fittable families");
}

namespace {

std::vector<std::string> active_tokens(const edi::Structure& structure) {
    auto tokens = structure.mode_families;
    std::ranges::sort(tokens);
    return tokens;
}

void check_selection(const edi::Structure& structure, const std::vector<std::string>& expected) {
    CHECK_MESSAGE(active_tokens(structure) == expected, "The active list follows the file selection exactly");
    for (const std::string_view family : {"displacive", "occupancy", "strain", "magnetic"}) {
        CAPTURE(family);
        const auto token = mode_token(family);
        const bool selected = std::ranges::find(expected, token) != expected.end();
        CHECK_MESSAGE((count_family(structure, std::string(family)) != 0) == selected,
                      "Only the selected families own fittable amplitude rows");
    }
}

}  // namespace

TEST_CASE("Explicit family metadata overrides legacy loops through native Edi and raw CIF entry points") {
    const auto captured = read(fixtures / "symmetry_mode_fitting/cosio-isodistort-child.cif");
    const std::array<std::pair<std::string, std::vector<std::string>>, 6> choices{{
        {"", {"displ", "occ", "strain"}},
        {"''", {}},
        {".", {}},
        {"'displ occ strain'", {"displ", "occ", "strain"}},
        {"'occ strain'", {"occ", "strain"}},
        {"occ", {"occ"}},
    }};
    for (const auto& [spelling, expected] : choices) {
        CAPTURE(spelling);
        const std::string key = spelling.empty() ? "" : "\n_edi_structure.mode_families " + spelling + "\n";
        CHECK_NOTHROW_MESSAGE(([&] {
            const Scratch scratch;
            auto project = measured_child(scratch, "cosio-isodistort-child.cif", "isodistort-output", key);
            check_selection(project.structure(), expected);
            const auto output = scratch.root / "selection";
            edi::save_project(project, output.string());
            auto reopened = edi::load_project(output.string());
            check_selection(reopened.structure(), expected);
        })(), "The valid native selection survives reopening independently of the ISO declarations");
        CHECK_NOTHROW_MESSAGE(([&] {
            const Scratch scratch;
            const auto raw = scratch.root / "input.cif";
            std::ofstream(raw) << captured << key;
            auto raw_structure = edi::load_structure_file(raw.string());
            check_selection(raw_structure, expected);
        })(), "Raw CIF admits the same explicit selection and legacy fallback as native Edi");
        CHECK_NOTHROW_MESSAGE(([&] {
            const Scratch scratch;
            auto legacy = measured_child(scratch);
            auto text = edi::block_edi_text(legacy, edi::BlockKind::STRUCTURE, "isodistort-output");
            const auto declared = text.find("_edi_structure.mode_families");
            REQUIRE_MESSAGE(declared != std::string::npos, "A saved legacy import writes its inferred selection");
            text.erase(declared, text.find('\n', declared) - declared + 1);
            auto applied = edi::project_with_file_text(
                legacy, "structures/isodistort-output.edi", text + key);
            edi::Edit::replace_project(legacy, std::move(applied))();
            check_selection(legacy.structure(), expected);
        })(), "Text Apply preserves the same exact selection through the real file reader");
    }
    const Scratch scratch;
    auto no_basis = parent_record_project(scratch, "\n_edi_structure.mode_families occ\n");
    check_selection(no_basis.structure(), {"occ"});
    const auto output = scratch.root / "basis-generated";
    edi::save_project(no_basis, output.string());
    auto reopened = edi::load_project(output.string());
    check_selection(reopened.structure(), {"occ"});

    auto disjoint = parent_record_project(scratch);
    set_families(disjoint.structure(), {"displ"});
    auto text = edi::block_edi_text(disjoint, edi::BlockKind::STRUCTURE, cubic_child);
    constexpr std::string_view old_key = "_edi_structure.mode_families displ";
    const auto old_list = text.find(old_key);
    REQUIRE_MESSAGE(old_list != std::string::npos, "Only a displacement basis exists in the stored input");
    text.replace(old_list, old_key.size(), "_edi_structure.mode_families occ");
    auto replaced = edi::project_with_file_text(
        disjoint, edi::entity_path("", "structure", cubic_child), text);
    check_selection(replaced.structure(), {"occ"});
}

TEST_CASE("Mixed-case structure mode metadata survives raw CIF without an unread warning") {
    for (const auto* tag : {"_edi_structure.mode_families", "_EdI_Structure.Mode_Families"}) {
        CAPTURE(std::string_view(tag));
        const Scratch scratch;
        const auto path = scratch.root / "raw.cif";
        std::ofstream(path)
            << read(fixtures / "symmetry_mode_fitting/parent-record.cif")
            << "\n" << tag << " occ\n";
        std::vector<std::string> warnings;
        auto structure = edi::load_structure_file(path.string(), [&](const std::string& message) {
            auto folded = message;
            std::ranges::transform(folded, folded.begin(), [](unsigned char ch) {
                return static_cast<char>(std::tolower(ch));
            });
            if (folded.find("mode_families") != std::string::npos) warnings.push_back(message);
        });
        check_selection(structure, {"occ"});
        CHECK_MESSAGE(warnings.empty(), "The recognized mixed-case structure key produces no unread-item warning");
    }
}

TEST_CASE("Raw authored CoSiO uses its own general positions without a separate parent record") {
    const Scratch scratch;
    auto captured = read(fixtures / "symmetry_mode_fitting/cosio-isodistort-child.cif");
    const auto modes = captured.find("_iso_displacivemode_number");
    REQUIRE_MESSAGE(modes != std::string::npos,
                    "The published child separates its coordinates from the ISO loops");
    captured.erase(modes);
    const auto input = scratch.root / "authored.cif";
    std::ofstream(input) << captured;
    auto authored = edi::load_structure_file(input.string());
    REQUIRE_MESSAGE(
        authored.magnetic->parent.empty(),
        "The atom-based raw structure has its own frame and no separate parent record");

    auto project = measured_child(scratch);
    project.structures.clear();
    project.structures.push_back(std::move(authored));
    auto& child = project.structure();
    const auto original = geometry(child);
    const std::vector<std::string> tokens{"displ", "occ", "strain"};
    REQUIRE_NOTHROW_MESSAGE(set_families(child, tokens),
                            "General authored positions are their own identity-frame reference");
    check_selection(child, tokens);
    for (const auto& row : child.mode_amplitudes) {
        CAPTURE(row->id.value());
        CHECK_MESSAGE(std::abs(row->value.value.get()) < 1e-10,
                      "The first decomposition about the authored structure starts at zero");
    }
    check_geometry(child, original);
    constexpr std::array<std::pair<const char*, double>, 3> signed_coefficients{{
        {"displacive.1", -0.01},
        {"occupancy.4", -0.02},
        {"strain.1", 0.004},
    }};
    for (const auto& [id, value] : signed_coefficients) amplitude(child, id).value = value;
    project.calculate();
    const auto physical = geometry(child);
    CHECK_MESSAGE(original != physical, "Signed coefficients change the authored sites and cell");

    auto response = [](edi::Project& probe, const char* id) {
        constexpr double perturbation = 0.006;
        auto& coefficient = amplitude(probe.structure(), id);
        const double value = coefficient.value.get();
        const auto origin = geometry(probe.structure());
        coefficient.value = value + perturbation;
        probe.calculate();
        auto changed = geometry(probe.structure());
        for (std::size_t i = 0; i < changed.size(); ++i) changed[i] -= origin[i];
        coefficient.value = value;
        probe.calculate();
        return changed;
    };
    std::map<std::string, std::vector<double>> original_response;
    for (const auto& [id, value] : signed_coefficients) {
        const auto column = response(project, id);
        CHECK_MESSAGE(
            std::ranges::any_of(column, [](double delta) { return std::abs(delta) > 1e-5; }),
            "Each chosen signed coefficient drives a measurable physical direction");
        original_response.emplace(id, column);
    }
    set_families(child, {});
    check_geometry(child, physical);
    const auto output = scratch.root / "authored-cleared";
    edi::save_project(project, output.string());
    auto reopened = edi::load_project(output.string());
    auto& saved = reopened.structure();
    const auto at_reopen = geometry(saved);
    check_selection(saved, {});
    for (const auto* family : families) select_family(saved, family, true);
    check_selection(saved, tokens);
    check_geometry(saved, at_reopen);
    for (const auto& [id, value] : signed_coefficients) {
        CAPTURE(std::string(id));
        CHECK_MESSAGE(std::abs(amplitude(saved, id).value.get() - value) < print_half_step,
                      "An unchanged authored reference restores its original signed coefficient");
        const auto column = response(reopened, id);
        const auto& expected = original_response.at(id);
        REQUIRE_MESSAGE(column.size() == expected.size(),
                        "The same coefficient has the same targets");
        for (std::size_t i = 0; i < column.size(); ++i) {
            CAPTURE(i);
            CHECK_MESSAGE(
                std::abs(column[i] - expected[i]) < print_half_step,
                "A signed coefficient perturbation still follows the original authored direction");
        }
    }

    auto changed = edi::load_project(output.string());
    auto& rebased = changed.structure();
    auto& replacement = rebased.atom_sites.front()->occupancy;
    replacement.value = replacement.value.get() - 0.03;
    const auto authored_edit = geometry(rebased);
    CHECK_MESSAGE(authored_edit != at_reopen,
                  "A separate atom-based edit changes the occupancy reference");
    const auto changed_path = scratch.root / "authored-edited-while-cleared";
    edi::save_project(changed, changed_path.string());
    auto changed_reopen = edi::load_project(changed_path.string());
    auto& edited = changed_reopen.structure();
    check_selection(edited, {});
    const auto edited_geometry = geometry(edited);
    select_family(edited, "occupancy", true);
    check_selection(edited, {"occ"});
    check_geometry(edited, edited_geometry);
    for (const auto& row : edited.mode_amplitudes) {
        CHECK_MESSAGE(std::abs(row->value.value.get()) < 1e-10,
                      "A changed occupancy reference starts in its new zero basis without stale "
                      "coefficients");
    }

    // A P1 parent cannot supply the spatial operations of the published Pnma child.
    auto incompatible = saved;
    set_families(incompatible, {});
    incompatible.magnetic.modify([](edi::MagneticDescription& description) {
        description.parent.name_h_m_alt = "P 1";
        description.parent.it_number = "1";
        description.parent.child_transform_pp_abc = "a,b,c;0,0,0";
    });
    check_refusal(incompatible, {"occ"}, "not an operation of the parent");
}

namespace {

std::string with_mode_list(std::string text, std::string_view selections) {
    constexpr std::string_view key = "_edi_structure.mode_families ";
    const auto item = text.find(key);
    REQUIRE_MESSAGE(item != std::string::npos,
                    "The saved structure contains its explicit mode list");
    const auto value = item + key.size();
    text.replace(value, text.find('\n', value) - value, selections);
    return text;
}

std::array<double, 2> site_occupancies(const edi::Structure& structure) {
    return {structure.atom_sites[0]->occupancy.value.get(),
            structure.atom_sites[1]->occupancy.value.get()};
}

}  // namespace

TEST_CASE("Text and selected files resume the signed occupancy reference") {
    const Scratch scratch;
    auto project = parent_record_project(scratch);
    auto& child = project.structure();
    set_families(child, {"occ", "strain"});
    constexpr double signed_occupancy = -0.02350;
    constexpr double step = 0.008;
    constexpr auto id = "occupancy.1";
    amplitude(child, id).value = signed_occupancy;
    auto& sibling = amplitude(child, "strain.1");
    sibling.start_value = 0.001;
    sibling.start_uncertainty = crysta::Uncertainty::known(0.0002);
    const auto sibling_start = starts(sibling);
    project.calculate();
    const auto expected = site_occupancies(child);
    amplitude(child, id).value = signed_occupancy + step;
    project.calculate();
    const auto displaced = site_occupancies(child);
    CHECK_MESSAGE(displaced != expected,
                  "The independent signed occupancy step moves a physical target");
    amplitude(child, id).value = signed_occupancy;
    project.calculate();
    const auto text = [](const edi::Project& model) {
        return edi::block_edi_text(model, edi::BlockKind::STRUCTURE, cubic_child);
    };
    const auto file = edi::entity_path("", "structure", cubic_child);
    const auto witness = [&](edi::Project& resumed) {
        check_selection(resumed.structure(), {"occ", "strain"});
        auto& coefficient = amplitude(resumed.structure(), id);
        CHECK_MESSAGE(std::abs(coefficient.value.get() - signed_occupancy) < 1e-10,
                      "The unchanged reference resumes its original signed coefficient");
        CHECK_MESSAGE(starts(amplitude(resumed.structure(), "strain.1")) == sibling_start,
                      "Changing occupancy preserves the active strain fit start and s.u.");
        coefficient.value = signed_occupancy + step;
        resumed.calculate();
        const auto actual = site_occupancies(resumed.structure());
        for (std::size_t row = 0; row < actual.size(); ++row) {
            CHECK_MESSAGE(std::abs(actual[row] - displaced[row]) < 1e-8,
                          "The same signed step retains its response on each authored site");
        }
    };

    auto text_off =
        edi::project_with_file_text(project, file, with_mode_list(text(project), "strain"));
    check_selection(text_off.structure(), {"strain"});
    auto live_on = text_off;
    set_families(live_on.structure(), {"occ", "strain"});
    witness(live_on);

    auto suspended = project;
    set_families(suspended.structure(), {"strain"});
    const auto dormant = text(suspended);
    REQUIRE_MESSAGE(dormant.find("_edi_structure.mode_reference") != std::string::npos,
                    "The live off transition writes the suspended reference into Text");
    std::vector<std::string> warnings;
    const auto warn = [&](const std::string& message) { warnings.push_back(message); };
    auto text_on = edi::project_with_file_text(
        suspended, file, with_mode_list(dormant, "'occ strain'"), edi::WarningSink{warn});
    CHECK_MESSAGE(std::ranges::none_of(warnings,
                                       [](const auto& message) {
                                           return message.find("mode_reference") !=
                                                  std::string::npos;
                                       }),
                  "Text admits the dormant reference consumed by an accepted transition");
    witness(text_on);

    auto altered_text = suspended;
    auto& target = altered_text.structure().atom_sites.front()->occupancy;
    target.value = target.value.get() - 0.017;
    std::vector<std::string> changed_modes;
    auto text_rebased = edi::project_with_file_text(
        suspended, file, with_mode_list(text(altered_text), "'occ strain'"), edi::WarningSink{},
        &changed_modes);
    CHECK_MESSAGE(std::abs(amplitude(text_rebased.structure(), id).value.get()) < 1e-10,
                  "Text selection with an edited physical reference rebases occupancy at zero");
    CHECK_MESSAGE((changed_modes == std::vector<std::string>{"occupancy"} ||
                   changed_modes == std::vector<std::string>{"occ"}),
                  "The Text rebase diagnostic names only the changed occupancy family");
    CHECK_MESSAGE(starts(amplitude(text_rebased.structure(), "strain.1")) == sibling_start,
                  "Rebasing occupancy through Text preserves the unrelated strain fit start");

    for (const bool changed : {false, true}) {
        CAPTURE(changed);
        auto inactive = suspended;
        if (changed) {
            auto& target = inactive.structure().atom_sites.front()->occupancy;
            target.value = target.value.get() - 0.017;
        }
        const auto authored = site_occupancies(inactive.structure());
        const auto selected = with_mode_list(text(inactive), "'occ strain'");
        const auto path = scratch.root / (changed ? "selected-edited" : "selected-retained");
        edi::save_project(inactive, path.string());
        std::ofstream(path / file) << selected;
        auto reopened = edi::load_project(path.string());
        if (changed) {
            CHECK_MESSAGE(std::abs(amplitude(reopened.structure(), id).value.get()) < 1e-10,
                          "Native reopen rebases an edited physical reference at zero");
            const auto actual = site_occupancies(reopened.structure());
            for (std::size_t row = 0; row < actual.size(); ++row) {
                CHECK_MESSAGE(
                    std::abs(actual[row] - authored[row]) < print_half_step,
                    "Native reopen installs the edited occupancies without stale coefficients");
            }
        } else {
            witness(reopened);
        }
        std::vector<std::string> raw_notes;
        const auto imported = crysta::cif_to_edi(selected, crysta::DocumentKind::Structure,
                                                 "selected.cif", &raw_notes);
        const auto raw = scratch.root / "converted.edi";
        std::ofstream(raw) << imported;
        auto loaded = edi::load_structure_file(raw.string());
        CHECK_MESSAGE(std::abs(amplitude(loaded, id).value.get() -
                               (changed ? 0.0 : signed_occupancy)) < 1e-10,
                      "The raw CIF conversion chooses the same signed restore or zero rebase as "
                      "native loading");
    }
}

TEST_CASE("Magnetic inverse preserves exact signed values and optional amplitude uncertainties") {
    const Scratch scratch;
    constexpr std::array coefficients{-1.234567890123, 0.210012345678, -0.110098765432};
    const std::array<std::optional<double>, 3> uncertainties{std::nullopt, 0.0, 0.000001234567};
    constexpr std::array ids{"magnetic.1", "magnetic.2", "magnetic.3"};
    for (const bool persisted : {false, true}) {
        CAPTURE(persisted);
        auto project = measured_child(scratch, magnetic_capture);
        auto& original = project.structure();
        select_family(original, "strain", true);
        for (std::size_t index = 0; index < ids.size(); ++index) {
            auto& row = amplitude(original, ids[index]);
            row.value = coefficients[index];
        }
        project.calculate();
        for (std::size_t index = 0; index < ids.size(); ++index) {
            auto& row = amplitude(original, ids[index]);
            row.free = index != 1;
            row.uncertainty = uncertainties[index]
                                  ? crysta::Uncertainty::known(*uncertainties[index])
                                  : crysta::Uncertainty::none();
        }
        const auto reference_moments = moment_components(original);
        constexpr double magnetic_step = 0.02;
        amplitude(original, ids[1]).value = coefficients[1] + magnetic_step;
        project.calculate();
        const auto perturbed = moment_components(original);
        CHECK_MESSAGE(perturbed != reference_moments,
                      "The chosen signed step moves a physical moment");
        amplitude(original, ids[1]).value = coefficients[1];
        project.calculate();
        auto& sibling = amplitude(original, "strain.1");
        sibling.start_value = 0.001;
        sibling.start_uncertainty = crysta::Uncertainty::known(0.0002);
        const auto sibling_start = starts(sibling);
        auto check_resumed = [&](edi::Project& holder) {
            auto& resumed = holder.structure();
            select_family(resumed, "magnetic", true);
            CHECK_MESSAGE(starts(amplitude(resumed, "strain.1")) == sibling_start,
                          "Magnetic suspension preserves the unrelated strain fit start and s.u.");
            for (std::size_t index = 0; index < ids.size(); ++index) {
                CAPTURE(index);
                const auto& row = amplitude(resumed, ids[index]);
                CHECK_MESSAGE(
                    std::abs(row.value.get() - coefficients[index]) < 1e-12,
                    "Dormant magnetic storage preserves sign and digits beyond the fifth decimal");
                const auto reported = row.uncertainty.get();
                CHECK_MESSAGE(
                    (uncertainties[index] ? reported.is_known() : reported.is_none()),
                    "Suspension preserves presence separately from the written zero s.u.");
                if (uncertainties[index] && reported.is_known()) {
                    // A written s.u. has two digits, rounded up (ADR-0092 of crysta): 1.234567e-6 is 1.3e-6.
                    const double written = index == 2 ? 0.0000013 : *uncertainties[index];
                    CHECK_MESSAGE(
                        std::abs(*reported - written) < 1e-12,
                        "An explicit zero s.u. stays zero and a sub-print-scale one keeps its two written digits");
                }
                CHECK_MESSAGE(row.free.get() == (index != 1),
                              "Dormant magnetic storage retains Free");
            }
            amplitude(resumed, ids[1]).value = coefficients[1] + magnetic_step;
            holder.calculate();
            for (const auto& [label, moment] : moment_components(resumed)) {
                const auto expected = perturbed.at(label);
                for (std::size_t axis = 0; axis < moment.size(); ++axis) {
                    CHECK_MESSAGE(std::abs(moment[axis] - expected[axis]) < 1e-10,
                                  "The restored exact signed amplitudes reproduce the same "
                                  "component response");
                }
            }
        };
        select_family(original, "magnetic", false);
        if (persisted) {
            const auto directory = scratch.root / "held-magnetic";
            edi::save_project(project, directory.string());
            auto reopened = edi::load_project(directory.string());
            check_resumed(reopened);
        } else {
            check_resumed(project);
        }
    }
}

TEST_CASE("Native Edi diagnoses component standard uncertainty on a spherical row") {
    const Scratch scratch;
    const auto captured =
        read(fixtures / "symmetry_mode_fitting/crysta-spherical-fit/structures/cosio.edi");
    constexpr std::string_view anchor = "_atom_site_moment.spherical_azimuthal\n";
    const auto end = captured.find(anchor);
    REQUIRE_MESSAGE(end != std::string::npos,
                    "The spherical reference has an independent spherical input loop");
    const auto row = end + anchor.size();
    const auto row_end = captured.find('\n', row);
    const auto file = scratch.root / "spherical.edi";
    for (const char axis : std::string_view{"xyz"}) {
        CAPTURE(std::string(1, axis));
        for (const auto* token : {".", "?", "0", "0.016"}) {
            CAPTURE(std::string(token));
            auto text = captured;
            text.insert(row_end, " " + std::string(token));
            text.insert(
                row, "_atom_site_moment.crystalaxis_" + std::string(1, axis) + "_uncertainty\n");
            std::ofstream(file) << text;
            if (token[0] == '.' || token[0] == '?') {
                const auto allowed = edi::load_structure_file(file.string());
                CHECK_MESSAGE(allowed.atom_site_moment.front()->spherical_form.get(),
                              "A marker keeps the valid spherical input representation");
            } else {
                std::string refusal;
                try {
                    (void)edi::load_structure_file(file.string());
                } catch (const std::exception& error) {
                    refusal = error.what();
                }
                CHECK_MESSAGE(refusal.find("uncertainty") != std::string::npos,
                              "An explicit component s.u. with spherical inputs is diagnosed");
            }
        }
    }
}

TEST_CASE("Selected magnetic files distinguish unchanged and edited dormant references") {
    const Scratch scratch;
    auto input = measured_child(scratch, magnetic_capture);
    auto& current = input.structure();
    constexpr auto label = "Co1_1";
    constexpr auto id = "magnetic.2";
    constexpr double original_coefficient = -1.5;
    amplitude(current, id).value = original_coefficient;
    input.calculate();
    select_family(current, "magnetic", false);
    for (const bool changed : {false, true}) {
        CAPTURE(changed);
        auto inactive = input;
        auto& structure = inactive.structure();
        if (changed) {
            const auto row = std::ranges::find_if(
                structure.atom_site_moment,
                [](const auto& moment) { return moment->id.value() == label; });
            REQUIRE_MESSAGE(row != structure.atom_site_moment.end(),
                            "The published CoSiO basis names the Co1 site");
            (*row)->crystalaxis_y.value = (*row)->crystalaxis_y.value.get() + 0.04;
        }
        const double expected_moment = moment_components(structure).at(label)[1];
        auto live_control = inactive;
        set_families(live_control.structure(), {"mag"});
        const double expected_coefficient = amplitude(live_control.structure(), id).value.get();
        // Four equivalent Co1 rows carry the same half-amplitude ordinate.
        CHECK_MESSAGE(
            std::abs(std::abs(expected_coefficient) - 2 * std::abs(expected_moment)) < 1e-8,
            "The live control observes the published four-row normalization");
        if (!changed) {
            CHECK_MESSAGE(std::abs(expected_coefficient - original_coefficient) < 1e-10,
                          "The unchanged live reference restores its original signed coefficient");
        }
        const auto phase = structure.name.value();
        const auto selected =
            with_mode_list(edi::block_edi_text(inactive, edi::BlockKind::STRUCTURE, phase), "mag");
        const auto witness = [&](const edi::Structure& restored) {
            check_selection(restored, {"mag"});
            // Four equivalent Co1 rows carry the same half-amplitude ordinate.
            CHECK_MESSAGE(
                std::abs(moment_components(restored).at(label)[1] - expected_moment) < 1e-8,
                "A selected file uses the authored component of its own reference");
            const auto row = std::ranges::find_if(
                restored.mode_amplitudes, [](const auto& mode) { return mode->id.value() == id; });
            REQUIRE_MESSAGE(row != restored.mode_amplitudes.end(),
                            "The active magnetic basis has the first Co1 y column");
            CHECK_MESSAGE(
                std::abs((*row)->value.value.get() - 2 * expected_moment) < 1e-8,
                "The signed Co1 coefficient follows its independent four-row normalization");
        };
        CHECK_NOTHROW_MESSAGE(
            ([&] {
                const auto destination = scratch.root / (changed ? "mag-edited" : "mag-unchanged");
                edi::save_project(inactive, destination.string());
                std::ofstream(destination / edi::entity_path("", "structure", phase)) << selected;
                witness(edi::load_project(destination.string()).structure());
            })(),
            "Native selected-file activation handles both matching and changed magnetic "
            "references");
        CHECK_NOTHROW_MESSAGE(
            ([&] {
                std::vector<std::string> notes;
                const auto translated = crysta::cif_to_edi(
                    selected, crysta::DocumentKind::Structure, "selected-magnetic.cif", &notes);
                const auto output = scratch.root / "raw-magnetic.edi";
                std::ofstream(output) << translated;
                witness(edi::load_structure_file(output.string()));
            })(),
            "Raw CIF activation handles the old basis before comparing either magnetic reference");
    }
}

TEST_CASE("Edited physical uncertainties reach every suspended family without changing its sign") {
    const Scratch scratch;
    constexpr std::array family_names{"displacive", "occupancy", "strain", "magnetic"};
    const std::array<std::optional<double>, 3> edits{0.0, 0.031, std::nullopt};
    for (const std::string family : family_names) {
        CAPTURE(family);
        auto source = load_spherical_fit_copy(scratch, family);
        auto& child = source.structure();
        child.cell.length_a.value = 4.0;
        child.cell.length_b.value = 4.0;
        child.cell.length_c.value = 4.0;
        child.cell.angle_beta.value = 90.0;
        child.atom_site_moment.front()->spherical_form = false;
        const auto sibling_family = family == "occupancy" ? "strain" : "occupancy";
        set_families(child, {mode_token(family), mode_token(sibling_family)});
        auto physical = [&](edi::Structure& structure) -> edi::Parameter& {
            if (family == "strain") return structure.cell.length_a;
            if (family == "magnetic") return structure.atom_site_moment.front()->crystalaxis_y;
            auto& target = *structure.atom_sites.front();
            return family == "displacive" ? target.fract_x : target.occupancy;
        };
        source.calculate();
        const auto origin = physical(child).value.get();
        std::string id;
        double strongest = 0;
        for (const auto& row : child.mode_amplitudes) {
            if (row->type() != family) continue;
            const double held = row->value.value.get();
            row->value.value = held + 0.006;
            source.calculate();
            const double response = std::abs(physical(child).value.get() - origin);
            row->value.value = held;
            source.calculate();
            if (response > strongest) {
                strongest = response;
                id = row->id.value();
            }
        }
        REQUIRE_MESSAGE(strongest > 1e-5,
                        "The selected mode drives its independent P1 physical target");
        auto& changed_mode = amplitude(child, id);
        changed_mode.value = changed_mode.value.get() - 0.012345;
        source.calculate();
        const double signed_value = changed_mode.value.get();
        const auto sibling_id = std::string(sibling_family) + ".1";
        for (const auto& edit : edits) {
            CAPTURE(edit.has_value());
            CAPTURE(edit.value_or(-1.0));
            auto dormant = source;
            auto& off = dormant.structure();
            amplitude(off, id).uncertainty =
                edit ? crysta::Uncertainty::none() : crysta::Uncertainty::known(0.022);
            auto& sibling = amplitude(off, sibling_id);
            sibling.start_value = 0.001;
            sibling.start_uncertainty = crysta::Uncertainty::known(0.0002);
            const auto held_sibling = values(sibling);
            const auto sibling_start = starts(sibling);
            select_family(off, family, false);
            physical(off).uncertainty =
                edit ? crysta::Uncertainty::known(*edit) : crysta::Uncertainty::none();
            physical(off).free = true;
            const auto witness = [&](edi::Structure& restored) {
                select_family(restored, family, true);
                const auto& parameter = amplitude(restored, id);
                CHECK_MESSAGE(std::abs(parameter.value.get() - signed_value) < 1e-10,
                              "Editing only an uncertainty retains the exact signed coefficient");
                const auto sigma = parameter.uncertainty.get();
                CHECK_MESSAGE((edit ? sigma.is_known() : sigma.is_none()),
                              "The active amplitude distinguishes cleared from explicit physical "
                              "uncertainty");
                if (edit && sigma.is_known()) {
                    CHECK_MESSAGE((*edit == 0.0 ? *sigma == 0.0 : *sigma > 0.0),
                                  "Explicit zero and positive physical s.u. project distinctly "
                                  "onto the same basis");
                }
                const auto& unaffected = amplitude(restored, sibling_id);
                CHECK_MESSAGE(
                    (values(unaffected) == held_sibling && starts(unaffected) == sibling_start),
                    "Uncertainty-only reactivation preserves the active sibling and its fit "
                    "start");
            };
            const auto saved =
                scratch.root / (family + "-uncertainty-" + std::to_string(edit.value_or(-1.0)));
            auto serialized = dormant;
            edi::save_project(serialized, saved.string());
            auto reopened = edi::load_project(saved.string());
            witness(off);
            witness(reopened.structure());
        }
    }
}

namespace {

std::string edit_admission(std::string text, std::string_view edit) {
    if (edit == "all") {
        constexpr std::string_view listed = "_edi_k_selection.admits listed";
        const auto item = text.find(listed);
        REQUIRE_MESSAGE(item != std::string::npos,
                        "The stored partial fixture declares listed admission");
        text.replace(item, listed.size(), "_edi_k_selection.admits all");
        return text;
    }
    const auto row = [&](std::string_view id) {
        const auto label = text.find(id);
        REQUIRE_MESSAGE(label != std::string::npos,
                        "The reference supplies each independently labelled irrep");
        const auto first = text.rfind('\n', label) + 1;
        return std::pair{first, text.find('\n', label) + 1 - first};
    };
    const auto [gamma, gamma_width] = row("mGM1(g)");
    if (edit == "subset") {
        text.erase(gamma, gamma_width);
    } else {
        const auto declaration = text.substr(gamma, gamma_width);
        text.erase(gamma, gamma_width);
        const auto [next, width] = row("mY1(y)");
        text.insert(next + width, declaration);
    }
    return text;
}

auto contains_rebase_note(const std::vector<std::string>& notes) {
    return std::ranges::any_of(notes, [](const auto& note) {
        return note.find("mag") != std::string::npos &&
               (note.find("reference") != std::string::npos ||
                note.find("rebas") != std::string::npos);
    });
}

}  // namespace

namespace {

void check_dormant_magnetic_admission() {
    const Scratch scratch;
    auto project = measured_child(scratch, "../magnetic_k_set/partial/pure.edi", "partial");
    auto& active = project.structure();
    check_selection(active, {"mag"});
    for (const auto* id : {"magnetic.4", "magnetic.5", "magnetic.6"}) {
        CHECK_MESSAGE(std::abs(amplitude(active, id).value.get()) < 1e-12,
                      "The independent partial basis has a physically empty gamma direction");
    }
    const auto initial = moment_components(active);
    const auto check_field = [&](const edi::Structure& structure, std::size_t directions) {
        CHECK_MESSAGE(count_family(structure, "magnetic") == directions,
                      "The active basis spans the directions admitted by the edited declaration");
        const auto actual = moment_components(structure);
        REQUIRE_MESSAGE(actual.size() == initial.size(),
                        "The partial magnetic fixture retains every labelled site");
        for (const auto& [label, expected] : initial) {
            CAPTURE(label);
            REQUIRE_MESSAGE(actual.contains(label),
                            "An admission edit preserves the independently named site");
            for (std::size_t axis = 0; axis < expected.size(); ++axis) {
                CHECK_MESSAGE(std::abs(actual.at(label)[axis] - expected[axis]) < 1e-10,
                              "An admission-only edit preserves every physical moment component");
            }
        }
    };
    set_families(active, {});
    const auto dormant = edi::block_edi_text(project, edi::BlockKind::STRUCTURE, "partial");
    const auto file = edi::entity_path("", "structure", "partial");
    for (const std::string edit : {"reorder", "subset", "all"}) {
        CAPTURE(edit);
        const bool reorder = edit == "reorder";
        // The fixture's analytic Fourier carriers each have three Cartesian columns.
        const std::size_t directions = reorder ? 9 : (edit == "subset" ? 6 : 12);
        const auto edited = edit_admission(dormant, edit);
        auto text = edi::project_with_file_text(project, file, edited);
        std::vector<std::string> changed;
        edi::Edit::mode_families(text.structure(), {"mag"}, &changed)();
        CHECK_MESSAGE(
            changed == (reorder ? std::vector<std::string>{} : std::vector<std::string>{"mag"}),
            "Live reactivation reports admission membership changes independently of row order");
        check_field(text.structure(), directions);
        const auto selected = with_mode_list(edited, "mag");
        const auto chosen = scratch.root / edit;
        std::filesystem::create_directories(chosen / "structures");
        std::ofstream(chosen / file) << selected;
        std::vector<std::string> native_notes;
        const auto native = edi::load_structure_file(
            (chosen / file).string(), [&](const auto& note) { native_notes.push_back(note); });
        CHECK_MESSAGE(
            contains_rebase_note(native_notes) == !reorder,
            "Native selected-file activation reports only the changed admitted reference");
        check_field(native, directions);
        std::vector<std::string> raw_notes;
        const auto converted = crysta::cif_to_edi(selected, crysta::DocumentKind::Structure,
                                                  "partial-selected.cif", &raw_notes);
        CHECK_MESSAGE(
            contains_rebase_note(raw_notes) == !reorder,
            "Raw CIF activation distinguishes membership changes from reordered declarations");
        const auto output = chosen / "translated.edi";
        std::ofstream(output) << converted;
        const auto raw = edi::load_structure_file(output.string());
        check_field(raw, directions);
    }
}

void check_raw_legacy_magnetic_bridge() {
    const Scratch scratch;
    for (const std::string variant : {"listed-no-order", "external", "mixed"}) {
        CAPTURE(variant);
        const auto source = fixtures / "magnetic_k_set/partial" / (variant + ".mcif");
        const auto input = read(source);
        const auto code = variant == "mixed"      ? "selection_family_adapted"
                          : variant == "external" ? "selection_outside_file"
                                                  : "selection_restriction_invalid";
        std::vector<std::string> notes;
        const auto translated =
            crysta::cif_to_edi(input, crysta::DocumentKind::Structure, source.string(), &notes);
        CHECK_MESSAGE(std::ranges::count_if(notes,
                                            [&](const auto& note) {
                                                return note.find(code) != std::string::npos;
                                            }) == 1,
                      "The classic CIF bridge reports its scientific admission outcome once");
        const auto file = scratch.root / (variant + ".edi");
        std::ofstream(file) << translated;
        const auto structure = edi::load_structure_file(file.string());
        const std::array expected_z = variant == "external" ? std::array{2.25, -1.05, 0.15, -1.35}
                                                            : std::array{1.8, -0.6, 0.6, -1.8};
        const auto field = moment_components(structure);
        REQUIRE_MESSAGE(field.size() == expected_z.size(),
                        "The bridge keeps all four Fourier sites");
        for (std::size_t i = 0; i < expected_z.size(); ++i) {
            const auto site = "A" + std::to_string(i + 1);
            REQUIRE_MESSAGE(field.contains(site), "The bridge retains the authored site identity");
            const auto& components = field.at(site);
            CHECK_MESSAGE(
                (std::abs(components[0]) < 1e-10 && std::abs(components[1]) < 1e-10 &&
                 std::abs(components[2] - expected_z[i]) < 1e-10),
                "Raw admission preserves the independently authored Fourier moments through Edi");
        }
        const auto expected_ids =
            variant == "mixed"
                ? std::vector<std::string>{"magnetic.1", "magnetic.3", "magnetic.4",
                                           "magnetic.5", "magnetic.6", "magnetic.7",
                                           "magnetic.8", "magnetic.9", "magnetic.10"}
                : std::vector<std::string>{};
        std::vector<std::string> actual_ids;
        for (const auto& mode : structure.mode_amplitudes) {
            if (mode->type() == "magnetic") actual_ids.push_back(mode->id.value());
        }
        CHECK_MESSAGE(actual_ids == expected_ids,
                      "Only the independently admitted Fourier slots are available to Edi");
    }
}

}  // namespace

TEST_CASE("Dormant magnetic admission distinguishes reordered irreps from changed membership") {
    SUBCASE("Authored dormant admission compares membership") {
        check_dormant_magnetic_admission();
    }
    SUBCASE("Classic CIF legacy admission through the Edi bridge") {
        check_raw_legacy_magnetic_bridge();
    }
}

TEST_CASE("A selected reference without its last basis is diagnosed on every text route") {
    const Scratch scratch;
    auto project = parent_record_project(scratch);
    const auto base = edi::block_edi_text(project, edi::BlockKind::STRUCTURE, cubic_child);
    set_families(project.structure(), {"occ"});
    set_families(project.structure(), {});
    const auto stored = edi::block_edi_text(project, edi::BlockKind::STRUCTURE, cubic_child);
    constexpr std::string_view key = "_edi_structure.mode_reference";
    const auto first = stored.find(key);
    REQUIRE_MESSAGE(first != std::string::npos,
                    "A normally suspended family writes a valid reference marker");
    const auto reference = stored.substr(first, stored.find('\n', first) - first);
    const auto selected = base + "\n_edi_structure.mode_families occ\n";
    const auto rel = edi::entity_path("", "structure", cubic_child);
    const auto input = scratch.root / "marker-only.edi";
    const auto malformed = std::string(key) + " malformed\n";
    const std::array inputs{selected, selected + reference + "\n", selected + malformed,
                            base + "\n" + malformed};
    for (std::size_t test = 0; test < inputs.size(); ++test) {
        CAPTURE(test);
        const auto& text = inputs[test];
        std::ofstream(input) << text;
        const auto admitted = [&](std::string_view route, const auto& load) {
            CAPTURE(route);
            std::string refusal;
            try {
                load();
            } catch (const std::exception& error) {
                refusal = error.what();
            }
            CAPTURE(refusal);
            if (test == 0) {
                CHECK_MESSAGE(
                    refusal.empty(),
                    "The ordinary selected-family key generates a basis without a dormant marker");
            } else {
                CHECK_MESSAGE((refusal.find("reference") != std::string::npos ||
                               refusal.find("basis") != std::string::npos),
                              "A basis-free dormant reference is diagnosed, including malformed "
                              "marker-only input");
            }
        };
        admitted("Edi native", [&] {
            const auto native = edi::load_structure_file(input.string());
            if (test == 0) check_selection(native, {"occ"});
        });
        admitted("Crysta native", [&] {
            const auto native = crysta::structure_from_edi_text(text);
            if (test == 0) {
                CHECK_MESSAGE(!native.distortion_amplitudes.empty(),
                              "Native Crysta activates the ordinary occupancy-list control");
            }
        });
        admitted("raw CIF", [&] {
            std::vector<std::string> notes;
            const auto raw = crysta::cif_to_edi(text, crysta::DocumentKind::Structure,
                                                "marker-only.cif", &notes);
            if (test == 0) {
                CHECK_MESSAGE(raw.find("_iso_occupancymode") != std::string::npos,
                              "Raw CIF emits the independently selected occupancy basis");
            }
        });
        admitted("Text Apply", [&] {
            const auto applied = edi::project_with_file_text(project, rel, text);
            if (test == 0) check_selection(applied.structure(), {"occ"});
        });
    }
    const auto experiment = scratch.root / "reference-experiment.edi";
    const auto experiment_text = read(fixtures / "magnetic_pnma/experiment.edi");
    std::ofstream(experiment) << experiment_text;
    CHECK_NOTHROW_MESSAGE(edi::load_experiment_file(experiment.string()),
                          "The unedited experiment fixture is readable");
    std::ofstream(experiment) << experiment_text << '\n' << reference << '\n';
    CHECK_THROWS_MESSAGE(edi::load_experiment_file(experiment.string()),
                         "A dormant reference declaration is refused in an experiment file");
}
