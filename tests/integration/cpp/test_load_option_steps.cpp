// SPDX-License-Identifier: BSD-3-Clause
// The steps a measured-data load applies to one time-of-flight bank: the calibration answers are
// checked before any is written, a value still missing refuses the load, and the regions and the
// background follow the choices.
#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "edi/background_estimate.hpp"
#include "edi/data_load.hpp"
#include "edi/io.hpp"
#include "edi/model.hpp"

namespace {

// Zero 0 and DIFC 1000, with no measured pattern.
const std::string bank_text = R"(data_bank
_edi.schema_version 6
_experiment_type.sample_form powder
_experiment_type.radiation_probe neutron
_experiment_type.scattering_type bragg
_experiment_type.beam_mode time-of-flight
_instrument.setup_twotheta_bank 60
_instrument.calib_d_to_tof_offset 0
_instrument.calib_d_to_tof_linear 1000
_instrument.calib_d_to_tof_quadratic 0
_instrument.calib_d_to_tof_reciprocal 0
_peak_profile.function tof_ikeda_carpenter
_peak_profile.cutoff_widths 8
_instrument_profile.rise_alpha_0 1
_instrument_profile.rise_alpha_1 0
_instrument_profile.decay_beta_0 10
_instrument_profile.storage_kappa 3
_instrument_profile.broad_gauss_sigma_0 1
_instrument_profile.broad_gauss_sigma_1 0
_instrument_profile.broad_gauss_sigma_2 0
_instrument_profile.broad_lorentz_gamma_0 1
_instrument_profile.broad_lorentz_gamma_1 0
_instrument_profile.broad_lorentz_gamma_2 0
loop_
_microstructure.structure_id
_microstructure.size_model
_microstructure.strain_model
_microstructure.size_gauss
_microstructure.strain_gauss
_microstructure.size_lorentz
_microstructure.strain_lorentz
phase none none 0 0 0 0
loop_
_linked_structure.structure_id
_linked_structure.scale
phase 1
)";

edi::Project project_with(edi::BraggPdExperiment bank) {
    edi::Project project;
    project.experiments.assign({std::make_shared<edi::BraggPdExperiment>(std::move(bank))});
    project.adopt_experiments();
    return project;
}

// The bank with its calibration unknown: nobody has set the DIFC it holds.
edi::Project uncalibrated_project() {
    auto bank = edi::experiment_from_edi_text(bank_text);
    bank.instrument.calib_d_to_tof_linear.placeholder = true;
    return project_with(std::move(bank));
}

// The calibrated bank with three measured points from 2990 to 3000 us.
edi::Project measured_project() {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto path = std::filesystem::temp_directory_path() /
                      ("edi-load-option-steps-" + std::to_string(stamp) + ".dat");
    std::ofstream output(path);
    output << "2990 12 1\n2995 14 2\n3000 16 3\n";
    output.close();
    REQUIRE_MESSAGE(output.good(), "The measured pattern is written in full");
    auto bank = edi::experiment_from_edi_text(bank_text);
    edi::read_linked_file(bank, path.string());
    std::filesystem::remove(path);
    REQUIRE_MESSAGE(bank.data.has_value(), "The bank holds the three measured points");
    return project_with(std::move(bank));
}

edi::DataLoadOptions no_steps() {
    edi::DataLoadOptions options;
    options.excluded_regions = false;
    options.background = false;
    options.scale = false;
    return options;
}

}  // namespace

TEST_CASE("A refused calibration answer leaves the answers before it unwritten") {
    auto project = uncalibrated_project();
    auto options = no_steps();
    // The offset is valid; a DIFC of 0 converts no d-spacing to a time.
    options.essentials = {{"instrument.calib_d_to_tof_offset", 10},
                          {"instrument.calib_d_to_tof_linear", 0}};
    CHECK_THROWS_AS_MESSAGE(edi::apply_load_options(project, 0, options), std::invalid_argument,
                            "A DIFC of zero refuses the load");
    const auto& instrument = project.experiment().instrument;
    CHECK_MESSAGE(instrument.calib_d_to_tof_offset.value.get() == 0.0,
                  "The valid offset is not written when the DIFC after it is refused");
    CHECK_MESSAGE(instrument.calib_d_to_tof_linear.value.get() == 1000.0,
                  "The refused DIFC is not written");
}

