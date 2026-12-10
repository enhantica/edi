#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

#include "edi/edit.hpp"
#include "edi/io.hpp"
#include "edi/magnetic_cell.hpp"
#include "edi/model.hpp"

TEST_CASE("Magnetic Add can keep the subgroup when its irreps were refused") {
    const auto source = std::filesystem::path(__FILE__).parent_path() /
                        "../../fixtures/magnetic_type_iv/gui/find-k-gamma";
    auto project = edi::load_project(source.string());
    const auto parent = std::find_if(project.structures.begin(), project.structures.end(), [](const auto& row) {
        return row->name.value() == "parent";
    });
    REQUIRE_MESSAGE(parent != project.structures.end(),
                    "The independent measured Pnma project contains its cobalt parent");
    const auto parent_index = static_cast<std::size_t>(parent - project.structures.begin());
    auto graph = edi::magnetic_candidate_graph(**parent, std::vector<std::string>{"0,0,0"}, {"Co1"}, false, false);
    const auto node = std::find_if(graph.nodes.begin(), graph.nodes.end(), [](const auto& candidate) {
        return candidate.moment_allowed && !candidate.bns.empty();
    });
    REQUIRE_MESSAGE(node != graph.nodes.end(), "The real subgroup search must produce an admissible magnetic group");
    const std::vector<std::size_t> selection{static_cast<std::size_t>(node - graph.nodes.begin())};

    // Supply the result of a failed irrep calculation at the graph boundary. Keep the real
    // subgroup, site constraints and measured data so the following Add still exercises Crysta.
    const std::string refusal = "the independent irrep calculation did not converge";
    graph.irreps_found = true;
    graph.isotropy_refusal = refusal;
    const auto count = project.structures.size();
    CHECK_THROWS_WITH_AS_MESSAGE(
        edi::prepare_magnetic_candidates(project, parent_index, graph, selection, true, false,
                                        {}, {}, {}, edi::MagneticParameters::SymmetryModes),
        ("symmetry modes are not available here: " + refusal).c_str(), std::invalid_argument,
        "An irrep refusal must block explicit Symmetry modes and report its reason");
    REQUIRE_MESSAGE(project.structures.size() == count, "A refused mode request does not add a structure");

    const auto prepared = edi::prepare_magnetic_candidates(project, parent_index, graph, selection, true);
    edi::Edit::add_magnetic_candidates(project, prepared)();
    REQUIRE_MESSAGE(project.structures.size() == count + 1,
                    "Default Moments must add the selected candidate even after the irrep refusal");
    const auto& child = *project.structures.back();
    CHECK_MESSAGE(child.mode_families.empty(), "The added child must remain atom-based");
    CHECK_MESSAGE(std::any_of(child.atom_site_moment.begin(), child.atom_site_moment.end(), [](const auto& moment) {
                      return std::abs(moment->crystalaxis_x.value()) + std::abs(moment->crystalaxis_y.value()) +
                                 std::abs(moment->crystalaxis_z.value()) >
                             1.0;
                  }),
                  "The child must retain a real nonzero magnetic moment with no irrep data");
}
