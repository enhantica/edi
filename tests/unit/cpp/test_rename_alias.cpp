// SPDX-License-Identifier: BSD-3-Clause
// An alias renamed takes its new name into the constraints that use it, so the tie holds. Expected
// texts typed by hand.
#include <doctest/doctest.h>

#include <string>

#include "edi/edit.hpp"
#include "edi/history.hpp"
#include "edi/model.hpp"

namespace {

edi::Project project_with(const std::string& expression) {
    edi::Project project;
    for (const char* id : {"width", "width_2", "scale"}) {
        edi::ParameterAlias alias;
        alias.id = id;
        project.aliases.push_back(alias);
    }
    edi::ParameterConstraint constraint;
    constraint.id = "tie";
    constraint.expression = expression;
    project.constraints.push_back(constraint);
    return project;
}

}  // namespace

TEST_CASE("a renamed alias is renamed in the constraints, whole names only") {
    edi::Project project = project_with("width = 0.6 * scale + sqrt(width_2)  * 1e3");
    edi::Edit::rename_alias(*project.aliases[2], "s")();
    CHECK_MESSAGE(
        project.constraints[0]->expression.value() == "width = 0.6 * s + sqrt(width_2)  * 1e3",
        "The new name replaces the whole name only, and every blank stays");
    // The id alone, as Python sets it.
    project.aliases[0]->id = "w";
    CHECK_MESSAGE(
        project.constraints[0]->expression.value() == "w = 0.6 * s + sqrt(width_2)  * 1e3",
        "A name set alone is renamed in the constraint too");
    CHECK_MESSAGE(project.constraints[0]->id.value() == "tie",
                  "The constraint itself keeps its own name");
}

TEST_CASE("undo and redo of an alias rename bring the constraint along") {
    edi::Project project = project_with("width = 0.6 * scale");
    const edi::Footprint relations = edi::Footprint::relations();
    const edi::Capture before = edi::capture(project, relations);
    edi::Edit::rename_alias(*project.aliases[2], "s")();
    const auto step = edi::changed_slots(before, edi::capture(project, relations));
    edi::restore_slots(project, step, edi::Side::Before, edi::link_folder(project));
    CHECK_MESSAGE(project.aliases[2]->id.value() == "scale",
                  "Undo gives the alias its first name again");
    CHECK_MESSAGE(project.constraints[0]->expression.value() == "width = 0.6 * scale",
                  "Undo gives the constraint the first name again");
    edi::restore_slots(project, step, edi::Side::After, edi::link_folder(project));
    CHECK_MESSAGE(project.aliases[2]->id.value() == "s",
                  "Redo gives the alias its new name again");
    CHECK_MESSAGE(project.constraints[0]->expression.value() == "width = 0.6 * s",
                  "Redo gives the constraint the new name again");
}

TEST_CASE(
    "a refused alias rename, or a name no expression can hold, leaves the constraints alone") {
    edi::Project project = project_with("width = 0.6 * scale");
    CHECK_THROWS_MESSAGE(edi::Edit::rename_alias(*project.aliases[2], "width")(),
                         "A name that another alias has is refused");
    CHECK_MESSAGE(project.aliases[2]->id.value() == "scale",
                  "The refused rename leaves the alias as it was");
    CHECK_MESSAGE(project.constraints[0]->expression.value() == "width = 0.6 * scale",
                  "The refused rename leaves the constraint as it was");
    for (const char* unusable : {"my scale", "pi", "2s"}) {
        edi::Project other = project_with("width = 0.6 * scale");
        edi::Edit::rename_alias(*other.aliases[2], unusable)();
        CHECK_MESSAGE(other.constraints[0]->expression.value() == "width = 0.6 * scale",
                      "The constraint keeps a name it can hold when the new one is not usable");
    }
}
