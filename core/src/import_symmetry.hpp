// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <array>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "edi/io.hpp"

namespace edi {
struct Structure;
struct AtomSite;
struct SampleBroadening;
namespace detail {
// The native CIF automatic-position matcher, for a genuinely omitted mapped
// declaration. Returns its letter only; the existing completion checks still
// require all supplied coordinates, occupancy and ADPs to remain exact.
std::string inferred_wyckoff_letter(const Structure& structure,const AtomSite& site);
// The value of a placed site that moves with one value of its file: placed = factor * file + a
// constant.
struct CarriedAxis {
    std::size_t axis = 0;
    double factor = 1.;
};
// How the point of a file was brought to the image that its position's constraints describe: the
// operation, and for each coordinate and moment component of the file the placed one that moves
// with it. A coordinate that follows another one in the file has none when the placed point holds
// no such follower.
struct SiteTurn {
    std::array<int, 9> rotation{1, 0, 0, 0, 1, 0, 0, 0, 1};
    std::array<double, 3> translation{};
    std::array<std::optional<CarriedAxis>, 3> axes{CarriedAxis{0, 1.}, CarriedAxis{1, 1.},
                                                   CarriedAxis{2, 1.}};
    std::array<std::optional<CarriedAxis>, 3> moment_axes{CarriedAxis{0, 1.}, CarriedAxis{1, 1.},
                                                          CarriedAxis{2, 1.}};
    bool moved = false;
};
// Those of a structure by site id, for an import that ties values once the project holds them.
using SiteTurns = std::map<std::string, SiteTurn>;
// Puts an imported site on its Wyckoff position, as the FullProf import does: the letter, and the
// image of the point that the letter's constraints describe. Refinement flags, uncertainties and
// the site's anisotropic tensor turn with the point. A point that fits as given is kept.
SiteTurn place_on_wyckoff_position(Structure& structure, AtomSite& site);
// The moment of a site after its turn: the operation's determinant and time reversal change its
// sign. The structure holds its magnetic operations.
std::array<double, 3> turned_moment(const Structure& structure, const SiteTurn& turn,
                                    const std::array<double, 3>& moment);
// The tensor component (11, 22, 33, 12, 13, 23) that one component of the file becomes, none when
// it goes into a sum.
std::optional<CarriedAxis> carried_tensor_component(const SiteTurn& turn, std::size_t component);
// A file's value found again by its field (`x`, `y` or `z`) and held as factor * value + offset,
// after the turn. A coordinate with no counterpart gets a name that no parameter has.
void carry_coordinate(const SiteTurn& turn, const AtomSite& placed, double value,
                      std::string& field, double& factor, double& offset);
// File import dialects may use a known alternate spelling of one exact setting.
std::optional<SpaceGroupSettingName> unambiguous_space_group_alias(const std::string& name);
std::optional<double> import_atomic_mass(const std::string& type_symbol);
// A polynomial term and the engine's projection into the phase's native basis (ADR-0129).
struct HklTerm {
    std::array<int, 3> powers{};
    double coefficient = 0.0;
};
struct NativeForm {
    std::vector<std::string> labels;
    std::vector<double> coefficients;
    bool invariant = false;
    std::string laue_class;
    std::string outside;
    std::array<int, 3> reflection{};
    std::array<int, 3> equivalent{};
};
std::array<double, 2> isotropic_size_terms(double size, double mixing, bool tof, double difc, double wavelength);
std::array<double, 2> isotropic_strain_terms(double strain, double mixing, bool tof, double difc);
double peak_window_core(double cutoff);
NativeForm native_broadening_form(const Structure& structure, int degree,
                                          const std::vector<HklTerm>& form);
NativeForm native_broadening_tensor(const Structure& structure, const std::array<double, 6>& tensor);
// crysta's name of the structure's Laue class ("mmm", "m-3m", ...).
std::string laue_class_name_of(const Structure& structure);
// The turn about b from FullProf's monoclinic size-harmonic frame to the phase's (crysta::fullprof_harmonic_turn).
double fullprof_harmonic_turn(const Structure& structure);
// The size coefficient labels the structure's class gives `row`'s size model.
std::vector<std::string> sample_broadening_size_labels(const Structure& structure, const SampleBroadening& row);
std::vector<HklTerm> engine_broadening_form(const Structure& structure, int degree,
                                                    const std::vector<double>& native);
// The general ellipsoid's native basis tensors, in label order.
std::vector<std::array<double, 6>> native_broadening_tensor_basis(const Structure& structure);
// Which native coefficients a fit frees so that it varies what the source program's fit varied: each source term and
// each native coefficient as a vector in one space, and the source's refinement flags. A native coefficient is free
// when the source's free directions reach it whole. A free source direction's part the class keeps must be one those
// coefficients vary, else the source's fit cannot be repeated and the import refuses naming it (`refuse` gets its
// index and does not return); its part the class forbids stays at zero, as the class holds it.
struct NativeFree {
    std::vector<bool> free;                    // per native coefficient
    std::vector<std::vector<double>> weights;  // per source direction, its kept part over the native coefficients
};
NativeFree native_free_set(const std::vector<std::vector<double>>& source, const std::vector<bool>& free,
                                  const std::vector<std::vector<double>>& native,
                                  const std::function<void(std::size_t)>& refuse);
// A form as a vector over its monomials, h^i k^j l^m with i + j + m = degree, in a fixed order.
std::vector<double> monomial_vector(int degree, const std::vector<HklTerm>& form);
// One monomial's label, as NativeForm::outside names it.
std::string monomial_label(const std::array<int, 3>& powers, int degree);
}  // namespace detail
}  // namespace edi
