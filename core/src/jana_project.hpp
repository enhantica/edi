// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_JANA_PROJECT_HPP
#define EDI_JANA_PROJECT_HPP

#include <string>

#include "edi/io.hpp"

namespace edi::detail {
// A Jana2006 or Jana2020 powder job (.m50, .m40, .m41 and .m90 with one stem) as a project (ADR-0142).
Project import_jana_project(const std::string& path, const WarningSink& on_warning = {});
}  // namespace edi::detail

#endif
