// SPDX-License-Identifier: BSD-3-Clause
// The sections of a powder experiment file: what each gives the model, which value each refuses,
// and which of two wrong sections is named. Every file here is written by hand.
#include <doctest/doctest.h>

#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

#include "edi/io.hpp"
#include "edi/model.hpp"
#include "edi/validation.hpp"

namespace {

std::string with(std::string text, const std::string& before, const std::string& after) {
    const std::size_t offset = text.find(before);
    if (offset == std::string::npos) throw std::runtime_error("the text does not hold: " + before);
    return text.replace(offset, before.size(), after);
}

std::string constant_wavelength(const std::string& probe) {
    return "data_bank\n_edi.schema_version 6\n"
           "_experiment_type.sample_form powder\n"
           "_experiment_type.beam_mode \"constant wavelength\"\n"
           "_experiment_type.radiation_probe " +
           probe +
           "\n_experiment_type.scattering_type bragg\n"
           "_instrument.setup_wavelength 1.5\n_instrument.calib_twotheta_offset 0.25\n"
           "_peak_profile.function cwl_tch_pseudo_voigt\n_peak_profile.cutoff_widths 8\n"
           "_instrument_profile.broad_gauss_u 0.1\n_instrument_profile.broad_gauss_v -0.2\n"
           "_instrument_profile.broad_gauss_w 0.3\n_instrument_profile.broad_lorentz_x 0\n"
           "_instrument_profile.broad_lorentz_y 0\n"
           "_data_range.two_theta_min 10\n_data_range.two_theta_max 20\n"
           "_data_range.two_theta_step 5\n"
           "loop_\n_linked_structure.structure_id\n_linked_structure.scale\nsi 1\n";
}

std::string time_of_flight() {
    return "data_bank\n_edi.schema_version 6\n"
           "_experiment_type.sample_form powder\n_experiment_type.beam_mode time-of-flight\n"
           "_experiment_type.radiation_probe neutron\n_experiment_type.scattering_type bragg\n"
           "_instrument.setup_twotheta_bank 90\n_instrument.calib_d_to_tof_offset 0\n"
           "_instrument.calib_d_to_tof_linear 10000\n_instrument.calib_d_to_tof_quadratic 0\n"
           "_peak_profile.function tof_jorgensen\n_peak_profile.cutoff_widths 8\n"
           "_instrument_profile.rise_alpha_0 0\n_instrument_profile.rise_alpha_1 0.25\n"
           "_instrument_profile.decay_beta_0 0.025\n_instrument_profile.decay_beta_1 0.03\n"
           "_instrument_profile.broad_gauss_sigma_0 0\n_instrument_profile.broad_gauss_sigma_1 "
           "80\n"
           "_instrument_profile.broad_gauss_sigma_2 3\n"
           "_data_range.time_of_flight_min 2000\n_data_range.time_of_flight_max 4000\n"
           "_data_range.time_of_flight_step 1000\n"
           "loop_\n_linked_structure.structure_id\n_linked_structure.scale\nsi 1\n";
}

std::string texture(const std::string& row) {
    return "loop_\n_preferred_orientation.structure_id\n_preferred_orientation.march_r\n"
           "_preferred_orientation.march_random_fract\n_preferred_orientation.index_h\n"
           "_preferred_orientation.index_k\n_preferred_orientation.index_l\n" +
           row + "\n";
}

std::string size_model(const std::string& row) {
    return "loop_\n_microstructure.structure_id\n_microstructure.size_model\n" + row + "\n";
}

std::string size_coefficients(const std::string& rows) {
    return "loop_\n_microstructure_size_coefficient.structure_id\n"
           "_microstructure_size_coefficient.basis_label\n"
           "_microstructure_size_coefficient.value\n" +
           rows + "\n";
}

std::string intensities(const std::string& row) {
    return "loop_\n_extracted_intensity.structure_id\n_extracted_intensity.index_h\n"
           "_extracted_intensity.index_k\n_extracted_intensity.index_l\n"
           "_extracted_intensity.f_squared\n" +
           row + "\n";
}

std::string special(const std::string& row) {
    return "loop_\n_special_reflection.structure_id\n_special_reflection.index_h\n"
           "_special_reflection.index_k\n_special_reflection.index_l\n"
           "_special_reflection.broad_gauss_sigma_0\n" +
           row + "\n";
}

std::string terms(const std::string& rows) {
    return "loop_\n_background.id\n_background.order\n_background.coef\n" + rows + "\n";
}

struct Refusal {
    std::string text;
    std::string code;
    std::string fragment;
};

// That a value is refused follows from what it is: a fraction lies in [0, 1], a wavelength is
// positive, a direction is not zero, Miller indices are whole numbers. The codes and the texts
// are today's wording.
void check_refusals(const std::vector<Refusal>& refusals) {
    for (const Refusal& refusal : refusals) {
        CAPTURE(refusal.code);
        CAPTURE(refusal.fragment);
        bool raised = false;
        try {
            static_cast<void>(edi::experiment_from_edi_text(refusal.text));
        } catch (const edi::ValidationError& error) {
            raised = true;
            const std::string message = error.what();
            CAPTURE(message);
            REQUIRE_MESSAGE(error.diagnostics().size() == 1, "one refusal carries one diagnostic");
            CHECK_MESSAGE(error.diagnostics()[0].code == refusal.code,
                          "the refusal keeps its code");
            CHECK_MESSAGE(message.find(refusal.fragment) != std::string::npos,
                          "the refusal names the item");
        }
        CHECK_MESSAGE(raised, "a file with a wrong value must be refused");
    }
}

}  // namespace

