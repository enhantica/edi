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

TEST_CASE("A fit sequence report text says how far the fit ended above its start") {
    edi::FitSequenceReport report;
    report.rise.emplace();
    report.rise->start = 9407.64449;
    report.rise->end = 9411.679143;
    report.rise->held = {{"experiment.width", "undetermined", 0.0}, {"structure.moment", "undetermined", 0.25}};
    const std::string sums = "The weighted sum of squares ended above the start: 9407.644490 → 9411.679143\n";
    const std::string held =
        "Held at another value than the project had: experiment.width at 0.000000, structure.moment at 0.250000\n";

    const auto whole = edi::fit_sequence_report_text(report);
    CHECK_MESSAGE(whole.find("\n" + sums + held) != std::string::npos,
                  "Both sums stand in one line and the held terms with their values in the next");

    report.rise->scope = "lab";
    CHECK_MESSAGE(edi::fit_sequence_report_text(report).find("\nDataset lab: " + sums + held) != std::string::npos,
                  "A rise of one dataset names it");

    report.rise->held.clear();
    const auto bare = edi::fit_sequence_report_text(report);
    CHECK_MESSAGE((bare.find(sums) != std::string::npos && bare.find("Held at another value") == std::string::npos),
                  "Without a held term the second line is left out");

    report.rise.reset();
    CHECK_MESSAGE(edi::fit_sequence_report_text(report).find("above the start") == std::string::npos,
                  "Without a rise the text says nothing about one");
}

TEST_CASE("A fit sequence report that gave the project back does not call a result kept") {
    edi::FitSequenceStageOutcome refit;
    refit.name = "refit";
    refit.status = "skipped";
    refit.reason = "same_selection";
    edi::FitSequenceReport report;
    report.stages = {refit};
    const std::string kept = "the last kept result stands";
    CHECK_MESSAGE(edi::fit_sequence_report_text(report).find(kept) != std::string::npos,
                  "A run that keeps its result and has nothing else to try says so");

    report.status = "handed_back";
    report.reason = "objective_rose";
    report.project_restored = true;
    report.rise.emplace();
    report.rise->start = 801.0;
    report.rise->end = 835.5;
    report.trial.emplace();
    report.trial->stage = "plateau";
    report.trial->reduced_chi_square = 1.25;
    const std::string advice = "The result fits worse than the project did at the start; the project is unchanged.";
    const auto text = edi::fit_sequence_report_text(report);
    CHECK_MESSAGE(text.find(kept) == std::string::npos, "A run that gave the project back kept no result");
    CHECK_MESSAGE(text.find("Last trial, not kept (plateau): reduced chi-square 1.250000") != std::string::npos,
                  "The result given up is told as a trial");
    CHECK_MESSAGE(text.find("801.000000 → 835.500000\n" + advice + "\n") != std::string::npos,
                  "The advice follows the two sums");

    const auto json = edi::fit_sequence_report_json(report);
    CHECK_MESSAGE(json.find("\"suggested_action\"") != std::string::npos, "The JSON report has the advice as well");
    CHECK_MESSAGE(json.find(advice) != std::string::npos, "The advice in the JSON report has the same words");
}
