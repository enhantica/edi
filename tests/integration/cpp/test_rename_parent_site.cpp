// SPDX-License-Identifier: BSD-3-Clause
// A magnetic structure keeps a record of the crystal structure it was made from, site names
// included. A site renamed in that crystal structure is renamed in the record, so the two still
// belong together, after a save and reopening too.
#include "../../fixtures/projects/example_roots.hpp"

#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>

#include "edi/io.hpp"
#include "edi/magnetic_cell.hpp"
#include "edi/model.hpp"
#include "edi/presentation.hpp"

namespace {
const std::filesystem::path kStructure =
    std::filesystem::path(__FILE__).parent_path() /
    "../../../" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-tof_y2cugamn4o12-wish_scan-32p/project/structures/"
    "y2cugamn4o12_137_513.edi";

// The example's magnetic structure (first) with its crystal parent, rebuilt from the record the
// file holds.
struct Pair {
    edi::Project project = edi::empty_project("pair", "");
    edi::Structure& child() { return *project.structures[0]; }
    edi::Structure& parent() { return *project.structures[1]; }
    const std::string& record() { return child().magnetic->parent.reference_structure; }
    std::optional<std::size_t> marked() { return edi::structure_marks(project)[0].parent; }
    bool exact() {
        return edi::magnetic_parent_match(child(), parent()) == edi::MagneticParentMatch::Exact;
    }
};

edi::Structure crystal_of(const std::string& record, const std::string& name) {
    edi::Structure out = edi::structure_from_edi_text(record.substr(record.find('\n') + 1));
    out.name = name;
    return out;
}

Pair example() {
    std::ifstream in(kStructure);
    REQUIRE_MESSAGE(in.good(), "The example structure file can be opened");
    std::ostringstream text;
    text << in.rdbuf();
    Pair out;
    out.project.structures.push_back(
        std::make_shared<edi::Structure>(edi::structure_from_edi_text(text.str())));
    out.project.structures.push_back(
        std::make_shared<edi::Structure>(crystal_of(out.record(), "crystal")));
    REQUIRE_MESSAGE(out.exact(), "The example starts with a parent that matches exactly");
    REQUIRE_MESSAGE(out.marked() == 1,
                    "The example starts with one structure marked as the parent");
    return out;
}

void rename(edi::Structure& structure, const std::string& from, const std::string& to) {
    for (const auto& site : structure.atom_sites) {
        if (site->id.value() == from) {
            site->id = to;
            return;
        }
    }
    FAIL("no site " << from);
}

std::string with(std::string text, const std::string& from, const std::string& to) {
    const auto at = text.find(from);
    REQUIRE_MESSAGE(at != std::string::npos, "The text to replace by hand stands in the record");
    return text.replace(at, from.size(), to);
}
}  // namespace

TEST_CASE("a site renamed in the crystal parent keeps the magnetic structure's parent") {
    Pair pair = example();
    const std::string before = pair.record();
    rename(pair.parent(), "O1", "Oa");
    CHECK_MESSAGE(pair.marked() == 1, "The renamed structure is still marked as the parent");
    CHECK_MESSAGE(pair.exact(), "The renamed structure still matches the record exactly");
    CHECK_MESSAGE(pair.record() == with(before, "\nO1 O g", "\nOa O g"),
                  "The record changes in the name of that site alone");
    // Back again, as the first name.
    rename(pair.parent(), "Oa", "O1");
    CHECK_MESSAGE(pair.record() == before, "Renaming the site back gives the first record again");
}

TEST_CASE("a magnetic structure saved after the rename opens with its parent") {
    Pair pair = example();
    rename(pair.parent(), "O1", "Oa");
    const edi::Structure reopened = edi::structure_from_edi_text(
        edi::block_edi_text(pair.project, edi::BlockKind::STRUCTURE, "y2cugamn4o12_137_513"));
    CHECK_MESSAGE(
        edi::magnetic_parent_match(reopened, pair.parent()) == edi::MagneticParentMatch::Exact,
        "The saved record matches the crystal structure after the rename");
}

TEST_CASE("a parent fitted before the rename keeps its mark") {
    Pair pair = example();
    pair.parent().cell.length_a.value = 7.34;
    REQUIRE_MESSAGE(!pair.exact(), "The changed cell length no longer matches the record exactly");
    REQUIRE_MESSAGE(pair.marked() == 1,
                    "A changed cell length does not take the parent's mark away");
    rename(pair.parent(), "Y", "Y1");
    CHECK_MESSAGE(pair.marked() == 1,
                  "The rename after the fit does not take the parent's mark away");
}

TEST_CASE("renaming a site of another structure leaves the record alone") {
    Pair pair = example();
    pair.project.structures.push_back(
        std::make_shared<edi::Structure>(crystal_of(pair.record(), "copy")));
    const std::string before = pair.record();
    rename(*pair.project.structures[2], "O1", "Oa");
    rename(pair.child(), "O1", "Ob");
    CHECK_MESSAGE(pair.record() == before,
                  "A rename in a copy or in the magnetic structure leaves the record as it was");
    CHECK_MESSAGE(pair.marked() == 1,
                  "The crystal structure is still the one marked as the parent");
}

TEST_CASE("a refused rename leaves the record alone") {
    Pair pair = example();
    const std::string before = pair.record();
    CHECK_THROWS_MESSAGE(rename(pair.parent(), "O1", "O2"),
                         "A name that another site has is refused");
    CHECK_MESSAGE(pair.record() == before, "The refused rename leaves the record as it was");
    CHECK_MESSAGE(pair.marked() == 1, "The refused rename leaves the parent's mark in place");
}
