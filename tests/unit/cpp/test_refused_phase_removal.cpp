// A refused change of the structures or of their links leaves the project as it was: its
// relations, its recorded fit starts, what a save writes and what Undo would record.
#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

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
        edi::Project read =
            edi::load_project("docs/user/cli/pd-neut-tof_ferrite-austenite-beer_joint/project",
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
    REQUIRE(project.experiments.size() == 2);
    REQUIRE(project.experiments[0]->name.value() == kFirst);
    REQUIRE(project.experiments[1]->name.value() == kSecond);
    REQUIRE(project.structures.size() == 2);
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
    CHECK_MESSAGE(message.find(named) != std::string::npos, "refusal: '", message, "'");
    CHECK(edi::changed_slots(before, edi::capture(project, edit.footprint())).empty());
}

}  // namespace

TEST_CASE("a structure a later experiment holds back keeps the relations of an earlier one") {
    edi::Project project = two_banks_two_phases();
    copied_relation(project);
    alias(project, "z", kSecond + ".microstructure.austenite.size_lorentz");
    const Strings aliases = alias_rows(project);

    check_refused(project,
                  edi::Edit::remove_structure(project, structure_index(project, "austenite")),
                  "'z'");

    CHECK(project.structures.size() == 2);
    CHECK(constraint_ids(project) == Strings{"r", "r_austenite"});
    CHECK(alias_rows(project) == aliases);

    // The next edit, a new scale, is all that Undo records, and a save after it still holds the
    // relation.
    const edi::Capture before = edi::capture(project, edi::Footprint::document());
    edi::Edit::value(project.experiments[0]->linked_structures[0]->scale, 300.0)();
    const std::vector<edi::Slot> step =
        edi::changed_slots(before, edi::capture(project, edi::Footprint::document()));
    CHECK_FALSE(step.empty());
    CHECK(std::none_of(step.begin(), step.end(), [](const edi::Slot& slot) {
        return slot.section == edi::Section::Relations;
    }));
    const std::string saved = edi::block_edi_text(project, edi::BlockKind::ANALYSIS);
    for (const char* row : {"sg_austenite expt_n2.microstructure.austenite.size_gauss",
                            "sl_austenite expt_n2.microstructure.austenite.size_lorentz",
                            "r_austenite \"sl_austenite = 2*sg_austenite\""})
        CHECK_MESSAGE(saved.find(row) != std::string::npos, row);
}

TEST_CASE(
    "without the alias that holds it back the structure goes with its copies of the relation") {
    edi::Project project = two_banks_two_phases();
    copied_relation(project);

    edi::Edit::remove_structure(project, structure_index(project, "austenite"))();

    CHECK(project.structures.size() == 1);
    CHECK(constraint_ids(project) == Strings{"r"});
    CHECK(alias_rows(project) == Strings{"sg " + kFirst + ".microstructure.ferrite.size_gauss",
                                         "sl " + kFirst + ".microstructure.ferrite.size_lorentz"});
}

TEST_CASE("a refused removal keeps the recorded fit start of the phase that stays") {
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
        // The size's fraction is no shared term, so an alias of it refuses the removal.
        alias(project, "mix", kFirst + ".microstructure.ferrite.size_mixing");
        ferrite.size_model = std::string("ellipsoid");

        const edi::Edit removal =
            whole_structure
                ? edi::Edit::remove_structure(project, structure_index(project, "ferrite"))
                : edi::Edit::remove_phase(project, bank, 0);
        check_refused(project, removal, "'mix'");
        CHECK_FALSE(austenite.broad_gauss_size.start_value.get().has_value());

        // Once the alias is gone the removal passes, and the start goes to the phase that stays.
        project.aliases.clear();
        removal();
        CHECK(austenite.broad_gauss_size.start_value.get() == 7.5);
        CHECK(project.sequential_fit.shared.empty());  // one phase is left, so nothing is shared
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

    CHECK(bank.linked_structures[0]->structure_id.value() == "ferrite");
    CHECK(bank.sample_broadening[0]->structure_id.value() == "ferrite");
    CHECK(bank.sample_broadening[0]->size_model.value() == "isotropic");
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
    CHECK(constraint_ids(project) == constraints);
    CHECK(alias_rows(project) == aliases);
    check_refused(project, edi::Edit::phase_ratios_shared(project, kFirst, false), "'bad'");
    CHECK(constraint_ids(project) == constraints);
    CHECK(alias_rows(project) == aliases);
}
