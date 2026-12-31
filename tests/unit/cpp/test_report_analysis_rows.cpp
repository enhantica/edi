// SPDX-License-Identifier: BSD-3-Clause
#include "../../fixtures/projects/example_roots.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "../../project_copy.hpp"
#include "edi/io.hpp"
#include "edi/report_model.hpp"

// The analysis rows of a report, written out by hand: a label is the dictionary's with its first
// letter made a capital, and each number has its dictionary format (two decimals for the reduced
// χ², a percentage with two decimals for an R factor, three significant digits for a tolerance).
// A tolerance drops the zeros at its end (0.1 and 0.0001). A fit statistic preserves its
// declared precision (0.000120), including at the boundary between the two notations.

namespace {
const std::filesystem::path kRoot =
    std::filesystem::path(__FILE__).parent_path().parent_path().parent_path().parent_path();
const std::filesystem::path kPowder = kRoot / "tests/fixtures/loop_parameter_ids/line-segment";
const std::filesystem::path kSingleCrystal =
    kRoot / EDI_TEST_FIXED_EXAMPLES_DIR "/sc-neut-cwl_tb2ti2o7-heidi_basic/project";

// The rows of one analysis category, each as "label | text | units".
std::vector<std::string> analysis_rows(const edi::Project& project, std::string_view id) {
    edi::ReportOptions options;
    options.hidden = {"charts", "correlations", "reflections", "data", "evolution"};
    const edi::ReportModel model = edi::build_report(project, options);
    std::vector<std::string> ids;
    std::vector<std::string> rows;
    for (const edi::ReportCategory& category : model.analysis) {
        ids.push_back(category.id);
        if (category.id != id) {
            continue;
        }
        for (const edi::ReportRow& row : category.rows) {
            rows.push_back(row.label + " | " + row.text + " | " + row.units);
        }
    }
    const std::vector<std::string> order{"software", "minimizer", "fitting_mode", "fit_result"};
    CHECK_MESSAGE(ids == order, "The analysis categories keep their order");
    return rows;
}

// A finished fit with every value the report shows.
void add_fit(edi::Project& project) {
    edi::FitResultRecord& record = project.fit_result;
    record.result_kind = "deterministic";
    record.scope = "single";  // a fit of the values the project holds
    record.success = true;
    record.exit_reason = "done";
    record.iterations = 7;
    record.fitting_time = 12.0;
    record.stopping_rule = "chi_square_change";
    record.stopping_value = 0.0625;
    record.last_shift_su = 0.25;
    record.start_adjustments = {"first from 0 to 1", "second from 0 to 2"};
    record.reduced_chi_square = 1.25;
    record.prof_r_factor = 0.0625;
    record.prof_wr_factor = 0.125;
}
}  // namespace

TEST_CASE("A report's minimizer rows name the default stop rules and tolerances") {
    const edi::Project project = edi::empty_project("rows", "");
    const std::vector<std::string> expected{
        "Type | crysta | ",
        "Max iterations | 50 | ",
        "Stop rules | χ² change or Shift/s.u. | ",
        "χ² change tolerance | 0.0001 | ",
        "Shift/s.u. tolerance | 0.1 | ",
    };
    CHECK(analysis_rows(project, "minimizer") == expected);
    CHECK(analysis_rows(project, "fitting_mode") ==
          std::vector<std::string>{"Mode | Single experiment | "});
    CHECK(analysis_rows(project, "fit_result") ==
          std::vector<std::string>{"Overall status | Not fitted yet | "});
    const std::vector<std::string> software = analysis_rows(project, "software");
    REQUIRE(software.size() == 2);
    CHECK(software[0].starts_with("Framework | edi "));
    CHECK(software[1] == "Calculator | crysta | ");
}

