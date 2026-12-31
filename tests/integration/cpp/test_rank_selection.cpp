#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../../project_copy.hpp"
#include "edi/edit.hpp"
#include "edi/fit_sequence.hpp"
#include "edi/history.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/report.hpp"
#include "edi/scan.hpp"

namespace {

void check_selected_rank_paths(bool simulated_first) {
    const auto source =
        std::filesystem::path(__FILE__).parent_path() / "../../fixtures/rank_deficiency/near";
    test_support::ProjectCopy scratch(source);
    auto project = edi::load_project(scratch.path().string());
    auto& first = project.experiment();
    first.name = "alpha";
    auto second = std::make_shared<edi::BraggPdExperiment>(first);
    second->name = "omega";
    project.experiments.push_back(second);
    project.adopt_experiments();
    project.fitting_mode = "single";
    if (simulated_first) {
        first.calculation_only = true;
        for (const auto& term : first.background_terms) {
            term->coef.free = false;
        }
        first.data->intensity_meas = std::vector<double>{};
        first.data->intensity_meas_su = std::vector<double>{};
        // With a declared scan the single-fit entry reaches its measured-copy
        // path, while still fitting this one embedded measured pattern.
        project.sequential_fit.data_dir = "scan";
        project.sequential_fit.file_pattern = "*.xy";
    } else {
        project.single_fit_experiment = "omega";
    }
    const auto result = project.fit();
    const std::set<std::string> expected{
        "experiments[omega].background[1].coef", "experiments[omega].background[2].coef"};
    std::set<std::string> paths;
    for (const auto& [path, uncertainty] : result.uncertainty) {
        paths.insert(path);
        CHECK_MESSAGE(std::isnan(uncertainty),
                      "The non-first experiment has the authored near-null coefficient pair");
    }
    REQUIRE_MESSAGE(paths == expected, "The fit reaches only the non-first measured experiment's parent paths");
    const std::set<std::string> undetermined(result.undetermined_columns.begin(),
                                            result.undetermined_columns.end());
    CHECK_MESSAGE(undetermined == expected, "Returned rank names are the same keys as returned uncertainties");
}

}  // namespace

TEST_CASE("A named non-first experiment returns its parent-project rank names") {
    check_selected_rank_paths(false);
}

TEST_CASE("A measured-only fit returns its parent-project rank names") {
    check_selected_rank_paths(true);
}

TEST_CASE("An ordinary edit omits an untouched undetermined parameter from history") {
    const auto source =
        std::filesystem::path(__FILE__).parent_path() / "../../fixtures/rank_deficiency/near";
    test_support::ProjectCopy scratch(source);
    auto project = edi::load_project(scratch.path().string());
    auto& terms = project.experiment().background_terms;
    auto& undetermined = terms[0]->coef;
    auto& edited = terms[1]->coef;
    undetermined.uncertainty = crysta::Uncertainty::unknown();

    const double original = edited.value;
    const auto edit = edi::Edit::value(edited, original + 0.125);
    const auto before = edi::capture(project, edit.footprint());
    edit();
    const auto changes = edi::changed_slots(before, edi::capture(project, edit.footprint()));
    REQUIRE_MESSAGE(edited.value == original + 0.125, "The edit changes the second coefficient");
    REQUIRE_MESSAGE(undetermined.uncertainty.get().is_unknown(),
                    "The edit leaves the first coefficient undetermined");
    REQUIRE_MESSAGE(changes.size() == 1, "The edit records the Background section");

    undetermined.uncertainty = 0.25;
    const auto folder = edi::link_folder(project);
    edi::restore_slots(project, changes, edi::Side::Before, folder);
    CHECK_MESSAGE(edited.value == original, "Undo restores the edited coefficient");
    CHECK_MESSAGE(undetermined.uncertainty == 0.25, "Undo leaves the later uncertainty in place");
    edi::restore_slots(project, changes, edi::Side::After, folder);
    CHECK_MESSAGE(edited.value == original + 0.125, "Redo reapplies the edited coefficient");
    CHECK_MESSAGE(undetermined.uncertainty == 0.25, "Redo leaves the later uncertainty in place");
}

