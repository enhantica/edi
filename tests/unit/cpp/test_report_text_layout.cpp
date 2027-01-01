#include <doctest/doctest.h>

#include <limits>
#include <memory>
#include <string>

#include "edi/model.hpp"
#include "edi/report.hpp"
#include "scan_progress.hpp"

namespace {

void check_contains(const std::string& text, const std::string& fragment, const char* requirement) {
    INFO(text);
    INFO(fragment);
    CHECK_MESSAGE(text.find(fragment) != std::string::npos, requirement);
}

// A cell in P 1 with one isotropic site in U.
edi::Structure one_site_structure(const std::string& name) {
    edi::Structure structure;
    structure.name = name;
    structure.space_group.name_h_m = "P 1";
    structure.cell.length_a.value = 5.0;
    structure.cell.length_b.value = 6.0;
    structure.cell.length_c.value = 7.0;
    auto site = std::make_shared<edi::AtomSite>();
    site->id = "Si1";
    site->type_symbol = "Si";
    site->wyckoff_letter = "a";
    site->adp_type = "Uiso";
    site->adp_iso.value = 0.005;
    structure.atom_sites.push_back(site);
    return structure;
}

// Row `completed` of four on a wide terminal, each file fitted in this run and none failed.
std::string terminal_row(int completed, double elapsed, double chi2, bool final_row = false) {
    return edi::detail::scan_progress_row(completed, 4, elapsed, completed, completed, 0, 1.0, chi2, chi2, "a.dat",
                                          200, final_row);
}

}  // namespace

TEST_CASE("Parameter table counts Pawley intensities without listing them") {
    edi::FitResultBase outcome;
    outcome.values["structure.cell.length_a"] = 5.0;
    outcome.intensity_columns = 3;
    // One listed parameter and three intensities are four free parameters.
    check_contains(edi::parameter_table(outcome),
                   "\n  refined parameters (4 free, 3 of them Pawley intensities, not listed):\n",
                   "The heading counts the intensities with the rest and says that they are not listed");
}

TEST_CASE("Parameter table explains undefined and large uncertainties under the rows") {
    edi::FitResultBase outcome;
    outcome.values = {{"structure.cell.length_a", 5.0}, {"structure.cell.length_b", 6.0}};
    outcome.uncertainty = {{"structure.cell.length_a", 8.0}, {"structure.cell.length_b", 0.5}};
    const std::string flagged = edi::parameter_table(outcome);
    check_contains(flagged,
                   "\n  - !       a poorly determined or strongly correlated parameter:\n"
                   "      structure.cell.length_a: s.u. larger than the value\n",
                   "An uncertainty of 8 on a cell length of 5 is named under the table");
    CHECK_MESSAGE(flagged.find("- undetermined") == std::string::npos,
                  "A table whose uncertainties are all known has no note on undetermined ones");

    outcome.uncertainty = {{"structure.cell.length_a", std::numeric_limits<double>::quiet_NaN()},
                           {"structure.cell.length_b", 0.5}};
    const std::string undefined = edi::parameter_table(outcome);
    check_contains(undefined, "\n  - undetermined the fit gave it no usable standard uncertainty (none, or zero)\n",
                   "An uncertainty the fit did not give is explained under the table, without a guess at its cause");
    outcome.undetermined_columns = {"structure.cell.length_a"};
    check_contains(edi::parameter_table(outcome),
                   "\n  - undetermined the fit gave it no usable standard uncertainty (none, or zero); where the "
                   "fit's rank shows it:\n"
                   "      cell a. The data cannot determine it, so fix it.\n",
                   "Where the rank of the fit names one parameter alone, the note says to fix it");
    // Two columns that are equal or opposite leave one direction open.
    outcome.uncertainty["structure.cell.length_b"] = std::numeric_limits<double>::quiet_NaN();
    outcome.undetermined_columns = {"structure.cell.length_a", "structure.cell.length_b"};
    outcome.rank_deficiency = 1;
    check_contains(edi::parameter_table(outcome),
                   "\n  - undetermined the fit gave it no usable standard uncertainty (none, or zero); where the "
                   "fit's rank shows it:\n"
                   "      cell a, cell b. "
                   "The data cannot separate them, so 1 of them must be fixed.\n",
                   "Where the rank of the fit names two parameters, the note says how many of them to fix");
    CHECK_MESSAGE(undefined.find("- !") == std::string::npos,
                  "An undefined uncertainty is not reported as a poorly determined value");

    edi::FitResultBase series;
    const std::string width = "experiment.instrument_profile.broad_gauss_w";
    const std::string scale = "experiment.linked_structures[sample].scale";
    series.values = {{width, 0.2}, {scale, 1.0}};
    series.undetermined_columns = {width, scale};
    series.rank_deficiency = 3;
    for (const char* file : {"first.xye", "last.xye"}) {
        edi::SeriesPointResult point;
        point.point = file;
        point.values = {{width, 0.2}};
        point.undetermined_columns = {width};
        point.rank_deficiency = 1;
        series.series_points.push_back(point);
    }
    const std::string table = edi::parameter_table(series);
    const auto marker = table.find("fit's rank shows it:\n");
    REQUIRE_MESSAGE(marker != std::string::npos, "The series has one rank legend below the table");
    const auto start = table.find('\n', marker) + 1;
    const auto legend = table.substr(start, table.find('\n', start) - start);
    check_contains(legend, "peak broadening W (first.xye)", "The earlier dataset names its own width");
    check_contains(legend, "peak broadening W (last.xye)", "The final dataset names its own width");
    check_contains(legend, "phase sample scale", "The shared scale is named with its phase and dictionary label");
    CHECK_MESSAGE(legend.find("phase sample scale (") == std::string::npos,
                  "A shared scale is not attributed to either dataset");
    CHECK_MESSAGE(legend.ends_with(". The data cannot separate them, so 3 of them must be fixed."),
                  "The same series legend counts both dataset widths and the shared scale");
}