TEST_CASE("a constant-wavelength experiment file fills every section") {
    const edi::BraggPdExperiment read = edi::experiment_from_edi_text(
        constant_wavelength("xray") +
        "_instrument.setup_polarization_coefficient 0.5\n"
        "_instrument.setup_monochromator_twotheta 26.5\n"
        "_instrument.setup_wavelength_2 1.504\n_instrument.setup_wavelength_2_to_1_ratio 0.5\n"
        "_absorption.type cylinder-hewat\n_absorption.mu_r 0.75\n"
        "_background.type chebyshev\n_background.x_min 10\n_background.x_max 20\n" +
        terms("first 0 5\nsecond 2 -1.5") + texture("si 0.8 0.1 1 1 0") +
        "loop_\n_microstructure.structure_id\n_microstructure.size_model\n"
        "_microstructure.strain_model\n_microstructure.size_mixing\nsi ellipsoid stephens 0.5\n" +
        size_coefficients("si b11 0.2\nsi b22 0.4") +
        "loop_\n_microstructure_strain_coefficient.structure_id\n"
        "_microstructure_strain_coefficient.basis_label\n"
        "_microstructure_strain_coefficient.value\nsi label 0.3\n" +
        intensities("si 1 -1 3 25.5"));

    REQUIRE_MESSAGE(read.instrument.setup_wavelength.has_value(), "the wavelength is read");
    CHECK_MESSAGE(read.instrument.setup_wavelength->value == 1.5, "the wavelength is read");
    CHECK_MESSAGE(read.instrument.calib_twotheta_offset->value == 0.25, "the offset is read");
    CHECK_MESSAGE(read.peak.broad_gauss_u->value == 0.1, "U is read");
    CHECK_MESSAGE(read.peak.broad_gauss_v->value == -0.2, "V is read");
    CHECK_MESSAGE(read.peak.broad_gauss_w->value == 0.3, "W is read");
    // Left out of the file: Z and the line shifts are 0.
    REQUIRE_MESSAGE(read.peak.broad_lorentz_z.has_value(), "Z is always held");
    CHECK_MESSAGE(read.peak.broad_lorentz_z->value == 0.0, "an absent Z is 0");
    REQUIRE_MESSAGE(read.instrument.calib_sample_displacement.has_value(),
                    "the displacement is always held");
    CHECK_MESSAGE(read.instrument.calib_sample_displacement->value == 0.0,
                  "an absent displacement is 0");
    CHECK_MESSAGE(!read.instrument.calib_sample_displacement->uncertainty.has_value(),
                  "an absent displacement has no uncertainty");
    REQUIRE_MESSAGE(read.instrument.setup_polarization_coefficient.has_value(),
                    "an X-ray experiment holds the polarization");
    CHECK_MESSAGE(read.instrument.setup_polarization_coefficient->value == 0.5,
                  "the polarization coefficient is read");
    CHECK_MESSAGE(read.instrument.setup_monochromator_twotheta->value == 26.5,
                  "the monochromator angle is read");
    CHECK_MESSAGE(read.instrument.setup_wavelength_2->value == 1.504,
                  "the second wavelength is read");
    CHECK_MESSAGE(read.instrument.setup_wavelength_2_to_1_ratio->value == 0.5,
                  "the ratio is read");

    REQUIRE_MESSAGE(read.absorption.mu_r.has_value(), "the cylinder has its coefficient");
    CHECK_MESSAGE(read.absorption.mu_r->value == 0.75, "the cylinder's coefficient is read");

    REQUIRE_MESSAGE(read.preferred_orientation.size() == 1, "one texture row is read");
    const edi::PrefOrient& march = *read.preferred_orientation[0];
    CHECK_MESSAGE(march.march_r.value == 0.8, "the March coefficient is read");
    CHECK_MESSAGE(march.march_random_fract.value == 0.1, "the random fraction is read");
    CHECK_MESSAGE(
        (march.index_h.get() == 1 && march.index_k.get() == 1 && march.index_l.get() == 0),
        "the texture axis is read");

    REQUIRE_MESSAGE(read.sample_broadening.size() == 1, "one size and strain row is read");
    CHECK_MESSAGE((read.sample_broadening[0]->size_model.value() == "ellipsoid" &&
                   read.sample_broadening[0]->strain_model.value() == "stephens"),
                  "the size and strain models are read");
    CHECK_MESSAGE(read.sample_broadening[0]->size_mixing.value == 0.5, "the fraction is read");
    REQUIRE_MESSAGE(read.size_coefficients.size() == 2, "both size coefficients are read");
    CHECK_MESSAGE((read.size_coefficients[0]->label.value() == "b11" &&
                   read.size_coefficients[1]->label.value() == "b22"),
                  "the size coefficients keep their order");
    CHECK_MESSAGE((read.size_coefficients[0]->value.value == 0.2 / 1000 &&
                   read.size_coefficients[1]->value.value == 0.4 / 1000),
                  "legacy quadratic b coefficients use the FullProf factor of one thousand");
    REQUIRE_MESSAGE(read.strain_coefficients.size() == 1, "the strain coefficient is read");
    // Labels are checked against the structure when it is calculated, not here.
    CHECK_MESSAGE(read.strain_coefficients[0]->label.value() == "label", "its label is kept");
    constexpr double fractional_width_per_ppm = 2.0 / 1'000'000;
    constexpr double stephens = fractional_width_per_ppm * fractional_width_per_ppm;
    CHECK_MESSAGE(read.strain_coefficients[0]->value.value ==
                      doctest::Approx(0.3 * stephens).scale(0).epsilon(1e-12),
                  "the legacy Stephens coefficient is read in inverse fourth-power angstroms");

    REQUIRE_MESSAGE(read.extracted_intensities.size() == 1, "one held intensity is read");
    const edi::ExtractedIntensity& held = *read.extracted_intensities[0];
    CHECK_MESSAGE((held.index_h.get() == 1 && held.index_k.get() == -1 && held.index_l.get() == 3),
                  "the reflection's indices are read");
    CHECK_MESSAGE(held.f_squared.value == 25.5, "the intensity is read");

    CHECK_MESSAGE(read.background_type == "chebyshev", "the background type is read");
    CHECK_MESSAGE((read.background_x_min == 10.0 && read.background_x_max == 20.0),
                  "the background's domain is read");
    REQUIRE_MESSAGE(read.background_terms.size() == 2, "both background terms are read");
    CHECK_MESSAGE((read.background_terms[1]->id.value() == "second" &&
                   read.background_terms[1]->order.get() == 2),
                  "a term keeps its id and its order");
    CHECK_MESSAGE(read.background_terms[1]->coef.value == -1.5, "a term's coefficient is read");

    // From 10 to 20 in steps of 5.
    REQUIRE_MESSAGE(read.data.has_value(), "the range gives a grid");
    CHECK_MESSAGE((read.data->axis() == std::vector<double>{10.0, 15.0, 20.0}),
                  "the grid follows the range");
    CHECK_MESSAGE(read.calculation_only, "a range is calculated, never fitted");
}

