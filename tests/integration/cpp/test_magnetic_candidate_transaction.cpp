#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "crysta/magnetic_modes.hpp"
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
using PrimaryRows = std::set<std::pair<std::string, std::string>>;

struct MixedBatch {
    edi::Project project;
    std::size_t parent;
    edi::MagneticCandidateGraph graph;
    std::vector<std::size_t> cards;
    std::vector<std::size_t> choices;
    std::vector<PrimaryRows> primaries;
};

MixedBatch mixed_batch(bool fallback = false) {
    auto project = candidate_project();
    const auto parent =
        std::find_if(project.structures.begin(), project.structures.end(),
                     [](const auto& structure) { return structure->name.value() == "parent"; });
    REQUIRE_MESSAGE(parent != project.structures.end(),
                    "The measured banks name the batch parent");
    const auto index = static_cast<std::size_t>(parent - project.structures.begin());
    const std::string group = fallback ? "P 4/m m m" : "P 2 2 2";
    const std::string parent_text = "data_parent\n_edi.schema_version 3\n_space_group.name_h_m '" +
                                    group + "'\n_cell.length_a 6\n_cell.length_b " +
                                    (fallback ? "6" : "7") + R"(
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
)" + (fallback ? "Co1 Co a 0 0 0 1 .17 Biso\n" : "Co1 Co u .13 .23 .31 1 .17 Biso\n");
    project.structures.replace_at(
        index, std::make_shared<edi::Structure>(edi::structure_from_edi_text(parent_text)));
    const std::vector<std::string> waves = fallback
                                               ? std::vector<std::string>{"1/2,0,0", "0,1/2,0"}
                                               : std::vector<std::string>{"0,0,0", "1/2,0,0"};
    auto graph = edi::magnetic_candidate_graph(*project.structures[index], waves, {"Co1"}, false);
    const auto displayed_rows = [](const std::string& entry) {
        const auto first_direction = entry.find(" (");
        REQUIRE_MESSAGE(first_direction != std::string::npos,
                        "The displayed choice identifies its irrep directions");
        std::istringstream labels(entry.substr(0, first_direction));
        std::istringstream directions(entry.substr(first_direction + 1));
        PrimaryRows result;
        for (std::string label; labels >> label;) {
            if (label == "+") continue;
            std::string direction;
            REQUIRE_MESSAGE(std::getline(directions, direction, '|'),
                            "Every displayed primary irrep has a direction");
            result.emplace(std::move(label), std::move(direction));
        }
        return result;
    };
    std::vector<std::size_t> cards;
    std::vector<PrimaryRows> requested;
    std::vector<std::size_t> choices{1, 0};
    if (fallback) {
        const auto primary = std::ranges::find_if(graph.nodes, [](const auto& node) {
            return !node.bns.empty() && node.isotropy.size() == 1 &&
                   !node.isotropy.front().ends_with("inactive");
        });
        const auto full_order = std::ranges::find_if(graph.nodes, [](const auto& node) {
            return node.bns == "1.3" && node.moment_allowed && node.isotropy.empty();
        });
        REQUIRE_MESSAGE((primary != graph.nodes.end() && full_order != graph.nodes.end()),
                        "The P4/mmm X pair has one primary card and a translation-only card");
        cards = {static_cast<std::size_t>(primary - graph.nodes.begin()),
                 static_cast<std::size_t>(full_order - graph.nodes.begin())};
        choices = {0, 0};
        requested = {displayed_rows(primary->isotropy.front()), {}};
    } else {
        for (std::size_t card = 0; card < graph.nodes.size() && cards.size() < choices.size();
             ++card) {
            const auto& alternatives = graph.nodes[card].isotropy;
            if (alternatives.size() < 2 || alternatives[0].ends_with("inactive") ||
                alternatives[1].ends_with("inactive") ||
                displayed_rows(alternatives[0]) == displayed_rows(alternatives[1]))
                continue;
            const auto selected = displayed_rows(alternatives[choices[cards.size()]]);
            if (!requested.empty() && selected == requested.front()) continue;
            cards.push_back(card);
            requested.push_back(selected);
        }
        REQUIRE_MESSAGE(cards.size() == 2,
                        "The parent supplies two cards with different observable primary choices");
    }
    return {std::move(project),  index, std::move(graph), std::move(cards), std::move(choices),
            std::move(requested)};
}

