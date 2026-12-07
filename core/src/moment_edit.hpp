// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_MOMENT_EDIT_HPP
#define EDI_MOMENT_EDIT_HPP

#include <utility>
#include <vector>

namespace edi {
struct Parameter;
class Project;

namespace detail {
// Checks the saved mode bases reached by a batch of value writes (ADR-0078).
void check_mode_value_writes(Project& project, const std::vector<std::pair<Parameter*, double>>& writes);
}  // namespace detail
}  // namespace edi

#endif  // EDI_MOMENT_EDIT_HPP