TEST_CASE("A report's minimizer rows show only the tolerance of the declared stop rule") {
    edi::Project project = edi::empty_project("rows", "");
    project.descent = "ladder";
    project.minimizer_max_iterations = 80;
    project.minimizer_chi_square_tolerance = 0.25;
    project.minimizer_shift_tolerance = 0.5;
    project.minimizer_moments_near_zero = "keep_free";
    project.minimizer_stop_rules = "shift_su";
    CHECK(analysis_rows(project, "minimizer") ==
          std::vector<std::string>{"Type | crysta (ladder) | ", "Max iterations | 80 | ",
                                   "Stop rules | Shift/s.u. | ", "Shift/s.u. tolerance | 0.5 | ",
                                   "Magnetic moments near zero | Keep free | "});
    project.minimizer_stop_rules = "chi_square_change";
    CHECK(analysis_rows(project, "minimizer") ==
          std::vector<std::string>{"Type | crysta (ladder) | ", "Max iterations | 80 | ",
                                   "Stop rules | χ² change | ", "χ² change tolerance | 0.25 | ",
                                   "Magnetic moments near zero | Keep free | "});
}

TEST_CASE("A report's fit rows of a powder keep their order and name each experiment") {
    edi::Project project = edi::load_project(kPowder.string());
    REQUIRE(project.experiments.size() == 1);
    add_fit(project);
    project.experiments[0]->fit_prof_wr_factor = 0.25;
    const std::vector<std::string> expected{
        "Overall status | Success | ",
        "Time | 12 | s",
        "Iterations | 7 | ",
        "Stopped by | χ² change (0.0625) | ",
        "Last largest shift/s.u. | 0.25 | ",
        "Starting values adjusted | first from 0 to 1; second from 0 to 2 | ",
        "Reduced χ² | 1.25 | ",
        "Rwp | 12.50 | %",
        "Rwp, bank | 25.00 | %",
    };
    CHECK(analysis_rows(project, "fit_result") == expected);
}

TEST_CASE("A report distinguishes small settings from the precision of fit statistics") {
    edi::Project project = edi::load_project(kPowder.string());
    add_fit(project);
    project.minimizer_chi_square_tolerance = 0.000120;
    project.fit_result.reduced_chi_square = 0.000120;
    const auto tolerance = analysis_rows(project, "minimizer");
    const auto fit = analysis_rows(project, "fit_result");
    CHECK_MESSAGE(std::ranges::find(tolerance, "χ² change tolerance | 0.00012 | ") != tolerance.end(),
                  "A setting drops its trailing fractional zero above the plain-decimal boundary");
    CHECK_MESSAGE(std::ranges::find(fit, "Reduced χ² | 0.000120 | ") != fit.end(),
                  "The same magnitude in a report statistic preserves its declared precision");
    project.fit_result.reduced_chi_square = 0.000012;
    const auto smaller_fit = analysis_rows(project, "fit_result");
    CHECK_MESSAGE(std::ranges::find(smaller_fit, "Reduced χ² | 1.20×10⁻⁵ | ") != smaller_fit.end(),
                  "The report statistic preserves its precision when the value needs scientific notation");
}

