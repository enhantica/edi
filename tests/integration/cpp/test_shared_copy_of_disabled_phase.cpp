// SPDX-License-Identifier: BSD-3-Clause
// A parameter shared across the experiments of a joint fit whose listed copy belongs to a
// switched-off phase: the first copy whose phase is on carries the group (ADR-0116). The measured
// patterns are the calculated ones at a nickel scale of 15, so 15 is the one right answer,
// whatever the fit starts from.
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#include "edi/categories.hpp"
#include "edi/fittability.hpp"
#include "edi/io.hpp"
#include "edi/model.hpp"
#include "edi/sharing.hpp"

namespace {

namespace fs = std::filesystem;

std::string structure(const std::string& name, const std::string& atom, const std::string& cell) {
    return "data_" + name +
           "\n_edi.schema_version 3\n_space_group.name_h_m \"P m -3 m\"\n_cell.length_a " + cell +
           "\n_cell.length_b " + cell + "\n_cell.length_c " + cell +
           "\n_cell.angle_alpha 90\n_cell.angle_beta 90\n_cell.angle_gamma "
           "90\nloop_\n_atom_site.id\n"
           "_atom_site.type_symbol\n_atom_site.wyckoff_letter\n_atom_site.adp_type\n_atom_site."
           "fract_x\n"
           "_atom_site.fract_y\n_atom_site.fract_z\n_atom_site.occupancy\n_atom_site.adp_iso\n" +
           atom + " " + atom + " a Biso 0 0 0 1 0.5\n";
}

// A time-of-flight bank over the first reflections of both phases, measuring `counts`.
std::string bank(const std::string& name, bool nickel_on, const std::vector<double>& counts) {
    std::string text =
        "data_" + name +
        "\n_edi.schema_version 6\n_experiment_type.sample_form powder\n_experiment_type.beam_mode "
        "time-of-flight\n"
        "_experiment_type.radiation_probe neutron\n_experiment_type.scattering_type bragg\n"
        "_peak_profile.function tof_pseudo_voigt\n_peak_profile.cutoff_widths 12\n"
        "_instrument_profile.broad_gauss_sigma_0 0\n_instrument_profile.broad_gauss_sigma_1 1000\n"
        "_instrument_profile.broad_gauss_sigma_2 0\n_instrument_profile.broad_lorentz_gamma_0 0\n"
        "_instrument_profile.broad_lorentz_gamma_1 0\n_instrument_profile.broad_lorentz_gamma_2 "
        "0\n"
        "_instrument.setup_twotheta_bank 144.845\n_instrument.calib_d_to_tof_offset 0\n"
        "_instrument.calib_d_to_tof_linear 7476.91\n_instrument.calib_d_to_tof_quadratic 0\n"
        "_instrument.calib_d_to_tof_reciprocal 0\n_absorption.type "
        "none\nloop_\n_microstructure.structure_id\n"
        "_microstructure.strain_gauss\niron 0.1\nnickel "
        "0.1\nloop_\n_linked_structure.structure_id\n"
        "_linked_structure.scale\n_linked_structure.enabled\niron 30 true\nnickel 15 ";
    text += nickel_on ? "true" : "false";
    text +=
        "\n_background.type "
        "line-segment\nloop_\n_background.id\n_background.position\n_background.intensity\n"
        "1 14000 50\n2 16800 "
        "50\nloop_\n_data.time_of_flight\n_data.intensity_meas\n_data.intensity_meas_su\n";
    int tof = 14000;
    for (const double count : counts) {
        text += std::to_string(tof) + " " + std::to_string(count) + " " +
                std::to_string(std::sqrt(count)) + "\n";
        tof += 40;
    }
    return text;
}

struct Bank {
    std::string name;
    bool nickel_on;
};

struct Folder {
    fs::path path = fs::temp_directory_path() /
                    ("edi-disabled-phase-" + std::to_string(std::random_device{}()));
    Folder() { fs::create_directories(path); }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    ~Folder() {
        std::error_code error;
        fs::remove_all(path, error);
    }
    void put(const std::string& file, const std::string& text) const {
        fs::create_directories((path / file).parent_path());
        std::ofstream(path / file, std::ios::binary) << text;
    }
};

edi::Project project_of(const std::vector<Bank>& banks,
                        const std::vector<std::vector<double>>& counts) {
    const Folder folder;
    folder.put("project.edi", "_edi.schema_version 3\n\n_metadata.name shared\n");
    folder.put("structures/iron.edi", structure("iron", "Fe", "3.36"));
    folder.put("structures/nickel.edi", structure("nickel", "Ni", "3.45"));
    for (std::size_t i = 0; i < banks.size(); ++i) {
        folder.put("experiments/" + banks[i].name + ".edi",
                   bank(banks[i].name, banks[i].nickel_on, counts[i]));
    }
    if (banks.size() > 1)
        folder.put("analysis/analysis.edi", "_edi.schema_version 3\n_fitting_mode.type joint\n");
    return edi::load_project(folder.path.string());
}

edi::Project measured(const std::vector<Bank>& banks) {
    std::vector<std::vector<double>> counts(banks.size(), std::vector<double>(71, 1.0));
    edi::Project project = project_of(banks, counts);
    project.calculate();
    for (std::size_t i = 0; i < banks.size(); ++i) {
        const auto& calculated = project.experiments[i]->data->intensity_calc;
        counts[i].assign(calculated.begin(), calculated.end());
    }
    return project_of(banks, counts);
}

edi::Parameter& named(edi::Project& project, const std::string& name) {
    for (const edi::NamedSlot& slot : edi::named_slots(project)) {
        if (slot.unique_name == name) return *slot.parameter;
    }
    throw std::invalid_argument("no parameter " + name);
}

const std::string kFirst = "bank1.linked_structure.nickel.scale";
const std::string kSecond = "bank2.linked_structure.nickel.scale";

bool lists(const std::vector<edi::Parameter*>& parameters, const edi::Parameter& one) {
    return std::find(parameters.begin(), parameters.end(), &one) != parameters.end();
}

}  // namespace

