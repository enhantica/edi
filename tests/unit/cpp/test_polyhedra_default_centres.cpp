#include "../../fixtures/projects/example_roots.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "edi/io.hpp"
#include "edi/structure_scene.hpp"

namespace {
const std::filesystem::path kRoot = std::filesystem::path(__FILE__).parent_path() / "../../..";

edi::Structure load(const std::filesystem::path& path) {
    std::ifstream input(path);
    REQUIRE_MESSAGE(input.good(),
                    "The published structure fixture must be readable: " << path.string());
    const std::string text{std::istreambuf_iterator<char>(input), {}};
    auto structure = edi::structure_from_edi_text(text);
    structure.current_geometry();
    return structure;
}

edi::Structure fixture(const std::string& name) {
    return load(kRoot / "tests/fixtures/polyhedra_defaults" / name);
}

const std::filesystem::path kHo2BaNiO5 =
    kRoot / EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_ho2banio5-d1b/project/structures/Ho2BaNiO5_14_80.edi";

edi::Structure ho2banio5() { return load(kHo2BaNiO5); }

// Ho2BaNiO5 with one Ni-O pair row appended.
edi::Structure ho2banio5_with_row(const std::string& row) {
    std::ifstream input(kHo2BaNiO5);
    REQUIRE_MESSAGE(input.good(), "The Ho2BaNiO5 structure must be readable");
    std::string text{std::istreambuf_iterator<char>(input), {}};
    text +=
        "\nloop_\n_geom_bond_rule.element_1\n_geom_bond_rule.element_2\n"
        "_geom_bond_rule.min_distance\n_geom_bond_rule.max_distance\n"
        "_geom_bond_rule.enabled\n" +
        row + "\n";
    auto structure = edi::structure_from_edi_text(text);
    structure.current_geometry();
    return structure;
}

edi::StructureScene complete_polyhedra_scene(const edi::SceneSource& source,
                                             edi::SceneOptions options) {
    REQUIRE_MESSAGE(source.current, "The scene reads the structure's current geometry");
    options.polyhedra = true;
    options.polyhedra_complete = true;
    return edi::present_structure(source, options);
}

// Each drawn polyhedron's centre element, with every corner count seen for it.
std::map<std::string, std::set<std::size_t>> centres(const edi::Structure& structure,
                                                     edi::SceneOptions options) {
    const auto scene = complete_polyhedra_scene(edi::capture_scene(structure), options);
    std::map<std::string, std::set<std::size_t>> out;
    for (const auto& polyhedron : scene.polyhedra) {
        const auto& atom = scene.atoms.at(polyhedron.atom);
        out[atom.parts.at(atom.major).element].insert(polyhedron.corners.size());
    }
    return out;
}

std::set<std::string> elements(const std::map<std::string, std::set<std::size_t>>& drawn) {
    std::set<std::string> out;
    for (const auto& [element, corners] : drawn) out.insert(element);
    return out;
}
}  // namespace

TEST_CASE("Ho2BaNiO5 draws only the NiO6 octahedra by default") {
    const auto drawn = centres(ho2banio5(), {});
    CHECK_MESSAGE(drawn.count("Ho") == 0,
                  "Seven-coordinated Ho is drawn as a sphere, not a polyhedron centre");
    CHECK_MESSAGE(drawn.count("Ba") == 0, "Ba is drawn as a sphere, not a polyhedron centre");
    CHECK_MESSAGE(elements(drawn) == std::set<std::string>{"Ni"},
                  "The published Ho2BaNiO5 figures draw NiO6 octahedra and nothing else");
    if (drawn.count("Ni")) {
        CHECK_MESSAGE(drawn.at("Ni") == std::set<std::size_t>{6},
                      "Every Ni polyhedron is an octahedron of six O");
    }
}

