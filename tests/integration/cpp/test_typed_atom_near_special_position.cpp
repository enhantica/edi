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

// The same cell with X1 alone, each of its values as an item of its own, no loop.
std::string single(const std::string& x, const std::string& y, const std::string& letter) {
    const std::string whole = hexagonal(start);
    return whole.substr(0, whole.find("loop_")) +
           "_atom_site.id X1\n_atom_site.type_symbol Te\n_atom_site.fract_x " + x +
           "\n_atom_site.fract_y " + y + "\n_atom_site.fract_z 0.25\n" +
           (letter.empty() ? "" : "_atom_site.wyckoff_letter " + letter + "\n") +
           "_atom_site.occupancy 1\n_atom_site.adp_iso 0.5\n_atom_site.adp_type Biso\n";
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

// The atom stays on 6h, x as typed. The reader writes every site of a letter at the letter's first
// image (ADR-0078), here x,2x,1/4, so the typed x,-x,1/4 reads x,2x,1/4 in some cell.
void check_stays_on_h(const edi::Structure& structure, double x) {
    const auto& site = atom(structure, "X1");
    const auto in_cell = [](double value, double expected) {
        return off(value - expected, std::round(value - expected)) < 1e-12;
    };
    CHECK_MESSAGE(site.wyckoff_letter.value() == "h", "The atom has the letter of its position");
    CHECK_MESSAGE(in_cell(site.fract_x.value.get(), x), "x is the typed one");
    CHECK_MESSAGE(in_cell(site.fract_y.value.get(), 2.0 * x), "y is 2x");
    CHECK_MESSAGE(in_cell(site.fract_z.value.get(), 0.25), "z is the typed one");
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

// The Text tab: `text` in place of the one it shows.
edi::Project apply_whole(const edi::Project& project, const std::string& text,
                         std::vector<std::string>& messages) {
    return edi::project_with_file_text(
        project, structure_file, text,
        edi::WarningSink([&](const std::string& message) { messages.push_back(message); }));
}

// The same with only the coordinates and letter of X1 replaced.
edi::Project apply_text(const edi::Project& project, const std::string& site,
                        std::vector<std::string>& messages) {
    return apply_whole(project, hexagonal(site), messages);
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
    check_stays_on_h(structure, 0.33);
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
        check_stays_on_h(structure, 0.33);
        CHECK_MESSAGE(naming(messages, "0.33", "0.67", "2c") == 0,
                      "No message says that the atom goes onto the position");
    }
}

TEST_CASE("Typed atom far from the special position stays") {
    std::vector<std::string> messages;
    const auto structure = edi::structure_from_edi_text(
        hexagonal("0.3 0.7 0.25 ?"), "typed",
        [&](const std::string& message) { messages.push_back(message); });
    check_stays_on_h(structure, 0.3);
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
    check_stays_on_h(*edited.structures.front(), 0.33);
    CHECK_MESSAGE(about_the_atom(messages) == 0, "Nothing is reported for an atom that stays");
}

TEST_CASE("Typed atom given without a loop goes onto its special position and is reported") {
    // The letter is left out, or marked as not given.
    for (const char* letter : {"", "?", "."}) {
        CAPTURE(std::string(letter));
        std::vector<std::string> messages;
        const auto structure = edi::structure_from_edi_text(
            single("0.33", "0.67", letter), "typed",
            [&](const std::string& message) { messages.push_back(message); });
        CHECK_MESSAGE(structure.atom_sites.size() == 1, "The single atom is read once");
        check_at(structure, "c", {1.0 / 3.0, 2.0 / 3.0, 0.25});
        CHECK_MESSAGE(naming(messages, "0.33", "0.67", "2c") == 1,
                      "One message names the atom, its typed values and the position");
    }
}

TEST_CASE("Typed atom given without a loop keeps the letter it names") {
    std::vector<std::string> messages;
    const auto structure = edi::structure_from_edi_text(
        single("0.33", "0.67", "h"), "typed",
        [&](const std::string& message) { messages.push_back(message); });
    check_stays_on_h(structure, 0.33);
    CHECK_MESSAGE(about_the_atom(messages) == 0, "Nothing is reported for an atom that stays");
}

TEST_CASE("Typed atom given without a loop exactly on the position is not reported") {
    std::vector<std::string> messages;
    const auto structure = edi::structure_from_edi_text(
        single("0.3333333333333333", "0.6666666666666666", ""), "typed",
        [&](const std::string& message) { messages.push_back(message); });
    check_at(structure, "c", {1.0 / 3.0, 2.0 / 3.0, 0.25});
    CHECK_MESSAGE(about_the_atom(messages) == 0,
                  "Nothing is reported for an atom that is on its position");
}

TEST_CASE("Typed atom given without a loop with a free or fitted coordinate stays") {
    for (const auto& [x, y] : {std::pair{"0.33()", "0.67()"}, std::pair{"0.33(2)", "0.67(2)"}}) {
        CAPTURE(std::string(x));
        std::vector<std::string> messages;
        const auto structure = edi::structure_from_edi_text(
            single(x, y, ""), "typed",
            [&](const std::string& message) { messages.push_back(message); });
        check_stays_on_h(structure, 0.33);
        CHECK_MESSAGE(naming(messages, "0.33", "0.67", "2c") == 0,
                      "No message says that the atom goes onto the position");
    }
}

TEST_CASE("Typed atom given without a loop in a chosen file goes onto its special position") {
    const test_support::ProjectCopy folder(fixtures / "e04_t1/editable-project");
    const auto path = folder.path() / "typed.edi";
    std::ofstream(path) << single("0.33", "0.67", "");
    std::vector<std::string> messages;
    const auto structure = edi::load_structure_file(
        path.string(), [&](const std::string& message) { messages.push_back(message); });
    check_at(structure, "c", {1.0 / 3.0, 2.0 / 3.0, 0.25});
    CHECK_MESSAGE(naming(messages, "0.33", "0.67", "2c") == 1,
                  "One message names the atom, its typed values and the position");
}

TEST_CASE("Typed atom given without a loop is saved on its position and opens the same") {
    const test_support::ProjectCopy copy(fixtures / "e04_t1/editable-project");
    const auto project = open_hexagonal(copy);
    std::vector<std::string> messages;
    const auto edited = apply_whole(project, single("0.33", "0.67", ""), messages);
    check_at(*edited.structures.front(), "c", {1.0 / 3.0, 2.0 / 3.0, 0.25});
    CHECK_MESSAGE(naming(messages, "0.33", "0.67", "2c") == 1,
                  "One message names the atom, its typed values and the position");

    const auto written = [&] {
        std::ifstream in(copy.path() / structure_file);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    edi::save_project(edited, copy.path().string());
    const std::string saved = written();
    messages.clear();
    const auto opened = edi::load_project(
        copy.path().string(),
        edi::WarningSink([&](const std::string& message) { messages.push_back(message); }));
    CHECK_MESSAGE(opened.structures.front()->atom_sites.size() == 1, "One atom is saved");
    const auto& before = atom(*edited.structures.front(), "X1");
    const auto& after = atom(*opened.structures.front(), "X1");
    CHECK_MESSAGE(after.wyckoff_letter.value() == "c", "The saved atom has its letter");
    // The file holds a rounded third; the position gives the rest back.
    CHECK_MESSAGE(off(after.fract_x.value.get(), before.fract_x.value.get()) < 1e-8,
                  "x opens as it was saved");
    CHECK_MESSAGE(off(after.fract_y.value.get(), before.fract_y.value.get()) < 1e-8,
                  "y opens as it was saved");
    CHECK_MESSAGE(about_the_atom(messages) == 0, "Opening the saved project reports nothing");
    edi::save_project(opened, copy.path().string());
    CHECK_MESSAGE(written() == saved, "Saving the opened project writes the same file");
}

TEST_CASE("Typed atom rule leaves a project opened again as saved") {
    const test_support::ProjectCopy copy(fixtures / "e04_t1/editable-project");
    std::ofstream(copy.path() / structure_file) << hexagonal("0.33 0.67 0.25 ?");
    std::vector<std::string> messages;
    const auto project = edi::load_project(
        copy.path().string(),
        edi::WarningSink([&](const std::string& message) { messages.push_back(message); }));
    check_stays_on_h(*project.structures.front(), 0.33);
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
