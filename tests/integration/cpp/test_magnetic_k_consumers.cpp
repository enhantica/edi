#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>

#include "../../fixtures/magnetic_type_iv/k_consumers.hpp"
#include "edi/io.hpp"
#include "edi/magnetic_cell.hpp"
#include "edi/symmetry.hpp"

namespace {
enum class Route { Typed, Preset, Native, KOnly, Cif, Setter, PreviewAdd };

void exercise(Route route, const k_consumers::Witness& w) {
    const auto check = [&](const edi::Structure& structure) {
        const auto& vectors = structure.magnetic->propagation_vectors;
        REQUIRE_MESSAGE(vectors.size() == 1, "The Edi structure exposes one exact vector row");
        k_consumers::check_written(vectors.front().second, w);
    };

    if (route == Route::Native || route == Route::KOnly || route == Route::Cif) {
        const bool cif = route == Route::Cif;
        check(edi::structure_from_edi_text(
            k_consumers::file(w, cif, route != Route::KOnly, w.written),
            cif ? "shared-k.mcif" : "shared-k.edi"));
        return;
    }
    if (route == Route::Setter) {
        auto model = edi::structure_from_edi_text(k_consumers::file(w, false, true, ""));
        edi::set_propagation_vectors(model, {{"q", w.written}});
        check(model);
        return;
    }

    auto parent = edi::structure_from_edi_text(k_consumers::file(w, false, false, ""));
    std::string choice = w.written;
    if (route == Route::Preset) {
        const auto presets = edi::magnetic_presets(parent);
        const auto found = std::find_if(presets.begin(), presets.end(),
                                        [&](const auto& preset) { return preset.k == w.exact; });
        if (w.exact != "1/2,0,0") {
            CHECK_MESSAGE(found == presets.end(),
                          "The generated list excludes vectors outside its special points");
            return;
        }
        REQUIRE_MESSAGE(found != presets.end(), "The half-wave appears as a selectable preset");
        CHECK_MESSAGE(found->cell == "2a,b,c",
                      "The preset label reports the independently established half-wave cell");
        choice = found->k;
    }
    const auto graph = edi::magnetic_candidate_graph(parent, choice, {"Co1"}, true);
    CHECK_MESSAGE(graph.parent_cells == w.period,
                  "Typed or preset graph selection publishes the independently counted cell");
    if (route != Route::PreviewAdd) return;

    REQUIRE_MESSAGE(!graph.nodes.empty(), "The admitted graph offers a real candidate");
    const auto summary = edi::magnetic_candidate_moments(graph, 0);
    CHECK_MESSAGE(!summary.empty(), "The card preview computes its moment description");
    auto project = edi::empty_project("shared_k_parent", "");
    project.structures.push_back(std::make_shared<edi::Structure>(parent));
    const auto prepared = edi::prepare_magnetic_candidates(project, 0, graph, {0}, true);
    REQUIRE_MESSAGE(prepared->size() == 1, "Add prepares the actual selected candidate");
    check(*prepared->children().front());
}
}  // namespace

TEST_CASE("Edi propagation consumers obey the same exact k admission table") {
    const std::pair<const char*, Route> routes[] = {
        {"typed graph", Route::Typed},
        {"preset label and selection", Route::Preset},
        {"native magnetic load", Route::Native},
        {"native k-only load", Route::KOnly},
        {"CIF load", Route::Cif},
        {"C++ editor setter", Route::Setter},
        {"card preview and Add", Route::PreviewAdd},
    };
    for (const auto& w : k_consumers::cases()) {
        CAPTURE(w.name);
        for (const auto& [name, route] : routes) {
            CAPTURE(std::string(name));
            const bool graph =
                route == Route::Typed || route == Route::Preset || route == Route::PreviewAdd;
            if (graph && (w.routes == "file" || w.routes == "centred")) continue;
            if (route == Route::Preset) {
                CHECK_NOTHROW_MESSAGE(exercise(route, w), "Preset choices reach the same graph");
            } else if (!w.admitted) {
                CHECK_THROWS_WITH_AS_MESSAGE(
                    exercise(route, w), doctest::Contains(k_consumers::denominator_diagnostic),
                    std::exception, "This Edi entrance refuses the same oversized denominator");
            } else {
                CHECK_NOTHROW_MESSAGE(exercise(route, w),
                                      "The Edi entrance accepts the exact admitted wave");
            }
        }
    }
}

TEST_CASE("The published coupled magnetic mode names both arms") {
    const auto source = std::filesystem::path(__FILE__).parent_path() /
                        "../../fixtures/magnetic_k_set/published_same_star/2.42_LaSrFeO4.mcif";
    const auto structure = edi::load_structure_file(source.string());
    const auto modes = edi::symmetry_modes(structure);
    // MAGNDATA 2.42's signed domain couples the two in-plane Fe components.
    REQUIRE_MESSAGE(modes.size() == 1, "The published signed domain has one coupled Fe mode");
    CHECK_MESSAGE(modes[0].k == "1/2,1/2,0 + 1/2,-1/2,0",
                  "The mode role joins both written propagation arms with a plus sign");
}