TEST_CASE("Zircon draws the SiO4 tetrahedra by default") {
    const auto drawn = centres(fixture("zircon.edi"), {});
    CHECK_MESSAGE(elements(drawn) == std::set<std::string>{"Si"},
                  "A silicate's default polyhedra are its SiO4 tetrahedra");
    if (drawn.count("Si")) {
        CHECK_MESSAGE(drawn.at("Si") == std::set<std::size_t>{4},
                      "Every Si polyhedron is a tetrahedron of four O");
    }
}

TEST_CASE("A cubic perovskite draws BO6 octahedra and leaves the A site as spheres") {
    const auto drawn = centres(fixture("srtio3.edi"), {});
    CHECK_MESSAGE(drawn.count("Sr") == 0, "The perovskite A site is drawn as spheres");
    CHECK_MESSAGE(elements(drawn) == std::set<std::string>{"Ti"},
                  "The perovskite B site is the only centre");
    if (drawn.count("Ti")) {
        CHECK_MESSAGE(drawn.at("Ti") == std::set<std::size_t>{6},
                      "Every TiO6 polyhedron has six O corners");
    }
}

TEST_CASE("Olivine Co2SiO4 draws CoO6 octahedra and SiO4 tetrahedra by default") {
    const auto drawn = centres(load(kRoot / "tests/fixtures/magnetic_pnma/magnetic.edi"), {});
    const std::set<std::string> expected{"Co", "Si"};
    CHECK_MESSAGE(elements(drawn) == expected,
                  "Olivine's default polyhedra are its CoO6 octahedra and SiO4 tetrahedra");
    if (drawn.count("Co")) {
        CHECK_MESSAGE(drawn.at("Co") == std::set<std::size_t>{6},
                      "Both Co sites are octahedra of six O");
    }
    if (drawn.count("Si")) {
        CHECK_MESSAGE(drawn.at("Si") == std::set<std::size_t>{4},
                      "Every Si polyhedron is a tetrahedron of four O");
    }
}

TEST_CASE("With no four- to six-coordinated cation the lowest-coordinated cation is the centre") {
    const auto drawn = centres(fixture("caf2.edi"), {});
    CHECK_MESSAGE(elements(drawn) == std::set<std::string>{"Ca"},
                  "Fluorite has only eight-coordinated Ca, so the fallback picks Ca");
    if (drawn.count("Ca")) {
        CHECK_MESSAGE(drawn.at("Ca") == std::set<std::size_t>{8},
                      "Every Ca polyhedron is a cube of eight F");
    }
}

TEST_CASE("Centre atoms set by the user override the default centres") {
    edi::SceneOptions options;
    options.polyhedra_centres = {"Ho"};
    const auto drawn = centres(ho2banio5(), options);
    CHECK_MESSAGE(elements(drawn) == std::set<std::string>{"Ho"},
                  "An explicit centre list replaces the automatic choice");
    if (drawn.count("Ho")) {
        CHECK_MESSAGE(drawn.at("Ho") == std::set<std::size_t>{7},
                      "Each Ho polyhedron has the seven O the default bond rule bonds to it");
    }
}

TEST_CASE("A Ni-O pair row switched off leaves Ho2BaNiO5 to the lowest-coordinated cation") {
    // Without Ni-O neighbours no cation has four to six: Ho has 7 O, Ba 10.
    const auto drawn = centres(ho2banio5_with_row("Ni O 0 2.3 false"), {});
    CHECK_MESSAGE(elements(drawn) == std::set<std::string>{"Ho"},
                  "The fallback picks Ho, the cation with the fewest neighbours");
    if (drawn.count("Ho")) {
        CHECK_MESSAGE(drawn.at("Ho") == std::set<std::size_t>{7},
                      "Each Ho polyhedron has its seven O at 2.220 to 2.415 Angstrom");
    }
}

