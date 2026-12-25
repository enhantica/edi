// SPDX-License-Identifier: BSD-3-Clause
// Larson's anisotropic extinction gives equivalent reflections different values, so a merged reflection has none. A
// project that holds both opens and calculates, and its fit is refused with the two items to change (ADR-0095).
#include <doctest/doctest.h>

#include <exception>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <system_error>

#include "edi/io.hpp"
#include "edi/model.hpp"

namespace {

namespace fs = std::filesystem;

const std::string kStructure =
    "data_nickel\n_edi.schema_version 3\n_space_group.name_h_m \"P 1\"\n"
    "_cell.length_a 5.1\n_cell.length_b 6.2\n_cell.length_c 7.3\n"
    "_cell.angle_alpha 90\n_cell.angle_beta 90\n_cell.angle_gamma 90\nloop_\n"
    "_atom_site.id\n_atom_site.type_symbol\n_atom_site.wyckoff_letter\n_atom_site.fract_x\n"
    "_atom_site.fract_y\n_atom_site.fract_z\n_atom_site.occupancy\n_atom_site.adp_type\n"
    "_atom_site.adp_iso\nNi Ni a 0.13 0.27 0.39 0.73 Biso 0.41\n";

std::string crystal(const std::string& merge) {
    return "data_crystal\n_edi.schema_version 3\n_experiment_type.sample_form \"single crystal\"\n"
           "_experiment_type.radiation_probe neutron\n_experiment_type.scattering_type bragg\n"
           "_experiment_type.beam_mode \"constant wavelength\"\n"
           "_scattering_source.neutron_scattering_length sears1992\n"
           "_instrument.setup_wavelength 1.6\n"
           "loop_\n_linked_structure.structure_id\n_linked_structure.scale\nnickel 2.3()\n"
           "_extinction.type larson-anisotropic\n"
           "_extinction.coefficient_11 0.8\n_extinction.coefficient_22 0.3\n"
           "_extinction.coefficient_33 1.4\n_extinction.coefficient_12 0.17\n"
           "_extinction.coefficient_13 0.11\n_extinction.coefficient_23 0.23\n"
           "_reflns.merge " + merge + "\n"
           "loop_\n_refln.index_h\n_refln.index_k\n_refln.index_l\n_refln.intensity_meas\n"
           "_refln.intensity_meas_su\n2 1 3 1.8 0.3\n4 1 3 1.4 0.3\n-2 1 3 1.7 0.3\n2 -1 3 1.9 0.3\n";
}

class Folder {
   public:
    explicit Folder(const std::string& merge) {
        std::random_device random;
        path = fs::temp_directory_path() / ("edi-merged-larson-" + std::to_string(random()) + std::to_string(random()));
        for (const char* name : {"structures", "experiments"}) fs::create_directories(path / name);
        std::ofstream(path / "project.edi") << "_edi.schema_version 3\n_metadata.name \"Merged\"\n";
        std::ofstream(path / "structures/nickel.edi") << kStructure;
        std::ofstream(path / "experiments/crystal.edi") << crystal(merge);
    }
    ~Folder() {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;

    fs::path path;
};

// What the fit of the project says when it refuses, or empty.
std::string refusal(const std::string& merge) {
    const Folder folder(merge);
    edi::Project project = edi::load_project(folder.path.string());
    CHECK_NOTHROW_MESSAGE(project.calculate(), "The project calculates");
    try {
        (void)project.fit();
    } catch (const std::exception& refused) {
        return refused.what();
    }
    return {};
}

}  // namespace

TEST_CASE("a fit refuses merged reflections with an anisotropic extinction and says what to change") {
    for (const char* merge : {"point_group", "laue_class"}) {
        CAPTURE(std::string(merge));
        const std::string said = refusal(merge);
        INFO(said);
        for (const std::string words : {"merged reflections", "larson-anisotropic", "_reflns.merge none", "_extinction.type"})
            CHECK_MESSAGE(said.find(words) != std::string::npos, "The refusal has: " << words);
    }
}

TEST_CASE("unmerged reflections are fitted with an anisotropic extinction") {
    const std::string said = refusal("none");
    INFO(said);
    CHECK_MESSAGE(said.empty(), "Every reflection has its own value");
}
