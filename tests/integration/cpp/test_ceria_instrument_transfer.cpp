#include <doctest/doctest.h>

#if __has_include("edi/instrument_file.hpp")
#include "edi/instrument_file.hpp"
#endif
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <numbers>
#include <string>
#include <vector>

#include "edi/data_load.hpp"
#include "edi/io.hpp"
#include "edi/model.hpp"

namespace {
const auto fixtures =
    std::filesystem::path(__FILE__).parent_path() / "../../fixtures/instrument_resolution";

struct TemporaryProjects {
    std::filesystem::path root =
        std::filesystem::temp_directory_path() /
        ("edi-ceria-transfer-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    TemporaryProjects() { std::filesystem::create_directory(root); }
    ~TemporaryProjects() { std::filesystem::remove_all(root); }
};

struct Measurement {
    const char* name;
    const char* probe;
    double wavelength;
    double domain_size;
};

edi::Project load_measurement(const std::filesystem::path& directory, Measurement measurement,
                              const char* stage) {
    std::filesystem::create_directories(directory / "structures");
    std::filesystem::create_directory(directory / "experiments");
    std::filesystem::create_directory(directory / "analysis");
    std::ofstream(directory / "project.edi") << "_edi.schema_version 3\n_metadata.name ceria\n";
    std::ofstream(directory / "analysis/analysis.edi")
        << "_edi.schema_version 3\n_fitting_mode.type single\n_minimizer.max_iterations 100\n";
    std::ofstream(directory / "structures/ceria.edi") << R"(data_ceria
_edi.schema_version 3
_cell.length_a 5.41186
_cell.length_b 5.41186
_cell.length_c 5.41186
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
_space_group.name_h_m 'F m -3 m'
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.wyckoff_letter
_atom_site.adp_type
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
Ce Ce a Biso 0 0 0 1 0.21503
O O c Biso 0.25 0.25 0.25 1 0.14489
)";
    std::ifstream observations(fixtures / measurement.name / (std::string(stage) + ".tsv"));
    REQUIRE_MESSAGE(observations.good(), "The fit must read the published observed profile");
    std::vector<std::array<double, 3>> rows;
    for (std::array<double, 3> row; observations >> row[0] >> row[1] >> row[2];) {
        rows.push_back(row);
    }
    REQUIRE_MESSAGE(rows.size() > 25,
                    "The published 220 window must resolve the observed peak and background");
    const bool tof = measurement.wavelength == 0;
    {
        std::ofstream experiment(directory / "experiments/ceria.edi");
        experiment << std::setprecision(16) << "data_ceria\n_edi.schema_version 3\n"
                   << "_experiment_type.sample_form powder\n_experiment_type.radiation_probe "
                   << measurement.probe << "\n_experiment_type.scattering_type bragg\n";
        if (tof) {
            experiment << R"(_experiment_type.beam_mode 'time-of-flight'
_peak.type tof-jorgensen-von-dreele
_peak.cutoff_fwhm 12
_peak.rise_alpha_0 0
_peak.rise_alpha_1 0.1272
_peak.decay_beta_0 0.025998
_peak.decay_beta_1 0.007945
_peak.broad_gauss_sigma_0 25
_peak.broad_gauss_sigma_1 221.2
_peak.broad_gauss_sigma_2 0
_peak.broad_gauss_size 0
_peak.broad_gauss_strain 0
_peak.broad_lorentz_gamma_0 4
_peak.broad_lorentz_gamma_1 0
_peak.broad_lorentz_gamma_2 0
_peak.broad_lorentz_size 0
_peak.broad_lorentz_strain 0
_instrument.calib_d_to_tof_linear 48235.19
_instrument.calib_d_to_tof_quadratic 1.72
_instrument.calib_d_to_tof_offset 8()
_instrument.setup_twotheta_bank 168.33
)";
        } else {
            experiment << R"(_experiment_type.beam_mode 'constant wavelength'
_peak.type cwl-tch-pseudo-voigt
_peak.cutoff_fwhm 12
_peak.broad_gauss_u 0
_peak.broad_gauss_v 0
_peak.broad_gauss_w 0.007
_peak.broad_lorentz_x 0
_peak.broad_lorentz_y 0.025
_instrument.calib_twotheta_offset 0()
_instrument.setup_wavelength )"
                       << measurement.wavelength << '\n';
        }
        experiment
            << "_background.type "
               "line-segment\nloop_\n_linked_structure.structure_id\n_linked_structure.scale\n"
               "ceria 1()\nloop_\n_background.position\n_background.intensity\n";
        for (const auto& edge : {rows.front(), rows.back()}) {
            experiment << edge[0] << ' ' << edge[1] << "()\n";
        }
        experiment << "loop_\n_data." << (tof ? "time_of_flight" : "two_theta")
                   << "\n_data.intensity_meas\n_data.intensity_meas_su\n";
        for (const auto& row : rows) {
            experiment << row[0] << ' ' << row[1] << ' ' << row[2] << '\n';
        }
    }
    return edi::load_project(directory.string());
}