std::set<std::string> alternative_labels(const std::string& row) {
    std::istringstream labels(row);
    std::set<std::string> result;
    for (std::string label; labels >> label;)
        if (label.starts_with("m") && label.size() > 2) result.insert(label);
    return result;
}

void add_cubic_order(bool gamma) {
    const auto fixture = std::filesystem::path(__FILE__).parent_path() /
                         "../../fixtures/magnetic_k_set/gui/cubic_order_choices";
    auto project = edi::load_project(fixture.string());
    std::vector<std::string> waves{"1/2,0,0", "0,1/2,0"};
    if (gamma) waves.push_back("0,0,0");
    const auto graph = edi::magnetic_candidate_graph(*project.structures[0], waves, {"Fe"}, false);
    std::set<std::string> first{"mX5+"};
    std::set<std::string> disjoint{"mX1+", "mX3+"};
    if (gamma) {
        first.insert("mGM4+");
        disjoint.insert("mGM4+");
    }
    const std::string bns = gamma ? "12.58" : "12.64";
    const auto card = std::ranges::find_if(graph.nodes, [&](const auto& node) {
        return node.bns == bns && std::ranges::any_of(node.isotropy, [&](const auto& row) {
                   return alternative_labels(row) == first;
               });
    });
    REQUIRE_MESSAGE(card != graph.nodes.end(),
                    "The analytically specified card carries its first X order alternative");
    const auto alternative = std::ranges::find_if(
        card->isotropy, [&](const auto& row) { return alternative_labels(row) == disjoint; });
    REQUIRE_MESSAGE(alternative != card->isotropy.end(),
                    "The card also carries the disjoint A1g and A2g choice");
    const auto index = static_cast<std::size_t>(card - graph.nodes.begin());
    const auto choice = static_cast<std::size_t>(alternative - card->isotropy.begin());
    const auto batch =
        edi::prepare_magnetic_candidates(project, 0, graph, {index}, true, gamma, {choice});
    REQUIRE_MESSAGE(batch->size() == 1,
                    "The card's selected primary alternative stages one child");
    edi::Edit::add_magnetic_candidates(project, batch)();
    const auto inspect = [&](const edi::Project& model) {
        const auto text = edi::block_edi_text(model, edi::BlockKind::STRUCTURE, batch->name(0));
        const auto structure = crysta::structure_from_edi_text(text);
        CHECK_MESSAGE(structure.magnetic_group->number_bns == bns,
                      "The chosen direction publishes the analytically identified signed class");
        std::set<std::string> actual;
        for (const auto& [id, row] : structure.irrep_rows.get()) {
            if (row.action == "primary") actual.insert(id.substr(0, id.find('(')));
            CHECK_MESSAGE(!row.direction.empty(),
                          "Each primary block carries its graph direction");
        }
        CHECK_MESSAGE(actual == disjoint,
                      "Only the selected disjoint blocks are saved as primary");
        CHECK_MESSAGE((structure.k_selection->admits == "listed") == gamma,
                      "Full Add and chosen-order Add preserve their respective admission");
        return structure.irrep_rows.get();
    };
    const auto actual = inspect(project);
    const auto scratch =
        std::filesystem::temp_directory_path() /
        ("edi-cubic-order-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    struct Cleanup {
        std::filesystem::path directory;
        ~Cleanup() {
            std::error_code ignored;
            std::filesystem::remove_all(directory, ignored);
        }
    } cleanup{scratch};
    edi::save_project(project, scratch.string());
    const auto reopened = edi::load_project(scratch.string());
    CHECK_MESSAGE(inspect(reopened) == actual,
                  "The native project reopens with the same signed primary directions");
}

