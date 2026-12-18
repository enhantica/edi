// SPDX-License-Identifier: BSD-3-Clause
// A project as a GSAS-II project file, project.gpx.
#pragma once

#include <string>

#include "edi/model.hpp"
#include "json.hpp"

namespace edi {

// The tables taken from GSAS-II itself (data/gsas-ii), shared by the export and the import.
const json::Value& gsas_ii_tables();

// Writes `directory`/project.gpx and returns its path. `fixed` clears every free flag first.
std::string export_gsas_ii_project(const Project& project, const std::string& directory, bool fixed = false);

}  // namespace edi
