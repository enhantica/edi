// SPDX-License-Identifier: BSD-3-Clause
//
// An atom typed near a special position goes onto it when the position prints as typed and is
// within 0.05 A; the reader reports the atom, what was typed and where it went (ADR-0078).
//
// By hand, group 194 (P 63/m m c), a 4.148: 0.33 0.67 is 0.005774 a = 0.024 A from 1/3 2/3 1/4,
// the position 2c; 0.3 0.7 is 0.24 A away and stays on 6h (x,-x,1/4). 0.12 0.25 stands for a point
// x, 2x of 6h, x between 0.1225 and 0.125.
#include <doctest/doctest.h>

#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "../../project_copy.hpp"
#include "edi/io.hpp"

namespace {
namespace fs = std::filesystem;

const fs::path fixtures =
    fs::path(__FILE__).parent_path().parent_path().parent_path() / "fixtures";
constexpr const char* structure_file = "structures/lbco.edi";
constexpr const char* start = "0.1 0.2 0.25 h";

// MnTe with a third atom X1: its coordinates and Wyckoff letter are `site`.
std::string hexagonal(const std::string& site) {
    return "data_lbco\n\n_edi.schema_version 3\n\n"
           "_cell.length_a 4.148\n_cell.length_b 4.148\n_cell.length_c 6.711\n"
           "_cell.angle_alpha 90\n_cell.angle_beta 90\n_cell.angle_gamma 120\n\n"
           "_space_group.name_h_m \"P 63/m m c\"\n_space_group.coord_system_code h\n\n"
           "loop_\n_atom_site.id\n_atom_site.type_symbol\n_atom_site.fract_x\n_atom_site.fract_y\n"
           "_atom_site.fract_z\n_atom_site.wyckoff_letter\n_atom_site.occupancy\n_atom_site.adp_"
           "iso\n"
           "_atom_site.adp_type\n"
           "Mn Mn 0 0 0 a 1 0.5 Biso\n"
           "X1 Te " +
           site + " 1 0.5 Biso\n";
}

const edi::AtomSite& atom(const edi::Structure& structure, const char* id) {
    for (const auto& site : structure.atom_sites)
        if (site->id.value() == id) return *site;
    REQUIRE_MESSAGE(false, "The structure holds the atom that was typed");
    return *structure.atom_sites.front();
}

double off(double value, double expected) { return std::abs(value - expected); }

void check_at(const edi::Structure& structure, const std::string& letter,
              const std::array<double, 3>& point) {
    const auto& site = atom(structure, "X1");
    CHECK_MESSAGE(site.wyckoff_letter.value() == letter,
                  "The atom has the letter of its position");
    CHECK_MESSAGE(off(site.fract_x.value.get(), point[0]) < 1e-12, "x is that of the position");
    CHECK_MESSAGE(off(site.fract_y.value.get(), point[1]) < 1e-12, "y is that of the position");
    CHECK_MESSAGE(off(site.fract_z.value.get(), point[2]) < 1e-12, "z is that of the position");
}

// Messages that name the atom, the values as typed and the position. The wording stays free.
int naming(const std::vector<std::string>& messages, const std::string& x, const std::string& y,
           const std::string& position) {
    int count = 0;
    for (const auto& message : messages) {
        bool names = true;
        for (const auto& part : {std::string("X1"), x, y, position})
            names = names && message.find(part) != std::string::npos;
        count += names ? 1 : 0;
    }
    return count;
}

int about_the_atom(const std::vector<std::string>& messages) {
    int count = 0;
    for (const auto& message : messages) count += message.find("X1") != std::string::npos ? 1 : 0;
    return count;
}

// A project of the open app: one structure of group 194 linked to a powder experiment.
edi::Project open_hexagonal(const test_support::ProjectCopy& copy) {
    std::ofstream(copy.path() / structure_file) << hexagonal(start);
    return edi::load_project(copy.path().string());
}

// The Text tab: the text it shows with the coordinates and letter of X1 replaced.
edi::Project apply_text(const edi::Project& project, const std::string& site,
                        std::vector<std::string>& messages) {
    return edi::project_with_file_text(
        project, structure_file, hexagonal(site),
        edi::WarningSink([&](const std::string& message) { messages.push_back(message); }));
}
}  // namespace

TEST_CASE("Typed atom read from a text goes onto its special position and is reported") {
    std::vector<std::string> messages;
    const auto structure = edi::structure_from_edi_text(
        hexagonal("0.33 0.67 0.25 ?"), "typed",
        [&](const std::string& message) { messages.push_back(message); });
    check_at(structure, "c", {1.0 / 3.0, 2.0 / 3.0, 0.25});
    CHECK_MESSAGE(naming(messages, "0.33", "0.67", "2c") == 1,
                  "One message names the atom, its typed values and the position");
}

TEST_CASE("Typed atom 0.12 0.25 goes onto x, 2x and is reported") {
    std::vector<std::string> messages;
    const auto structure = edi::structure_from_edi_text(
        hexagonal("0.12 0.25 0.25 ?"), "typed",
        [&](const std::string& message) { messages.push_back(message); });
    const auto& site = atom(structure, "X1");
    const double x = site.fract_x.value.get();
    const double y = site.fract_y.value.get();
    CHECK_MESSAGE(site.wyckoff_letter.value() == "h", "The atom has the letter of its position");
    CHECK_MESSAGE(off(y, 2.0 * x) < 1e-12, "The atom is on x, 2x");
    CHECK_MESSAGE((off(x, 0.12) < 0.005 && off(y, 0.25) < 0.005),
                  "Its coordinates print as typed");
    CHECK_MESSAGE(naming(messages, "0.12", "0.25", "6h") == 1,
                  "One message names the atom, its typed values and the position");
}