TEST_CASE("Parameter table names the structures whose intensities come from the pattern") {
    edi::Project project;
    project.structures.clear();
    project.structures.push_back(one_site_structure("first"));
    edi::Structure second = one_site_structure("second");
    second.calc_method = "pawley";
    project.structures.push_back(second);
    auto& links = project.experiments[0]->linked_structures;  // the experiment of a new project
    links.clear();
    for (const char* name : {"first", "second"}) {
        edi::LinkedStructure link;
        link.structure_id = name;
        links.push_back(link);
    }
    check_contains(edi::parameter_table(edi::FitResultBase{}, &project), "\n  calculation: second Pawley\n",
                   "Only the structure that is not calculated from its atoms is named");
    links[1]->enabled = false;
    CHECK_MESSAGE(edi::parameter_table(edi::FitResultBase{}, &project).find("calculation:") == std::string::npos,
                  "A structure whose only link is disabled takes no intensities from the pattern");
}

TEST_CASE("Parameter table finds a parameter under both spellings of its block") {
    edi::Project project;
    project.structures.clear();
    project.experiments.clear();  // no experiment hides a structure that it does not link
    project.structures.push_back(one_site_structure("first"));
    project.structures.front()->cell.length_a.free = true;
    project.structures.front()->cell.length_b.free = true;
    edi::FitParameterCorrelation pair;
    pair.id = "pair";
    pair.source_kind = "deterministic";
    pair.parameter_unique_name_i = "first.cell.length_a";
    pair.parameter_unique_name_j = "first.cell.length_b";
    pair.correlation = 0.97;
    project.fit_result.correlations.push_back(pair);

    edi::FitResultBase outcome;
    outcome.values = {{"structure.atom_sites[Si1].adp_iso", 0.005},
                      {"structures[first].atom_sites[Si1].adp_iso", 0.005},
                      {"structures[first].cell.length_a", 5.0}};
    const std::string table = edi::parameter_table(outcome, &project);
    // The name column is 16 characters wide: the label and unit of a site in U take 9 of them.
    const std::string name = "\n  U iso, Å²" + std::string(7, ' ');
    check_contains(table, name + "structure.atom_sites[Si1].adp_iso ",
                   "The short root of the only structure leads to the site's own label");
    check_contains(table, name + "structures[first].atom_sites[Si1].adp_iso ",
                   "The root with the structure's name leads to the same label");
    check_contains(table, "\n      structures[first].cell.length_a: strongly correlated with b (first) (r = 0.97)\n",
                   "The correlated partner is named under the table");
}

TEST_CASE("Terminal progress columns shrink only after a delay and rows are throttled") {
    edi::detail::scan_progress_heading("widths", true, 4, false, 200);
    const std::string up = "\x1b[1A";  // one line up, to the heading
    check_contains(terminal_row(1, 10.0, 123.45), up, "A value wider than its heading redraws the heading");
    CHECK_MESSAGE(terminal_row(2, 10.05, 1.0).empty(),
                  "A row 0.05 seconds after the last one is not drawn: at most ten are drawn a second");

    // The range column holds the 13 characters of 123.45-123.45, then the 10 of its heading; 1.00-1.00 takes 9.
    const std::string kept = terminal_row(2, 11.0, 1.0);
    check_contains(kept, "1.00  " + std::string(4, ' ') + "1.00-1.00", "A narrower value keeps the column at first");
    CHECK_MESSAGE(kept.find(up) == std::string::npos, "The heading stays while no width changes");
    const std::string shrunk = terminal_row(3, 13.0, 1.0);
    check_contains(shrunk, "│ 1.00  " + std::string(1, ' ') + "1.00-1.00",
                   "The column fits its heading once the values were narrower for two seconds");
    check_contains(shrunk, up, "The heading is redrawn with the narrower column");

    CHECK_MESSAGE(!terminal_row(3, 13.01, 1.0, true).empty(), "The closing row is drawn whatever the time");
}
