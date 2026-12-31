// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_STRUCTURE_SCENE_HPP
#define EDI_STRUCTURE_SCENE_HPP

#include "edi/bond_rule.hpp"

#include <array>
#include <map>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// ADR-0022: the structure scene — the one description every structure renderer draws (the app's Qt
// Quick 3D view now). crysta computes every position, bond and distance; this file groups the rows
// into atoms, looks up colours and radii, describes the view and builds renderer meshes; scientific positions,
// bonds and distances remain the native engine values.
// `present_structure` is a pure function of its two arguments. Qt-free, and no crysta type.

namespace edi {

struct Structure;

struct Rgb {
    std::uint8_t r = 0, g = 0, b = 0;
};
struct Vec3 {
    double x = 0.0, y = 0.0, z = 0.0;  // Angstrom, crysta's Cartesian frame
};

enum class ColorScheme : std::uint8_t { Jmol, Vesta };
// diffraction-lib's atom_view. Adp draws each site's displacement at `adp_probability`: an ellipsoid for an
// anisotropic site, a sphere for an isotropic one; a ball of the covalent radius where a site has neither.
enum class AtomView : std::uint8_t { Covalent, VanDerWaals, Ionic, Adp };
enum class Projection : std::uint8_t { Orthographic, Perspective };
// The Atoms selector: every atom, one per orbit of the crystal (a magnetic structure's parent) group, one per orbit
// of the magnetic group, the atoms with a moment, or none.
enum class AtomSubset : std::uint8_t { All, AsymmetricUnit, AsymmetricMagnetic, MagneticAtoms, None };
// How the moment arrows are coloured (the owner, 2026-11-03): each in its atom's colour, in that colour
// greyed so arrows stand apart from the atoms while the types stay distinct, or all in one grey.
enum class MomentColours : std::uint8_t { Atom, GreyedAtom, Single };
// Where a moment's arrow sits on its atom (`_structure_view.moment_view`; the owner, 2026-11-03): centred on it, starting
// at its centre, or starting at its surface, so the visible length is proportional to the moment.
enum class MomentView : std::uint8_t { ThroughAtom, FromCentre, FromSurface };

// The element tables: data/elements/element-styles.tsv, embedded in the core at build time. 118 rows,
// H to Og. Parsed once; a malformed row throws std::runtime_error naming it.
struct ElementStyle {
    std::string symbol;
    Rgb jmol;
    std::optional<Rgb> vesta;
    double covalent = 0.0, van_der_waals = 0.0;
    std::optional<double> ionic;
};
const std::vector<ElementStyle>& element_style_table();
// The type symbol's first capital letter and the lower-case letter directly after it, if any: `Co2+` is
// `Co`, `162Dy` is `Dy`, `13C` is `C`. Deuterium is `D` however it is written (`D` or `2H`) and takes
// hydrogen's style. A symbol with no capital letter gives the empty string.
std::string element_of(std::string_view type_symbol);
// The atom a type symbol names as it is written, for what the view shows in words (the legend, an atom's hover text,
// the radius note): the element with any mass number before it and without the charge, so `2H` is `2H`, `D` is `D`,
// `13C` is `13C` and `Co2+` is `Co`. A symbol with no capital letter gives the empty string.
std::string written_atom(std::string_view type_symbol);
// The type symbol with its element letters in element case, as a file in capitals writes them: `CO` is `Co`,
// `SI2+` is `Si2+`; a mass number and a charge stay as written. A symbol that already names an element, or whose
// letters name none in any case, comes back unchanged.
std::string element_case(std::string_view type_symbol);
// Whether the symbol's letters, after any mass number, name an element as written (`Co2+`, `2H`, `D`; not `CO`, `XQ`).
bool names_element(std::string_view type_symbol);
struct ElementColor {
    Rgb color;
    bool known = false;  // the element is in the table
};
struct ElementRadius {
    double radius = 0.0;
    bool substituted = false;  // the model had no value: the covalent radius, or 1.0 for an unknown element
};
// A missing VESTA colour is the Jmol one; an unknown or empty element is (255, 192, 203).
ElementColor element_color(std::string_view element, ColorScheme scheme);
// A missing ionic radius is the covalent one; an unknown or empty element is 1.0 Angstrom.
ElementRadius element_radius(std::string_view element, AtomView view);

// One structure's immutable buffers, captured on the model's owner thread. Plain data, so a renderer or
// a test may build one by hand.
struct SceneSource {
    template <class T>
    using Column = std::shared_ptr<const std::vector<T>>;
    std::string structure_id;
    bool current = false;  // the geometry described the structure when it was captured
    Column<std::string> atom_site_id, site_symmetry;  // `_expanded_atom_site`
    Column<double> fract_x, fract_y, fract_z, cartn_x, cartn_y, cartn_z, occupancy;
    Column<std::int32_t> cluster_id;
    Column<std::int32_t> bond_site_1, bond_site_2;  // `_geom_bond`: 1-based row ids
    Column<double> bond_distance;
    std::array<double, 9> cartn_matrix{};  // `_atom_sites_cartn_transform`, row-major
    std::vector<std::pair<std::string, std::string>> site_types;  // `_atom_site.id`, `.type_symbol`
    // Each site's written fractional coordinates, by `_atom_site.id`: a type IV site reaches its own position through
    // its kept orbit, which need not hold the identity, so its own image is found by position.
    std::vector<std::pair<std::string, std::array<double, 3>>> site_fract;
    // Each site's displacement, by `_atom_site.id`: the isotropic U (Angstrom squared) and, for an anisotropic
    // site, its Cartesian U (row-major, the frame of `cartn_matrix`) at the site's own position.
    struct SiteAdp {
        std::string site_id;
        double u_iso = 0.0;
        std::optional<std::array<double, 9>> u_cartn;
    };
    std::vector<SiteAdp> site_adps;
    // The space group's rotations in fractional coordinates (row-major), by symmetry operation id - 1: an
    // expanded row's `site_symmetry` code `n_klm` names its operation n, which turns the site's tensor onto it.
    std::vector<std::array<int, 9>> operation_rotations;
    // `_expanded_atom_site_moment`: each magnetic row's moment in Bohr magnetons along a, b and c.
    Column<std::string> moment_site_id, moment_symmetry;
    Column<double> moment_x, moment_y, moment_z;
    // The sites that stand for the crystal's asymmetric unit (for a magnetic structure, its parent group's; empty when
    // every listed site does), and the sites that carry a moment.
    std::set<std::string> crystal_sites, magnetic_sites;
    // `_geom_bond_rule`: a pair's rule also decides which of its atoms are in a polyhedron's first shell.
    std::map<ElementPair, BondRule> bond_rules;
};
// Owner thread. Reads the stored geometry only while `structure.geometry_current()` is true, and never
// computes it; otherwise the source has `current` false and no column.
SceneSource capture_scene(const Structure& structure);

struct SceneOptions {
    ColorScheme colors = ColorScheme::Jmol;
    AtomView atom_view = AtomView::Covalent;
    double atom_scale = 0.3;
    double adp_probability = 0.99;  // diffraction-lib's `_structure_style.adp_probability`, in (0, 1)
    AtomSubset atoms = AtomSubset::All;
    bool bonds = true, cell = true, axes = true, labels = false;
    // Coordination polyhedra, as VESTA and Jmol define them: round each centre atom with at least four corner atoms
    // near it, in its colour or grey. The centres and corners are element symbols; no corner given means the usual
    // anions (N, O, F, S, Cl, Se, Br, Te, I). A corner is near within `polyhedra_max_distance` Angstrom, or, at 0, in
    // the centre's first coordination shell: within 1.3 times its nearest centre-corner distance, or a bond rule's
    // range. No centre given means the cations with 4 to 6 such neighbours, or, when none has, the element of the
    // least coordinated cation.
    bool polyhedra = false;
    std::set<std::string> polyhedra_centres, polyhedra_corners;
    double polyhedra_max_distance = 0.0;
    bool polyhedra_grey = false;
    // Inside the cell, a polyhedron's corners are the drawn atoms bonded to its centre; complete, a centre in the cell
    // also takes the corner atoms near it in whichever cell they sit, so its polyhedron is whole.
    bool polyhedra_complete = false;
    bool moments = true;        // `_structure_view.show_moments`
    double moment_scale = 1.0;  // Angstrom of arrow per Bohr magneton (`_structure_view.moment_scale`)
    MomentColours moment_colours = MomentColours::GreyedAtom;  // the app's preference
    MomentView moment_view = MomentView::ThroughAtom;          // `_structure_view.moment_view`
};

struct ScenePart {  // one site at a position
    std::size_t row = 0;  // its `_expanded_atom_site` row, 0-based
    std::string site_id, element;
    double occupancy = 0.0, fraction = 0.0;
    Rgb color;
};
struct SceneAtom {  // one position
    Vec3 centre;
    std::size_t row = 0;
    std::int32_t cluster_id = 0;
    double table_radius = 0.0, radius = 0.0;
    bool radius_substituted = false;
    // In the ADP view, an anisotropic atom's ellipsoid: its semi-axes (Angstrom) along the local x, y and z of
    // `orientation`, a unit quaternion (w, x, y, z). `radius` is then its largest semi-axis.
    bool ellipsoid = false;
    Vec3 semi_axes;
    std::array<double, 4> orientation{1.0, 0.0, 0.0, 0.0};
    std::string label;
    bool asymmetric = false;
    bool drawn = true;
    std::vector<ScenePart> parts;
    std::size_t major = 0;
};
struct SceneBond {
    std::size_t row = 0, atom_1 = 0, atom_2 = 0;
    Vec3 start, end;
    double distance = 0.0;
    Rgb color_1, color_2;
};
struct SceneEdge {
    Vec3 start, end;
};
// One coordination polyhedron: the convex hull of its centre atom's bonded neighbours, its faces as triangles
// wound outwards (a flat face of more than three neighbours as a fan from its first corner).
struct ScenePolyhedron {
    std::size_t atom = 0;  // the centre
    Rgb color;
    std::vector<Vec3> corners;
    std::vector<std::array<std::uint32_t, 3>> faces;
};
struct SceneAxis {
    char letter = 'a';
    Vec3 vector;
    Rgb color;
};
struct SceneLabel {
    std::size_t atom = 0;
    Vec3 anchor;
    std::string text;
};
struct SceneMoment {  // one magnetic atom's moment, centred on it
    std::size_t atom = 0;
    Vec3 centre, vector;  // Angstrom; the vector is the moment times the scale
};
struct SceneLegendEntry {
    std::string element;
    Rgb color;
};
struct SceneFrame {  // diffraction-lib's home view, before any viewport
    Vec3 target;  // the point the home view centres, and the pivot of a rotation
    Vec3 view_direction, view_up;  // unit vectors: towards the viewer; the screen's up
    double half_width = 0.0, half_height = 0.0;  // Angstrom: the fitted extent across and up the screen
    double pad = 0.0;  // Angstrom: the greatest atom radius
};
struct StructureScene {
    bool current = false;
    bool has_copies = false;  // an atom outside the asymmetric unit exists
    std::array<Vec3, 3> cell_basis;
    std::vector<SceneAtom> atoms;
    std::vector<SceneBond> bonds;
    std::vector<SceneEdge> cell_edges;
    std::vector<SceneAxis> axes;
    std::vector<SceneLabel> labels;
    std::vector<SceneMoment> moments;
    std::vector<ScenePolyhedron> polyhedra;
    std::vector<std::string> polyhedra_centres;  // the centre elements used, declared or chosen, sorted
    MomentColours moment_colours = MomentColours::GreyedAtom;  // as the options asked
    MomentView moment_view = MomentView::ThroughAtom;          // as the options asked
    std::vector<SceneLegendEntry> legend;
    std::vector<std::string> substituted_elements;  // written_atom of each, sorted, once each; "" for no element
    SceneFrame frame;
};
StructureScene present_structure(const SceneSource& source, const SceneOptions& options);
// The convex hull of a few points (a coordination shell, up to a few dozen): triangles wound outwards, a flat face of
// more than three points as one fan. Empty when the points do not span a volume.
std::vector<std::array<std::uint32_t, 3>> convex_hull(const std::vector<Vec3>& points);

// The view: an orthographic or a perspective camera, as pure functions.
struct SceneView {
    Vec3 direction, up;
    double magnification = 1.0;
    double pan_x = 0.0, pan_y = 0.0;
    Projection projection = Projection::Orthographic;
    // What stands in the middle: 0 the middle of all that the home view draws, 1 the cell's; between them while a view
    // turns from one to the other.
    double on_cell = 0.0;
};
struct Viewport {
    double width = 0.0, height = 0.0, top_band = 0.0;  // logical pixels; the band kept clear at the top
    double side_band = 0.0;  // logical pixels kept clear at either side, for the legend (the owner, 2026-10-13)
};
struct Projected {
    double x = 0.0, y = 0.0, depth = 0.0;  // pixels, y down; depth towards the viewer, Angstrom
};
SceneView default_view(const StructureScene& scene);
// The fitted half height H of the home view in a viewport (I13): max(half height, half width × height / width), the
// width taken between the side bands.
double fitted_half_height(const SceneFrame& frame, const Viewport& viewport);
SceneView view_along(const StructureScene& scene, int axis);  // 0, 1, 2: a, b, c
// Pixels per Angstrom of the home view. Zero for a viewport with no area.
double fitted_scale(const StructureScene& scene, const Viewport& viewport, Projection projection);
// The point a view turns about and has in the middle.
Vec3 view_target(const StructureScene& scene, const SceneView& view);
// A point behind the perspective camera has NaN x and y.
Projected project(const StructureScene& scene, const SceneView& view, const Viewport& viewport, const Vec3& point);
SceneView rotated(const SceneView& view, double dx, double dy);  // a drag, in pixels
SceneView zoomed(const StructureScene& scene, const SceneView& view, const Viewport& viewport, double x, double y,
                 int angle_delta);
SceneView panned(const SceneView& view, double dx, double dy);

// What an instancing table holds, in bulk: one entry per drawn mesh, in the scene's own units.
struct SceneInstance {
    Vec3 position, scale;
    std::array<double, 4> rotation{1.0, 0.0, 0.0, 0.0};  // a unit quaternion: w, x, y, z
    Rgb color;
    std::size_t atom = 0;  // a sphere's atom; unused otherwise
};
struct SceneArrow {  // one arrow of the triad, sized for the viewport
    char letter = 'a';
    Rgb color;
    Vec3 origin, direction;
    double shaft_length = 0.0, shaft_radius = 0.0, head_length = 0.0, head_radius = 0.0;
    Vec3 letter_anchor;
};
struct SceneDrawing {  // everything a renderer places, in scene units
    double fitted_half_height = 0.0;  // the fitted half height H for the viewport it was prepared for
    std::vector<SceneInstance> spheres, cylinders;  // cylinders: half-bonds, then cell edges
    std::vector<std::size_t> shared;  // the drawn shared sites: shared[k] is the atom whose mesh ordinal is k
    std::vector<SceneArrow> triad;
    std::vector<SceneArrow> moments;  // one per drawn magnetic atom, placed in the scene
};
// The unit sphere has radius 1; the unit cylinder has radius 1 and length 1 along +y, centred.
SceneDrawing scene_drawing(const StructureScene& scene, const Viewport& viewport);
// Shared-site sphere wedges, first implemented by the Qt SharedSiteGeometry renderer. Both Qt and offline HTML
// consume this one tessellation policy; only their original arithmetic/storage conventions differ.
enum class SharedSiteMeshProfile : std::uint8_t { QtFloat, Three160 };
struct SharedSiteBasis { Vec3 axis, up, right; };
struct SharedSiteVertex {
    Vec3 position, normal, color;  // linear RGB; renderer casts only at its original vertex-buffer boundary
    double site = 0.0;            // original Qt pick coordinate: mesh ordinal + 0.5
};
struct SharedSiteMesh {
    std::vector<SharedSiteVertex> vertices;
    std::vector<std::uint32_t> indices;
    Vec3 low, high;
};
// THREE's original double normalization; Qt supplies its actual QVector3D-normalized float basis instead.
SharedSiteBasis shared_site_browser_basis(const StructureScene& scene);
SharedSiteMesh shared_site_mesh(const StructureScene& scene, std::span<const std::size_t> sites, int segments,
                               int rings, SharedSiteMeshProfile profile, const SharedSiteBasis& basis);

// The atom's label; per part its element and occupancy; its fractional coordinates and symmetry code as
// crysta gave them. Empty for an atom the scene does not have.
std::string hover_text(const SceneSource& source, const StructureScene& scene, std::size_t atom);

// One row of the style table: what a renderer needs beyond the scene, light and dark. A colour row has
// `light` and `dark` (`#RRGGBB`); a dimension row has `value` (Angstrom, or a share of the fitted half
// height where its key says so).
struct SceneStyle {
    std::string key, light, dark;
    double value = 0.0;
};
const std::vector<SceneStyle>& structure_style_table();

}  // namespace edi

#endif  // EDI_STRUCTURE_SCENE_HPP
