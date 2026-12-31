#include <doctest/doctest.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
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
    std::string expected(std::istreambuf_iterator<char>(file), {});
    for (const std::string_view synthesized : {
             "Parent Space Group: P 1 IT_number: 1\n"
             "Transform from Parent: a,b,c;0,0,0\n",
             "_parent_space_group.name_H-M_alt \"P 1\"\n"
             "_parent_space_group.IT_number 1\n"
             "_parent_space_group.child_transform_Pp_abc a,b,c;0,0,0\n\n",
         }) {
        const auto start = expected.find(synthesized);
        REQUIRE_MESSAGE(start != std::string::npos,
                        "The frozen pin contains the original synthesized parent fields");
        REQUIRE_MESSAGE(expected.find(synthesized, start + synthesized.size()) == std::string::npos,
                        "The frozen pin contains one instance of these parent fields");
        expected.erase(start, synthesized.size());
    }
    // Only the native input supplies these given tokens. FullProf reimport creates its own digits.
    const auto exported = expected.find("\nexported-data\n");
    REQUIRE_MESSAGE(exported != std::string::npos, "The baseline includes the FullProf export");
    auto loaded = expected.substr(0, exported);
    for (const auto& [rounded, given] : {
             std::pair<std::string_view, std::string_view>{
                 "Co1 Co 0.13 0.27 0.31 . 2 0.8 0.17 Biso",
                 "Co1 Co .13 .27 .31 . 2 .8 .17 Biso"},
             {"Co1 0.7 0.9 -1.1 Mx,My,Mz", "Co1 .7 .9 -1.1 Mx,My,Mz"},
         }) {
        const auto start = loaded.find(rounded);
        REQUIRE_MESSAGE(start != std::string::npos,
                        "The loaded native block contains the row for each authored spelling");
        REQUIRE_MESSAGE(loaded.find(rounded, start + rounded.size()) == std::string::npos,
                        "The loaded native block has no duplicate row for each authored spelling");
        loaded.replace(start, rounded.size(), given);
    }
    expected.replace(0, exported, loaded);
    CHECK_MESSAGE(actual == expected,
                  "The editor preserves the given native digits and the pinned FullProf bytes "
                  "while omitting the synthesized parent declarations");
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

    SUBCASE("BNS-only P1") { fixture = "doubled_c_numeric_parent.mcif"; }

    auto project = edi::load_project((fixtures / "magnetic_type_iv/gui/note-above").string());
    const auto source = fixtures / "magnetic_pnma" / fixture;
    auto child = [&] {
        if (!expected.empty()) return edi::load_structure_file(source.string());
        std::ifstream input(source);
        REQUIRE_MESSAGE(input.good(),
                        "The parentless legacy editor case uses the committed magnetic CIF");
        std::istringstream original(std::string(std::istreambuf_iterator<char>(input), {}));
        std::ostringstream phase;
        for (std::string line; std::getline(original, line);) {
            if (line.starts_with("_parent_space_group.") ||
                line.starts_with("_space_group_name_") || line.starts_with("_space_group_IT_") ||
                line == "2 x,y,z+1/2,-1") {
                continue;
            }
            if (line.starts_with("_space_group_magn.number_BNS")) {
                line = "_space_group_magn.number_BNS 1.1";
            } else if (line.starts_with("_space_group_magn.name_BNS")) {
                line = "_space_group_magn.name_BNS P1";
            }
            phase << line << '\n';
        }
        auto structure = edi::structure_from_edi_text(phase.str());
        auto factor = std::make_shared<edi::MagneticFormFactor>();
        factor->id = "Co";
        factor->ion = "Co2+";
        structure.magnetic_form_factors.push_back(factor);
        return structure;
    }();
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
    if (!expected.empty()) {
        CHECK_MESSAGE(parents == std::vector<std::string>{expected},
                      "The PCR supplies the resolved parent's symbol and independent IT number");
        return;
    }
    const auto& original = project.structures[0]->magnetic.get().parent;
    REQUIRE_MESSAGE(original.name_h_m_alt.empty(), "The source phase declares no parent symbol");
    REQUIRE_MESSAGE(original.it_number.empty(), "The source phase declares no parent number");
    CHECK_MESSAGE(parents.empty(), "The PCR keeps the absent parent declaration");
    const auto reopened = edi::import_project(exported);
    int magnetic = 0;
    for (const auto& saved : reopened.structures) {
        if (saved->magnetic.get().group.number_bns.empty()) continue;
        ++magnetic;
        const auto& parent = saved->magnetic.get().parent;
        CHECK_MESSAGE(parent.name_h_m_alt.empty(), "PCR reopen keeps the parent symbol absent");
        CHECK_MESSAGE(parent.it_number.empty(), "PCR reopen keeps the parent number absent");
        CHECK_MESSAGE(saved->magnetic.get().group.number_bns == "1.1",
                      "The magnetic phase keeps its own BNS number");
    }
    CHECK_MESSAGE(magnetic > 0, "The PCR reopens a magnetic phase");
}
