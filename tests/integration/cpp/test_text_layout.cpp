// SPDX-License-Identifier: BSD-3-Clause
// An edit of one value leaves the rest of a project file as it was: comments, text fields, blank
// lines and columns. Each expected text is the file itself with the value's own characters
// replaced by hand.
#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "edi/display.hpp"
#include "edi/io.hpp"
#include "edi/model.hpp"
#include "edi/project_archive.hpp"

namespace fs = std::filesystem;

namespace {

const std::string kItems =
    "data_s\n\n_edi.schema_version 3\n\n_space_group.name_h_m \"P 1\"\n\n\n# the "
    "cell\n_cell.length_a 5. # measured\n"
    "_cell.length_b 5.\n_cell.length_c   5.\n_cell.angle_alpha 90.\n_cell.angle_beta "
    "90.\n_cell.angle_gamma 90.\n\n";
const std::string kNames =
    "loop_\n_atom_site.id\n_atom_site.type_symbol\n_atom_site.fract_x\n_atom_site.fract_y\n_atom_"
    "site.fract_z\n"
    "_atom_site.wyckoff_letter\n_atom_site.occupancy\n_atom_site.adp_type\n_atom_site.adp_iso\n";
const std::string kFirst = "A O 0. 0. 0. a 1. Biso 0.\n";
const std::string kSecond = "B O 0.125 0. 0.5 a 1. Biso 0.\n";

struct Layout {
    const char* name;
    std::string loop;
};
// Two atoms, A and B, B at x = 0.125.
const std::vector<Layout> kLayouts{
    {"plain", kNames + kFirst + kSecond},
    {"a comment between rows", kNames + kFirst + "# the second atom's row\n" + kSecond},
    {"a comment at the end of a row",
     kNames + "A O 0. 0. 0. a 1. Biso 0. # the first atom\n" + kSecond},
    {"a comment after the last row", kNames + kFirst + kSecond + "# the end\n"},
    {"a comment between the names", "loop_\n# the atoms\n" + kNames.substr(6) + kFirst + kSecond},
    {"a text field as a cell", kNames + ";A\n; O 0. 0. 0. a 1. Biso 0.\n" + kSecond},
    {"a text field as the last cell", kNames + "A O 0. 0. 0. a 1. Biso\n;0.\n;\n" + kSecond},
    {"a blank line between rows", kNames + kFirst + "\n\n" + kSecond},
    {"a row over two lines", kNames + "A O 0. 0. 0.\n  a 1. Biso 0.\n" + kSecond},
    {"columns",
     kNames + "A   O  0.     0.  0.   a  1.  Biso  0.\nB   O  0.125  0.  0.5  a  1.  Biso  0.\n"},
};

std::string replaced(std::string text, const std::string& from, const std::string& to) {
    REQUIRE_MESSAGE(text.find(from) != std::string::npos,
                    "The text to replace by hand stands in the file");
    return text.replace(text.find(from), from.size(), to);
}

// The atoms as the loader reads them, `id x`, or its refusal.
std::vector<std::string> atoms(const std::string& text) {
    std::vector<std::string> out;
    try {
        const edi::Structure structure = edi::structure_from_edi_text(text);
        for (const auto& site : structure.atom_sites) {
            const double x = site->fract_x.value;
            out.push_back(site->id.value() + (x == 0.0     ? " 0"
                                              : x == 0.125 ? " 0.125"
                                              : x == 0.25  ? " 0.25"
                                                           : " another"));
        }
    } catch (const std::exception& error) {
        out.emplace_back(error.what());
    }
    return out;
}

// A folder of its own for each use, removed at the end.
struct Folder {
    fs::path path =
        fs::temp_directory_path() / ("edi-text-layout-" + std::to_string(std::random_device{}()) +
                                     std::to_string(std::random_device{}()));
    Folder() { fs::create_directories(path); }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    ~Folder() {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
};

std::string contents(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

}  // namespace

TEST_CASE("the editor shows the rows the loader reads") {
    for (const Layout& layout : kLayouts) {
        CAPTURE(layout.name);
        const edi::TextCategory read = edi::text_category(kItems + layout.loop, "atom_site");
        CHECK_MESSAGE(read.names.size() == 9, "The editor finds all nine names of the loop");
        CHECK_MESSAGE(read.rows == (std::vector<std::vector<std::string>>{
                                       {"A", "O", "0.", "0.", "0.", "a", "1.", "Biso", "0."},
                                       {"B", "O", "0.125", "0.", "0.5", "a", "1.", "Biso", "0."}}),
                      "The editor shows the two rows the loader reads");
    }
}

TEST_CASE("an edited cell changes its own characters only") {
    for (const Layout& layout : kLayouts) {
        CAPTURE(layout.name);
        const std::string text = kItems + layout.loop;
        REQUIRE_MESSAGE(atoms(text) == (std::vector<std::string>{"A 0", "B 0.125"}),
                        "The loader reads both atoms from this layout before the edit");
        const std::string edited = edi::with_text_value(text, "atom_site", 1, "fract_x", "0.25");
        CHECK_MESSAGE(edited == replaced(text, "0.125", "0.25"),
                      "The edited text is the file with that one value replaced by hand");
        CHECK_MESSAGE(atoms(edited) == (std::vector<std::string>{"A 0", "B 0.25"}),
                      "The loader reads the new value and leaves the other atom as it was");
        // The first row, whose name one layout writes as a text field and whose last value another
        // does.
        const std::string named = edi::with_text_value(text, "atom_site", 0, "id", "Cx");
        const bool field = layout.loop.find(";A\n;") != std::string::npos;
        CHECK_MESSAGE(
            named == (field ? replaced(text, ";A\n;", "Cx") : replaced(text, "\nA ", "\nCx ")),
            "A new name replaces the characters of the old one only");
        CHECK_MESSAGE(atoms(named) == (std::vector<std::string>{"Cx 0", "B 0.125"}),
                      "The loader reads the new name and leaves the other atom as it was");
        CHECK_MESSAGE(
            atoms(edi::with_text_value(text, "atom_site", 0, "adp_iso", "1.")) == atoms(text),
            "A new last value of the row changes no name and no coordinate");
    }
}

TEST_CASE("a text no quotes hold becomes a text field, in a loop too") {
    // Both quotes stand before a blank in it.
    const std::string both = "a' \"b\" c";
    const std::string loop =
        "data_p\n\nloop_\n_alias.id\n_alias.parameter_unique_name\nx y # one\nz w\n";
    const std::string first = edi::with_text_value(loop, "alias", 0, "id", both);
    CHECK_MESSAGE(first == replaced(loop, "\nx y", "\n;" + both + "\n; y"),
                  "The first cell becomes a text field on lines of its own");
    const std::string second =
        edi::with_text_value(loop, "alias", 0, "parameter_unique_name", both);
    CHECK_MESSAGE(second == replaced(loop, "x y #", "x\n;" + both + "\n; #"),
                  "The last cell becomes a text field and the comment after it stays");
    CHECK_MESSAGE(edi::text_category(first, "alias").rows ==
                      (std::vector<std::vector<std::string>>{{both, "y"}, {"z", "w"}}),
                  "The text field in the first cell reads back whole");
    CHECK_MESSAGE(edi::text_category(second, "alias").rows ==
                      (std::vector<std::vector<std::string>>{{"x", both}, {"z", "w"}}),
                  "The text field in the last cell reads back whole");
    CHECK_MESSAGE(edi::with_text_value(first, "alias", 0, "id", "x") == loop,
                  "A short text puts the line back as it was");
    CHECK_MESSAGE(edi::with_text_value(first, "alias", 0, "id", both) == first,
                  "Writing the same text again changes nothing");
}

TEST_CASE("an edited item keeps its comment, its spacing and the lines around it") {
    const std::string text = kItems + kNames + kFirst + kSecond;
    CHECK_MESSAGE(edi::with_text_value(text, "cell", 0, "length_a", "6.") ==
                      replaced(text, "length_a 5.", "length_a 6."),
                  "The new length keeps the comment after it");
    CHECK_MESSAGE(edi::with_text_value(text, "cell", 0, "length_c", "6.") ==
                      replaced(text, "length_c   5.", "length_c   6."),
                  "The new length keeps the blanks before it");
    // A description written as a text field reads as paragraphs and goes back to one line with a
    // short text.
    const std::string item =
        "data_p\n\n_metadata.title t\n_metadata.description\n;\nOne\ntwo.\n\nThree.\n;\n\n# end\n";
    CHECK_MESSAGE(edi::text_category(item, "metadata").rows ==
                      (std::vector<std::vector<std::string>>{{"t", "One two.\nThree."}}),
                  "A text field reads as its paragraphs, each on one line");
    CHECK_MESSAGE(
        edi::with_text_value(item, "metadata", 0, "description", "short text") ==
            "data_p\n\n_metadata.title t\n_metadata.description \"short text\"\n\n# end\n",
        "A short text takes the place of the text field, and the lines around it stay");
    CHECK_MESSAGE(
        edi::with_text_value("data_p\n\n_metadata.title # shown\n;\nOne\n;\n", "metadata", 0,
                             "title", "Two") == "data_p\n\n_metadata.title # shown\nTwo\n",
        "A comment between a name and its text field stays");
}

TEST_CASE("a copied project keeps the comments of the file whose link moves") {
    const Folder made;
    const fs::path& folder = made.path;
    const std::string text =
        "data_e\n\n# where it was measured\n_data_source.path   ../run.xye # the long "
        "run\n\nloop_\n"
        "_excluded_region.id\n_excluded_region.start\n_excluded_region.end\n1 0. 5. # the beam\n";
    std::ofstream(folder / "experiment.edi", std::ios::binary) << text;
    edi::relink_project_folder(folder.string(), (folder / "p").string());
    CHECK_MESSAGE(contents(folder / "experiment.edi") == replaced(text, "../run.xye", "run.xye"),
                  "Only the path of the link changes, and every comment stays");
}

TEST_CASE("a text that is not CIF is left alone") {
    const std::string text = "data_p\n\nloop_\n_alias.id\n_alias.parameter_unique_name\nx \"y\n";
    CHECK_MESSAGE(edi::text_category(text, "alias").rows.empty(),
                  "A quote that never closes leaves no rows to show");
    CHECK_MESSAGE(edi::with_text_value(text, "alias", 0, "id", "z") == text,
                  "A text that cannot be read is given back as it was");
}