std::array<edi::Parameter*, 2> resolution_columns(edi::ExperimentBase& experiment, bool tof) {
    auto& peak = experiment.peak;
    if (tof) return {&peak.broad_gauss_sigma_0, &peak.broad_lorentz_gamma_0};
    return {&*peak.broad_gauss_w, &*peak.broad_lorentz_y};
}

#if __has_include("edi/instrument_file.hpp")
double apparent_size(edi::ExperimentBase& experiment, Measurement measurement) {
    // Balzar et al., equations (9), (12), (16) and (18).
    constexpr double pi = std::numbers::pi;
    const double gaussian = std::sqrt(experiment.peak.broad_gauss_size.value.get());
    const double lorentz = experiment.peak.broad_lorentz_size.value.get();
    double gaussian_breadth, lorentz_breadth, geometry;
    if (measurement.wavelength == 0) {
        gaussian_breadth = gaussian * std::sqrt(2 * pi);
        lorentz_breadth = lorentz * pi / 2;
        geometry = experiment.instrument.calib_d_to_tof_linear.value.get();
    } else {
        gaussian_breadth = gaussian * pi / 180 * std::sqrt(pi / std::log(2.0)) / 2;
        lorentz_breadth = lorentz * pi * pi / 360;
        geometry = measurement.wavelength;
    }
    if (gaussian_breadth == 0) return geometry / lorentz_breadth;
    const double k = lorentz_breadth / (std::sqrt(pi) * gaussian_breadth);
    if (k > 25) return geometry / lorentz_breadth;
    return geometry * std::exp(k * k) * std::erfc(k) / gaussian_breadth;
}

#endif