TEST_CASE("A Ni-O pair range draws a polyhedron only when its corners enclose volume") {
    const auto full_shell = centres(ho2banio5_with_row("Ni O 1.8 2.3 true"), {});
    REQUIRE_MESSAGE(elements(full_shell) == std::set<std::string>{"Ni"},
                    "The wider range keeps Ni as the only polyhedron centre");
    CHECK_MESSAGE(full_shell.at("Ni") == std::set<std::size_t>{6},
                  "The wider range keeps both axial O and all four equatorial O");

    auto narrow_source = edi::capture_scene(ho2banio5_with_row("Ni O 1.9 2.3 true"));
    const auto equatorial_scene = complete_polyhedra_scene(narrow_source, {});
    CHECK_MESSAGE(equatorial_scene.polyhedra_centres == std::vector<std::string>{"Ni"},
                  "The narrower range keeps Ni as the only automatic centre");
    CHECK_MESSAGE(equatorial_scene.polyhedra.empty(),
                  "The coplanar Ni-O configuration produces no 3D mesh");

    // The published O1_1 and O1_2 positions and their periodic images surround Ni at the origin.
    constexpr double fractional_y = 0.2439;
    constexpr double fractional_z = 0.0748;
    constexpr double y = 5.72995 * fractional_y;
    constexpr double z = 22.5386 * fractional_z;
    constexpr double lift = 0.05;
    constexpr double tolerance = 1e-5;
    auto x = std::make_shared<std::vector<double>>(*narrow_source.cartn_x);
    bool moved = false;
    // Expanded rows can include the same oxygen on both sides of the cell boundary.
    for (std::size_t row = 0; row < x->size(); ++row) {
        const double dx = std::remainder(narrow_source.fract_x->at(row), 1.0);
        const double dy = std::remainder(narrow_source.fract_y->at(row) - fractional_y, 1.0);
        const double dz = std::remainder(narrow_source.fract_z->at(row) - fractional_z, 1.0);
        if (std::hypot(dx, dy, dz) < tolerance) {
            x->at(row) += lift;
            moved = true;
        }
    }
    REQUIRE_MESSAGE(moved, "The authored equatorial oxygen is present before the lift");
    narrow_source.cartn_x = x;

    const auto raised_scene = complete_polyhedra_scene(narrow_source, {});
    CHECK_MESSAGE(raised_scene.polyhedra_centres == std::vector<std::string>{"Ni"},
                  "Lifting the oxygen keeps Ni as the only automatic centre");
    const auto mesh = std::ranges::find_if(raised_scene.polyhedra, [&](const auto& polyhedron) {
        const auto& centre = raised_scene.atoms.at(polyhedron.atom).centre;
        return std::hypot(centre.x, centre.y, centre.z) < tolerance;
    });
    REQUIRE_MESSAGE(mesh != raised_scene.polyhedra.end(),
                    "The Ni at the origin draws a mesh after the lift");
    const auto& atom = raised_scene.atoms.at(mesh->atom);
    CHECK_MESSAGE(atom.parts.at(atom.major).element == "Ni",
                  "The lifted shell is centred on nickel");
    REQUIRE_MESSAGE(mesh->corners.size() == 4,
                    "The narrow range retains exactly four equatorial oxygens");

    const std::array<edi::Vec3, 4> expected{{{lift, y, z}, {0, -y, z}, {0, y, -z}, {0, -y, -z}}};
    for (const auto& oxygen : expected) {
        const auto corner = std::ranges::find_if(mesh->corners, [&](const auto& point) {
            return std::hypot(point.x - oxygen.x, point.y - oxygen.y, point.z - oxygen.z) <
                   tolerance;
        });
        REQUIRE_MESSAGE(corner != mesh->corners.end(),
                        "The shell includes each authored equatorial oxygen position");
        const double distance = std::hypot(corner->x - atom.centre.x, corner->y - atom.centre.y,
                                           corner->z - atom.centre.z);
        const double expected_distance = std::hypot(oxygen.x, oxygen.y, oxygen.z);
        CHECK_MESSAGE(distance == doctest::Approx(expected_distance).epsilon(tolerance),
                      "The retained oxygen is at its authored distance from nickel");
    }
}
