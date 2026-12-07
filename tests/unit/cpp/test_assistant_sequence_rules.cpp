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
