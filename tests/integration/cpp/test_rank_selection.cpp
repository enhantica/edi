#include <doctest/doctest.h>

#include <cmath>
#include <filesystem>
#include <limits>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "../../project_copy.hpp"
#include "edi/edit.hpp"
#include "edi/history.hpp"
#include "edi/io.hpp"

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
    undetermined.uncertainty = std::numeric_limits<double>::quiet_NaN();

    const double original = edited.value;
    const auto edit = edi::Edit::value(edited, original + 0.125);
    const auto before = edi::capture(project, edit.footprint());
    edit();
    const auto changes = edi::changed_slots(before, edi::capture(project, edit.footprint()));
    REQUIRE_MESSAGE(edited.value == original + 0.125, "The edit changes the second coefficient");
    REQUIRE_MESSAGE((undetermined.uncertainty && std::isnan(*undetermined.uncertainty)),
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
