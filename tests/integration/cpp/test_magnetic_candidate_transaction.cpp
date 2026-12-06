#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "crysta/model.hpp"
#include "edi/edit.hpp"
#include "edi/io.hpp"
#include "edi/magnetic_cell.hpp"

namespace {
edi::Project candidate_project() {
    const auto path = std::filesystem::path(__FILE__).parent_path() /
                      "../../fixtures/magnetic_type_iv/gui/popup";
    auto project = edi::load_project(path.string());
    for (const auto& structure : project.structures)
        for (const auto& site : structure->atom_sites)
            site->wyckoff_letter = structure->name.value() == "parent" ? "c" : "a";
    return project;
}
std::shared_ptr<edi::PreparedMagneticCandidates> staged_three(const edi::Project& project) {
    const auto path = std::filesystem::path(__FILE__).parent_path() /
                      "../../fixtures/magnetic_type_iv/pnma-d.edi";
    std::ifstream input(path);
    REQUIRE_MESSAGE(input.good(), "The independently authored magnetic child is committed");
    const auto child_model =
        edi::structure_from_edi_text({std::istreambuf_iterator<char>(input), {}});
    auto prepared = std::make_shared<edi::PreparedMagneticCandidates>();
    prepared->parent = "parent";
    const auto parent =
        std::find_if(project.structures.begin(), project.structures.end(),
                     [](const auto& structure) { return structure->name.value() == "parent"; });
    REQUIRE_MESSAGE(parent != project.structures.end(), "The staged batch has its named parent");
    prepared->parent_key = edi::magnetic_parent_key(**parent);
    REQUIRE_MESSAGE((project.experiments.size() == 2 && project.experiments[0]->name == "first" &&
                     project.experiments[1]->name == "second"),
                    "The independent parent fixture links the two measured banks in order");
    for (int i = 0; i < 3; ++i) {
        edi::Structure child(child_model);
        child.name = "candidate_" + std::to_string(i);
        prepared->add(child);
    }
    // The fixtures double c, so the two parent scales are divided by four and (1,1,0) is
    // unchanged.
    const std::array<double, 2> scales{.9, 2.1};
    for (std::size_t e = 0; e < scales.size(); ++e) {
        prepared->banks.push_back(
            {e, project.experiments[e]->name, edi::magnetic_fit_inputs_hash(project, e)});
        for (std::size_t i = 0; i < prepared->size(); ++i) {
            const std::string name = prepared->name(i);
            prepared->links.push_back({e, name, scales[e], i == 0});
            auto& texture = prepared->textures.emplace_back();
            texture.experiment = e;
            texture.structure = name;
            texture.march_r = .7;
            texture.march_random_fract = .13;
            texture.march_r_free = true;
            texture.march_random_fract_free = true;
            texture.axis = {1, 1, 0};
        }
    }
    return prepared;
}
std::vector<std::string> candidate_snapshot(const edi::Project& project) {
    std::vector<std::string> out;
    for (const auto& structure : project.structures)
        out.push_back(
            edi::block_edi_text(project, edi::BlockKind::STRUCTURE, structure->name.value()));
    for (const auto& experiment : project.experiments)
        out.push_back(
            edi::block_edi_text(project, edi::BlockKind::EXPERIMENT, experiment->name.value()));
    return out;
}
void batch_with_different_primaries() {
    auto project = candidate_project();
    const auto parent =
        std::find_if(project.structures.begin(), project.structures.end(),
                     [](const auto& structure) { return structure->name.value() == "parent"; });
    REQUIRE_MESSAGE(parent != project.structures.end(),
                    "The measured banks name the batch parent");
    const auto index = static_cast<std::size_t>(parent - project.structures.begin());
    project.structures.replace_at(
        index, std::make_shared<edi::Structure>(edi::structure_from_edi_text(R"(data_parent
_edi.schema_version 3
_space_group.name_h_m 'P 2 2 2'
_cell.length_a 6
_cell.length_b 7
_cell.length_c 8
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.wyckoff_letter
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
Co1 Co u .13 .23 .31 1 .17 Biso
)")));
    const auto graph = edi::magnetic_candidate_graph(
        *project.structures[index], std::vector<std::string>{"0,0,0", "1/2,0,0"}, {"Co1"}, false);
    const auto labels = [](const std::string& entry) {
        const auto text = entry.substr(0, entry.find(" ("));
        std::set<std::string> result;
        for (std::size_t start = 0;;) {
            const auto next = text.find(" + ", start);
            result.insert(text.substr(start, next == std::string::npos ? next : next - start));
            if (next == std::string::npos) break;
            start = next + 3;
        }
        return result;
    };
    std::vector<std::size_t> cards;
    std::vector<std::set<std::string>> requested;
    const std::vector<std::size_t> choices{1, 0};
    for (std::size_t card = 0; card < graph.nodes.size() && cards.size() < choices.size();
         ++card) {
        const auto& alternatives = graph.nodes[card].isotropy;
        if (alternatives.size() < 2 || alternatives[0].ends_with("inactive") ||
            alternatives[1].ends_with("inactive") ||
            labels(alternatives[0]) == labels(alternatives[1]))
            continue;
        const auto selected = labels(alternatives[choices[cards.size()]]);
        if (!requested.empty() && selected == requested.front()) continue;
        cards.push_back(card);
        requested.push_back(selected);
    }
    REQUIRE_MESSAGE(cards.size() == 2,
                    "The parent supplies two cards with different observable primary choices");

    // Exercise the previously shared scalar on older builds to keep the red-first replay runnable.
    auto prepare = [&]<class Graph>(const Graph& candidates) {
        if constexpr (requires {
                          prepare_magnetic_candidates(project, index, candidates, cards, true,
                                                      true, choices);
                      })
            return prepare_magnetic_candidates(project, index, candidates, cards, true, true,
                                               choices);
        else
            return prepare_magnetic_candidates(project, index, candidates, cards, true, true,
                                               choices.front());
    };
    const auto batch = prepare(graph);
    REQUIRE_MESSAGE(batch->size() == 2, "Batch Add stages both selected magnetic structures");
    edi::Edit::add_magnetic_candidates(project, batch)();
    auto check = [&](const edi::Project& model) {
        bool retained = true;
        for (std::size_t i = 0; i < cards.size(); ++i) {
            const auto name = batch->name(i);
            CAPTURE(name);
            const auto child = crysta::structure_from_edi_text(
                edi::block_edi_text(model, edi::BlockKind::STRUCTURE, name));
            std::set<std::string> actual;
            for (const auto& [id, row] : child.irrep_rows.get())
                if (row.action == "primary") actual.insert(id.substr(0, id.find('(')));
            CHECK_MESSAGE(actual == requested[i],
                          "Each added structure retains the irrep labels chosen for its own card");
            CHECK_MESSAGE(child.k_selection->admits == "listed",
                          "Both cards keep the chosen-order restriction");
            retained &= actual == requested[i] && child.k_selection->admits == "listed";
        }
        REQUIRE_MESSAGE(retained, "Fit and reopen require both requested restricted bases");
    };
    check(project);
    project.minimizer_max_iterations = 1;
    for (std::size_t i = 0; i < batch->size(); ++i) {
        const auto active = batch->name(i);
        for (auto& bank : project.experiments)
            for (auto& link : bank->linked_structures)
                if (link->structure_id.value() == batch->name(0) ||
                    link->structure_id.value() == batch->name(1)) {
                    const bool enabled = link->structure_id.value() == active;
                    link->enabled = enabled;
                    link->scale.free = enabled;
                }
        const auto fit = project.fit();
        CHECK_MESSAGE(std::any_of(fit.start.begin(), fit.start.end(),
                                  [&](const auto& entry) {
                                      return entry.first.find(active) != std::string::npos;
                                  }),
                      "The fit report includes a parameter for the active candidate");
        check(project);
    }
    const auto scratch =
        std::filesystem::temp_directory_path() /
        ("magnetic-batch-primary-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() {
            std::error_code error;
            std::filesystem::remove_all(path, error);
        }
    } cleanup{scratch};
    edi::save_project(project, scratch.string());
    check(edi::load_project(scratch.string()));
}
}  // namespace

TEST_CASE("The candidate transaction accepts three independently valid staged rows") {
    SUBCASE("Distinct cards keep their chosen primaries through fit and reopen") {
        batch_with_different_primaries();
    }
    SUBCASE("Three valid staged rows use the normal transaction") {
        auto project = candidate_project();
        const auto count = project.structures.size();
        auto prepared = staged_three(project);
        REQUIRE_MESSAGE(!prepared->links[1].enabled,
                        "The second staged candidate is disabled before the transaction");
        CHECK_NOTHROW_MESSAGE(edi::Edit::add_magnetic_candidates(project, prepared)(),
                              "A complete valid three-candidate transaction commits");
        CHECK_MESSAGE(project.structures.size() == count + 3,
                      "The positive control publishes all three candidate structures");
        for (const auto& experiment : project.experiments) {
            std::size_t candidates = 0;
            for (const auto& link : experiment->linked_structures) {
                if (link->structure_id.value() == "parent")
                    CHECK_MESSAGE(!link->enabled.get(),
                                  "Adding candidates keeps the parent disabled");
                if (link->structure_id.value().starts_with("candidate_")) {
                    ++candidates;
                    CHECK_MESSAGE(
                        link->enabled.get() == (link->structure_id.value() == "candidate_0"),
                        "Only the first new candidate is enabled after the transaction");
                }
            }
            CHECK_MESSAGE(candidates == 3,
                          "Each linked bank receives one row for every candidate");
        }
    }
}

TEST_CASE("An invalid disabled second candidate row refuses the whole transaction") {
    auto project = candidate_project();
    const auto before = candidate_snapshot(project);
    auto prepared = staged_three(project);
    prepared->textures[1].axis = {1002, 1, 0};
    REQUIRE_MESSAGE(
        (prepared->textures[0].axis == std::array<int, 3>{1, 1, 0} &&
         prepared->textures[2].axis == std::array<int, 3>{1, 1, 0} && !prepared->links[1].enabled),
        "Only the disabled second row exceeds the declared texture-axis bound");
    CHECK_THROWS_WITH_AS_MESSAGE(
        edi::Edit::add_magnetic_candidates(project, prepared)(), doctest::Contains("texture rows"),
        std::exception, "The transaction validates the disabled second row before publishing");
    CHECK_MESSAGE(candidate_snapshot(project) == before,
                  "The disabled-row refusal preserves every structure, link and texture byte");
}
