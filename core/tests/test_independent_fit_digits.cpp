// SPDX-License-Identifier: BSD-3-Clause
// The figures of independent fits have all their digits, as those of a single and a joint fit do: they are rounded only
// where a file or a page writes them. The expected ones are made here from each dataset's own fit.
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <locale>
#include <sstream>
#include <string>
#include <vector>

#include "edi/fit_sequence.hpp"
#include "edi/io.hpp"
#include "example_copy.hpp"

namespace {

bool same(double one, double other) { return std::abs(one - other) <= 1e-11 * std::abs(other); }

double number(const std::string& text) {
    std::istringstream in(text);
    in.imbue(std::locale::classic());
    double value = 0.0;
    return in >> value ? value : std::numeric_limits<double>::quiet_NaN();
}

std::vector<std::string> cells(const std::string& line) {
    std::vector<std::string> out;
    std::istringstream in(line);
    for (std::string cell; std::getline(in, cell, ',');) out.push_back(cell);
    return out;
}

// The one row of analysis/results.csv, by column.
double in_table(const edi_tests::ExampleCopy& copy, const std::string& column) {
    std::istringstream in(copy.read("analysis/results.csv"));
    std::string header, row;
    std::getline(in, header);
    std::getline(in, row);
    const std::vector<std::string> names = cells(header), values = cells(row);
    const auto found = std::ranges::find(names, column);
    const auto at = static_cast<std::size_t>(found - names.begin());
    return at < values.size() ? number(values[at]) : std::numeric_limits<double>::quiet_NaN();
}

void check_figures(const edi::Project& project, const edi::FitResultBase& result, const edi_tests::ExampleCopy& copy) {
    REQUIRE(result.banks.size() == 2);
    double chi_square = 0.0, weight = 0.0;
    for (const edi::BankMetric& bank : result.banks) {
        CAPTURE(bank.name);
        chi_square += bank.chi_square;
        weight += bank.chi_square / (bank.rwp * bank.rwp);
        const auto held = std::ranges::find_if(project.experiments, [&](const auto& one) { return one->name.value() == bank.name; });
        REQUIRE(held != project.experiments.end());
        CHECK(same((*held)->fit_chi_square.value_or(0.0), bank.chi_square));
        CHECK(same((*held)->fit_prof_wr_factor.value_or(0.0), bank.rwp));
    }
    const edi::FitResultRecord& record = project.fit_result;
    REQUIRE(record.degrees_of_freedom > 0);
    const double reduced = chi_square / record.degrees_of_freedom, rwp = std::sqrt(chi_square / weight);
    CHECK(same(result.reduced_chi_square, reduced));
    CHECK(same(result.rwp, rwp));
    CHECK(same(record.reduced_chi_square.value_or(0.0), reduced));
    CHECK(same(record.prof_wr_factor.value_or(0.0), rwp));
    CHECK(same(record.objective_value.value_or(0.0), chi_square));  // what a staged fit compares
    // The table has two digits of the same figure.
    const double unit = std::pow(10.0, std::floor(std::log10(reduced)) - 1.0);
    CHECK(std::abs(in_table(copy, "fit_result.reduced_chi_square") - reduced) <= 0.5 * unit * (1.0 + 1e-9));
}

}  // namespace

TEST_CASE("independent fits keep all digits of their figures") {
    const edi_tests::ExampleCopy copy("pd-xray-cwl_ceo2-round-robin");
    edi::Project project = edi::load_project(copy.root());
    REQUIRE(project.fitting_mode == "independent");
    const edi::FitResultBase result = project.fit_independent();
    check_figures(project, result, copy);
}

TEST_CASE("a staged fit of independent datasets keeps all digits of its figures") {
    const edi_tests::ExampleCopy copy("pd-xray-cwl_ceo2-round-robin");
    edi::Project project = edi::load_project(copy.root());
    const edi::FitSequenceReport report = edi::run_fit_sequence(project, {});
    CAPTURE(report.reason);
    REQUIRE(report.status == "completed");
    if (!report.result) {
        FAIL_CHECK("no fit was kept");
        return;
    }
    check_figures(project, *report.result, copy);
}
