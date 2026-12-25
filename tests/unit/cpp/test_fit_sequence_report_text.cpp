// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "edi/fit_sequence.hpp"

// The expected texts are written by hand from the figures each report is given: six decimals for a plain number, two
// for a percent, the IUCr rule for a value with its uncertainty, and a dash for what the report does not hold.
namespace {

const std::string stage_heading = "\nStage | Status | Chi-square before → after | Rwp | Iterations | Note\n";

}  // namespace

TEST_CASE("A fit sequence report text lists its figures, datasets and parameter tables in order") {
    edi::FitSequenceReport report;
    report.status = "handed_back";
    report.reason = "correlated_anchor";
    report.experiments = {"d1a", "lab"};
    report.n_points = 120;
    report.n_free = 20;
    report.reduced_chi_square = 1.5;
    report.weighted_sum_of_squares = 150.0;
    report.rp = 0.05;
    report.rwp = 0.0721;
    edi::FitSequenceBank d1a, lab;
    d1a.name = "d1a";
    d1a.n_points = 70;
    d1a.rwp = 0.0625;
    d1a.chi_square = 90.0;
    d1a.rp = 0.05;
    d1a.rexp = 0.04;
    lab.name = "lab";
    lab.n_points = 50;
    lab.chi_square = 60.0;
    report.banks = {d1a, lab};
    report.relations = {{"mixed_site", "A.adp_iso = B.adp_iso", true}, {"unused", "x = 2 y", false}};
    report.parameters = {
        {"structure.cell.length_a", "cell a", "scale", 3.8, 3.89079, 0.00012, {}, {}, "Å"},
        {"structure.atom_sites[B].adp_iso", "B Biso", "adp", 2.0, 2.2, {}, "not_estimated", {}, "Å²"},
        {"experiment.instrument.calib_twotheta_offset", "zero", "scale", 0.0, 0.25, 0.0, {}, {}, "deg"},
    };
    report.held = {{"experiment.instrument.setup_wavelength", "wavelength:no_anchor", 1.494}};
    report.moments = {{"structure.moment", "Co1 moment", "magnetic", 0.0, 2.5, {}, {}, {}, "μB"}};

    const std::string expected =
        "Fit: handed_back (correlated_anchor)\n"
        "Datasets d1a, lab\n"
        "Reduced chi-square: 1.5  N 120  P 20  N − P 100\n"
        "Weighted sum of squares 150.000000\n"
        "Rp 5.00 %  Rwp 7.21 %  Rexp —\n"
        "  d1a  Rp 5.00 %  Rwp 6.25 %  Rexp 4.00 %  WSS 90.000000  N 70\n"
        "  lab  Rp —  Rwp —  Rexp —  WSS 60.000000  N 50\n"
        "Hold one of the coupled parameters or supply an independent anchor.\n"
        "\nRelations\n"
        "mixed_site | A.adp_iso = B.adp_iso\n"
        "unused | x = 2 y (disabled)\n"
        "\nParameter | Start | Value | Unit | Stage\n"
        "cell a | 3.8 | 3.89079(12) | Å | scale\n"
        "B Biso | 2 | 2.200000 (—) | Å² | adp\n"
        "zero | 0 | 0.250000 | deg | scale\n"
        "\nHeld by a rule | Rule\n"
        "experiment.instrument.setup_wavelength | wavelength:no_anchor | 1.494000\n"
        "\nMoment set by the magnetic modes | Value | Unit\n"
        "Co1 moment | 2.500000 | μB\n" +
        stage_heading;
    CHECK_MESSAGE(edi::fit_sequence_report_text(report) == expected, "Every part must stand in its place");
}

