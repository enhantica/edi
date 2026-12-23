// SPDX-License-Identifier: BSD-3-Clause
// The bytes one experiment adds to the encoding of its project, and their order. Every expected
// text is written by hand from the format: a number is the sixteen hexadecimal digits of its 64
// bits, a text is its length in sixteen digits, its characters and 0x1e, and a tag is one
// character.
#include <doctest/doctest.h>

#include <array>
#include <cstddef>
#include <functional>
#include <string>

#include "canonical_encoding.hpp"
#include "edi/model.hpp"

namespace {

std::string padded(const std::string& digits, char fill, bool in_front) {
    const std::string rest(16 - digits.size(), fill);
    return in_front ? rest + digits : digits + rest;
}

// The IEEE 754 bits of the whole numbers 0 to 16: all but the first three or four digits are zero.
std::string number(std::size_t value) {
    constexpr std::array<const char*, 17> kLeading{
        "0",    "3ff",  "4",    "4008", "401",  "4014", "4018", "401c", "402",
        "4022", "4024", "4026", "4028", "402a", "402c", "402e", "403"};
    return padded(kLeading.at(value), '0', false);
}

// A count or an index from 0 to 15; minus one is all ones in two's complement.
std::string count(std::size_t value) {
    return padded(std::string(1, "0123456789abcdef"[value]), '0', true);
}
std::string minus_one() { return std::string(16, 'f'); }

std::string text(const std::string& value) {
    constexpr std::array<const char*, 3> kSixteens{"", "1", "2"};
    const std::string last(1, "0123456789abcdef"[value.size() % 16]);
    return padded(kSixteens.at(value.size() / 16) + last, '0', true) + value + '\x1e';
}

// A fixed parameter: its value, its uncertainty of 0 and the flag of a fixed one.
std::string fixed(std::size_t value) { return number(value) + number(0) + "0"; }

edi::Project one_experiment() {
    edi::Project project;
    project.experiments[0]->linked_structures[0]->structure_id = "silicon";
    project.experiments[0]->linked_structures[0]->scale.value = 8.0;
    project.fitting_mode = "single";
    return project;
}

std::string encoded_with(const std::function<void(edi::ExperimentBase&)>& change) {
    edi::Project project = one_experiment();
    change(*project.experiments[0]);
    return edi::detail::canonical_encoding(project);
}

bool holds(const std::string& encoding, const std::string& expected) {
    return encoding.find(expected) != std::string::npos;
}

}  // namespace

TEST_CASE("experiment encoding: a phase's extinction, profile and d limit follow its scale") {
    const std::string background = count(0) + text("line-segment");
    CHECK_MESSAGE(holds(encoded_with([](edi::ExperimentBase&) {}), fixed(8) + background),
                  "a phase that declares none of them adds its scale alone");
    CHECK_MESSAGE(holds(encoded_with([](edi::ExperimentBase& e) {
                            edi::LinkedStructure& link = *e.linked_structures[0];
                            link.extinction.value = 3.0;
                            link.fixed_peak_profile = "tof_jorgensen";
                            link.magnetic_d_min_mode = "manual";
                            link.magnetic_d_min = 2.0;
                        }),
                        fixed(8) + "X" + fixed(3) + "P" + text("tof_jorgensen") + "M" +
                            number(2) + background),
                  "each declared one adds its tag and its value, in this order");
    CHECK_MESSAGE(holds(encoded_with([](edi::ExperimentBase& e) {
                            e.linked_structures[0]->magnetic_d_min_mode = "full";
                        }),
                        fixed(8) + "F" + background),
                  "the full d range adds its tag alone");
}

TEST_CASE("experiment encoding: a crystal's extinction parameters keep their order") {
    const std::string encoding = encoded_with([](edi::ExperimentBase& e) {
        e.extinction.domain_radius = edi::Parameter{1.0};
        e.extinction.mosaic_spread = edi::Parameter{2.0};
        e.extinction.crystal_radius = edi::Parameter{3.0};
        e.extinction.coefficient = edi::Parameter{4.0};
        e.extinction.coefficient_11 = edi::Parameter{5.0};
        e.extinction.coefficient_22 = edi::Parameter{6.0};
        e.extinction.coefficient_33 = edi::Parameter{7.0};
        e.extinction.coefficient_12 = edi::Parameter{8.0};
        e.extinction.coefficient_13 = edi::Parameter{9.0};
        e.extinction.coefficient_23 = edi::Parameter{10.0};
        e.extinction.type = "becker-coppens";
        e.extinction.mosaic_distribution = "gauss";
    });
    std::string expected;
    for (std::size_t value = 1; value <= 10; ++value) expected += "P" + fixed(value);
    expected += text("becker-coppens") + text("gauss") + "-";
    CHECK_MESSAGE(holds(encoding, expected),
                  "the radii, the spread, the coefficients and the two names keep their order");
}

