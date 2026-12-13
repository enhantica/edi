// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <cmath>

namespace edi::detail {

// WAVE and the PCR setup row state the same spectrum. Check the raw values
// before an equal or disabled second line is folded into a single line.
inline const char* fullprof_wavelength_problem(double first, double second, double ratio) {
    if (!std::isfinite(first) || first <= 0.) return "primary wavelength must be finite and positive";
    if (!std::isfinite(second) || second < 0.) return "second wavelength must be finite and non-negative";
    if (!(ratio >= 0. && ratio <= 1.)) return "wavelength intensity ratio must be in [0, 1]";
    if (ratio > 0. && second == 0.) return "a positive intensity ratio needs a positive second wavelength";
    return nullptr;
}

inline const char* fullprof_wavelength_export_problem(double first, double second, double ratio) {
    if (const char* problem = fullprof_wavelength_problem(first, second, ratio)) return problem;
    if (ratio > 0. && second == first) return "FullProf treats equal wavelengths as one line; the second line is active";
    return nullptr;
}

inline bool fullprof_doublet(double first, double second, double ratio) {
    return ratio > 0. && second != first;
}

}  // namespace edi::detail
