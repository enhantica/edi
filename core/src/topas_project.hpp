// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_TOPAS_PROJECT_HPP
#define EDI_TOPAS_PROJECT_HPP

#include <string>

#include "edi/io.hpp"

namespace edi::detail {
// A TOPAS input file as a project (ADR-0139), for the project importers.
Project import_topas_project(const std::string& path, const WarningSink& on_warning = {});
}  // namespace edi::detail

#endif
