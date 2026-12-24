// SPDX-License-Identifier: BSD-3-Clause
// A loop is found however a file may write its first lines, and an edit never changes another
// cell. Each file here is one the loader reads as the same two atoms; each expected text is the
// file with the value replaced by hand.
#include <doctest/doctest.h>

#include <cstddef>
#include <exception>
#include <string>
#include <vector>

#include "edi/display.hpp"
#include "edi/io.hpp"
#include "edi/model.hpp"

namespace {

const std::string kItems =
    "data_s\n\n_edi.schema_version 3\n\n_space_group.name_h_m \"P 1\"\n\n_cell.length_a "
    "5.\n_cell.length_b 5.\n"
    "_cell.length_c 5.\n_cell.angle_alpha 90.\n_cell.angle_beta 90.\n_cell.angle_gamma 90.\n\n";
const std::string kNames =
    "_atom_site.id\n_atom_site.type_symbol\n_atom_site.fract_x\n_atom_site.fract_y\n_atom_site."
    "fract_z\n"
    "_atom_site.wyckoff_letter\n_atom_site.occupancy\n_atom_site.adp_type\n_atom_site.adp_iso";
const std::string kRows = "A O 0. 0. 0. a 1. Biso 0.\nB O 0.125 0. 0.5 a 1. Biso 0.\n";

std::string all_replaced(std::string text, const std::string& from, const std::string& to) {
    for (std::size_t at = text.find(from); at != std::string::npos;
         at = text.find(from, at + to.size()))
        text.replace(at, from.size(), to);
    return text;
}
std::string replaced(std::string text, const std::string& from, const std::string& to) {
    REQUIRE(text.find(from) != std::string::npos);
    return text.replace(text.find(from), from.size(), to);
}

struct File {
    const char* name;
    std::string text;
};
std::vector<File> files() {
    const std::string plain = kItems + "loop_\n" + kNames + "\n" + kRows;
    return {
        {"plain", plain},
        {"line ends of Windows", all_replaced(plain, "\n", "\r\n")},
        {"line ends of old Macs", all_replaced(plain, "\n", "\r")},
        {"a comment after loop_", kItems + "loop_ # the atoms\n" + kNames + "\n" + kRows},
        {"a blank after loop_", kItems + "loop_ \n" + kNames + "\n" + kRows},
        {"a tab before loop_", kItems + "\tloop_\n" + kNames + "\n" + kRows},
        {"LOOP_", kItems + "LOOP_\n" + kNames + "\n" + kRows},
        {"DATA_", "DATA_" + (kItems + "loop_\n" + kNames + "\n" + kRows).substr(5)},
        {"the names after loop_ on its line",
         kItems + "loop_ " + all_replaced(kNames, "\n", " ") + "\n" + kRows},
        {"indented names",
         kItems + "loop_\n  " + all_replaced(kNames, "\n", "\n  ") + "\n" + kRows},
        {"a comment after each name",
         kItems + "loop_\n" + all_replaced(kNames, "\n", " # one\n") + "\n" + kRows},
        {"a blank line after loop_ and in the names",
         kItems + "loop_\n\n" + replaced(kNames, "type_symbol\n", "type_symbol\n\n") + "\n\n" +
             kRows},
        {"the first row after the names", kItems + "loop_\n" + kNames + " " + kRows},
        {"an item after the last row",
         replaced(plain, "_cell.length_b 5.\n", "").substr(0, plain.size() - 19) +
             " _cell.length_b 5.\n"},
        {"indented items", all_replaced(plain, "\n_cell.", "\n  _cell.")},
        {"items on one line", all_replaced(plain, ".\n_cell.", ". _cell.")},
    };
}

// The two atoms as the loader reads them, or its refusal.
std::string loaded(const std::string& text) {
    std::string out;
    try {
        const edi::Structure structure = edi::structure_from_edi_text(text);
        for (const auto& site : structure.atom_sites) {
            const auto x = site->fract_x.value;
            out += site->id.value() +
                   (x == 0.0     ? " 0"
                    : x == 0.125 ? " 0.125"
                    : x == 0.25  ? " 0.25"
                                 : " another") +
                   (site->occupancy.value == 1.0 ? ", " : " part, ");
        }
        out += structure.cell.length_a.value == 5.0   ? "a 5"
               : structure.cell.length_a.value == 6.0 ? "a 6"
                                                      : "a another";
        out += structure.cell.length_b.value == 5.0 ? ", b 5" : ", b another";
    } catch (const std::exception& error) {
        out = error.what();
    }
    return out;
}

}  // namespace

