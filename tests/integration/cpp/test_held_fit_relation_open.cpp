#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "edi/io.hpp"
#include "edi/model.hpp"
#include "edi/project_archive.hpp"

namespace {
struct Scratch {
    std::filesystem::path path =
        std::filesystem::temp_directory_path() /
        ("edi-held-relations-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Scratch() { std::filesystem::create_directory(path); }
    ~Scratch() { std::filesystem::remove_all(path); }
};

bool names_broken_relation(const std::string& text) {
    return text.find("alias") != std::string::npos || text.find("constraint") != std::string::npos;
}
}  // namespace

TEST_CASE("A held fit opens for repair when aliases break in a folder or archive") {
    const auto source = std::filesystem::path(__FILE__).parent_path() /
                        "../../fixtures/constraint_expressions/project";
    const Scratch scratch;
    const auto input_copy = scratch.path / "input";
    std::filesystem::copy(source, input_copy, std::filesystem::copy_options::recursive);
    auto valid = edi::load_project(input_copy.string());
    auto& seed = valid.structure().atom_sites[0]->adp_iso;
    seed.free = true;
    const auto fit = valid.fit();
    REQUIRE_MESSAGE(!fit.values.empty(), "The valid control produces a real fit with free seeds");
    const auto saved = scratch.path / "held";
    edi::save_project(valid, saved.string());
    const auto fitted = edi::load_project(saved.string());
    REQUIRE_MESSAGE(!fitted.fit_result.result_kind.empty(),
                    "The saved control retains an actual completed fit record");
    REQUIRE_MESSAGE(fitted.structure().atom_sites[0]->adp_iso.free.get(),
                    "The held fit retains the seed that requests dependent uncertainties");

    const auto analysis = saved / "analysis/analysis.edi";
    std::ifstream file(analysis);
    std::string declarations(std::istreambuf_iterator<char>{file}, {});
    file.close();
    const std::string alias = "a phase.atom_site.A.adp_iso";
    const auto row = declarations.find(alias);
    REQUIRE_MESSAGE(row != std::string::npos, "The valid fit saved its independent alias row");
    declarations.replace(row, alias.size(), "missing_seed phase.atom_site.A.adp_iso");
    std::ofstream(analysis) << declarations;

    const auto archive = scratch.path / "held.zip";
    edi::write_project_archive(saved.string(), archive.string());
    for (const auto& input : {saved, archive}) {
        CAPTURE(input.string());
        std::vector<std::string> warnings;
        auto opened = edi::load_project(input.string(), edi::ProjectLoadMode::Construction,
                                      [&](const std::string& text) { warnings.push_back(text); });
        CHECK_MESSAGE(std::any_of(warnings.begin(), warnings.end(), names_broken_relation),
                      "Opening the held project for repair reports the broken relation");
        CHECK_MESSAGE(opened.structure().atom_sites.size() == fitted.structure().atom_sites.size(),
                      "Repair-mode opening retains the scientific model");
        CHECK_MESSAGE(opened.fit_result.result_kind == fitted.fit_result.result_kind,
                      "Repair-mode opening retains the held fit record");
        CHECK_THROWS_MESSAGE(edi::load_project(input.string()),
                             "The complete loader refuses broken relations");
        CHECK_THROWS_MESSAGE(opened.calculate(),
                             "Calculation refuses the still-broken graph after opening for repair");
    }
}

TEST_CASE("Opening a held fit restores Cartesian uncertainty through its idle shared input") {
    const std::string atoms = R"EDI(
_edi.schema_version 3
_cell.length_a 1
_cell.length_b 1
_cell.length_c 1
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
_space_group.name_h_m "P 1"
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.wyckoff_letter
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_type
_atom_site.adp_iso
A Fe a 0 0 0 1 Biso 0
)EDI";
    const std::string moment = R"EDI(
loop_
_space_group_symop_magn_operation.id
_space_group_symop_magn_operation.xyz
1 x,y,z,+1
loop_
_space_group_symop_magn_centering.id
_space_group_symop_magn_centering.xyz
1 x,y,z,+1
loop_
_parent_propagation_vector.id
_parent_propagation_vector.kxkykz
1 0,0,0
loop_
_atom_site_moment.label
_atom_site_moment.crystalaxis_x
_atom_site_moment.crystalaxis_y
_atom_site_moment.crystalaxis_z
)EDI";
    const std::string bank = R"EDI(data_tof
