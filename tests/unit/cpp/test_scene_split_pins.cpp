#include <doctest/doctest.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "edi/structure_scene.hpp"

namespace {
template <class T>
auto col(std::vector<T> v) {
    return std::make_shared<const std::vector<T>>(std::move(v));
}
void same(const edi::Vec3& actual, double x, double y, double z) {
    CHECK_MESSAGE(actual.x == doctest::Approx(x).epsilon(1e-12),
                  "The x component has its closed form");
    CHECK_MESSAGE(actual.y == doctest::Approx(y).epsilon(1e-12),
                  "The y component has its closed form");
    CHECK_MESSAGE(actual.z == doctest::Approx(z).epsilon(1e-12),
                  "The z component has its closed form");
}
// One Ti at the centre of a cube of 10 Angstrom, O at 2 Angstrom along +x, -x, +y, -y, +z, -z.
// `count` keeps the first rows: 7 is the octahedron, 5 is a flat square of four O.
edi::SceneSource octahedron(std::size_t count = 7) {
    std::vector<std::string> ids{"Ti", "O1", "O2", "O3", "O4", "O5", "O6"};
    std::vector<double> x{5, 7, 3, 5, 5, 5, 5}, y{5, 5, 5, 7, 3, 5, 5}, z{5, 5, 5, 5, 5, 7, 3};
    std::vector<double> fx{.5, .7, .3, .5, .5, .5, .5}, fy{.5, .5, .5, .7, .3, .5, .5};
    std::vector<double> fz{.5, .5, .5, .5, .5, .7, .3};
    std::vector<std::int32_t> clusters{1, 2, 3, 4, 5, 6, 7};
    ids.resize(count);
    x.resize(count);
    y.resize(count);
    z.resize(count);
    fx.resize(count);
    fy.resize(count);
    fz.resize(count);
    clusters.resize(count);
    edi::SceneSource s;
    s.current = true;
    for (const std::string& id : ids) {
        s.site_types.emplace_back(id, id == "Ti" ? std::string("Ti") : std::string("O"));
    }
    s.atom_site_id = col(ids);
    s.site_symmetry = col(std::vector<std::string>(count, "1_555"));
    s.cluster_id = col(clusters);
    s.cartn_x = col(x);
    s.cartn_y = col(y);
    s.cartn_z = col(z);
    s.fract_x = col(fx);
    s.fract_y = col(fy);
    s.fract_z = col(fz);
    s.occupancy = col(std::vector<double>(count, 1.0));
    s.cartn_matrix = {10, 0, 0, 0, 10, 0, 0, 0, 10};
    return s;
}
// The same atoms with row 1 (O1) written as a copy by operation 2.
edi::SceneSource with_copy() {
    auto s = octahedron();
    s.site_symmetry =
        col<std::string>({"1_555", "2_555", "1_555", "1_555", "1_555", "1_555", "1_555"});
    return s;
}
}  // namespace

TEST_CASE("An octahedron of six corners has eight faces under every shell rule") {
    for (const double max_distance : {0.0, 2.5}) {
        for (const bool complete : {false, true}) {
            CAPTURE(max_distance);
            CAPTURE(complete);
            edi::SceneOptions options;
            options.polyhedra = true;
            options.polyhedra_centres = {"Ti"};
            options.polyhedra_max_distance = max_distance;
            options.polyhedra_complete = complete;
            const auto scene = edi::present_structure(octahedron(), options);
            REQUIRE_MESSAGE(scene.polyhedra.size() == 1,
                            "Only the Ti atom has four or more O near it");
            CHECK_MESSAGE(scene.polyhedra[0].atom == 0,
                          "The centre is the Ti atom, the first position");
            CHECK_MESSAGE(scene.polyhedra[0].corners.size() == 6, "An octahedron has six corners");
            CHECK_MESSAGE(scene.polyhedra[0].faces.size() == 8, "An octahedron has eight faces");
            CHECK_MESSAGE((scene.polyhedra_centres == std::vector<std::string>{"Ti"}),
                          "The declared centre element is reported");
        }
    }
}

