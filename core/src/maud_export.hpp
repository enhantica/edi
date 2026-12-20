// SPDX-License-Identifier: BSD-3-Clause
// A project as a MAUD analysis: project.par, with the pattern's points inside.
#pragma once

#include <string>

#include "edi/model.hpp"

namespace edi {

std::string export_maud_project(const Project& project, const std::string& directory, bool fixed = false);

}  // namespace edi