struct CardRows {
    std::vector<std::pair<std::string, crysta::IrrepRow>> order;
    std::vector<std::string> free;
    std::vector<std::string> held;
    bool operator==(const CardRows&) const = default;
};

void batch_with_different_primaries(bool restricted, bool fallback = false) {
    auto input = mixed_batch(fallback);
    auto& project = input.project;
    const auto batch = edi::prepare_magnetic_candidates(
        project, input.parent, input.graph, input.cards, true, restricted, input.choices);
    REQUIRE_MESSAGE(batch->size() == input.cards.size(),
                    "The batch stages every selected magnetic structure");
    edi::Edit::add_magnetic_candidates(project, batch)();

    const auto inspect = [&](edi::Project& model) {
        std::vector<CardRows> result;
        bool retained = true;
        bool has_held = false;
        for (std::size_t i = 0; i < batch->size(); ++i) {
            const auto name = batch->name(i);
            CAPTURE(name);
            const auto child = crysta::structure_from_edi_text(
                edi::block_edi_text(model, edi::BlockKind::STRUCTURE, name));
            const bool listed = restricted && !input.primaries[i].empty();
            PrimaryRows actual;
            for (const auto& [id, row] : child.irrep_rows.get())
                if (row.action == "primary")
                    actual.emplace(id.substr(0, id.find('(')), row.direction);
            CHECK_MESSAGE(actual == input.primaries[i],
                          "Every card keeps precisely its selected primary labels and directions");
            const auto& admits = child.k_selection->admits;
            const bool right_admission =
                listed ? admits == "listed" : admits.empty() || admits == "all";
            CHECK_MESSAGE(right_admission,
                          "Only selected cards in restricted Add keep the listed restriction");
            retained &= actual == input.primaries[i] && right_admission;
            if (actual != input.primaries[i] || !right_admission) continue;

            const auto classified = crysta::family_admission(child);
            CHECK_MESSAGE(classified.state == (listed ? crysta::SelectionAdmission::Selected
                                                      : crysta::SelectionAdmission::Full),
                          "Each written card remains fit-ready in its own admission state");
            CardRows rows{child.irrep_rows.get(), {}, {}};
            for (std::size_t mode = 0; mode < classified.ids.size(); ++mode) {
                if (classified.kind.at(mode) == 'h')
                    rows.held.push_back(classified.ids[mode]);
                else if (classified.kind.at(mode) == 'f')
                    rows.free.push_back(classified.ids[mode]);
            }
            // Full-order admission may return no classification when no complement is needed.
            if (!listed && rows.free.empty())
                for (const auto& [id, mode] : child.iso_magnetic_modes.get())
                    rows.free.push_back(id);
            if (!listed)
                CHECK_MESSAGE(rows.held.empty(), "A full-order card has no held amplitudes");
            has_held |= !rows.held.empty();

            std::set<std::string> wanted, visible;
            const std::string prefix = name + ".iso_magneticmode.";
            for (const auto& id : rows.free) wanted.insert(prefix + id + ".value");
            for (const auto& slot : edi::named_slots(model))
                if (slot.unique_name.starts_with(prefix)) visible.insert(slot.unique_name);
            CHECK_MESSAGE(visible == wanted,
                          "Edi exposes precisely the admitted amplitude ids and no held id");
            REQUIRE_MESSAGE(
                (!wanted.empty() || input.primaries[i].empty()),
                "Every card with a chosen primary exposes actual magnetic fit amplitudes");
            result.push_back(std::move(rows));
        }
        REQUIRE_MESSAGE(retained,
                        "Fit and reopen require the chosen order on every published card");
        CHECK_MESSAGE((!restricted || fallback || has_held),
                      "The restricted batch actually contains a held amplitude");
        return result;
    };

    const auto published = inspect(project);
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
    edi::save_project(project, (scratch / "before").string());
    auto reopened = edi::load_project((scratch / "before").string());
    CHECK_MESSAGE(inspect(reopened) == published,
                  "Reopen retains the complete order rows and separate free and held identities");

    reopened.minimizer_max_iterations = 1;
    for (std::size_t i = 0; i < batch->size(); ++i) {
        if (published[i].free.empty()) continue;
        const auto active = batch->name(i);
        for (auto& bank : reopened.experiments)
            for (auto& link : bank->linked_structures) {
                link->enabled = link->structure_id.value() == active;
                link->scale.free = false;
            }
        const std::string prefix = active + ".iso_magneticmode.";
        const auto slots = edi::named_slots(reopened);
        edi::Parameter* chosen = nullptr;
        std::string id;
        for (const auto& slot : slots) {
            slot.parameter->free = false;
            if (chosen || !slot.unique_name.starts_with(prefix) ||
                std::abs(slot.parameter->value.get()) < 1e-8)
                continue;
            const auto suffix = slot.unique_name.substr(prefix.size());
            id = suffix.substr(0, suffix.find('.'));
            if (std::ranges::find(published[i].free, id) != published[i].free.end())
                chosen = slot.parameter;
        }
        REQUIRE_MESSAGE(chosen, "The active card supplies a seeded admitted magnetic amplitude");
        REQUIRE_MESSAGE(edi::set_free(*chosen, true),
                        "The admitted amplitude can be freed in the reopened project");
        const double seed = chosen->value.get();
        const auto fit = reopened.fit();
        const std::string key = "structures[" + active + "].iso_magneticmode[" + id + "].value";
        REQUIRE_MESSAGE(
            (fit.start.size() == 1 && fit.start.contains(key) && fit.values.contains(key) &&
             fit.iterations > 0),
            "The fit varies only the selected magnetic amplitude, with all scales fixed");
        CHECK_MESSAGE(fit.start.at(key) == doctest::Approx(seed),
                      "The fitted identity names the chosen nonzero amplitude and its start");
        CHECK_MESSAGE(
            inspect(reopened) == published,
            "Fitting an admitted amplitude retains the batch's order rows and slot identities");
    }
    edi::save_project(reopened, (scratch / "after").string());
    auto saved = edi::load_project((scratch / "after").string());
    CHECK_MESSAGE(
        inspect(saved) == published,
        "Saving and reopening the fitted batch keeps every card's order and restriction");
}
}  // namespace

