// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_FULLPROF_IRF_HPP
#define EDI_FULLPROF_IRF_HPP

#include <string>

#include "edi/instrument_file.hpp"

namespace edi {

// FullProf's instrument resolution file, `.irf` (ADR-0129). The file does not say which `Res` it is, so `res` names it
// (1 to 6); 0 takes the file's own `IRESO`/`Res=` note, else its shape (a TOF calibration is Res=5, or Res=6 with
// `D2TOT`; a CW width row is Res=1, a counted table Res=4).
//   Res=1, 2, 3  CW width laws: tan for both, a 2θ polynomial for the Lorentzian, for both; the polynomials are in 2θ
//                in degrees, as FullProf computes them, so the coefficients are read and written unchanged.
//   Res=4        CW table of 2θ, Gaussian and Lorentzian FWHM (deg), three columns (FullProf reads no more).
//   Res=5        TOF Jorgensen–Von Dreele: the d→TOF calibration and the σ, γ, α, β coefficients, or their table
//                (`LIST_SIG_GAM_ALF_BET_SHIFT`); several banks.
//   Res=6        TOF thermal/epithermal crossover (`NPROF 10`).
InstrumentFile read_irf(const std::string& path, int res = 0);

// Writes the experiment's instrument part as an `.irf` of the Res its laws or table call for.
void write_irf(const ExperimentBase& experiment, const std::string& path);
// The `.irf` a `.pcr` names beside it: the pcr carries the wavelengths, the monochromator, the asymmetry and the line
// shifts itself, so the file holds the widths alone and refuses only what neither file can hold.
void write_irf_beside_pcr(const ExperimentBase& experiment, const std::string& path);

}  // namespace edi

#endif
