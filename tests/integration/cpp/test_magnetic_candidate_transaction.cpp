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

#include "crysta/magnetic_irreps.hpp"
#include "crysta/magnetic_modes.hpp"
#include "crysta/magnetic_subgroups.hpp"
#include "crysta/model.hpp"
#include "edi/edit.hpp"
#include "edi/fittability.hpp"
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
    const std::string group = fallback ? "P n m a" : "P 2 2 2";
    const std::string parent_text = "data_parent\n_edi.schema_version 3\n_space_group.name_h_m '" +
                                    group + "'\n_cell.length_a 6\n_cell.length_b 7" + R"(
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
)" + (fallback ? "Co1 Co d .13 .23 .31 1 .17 Biso\n" : "Co1 Co u .13 .23 .31 1 .17 Biso\n");
    project.structures.replace_at(
        index, std::make_shared<edi::Structure>(edi::structure_from_edi_text(parent_text)));
    const std::vector<std::string> waves = fallback ? std::vector<std::string>{"1/2,0,0"}
                                                    : std::vector<std::string>{"0,0,0", "1/2,0,0"};
    auto graph = edi::magnetic_candidate_graph(*project.structures[index], waves, {"Co1"}, false);
    const auto crystal = crysta::structure_from_edi_text(parent_text);
    std::vector<std::pair<std::string, std::string>> members;
    for (const auto& wave : waves)
        members.emplace_back("k" + std::to_string(members.size() + 1), wave);
    const auto selection = crysta::select_k(crystal.space_group.get(), members);
    const auto signed_graph =
        fallback ? crysta::magnetic_subgroups(crystal, waves.front(), {"Co1"}, false)
                 : crysta::magnetic_subgroups(crystal, selection, {"Co1"}, false);
    const auto irreps = crysta::magnetic_irreps(crystal, signed_graph, {"Co1"});
    REQUIRE_MESSAGE(graph.nodes.size() == signed_graph.classes.size(),
                    "Edi projects every signed subgroup class in the original order");
    const auto primary = [&](std::size_t card, std::size_t choice) {
        const auto& group = signed_graph.classes.at(card);
        REQUIRE_MESSAGE((graph.nodes.at(card).bns == group.number_bns &&
                         graph.nodes.at(card).transform_to_bns == group.transform_to_bns),
                        "The typed alternative belongs to the displayed signed setting");
        std::vector<const crysta::IsotropyEntry*> alternatives;
        for (const auto& entry : irreps.isotropy.at(card))
            if (fallback || entry.member == 0) alternatives.push_back(&entry);
        REQUIRE_MESSAGE(choice < alternatives.size(),
                        "The selected index has a typed alternative in this setting");
        const auto& entry = *alternatives[choice];
        const auto id_for = [&](const std::string& label,
                                const std::vector<std::size_t>& support) {
            if (support.empty() || support.size() == waves.size()) return label;
            std::string ids;
            for (const auto index : support) {
                if (!ids.empty()) ids += ',';
                ids += members.at(index).first;
            }
            return label + '(' + ids + ')';
        };
        if (entry.blocks.empty())
            return PrimaryRows{{id_for(entry.irrep, entry.members), entry.direction}};
        PrimaryRows result;
        std::istringstream directions(entry.direction);
        for (std::size_t block = 0; block < entry.blocks.size(); ++block) {
            std::string direction;
            REQUIRE_MESSAGE(std::getline(directions, direction, '|'),
                            "Every typed primary block has its own direction");
            const auto& label = irreps.irreps.at(entry.blocks[block]).label;
            result.emplace(id_for(label, entry.block_members.at(block)), std::move(direction));
        }
        REQUIRE_MESSAGE(directions.peek() == std::char_traits<char>::eof(),
                        "The typed direction has precisely one entry per block");
        return result;
    };
    std::vector<std::size_t> cards;
    std::vector<PrimaryRows> requested;
    std::vector<std::size_t> choices{1, 0};
    if (fallback) {
        const auto primary_card = std::ranges::find_if(graph.nodes, [](const auto& node) {
            return !node.bns.empty() && !node.isotropy.empty() &&
                   !node.isotropy.front().ends_with("inactive");
        });
        const auto full_order = std::ranges::find_if(graph.nodes, [](const auto& node) {
            return node.bns == "1.3" && node.moment_allowed && node.isotropy.empty();
        });
        REQUIRE_MESSAGE(primary_card != graph.nodes.end(),
                        "The Pnma boundary wave exposes a card with an active primary");
        REQUIRE_MESSAGE(full_order != graph.nodes.end(),
                        "The Pnma wave supplies a moment-allowing BNS 1.3 card without a primary");
        const auto fallback_index = static_cast<std::size_t>(full_order - graph.nodes.begin());
        CHECK_MESSAGE(irreps.isotropy.at(fallback_index).empty(),
                      "The signed translation-only class has no typed primary alternative");
        cards = {static_cast<std::size_t>(primary_card - graph.nodes.begin()),
                 static_cast<std::size_t>(full_order - graph.nodes.begin())};
        choices = {0, 0};
        requested = {primary(cards.front(), 0), {}};
    } else {
        for (std::size_t card = 0; card < graph.nodes.size() && cards.size() < choices.size();
             ++card) {
            const auto& alternatives = graph.nodes[card].isotropy;
            if (alternatives.size() < 2 || alternatives[0].ends_with("inactive") ||
                alternatives[1].ends_with("inactive") || primary(card, 0) == primary(card, 1))
                continue;
            const auto selected = primary(card, choices[cards.size()]);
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
    const auto batch = edi::prepare_magnetic_candidates(
        project, 0, graph, {index}, true, gamma, {choice}, {}, {},
        edi::MagneticParameters::SymmetryModes);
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
        project, input.parent, input.graph, input.cards, true, restricted, input.choices, {}, {},
        edi::MagneticParameters::SymmetryModes);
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
                if (row.action == "primary") actual.emplace(id, row.direction);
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

    // Before: the files' zero counts, which a fit refuses now. After: counts near the calculated pattern.
    reopened.calculate();
    for (const auto& bank : reopened.experiments) {
        std::vector<double> counts = bank->data->intensity_calc.values();
        for (double& count : counts) count = std::round(1.1 * std::abs(count)) + 1.0;
        bank->data->intensity_meas = counts;
    }
    reopened.minimizer_max_iterations = 1;
    for (std::size_t i = 0; i < batch->size(); ++i) {
        const auto active = batch->name(i);
        for (auto& bank : reopened.experiments)
            for (auto& link : bank->linked_structures) {
                link->enabled = link->structure_id.value() == active;
                link->scale.free = false;
            }
        edi::refresh_fittability(reopened);
        const std::string prefix = active + ".iso_magneticmode.";
        const auto slots = edi::named_slots(reopened);
        edi::Parameter* chosen = nullptr;
        std::string id;
        for (const auto& slot : slots) {
            slot.parameter->free = false;
            if (chosen || !slot.unique_name.starts_with(prefix) ||
                !edi::free_refusal(*slot.parameter).empty() ||
                std::abs(slot.parameter->value.get()) < 1e-8)
                continue;
            const auto suffix = slot.unique_name.substr(prefix.size());
            id = suffix.substr(0, suffix.find('.'));
            if (std::ranges::find(published[i].free, id) != published[i].free.end())
                chosen = slot.parameter;
        }
        const bool fit_amplitude = chosen != nullptr;
        if (!fit_amplitude && input.primaries[i].empty()) {
            for (auto& link : reopened.experiments[0]->linked_structures)
                if (link->structure_id.value() == active) chosen = &link->scale;
        }
        REQUIRE_MESSAGE(
            chosen, "The active card exposes a seeded amplitude or a full-order fallback scale");
        REQUIRE_MESSAGE(edi::set_free(*chosen, true),
                        "The admitted amplitude can be freed in the reopened project");
        const double seed = chosen->value.get();
        const auto fit = reopened.fit();
        REQUIRE_MESSAGE((fit.start.size() == 1 && fit.iterations > 0),
                        "Each active card fits exactly one coordinate against the measured bank");
        const auto& key = fit.start.begin()->first;
        if (fit_amplitude)
            CHECK_MESSAGE(key == "structures[" + active + "].iso_magneticmode[" + id + "].value",
                          "The fitted coordinate is the chosen admitted amplitude");
        else
            CHECK_MESSAGE((key.find(active) != std::string::npos && key.ends_with(".scale")),
                          "The fallback fits its own scale without another card's parameter");
        REQUIRE_MESSAGE(fit.values.contains(key), "The fitted coordinate has a published result");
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
                                             true, true, choices, {}, {},
                                             edi::MagneticParameters::SymmetryModes),
            std::invalid_argument, "Every selected card needs one order choice when supplied");
    }
    SUBCASE("An extra order choice refuses before staging any card") {
        const auto input = mixed_batch();
        auto choices = input.choices;
        choices.push_back(0);
        CHECK_THROWS_AS_MESSAGE(
            edi::prepare_magnetic_candidates(input.project, input.parent, input.graph, input.cards,
                                             true, true, choices, {}, {},
                                             edi::MagneticParameters::SymmetryModes),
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
