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
    INFO("each use of the whole name changes; the longer name, the function and the blanks stay");
    edi::Edit::rename_alias(*project.aliases[2], "s")();
    CHECK(project.constraints[0]->expression.value() == "width = 0.6 * s + sqrt(width_2)  * 1e3");
    // The id alone, as Python sets it.
    project.aliases[0]->id = "w";
    CHECK(project.constraints[0]->expression.value() == "w = 0.6 * s + sqrt(width_2)  * 1e3");
    CHECK(project.constraints[0]->id.value() == "tie");
}

TEST_CASE("undo and redo of an alias rename bring the constraint along") {
    edi::Project project = project_with("width = 0.6 * scale");
    INFO("the alias and the constraint go back and forth together");
    const edi::Footprint relations = edi::Footprint::relations();
    const edi::Capture before = edi::capture(project, relations);
    edi::Edit::rename_alias(*project.aliases[2], "s")();
    const auto step = edi::changed_slots(before, edi::capture(project, relations));
    edi::restore_slots(project, step, edi::Side::Before, edi::link_folder(project));
    CHECK(project.aliases[2]->id.value() == "scale");
    CHECK(project.constraints[0]->expression.value() == "width = 0.6 * scale");
    edi::restore_slots(project, step, edi::Side::After, edi::link_folder(project));
    CHECK(project.aliases[2]->id.value() == "s");
    CHECK(project.constraints[0]->expression.value() == "width = 0.6 * s");
}

TEST_CASE(
    "a refused alias rename, or a name no expression can hold, leaves the constraints alone") {
    edi::Project project = project_with("width = 0.6 * scale");
    INFO("the expression stays readable: it keeps the name it had");
    CHECK_THROWS(edi::Edit::rename_alias(*project.aliases[2], "width")());
    CHECK(project.aliases[2]->id.value() == "scale");
    CHECK(project.constraints[0]->expression.value() == "width = 0.6 * scale");
    for (const char* unusable : {"my scale", "pi", "2s"}) {
        edi::Project other = project_with("width = 0.6 * scale");
        edi::Edit::rename_alias(*other.aliases[2], unusable)();
        CHECK(other.constraints[0]->expression.value() == "width = 0.6 * scale");
    }
}
