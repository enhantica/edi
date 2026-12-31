// SPDX-License-Identifier: BSD-3-Clause
// A project as a TOPAS job: project.inp, with the points of each pattern in an .xye file beside it.
#pragma once

#include <string>

#include "edi/model.hpp"

namespace edi {

std::string export_topas_project(const Project& project, const std::string& directory, bool fixed = false);

}  // namespace edi
