// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "edi/io.hpp"
#include "edi/model.hpp"
#include "edi/project_import.hpp"

namespace {
edi::Project cryspy_project() {
    const auto tests = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
    return edi::load_project((tests / "fixtures/project_imports/cryspy-pbso4.rcif").string());
}

// What the export says about the project; empty when it writes one, which it never should here.
std::string refusal(const edi::Project& project) {
    const auto directory = std::filesystem::temp_directory_path() / "edi-cryspy-export-refusal";
    std::filesystem::remove_all(directory);
    std::string message;
    try {
        (void)edi::export_project("cryspy", project, directory.string());
    } catch (const edi::IoError& error) {
        message = error.what();
    }
    CHECK_MESSAGE(!std::filesystem::exists(directory), "A refused export leaves no folder");
    std::filesystem::remove_all(directory);
    return message;
}

// One thing cryspy cannot hold: how the experiment comes to have it, and the sentence that names it.
struct Obstacle {
    std::string sentence;
    std::function<void(edi::Project&, edi::BraggPdExperiment&)> add;
};

// In the order the export looks for them.
std::vector<Obstacle> obstacles() {
    using edi::BraggPdExperiment;
    using edi::Parameter;
    using edi::Project;
    return {
        {"the cryspy export writes constant-wavelength neutron powder diffraction only",
         [](Project&, BraggPdExperiment& e) {
             e.experiment_type.radiation_probe = edi::RadiationProbeEnum::XRAY;
         }},
        {"it needs a positive wavelength",
         [](Project&, BraggPdExperiment& e) { e.instrument.setup_wavelength->value = 0.; }},
        {"cryspy has no sample displacement",
         [](Project&, BraggPdExperiment& e) {
             e.instrument.calib_sample_displacement = Parameter(0.1);
         }},
        {"cryspy has no sample transparency",
         [](Project&, BraggPdExperiment& e) {
             e.instrument.calib_sample_transparency = Parameter(0.1);
         }},
        {"cryspy has no second wavelength",
         [](Project&, BraggPdExperiment& e) {
             e.instrument.setup_wavelength_2_to_1_ratio = Parameter(0.5);
         }},
        {"cryspy has no polarization correction here",
         [](Project&, BraggPdExperiment& e) {
             e.instrument.setup_polarization_coefficient = Parameter(0.5);
         }},
        {"cryspy has no absorption correction",
         [](Project&, BraggPdExperiment& e) { e.absorption.mu_r = Parameter(0.3); }},
        {"cryspy's powder experiment has no preferred orientation",
         [](Project&, BraggPdExperiment& e) {
             auto row = std::make_shared<edi::PrefOrient>();
             row->structure_id = "pbso4";
             e.preferred_orientation.push_back(row);
         }},
        {"cryspy has no per-phase size or strain model",
         [](Project&, BraggPdExperiment& e) {
             e.sample_broadening.front()->size_model = "uniaxial";
         }},
        {"cryspy has no Gaussian size or strain term of a phase",
         [](Project&, BraggPdExperiment& e) {
             auto row = std::make_shared<edi::SampleBroadening>();
             row->structure_id = "pbso4";
             row->broad_gauss_strain.value = 0.2;
             e.sample_broadening.push_back(row);
         }},
        {"cryspy's powder experiment has no extinction",
         [](Project&, BraggPdExperiment& e) { e.extinction.type = "larson-isotropic"; }},
        {"cryspy weighs every experiment of a joint fit equally",
         [](Project& project, BraggPdExperiment& e) {
             auto second = std::make_shared<BraggPdExperiment>();
             second->name = "second";
             project.experiments.push_back(second);
             e.dataset_weight = 2.;
         }},
        {"cryspy's Bérar–Baldinozzi peak is a Gaussian; the pseudo-Voigt mixing must be zero and "
         "fixed",
         [](Project&, BraggPdExperiment& e) { e.peak.mixing_eta_1 = Parameter(0.1); }},
        {"cryspy applies the Bérar–Baldinozzi asymmetry at every angle; the angular limit must be "
         "180 (instrument_profile.asym_bb_limit)",
         [](Project&, BraggPdExperiment& e) {
             e.peak.type = "cwl_pseudo_voigt_berar_baldinozzi";
             e.peak.asym_beba_limit = Parameter(90.);
         }},
        {"the peak profile cwl_pseudo_voigt has no cryspy counterpart; cryspy has the "
         "Thompson-Cox-Hastings pseudo-Voigt and its Gaussian with Bérar–Baldinozzi asymmetry",
         [](Project&, BraggPdExperiment& e) { e.peak.type = "cwl_pseudo_voigt"; }},
        {"cryspy's background is a set of line-segment points",
         [](Project&, BraggPdExperiment& e) { e.background.clear(); }},
        {"it links the structure absent, which the project does not have",
         [](Project&, BraggPdExperiment& e) {
             e.linked_structures.front()->enabled = true;
             e.linked_structures.front()->structure_id = "absent";
         }},
        {"no structure is linked",
         [](Project&, BraggPdExperiment& e) { e.linked_structures.front()->enabled = false; }},
        {"cryspy needs measured intensities with their sigmas",
         [](Project&, BraggPdExperiment& e) { e.data.reset(); }},
        {"cryspy needs measured intensities with their sigmas",
         [](Project&, BraggPdExperiment& e) {
             auto sigma = e.data->intensity_meas_su.get();
             sigma.pop_back();
             e.data->intensity_meas_su = sigma;
         }},
        {"measured point 7 is not a finite point of an ascending grid below 180 degrees with a "
         "positive sigma",
         [](Project&, BraggPdExperiment& e) {
             auto sigma = e.data->intensity_meas_su.get();
             sigma[6] = -1.;  // a zero marks a point that was not measured, which the export leaves out
             e.data->intensity_meas_su = sigma;
         }},
    };
}
}  // namespace

TEST_CASE("The cryspy export names the first thing cryspy cannot hold") {
    auto project = cryspy_project();
    REQUIRE_MESSAGE(project.experiments.size() == 1, "The rcif has the one experiment, pd");
    const auto experiment = project.experiments[0];

    // From the last to the first, each added to those before: the one added last is the first the export meets.
    const auto all = obstacles();
    for (auto next = all.rbegin(); next != all.rend(); ++next) {
        next->add(project, *experiment);
        CHECK_MESSAGE(refusal(project) == "cryspy export: experiment pd: " + next->sentence,
                      "The obstacle just added is named, not one that comes after it");
    }
}

TEST_CASE("The cryspy export refuses a zero that a fit may move") {
    auto project = cryspy_project();
    edi::Parameter shift(0.);
    shift.free = true;
    project.experiments[0]->instrument.calib_sample_displacement = shift;
    CHECK_MESSAGE(refusal(project) == "cryspy export: experiment pd: cryspy has no sample displacement",
                  "A free value of zero is a term of the model, so it is not left out");
}
