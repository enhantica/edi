// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <numbers>

// Pi and the degree/radian factors, spelled one way in edi (crysta's include/crysta/constants.hpp
// is the model): the C library's pi macro is missing on Windows, and an arc cosine of -1 hides
// what it means. tools/ci/lint.sh refuses both spellings.

namespace edi {

inline constexpr double kPi = std::numbers::pi;
inline constexpr double kRadiansPerDegree = kPi / 180.0;
inline constexpr double kDegreesPerRadian = 180.0 / kPi;

}  // namespace edi