namespace {

namespace fs = std::filesystem;
using Names = std::set<std::string>;
constexpr auto left = "experiment.background.1.coef";
constexpr auto right = "omega.background.1.coef";

enum class Publication {
    Single,
    Joint,
    Independent,
    ScanStart,
    ScanContinue,
    ScanRefused,
    BankSwitch,
    MeasuredSubset,
    Staged,
    TiedDisabled,
    Legacy,
    TrueFlag,
    BadCell
};

void replace_literal(std::string& text, std::string_view from, std::string_view to) {
    const auto at = text.find(from);
    REQUIRE_MESSAGE(at != std::string::npos, "The fixture contains the authored field to replace");
    text.replace(at, from.size(), to);
}

void write_text(const fs::path& file, std::string_view text) {
    std::ofstream out(file, std::ios::binary);
    out << text;
    REQUIRE_MESSAGE(out.good(), "The authored publication input is writable");
}

std::string read_text(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    REQUIRE_MESSAGE(in.good(), "The authored publication input is readable");
    std::string contents{std::istreambuf_iterator<char>(in), {}};
    contents.erase(std::remove(contents.begin(), contents.end(), '\r'), contents.end());
    return contents;
}

// The names the saved result lists, read from the file itself.
Names saved_names(const fs::path& root) {
    std::istringstream lines(read_text(root / "analysis/analysis.edi"));
    Names names;
    std::string line;
    while (std::getline(lines, line) && line != "_fit_result_parameter.id") {}
    while (std::getline(lines, line) && !line.empty()) {
        if (line.starts_with('_')) continue;
        CHECK_MESSAGE(names.insert(line.substr(0, line.find(' '))).second,
                      "Each fitted parameter is listed once");
    }
    return names;
}

bool starts_only(Publication route) {
    return route == Publication::Legacy || route == Publication::TrueFlag ||
           route == Publication::BadCell;
}

void author_membership_input(const fs::path& directory, Publication route) {
    const bool two = route == Publication::Joint || route == Publication::Independent ||
                     route == Publication::BankSwitch || route == Publication::MeasuredSubset ||
                     route == Publication::Staged;
    const auto path = directory / "experiments/experiment.edi";
    auto experiment = read_text(path);
    experiment.resize(experiment.find("_background.type"));
    // The only free column is the constant. Offsets (-1,-1,-1,3)
    // about means 8 and 12 give each bank a finite s.u. of 1 in isolation.
    experiment +=
        "_background.type polynomial\n_background.origin 40\n"
        "loop_\n_background.id\n_background.order\n_background.coef\n"
        "1 0 4()\n2 1 0\n\nloop_\n_data.two_theta\n_data.intensity_meas\n"
        "_data.intensity_meas_su\n";
    constexpr auto obs = "40 7 1\n48 7 1\n56 7 1\n64 11 1\n";
    if (two) {
        auto second = experiment;
        replace_literal(second, "data_experiment", "data_omega");
        replace_literal(second, "structure 0", "second 0");
        write_text(path.parent_path() / "omega.edi",
                   second + "40 11 1\n48 11 1\n56 11 1\n64 15 1\n");
        auto structure = read_text(directory / "structures/structure.edi");
        replace_literal(structure, "data_structure", "data_second");
        write_text(directory / "structures/second.edi", structure);
    }
    std::string settings =
        "_edi.schema_version 3\n_minimizer.max_iterations 60\n_fitting_mode.type ";
    const bool scan = route == Publication::ScanStart || route == Publication::ScanContinue ||
                      route == Publication::ScanRefused;
    settings += scan                                ? "sequential\n"
                : route == Publication::Joint       ? "joint\n"
                : route == Publication::Independent ? "independent\n"
                                                    : "single\n";
    if (scan) {
        fs::create_directory(directory / "scan");
        write_text(directory / "scan/p0.xy", obs);
        write_text(directory / "scan/p1.xy", obs);
        settings += "_sequential_fit.data_dir scan\n_sequential_fit.file_pattern *.xy\n";
    }
    constexpr auto start =
        "\nloop_\n_fit_parameter.id\n_fit_parameter.start_value\n"
        "_fit_parameter.start_uncertainty\n_fit_parameter.start_tied\n";
    if (starts_only(route)) {
        settings += start;
        if (route != Publication::Legacy) settings += "_fit_parameter.fitted\n";
        settings += "experiment.background.1 4 0.25 .";
        settings += route == Publication::TrueFlag  ? " true\n"
                    : route == Publication::BadCell ? " maybe\n"
                                                    : "\n";
    } else if (route == Publication::TiedDisabled) {
        // In I 21 3 the authored Wyckoff a site has one basic x,x,x,
        // with x the representative and y the designated free axis.
        write_text(directory / "structures/ncaf.edi", R"edi(data_ncaf
_edi.schema_version 3
_space_group.name_h_m "I 21 3"
_space_group.coord_system_code 1
_cell.length_a 10.250256
_cell.length_b 10.250256
_cell.length_c 10.250256
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.wyckoff_letter
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
Al1 Al 0.25193 0.25193 0.25193 a 1 1 Biso
)edi");
        replace_literal(
            experiment, "_linked_structure.scale\nstructure 0",
            "_linked_structure.scale\n_linked_structure.enabled\nstructure 0 true\nncaf 1 false");
        settings +=
            "\nloop_\n_fit_parameter.id\n_fit_parameter.start_value\n"
            "_fit_parameter.start_uncertainty\nstructure.ncaf.Al1.fract_x 0.249 0.0008\n";
    }
    write_text(path, experiment + obs);
    write_text(directory / "analysis/analysis.edi", settings);
}

edi::ScanResultIndex scan_index(const edi::Project& project) {
    auto index = edi::index_scan_results(project, edi::scan_datasets(project));
    REQUIRE_MESSAGE(index.error.empty(), "The scan's own persisted point rows are readable");
    return index;
}

void check_point_membership(const edi::Project& project, bool refused) {
    const auto index = scan_index(project);
    Names columns;
    for (const auto& parameter : index.parameters) columns.insert(parameter.name);
    CHECK_MESSAGE(columns == Names{left},
                  "Only the point's free constant has value and s.u. columns");
    const auto files = edi::scan_datasets(project).files;
    const auto point = [&](std::string_view name) -> const edi::ScanResultIndex::Row& {
        const auto found = std::find_if(files.begin(), files.end(), [&](const auto& file) {
            return fs::path(file).filename() == name;
        });
        REQUIRE_MESSAGE(found != files.end(),
                        "Each authored measured file is present in the scan");
        return index.rows.at(static_cast<std::size_t>(found - files.begin()));
    };
    CHECK_MESSAGE(point("p0.xy").converged, "The first point retains a successful fit");
    const auto& terminal = point("p1.xy");
    CHECK_MESSAGE(terminal.converged != refused, "The terminal row retains its own outcome");
    if (refused) {
        CHECK_MESSAGE(terminal.termination == "refused",
                      "The terminal attempt publishes a refusal rather than estimated parameters");
    }
}

void write_scan_row(std::ostream& out, const std::vector<std::string>& cells) {
    for (std::size_t column = 0; column < cells.size(); ++column) {
        if (column) out << ',';
        out << cells[column];
    }
    out << '\n';
}

void refuse_terminal(const fs::path& root, const edi::Project& project) {
    const auto index = scan_index(project);
    auto first = edi::read_scan_row(project, index.rows.front().offset);
    auto last = edi::read_scan_row(project, index.rows.back().offset);
    const auto assign = [&](std::string_view name, std::string value) {
        const auto column = std::find(index.header.begin(), index.header.end(), name);
        REQUIRE_MESSAGE(column != index.header.end(), "The saved row carries the selected field");
        last.at(static_cast<std::size_t>(column - index.header.begin())) = std::move(value);
    };
    assign("fit_result.success", "False");
    assign("fit_result.reduced_chi_square", "nan");
    assign("fit_result.termination", "refused");
    assign("fit_result.iterations", "3");
    std::ofstream out(root / "analysis/results.csv", std::ios::binary);
    write_scan_row(out, index.header);
    write_scan_row(out, first);
    write_scan_row(out, last);
    REQUIRE_MESSAGE(out.good(), "A retained refusal replaces only the terminal row");
}

}  // namespace