TEST_CASE("a time-of-flight experiment file fills every section") {
    const edi::BraggPdExperiment read = edi::experiment_from_edi_text(
        time_of_flight() + "_absorption.type cylinder\n" + size_model("si shape") +
        "loop_\n_microstructure_shape.structure_id\n_microstructure_shape.shape\n"
        "_microstructure_shape.shape_axis\n_microstructure_shape.length_1\nsi cylinder a 50\n" +
        special("si 1 1 1 2.5"));

    REQUIRE_MESSAGE(read.absorption.abscor1.has_value(), "the cylinder has its coefficient");
    CHECK_MESSAGE(read.absorption.abscor1->value == 0.0, "an absent coefficient is 0");
    CHECK_MESSAGE(!read.absorption.mu_r.has_value(), "the other beam's coefficient is not held");

    REQUIRE_MESSAGE(read.microstructure_shape.size() == 1, "one shape is read");
    const edi::MicrostructureShape& shape = *read.microstructure_shape[0];
    CHECK_MESSAGE((shape.shape.value() == "cylinder" && shape.shape_axis.value() == "a"),
                  "the shape and its axis are read");
    CHECK_MESSAGE(shape.length_1.value == 50.0, "the shape's first length is read");

    REQUIRE_MESSAGE(read.special_reflections.size() == 1, "one special reflection is read");
    const edi::SpecialReflection& row = *read.special_reflections[0];
    CHECK_MESSAGE((row.index_h.get() == 1 && row.index_k.get() == 1 && row.index_l.get() == 1),
                  "the special reflection's indices are read");
    CHECK_MESSAGE(row.broad_gauss_sigma_0.value == 2.5, "its Gaussian term is read");
    CHECK_MESSAGE(
        (row.broad_lorentz_gamma_0.value == 0.0 && row.calib_d_to_tof_offset.value == 0.0),
        "its absent terms are 0");

    // From 2000 to 4000 in steps of 1000.
    REQUIRE_MESSAGE(read.data.has_value(), "the range gives a grid");
    CHECK_MESSAGE((read.data->axis() == std::vector<double>{2000.0, 3000.0, 4000.0}),
                  "the grid follows the range");
}

