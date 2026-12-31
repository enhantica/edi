#include <doctest/doctest.h>

#include <string>

#include "edi/fit_sequence.hpp"

TEST_CASE("Assistant report converts factors and formats present and missing uncertainties") {
    edi::FitSequenceReport report;
    report.status = "completed";
    report.result.emplace();
    report.reason = "everything";
    report.n_points = 2015;
    report.n_free = 15;
    report.reduced_chi_square = 2594.0 / 2000.0;
    report.rwp = 0.0721;
    report.parameters = {
        {"structure.cell.length_a", "cell a", "profile.cell", 3.8, 3.89079, 0.00012, {}},
        {"structure.atom_sites[A].adp_iso", "A Biso", "structure.displacements", 2.0, 2.1643, 0.0047, {}},
        {"structure.atom_sites[B].adp_iso", "B Biso", "structure.displacements", 2.0, 2.2, {}, "not_estimated"},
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