TEST_CASE("A publication owns exactly the population its fit represents") {
    struct Case {
        const char* name;
        Publication route;
        Names before;
        Names after;
    };
    const Case cases[] = {
        {"single", Publication::Single, {}, {left}},
        {"joint", Publication::Joint, {}, {left, right}},
        {"independent experiments", Publication::Independent, {}, {left, right}},
        {"start scan", Publication::ScanStart, {}, {}},
        {"continue without fitting a point", Publication::ScanContinue, {}, {}},
        {"retain a terminal refusal", Publication::ScanRefused, {}, {}},
        {"switch banks", Publication::BankSwitch, {left}, {right}},
        {"fit measured subset", Publication::MeasuredSubset, {left}, {right}},
        {"adopt staged fit with an unchanged bank", Publication::Staged, {left}, {left, right}},
        {"disabled phase with a tied Undo-only Start", Publication::TiedDisabled, {}, {left}},
        {"legacy Start alone", Publication::Legacy, {}, {}},
        {"legacy Start with a true flag", Publication::TrueFlag, {}, {}},
        {"bad fitted cell", Publication::BadCell, {}, {}},
    };
    for (const auto& row : cases) {
        SUBCASE(row.name) {
            const test_support::ProjectCopy copy(fs::path(__FILE__).parent_path() /
                                                 "../../fixtures/rank_deficiency/near");
            const auto& root = copy.path();
            author_membership_input(root, row.route);
            auto project = edi::load_project(root.string());
            const bool scan = row.route == Publication::ScanStart ||
                              row.route == Publication::ScanContinue ||
                              row.route == Publication::ScanRefused;
            const bool refused = row.route == Publication::ScanRefused;
            if (scan && row.route != Publication::ScanStart) {
                project.fit_sequential();
                check_point_membership(project, false);
                if (refused) refuse_terminal(root, project);
                write_text(root / "scan/p0-gap.xy", "40 0 1\n48 0 1\n56 0 1\n64 0 1\n");
                project = edi::load_project(root.string());
            }
            if (!row.before.empty()) {
                project.single_fit_experiment = "experiment";
                project.fit();
                project.single_fit_experiment = "omega";
            }
            if (row.route == Publication::MeasuredSubset) {
                auto& first = project.experiment();
                first.calculation_only = true;
                first.background_terms[0]->coef.free = false;
                first.data->intensity_meas = std::vector<double>{};
                first.data->intensity_meas_su = std::vector<double>{};
                project.sequential_fit.data_dir = "scan";
                project.sequential_fit.file_pattern = "*.xy";
                fs::create_directory(root / "scan");
                write_text(root / "scan/p0.xy", "40 7 1\n48 7 1\n56 7 1\n64 11 1\n");
            }
            if (starts_only(row.route)) {
                CHECK_MESSAGE(project.experiment().background_terms[0]->coef.start_value == 4.0,
                              "The old input keeps its Undo Start, and its flag names nothing");
            }
            if (row.route == Publication::TiedDisabled) {
                const auto tied =
                    std::find_if(project.structures.begin(), project.structures.end(),
                                 [](const auto& structure) { return structure->name == "ncaf"; });
                REQUIRE_MESSAGE(tied != project.structures.end(),
                                "The disabled phase is in the project");
                auto& atom = (*tied)->atom_sites[0];
                // Exercise the raw native flag an omitted phase carries across
                // publication, before the next surface reconciles its axes.
                atom->fract_y.free = true;
                CHECK_FALSE_MESSAGE(project.experiment().linked_structures[1]->enabled.get(),
                                    "The phase with tied coordinates is disabled for this fit");
                REQUIRE_MESSAGE(
                    (!atom->fract_x.free && atom->fract_y.free &&
                     atom->fract_x.start_value == 0.249),
                    "The disabled tied phase loads the fixed representative's older Start");
            }
            CHECK_MESSAGE(edi::varied_by_fit(project) == row.before,
                          "The pre-publication population comes from the earlier authored fit");
            const auto footprint = edi::Footprint::loaded();
            const auto before = edi::capture(project, footprint);
            if (scan) {
                std::size_t completed = 0;
                const auto result =
                    project.fit_sequential({}, {}, {}, [&](const auto&) { ++completed; });
                CHECK_MESSAGE(completed == (row.route == Publication::ScanStart ? 2 : 0),
                              "Continue makes no fresh estimate in the all-zero gap");
                if (refused) {
                    CHECK_MESSAGE((result.values.empty() && result.uncertainty.empty()),
                                  "The terminal refusal has no published fitted slot");
                }
            } else if (row.route == Publication::Staged) {
                const auto& prior = project.experiment().background_terms[0]->coef;
                const auto state = std::pair{prior.value.get(), prior.uncertainty.get()};
                edi::FitSequenceOptions options;
                options.subset = {"experiments[experiment].background[1].coef",
                                  "experiments[omega].background[1].coef"};
                project.fitting_mode = "independent";
                const auto result = edi::run_fit_sequence(project, options);
                REQUIRE_MESSAGE((result.status == "completed" && result.n_free == 2),
                                "The staged fit actually accepts both authored constants");
                const auto& settled = project.experiment().background_terms[0]->coef;
                CHECK_MESSAGE((state == std::pair{settled.value.get(), settled.uncertainty.get()}),
                              "The previously settled bank retains exactly its value and s.u.");
                CHECK_MESSAGE(
                    project.experiments[1]->background_terms[0]->coef.value == doctest::Approx(12),
                    "The other bank changes to its authored fitted mean");
            } else if (!starts_only(row.route)) {
                const auto result = row.route == Publication::Joint ? project.fit_joint()
                                    : row.route == Publication::Independent
                                        ? project.fit_independent()
                                        : project.fit();
                CHECK_MESSAGE(result.values.size() == row.after.size(),
                              "The numeric publication estimates the authored number of columns");
            }
            CHECK_MESSAGE(edi::varied_by_fit(project) == row.after,
                          "Live membership names exactly the fitted population");
            edi::save_project(project, root.string());
            CHECK_MESSAGE(saved_names(root) == row.after,
                          "The saved result lists exactly what it varied, and a scan lists nothing");
            CHECK_MESSAGE(read_text(root / "analysis/analysis.edi").find("_fit_parameter.fitted") ==
                              std::string::npos,
                          "The Start rows no longer state what the fit varied");
            auto reopened = edi::load_project(root.string());
            CHECK_MESSAGE(edi::varied_by_fit(reopened) == row.after,
                          "The fit population survives writing and reopening the project");
            if (scan) check_point_membership(reopened, refused);

            edi::History history;
            edi::History::Step step;
            step.changes = edi::changed_slots(before, edi::capture(project, footprint));
            step.folder = edi::link_folder(project);
            if (step.changes.empty()) {
                CHECK_MESSAGE(row.before == row.after,
                              "A no-op creates no new population or history step");
                continue;
            }
            const auto id = history.commit(std::move(step));
            auto transition = [&](edi::Side side, const Names& expected) {
                const auto* pending =
                    side == edi::Side::Before ? history.next_undo() : history.next_redo();
                REQUIRE_MESSAGE((pending && pending->id == id),
                                "Undo and Redo replay the recorded edit");
                edi::restore_slots(project, pending->changes, side, pending->folder);
                if (side == edi::Side::Before)
                    history.undone(id);
                else
                    history.redone(id);
                CHECK_MESSAGE(edi::varied_by_fit(project) == expected,
                              "History restores the exact population");
                if (scan) check_point_membership(project, refused);
            };
            transition(edi::Side::Before, row.before);
            transition(edi::Side::After, row.after);
        }
    }
}

