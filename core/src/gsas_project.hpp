// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <array>
#include <optional>
#include <set>
#include <string>

#include "edi/io.hpp"

namespace crysta {
class SpaceGroup;
}

namespace edi {

Project load_gsas_project(const std::string& path, const WarningSink& on_warning = {});

namespace detail {
// A symmetry operation as its rotation, row by row, and its translation in 24ths of the cell, so that a set of them
// compares two lists of operations whatever their order and spelling. Nothing for another translation.
using SymmetryRow = std::array<int, 12>;
std::optional<SymmetryRow> symmetry_row(const std::array<int, 9>& rotation, const std::array<double, 3>& translation);
std::set<SymmetryRow> symmetry_rows(const crysta::SpaceGroup& group);
// GSAS's project file, .EXP (ADR-0144).
Project import_gsas_exp_project(const std::string& path, const WarningSink& on_warning = {});
// An atom type as GSAS and GSAS-II write a charge (`Ca+2`), spelled as edi does (`Ca2+`).
std::string gsas_ion_symbol(const std::string& type);
// A phase's scale in edi's units from GSAS's histogram scale and phase fraction: over the cell volume, and over 100
// at constant wavelength, where GSAS's steps are centidegrees (ADR-0097).
double gsas_phase_scale(double histogram, double phase, const Structure& structure, bool tof);
}  // namespace detail
}  // namespace edi
