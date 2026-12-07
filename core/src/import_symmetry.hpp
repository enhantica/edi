// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <array>
#include <vector>

#include "edi/io.hpp"

// crysta's broadening forms, declared only: crysta's model headers name a member `slots`, which the app's Qt
// sources (they include this header) read as a keyword. The core sources that call these include
// crysta/broadening_bases.hpp themselves.
namespace crysta {
struct HklTerm;
struct NativeForm;
}  // namespace crysta

namespace edi {
struct Structure;
struct AtomSite;
struct SampleBroadening;
namespace detail {
// The native CIF automatic-position matcher, for a genuinely omitted mapped
// declaration. Returns its letter only; the existing completion checks still
// require all supplied coordinates, occupancy and ADPs to remain exact.
std::string inferred_wyckoff_letter(const Structure& structure,const AtomSite& site);
// File import dialects may use a known alternate spelling of one exact setting.
std::optional<SpaceGroupSettingName> unambiguous_space_group_alias(const std::string& name);
std::optional<double> import_atomic_mass(const std::string& type_symbol);
// An engine's broadening form in the structure's native basis, and back (ADR-0129).
crysta::NativeForm native_broadening_form(const Structure& structure, int degree,
                                          const std::vector<crysta::HklTerm>& form);
crysta::NativeForm native_broadening_tensor(const Structure& structure, const std::array<double, 6>& tensor);
// crysta's name of the structure's Laue class ("mmm", "m-3m", ...).
std::string laue_class_name_of(const Structure& structure);
// The turn about b from FullProf's monoclinic size-harmonic frame to the phase's (crysta::fullprof_harmonic_turn).
double fullprof_harmonic_turn(const Structure& structure);
// The size coefficient labels the structure's class gives `row`'s size model.
std::vector<std::string> sample_broadening_size_labels(const Structure& structure, const SampleBroadening& row);
std::vector<crysta::HklTerm> engine_broadening_form(const Structure& structure, int degree,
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
std::vector<double> monomial_vector(int degree, const std::vector<crysta::HklTerm>& form);
}  // namespace detail
}  // namespace edi
