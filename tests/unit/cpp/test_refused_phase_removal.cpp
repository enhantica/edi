// A refused change of the structures or of their links leaves the project as it was: its
// relations, its recorded fit starts, what a save writes and what Undo would record.
#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "../../fixtures/projects/example_roots.hpp"
#include "edi/edit.hpp"
#include "edi/history.hpp"
#include "edi/io.hpp"
#include "edi/sharing.hpp"

namespace {

using Strings = std::vector<std::string>;

const std::string kFirst = "expt_n2";
const std::string kSecond = "expt_s2";

// Two banks, each linking ferrite and austenite, with a size and strain row for both phases in
// both banks.
edi::Project two_banks_two_phases() {
    // Read once, its measured points left out: no test here needs them.
    static const edi::Project loaded = [] {
        edi::Project read = edi::load_project(EDI_TEST_FIXED_EXAMPLES_DIR
                                              "/pd-neut-tof_ferrite-austenite-beer_joint/project",
                                              [](const std::string&) {});
        for (const auto& experiment : read.experiments) experiment->data.reset();
        return read;
    }();
    edi::Project project = loaded;
    project.aliases.clear();
    project.constraints.clear();
    for (const auto& experiment : project.experiments) {
        for (const char* phase : {"ferrite", "austenite"}) {
            edi::SampleBroadening row;
            row.structure_id = phase;
            row.broad_gauss_size.value = 10.0;
            row.broad_lorentz_size.value = 20.0;
            experiment->sample_broadening.push_back(row);
        }
    }
    REQUIRE_MESSAGE(project.experiments.size() == 2, "the example has two banks");
    REQUIRE_MESSAGE(project.experiments[0]->name.value() == kFirst,
                    "the first bank has its shipped name");
    REQUIRE_MESSAGE(project.experiments[1]->name.value() == kSecond,
                    "the second bank has its shipped name");
    REQUIRE_MESSAGE(project.structures.size() == 2, "the example has two phases");
    return project;
}

void alias(edi::Project& project, const std::string& id, const std::string& name) {
    edi::ParameterAlias row;
    row.id = id;
    row.parameter_unique_name = name;
    project.aliases.push_back(row);
}

void constraint(edi::Project& project, const std::string& id, const std::string& expression) {
    edi::ParameterConstraint row;
    row.id = id;
    row.expression = expression;
    project.constraints.push_back(row);
}

// One relation of the first bank's size terms, with the copy an older project gets for its second
// phase.
void copied_relation(edi::Project& project) {
    const std::string at = kFirst + ".microstructure.";
    alias(project, "sg", at + "ferrite.size_gauss");
    alias(project, "sl", at + "ferrite.size_lorentz");
    alias(project, "sg_austenite", at + "austenite.size_gauss");
    alias(project, "sl_austenite", at + "austenite.size_lorentz");
    constraint(project, "r", "sl = 2*sg");
    constraint(project, "r_austenite", "sl_austenite = 2*sg_austenite");
}

Strings alias_rows(const edi::Project& project) {
    Strings out;
    for (const auto& row : project.aliases)
        out.push_back(row->id.value() + " " + row->parameter_unique_name.value());
    return out;
}

Strings constraint_ids(const edi::Project& project) {
    Strings out;
    for (const auto& row : project.constraints) out.push_back(row->id.value());
    return out;
}

std::size_t structure_index(const edi::Project& project, const std::string& name) {
    for (std::size_t i = 0; i < project.structures.size(); ++i)
        if (project.structures[i]->name.value() == name) return i;
    throw std::runtime_error("no structure " + name);
}

// Makes the edit, which has to be refused with `named` in its message and with nothing for Undo to
// record.
void check_refused(edi::Project& project, const edi::Edit& edit, const std::string& named) {
    const edi::Capture before = edi::capture(project, edit.footprint());
    std::string message = "accepted";
    try {
        edit();
    } catch (const std::exception& refusal) {
        message = refusal.what();
    }
    CHECK_MESSAGE(message.find(named) != std::string::npos,
                  "the refusal names what holds the edit back: ", message);
    CHECK_MESSAGE(edi::changed_slots(before, edi::capture(project, edit.footprint())).empty(),
                  "a refused edit leaves nothing for Undo");
}

}  // namespace

TEST_CASE("a phase an alias holds back keeps its relations") {
    edi::Project project = two_banks_two_phases();
    copied_relation(project);
    // The strain is no part of the relation copied for the phase, so an alias of it refuses the removal.
    edi::ExperimentBase& bank = *project.experiments[0];
    bank.sample_broadening[1]->broad_gauss_strain.value = 5.0;
    alias(project, "z", kFirst + ".microstructure.austenite.strain_gauss");
    const Strings aliases = alias_rows(project);

    check_refused(project, edi::Edit::remove_phase(project, bank, 1), "'z'");

    CHECK_MESSAGE(bank.linked_structures.size() == 2, "the refused phase is still there");
    CHECK_MESSAGE((constraint_ids(project) == Strings{"r", "r_austenite"}),
                  "both relations are still there");
    CHECK_MESSAGE(alias_rows(project) == aliases, "every alias is still there");

    // The next edit, a new scale, is all that Undo records, and a save after it still holds the
    // relation.
    const edi::Capture before = edi::capture(project, edi::Footprint::document());
    edi::Edit::value(project.experiments[0]->linked_structures[0]->scale, 300.0)();
    const std::vector<edi::Slot> step =
        edi::changed_slots(before, edi::capture(project, edi::Footprint::document()));
    CHECK_FALSE_MESSAGE(step.empty(), "the next edit is recorded");
    CHECK_MESSAGE((std::none_of(step.begin(), step.end(),
                                [](const edi::Slot& slot) {
                                    return slot.section == edi::Section::Relations;
                                })),
                  "the next edit records no relation");
    const std::string saved = edi::block_edi_text(project, edi::BlockKind::ANALYSIS);
    for (const char* row : {"sg_austenite expt_n2.microstructure.austenite.size_gauss",
                            "sl_austenite expt_n2.microstructure.austenite.size_lorentz",
                            "r_austenite \"sl_austenite = 2*sg_austenite\""})
        CHECK_MESSAGE(saved.find(row) != std::string::npos,
                      "the saved text still holds the row: ", row);
}