TEST_CASE("With no centre given the six-coordinated cation is the centre, grey when asked") {
    edi::SceneOptions options;
    options.polyhedra = true;
    const auto coloured = edi::present_structure(octahedron(), options);
    REQUIRE_MESSAGE(coloured.polyhedra.size() == 1, "Ti has six O in its first shell");
    CHECK_MESSAGE((coloured.polyhedra_centres == std::vector<std::string>{"Ti"}),
                  "The chosen centre element is reported");
    const edi::Rgb own = coloured.atoms.at(0).parts.at(0).color;
    CHECK_MESSAGE((coloured.polyhedra[0].color.r == own.r &&
                   coloured.polyhedra[0].color.g == own.g &&
                   coloured.polyhedra[0].color.b == own.b),
                  "A polyhedron takes its centre atom's colour");
    // A0A0A0 is not derived: it pins the grey the scene uses today.
    options.polyhedra_grey = true;
    const auto grey = edi::present_structure(octahedron(), options);
    REQUIRE_MESSAGE(grey.polyhedra.size() == 1, "The grey option keeps the polyhedron");
    CHECK_MESSAGE((grey.polyhedra[0].color.r == 0xA0 && grey.polyhedra[0].color.g == 0xA0 &&
                   grey.polyhedra[0].color.b == 0xA0),
                  "The grey option draws it in A0A0A0");
}

TEST_CASE("No polyhedron without four corners in range or with corners in one plane") {
    edi::SceneOptions options;
    options.polyhedra = true;
    options.polyhedra_centres = {"Ti"};
    options.polyhedra_max_distance = 1.5;
    CHECK_MESSAGE(edi::present_structure(octahedron(), options).polyhedra.empty(),
                  "Every O is 2 Angstrom away, beyond the 1.5 Angstrom asked");
    options.polyhedra_max_distance = 2.5;
    CHECK_MESSAGE(edi::present_structure(octahedron(5), options).polyhedra.empty(),
                  "Four O in one plane enclose no volume");
}

TEST_CASE("A site with no identity row has its own image at its written position") {
    auto s = with_copy();
    CHECK_MESSAGE(!edi::present_structure(s, {}).atoms.at(1).asymmetric,
                  "With no written position a copy is not the site's own image");
    s.site_fract = {{"O1", {0.7, 0.5, 0.5}}};
    CHECK_MESSAGE(edi::present_structure(s, {}).atoms.at(1).asymmetric,
                  "The row at the written position is the site's own image");
    s.site_fract = {{"O1", {1.7, 0.5, -0.5}}};
    CHECK_MESSAGE(edi::present_structure(s, {}).atoms.at(1).asymmetric,
                  "A row one lattice translation away is taken when none is at the position");
    s.site_fract = {{"O1", {0.2, 0.5, 0.5}}};
    CHECK_MESSAGE(!edi::present_structure(s, {}).atoms.at(1).asymmetric,
                  "A row half a cell away is not the site's own image");
}

TEST_CASE("Moments follow M = A D^-1 m and narrow with the asymmetric unit") {
    auto s = with_copy();
    // a = (4, 0, 0), b = (1, 10, 0), c = (2, 3, 6), so |a| = 4 and |c| = 7.
    s.cartn_matrix = {4, 1, 2, 0, 10, 3, 0, 0, 6};
    s.moment_site_id = col<std::string>({"Ti", "O1", "Xx"});
    s.moment_symmetry = col<std::string>({"1_555", "2_555", "1_555"});
    s.moment_x = col<double>({2, 0, 1});
    s.moment_y = col<double>({0, 0, 1});
    s.moment_z = col<double>({7, 7, 1});
    edi::SceneOptions options;
    options.moment_scale = 1.5;
    const auto all = edi::present_structure(s, options);
    REQUIRE_MESSAGE(all.moments.size() == 2, "The row of the unknown site Xx is skipped");
    CHECK_MESSAGE(all.moments[0].atom == 0, "The first moment sits on Ti");
    same(all.moments[0].centre, 5, 5, 5);
    same(all.moments[0].vector, 6, 4.5, 9);  // 1.5 * (2 a/4 + 7 c/7) = 1.5 * (4, 3, 6)
    CHECK_MESSAGE(all.moments[1].atom == 1, "The second moment sits on the O1 copy");
    same(all.moments[1].vector, 3, 4.5, 9);  // 1.5 * (7 c/7) = 1.5 * (2, 3, 6)
    options.atoms = edi::AtomSubset::AsymmetricUnit;
    const auto narrowed = edi::present_structure(s, options);
    REQUIRE_MESSAGE(narrowed.moments.size() == 1, "The asymmetric unit drops the copy's moment");
    CHECK_MESSAGE(narrowed.moments[0].atom == 0, "The kept moment is the one on Ti");
    options.atoms = edi::AtomSubset::None;
    CHECK_MESSAGE(edi::present_structure(s, options).moments.size() == 2,
                  "Hiding the atoms keeps the moments");
    options.moments = false;
    CHECK_MESSAGE(edi::present_structure(s, options).moments.empty(),
                  "The moments have their own switch");
}
