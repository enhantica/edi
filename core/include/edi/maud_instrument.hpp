// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_MAUD_INSTRUMENT_HPP
#define EDI_MAUD_INSTRUMENT_HPP

#include <string>

#include "edi/instrument_file.hpp"

namespace edi {

// MAUD's constant-wavelength "Caglioti PV" instrument (ADR-0129), from a MAUD analysis (`.par`), an instrument
// database (`.mdb`) or an exported instrument CIF: each instrument a bank. The Caglioti loop is FWHM² (W, V, U) on
// tan θ, or on 2θ in degrees; the "gaussian" loop is the pseudo-Voigt's Lorentzian fraction η₀ + η₁·2θ (MAUD's
// InstrumentBroadeningPVCaglioti and PseudoVoigtPeak).
InstrumentFile read_maud(const std::string& path);

// Whether the text holds a MAUD instrument (its Caglioti loop), for a `.cif` that is MAUD's and not a CIF instrument
// block.
bool is_maud_instrument(const std::string& text);

}  // namespace edi

#endif
