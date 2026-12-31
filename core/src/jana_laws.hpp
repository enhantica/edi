// SPDX-License-Identifier: BSD-3-Clause
// Jana's background series, shared by its import and export (ADR-0142, ADR-0146).
#pragma once

#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

namespace edi::jana {

// Jana's background is a series of √((2n+1)/2) Pₙ, Legendre polynomials orthonormal on [-1, +1], over the measured range.
// Each as a Chebyshev series on the same range: row n holds the coefficients of T₀ … Tₙ.
inline std::vector<std::vector<double>> legendre_in_chebyshev(std::size_t terms) {
    std::vector<std::vector<double>> rows;
    for (std::size_t n = 0; n < terms; ++n) {
        std::vector<double> row(n + 1, 0.);
        if (n == 0) {
            row[0] = 1.;
        } else {
            // n Pₙ = (2n − 1) x Pₙ₋₁ − (n − 1) Pₙ₋₂, with x T₀ = T₁ and x Tⱼ = (Tⱼ₊₁ + Tⱼ₋₁)/2.
            const auto degree = static_cast<double>(n);
            const auto& last = rows[n - 1];
            for (std::size_t j = 0; j < n; ++j) {
                const double part = (2. * degree - 1.) * last[j] / degree;
                if (j == 0) {
                    row[1] += part;
                } else {
                    row[j + 1] += part / 2.;
                    row[j - 1] += part / 2.;
                }
            }
            for (std::size_t j = 0; j + 1 < n; ++j) row[j] -= (degree - 1.) * rows[n - 2][j] / degree;
        }
        rows.push_back(row);
    }
    for (std::size_t n = 0; n < terms; ++n) {
        for (double& c : rows[n]) c *= std::sqrt((2. * static_cast<double>(n) + 1.) / 2.);
    }
    return rows;
}

inline std::vector<double> chebyshev_from_jana(const std::vector<double>& jana) {
    const auto rows = legendre_in_chebyshev(jana.size());
    std::vector<double> out(jana.size(), 0.);
    for (std::size_t n = 0; n < jana.size(); ++n) {
        for (std::size_t j = 0; j <= n; ++j) out[j] += jana[n] * rows[n][j];
    }
    return out;
}

// With `rounding`, how far each given term can be off from rounding, replaced by the same for each term returned: what
// the terms mixed into it lose in double precision, 0 where none was.
inline std::vector<double> jana_from_chebyshev(std::vector<double> rest, std::vector<double>* rounding = nullptr) {
    const auto rows = legendre_in_chebyshev(rest.size());
    std::vector<double> out(rest.size(), 0.);
    for (std::size_t n = rest.size(); n-- > 0;) {
        out[n] = rest[n] / rows[n][n];
        if (rounding) (*rounding)[n] /= rows[n][n];
        for (std::size_t j = 0; j < n; ++j) {
            rest[j] -= out[n] * rows[n][j];
            if (rounding) {
                const double lost = 4. * static_cast<double>(n + 1) * std::numeric_limits<double>::epsilon();
                (*rounding)[j] += std::abs(rows[n][j]) * ((*rounding)[n] + lost * std::abs(out[n]));
            }
        }
    }
    return out;
}

}  // namespace edi::jana
