// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "edi/edit.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/row_entry.hpp"

// A row of Constraints or Excluded regions is checked as a whole before it is applied: what Add suggests, what a
// constraint does to the parameters, and why a region cannot be applied.
namespace {
namespace fs = std::filesystem;
const fs::path fixtures = fs::path(__FILE__).parent_path().parent_path().parent_path() / "fixtures";

const std::string first = "phase.atom_site.A.adp_iso", second = "phase.atom_site.B.adp_iso";

edi::Parameter& parameter(edi::Project& project, const std::string& name) {
    for (const auto& slot : edi::named_slots(project))
        if (slot.unique_name == name) return *slot.parameter;
    FAIL("The project has the parameter of the alias");
    throw std::logic_error(name);
}

// Two displacements, both free, without a constraint: `aliases` of them have an alias, a or b.
edi::Project two_displacements(std::size_t aliases) {
    auto project = edi::load_project((fixtures / "constraint_expressions/project").string());
    while (!project.constraints.empty()) edi::Edit::erase(project.constraints, 0)();
    while (project.aliases.size() > aliases) edi::Edit::erase(project.aliases, project.aliases.size() - 1)();
    for (const auto& [name, value] : {std::pair{first, 0.25}, std::pair{second, 0.75}}) {
        parameter(project, name).value = value;
        parameter(project, name).free = true;
    }
    return project;
}

void add(edi::Project& project, const std::string& id, const std::string& expression) {
    edi::ParameterConstraint row;
    row.id = id;
    row.expression = expression;
    project.constraints.push_back(row);
}

std::vector<std::pair<double, double>> regions(const edi::ExperimentBase& experiment) {
    std::vector<std::pair<double, double>> all;
    for (const auto& one : experiment.excluded_regions) all.emplace_back(one->first.get(), one->second.get());
    return all;
}

}  // namespace

TEST_CASE("Add suggests a link of two aliases of one kind, though both are free") {
    auto project = two_displacements(2);
    REQUIRE_MESSAGE(project.aliases.size() == 2, "The project has the aliases a and b of two displacements");
    CHECK_MESSAGE(edi::constraint_possible(project), "An alias without a constraint can get one");
    CHECK_MESSAGE(edi::suggested_constraint(project) == "b = a", "The second alias is set to the first one");
    CHECK_MESSAGE((project.constraints.empty() && parameter(project, second).free.get() && parameter(project, second).value.get() == 0.75),
                  "A suggestion changes nothing in the project");

    // The other way round would close a circle: what is left is a fixed value, the parameter's own.
    edi::Edit::constraint_append(project, [] {
        edi::ParameterConstraint row;
        row.id = std::string("tie");
        row.expression = std::string("b = a");
        return row;
    }())();
    CHECK_MESSAGE(edi::suggested_constraint(project) == "a = 0.25", "No suggestion closes a circle of two constraints");
}

TEST_CASE("Add suggests a value with one alias, and says why it has nothing to add") {
    auto project = two_displacements(1);
    CHECK_MESSAGE(edi::suggested_constraint(project) == "a = 0.25", "One alias is suggested equal to its own value");
    std::string reason = "unset";
    CHECK_MESSAGE((edi::constraint_possible(project, &reason) && reason.empty()), "There is no reason against it");

    add(project, "held", "a = 0.25");
    CHECK_MESSAGE((!edi::constraint_possible(project, &reason) && reason.find("Every alias has a constraint") != std::string::npos),
                  "With every alias constrained it says so: ", reason);
    CHECK_MESSAGE(edi::suggested_constraint(project).empty(), "Nothing is suggested then");

    auto bare = two_displacements(0);
    CHECK_MESSAGE((!edi::constraint_possible(bare, &reason) && reason.find("Add an alias first") != std::string::npos),
                  "Without an alias it asks for one first: ", reason);
}

