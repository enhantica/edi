// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "edi/fit_sequence.hpp"
#include "edi/io.hpp"
#include "edi/model.hpp"

namespace {

edi::Project two_width_ranges() {
    // Only the bad bank spans d=2, where the Lorentzian width (d-2)^2 is exactly zero.
    const auto phase = edi::structure_from_edi_text(R"EDI(data_phase
_edi.schema_version 3
_cell.length_a 2
_cell.length_b 2
_cell.length_c 2
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
_space_group.name_h_m "P m -3 m"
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
Fe Fe a 0 0 0 1 Biso 0.1()
)EDI");
    const auto bank = [](const std::string& name, int first, int last) {
        std::ostringstream input;
        input << "data_" << name << R"EDI(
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
_instrument_profile.broad_lorentz_gamma_0 4
_instrument_profile.broad_lorentz_gamma_1 -4
_instrument_profile.broad_lorentz_gamma_2 1
_instrument.calib_d_to_tof_offset 0
_instrument.calib_d_to_tof_linear 1000
_instrument.calib_d_to_tof_quadratic 0
_instrument.setup_twotheta_bank 90
_background.type polynomial
_background_estimate.mode manual
_background.origin 2000
loop_
_background.id
_background.order
_background.coef
c0 0 1
loop_
_linked_structure.structure_id
_linked_structure.scale
phase 1

loop_
_data.time_of_flight
_data.intensity_meas
_data.intensity_meas_su
)EDI";
        for (int time = first; time <= last; ++time) input << time << " 0 1\n";
        return std::make_shared<edi::BraggPdExperiment>(edi::experiment_from_edi_text(input.str()));
    };
    edi::Project project;
    project.structures.assign({std::make_shared<edi::Structure>(phase)});
    project.experiments.assign({bank("bad", 1990, 2010), bank("good", 1404, 1424)});
    project.calculate();
    for (auto& experiment : project.experiments) {
        auto measured = experiment->data.value();
        auto intensity = experiment->data->intensity_calc.values();
        // A nonzero residual avoids fitting a synthetic observation with zero variance.
        intensity.front() += 0.1;
        measured.intensity_meas = intensity;
        experiment->data = measured;
    }
    return project;
}

bool names_bad_bank(const std::vector<std::string>& findings) {
    return std::ranges::any_of(findings, [](const auto& text) {
        return text.starts_with("width_lorentz:") && text.ends_with("bank:bad phase:phase");
    });
}

}  // namespace

TEST_CASE("consecutive joint and single fits judge widths on their own datasets") {
    for (const bool joint_first : {true, false}) {
        CAPTURE(joint_first);
        auto project = two_width_ranges();
        std::shared_ptr<edi::JudgedWidths> previous;
        auto varied = edi::free_parameters(project);
        REQUIRE_MESSAGE(varied.size() == 1, "Both fits vary the same shared displacement");
        for (const bool joint : {joint_first, !joint_first}) {
            CAPTURE(joint);
            project.fitting_mode = joint ? "joint" : "single";
            project.single_fit_experiment = joint ? "" : "good";
            const auto outcome = joint ? project.fit_joint(edi::IterationCallback{}) : project.fit();
            CAPTURE(static_cast<int>(outcome.status));
            REQUIRE_MESSAGE((outcome.status == edi::FitStatus::DONE || outcome.status == edi::FitStatus::NO_STEP),
                            "The requested scope supplies its own completed fit");
            REQUIRE_MESSAGE(outcome.start.size() == 1, "The solver starts with one varied direction");
            REQUIRE_MESSAGE(edi::varied_by_fit(project) == varied,
                            "Both solver records name the original varied direction");
            REQUIRE_MESSAGE((joint ? outcome.banks.size() == 2 : outcome.where == "good"),
                            "Joint measures two banks and the single fit uses its own bank");
            project.calculate();
            auto current = edi::judge_fitted_widths(project);
            REQUIRE_MESSAGE(current, "The fitted patterns are current in the width judge");
            current->stamps = edi::work_stamps(project);
            const auto judged = edi::fit_width_check(project, varied, current.get());
            const auto direct = edi::fit_width_check(project, varied);
            CAPTURE(direct.size());
            CAPTURE(judged.size());
            CAPTURE(outcome.where);
            CHECK_MESSAGE(judged == direct, "The cached judgment agrees with the current width calculation");
            CHECK_MESSAGE(names_bad_bank(direct) == joint,
                          "Only the joint scope includes the zero width in the bad bank");
            if (previous) {
                CHECK_MESSAGE(edi::fit_width_check(project, varied, previous.get()) == judged,
                              "A width finding from the preceding scope cannot replace the current one");
            }
            previous = std::move(current);
        }
    }
}
