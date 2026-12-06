// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <span>
#include <string_view>

namespace edi::research::detail {
// A page the build bundles: its catalogue group, its path under the group's root and its text.
struct BundledPage {
    std::string_view group;
    std::string_view file;
    std::string_view text;
};
std::string_view catalog_data();
std::span<const BundledPage> bundled_pages();
}  // namespace edi::research::detail
