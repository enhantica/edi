// SPDX-License-Identifier: BSD-3-Clause
// What leaves a project takes its aliases and constraints along in the same edit (ADR-0024 point
// 11): what Undo and Redo make of it, and what an edit that fails leaves. The rows expected are
// those each test writes.
#include <doctest/doctest.h>

#include <exception>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "../../fixtures/projects/example_roots.hpp"
#include "edi/edit.hpp"
#include "edi/history.hpp"
#include "edi/io.hpp"

namespace {

using Strings = std::vector<std::string>;

// PbSO4 measured with neutrons (d1a) and with X-rays (lab). The rows of both are mixed, so that
// their order shows.
edi::Project two_experiments() {
    static const edi::Project loaded =
        edi::load_project(EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-xray-cwl_pbso4-d1a-lab/project",
                          [](const std::string&) {});
    edi::Project project = loaded;
    const auto alias = [&project](const char* id, const char* name) {
        edi::ParameterAlias row;
        row.id = std::string(id);
        row.parameter_unique_name = std::string(name);
        project.aliases.push_back(row);
    };
    const auto constraint = [&project](const char* id, const char* expression) {
        edi::ParameterConstraint row;
        row.id = std::string(id);
        row.expression = std::string(expression);
        project.constraints.push_back(row);
    };
    alias("n_a", "d1a.instrument_profile.asym_bb_a0");
    alias("x_a", "lab.instrument_profile.asym_bb_a0");
    alias("n_b", "d1a.instrument_profile.asym_bb_b0");
    alias("x_b", "lab.instrument_profile.asym_bb_b0");
    constraint("neutron", "n_b = n_a");
    constraint("xray", "x_b = x_a");
    constraint("across", "x_a = n_a");
    REQUIRE_MESSAGE(project.experiments.size() == 2, "the example has two experiments");
    (void)edi::apply_relations(project);
    return project;
}

std::size_t place(const edi::Project& project, const std::string& name) {
    for (std::size_t i = 0; i < project.experiments.size(); ++i)
        if (project.experiments[i]->name.value() == name) return i;
    REQUIRE_MESSAGE(false, "no experiment ", name);
    return 0;
}

Strings rows(const edi::Project& project) {
    Strings out;
    for (const auto& row : project.aliases)
        out.push_back(row->id.value() + " " + row->parameter_unique_name.value());
    for (const auto& row : project.constraints)
        out.push_back(row->id.value() + ": " + row->expression.value());
    return out;
}

const Strings kAll{"n_a d1a.instrument_profile.asym_bb_a0",
                   "x_a lab.instrument_profile.asym_bb_a0",
                   "n_b d1a.instrument_profile.asym_bb_b0",
                   "x_b lab.instrument_profile.asym_bb_b0",
                   "neutron: n_b = n_a",
                   "xray: x_b = x_a",
                   "across: x_a = n_a"};
const Strings kLab{"x_a lab.instrument_profile.asym_bb_a0",
                   "x_b lab.instrument_profile.asym_bb_b0", "xray: x_b = x_a"};

std::string refusal(const std::function<void()>& action) {
    try {
        action();
    } catch (const std::exception& error) {
        return error.what();
    }
    return {};
}

}  // namespace

TEST_CASE(
    "Undo of a removed experiment brings its names back in their order and Redo takes them "
    "again") {
    edi::Project project = two_experiments();
    REQUIRE_MESSAGE(rows(project) == kAll, "the project starts with every row");
    const edi::Edit removal = edi::Edit::erase_experiment(project, place(project, "d1a"));
    const edi::Capture before = edi::capture(project, removal.footprint());
    removal();
    const std::vector<edi::Slot> step =
        edi::changed_slots(before, edi::capture(project, removal.footprint()));
    const std::string folder = edi::link_folder(project);

    CHECK_MESSAGE(rows(project) == kLab,
                  "the removal leaves the rows of the other experiment alone");
    edi::Parameter& tied = *project.experiment().peak.asym_beba_a0;
    CHECK_FALSE_MESSAGE(tied.free.get(), "the parameter that lost its constraint is not free");

    for (int round = 0; round < 2; ++round) {
        CAPTURE(round);
        edi::restore_slots(project, step, edi::Side::Before, folder);
        CHECK_MESSAGE(project.experiments.size() == 2, "Undo brings the experiment back");
        CHECK_MESSAGE(rows(project) == kAll, "Undo brings every row back in its place");
        CHECK_MESSAGE(edi::relation_problem(project).empty(), "the relations hold again");
        edi::restore_slots(project, step, edi::Side::After, folder);
        CHECK_MESSAGE(project.experiments.size() == 1, "Redo removes the experiment");
        CHECK_MESSAGE(rows(project) == kLab, "Redo takes the same rows along");
    }
}

TEST_CASE("an edit that fails leaves every alias and constraint") {
    edi::Project project = two_experiments();
    edi::ExperimentBase& bank = *project.experiments[place(project, "d1a")];
    const std::vector<std::pair<const char*, edi::Edit>> edits{
        {"an experiment that is not there", edi::Edit::erase_experiment(project, 9)},
        {"a structure that is not there", edi::Edit::remove_structure(project, 9)},
        {"a phase that is not there", edi::Edit::remove_phase(project, bank, 9)},
        {"a background type that is not there", edi::Edit::background_type(bank, "none-such")},
    };
    for (const auto& [name, edit] : edits) {
        CAPTURE(name);
        CHECK_FALSE_MESSAGE(refusal([&edit = edit] { edit(); }).empty(), "the edit is refused");
        CHECK_MESSAGE(rows(project) == kAll, "every row is still there, in its order");
    }
}