TEST_CASE("a loop is shown and edited however its first lines are written") {
    for (const File& file : files()) {
        CAPTURE(std::string(file.name));
        INFO("the editor finds the loop the loader finds, and an edit replaces the value alone");
        REQUIRE(loaded(file.text) == "A 0, B 0.125, a 5, b 5");
        const edi::TextCategory atoms = edi::text_category(file.text, "atom_site");
        CHECK(atoms.loop);
        CHECK(atoms.names.size() == 9);
        CHECK(atoms.rows == std::vector<std::vector<std::string>>{
                                {"A", "O", "0.", "0.", "0.", "a", "1.", "Biso", "0."},
                                {"B", "O", "0.125", "0.", "0.5", "a", "1.", "Biso", "0."}});
        const std::string edited =
            edi::with_text_value(file.text, "atom_site", 1, "fract_x", "0.25");
        CHECK(edited == replaced(file.text, "0.125", "0.25"));
        CHECK(loaded(edited) == "A 0, B 0.25, a 5, b 5");
        const std::string cell = edi::with_text_value(file.text, "cell", 0, "length_a", "6.");
        CHECK(cell == replaced(file.text, "length_a 5.", "length_a 6."));
    }
}

TEST_CASE("no edit changes another cell") {
    // Each item of each category, set to a value no cell holds: the text as it was, or that one
    // value changed.
    for (const File& file : files()) {
        CAPTURE(std::string(file.name));
        for (const char* id : {"cell", "atom_site", "space_group"}) {
            const edi::TextCategory category = edi::text_category(file.text, id);
            for (std::size_t row = 0; row < category.rows.size(); ++row) {
                for (std::size_t k = 0; k < category.names.size(); ++k) {
                    std::vector<std::vector<std::string>> rows = category.rows;
                    rows[row][k] = "9";
                    INFO("one cell set to a new value leaves every other cell as it was");
                    CHECK(edi::text_category(
                              edi::with_text_value(file.text, id, row, category.names[k], "9"), id)
                              .rows == rows);
                }
            }
        }
    }
}

TEST_CASE("a loop whose values do not fill its rows is not edited") {
    const std::string text = kItems + "loop_\n" + kNames + "\n" + replaced(kRows, "A O 0.", "A O");
    INFO("a value is missing, so no value has a sure column: nothing is shown or changed");
    CHECK(loaded(text).find("A 0") == std::string::npos);
    CHECK(edi::text_category(text, "atom_site").rows.empty());
    CHECK(edi::with_text_value(text, "atom_site", 1, "fract_x", "0.25") == text);
}

TEST_CASE("another data_ line ends the first block") {
    const std::string first = kItems + "loop_\n" + kNames + "\n" + kRows;
    // The second block holds other atoms and another cell. The loader takes one block and says so.
    const std::string second =
        replaced(replaced(first, "0.125", "0.375"), "length_a 5.", "length_a 7.").substr(5) +
        "C O 0.5 0. 0. a 1. Biso 0.\n";
    const edi::TextCategory atoms = edi::text_category(first, "atom_site");
    const edi::TextCategory cell = edi::text_category(first, "cell");
    REQUIRE(atoms.rows.size() == 2);
    REQUIRE(cell.rows.size() == 1);
    for (const char* header : {"data_", "\ndata_", "  data_", "DATA_"}) {
        CAPTURE(std::string(header));
        INFO("the editor shows and changes the first block only, and keeps the second as it is");
        const std::string text = first + header + second;
        CHECK(loaded(text).find("unexpected data_ block") != std::string::npos);
        CHECK(edi::text_category(text, "atom_site").names == atoms.names);
        CHECK(edi::text_category(text, "atom_site").rows == atoms.rows);
        CHECK(edi::text_category(text, "cell").names == cell.names);
        CHECK(edi::text_category(text, "cell").rows == cell.rows);
        CHECK(edi::with_text_value(text, "atom_site", 1, "fract_x", "0.25") ==
              replaced(first, "0.125", "0.25") + header + second);
        CHECK(edi::with_text_value(text, "cell", 0, "length_a", "6.") ==
              replaced(first, "length_a 5.", "length_a 6.") + header + second);
        CHECK(edi::with_text_value(text, "atom_site", 2, "fract_x", "0.25") ==
              text);  // no such row in the first block
    }
    // The same after an item instead of a loop.
    const std::string items = kItems + "data_t\n_cell.length_a 7.\n";
    CHECK(edi::text_category(items, "cell").rows == cell.rows);
    CHECK(edi::with_text_value(items, "cell", 0, "length_a", "6.") ==
          replaced(items, "length_a 5.", "length_a 6."));
    // Nothing of either block is lost from the text a reader edits.
    CHECK(edi::input_categories_text(items).ends_with("\ndata_t\n_cell.length_a 7.\n"));
}