TEST_CASE("Typed atom that names its letter keeps it") {
    std::vector<std::string> messages;
    const auto structure = edi::structure_from_edi_text(
        hexagonal("0.33 0.67 0.25 h"), "typed",
        [&](const std::string& message) { messages.push_back(message); });
    check_at(structure, "h", {0.33, 0.67, 0.25});
    CHECK_MESSAGE(about_the_atom(messages) == 0, "Nothing is reported for an atom that stays");
}

TEST_CASE("Typed atom with a free or fitted coordinate stays") {
    // An empty bracket marks a free coordinate, a filled one gives its s.u.
    for (const char* typed : {"0.33() 0.67() 0.25 ?", "0.33() 0.67 0.25 ?", "0.33 0.67() 0.25 ?",
                              "0.33(2) 0.67(2) 0.25 ?", "0.33(2) 0.67 0.25 ?"}) {
        CAPTURE(std::string(typed));
        std::vector<std::string> messages;
        const auto structure = edi::structure_from_edi_text(
            hexagonal(typed), "typed",
            [&](const std::string& message) { messages.push_back(message); });
        check_at(structure, "h", {0.33, 0.67, 0.25});
        CHECK_MESSAGE(naming(messages, "0.33", "0.67", "2c") == 0,
                      "No message says that the atom goes onto the position");
    }
}

TEST_CASE("Typed atom far from the special position stays") {
    std::vector<std::string> messages;
    const auto structure = edi::structure_from_edi_text(
        hexagonal("0.3 0.7 0.25 ?"), "typed",
        [&](const std::string& message) { messages.push_back(message); });
    check_at(structure, "h", {0.3, 0.7, 0.25});
    CHECK_MESSAGE(about_the_atom(messages) == 0, "Nothing is reported for an atom that stays");
}

TEST_CASE("Typed atom in a chosen file goes onto its special position and is reported") {
    const test_support::ProjectCopy folder(fixtures / "e04_t1/editable-project");
    const auto path = folder.path() / "typed.edi";
    std::ofstream(path) << hexagonal("0.33 0.67 0.25 ?");
    std::vector<std::string> messages;
    const auto structure = edi::load_structure_file(
        path.string(), [&](const std::string& message) { messages.push_back(message); });
    check_at(structure, "c", {1.0 / 3.0, 2.0 / 3.0, 0.25});
    CHECK_MESSAGE(naming(messages, "0.33", "0.67", "2c") == 1,
                  "One message names the atom, its typed values and the position");
}

TEST_CASE("Typed atom in the Text tab goes onto its special position and is reported") {
    const test_support::ProjectCopy copy(fixtures / "e04_t1/editable-project");
    const auto project = open_hexagonal(copy);
    std::vector<std::string> messages;
    const auto edited = apply_text(project, "0.33 0.67 0.25 ?", messages);
    check_at(*edited.structures.front(), "c", {1.0 / 3.0, 2.0 / 3.0, 0.25});
    CHECK_MESSAGE(naming(messages, "0.33", "0.67", "2c") == 1,
                  "One message names the atom, its typed values and the position");
    check_at(*project.structures.front(), "h", {0.1, 0.2, 0.25});
}

TEST_CASE("Typed atom in the Text tab keeps the letter it names") {
    const test_support::ProjectCopy copy(fixtures / "e04_t1/editable-project");
    const auto project = open_hexagonal(copy);
    std::vector<std::string> messages;
    const auto edited = apply_text(project, "0.33 0.67 0.25 h", messages);
    check_at(*edited.structures.front(), "h", {0.33, 0.67, 0.25});
    CHECK_MESSAGE(about_the_atom(messages) == 0, "Nothing is reported for an atom that stays");
}

TEST_CASE("Typed atom rule leaves a project opened again as saved") {
    const test_support::ProjectCopy copy(fixtures / "e04_t1/editable-project");
    std::ofstream(copy.path() / structure_file) << hexagonal("0.33 0.67 0.25 ?");
    std::vector<std::string> messages;
    const auto project = edi::load_project(
        copy.path().string(),
        edi::WarningSink([&](const std::string& message) { messages.push_back(message); }));
    check_at(*project.structures.front(), "h", {0.33, 0.67, 0.25});
    CHECK_MESSAGE(about_the_atom(messages) == 0, "Nothing is reported for an atom that stays");
}

TEST_CASE("Typed atom rule leaves the parent-record structure as written") {
    std::vector<std::string> messages;
    const auto structure =
        edi::load_structure_file((fixtures / "symmetry_mode_fitting/parent-record.cif").string(),
                                 [&](const std::string& message) { messages.push_back(message); });
    using Written = std::pair<std::string, std::array<double, 3>>;
    for (const auto& [id, point] :
         {Written{"C1", {0.02, 0.01, 0.0}}, Written{"O1", {0.5, 0.5, 0.51}}}) {
        const auto& site = atom(structure, id.c_str());
        const std::string typed_z = id == "O1" ? "0.51" : "0.00";
        CHECK_MESSAGE(
            (site.fract_x.value.get() == point[0] && site.fract_y.value.get() == point[1] &&
             site.fract_z.value.get() == point[2]),
            "The atom keeps the coordinates of the file");
        for (const auto& message : messages)
            CHECK_MESSAGE((message.find(id) == std::string::npos ||
                           message.find(typed_z) == std::string::npos),
                          "No message names the atom and its typed coordinate");
    }
}