TEST_CASE("A load without an answer for the calibration names the missing value") {
    auto project = uncalibrated_project();
    CHECK_THROWS_WITH_AS_MESSAGE(
        edi::apply_load_options(project, 0, no_steps()),
        doctest::Contains("of 'bank' is not known: enter it before loading measured data"),
        std::invalid_argument, "A calibration nobody set refuses the load");
}

TEST_CASE("Calibration answers are written and returned when no pattern is measured") {
    auto project = uncalibrated_project();
    auto options = no_steps();
    options.essentials = {{"instrument.calib_d_to_tof_offset", 10},
                          {"instrument.calib_d_to_tof_linear", 1200},
                          {"instrument.calib_d_to_tof_quadratic", 0}};
    options.excluded_regions = true;
    options.regions = {{2990, 2992}};
    const auto outcome = edi::apply_load_options(project, 0, options);
    const auto& experiment = project.experiment();
    CHECK_MESSAGE(experiment.instrument.calib_d_to_tof_offset.value.get() == 10.0,
                  "The offset is the answered one");
    CHECK_MESSAGE(experiment.instrument.calib_d_to_tof_linear.value.get() == 1200.0,
                  "The DIFC is the answered one");
    std::vector<std::pair<std::string, double>> written;
    for (const auto& value : outcome.essentials) written.emplace_back(value.item, value.value);
    CHECK_MESSAGE((written == options.essentials), "The outcome lists each answer as written");
    CHECK_MESSAGE(experiment.excluded_regions.empty(),
                  "An experiment without measured data receives no excluded region");
}

TEST_CASE("Loaded excluded regions take the place of the earlier ones") {
    auto project = measured_project();
    auto& experiment = project.experiment();
    experiment.excluded_regions.push_back(edi::ExcludedRegion(100, 200));
    experiment.excluded_regions.push_back(edi::ExcludedRegion(300, 400));
    auto options = no_steps();
    options.excluded_regions = true;
    options.regions = {{2990, 2992}};
    const auto outcome = edi::apply_load_options(project, 0, options);
    REQUIRE_MESSAGE(experiment.excluded_regions.size() == 1, "Only the loaded region is left");
    CHECK_MESSAGE(experiment.excluded_regions[0]->first.get() == 2990.0,
                  "The region starts where the choice says");
    CHECK_MESSAGE(experiment.excluded_regions[0]->second.get() == 2992.0,
                  "The region ends where the choice says");
    CHECK_MESSAGE(outcome.regions_replaced == 2, "The outcome counts the two earlier regions");
    CHECK_MESSAGE((outcome.regions == options.regions), "The outcome lists the loaded region");
    CHECK_MESSAGE(outcome.noisy_ends, "A time-of-flight region is a noisy end, not a direct beam");
}

TEST_CASE("A declined background step keeps an automatic background for the loaded data") {
    auto project = measured_project();
    auto& experiment = project.experiment();
    for (const auto& [position, intensity] : {std::pair{2990.0, 3.0}, std::pair{3000.0, 9.0}}) {
        edi::LineSegment point;
        point.id = position < 3000.0 ? "low" : "high";
        point.position = position;
        point.intensity.value = intensity;
        experiment.background.push_back(point);
    }
    edi::set_background_estimate_mode(experiment, "auto");
    const auto outcome = edi::apply_load_options(project, 0, no_steps());
    CHECK_MESSAGE(outcome.background_kept, "The outcome says the background was kept");
    CHECK_MESSAGE(!outcome.background_estimated, "No estimate is made");
    REQUIRE_MESSAGE(experiment.background.size() == 2, "Both points stay");
    CHECK_MESSAGE(experiment.background[0]->intensity.value.get() == 3.0,
                  "The first point keeps its intensity");
    CHECK_MESSAGE(experiment.background[1]->intensity.value.get() == 9.0,
                  "The second point keeps its intensity");
    CHECK_MESSAGE(edi::background_estimate_mode(experiment) == "auto", "The mode stays automatic");
    CHECK_MESSAGE(!edi::background_estimate_due(experiment),
                  "The kept points count as the estimate for the loaded data");
}
