// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <array>
#include <vector>

#include "crysta/broadening_bases.hpp"
#include "edi/io.hpp"

namespace edi {
struct Structure;
struct AtomSite;
namespace detail {
// The native CIF automatic-position matcher, for a genuinely omitted mapped
// declaration. Returns its letter only; the existing completion checks still
// require all supplied coordinates, occupancy and ADPs to remain exact.
std::string inferred_wyckoff_letter(const Structure& structure,const AtomSite& site);
// File import dialects may use a known alternate spelling of one exact setting.
std::optional<SpaceGroupSettingName> unambiguous_space_group_alias(const std::string& name);
std::optional<double> import_atomic_mass(const std::string& type_symbol);
// An engine's broadening form in the structure's native basis, and back (crysta ADR-0144).
crysta::NativeForm native_broadening_form(const Structure& structure, int degree,
                                          const std::vector<crysta::HklTerm>& form);
crysta::NativeForm native_broadening_tensor(const Structure& structure, const std::array<double, 6>& tensor);
std::vector<crysta::HklTerm> engine_broadening_form(const Structure& structure, int degree,
                                                    const std::vector<double>& native);
}  // namespace detail
}  // namespace edi
