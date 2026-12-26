#include <doctest/doctest.h>

#include <stdexcept>
#include <string>
#include <vector>

#include "edi/fit_sequence.hpp"

TEST_CASE("Assistant sequence applies the signed correlation boundary and priority") {
    using edi::fit_sequence_rules::correlation_drops;
    const std::string x = "experiment.instrument_profile.broad_lorentz_x";
    const std::string y = "experiment.instrument_profile.broad_lorentz_y";
    const std::string z = "experiment.instrument_profile.broad_gauss_w";
    const std::vector<std::string> terms{x, y, z};

    for (const double correlation : {0.99, -0.99, 0.98, -0.98}) {
        CHECK_MESSAGE(correlation_drops({}, terms, {{x, y, correlation}}, {}).empty(),
                      "A pair at or within the signed threshold must retain both terms");
    }
    CHECK_MESSAGE(
        correlation_drops({}, terms, {{x, y, 0.9901}}, {}) == std::vector<std::string>{y},
        "The lower-order Lorentzian term must survive a positive crossing");
    CHECK_MESSAGE(
        correlation_drops({}, terms, {{x, y, -0.9901}}, {}) == std::vector<std::string>{y},
        "A strong negative pair must take the same rollback priority as a positive pair");
    CHECK_MESSAGE(
        correlation_drops({y}, {x, z}, {{x, y, -0.9901}}, {}) == std::vector<std::string>{x},
        "Previously accepted parameters must outrank new lower-order terms");
    CHECK_THROWS_AS_MESSAGE(correlation_drops({x, y}, {z}, {{x, y, -0.9901}}, {}),
                            std::domain_error,
                            "A strong pair among accepted terms must hand back the sequence");
}

TEST_CASE("A correlation from one limit of the model spares two terms accepted before, and no other") {
    using edi::fit_sequence_rules::correlation_drops;
    using Names = std::vector<std::string>;
    const std::string u = "experiment.instrument_profile.broad_gauss_u";
    const std::string v = "experiment.instrument_profile.broad_gauss_v";
    const std::string x = "experiment.instrument_profile.broad_lorentz_x";
    const std::string y = "experiment.instrument_profile.broad_lorentz_y";
    const std::string zero = "experiment.instrument.calib_twotheta_offset";
    const std::string cell = "structure.cell.length_a";
    const bool one_limit = true;

    for (const double correlation : {-0.998, 0.998}) {
        CAPTURE(correlation);
        CHECK_MESSAGE(correlation_drops({u, v}, {y}, {{u, v, correlation, one_limit}}, {}).empty(),
                      "Two accepted terms that one limit correlates must keep the step");
        CHECK_THROWS_AS_MESSAGE(correlation_drops({u, v}, {y}, {{u, v, correlation, false}}, {}),
                                std::domain_error,
                                "Two accepted terms that no single limit names must hand back");
        CHECK_MESSAGE(
            correlation_drops({u}, {v}, {{u, v, correlation, one_limit}}, {}) == Names{v},
            "A new term must be dropped although one limit names it with an accepted one");
        CHECK_MESSAGE(
            correlation_drops({v}, {u}, {{u, v, correlation, one_limit}}, {}) == Names{u},
            "The new term must be dropped wherever it stands in the pair");
        CHECK_MESSAGE(
            correlation_drops({}, {x, y}, {{x, y, correlation, one_limit}}, {}) == Names{y},
            "Of two new terms one must be dropped although one limit names both");
        CHECK_MESSAGE(
            correlation_drops({u, v}, {v}, {{u, v, correlation, one_limit}}, {}) == Names{v},
            "A term tried again must be dropped although it was accepted before");
    }
    const edi::fit_sequence_rules::Pair tied{u, v, -0.999, one_limit};
    const edi::fit_sequence_rules::Pair free{zero, cell, 0.997, false};
    CHECK_THROWS_AS_MESSAGE(correlation_drops({u, v, zero, cell}, {y}, {tied, free}, {}),
                            std::domain_error,
                            "A pair the data correlate must hand back beside a pair from a limit");
    CHECK_THROWS_AS_MESSAGE(correlation_drops({u, v, zero, cell}, {y}, {free, tied}, {}),
                            std::domain_error,
                            "The order of the pairs must not decide");
    CHECK_MESSAGE(correlation_drops({u, v, x}, {y}, {tied, {x, y, 0.995, false}}, {}) == Names{y},
                  "A spared pair must not keep a new term that another pair drops");
}

TEST_CASE("A fit that started at a limit keeps two new terms the limit correlates, and no other") {
    using edi::fit_sequence_rules::correlation_drops;
    using Names = std::vector<std::string>;
    const std::string u = "experiment.instrument_profile.broad_gauss_u";
    const std::string v = "experiment.instrument_profile.broad_gauss_v";
    const bool one_limit = true;
    const bool from_limit = true;

    for (const double correlation : {-0.998, 0.998}) {
        CAPTURE(correlation);
        CHECK_MESSAGE(
            correlation_drops({}, {u, v}, {{u, v, correlation, one_limit, from_limit}}, {}).empty(),
            "Two new terms must stay when the fit started at the limit that names both");
        CHECK_MESSAGE(
            correlation_drops({u}, {v}, {{u, v, correlation, one_limit, from_limit}}, {}) == Names{v},
            "A new term must still be dropped beside an accepted one");
        CHECK_MESSAGE(
            correlation_drops({v}, {u}, {{u, v, correlation, one_limit, from_limit}}, {}) == Names{u},
            "The new term must be dropped wherever it stands in the pair");
        CHECK_MESSAGE(
            correlation_drops({}, {u, v}, {{u, v, correlation, false, from_limit}}, {}) == Names{u},
            "A pair that no single limit names must be judged although the fit started at a limit");
    }
}

TEST_CASE("Assistant report converts factors and formats present and missing uncertainties") {
    edi::FitSequenceReport report;
    report.status = "completed";
    report.reason = "plateau";
    report.n_points = 2015;
    report.n_free = 15;
    report.reduced_chi_square = 2594.0 / 2000.0;
    report.rwp = 0.0721;
    report.parameters = {
        {"structure.cell.length_a", "cell a", "scale", 3.8, 3.89079, 0.00012, {}},
        {"structure.atom_sites[A].adp_iso", "A Biso", "adp", 2.0, 2.1643, 0.0047, {}},
        {"structure.atom_sites[B].adp_iso", "B Biso", "adp", 2.0, 2.2, {}, "not_estimated"},
    };
    const auto json = edi::fit_sequence_report_json(report);
    const auto table = edi::fit_sequence_report_text(report);
    CHECK_MESSAGE((json.find("\"rwp\":0.0721") != std::string::npos &&
                   table.find("Rwp 7.21 %") != std::string::npos),
                  "The machine fraction must be rendered as the independent FullProf percent");
    CHECK_MESSAGE((table.find("3.89079(12)") != std::string::npos &&
                   table.find("2.164(5)") != std::string::npos),
                  "The IUCr rounding rule must preserve both reference precision cases");
    CHECK_MESSAGE((json.find("\"su\":null,\"su_reason\":\"not_estimated\"") != std::string::npos &&
                   table.find("2.200000 (—)") != std::string::npos),
                  "Missing uncertainty must show an em dash and a machine-readable reason");
    CHECK_MESSAGE(table.find("Reduced chi-square: 1.297  N 2015  P 15") != std::string::npos,
                  "The table must make the fitted population and N minus P arithmetic visible");
}