TEST_CASE("An instrument in the report uses the value of its saved parameter") {
    const auto source = kRoot / "tests/fixtures/table_display";
    struct Example {
        std::string_view token;
        std::string_view shown;
    };
    for (const auto& [token, shown] : std::vector<Example>{
             {"1e-4", "0.0001"},
             {"0.0001", "0.0001"},
             {"0.000120", "0.00012"},
             {"0.0000037(0.00000000809)", "3.700(9)×10⁻⁶"},
         }) {
        CAPTURE(token);
        const test_support::ProjectCopy copy(source);
        const auto instrument = copy.path() / "experiments/experiment.edi";
        std::ifstream input(instrument);
        std::string block((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        input.close();
        constexpr std::string_view old = "_instrument.calib_twotheta_offset 0\n";
        const auto offset = block.find(old);
        REQUIRE_MESSAGE(offset != std::string::npos, "The authored input has a distinct instrument offset");
        block.replace(offset, old.size(), "_instrument.calib_twotheta_offset " + std::string(token) + "\n");
        std::ofstream(instrument) << block;
        std::ofstream(copy.path() / "project.edi", std::ios::app) << "\n_su_format.rule iucr_19\n";
        const auto project = edi::load_project(copy.path().string());
        edi::ReportOptions options;
        options.hidden = {"charts", "correlations", "reflections", "data", "evolution"};
        const auto report = edi::build_report(project, options);
        REQUIRE_MESSAGE(report.experiments.size() == 1, "The copied witness reports its one instrument-bearing experiment");
        const auto& categories = report.experiments.front().categories;
        const auto category = std::ranges::find_if(categories, [](const auto& part) { return part.id == "instrument"; });
        REQUIRE_MESSAGE(category != categories.end(), "The report exposes the actual instrument section");
        CHECK_MESSAGE(std::ranges::count_if(category->rows, [shown](const auto& row) { return row.text == shown; }) == 1,
                      "The report has exactly one instrument value with the hand-expected notation and uncertainty");
    }
}

TEST_CASE("A report's fit rows leave out the values a fit did not record") {
    edi::Project project = edi::load_project(kPowder.string());
    REQUIRE(project.experiments.size() == 1);
    add_fit(project);
    edi::FitResultRecord& record = project.fit_result;
    record.exit_reason = "max_iter";
    record.stopping_rule.clear();
    record.last_shift_su.reset();
    record.start_adjustments.clear();
    record.reduced_chi_square.reset();
    record.prof_wr_factor.reset();
    CHECK(analysis_rows(project, "fit_result") ==
          std::vector<std::string>{"Overall status | Max iterations | ", "Time | 12 | s",
                                   "Iterations | 7 | "});
}

TEST_CASE("A report's fit rows of a single crystal give both R factors over F²") {
    edi::Project project = edi::load_project(kSingleCrystal.string());
    REQUIRE(project.experiments.size() == 1);
    REQUIRE(project.experiments[0]->reflections.has_value());
    add_fit(project);
    // The experiment's own factor has no row here.
    project.experiments[0]->fit_prof_wr_factor = 0.25;
    const std::vector<std::string> expected{
        "Overall status | Success | ",
        "Time | 12 | s",
        "Iterations | 7 | ",
        "Stopped by | χ² change (0.0625) | ",
        "Last largest shift/s.u. | 0.25 | ",
        "Starting values adjusted | first from 0 to 1; second from 0 to 2 | ",
        "Reduced χ² | 1.25 | ",
        "R(F²) | 6.25 | %",
        "WR(F²) | 12.50 | %",
    };
    CHECK(analysis_rows(project, "fit_result") == expected);
}

TEST_CASE("A report's fit rows of a scan are its template file's with the scan's counts") {
    const test_support::ProjectCopy copy(kPowder);
    const std::filesystem::path analysis = copy.path() / "analysis";
    std::ofstream(analysis / "analysis.edi")
        << "_edi.schema_version 3\n_fitting_mode.type sequential\n"
           "_minimizer.max_iterations 80\n\n"
           "_sequential_fit.data_dir scan\n_sequential_fit.file_pattern *.dat\n"
           "_sequential_fit.template_file b.dat\n";
    std::filesystem::create_directory(copy.path() / "scan");
    for (const std::string name : {"a.dat", "b.dat", "c.dat", "d.dat"}) {
        std::ofstream(copy.path() / "scan" / name) << "40 5 1\n44 6 1\n";
    }
    // Three of the four files are fitted, and one of the three failed.
    std::ofstream(analysis / "results.csv")
        << "file_path,fit_result.reduced_chi_square,fit_result.success,fit_result.iterations,"
           "bank.background.pA.intensity,bank.background.pA.intensity.uncertainty\n"
           "scan/a.dat,1.5,True,3,4,0.5\n"
           "scan/b.dat,2.25,True,9,4,0.5\n"
           "scan/c.dat,3.5,False,80,4,0.5\n";
    const edi::Project project = edi::load_project(copy.path().string());
    const std::vector<std::string> expected{
        "Dataset | b.dat | ",   "Dataset status | Success | ", "Iterations | 9 | ",
        "Reduced χ² | 2.25 | ", "Files fitted | 3/4 | ",       "Converged | 2 | ",
        "Failed | 1 | ",
    };
    CHECK(analysis_rows(project, "fit_result") == expected);
    CHECK(analysis_rows(project, "fitting_mode") ==
          std::vector<std::string>{"Mode | Sequential: each from the previous | "});
}