TEST_CASE("A single crystal fit sequence report text gives R factors on F squared and leaves empty tables out") {
    edi::FitSequenceReport report;
    report.status = "completed";
    report.family = edi::FitSequenceFamily::SingleCrystalCw;
    report.n_points = 40;
    report.n_free = 4;
    report.rp = 0.03;
    edi::FitSequenceBank heidi;
    heidi.name = "heidi";
    heidi.n_points = 40;
    heidi.rwp = 0.0625;
    heidi.chi_square = 72.0;
    heidi.rp = 0.03;
    report.banks = {heidi};

    const std::string expected =
        "Fit: completed\n"
        "Reduced chi-square: —  N 40  P 4  N − P 36\n"
        "Weighted sum of squares —\n"
        "R(F²) 3.00 %  wR(F²) —\n"
        "  heidi  R(F²) 3.00 %  wR(F²) 6.25 %  WSS 72.000000  N 40\n"
        "\nParameter | Start | Value | Unit | Stage\n" +
        stage_heading;
    CHECK_MESSAGE(edi::fit_sequence_report_text(report) == expected, "Only the parts with content must be written");
}

TEST_CASE("A fit sequence report text gives each stage its rows and closes with the one fit") {
    edi::FitSequenceStageOutcome scale;
    scale.name = "scale";
    scale.status = "accepted";
    scale.chi_square_before = 4.0;
    scale.chi_square_after = 2.0;
    scale.rwp = 0.0625;
    scale.iterations = 4;
    scale.tried = {"d1a.scale", "cell.a"};
    scale.accepted = {"d1a.scale"};
    scale.cell_anchors = {{"d1a", {"cell.a"}, {}}, {"lab", {"cell.b", "cell.c"}, "relation_outside_bank"}};

    edi::FitSequenceStageOutcome profile;
    profile.name = "profile";
    profile.scope = "d1a";
    profile.status = "reduced";
    profile.chi_square_before = 2.0;
    profile.chi_square_after = 1.5;
    profile.iterations = 7;
    profile.reason = "physical_check:width";
    profile.stopping_rule = "chi_square_change";
    profile.pair_first = "broad_x";
    profile.pair_second = "broad_y";
    profile.pair_correlation = -0.995;
    profile.undone = true;
    profile.chi_square_trial = 1.75;
    profile.first_stopping_rule = "step_size";
    profile.retry_removed = {"broad_u", "broad_y"};
    profile.residual_windows = {
        R"({"dataset_id":"d1a","weighted_rms":1.25,"background":{"weighted_rms":0.75},)"
        R"("worst_peaks":[{"centroid_shift":0.5,"width_ratio":1.25,"intensity_ratio":null}]})",
        R"({"dataset_id":"lab","weighted_rms":2,"background":null,"worst_peaks":null})"};

    edi::FitSequenceStageOutcome closing;
    closing.name = "one_fit";
    closing.status = "skipped";
    closing.reason = "nothing_left";

    edi::FitSequenceReport report;
    report.stages = {scale, profile};
    report.one_fit = closing;

    const std::string expected =
        stage_heading +
        "scale | accepted | 4.000000 → 2.000000 | 6.25 % | 4 | \n"
        "  Tried d1a.scale, cell.a\n"
        "  Cell seeded on d1a for cell.a\n"
        "  Cell seed skipped (relation_outside_bank) on lab for cell.b, cell.c\n"
        "  Accepted d1a.scale\n"
        "profile (d1a) | reduced | 2.000000 → 1.500000 | — | 7 | physical_check:width chi_square_change\n"
        "  Strongest pair broad_x / broad_y (-0.995000)\n"
        "  Undid trial 1.750000 for the check its reason names and the strongest pair above"
        " (trial stopped by step_size), retry held broad_u, broad_y\n"
        "  d1a residual RMS 1.250000  quiet RMS 0.750000\n"
        "    peak shift 0.500000  width 1.250000  intensity —\n"
        "  lab residual RMS 2.000000\n"
        "one_fit | skipped | — → — | — | 0 | nothing_left\n";
    const auto text = edi::fit_sequence_report_text(report);
    const auto start = text.find(stage_heading);
    REQUIRE_MESSAGE(start != std::string::npos, "The stage table must have its heading");
    CHECK_MESSAGE(text.substr(start) == expected, "Each stage must keep its rows, with the one fit last");
}
