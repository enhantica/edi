// SPDX-License-Identifier: BSD-3-Clause
// The two conversions MAUD's import and export share, as MAUD 3.06 calculates them (ADR-0142, ADR-0146).
#pragma once

#include <numbers>

namespace edi::maud {

// MAUD's incident intensity × phase scale × quantity for an EasyDiffraction scale of 1. MAUD divides by V², and its
// Bragg-Brentano factor (1 + cos²2θm cos²2θ)/(sin²θ cos θ) is four times EasyDiffraction's: neither its polarisation
// nor its Lorentz factor holds a ½.
inline double scale_factor(double cell_volume) { return cell_volume * cell_volume / 4.; }

// The Delft crystallite size D in Å and the Lorentzian 1/cos θ full width L in degrees that belong together:
// D L = 2λ·180/π^1.5. D gives the integral breadth λ/(D cos θ), which MAUD turns into a half width with √π.
inline double size_times_width(double wavelength) {
    return 2. * wavelength * 180. * std::numbers::inv_pi * std::numbers::inv_sqrtpi;
}
inline double size_from_width(double wavelength, double width) { return size_times_width(wavelength) / width; }
inline double width_from_size(double wavelength, double size) { return size_times_width(wavelength) / size; }

}  // namespace edi::maud