namespace {

// The fitted values that read undetermined, those of them that come with an advice, and the advice.
struct Shown {
    Names undetermined;
    Names advised;
    std::string advice;
    bool operator==(const Shown&) const = default;
};

Shown shown_after_fit(edi::Project& project) {
    Shown shown;
    for (const auto& slot : edi::named_slots(project)) {
        if (!edi::su_undetermined(*slot.parameter)) continue;
        shown.undetermined.insert(slot.unique_name);
        if (edi::su_rank_undetermined(project.fit_result, slot.unique_name)) {
            shown.advised.insert(slot.unique_name);
        }
    }
    if (!shown.advised.empty()) shown.advice = edi::rank_advice(project.fit_result);
    return shown;
}

}  // namespace

TEST_CASE("Undo and Redo of a fit bring back the advice for undetermined values") {
    const auto source = fs::path(__FILE__).parent_path() / "../../fixtures/rank_deficiency/near";
    test_support::ProjectCopy scratch(source);
    auto project = edi::load_project(scratch.path().string());
    const auto folder = edi::link_folder(project);
    edi::History history;
    const auto recorded = [&](const auto& action) {
        const auto before = edi::capture(project, edi::Footprint::loaded());
        action();
        edi::History::Step step;
        step.changes = edi::changed_slots(before, edi::capture(project, edi::Footprint::loaded()));
        step.folder = folder;
        history.commit(std::move(step));
    };
    const auto undo = [&] {
        const auto* step = history.next_undo();
        REQUIRE_MESSAGE(step != nullptr, "The history holds a step to undo");
        edi::restore_slots(project, step->changes, edi::Side::Before, step->folder);
        history.undone(step->id);
    };
    const auto redo = [&] {
        const auto* step = history.next_redo();
        REQUIRE_MESSAGE(step != nullptr, "The history holds a step to redo");
        edi::restore_slots(project, step->changes, edi::Side::After, step->folder);
        history.redone(step->id);
    };

    // The data of this project cannot separate its two background coefficients.
    const Names pair{"experiment.background.1.coef", "experiment.background.2.coef"};
    const Shown both{pair, pair, "the data cannot separate them, so 1 of them must be fixed"};
    const Shown none{};
    recorded([&] { project.fit(); });
    REQUIRE_MESSAGE(shown_after_fit(project) == both, "The first fit names the pair and advises to fix one");
    recorded([&] {
        auto& fixed = project.experiment().background_terms[1]->coef;
        fixed.free = false;
        fixed.uncertainty = crysta::Uncertainty::none();
    });
    recorded([&] { project.fit(); });
    REQUIRE_MESSAGE(shown_after_fit(project) == none, "With one of the pair fixed the fit determines the other");

    undo();
    undo();
    CHECK_MESSAGE(shown_after_fit(project) == both, "Undo of the second fit brings back the names and the advice");
    undo();
    CHECK_MESSAGE(shown_after_fit(project).advised.empty(), "Undo of the first fit leaves no advice");
    redo();
    CHECK_MESSAGE(shown_after_fit(project) == both, "Redo of the first fit brings back the names and the advice");
    redo();
    redo();
    CHECK_MESSAGE(shown_after_fit(project) == none, "Redo of the second fit takes the names and the advice away");
}

TEST_CASE("A reopened exact fit gives no advice for its unknown uncertainty") {
    const auto source = fs::path(__FILE__).parent_path() / "../../fixtures/rank_deficiency/near";
    test_support::ProjectCopy scratch(source);
    author_membership_input(scratch.path(), Publication::Single);
    // Every point lies exactly on the constant background the fit starts from.
    const auto file = scratch.path() / "experiments/experiment.edi";
    auto text = read_text(file);
    replace_literal(text, "40 7 1\n48 7 1\n56 7 1\n64 11 1\n", "40 4 1\n48 4 1\n56 4 1\n64 4 1\n");
    write_text(file, text);
    auto project = edi::load_project(scratch.path().string());
    project.fit();
    edi::save_project(project, scratch.path().string());
    auto reopened = edi::load_project(scratch.path().string());
    const Shown expected{{"experiment.background.1.coef"}, {}, {}};
    CHECK_MESSAGE(shown_after_fit(reopened) == expected,
                  "An exact fit gives no uncertainty, which is no reason to fix the value");
}
