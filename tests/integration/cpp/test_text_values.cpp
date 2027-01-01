// SPDX-License-Identifier: BSD-3-Clause
// A text edited in a project file reads back as the same text, whatever it starts with. The
// expected values are the texts themselves; what a file may leave without quotes is the CIF 1.1
// and CIF 2.0 grammar's (iucr.org, CIF syntax).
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

// Neither quote holds this one, so it needs a text field.
const std::string kTextField = "a' \"b\" c";
const std::vector<std::string> kTexts{"[run",   "[run]",     "[a b]",
                                      "{x}",    "{",         "#7",
                                      "data_a", "DATA_a",    "loop_",
                                      "Loop_x", "save_a",    "global_",
                                      "stop_",  "_a",        "$a",
                                      "'a",     "\"a",       "it's",
                                      "'a'",    "\"a\"",     "''a\"b",
                                      "'''",    "\"\"\"a'b", ";a",
                                      ";",      "]a",        "?",
                                      ".",      "?a",        ".5",
                                      "",       "two words", "say \"hi\" now's",
                                      "a \" b", "a ' b",     kTextField,
                                      "Köln",   "[Köln",     "plain",
                                      "12.5"};

std::string contents(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

// A folder of its own for each use, removed at the end.
struct Folder {
    fs::path path =
        fs::temp_directory_path() / ("edi-text-values-" + std::to_string(std::random_device{}()) +
                                     std::to_string(std::random_device{}()));
    Folder() { fs::create_directories(path); }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    ~Folder() {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
};

}  // namespace

TEST_CASE("a text typed in the category editor reads back in the editor") {
    const std::string item = "data_p\n\n_metadata.title old\n";
    const std::string loop =
        "data_p\n\nloop_\n_linked_structure.structure_id\n_linked_structure.scale\na 1.\nb 2.\n";
    for (const std::string& text : kTexts) {
        CAPTURE(text);
        CHECK_MESSAGE(edi::text_category(edi::with_text_value(item, "metadata", 0, "title", text),
                                         "metadata")
                              .rows == std::vector<std::vector<std::string>>{{text}},
                      "The editor reads back the text typed for a single item");
        CHECK_MESSAGE(
            edi::text_category(
                edi::with_text_value(loop, "linked_structure", 1, "structure_id", text),
                "linked_structure")
                    .rows == (std::vector<std::vector<std::string>>{{"a", "1."}, {text, "2."}}),
            "The editor reads back the text typed in a cell, and the other row stays");
    }
}

TEST_CASE("an edit leaves the other values of a loop as they are written") {
    const std::string loop =
        "data_p\n\nloop_\n_alias.id\n_alias.parameter_unique_name\n'?' \"[a]\"\n? 'it's'\n[1 2] "
        "'#b'\n";
    const std::string edited =
        edi::with_text_value(loop, "alias", 1, "parameter_unique_name", "{c}");
    CHECK_MESSAGE(
        edited ==
            "data_p\n\nloop_\n_alias.id\n_alias.parameter_unique_name\n'?' \"[a]\"\n? \"{c}\"\n[1 "
            "2] '#b'\n",
        "Quoted, bare and listed values of the other cells keep their spelling");
    // A list stays a list.
    CHECK_MESSAGE(edi::with_text_value(edited, "alias", 2, "id", "[3 4]").find("\n[3 4] '#b'\n") !=
                      std::string::npos,
                  "A list typed in a cell stays a list without quotes");
}

namespace {

const std::string kStructure =
    "data_s\n\n_edi.schema_version 3\n\n_space_group.name_h_m \"P 1\"\n\n_cell.length_a "
    "5.\n_cell.length_b 5.\n"
    "_cell.length_c 5.\n_cell.angle_alpha 90.\n_cell.angle_beta 90.\n_cell.angle_gamma "
    "90.\n\nloop_\n_atom_site.id\n"
    "_atom_site.type_symbol\n_atom_site.fract_x\n_atom_site.fract_y\n_atom_site.fract_z\n_atom_"
    "site.wyckoff_letter\n"
    "_atom_site.occupancy\n_atom_site.adp_type\n_atom_site.adp_iso\nO1 O 0. 0. 0. a 1. Biso "
    "0.\nO2 O 0. 0. 0.5 a 1. Biso 0.\n";
const std::vector<std::string> kHeadings{"", "#\\#CIF_2.0\n"};

}  // namespace

TEST_CASE("a structure reads back the atom name typed, with the CIF 2.0 heading and without") {
    for (const std::string& text : kTexts) {
        // Names are ASCII. A text field in a loop has a test of its own (test_text_layout.cpp).
        if (text.empty() || text == kTextField || text.ends_with("Köln")) continue;
        CAPTURE(text);
        for (const std::string& heading : kHeadings) {
            CAPTURE(heading);
            std::string read;
            try {
                const edi::Structure structure = edi::structure_from_edi_text(
                    heading + edi::with_text_value(kStructure, "atom_site", 1, "id", text));
                REQUIRE_MESSAGE(structure.atom_sites.size() == 2,
                                "Both atoms are read, whatever the second one is called");
                read = structure.atom_sites.back()->id.value();
            } catch (const std::exception& error) {
                read = std::string("refused: ") + error.what();
            }
            CHECK_MESSAGE(read == text, "The loader reads the atom name that was typed");
        }
    }
}

TEST_CASE("an edited project opens with the texts typed, and saves them") {
    const Folder folder;
    const fs::path file = folder.path / "project.edi";
    edi::Project project = edi::empty_project("p", "old");
    project.metadata.title = "old";
    edi::add_loaded_structure(project, edi::structure_from_edi_text(kStructure));
    edi::add_loaded_experiment(project, edi::simulation_experiment("e", {}, "s"));
    edi::save_project(project, folder.path.string());
    const std::string saved = contents(file);
    // Two texts in each file, the title and the description.
    const std::vector<std::pair<std::string, std::string>> pairs{
        {"[run", "#7"}, {"data_a", "[a b]"}, {"_a", "$a"}, {"loop_", "'a'"},
        {";a", ".5"},   {"Köln", "it's"},    {"{x}", "{"}};
    const auto check = [&](const std::pair<std::string, std::string>& pair) {
        CHECK_MESSAGE(project.metadata.title == pair.first,
                      "The project opens with the title that was typed");
        CHECK_MESSAGE(project.metadata.description == pair.second,
                      "The project opens with the description that was typed");
    };
    for (const auto& pair : pairs) {
        CAPTURE(pair.first);
        const std::string edited =
            edi::with_text_value(edi::with_text_value(saved, "metadata", 0, "title", pair.first),
                                 "metadata", 0, "description", pair.second);
        for (const std::string& heading : kHeadings) {
            CAPTURE(heading);
            std::ofstream(file, std::ios::binary) << heading << edited;
            try {
                project = edi::load_project(folder.path.string());
                check(pair);
            } catch (const std::exception& error) {
                FAIL_CHECK(std::string(error.what()));
            }
        }
        if (pair.first != "[run") continue;  // one save is enough: crysta spells the texts there
        edi::save_project(project, folder.path.string());
        project = edi::load_project(folder.path.string());
        check(pair);
    }
}

TEST_CASE("a copied project folder keeps a link that starts like CIF syntax") {
    const Folder folder;
    const fs::path file = folder.path / "experiment.edi";
    for (const std::string place : {"[run]", "{a}", "#7", "data_a", "_a", "it's", "a b", "run"}) {
        CAPTURE(place);
        // Copied from the folder `p` one level up, where the data folder is beside the project.
        std::ofstream(file) << "data_e\n\n_data_source.path \"../" << place << "/run.xye\"\n";
        edi::relink_project_folder(folder.path.string(), (folder.path / "p").string());
        const std::string text = contents(file);
        CHECK_MESSAGE(edi::text_category(text, "data_source").rows ==
                          std::vector<std::vector<std::string>>{{place + "/run.xye"}},
                      "The copied link names the same file from its new place");
        // Bare, these are a list, a table, a comment, a block and a name.
        const bool quoted = text.find("path \"") != std::string::npos;
        CHECK_MESSAGE(quoted == (place != "run"),
                      "The path is in quotes where CIF would read it as something else");
    }
}

TEST_CASE("a new experiment links a structure whatever its name starts with") {
    for (const std::string name : {"_a", "data_a", "loop_", "stop_", "lbco"}) {
        for (const char* beam : {"constant wavelength", "time-of-flight"}) {
            for (const char* form : {"powder", "single crystal"}) {
                CAPTURE(name);
                CAPTURE(form);
                edi::ExperimentTypeTokens type;
                type.sample_form = form;
                type.beam_mode = beam;
                type.radiation_probe = "neutron";
                type.scattering_type = "bragg";
                std::string linked;
                try {
                    const auto built = edi::simulation_experiment("e", type, name);
                    if (!built.linked_structures.empty())
                        linked = built.linked_structures.front()->structure_id.value();
                } catch (const std::exception& error) {
                    linked = error.what();
                }
                CHECK_MESSAGE(linked == name, "The experiment links the structure by its name");
            }
        }
    }
}

// Before: a typed `.` was expected back as text. After: bare, as the editor writes it, it stands for no value, as `?`
// does; in quotes or in a text field it is the text.
TEST_CASE("a bare point is no description, and one in quotes or a text field is the text") {
    const Folder folder;
    const fs::path file = folder.path / "project.edi";
    edi::Project project = edi::empty_project("p", "old");
    edi::add_loaded_structure(project, edi::structure_from_edi_text(kStructure));
    edi::add_loaded_experiment(project, edi::simulation_experiment("e", {}, "s"));
    edi::save_project(project, folder.path.string());
    const std::string typed = edi::with_text_value(contents(file), "metadata", 0, "description", ".");
    const std::string tag = "_metadata.description";
    const std::size_t begin = typed.find_first_not_of(' ', typed.find(tag) + tag.size());
    const std::size_t end = typed.find('\n', begin);
    REQUIRE_MESSAGE(typed.substr(begin, end - begin) == ".", "The editor writes a typed point bare");
    const std::vector<std::pair<std::string, std::string>> spellings{
        {".", ""}, {"\".\"", "."}, {"\n;.\n;", "."}};
    for (const auto& [written, text] : spellings) {
        CAPTURE(written);
        for (const std::string& heading : kHeadings) {
            CAPTURE(heading);
            std::ofstream(file, std::ios::binary)
                << heading << typed.substr(0, begin) << written << typed.substr(end);
            project = edi::load_project(folder.path.string());
            CHECK_MESSAGE(project.metadata.description == text,
                          "Only a bare point stands for no description");
            edi::save_project(project, folder.path.string());
            CHECK_MESSAGE(edi::load_project(folder.path.string()).metadata.description == text,
                          "Saving keeps the description, or that there is none");
        }
    }
}