TEST_CASE("constant-wavelength experiment files with a wrong value name the item") {
    const std::string neutron = constant_wavelength("neutron");
    const std::string xray = constant_wavelength("xray");
    const std::string polynomial =
        neutron + "_background.type polynomial\n_background.origin 15\n";
    check_refusals({
        {with(neutron, "setup_wavelength 1.5", "setup_wavelength 0"),
         "edi.domain.wavelength-domain", "_instrument.setup_wavelength"},
        {neutron + "_instrument.setup_polarization_coefficient 0.5\n",
         "edi.schema.xray-instrument-on-non-xray", "monochromator polarization is X-ray only"},
        {neutron + "_instrument.setup_wavelength_2 1.6\n",
         "edi.schema.xray-instrument-on-non-xray", "K-alpha doublet is X-ray only"},
        {xray + "_instrument.setup_polarization_coefficient 1.5\n",
         "edi.domain.polarization-domain",
         "_instrument.setup_polarization_coefficient is 1.5, outside its domain [0, 1]"},
        {xray + "_instrument.setup_monochromator_twotheta 181\n", "edi.domain.polarization-domain",
         "_instrument.setup_monochromator_twotheta is 181, outside its domain [0, 180] degrees"},
        {xray +
             "_instrument.setup_wavelength_2 1.6\n_instrument.setup_wavelength_2_to_1_ratio 2\n",
         "edi.domain.doublet-domain",
         "_instrument.setup_wavelength_2_to_1_ratio is 2, outside its domain [0, 1]"},
        {xray + "_instrument.setup_wavelength_2 -1\n", "edi.domain.doublet-domain",
         "_instrument.setup_wavelength_2 is -1, outside its domain [0, inf) angstroms"},
        {xray + "_instrument.setup_wavelength_2_to_1_ratio 0.5\n", "edi.domain.doublet-domain",
         "a second component needs a wavelength"},

        {neutron + "_absorption.type cylinder\n", "edi.domain.unknown-absorption-type",
         "unknown _absorption.type 'cylinder'"},
        {neutron + "_absorption.mu_r 0.5\n", "edi.domain.absorption-key-beside-none",
         "block declares _absorption.mu_r beside _absorption.type none"},

        {neutron + "_preferred_orientation.march_r 1\n",
         "edi.schema.preferred-orientation-not-a-loop", "_preferred_orientation must be a loop"},
        {neutron + texture("other 1 0 0 0 1"), "edi.domain.preferred-orientation-structure",
         "'other' does not name the linked structure 'si'"},
        {neutron + texture("si 0 0 0 0 1"), "edi.domain.preferred-orientation-march-r",
         "march_r must be > 0"},
        {neutron + texture("si 1 1.5 0 0 1"),
         "edi.domain.preferred-orientation-march-random-fract",
         "march_random_fract must lie in [0, 1]"},
        {neutron + texture("si 1 0 0.5 0 1"), "edi.domain.preferred-orientation-index",
         "_preferred_orientation.index_h is not an integer Miller index"},
        {neutron + texture("si 1 0 0 0 0"), "edi.domain.preferred-orientation-axis",
         "the texture axis [0 0 0] has no direction"},

        {neutron + size_model("other isotropic"), "edi.domain.sample-broadening-structure",
         "_microstructure.structure_id 'other' is not a structure the experiment links"},
        {neutron + size_model("si round"), "edi.domain.sample-broadening-token",
         "_microstructure.size_model 'round' is not one of its tokens"},
        {neutron + "loop_\n_microstructure.structure_id\n_microstructure.size_index_h\n"
                   "_microstructure.size_index_k\n_microstructure.size_index_l\nsi 0 0 0\n",
         "edi.domain.sample-broadening-axis", "_microstructure.axis_h"},
        {neutron + size_model("si ellipsoid") +
             "loop_\n_microstructure_shape.structure_id\n_microstructure_shape.shape\n"
             "si cylinder\n",
         "edi.domain.sample-broadening-structure",
         "_microstructure_shape.structure_id 'si' has no _microstructure.size_model shape"},
        {neutron + size_coefficients("si b11 0.2"), "edi.domain.broadening-coefficient-structure",
         "_microstructure_size_coefficient.structure_id 'si' has no _microstructure row"},
        {neutron + size_model("si ellipsoid") + size_coefficients("si b11 0.2\nsi b11 0.4"),
         "edi.domain.duplicate-id", "'b11' is given twice for structure 'si'"},
        {neutron + "_peak_profile.width_model combined\n" + size_model("si ellipsoid"),
         "edi.domain.width-model-combined", "_peak_profile.width_model is combined"},

        {neutron + "_extracted_intensity.f_squared 3\n",
         "edi.schema.extracted-intensity-not-a-loop",
         "_extracted_intensity.f_squared is a scalar item"},
        {neutron + "loop_\n_extracted_intensity.structure_id\nsi\n"
                   "loop_\n_extracted_intensity.f_squared\n3\n",
         "edi.schema.duplicate-loop", "a second _extracted_intensity loop"},
        {neutron + intensities("si 1 1.5 0 3"), "edi.schema.invalid-miller-index",
         "_extracted_intensity.index_k '1.5' is not a Miller index"},
        {neutron + intensities("si 0 0 0 3"), "edi.domain.extracted-intensity-origin",
         "_extracted_intensity row (0 0 0) of structure 'si' is no reflection"},

        {with(polynomial, "origin 15", "origin 0") + terms("1 0 5"),
         "edi.domain.background-origin-zero", "_background.origin must be non-zero"},
        {neutron + "_background.type chebyshev\n_background.x_min 20\n_background.x_max 10\n" +
             terms("1 0 5"),
         "edi.domain.background-domain-empty",
         "_background.x_min must be below _background.x_max"},
        {polynomial + "loop_\n_background.order\n_background.coef\n0 5\n",
         "edi.domain.background-term-id-missing", "declares no _background.id"},
        {polynomial + terms("1 6 5"), "edi.domain.background-order-invalid",
         "_background.order '6' of a polynomial background is not an integer in 0..5"},
        {polynomial + terms("1 0 5\n2 0 7"), "edi.domain.background-order-duplicate",
         "two background terms declare order 0"},
    });
}

