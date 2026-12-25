// SPDX-License-Identifier: BSD-3-Clause
#include "edi/duration_text.hpp"

#include <cmath>
#include <format>

namespace edi {

std::string duration_text(double seconds) {
    if (!(seconds > 0.0) || !std::isfinite(seconds)) {
        return "0";
    }
    // From 9.95 up, two significant digits would drop whole seconds (127 as 1.3e2): whole seconds instead.
    return seconds >= 9.95 ? std::format("{:.0f}", seconds) : std::format("{:.2g}", seconds);
}

}  // namespace edi
