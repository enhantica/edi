#include <doctest/doctest.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "../../fixtures/magnetic_type_iv/legacy/observe.hpp"
namespace {
void legacy_editor_pin(const std::string& kind) {
    const auto root =
        std::filesystem::path(__FILE__).parent_path() / "../../fixtures/magnetic_type_iv/legacy";
    const auto scratch =
        std::filesystem::temp_directory_path() /
        ("magnetic-legacy-" + kind +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const auto actual = legacy_magnetic_editor::observe(root / kind, scratch);
    std::filesystem::remove_all(scratch);
    std::ifstream file(root / (kind + ".pin"));
    REQUIRE_MESSAGE(file.good(), "The original edi baseline editor regression pin is committed");
    const std::string expected(std::istreambuf_iterator<char>(file), {});
    CHECK_MESSAGE(actual == expected,
                  "Regression pins preserve non-table legacy load, new atom, FullProf export and "
                  "reimport bytes");
}
}  // namespace
TEST_CASE("Regression pin preserves type I native and FullProf editor paths") {
    legacy_editor_pin("I");
}
TEST_CASE("Regression pin preserves type III native and FullProf editor paths") {
    legacy_editor_pin("III");
}

TEST_CASE("Magnetic FullProf output names the resolved parent setting") {
    const auto fixtures = std::filesystem::path(__FILE__).parent_path() / "../../fixtures";
    std::string fixture;
    std::string expected;
    SUBCASE("IT-only P1") {
        fixture = "doubled_c_numeric_parent.mcif";
        expected = "P1IT_number:1";
    }
    SUBCASE("Name-only Immm over a P1 child") {
        fixture = "immm_named_parent.mcif";
        expected = "ImmmIT_number:71";
    }

    auto project = edi::load_project((fixtures / "magnetic_type_iv/gui/note-above").string());
    auto child = edi::load_structure_file((fixtures / "magnetic_pnma" / fixture).string());
    child.name = "parent";
    *project.structures[0] = std::move(child);
    const auto scratch =
        std::filesystem::temp_directory_path() /
        ("magnetic-pcr-parent-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    struct Scratch {
        std::filesystem::path path;
        ~Scratch() {
            std::error_code error;
            std::filesystem::remove_all(path, error);
        }
    } cleanup{scratch};

    const auto exported = edi::export_fullprof_project(project, scratch.string(), true);
    std::ifstream input(exported);
    REQUIRE_MESSAGE(input.good(), "The real exporter writes the magnetic PCR");
    const std::string tag = "Parent Space Group:";
    std::vector<std::string> parents;
    for (std::string line; std::getline(input, line);) {
        if (!line.starts_with(tag)) continue;
        auto declaration = line.substr(tag.size());
        std::erase_if(declaration, [](unsigned char ch) { return std::isspace(ch); });
        parents.push_back(std::move(declaration));
    }
    CHECK_MESSAGE(parents == std::vector<std::string>{expected},
                  "The PCR supplies the resolved parent's symbol and independent IT number");
}