_edi.schema_version 3
_experiment_type.sample_form powder
_experiment_type.radiation_probe neutron
_experiment_type.scattering_type bragg
_experiment_type.beam_mode "time-of-flight"
_peak_profile.function tof_pseudo_voigt
_peak_profile.cutoff_widths 8
_instrument_profile.broad_gauss_sigma_0 25
_instrument_profile.broad_gauss_sigma_1 0
_instrument_profile.broad_gauss_sigma_2 0
_instrument_profile.broad_lorentz_gamma_0 0
_instrument_profile.broad_lorentz_gamma_1 0
_instrument_profile.broad_lorentz_gamma_2 0
_instrument.calib_d_to_tof_offset 0
_instrument.calib_d_to_tof_linear 1000
_instrument.calib_d_to_tof_quadratic 0
_instrument.setup_twotheta_bank 90
loop_
_linked_structure.structure_id
_linked_structure.scale
_linked_structure.enabled
phase 1 true
other 1 false
loop_
_microstructure.structure_id
_microstructure.size_model
_microstructure.size_lorentz
)EDI";
    const std::string observed = R"EDI(
loop_
_data.time_of_flight
_data.intensity_meas
_data.intensity_meas_su
990 7 1
1000 9 1
1010 8 1
)EDI";
    const std::string analysis = R"EDI(_edi.schema_version 3
_fitting_mode.type single
_fit_result.result_kind deterministic
_fit_result.success true
_fit_result.n_free_parameters 1
_fit_result.covariance_available true
loop_
_parametric_fit_shared.parameter_unique_name
tof.microstructure.phase.size_lorentz
loop_
_alias.id
_alias.parameter_unique_name
x tof.microstructure.other.size_lorentz
y phase.atom_site_moment.A.crystalaxis_x
loop_
_constraint.expression
"y = x"
)EDI";
    for (const bool known : {true, false}) {
        CAPTURE(known);
        const Scratch scratch;
        const auto directory = scratch.path / "project";
        for (const auto* folder : {"structures", "experiments", "analysis"})
            std::filesystem::create_directories(directory / folder);
        std::ofstream(directory / "structures/phase.edi")
            << "data_phase" << atoms << moment << (known ? "A 0.75 1 3\n" : "A 0.75(25) 1 3\n");
        std::ofstream(directory / "structures/other.edi") << "data_other" << atoms;
        std::ofstream(directory / "experiments/tof.edi")
            << bank << (known ? "phase isotropic 0.75(50)\n" : "phase isotropic 0.75()\n")
            << "other isotropic 0.75\n" << observed;
        std::ofstream(directory / "analysis/analysis.edi")
            << analysis << "\nloop_\n_fit_result_parameter.id\n_fit_result_parameter.value\n"
                           "_fit_result_parameter.uncertainty\n"
                           "tof.microstructure.phase.size_lorentz 0.75 "
            << (known ? "0.5\n" : "?\n");
        const auto check = [known](const edi::Project& project) {
            REQUIRE_MESSAGE(project.fit_result.held(), "The complete input has a held fit");
            const auto phase = std::find_if(project.structures.begin(), project.structures.end(),
                                           [](const auto& s) { return s->name.value() == "phase"; });
            REQUIRE_MESSAGE(phase != project.structures.end(), "Edi reopens the active phase by name");
            REQUIRE_MESSAGE((*phase)->atom_site_moment.size() == 1, "The active phase retains its Cartesian moment");
            const auto& x = (*phase)->atom_site_moment[0]->crystalaxis_x;
            CHECK_MESSAGE(x.value.get() == 0.75, "The idle follower supplies the constrained Cartesian component");
            CHECK_FALSE_MESSAGE(x.free.get(), "An uncertainty on a constrained component cannot release it");
            CHECK_MESSAGE((known ? x.uncertainty.get().is_known() : x.uncertainty.get().is_unknown()),
                          "The active diagonal supplies the component s.u. or leaves a missing diagonal unknown");
            if (known && x.uncertainty.get().is_known())
                CHECK_MESSAGE(*x.uncertainty == doctest::Approx(0.5),
                              "The one-input relation inherits its half-unit s.u., not the stored local value");
        };
        auto opened = edi::load_project(directory.string());
        check(opened);
        const auto saved = scratch.path / "saved";
        edi::save_project(opened, saved.string());
        check(edi::load_project(saved.string()));
    }
}
