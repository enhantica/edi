// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_GSAS_INSTRUMENT_HPP
#define EDI_GSAS_INSTRUMENT_HPP

#include <string>

#include "edi/instrument_file.hpp"

namespace edi {

// GSAS-II's instrument parameter file, `.instprm` (ADR-0129): `PXC`, `PNC` and `PNT`, one bank or several
// (`#Bank n:` sections). The widths convert as edi's `.gpx` import does (ADR-0097).
InstrumentFile read_instprm(const std::string& path);
// Writes the experiment's instrument part as a one-bank `.instprm`.
void write_instprm(const ExperimentBase& experiment, const std::string& path);

// GSAS's instrument parameter file, `.prm` or `.iparm`: constant wavelength with profile function 2 or 3, time of
// flight with profile function 1 or 3, one bank or several. Records are read in the GSAS manual's columns.
InstrumentFile read_gsas_prm(const std::string& path);

}  // namespace edi

#endif
