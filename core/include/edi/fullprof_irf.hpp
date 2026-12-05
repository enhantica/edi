// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_FULLPROF_IRF_HPP
#define EDI_FULLPROF_IRF_HPP

#include <string>

#include "edi/instrument_file.hpp"

namespace edi {

// FullProf's instrument resolution file, `.irf` (ADR-0129). The file does not say which `Res` it is, so `res` names it
// (1 to 6); 0 takes the file's own `IRESO`/`Res=` note, else its shape (a TOF calibration is Res=5, or Res=6 with
// `D2TOT`; a CW width row is Res=1, a counted table Res=4).
//   Res=1, 2, 3  CW width laws: tan for both, a 2θ polynomial for the Lorentzian, for both. FullProf's polynomial is in
//                t = 2θ/100, so its quadratic term is divided by 10⁴ and its linear term by 100 on reading.
//   Res=4        CW table of 2θ, Gaussian and Lorentzian FWHM (deg), and an optional shift.
//   Res=5        TOF Jorgensen–Von Dreele: the d→TOF calibration and the σ, γ, α, β coefficients, or their table
//                (`LIST_SIG_GAM_ALF_BET_SHIFT`); several banks.
//   Res=6        TOF thermal/epithermal crossover (`NPROF 10`).
InstrumentFile read_irf(const std::string& path, int res = 0);

// Writes the experiment's instrument part as an `.irf` of the Res its laws or table call for.
void write_irf(const ExperimentBase& experiment, const std::string& path);

}  // namespace edi

#endif