TEST_CASE("experiment encoding: texture, size and strain rows keep their order") {
    const std::string encoding = encoded_with([](edi::ExperimentBase& e) {
        edi::PrefOrient texture;
        texture.structure_id = "silicon";
        texture.march_r.value = 2.0;
        texture.march_random_fract.value = 3.0;
        texture.index_h = 1;
        texture.index_k = 0;
        texture.index_l = -1;
        e.preferred_orientation.push_back(texture);
        edi::SampleBroadening sample;
        sample.structure_id = "silicon";
        sample.size_model = "shape";
        sample.ellipsoid_basis = "native";
        sample.axial_form = "needle";
        sample.strain_model = "isotropic";
        sample.axis_h = 1;
        sample.axis_k = 2;
        sample.axis_l = 3;
        sample.size_mixing.value = 4.0;
        sample.strain_mixing.value = 5.0;
        sample.broad_gauss_size.value = 6.0;
        sample.broad_gauss_strain.value = 7.0;
        sample.broad_lorentz_size.value = 8.0;
        sample.broad_lorentz_strain.value = 9.0;
        e.sample_broadening.push_back(sample);
        edi::MicrostructureShape shape;
        shape.structure_id = "silicon";
        shape.shape = "cylinder";
        shape.shape_axis = "b";
        shape.length_1.value = 10.0;
        shape.length_2.value = 11.0;
        shape.length_3.value = 12.0;
        shape.angle_1.value = 13.0;
        shape.angle_2.value = 14.0;
        shape.angle_3.value = 15.0;
        shape.size_tau.value = 16.0;
        e.microstructure_shape.push_back(shape);
        e.size_coefficients.push_back(edi::SizeCoefficient{"silicon", "Y20", 1.0});
        e.strain_coefficients.push_back(edi::StrainCoefficient{"silicon", "S400", 2.0});
    });
    std::string expected =
        count(1) + text("silicon") + fixed(2) + fixed(3) + count(1) + count(0) + minus_one();
    expected += count(1) + text("silicon") + text("shape") + text("native") + text("needle") +
                text("isotropic") + count(1) + count(2) + count(3);
    for (std::size_t value = 4; value <= 9; ++value) expected += fixed(value);
    expected += count(1) + text("silicon") + text("cylinder") + text("b");
    for (std::size_t value = 10; value <= 16; ++value) expected += fixed(value);
    expected += count(1) + text("silicon") + text("Y20") + fixed(1);
    expected += count(1) + text("silicon") + text("S400") + fixed(2);
    CHECK_MESSAGE(holds(encoding, expected),
                  "the texture, broadening, shape, size and strain rows follow each other");
}

TEST_CASE("experiment encoding: constant-wavelength widths and asymmetries keep their order") {
    const std::string encoding = encoded_with([](edi::ExperimentBase& e) {
        e.peak.broad_gauss_u = edi::Parameter{1.0};
        e.peak.broad_gauss_v = edi::Parameter{2.0};
        e.peak.broad_gauss_w = edi::Parameter{3.0};
        e.peak.broad_lorentz_x = edi::Parameter{4.0};
        e.peak.broad_lorentz_y = edi::Parameter{5.0};
        e.peak.broad_lorentz_z = edi::Parameter{6.0};
        e.peak.mixing_eta_0 = edi::Parameter{7.0};
        e.peak.mixing_eta_1 = edi::Parameter{8.0};
        e.peak.asym_fcj_1 = edi::Parameter{9.0};
        e.peak.asym_fcj_2 = edi::Parameter{10.0};
        e.peak.asym_beba_a0 = edi::Parameter{11.0};
        e.peak.asym_beba_b0 = edi::Parameter{12.0};
        e.peak.asym_beba_a1 = edi::Parameter{13.0};
        e.peak.asym_beba_b1 = edi::Parameter{14.0};
        e.peak.asym_beba_limit = edi::Parameter{15.0};
        e.peak.storage_kappa = edi::Parameter{16.0};
        e.instrument.setup_wavelength = edi::Parameter{1.0};
    });
    std::string expected;
    for (std::size_t value = 1; value <= 15; ++value) expected += "P" + fixed(value);
    expected += "K" + fixed(16) + "P" + fixed(1);
    CHECK_MESSAGE(holds(encoding, expected),
                  "the widths, mixing and asymmetry stand before the storage term");
}