TEST_CASE("time-of-flight experiment files with a wrong value name the item") {
    const std::string tof = time_of_flight();
    check_refusals({
        {tof + "_absorption.type cylinder-hewat\n", "edi.domain.unknown-absorption-type",
         "unknown _absorption.type 'cylinder-hewat'"},
        {tof + "_absorption.abscor1 0.5\n", "edi.domain.absorption-key-beside-none",
         "block declares _absorption.abscor1 beside _absorption.type none"},
        {tof + texture("si 1 0 0 0 1"), "edi.domain.preferred-orientation-not-cw",
         "preferred orientation is constant-wavelength only"},
        {tof + "loop_\n_special_reflection.structure_id\nsi\n"
               "loop_\n_special_reflection.index_h\n1\n",
         "edi.schema.duplicate-loop", "a second _special_reflection loop"},
        {tof + special("si 1 1 0.5 2"), "edi.schema.invalid-miller-index",
         "_special_reflection.index_l '0.5' is not a Miller index"},
        {with(tof, "time_of_flight_step 1000", "time_of_flight_step 0"),
         "edi.domain.unusable-data-range",
         "_data_range.time_of_flight needs step > 0 and max > min"},
    });
}

TEST_CASE("the first wrong section of an experiment file is the one named") {
    const std::string neutron = constant_wavelength("neutron");
    const std::string xray = constant_wavelength("xray");
    const std::string polarization = "_instrument.setup_polarization_coefficient 1.5\n";
    const std::string absorption = "_absorption.type cylinder\n";
    const std::string background =
        "_background.type polynomial\n_background.origin 0\n" + terms("1 0 5");
    // Each file has two faults, written in the other order where the file allows it.
    check_refusals({
        {with(xray, "setup_wavelength 1.5", "setup_wavelength 0") + polarization,
         "edi.domain.wavelength-domain", "_instrument.setup_wavelength"},
        {xray + absorption + polarization, "edi.domain.polarization-domain",
         "_instrument.setup_polarization_coefficient"},
        {neutron + texture("si 0 0 0 0 1") + absorption, "edi.domain.unknown-absorption-type",
         "_absorption.type"},
        {neutron + size_model("si round") + texture("si 0 0 0 0 1"),
         "edi.domain.preferred-orientation-march-r", "march_r"},
        {neutron + intensities("si 0 0 0 3") + size_model("si round"),
         "edi.domain.sample-broadening-token", "_microstructure.size_model"},
        {neutron + special("si 1 1 0.5 2") + intensities("si 0 0 0 3"),
         "edi.domain.extracted-intensity-origin", "_extracted_intensity"},
        {neutron + background + special("si 1 1 0.5 2"), "edi.schema.invalid-miller-index",
         "_special_reflection.index_l"},
        {with(neutron, "two_theta_step 5", "two_theta_step 0") + background,
         "edi.domain.background-origin-zero", "_background.origin"},
    });
}