TEST_CASE("The question names each parameter a constraint fixes or changes") {
    auto project = two_displacements(2);
    const auto change = [](edi::Project& copy) { add(copy, "tie", "b = a"); };
    const auto effects = edi::constraint_effects(project, change);
    REQUIRE_MESSAGE(effects.size() == 1, "Only the constrained parameter is named, not the one it follows");
    CHECK_MESSAGE((effects[0].unique_name == second && effects[0].before == 0.75 && effects[0].after == 0.25 && effects[0].ends_free && effects[0].changes_value),
                  "It gets the other's value and is no longer free");
    CHECK_MESSAGE((project.constraints.empty() && parameter(project, second).free.get()), "Asking changes nothing in the project");
    const std::string text = edi::constraint_question(project, "b = a", effects);
    for (const char* said : {"B of B", "b = a", "from 0.75 to 0.25", "no longer be free"})
        CHECK_MESSAGE(text.find(said) != std::string::npos, "The question says what will happen: ", text);

    parameter(project, second).value = 0.25;
    const std::string same = edi::constraint_question(project, "b = a", edi::constraint_effects(project, change));
    CHECK_MESSAGE((same.find("no longer be free") != std::string::npos && same.find("from") == std::string::npos),
                  "A value that stays is not given as a change: ", same);
    parameter(project, second).free = false;
    CHECK_MESSAGE(edi::constraint_effects(project, change).empty(), "Nothing is asked when nothing changes");
    CHECK_THROWS_MESSAGE(edi::constraint_effects(project, [](edi::Project& copy) { add(copy, "bad", "b = nobody"); }),
                         "A constraint that cannot hold is refused, not asked about");
}

TEST_CASE("A removed constraint gives the free mark back, and a refused row changes nothing") {
    auto project = two_displacements(2);
    add(project, "tie", "b = a");
    edi::complete_relations(project);
    REQUIRE_MESSAGE(!parameter(project, second).free.get(), "The constrained parameter is not free");
    CHECK_THROWS_MESSAGE(edi::Edit::constraint_row(project, *project.constraints[0], "other", "b = nobody")(), "An alias that is not there is refused");
    CHECK_MESSAGE((project.constraints[0]->id.value() == "tie" && project.constraints[0]->expression.value() == "b = a"),
                  "The refused row leaves the ID and the expression as they were");
    edi::Edit::constraint_row(project, *project.constraints[0], "half", "b = a/2")();
    CHECK_MESSAGE((project.constraints[0]->id.value() == "half" && project.constraints[0]->expression.value() == "b = a/2"),
                  "The ID and the expression are changed in one edit");
    edi::Edit::erase_constraint(project, 0, {second})();
    CHECK_MESSAGE(parameter(project, second).free.get(), "The parameter is free again without its constraint");
}

TEST_CASE("A region that cannot be applied says why") {
    // Measured from 50 to 89 in steps of 1.
    auto project = edi::load_project((fixtures / "fit_notes/stored").string());
    auto& experiment = *project.experiments[0];
    REQUIRE_MESSAGE(experiment.excluded_regions.empty(), "The project starts without a region");
    const auto problem = [&](std::optional<std::size_t> row, double start, double end) { return edi::excluded_region_problem(experiment, row, start, end); };
    CHECK_MESSAGE(problem({}, 49, 60).empty(), "A region over a part of the pattern can be applied");
    CHECK_MESSAGE(problem({}, 100, 120).empty(), "So can one beside the pattern");
    const std::string backwards = problem({}, 60, 50);
    CHECK_MESSAGE((backwards.find("50, is before the start, 60") != std::string::npos), "The two ends in the wrong order are named: ", backwards);
    CHECK_MESSAGE(!problem({}, std::numeric_limits<double>::quiet_NaN(), 60).empty(), "An end that is no number is refused");
    const std::string whole = problem({}, 49, 90);
    CHECK_MESSAGE((whole.find("no point") != std::string::npos && whole.find("50 to 89") != std::string::npos), "A region over the whole pattern is refused: ", whole);

    const auto row = [](const char* id, double start, double end) {
        edi::ExcludedRegion one(start, end);
        one.id = std::string(id);
        return one;
    };
    edi::Edit::excluded_region_row(experiment, {}, row("high", 60.5, 90))();
    CHECK_MESSAGE(!problem({}, 49, 60.2).empty(), "Two regions together may not cover the pattern");
    CHECK_MESSAGE(problem(0, 49, 60.2).empty(), "A changed region does not count its old range");
    CHECK_THROWS_MESSAGE(edi::Edit::excluded_region_row(experiment, {}, row("high", 50, 51))(), "A second region of the same ID is refused");
    edi::Edit::excluded_region_row(experiment, 0, row("low", 49, 60.2))();
    CHECK_MESSAGE((regions(experiment) == std::vector<std::pair<double, double>>{{49, 60.2}} && experiment.excluded_regions[0]->id.value() == "low"),
                  "The whole row is changed in one edit");
}