TEST_CASE("a structure goes with its aliases in every experiment and its copies of the relation") {
    edi::Project project = two_banks_two_phases();
    copied_relation(project);
    alias(project, "z", kSecond + ".microstructure.austenite.size_lorentz");

    edi::Edit::remove_structure(project, structure_index(project, "austenite"))();

    CHECK_MESSAGE(project.structures.size() == 1, "the structure is gone");
    CHECK_MESSAGE((constraint_ids(project) == Strings{"r"}),
                  "only the copied relation goes with it");
    CHECK_MESSAGE(
        (alias_rows(project) == Strings{"sg " + kFirst + ".microstructure.ferrite.size_gauss",
                                        "sl " + kFirst + ".microstructure.ferrite.size_lorentz"}),
        "the aliases of the first phase stay");
}

TEST_CASE("the recorded fit start moves to the phase that stays only once the other is removed") {
    for (const bool whole_structure : {false, true}) {
        CAPTURE(whole_structure);
        edi::Project project = two_banks_two_phases();
        edi::ExperimentBase& bank = *project.experiments[0];
        edi::SampleBroadening& ferrite = *bank.sample_broadening[0];
        edi::SampleBroadening& austenite = *bank.sample_broadening[1];
        edi::ParametricSharedParameter shared;
        shared.parameter_unique_name = kFirst + ".microstructure.ferrite.size_gauss";
        project.sequential_fit.shared.push_back(shared);
        ferrite.broad_gauss_size.start_value = 7.5;
        // The size's fraction is no shared term: an alias of it refuses the removal of the phase
        // and goes with the whole structure.
        alias(project, "mix", kFirst + ".microstructure.ferrite.size_mixing");
        ferrite.size_model = std::string("ellipsoid");

        const edi::Edit removal =
            whole_structure
                ? edi::Edit::remove_structure(project, structure_index(project, "ferrite"))
                : edi::Edit::remove_phase(project, bank, 0);
        if (!whole_structure) {
            check_refused(project, removal, "'mix'");
            CHECK_FALSE_MESSAGE(austenite.broad_gauss_size.start_value.get().has_value(),
                                "a refused removal moves no start value");
            project.aliases.clear();  // once the alias is gone the removal passes
        }
        removal();
        CHECK_MESSAGE(project.aliases.empty(), "no alias of the removed phase is left");
        CHECK_MESSAGE(austenite.broad_gauss_size.start_value.get() == 7.5,
                      "the start goes to the phase that stays");
        CHECK_MESSAGE(project.sequential_fit.shared.empty(),
                      "one phase is left, so nothing is shared");
    }
}

TEST_CASE("a link refused its new structure for a texture row already there stays as it was") {
    edi::Project project = two_banks_two_phases();
    edi::ExperimentBase& bank = *project.experiments[0];
    // While both are linked, the refusal is about the link.
    check_refused(
        project, edi::Edit::retarget_phase(project, bank, *bank.linked_structures[0], "austenite"),
        "linked structure");
    // Only ferrite is linked, but a texture row of austenite was left behind.
    bank.linked_structures.erase_at(1);
    bank.sample_broadening.erase_at(1);
    for (const char* phase : {"ferrite", "austenite"}) {
        edi::PrefOrient texture;
        texture.structure_id = phase;
        bank.preferred_orientation.push_back(texture);
    }
    bank.sample_broadening[0]->size_model = std::string("isotropic");

    check_refused(
        project, edi::Edit::retarget_phase(project, bank, *bank.linked_structures[0], "austenite"),
        "preferred orientation");

    CHECK_MESSAGE(bank.linked_structures[0]->structure_id.value() == "ferrite",
                  "the link keeps its structure");
    CHECK_MESSAGE(bank.sample_broadening[0]->structure_id.value() == "ferrite",
                  "the size row keeps its structure");
    CHECK_MESSAGE(bank.sample_broadening[0]->size_model.value() == "isotropic",
                  "the size row keeps its model");
}

TEST_CASE("a switch refused for another relation keeps the rows it was to remove") {
    edi::Project project = two_banks_two_phases();
    edi::share_across_experiments(project, kFirst, "linked_structure.ferrite.scale");
    edi::share_phase_ratios(project, kFirst, true);
    constraint(project, "bad", "nothing = 2*missing");
    const Strings aliases = alias_rows(project);
    const Strings constraints = constraint_ids(project);

    check_refused(project,
                  edi::Edit::same_for_all_experiments(project, kFirst,
                                                      "linked_structure.ferrite.scale", false),
                  "'bad'");
    CHECK_MESSAGE(constraint_ids(project) == constraints,
                  "the relations stay after the refused scale switch");
    CHECK_MESSAGE(alias_rows(project) == aliases,
                  "the aliases stay after the refused scale switch");
    check_refused(project, edi::Edit::phase_ratios_shared(project, kFirst, false), "'bad'");
    CHECK_MESSAGE(constraint_ids(project) == constraints,
                  "the relations stay after the refused ratio switch");
    CHECK_MESSAGE(alias_rows(project) == aliases,
                  "the aliases stay after the refused ratio switch");
}
