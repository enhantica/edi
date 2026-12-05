// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <array>
#include <string>
#include <vector>

// FullProf's anisotropic size models (Size-Model on the profile line, LINE 36) as crysta's
// harmonic and axial models (crysta ADR-0144). The reader and the writer share these tables.

namespace edi::fullprof_broadening {

// The spherical or cubic harmonics a Size-Model 15-22 reads, by FullProf's name, one entry per
// pcr value line (each followed by its code line). Empty for any other Size-Model.
std::vector<std::vector<std::string>> harmonic_lines(int size_model);

// The Size-Model whose harmonics a crysta Laue class takes, or 0 when FullProf has none for it.
int harmonic_size_model(const std::string& laue_class);

// A harmonic or platelet coefficient is FullProf's Lorentzian width per unit breadth: CW
// 0.03647562611 lambda (degrees), TOF (2/pi) 1e-3 Dtt1. crysta reads the breadth, so a FullProf
// platelet SZ is SZ / this constant, while the harmonic coefficients carry over as read.
double width_per_breadth(bool tof, double lambda_or_dtt1);

// FullProf's Stephens strain (Str=1) for a crysta Laue class: its Strain-Model and the S_HKL labels ("S400", ...) in
// pcr line order. Only the classes whose CrysFML terms are plain sums over the class's index permutations are listed
// (2/m b- and c-unique, mmm, 4/m, 4/mmm, m-3, m-3m); none for another.
struct StephensModel {
    int number = 0;
    std::vector<std::vector<std::string>> lines;
};
std::vector<StephensModel> stephens_models(const std::string& laue_class);

// One S_HKL term as monomials, each with coefficient 1: the label's monomial and the distinct ones the class's index
// permutations give (h and k swap in the tetragonal classes; all three in the cubic ones).
std::vector<std::array<int, 3>> stephens_monomials(const std::string& laue_class, const std::string& label);

// S_crysta = this times S_FullProf (measured with fp2k on constant-wavelength data).
double stephens_scale();

}  // namespace edi::fullprof_broadening
