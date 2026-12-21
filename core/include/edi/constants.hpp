// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <numbers>

// Pi and the angle factors by name, for code outside edi. edi's own code writes std::numbers::pi, as crysta's
// does (ADR-0148); tools/checks/cpp_portability.py refuses every other spelling.

namespace edi {

inline constexpr double kPi = std::numbers::pi;
inline constexpr double kRadiansPerDegree = std::numbers::pi / 180.0;
inline constexpr double kDegreesPerRadian = 180.0 / std::numbers::pi;

}  // namespace edi
