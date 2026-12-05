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
// An engine's broadening form in the structure's native basis, and back (crysta ADR-0144).
crysta::NativeForm native_broadening_form(const Structure& structure, int degree,
                                          const std::vector<crysta::HklTerm>& form);
crysta::NativeForm native_broadening_tensor(const Structure& structure, const std::array<double, 6>& tensor);
// crysta's name of the structure's Laue class ("mmm", "m-3m", ...).
std::string laue_class_name_of(const Structure& structure);
// The size coefficient labels the structure's class gives `row`'s size model.
std::vector<std::string> sample_broadening_size_labels(const Structure& structure, const SampleBroadening& row);
std::vector<crysta::HklTerm> engine_broadening_form(const Structure& structure, int degree,
                                                    const std::vector<double>& native);
}  // namespace detail
}  // namespace edi
