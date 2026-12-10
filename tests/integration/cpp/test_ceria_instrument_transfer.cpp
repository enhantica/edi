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
#include <map>
#include <numbers>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "edi/data_load.hpp"
#include "edi/edit.hpp"
#include "edi/fittability.hpp"
#include "edi/io.hpp"
#include "edi/model.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/selectors.hpp"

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
        if (measurement.probe == std::string_view{"xray"}) {
            experiment << "_scattering_source.xray_dispersion none\n";
        }
        if (tof) {
            experiment << R"(_experiment_type.beam_mode 'time-of-flight'
_peak_profile.function tof_jorgensen_von_dreele
_peak_profile.cutoff_widths 12
_instrument_profile.rise_alpha_0 0
_instrument_profile.rise_alpha_1 0.1272
_instrument_profile.decay_beta_0 0.025998
_instrument_profile.decay_beta_1 0.007945
_instrument_profile.broad_gauss_sigma_0 25
_instrument_profile.broad_gauss_sigma_1 221.2
_instrument_profile.broad_gauss_sigma_2 0
_instrument_profile.broad_lorentz_gamma_0 4
_instrument_profile.broad_lorentz_gamma_1 0
_instrument_profile.broad_lorentz_gamma_2 0
_instrument.calib_d_to_tof_linear 48235.19
_instrument.calib_d_to_tof_quadratic 1.72
_instrument.calib_d_to_tof_offset 8()
_instrument.setup_twotheta_bank 168.33
)";
        } else {
            experiment << R"(_experiment_type.beam_mode 'constant wavelength'
_peak_profile.function cwl_tch_pseudo_voigt
_peak_profile.cutoff_widths 12
_instrument_profile.broad_gauss_u 0
_instrument_profile.broad_gauss_v 0
_instrument_profile.broad_gauss_w 0.007
_instrument_profile.broad_lorentz_x 0
_instrument_profile.broad_lorentz_y 0.025
_instrument_profile.broad_lorentz_z 0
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

double apparent_size(const edi::ExperimentBase& experiment, const edi::SampleBroadening& size,
                     Measurement measurement) {
    // Balzar et al., equations (9), (12), (16) and (18).
    constexpr double pi = std::numbers::pi;
    const double gaussian = std::sqrt(size.broad_gauss_size.value.get());
    const double lorentz = size.broad_lorentz_size.value.get();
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

// The owner decision names the calibration values even when a file reader or
// a category role omits one. The ceria witnesses exercise TCH CW and polynomial JvD.
std::map<std::string, edi::Parameter*> calibration_slots(edi::ExperimentBase& experiment,
                                                         bool tof) {
    const std::vector<std::string> expected =
        tof ? std::vector<std::string>{"_instrument.calib_d_to_tof_offset",
                                       "_instrument.calib_d_to_tof_linear",
                                       "_instrument.calib_d_to_tof_quadratic",
                                       "_instrument_profile.rise_alpha_0",
                                       "_instrument_profile.rise_alpha_1",
                                       "_instrument_profile.decay_beta_0",
                                       "_instrument_profile.decay_beta_1",
                                       "_instrument_profile.broad_gauss_sigma_0",
                                       "_instrument_profile.broad_gauss_sigma_1",
                                       "_instrument_profile.broad_gauss_sigma_2",
                                       "_instrument_profile.broad_lorentz_gamma_0",
                                       "_instrument_profile.broad_lorentz_gamma_1",
                                       "_instrument_profile.broad_lorentz_gamma_2"}
            : std::vector<std::string>{
                  "_instrument.setup_wavelength", "_instrument.calib_twotheta_offset",
                  "_instrument_profile.broad_gauss_u",          "_instrument_profile.broad_gauss_v",
                  "_instrument_profile.broad_gauss_w",          "_instrument_profile.broad_lorentz_x",
                  "_instrument_profile.broad_lorentz_y",        "_instrument_profile.broad_lorentz_z"};
    const auto parameters = experiment.parameters();
    std::map<std::string, edi::Parameter*> slots;
    for (const auto& tag : expected) {
        CAPTURE(tag);
        const auto found =
            std::find_if(parameters.begin(), parameters.end(), [&](const auto* parameter) {
                return parameter->spec != nullptr && !parameter->spec->edi_names.empty() &&
                       parameter->spec->edi_names.front() == tag;
            });
        REQUIRE_MESSAGE(found != parameters.end(),
                        "The experiment must hold every active calibration item");
        slots.emplace(tag, *found);
    }
    return slots;
}

std::map<std::string, double> calibration_values(
    const std::map<std::string, edi::Parameter*>& slots) {
    std::map<std::string, double> values;
    for (const auto& [tag, parameter] : slots) values.emplace(tag, parameter->value.get());
    return values;
}

template <class Experiment>
bool lock_native_calibration(Experiment& experiment) {
    if constexpr (requires { lock_instrument(experiment); }) {
        lock_instrument(experiment);
        return true;
    } else {
        return false;
    }
}

void check_transfer(Measurement measurement) {
    const TemporaryProjects temporary;
    const bool tof = measurement.wavelength == 0;
    auto standard = load_measurement(temporary.root / "sharp", measurement, "sharp");
    auto& calibration = *standard.experiments[0];
    const auto standard_slots = calibration_slots(calibration, tof);
    edi::refresh_fittability(standard);
    for (const auto& [tag, parameter] : standard_slots) {
        CAPTURE(tag);
        CHECK_MESSAGE(parameter->fit_blocker == edi::FitBlocker::None,
                      "Every active instrument parameter must be fittable on the sharp standard");
    }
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
    const auto fitted_instrument = calibration_values(standard_slots);
    std::map<std::string, double> save_tolerance;
    for (const auto& [tag, parameter] : standard_slots) {
        const double value = fitted_instrument.at(tag);
        const double su = parameter->free.get() ? parameter->uncertainty.get().value_or(0) : 0;
        const double six_digits =
            value == 0 ? 0 : 0.5 * std::pow(10., std::floor(std::log10(std::abs(value))) - 5);
        // ADR-0092 allows half a last digit, at most 5% of the default two-digit s.u.
        save_tolerance.emplace(tag, std::max(six_digits, 0.05 * su) + 1e-12);
    }
    const auto saved = temporary.root / "calibrated";
    edi::save_project_as(standard, saved.string());
    edi::adopt_saved_project(standard, saved.string());
    const auto saved_slots = calibration_slots(*standard.experiments[0], tof);
    const auto saved_instrument = calibration_values(saved_slots);
    for (const auto& [tag, value] : saved_instrument) {
        CAPTURE(tag);
        CHECK_MESSAGE(std::abs(value - fitted_instrument.at(tag)) <= save_tolerance.at(tag),
                      "Native Save must preserve the fitted calibration to its declared precision");
    }

    auto target = load_measurement(temporary.root / "broadened", measurement, "broadened");
    const auto measured = target.experiments[0];
    const auto observations = measured->data->intensity_meas.get();
    target.experiments.clear();
    auto sample = edi::load_experiment_file((saved / "experiments/ceria.edi").string());
    sample.data.reset();
    sample.data_path.clear();
    sample.data_file.clear();
    sample.calculation_only = true;
    edi::add_loaded_experiment(target, std::move(sample));
    const auto fresh = target.experiments[0];
    CHECK_MESSAGE(calibration_values(calibration_slots(*fresh, tof)) == saved_instrument,
                  "The new unmeasured experiment must match the saved standard calibration");
    REQUIRE_MESSAGE(!fresh->data.has_value(), "The sample must start without measurements");

    const auto source = fixtures / measurement.name / "broadened.tsv";
    auto loaded = edi::experiment_with_plain_data(*fresh, source.string(), false);
    edi::Edit::load_data(target, *fresh, std::move(loaded.experiment))();
    auto& experiment = *target.experiments[0];
    REQUIRE_MESSAGE(experiment.data.has_value(),
                    "The first load must supply the new sample experiment with observations");
    CHECK_MESSAGE(experiment.data->intensity_meas.get() == observations,
                  "The first load must publish the independent broadened observations");
    CHECK_MESSAGE(
        experiment.data->intensity_meas_su.get() == measured->data->intensity_meas_su.get(),
        "The first load must publish the independent measurement uncertainties");
    const auto target_slots = calibration_slots(experiment, tof);
    CHECK_MESSAGE(calibration_values(target_slots) == saved_instrument,
                  "The first measurement must preserve every saved calibration value");
    for (const auto& [tag, parameter] : target_slots) {
        CAPTURE(tag);
        REQUIRE_MESSAGE(
            edi::set_free(*parameter, true),
            "Before Lock the experiment's native instrument items must remain fittable");
    }
    REQUIRE_MESSAGE(
        lock_native_calibration(experiment),
        "Peak profile Instrument must support Lock on the experiment's own calibration");
    edi::refresh_fittability(target);
    for (const auto& [tag, parameter] : target_slots) {
        CAPTURE(tag);
        if (tag == "_instrument.calib_twotheta_offset" ||
            tag == "_instrument.calib_d_to_tof_offset") {
            CHECK_MESSAGE(
                (parameter->free.get() && parameter->fit_blocker == edi::FitBlocker::None),
                "I7 requires the measurement zero offset to stay fittable under Lock");
            parameter->free = false;
            continue;
        }
        CHECK_MESSAGE(
            (parameter->free.get() && parameter->fit_blocker == edi::FitBlocker::Locked),
            "Lock must block fitting while retaining the previously selected flag for Unlock");
        CHECK_THROWS_WITH_AS_MESSAGE(
            edi::set_free(*parameter, true), doctest::Contains("lock"), std::invalid_argument,
            "The owner parameter must refuse freeing until calibration is unlocked");
    }
    // Seed only the sample's nuisance background from its measured edges.
    experiment.background = measured->background;
    edi::Edit::size_model(experiment, *target.structures[0], "isotropic")();
    const auto phase = edi::phase_row(experiment.sample_broadening, "ceria");
    REQUIRE_MESSAGE(phase, "The ceria phase must carry its own sample broadening");
    auto& size = *phase;
    const double gaussian_start = tof ? 25 : 0.005;
    const double lorentz_start = tof ? 100 : 0.12;
    size.broad_gauss_size.value = gaussian_start;
    size.broad_lorentz_size.value = lorentz_start;
    size.broad_gauss_size.free = true;
    size.broad_lorentz_size.free = true;
    REQUIRE_MESSAGE(edi::apply_common_scale(target, 0, false).applied,
                    "The broadened fit must start from a calculated peak with measured overlap");
    const auto broadened = target.fit();
    REQUIRE_MESSAGE(broadened.status == edi::FitStatus::DONE,
                    "The broadened specimen fit must converge with the calibration locked");
    CHECK_MESSAGE(
        calibration_values(target_slots) == saved_instrument,
        "Fitting the broadened specimen must preserve every saved calibration value exactly");
    CHECK_MESSAGE((size.broad_gauss_size.value.get() != gaussian_start ||
                   size.broad_lorentz_size.value.get() != lorentz_start),
                  "The broadened specimen must move at least one requested sample-width column");
    const auto entries = edi::parameter_entries(target);
    for (const auto* width : {&size.broad_gauss_size, &size.broad_lorentz_size}) {
        const auto entry = std::ranges::find(entries, width, &edi::ParameterEntry::parameter);
        REQUIRE_MESSAGE(entry != entries.end(), "Each ceria sample width must have a fit identity");
        CAPTURE(entry->path);
        CHECK_MESSAGE(broadened.values.contains(entry->path),
                      "Both ceria sample widths must enter the broadened specimen fit");
    }
    for (const auto& [name, value] : broadened.values) {
        (void)value;
        CAPTURE(name);
        CHECK_MESSAGE(
            (name.find(".instrument.") == std::string::npos &&
             name.find(".instrument_profile.") == std::string::npos &&
             name.find(".peak_profile.") == std::string::npos &&
             name.find(".peak.") == std::string::npos),
            "No instrument or peak-profile column may enter the broadened specimen fit");
    }
    const double observed = apparent_size(experiment, size, measurement);
    CAPTURE(observed);
    CHECK_MESSAGE(std::abs(observed / measurement.domain_size - 1) < 0.10,
                  "The single-line volume-weighted size must agree with the zero-strain table");
    edi::unlock_instrument_file(experiment);
    CHECK_MESSAGE(experiment.instrument_file_locked != "yes",
                  "Unlock must clear the experiment's native calibration lock");
    edi::refresh_fittability(target);
    for (const auto& [tag, parameter] : target_slots) {
        CAPTURE(tag);
        CHECK_MESSAGE(edi::set_free(*parameter, true),
                      "Unlock must restore each instrument column's native fit admission");
        parameter->free = false;
    }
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

TEST_CASE("Locked instrument identities govern native profile and data-load edits") {
    auto experiment = edi::experiment_from_edi_text(R"(data_cw
_edi.schema_version 3
_experiment_type.sample_form powder
_experiment_type.radiation_probe neutron
_experiment_type.scattering_type bragg
_experiment_type.beam_mode 'constant wavelength'
_instrument.setup_wavelength 1.31
_instrument.calib_twotheta_offset 0.125
_peak.type cwl-tch-pseudo-voigt
_peak.cutoff_fwhm 10
_peak.broad_gauss_u 0
_peak.broad_gauss_v 0
_peak.broad_gauss_w 0.02
_peak.broad_lorentz_x 0
_peak.broad_lorentz_y 0.01
_instrument_file.name source.irf
_instrument_file.locked yes
loop_
_instrument_file_item.tag
_instrument_file_item.value
'_instrument.setup_wavelength' 1.31
'_peak.broad_lorentz_y' 0.01
)", "instrument lock control");
    CHECK_THROWS_WITH_AS_MESSAGE(
        edi::select_peak_profile(experiment, "cwl-gaussian"), doctest::Contains("lock"),
        std::invalid_argument, "A native profile selector must preserve locked carried items");
    edi::unlock_instrument_file(experiment);
    experiment.instrument.setup_wavelength->value = 1.42;
    const auto values = edi::essential_values(experiment);
    REQUIRE_MESSAGE(!values.empty(), "The wavelength must be available to prefill the data form");
    CHECK_MESSAGE((values.front().source.empty() && values.front().value == 1.42),
                  "An edited wavelength must remain editable without a foreign source label");
}