TEST_CASE("Deposited magnetic children match their complete Crystal parents") {
    const auto files = std::filesystem::path(__FILE__).parent_path() /
                       "../../fixtures/magnetic_k_set/published_same_star";
    const auto la = edi::load_structure_file((files / "2.42_LaSrFeO4.mcif").string());
    const auto la_parent = edi::load_structure_file((files / "2.42_LaSrFeO4_parent.cif").string());
    CHECK_MESSAGE(edi::magnetic_child_matches_parent(la, la_parent),
                  "The transformed LaSrFeO4 child has the same occupied sites as its parent");

    const auto ho = edi::load_structure_file((files / "parents/honio3.mcif").string());
    const auto ho_parent =
        edi::load_structure_file((files / "parents/honio3-parent.cif").string());
    CHECK_MESSAGE(edi::magnetic_child_matches_parent(ho, ho_parent),
                  "The published HoNiO3 child matches its nonstandard monoclinic parent");
}

TEST_CASE("An equal metric and chemistry cannot substitute another iron orbit") {
    const auto files = std::filesystem::path(__FILE__).parent_path() /
                       "../../fixtures/magnetic_k_set/published_same_star";
    const auto child = edi::load_structure_file((files / "2.42_LaSrFeO4.mcif").string());
    const auto decoy = edi::load_structure_file((files / "parents/lasr-decoy.cif").string());
    CHECK_MESSAGE(!edi::magnetic_child_matches_parent(child, decoy),
                  "The child excludes the Crystal with Fe at 2b instead of 2a");
}

TEST_CASE("Magnetic parent matching counts retained images at a special position") {
    const auto files = std::filesystem::path(__FILE__).parent_path() /
                       "../../fixtures/magnetic_k_set/published_same_star/parents";
    const auto load = [&](const char* name) {
        return edi::load_structure_file((files / name).string());
    };
    const auto parent = load("orbit_parent.edi");
    const auto special = load("orbit_special.edi");
    // Inversion and the half-cell translation give two images only for the true special site.
    CHECK_MESSAGE(edi::magnetic_child_matches_parent(special, parent),
                  "The true inversion-centre orbit maps to the special Crystal parent");
    for (const char* name : {"orbit_coincident.edi", "orbit_close.edi"}) {
        CAPTURE(std::string(name));
        const auto general = load(name);
        REQUIRE_MESSAGE(general.atom_sites[0]->signed_site_symmetry.value() == "x,y,z,+1",
                        "The fitted general site retains its authored identity stabiliser");
        CHECK_MESSAGE(!edi::magnetic_child_matches_parent(general, parent),
                      "Four admitted images cannot be substituted for two special images");
    }
}

TEST_CASE("Magnetic parent matching folds body centring in a primitive child basis") {
    const auto files = std::filesystem::path(__FILE__).parent_path() /
                       "../../fixtures/magnetic_k_set/published_same_star/parents";
    const auto parent = edi::load_structure_file((files / "primitive_parent.edi").string());
    const auto child = edi::load_structure_file((files / "primitive_child.edi").string());
    CHECK_MESSAGE(edi::magnetic_child_matches_parent(child, parent),
                  "Two conventional origin images fold to the one primitive image");
}

TEST_CASE("Edi relation compilation distinguishes held and free magnetic IDs") {
    const auto path = std::filesystem::path(__FILE__).parent_path() /
                      "../../fixtures/magnetic_k_set/partial/pure.edi";
    std::ifstream input(path);
    REQUIRE_MESSAGE(input.good(), "The closed-form partial magnetic structure is readable");
    const auto partial = edi::structure_from_edi_text({std::istreambuf_iterator<char>(input), {}});
    for (const std::string expression : {"candidate = 1.3", "neighbour = candidate"}) {
        for (const int column : {2, 3, 13}) {
            CAPTURE(expression);
            CAPTURE(column);
            auto model = edi::empty_project("partial_relations", "");
            model.structures.push_back(std::make_shared<edi::Structure>(partial));
            auto candidate = std::make_shared<edi::ParameterAlias>();
            candidate->id = "candidate";
            candidate->parameter_unique_name =
                "partial.iso_magneticmode." + std::to_string(column) + ".value";
            model.aliases.push_back(candidate);
            auto neighbour = std::make_shared<edi::ParameterAlias>();
            neighbour->id = "neighbour";
            neighbour->parameter_unique_name = "partial.cell.length_a";
            model.aliases.push_back(neighbour);
            auto relation = std::make_shared<edi::ParameterConstraint>();
            relation->id = "relation";
            relation->expression = expression;
            model.constraints.push_back(relation);
            const auto problems = edi::relation_problems(model);
            if (column == 3)
                CHECK_MESSAGE(problems.empty(),
                              "The adjacent pure column compiles as source or target");
            else {
                const std::string expected =
                    column == 2 ? "selection_held_binding" : "selection_binding_unknown";
                CHECK_MESSAGE(
                    std::ranges::any_of(problems,
                                        [&](const std::string& problem) {
                                            return problem.find(expected) != std::string::npos;
                                        }),
                    "The rejected source or target reports held or unknown magnetic identity");
            }
        }
    }
}