void check_transfer(Measurement measurement) {
    const TemporaryProjects temporary;
    const bool tof = measurement.wavelength == 0;
    auto standard = load_measurement(temporary.root / "sharp", measurement, "sharp");
    auto& calibration = *standard.experiments[0];
    const auto standard_widths = resolution_columns(calibration, tof);
    const std::array start{standard_widths[0]->value.get(), standard_widths[1]->value.get()};
    for (auto* width : standard_widths) width->free = true;
    REQUIRE_MESSAGE(
        edi::apply_common_scale(standard, 0, false).applied,
        "The sharp calibration must start from a calculated peak with measured overlap");
    const auto fit = standard.fit();
    REQUIRE_MESSAGE(fit.status == edi::FitStatus::DONE,
                    "The sharp specimen fit must determine the instrument widths");
    CHECK_MESSAGE(
        (std::array{standard_widths[0]->value.get(), standard_widths[1]->value.get()} != start),
        "The measured sharp fit must move at least one instrument-width coefficient");
#if __has_include("edi/instrument_file.hpp")
    const auto saved = temporary.root / "sharp.instrument.cif";
    edi::write_instrument_file(calibration, saved.string(), "native");

    auto target = load_measurement(temporary.root / "broadened", measurement, "broadened");
    auto& experiment = *target.experiments[0];
    edi::apply_instrument_file(experiment, edi::read_instrument_file(saved.string()));
    const auto columns = resolution_columns(experiment, tof);
    const std::array initial{columns[0]->value.get(), columns[1]->value.get()};
    REQUIRE_MESSAGE((!columns[0]->free.get() && !columns[1]->free.get()),
                    "Instrument widths imported from the sharp fit must be fixed");
    experiment.peak.broad_gauss_size.value = tof ? 25 : 0.005;
    experiment.peak.broad_lorentz_size.value = tof ? 100 : 0.12;
    experiment.peak.broad_gauss_size.free = true;
    experiment.peak.broad_lorentz_size.free = true;
    REQUIRE_MESSAGE(edi::apply_common_scale(target, 0, false).applied,
                    "The broadened fit must start from a calculated peak with measured overlap");
    const auto broadened = target.fit();
    REQUIRE_MESSAGE(broadened.status == edi::FitStatus::DONE,
                    "The broadened specimen fit must converge with the calibration locked");
    CHECK_MESSAGE((std::array{columns[0]->value.get(), columns[1]->value.get()} == initial),
                  "The broadened specimen fit must preserve the two calibrated widths");
    const double observed = apparent_size(experiment, measurement);
    CAPTURE(observed);
    CHECK_MESSAGE(std::abs(observed / measurement.domain_size - 1) < 0.10,
                  "The single-line volume-weighted size must agree with the zero-strain table");
#else
    FAIL_CHECK("The instrument file must carry the measured sharp ceria calibration");
#endif
}
}  // namespace

TEST_CASE("The Birmingham ceria calibration transfers to the broadened measurement") {
    check_transfer({"birmingham", "xray", 1.5406, 227});
}

TEST_CASE("The ILL ceria calibration transfers to the broadened measurement") {
    check_transfer({"ill", "neutron", 1.91, 220});
}

TEST_CASE("The ISIS ceria calibration transfers to the broadened measurement") {
    check_transfer({"isis", "neutron", 0, 224});
}

TEST_CASE("A loaded instrument supplies the data-load wavelength after reopen") {
#if __has_include("edi/instrument_file.hpp")
    const TemporaryProjects temporary;
    auto project =
        load_measurement(temporary.root / "source", {"ill", "neutron", 1.91, 220}, "sharp");
    const auto source = fixtures / "gsas2_hb2a.instprm";
    edi::apply_instrument_file(*project.experiments[0],
                               edi::read_instrument_file(source.string()));
    const auto check_wavelength = [](const edi::ExperimentBase& experiment) {
        const auto values = edi::essential_values(experiment);
        const auto wavelength = std::find_if(values.begin(), values.end(), [](const auto& value) {
            return value.item == "instrument.setup_wavelength";
        });
        REQUIRE_MESSAGE(wavelength != values.end(),
                        "The measured-data popup must expose the required wavelength field");
        CHECK_MESSAGE(wavelength->known,
                      "The data-load popup must treat a file-supplied wavelength as known");
        CHECK_MESSAGE(wavelength->value == doctest::Approx(2.4062686168735197).epsilon(1e-6),
                      "The data-load popup must prefill the actual GSAS-II instrument wavelength");
        [](const auto& value) {
            if constexpr (requires { value.source; }) {
                CHECK_MESSAGE(value.source == "gsas2_hb2a.instprm",
                              "The popup must retain the origin of its read-only wavelength");
            } else {
                FAIL_CHECK(
                    "The popup must report the instrument file that supplied the wavelength");
            }
        }(*wavelength);
    };
    check_wavelength(*project.experiments[0]);
    const auto saved = temporary.root / "reopened";
    edi::save_project(project, saved.string());
    const auto reopened = edi::load_project(saved.string());
    check_wavelength(*reopened.experiments[0]);
#else
    FAIL_CHECK("The data-load wavelength must carry its loaded instrument provenance");
#endif
}