TEST_CASE("The candidate transaction accepts three independently valid staged rows") {
    SUBCASE("Ordinary Add keeps per-card primaries through fit and reopen") {
        batch_with_different_primaries(false);
    }
    SUBCASE("Restricted Add keeps per-card restrictions through fit and reopen") {
        batch_with_different_primaries(true);
    }
    SUBCASE("Restricted Add gives full order only to the no-primary card") {
        batch_with_different_primaries(true, true);
    }
    SUBCASE("A short order choice list refuses before staging any card") {
        const auto input = mixed_batch();
        auto choices = input.choices;
        choices.pop_back();
        CHECK_THROWS_AS_MESSAGE(
            edi::prepare_magnetic_candidates(input.project, input.parent, input.graph, input.cards,
                                             true, true, choices),
            std::invalid_argument, "Every selected card needs one order choice when supplied");
    }
    SUBCASE("An extra order choice refuses before staging any card") {
        const auto input = mixed_batch();
        auto choices = input.choices;
        choices.push_back(0);
        CHECK_THROWS_AS_MESSAGE(
            edi::prepare_magnetic_candidates(input.project, input.parent, input.graph, input.cards,
                                             true, true, choices),
            std::invalid_argument, "The batch must not silently drop an extra order choice");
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

TEST_CASE("Cubic same-star Add offers a singleton and its disjoint primary choice") {
    add_cubic_order(false);
}

TEST_CASE("Cubic Gamma and X Add saves the restricted disjoint primary choice") {
    add_cubic_order(true);
}