TEST_CASE("an alias that named nothing before a removal stays and is refused as before") {
    edi::Project project = two_experiments();
    edi::ParameterAlias lost;
    lost.id = std::string("lost");
    lost.parameter_unique_name = std::string("lab.instrument_profile.none_such");
    project.aliases.push_back(lost);
    const std::string before = edi::relation_problem(project);
    REQUIRE_MESSAGE(before.find("lost") != std::string::npos,
                    "the alias is refused, by name: ", before);

    edi::Edit::erase_experiment(project, place(project, "d1a"))();

    Strings left = kLab;
    left.insert(left.begin() + 2, "lost lab.instrument_profile.none_such");
    CHECK_MESSAGE(rows(project) == left, "the alias is no part of what went");
    CHECK_MESSAGE(edi::relation_problem(project) == before, "and is refused in the same words");
}

TEST_CASE("names of what stays follow an experiment that data of another name replace") {
    edi::Project project = two_experiments();
    edi::BraggPdExperiment measured = *project.experiments[place(project, "d1a")];
    measured.name = std::string("measured");

    edi::Edit::load_data(project, *project.experiments[place(project, "d1a")],
                         std::move(measured))();

    REQUIRE_MESSAGE(project.experiments[place(project, "measured")]->data, "the data are loaded");
    Strings renamed = kAll;
    renamed[0] = "n_a measured.instrument_profile.asym_bb_a0";
    renamed[2] = "n_b measured.instrument_profile.asym_bb_b0";
    CHECK_MESSAGE(rows(project) == renamed, "every alias names its parameter under the new name");
    CHECK_MESSAGE(edi::relation_problem(project).empty(), "and the relations hold");
}

TEST_CASE(
    "a second structure gives a short alias its full name and Undo gives the short one back") {
    edi::Project project = two_experiments();
    edi::ParameterAlias row;
    row.id = std::string("lead");
    row.parameter_unique_name = std::string("structure.Pb.adp_iso");
    project.aliases.push_back(row);
    REQUIRE_MESSAGE(edi::relation_problem(project).empty(),
                    "the short name holds while there is one structure");
    Strings before = rows(project);
    edi::Structure second = *project.structures[0];
    second.name = std::string("second");

    const edi::Edit add = edi::Edit::add_structure(project, second);
    const edi::Capture held = edi::capture(project, add.footprint());
    add.apply_result(&project);  // as the app makes its edits
    const std::vector<edi::Slot> step =
        edi::changed_slots(held, edi::capture(project, add.footprint()));
    const std::string folder = edi::link_folder(project);

    Strings full = before;
    full[4] = "lead pbso4.atom_site.Pb.adp_iso";
    for (int round = 0; round < 2; ++round) {
        CAPTURE(round);
        CHECK_MESSAGE(rows(project) == full,
                      "only the short name changes, to the full one of the same parameter");
        CHECK_MESSAGE(edi::relation_problem(project).empty(),
                      "the relations hold with two structures");
        edi::restore_slots(project, step, edi::Side::Before, folder);
        CHECK_MESSAGE(rows(project) == before, "Undo gives the short name back");
        CHECK_MESSAGE(edi::relation_problem(project).empty(),
                      "the relations hold with one structure");
        edi::restore_slots(project, step, edi::Side::After, folder);
    }
}

TEST_CASE("an added experiment changes no alias of another and Undo leaves them") {
    edi::Project project = two_experiments();
    edi::ParameterAlias row;
    row.id = std::string("width");
    row.parameter_unique_name = std::string("lab.broad_gauss_w");
    project.aliases.push_back(row);
    const Strings before = rows(project);
    edi::BraggPdExperiment third = *project.experiments[place(project, "lab")];
    third.name = std::string("third");

    const edi::Edit add = edi::Edit::add_experiments(project, {third});
    const edi::Capture held = edi::capture(project, add.footprint());
    add();
    const std::vector<edi::Slot> step =
        edi::changed_slots(held, edi::capture(project, add.footprint()));
    REQUIRE_MESSAGE(project.experiments.size() == 3, "the experiment is added");
    CHECK_MESSAGE(edi::relation_problem(project).empty(), "every alias still names one parameter");
    edi::restore_slots(project, step, edi::Side::Before, edi::link_folder(project));
    CHECK_MESSAGE(rows(project) == before, "after Undo every row is as it was");
}

TEST_CASE("an edit that removes nothing leaves the written names byte for byte") {
    edi::Project project = two_experiments();
    edi::ExperimentBase& lab = *project.experiments[place(project, "lab")];
    edi::AtomSite& lead = *project.structures[0]->atom_sites[0];
    const auto names = [&project] {
        const std::string text = edi::block_edi_text(project, edi::BlockKind::ANALYSIS);
        return text.substr(text.find("_alias.id"));
    };
    const std::string before = names();
    const std::vector<std::pair<const char*, edi::Edit>> edits{
        {"a flag", edi::Edit::set_free(project, {{"lab.linked_structure.pbso4.scale", false}})},
        {"a text", edi::Edit::project_name(project, "lead_sulfate")},
        {"a choice of another ADP type",
         edi::Edit::adp_type(*project.structures[0], lead, "Uiso")},
        {"a choice of the same background", edi::Edit::background_type(lab, lab.background_type)},
    };
    for (const auto& [name, edit] : edits) {
        CAPTURE(name);
        edit();
        CHECK_MESSAGE(names() == before, "the aliases and constraints are written as before");
    }
}
