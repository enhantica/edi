// SPDX-License-Identifier: BSD-3-Clause
// A project as a Jana2020 powder job: project.m40, .m41, .m50 and .m90.
#pragma once

#include <string>

#include "edi/model.hpp"

namespace edi {

std::string export_jana_project(const Project& project, const std::string& directory, bool fixed = false);

}  // namespace edi