TEST_CASE(
    "a shared scale listed under a switched-off phase is fitted from the experiment where it is "
    "on") {
    edi::Project project = measured({{"bank1", false}, {"bank2", true}});
    edi::Parameter& first = named(project, kFirst);
    edi::Parameter& second = named(project, kSecond);
    edi::set_parametric_shared(project, first, true);
    edi::set_group_value(project, first, 10);
    edi::refresh_fittability(project);
    CHECK_MESSAGE(edi::set_group_free(project, second, true),
                  "the switched-off copy does not stand in the way");
    CHECK_MESSAGE(first.free.get(), "the switched-off copy is free with its group");
    edi::refresh_fittability(project);

    // The row the Analysis page shows, and the name the file keeps.
    CHECK_MESSAGE(edi::shared_leader(project, first) == &second,
                  "the copy whose phase is on carries the group");
    CHECK_MESSAGE(edi::shared_leader(project, second) == &second, "and it carries itself");
    CHECK_MESSAGE(project.sequential_fit.shared[0]->parameter_unique_name.value() == kFirst,
                  "the file keeps the listed name");
    CHECK_MESSAGE(second.fit_blocker == edi::FitBlocker::None, "nothing blocks the carrying copy");
    CHECK_MESSAGE(lists(project.free_parameters(), second),
                  "the carrying copy is among the free parameters");

    named(project, "bank2.background.1.intensity").free =
        true;  // so that a fit runs with or without the scale
    (void)project.fit_joint();
    CHECK_MESSAGE(second.value.get() == doctest::Approx(15).epsilon(1e-4),
                  "the scale the patterns were made with");
    CHECK_MESSAGE(first.value.get() == second.value.get(), "both copies hold the fitted scale");
    CHECK_MESSAGE(second.uncertainty.value_or(0) > 0, "the fitted scale has an uncertainty");
    CHECK_MESSAGE(first.uncertainty.value_or(0) == second.uncertainty.value_or(0),
                  "and so has the other copy");
    CHECK_MESSAGE(named(project, "bank2.background.1.intensity").value.get() ==
                      doctest::Approx(50).epsilon(1e-3),
                  "the background the patterns were made with");
}

TEST_CASE("the listed copy carries a shared scale while its own phase is on, or off everywhere") {
    for (const bool on : {true, false}) {
        CAPTURE(on);
        edi::Project project =
            project_of({{"bank1", on}, {"bank2", false}}, {{60, 60, 60}, {60, 60, 60}});
        edi::Parameter& first = named(project, kFirst);
        edi::Parameter& second = named(project, kSecond);
        edi::set_parametric_shared(project, first, true);
        edi::refresh_fittability(project);
        CHECK_MESSAGE(edi::shared_leader(project, first) == &first,
                      "the listed copy carries itself");
        CHECK_MESSAGE(edi::shared_leader(project, second) == &first, "and the switched-off copy");
        if (!on)
            CHECK_THROWS_AS_MESSAGE(edi::set_group_free(project, first, true),
                                    std::invalid_argument,
                                    "a group that is off everywhere cannot be freed");
    }
}

TEST_CASE("a strain shared by the phases of one experiment is carried by a phase that is on") {
    edi::Project project = project_of({{"bank1", true}}, {{60, 60, 60}});
    edi::Parameter& iron = named(project, "bank1.microstructure.iron.strain_gauss");
    edi::Parameter& nickel = named(project, "bank1.microstructure.nickel.strain_gauss");
    edi::set_parametric_shared(project, nickel, true);
    edi::refresh_fittability(project);
    CHECK_MESSAGE(edi::shared_leader(project, iron) == &nickel,
                  "the listed phase carries the strain while on");
    project.experiments[0]->linked_structures[1]->enabled = false;
    edi::refresh_fittability(project);
    CHECK_MESSAGE(edi::shared_leader(project, iron) == &iron, "the phase that is on takes over");
    CHECK_MESSAGE(edi::shared_leader(project, nickel) == &iron, "also for the phase that is off");
}