TEST_CASE("experiment encoding: the sections after the phases' names keep their order") {
    const std::string encoding = encoded_with([](edi::ExperimentBase& e) {
        e.dataset_weight = 2.0;
        e.excluded_regions.push_back(edi::ExcludedRegion{1.0, 3.0});
        e.excluded_regions[0]->id = "low";
        e.excluded_regions[0]->axis = "d_spacing";
        e.peak.rise_time_epithermal_0 = edi::Parameter{4.0};
        e.instrument.calib_crossover_width = edi::Parameter{5.0};
        e.peak.gauss_law = "first";
        e.peak.lorentz_law = "second";
        e.peak.resolution_kind = "table";
        e.instrument.calib_d_to_tof_law = "crossover";
        e.peak_table.push_back(edi::PeakTableRow{});
        edi::PeakTableRow& knot = *e.peak_table[0];
        knot.id = "knot";
        knot.two_theta = 1.0;
        knot.d_spacing = 2.0;
        knot.broad_gauss_fwhm = 3.0;
        knot.broad_gauss_variance = 4.0;
        knot.broad_lorentz_fwhm = 5.0;
        knot.rise_alpha = 6.0;
        knot.decay_beta = 7.0;
        knot.centre_shift = 8.0;
        e.extracted_intensities.push_back(edi::ExtractedIntensity{});
        edi::ExtractedIntensity& extracted = *e.extracted_intensities[0];
        extracted.structure_id = "silicon";
        extracted.index_h = 1;
        extracted.index_k = 2;
        extracted.index_l = -1;
        extracted.f_squared.value = 9.0;
        e.special_reflections.push_back(edi::SpecialReflection{});
        edi::SpecialReflection& special = *e.special_reflections[0];
        special.structure_id = "silicon";
        special.index_h = 3;
        special.index_k = -1;
        special.index_l = 4;
        special.broad_gauss_sigma_0.value = 10.0;
        special.broad_lorentz_gamma_0.value = 11.0;
        special.calib_d_to_tof_offset.value = 12.0;
        e.background_estimate_mode = "auto";
        e.background_estimate_method = "arpls";
        e.background_estimate_width = 13.0;
        e.background_estimate_smoothness = 14.0;
        e.background_estimate_n_points = 15;
        e.background_estimate_tolerance = 16.0;
        e.background_estimate_in_peaks = "move";
        e.background_estimate_use_model = "ignore";
        e.background_estimate_max_terms = 6;
        e.sin_theta_over_lambda_max = 1.0;
        e.reflns_threshold_sigma = 3.0;
        e.reflns_threshold_basis = "amplitude";
        e.reflns_merge = "laue_class";
        e.reflns_absences = "exclude";
        e.excluded_reflections.push_back(edi::ExcludedReflection{1, 0, -1});
        e.excluded_reflections[0]->id = "spike";
    });
    std::string expected = text("silicon") + number(2);
    expected += count(1) + text("low") + number(1) + number(3) + text("d_spacing");
    expected += "Z" + text("_instrument_profile.rise_time_epithermal_0") + fixed(4);
    expected += "Z" + text("_instrument.calib_crossover_width") + fixed(5);
    expected += "R" + text("first") + text("second") + text("table") + text("crossover");
    expected += count(1) + text("knot");
    for (std::size_t value = 1; value <= 8; ++value) expected += number(value);
    expected += "I" + count(1) + text("silicon") + count(1) + count(2) + minus_one() + fixed(9);
    expected += "S" + count(1) + text("silicon") + count(3) + minus_one() + count(4) + fixed(10) +
                fixed(11) + fixed(12);
    expected += text("auto") + text("arpls") + "G" + number(13) + "G" + number(14) + count(15) +
                "G" + number(16) + text("move") + text("ignore") + count(6);
    expected += "S" + number(1) + "G" + number(3) + text("amplitude");
    expected += "M" + text("laue_class") + "A" + text("exclude");
    expected += "X" + count(1) + text("spike") + count(1) + count(0) + minus_one();
    CHECK_MESSAGE(holds(encoding, expected + text("single")),
                  "every declared section adds its bytes in this order, up to the fitting mode");
}

TEST_CASE("experiment encoding: sections that are not declared add nothing") {
    const std::string estimate = text("") + text("") + "--" + count(0) + "-" + text("") + text("") +
                                 count(0);
    const std::string expected = text("silicon") + number(1) + count(0) + estimate + "-" + text("");
    CHECK_MESSAGE(holds(encoded_with([](edi::ExperimentBase&) {}), expected + text("single")),
                  "after the phase's name only the weight and the empty settings are left");
}
