// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_BRUKER_DATA_HPP
#define EDI_BRUKER_DATA_HPP

#include <string>

#include "edi/instrument_data.hpp"

namespace edi {

// A Bruker file's header and scans are those of every diffractometer data file.
using BrukerHeader = InstrumentHeader;
using BrukerScan = InstrumentScan;
using BrukerData = InstrumentData;

/// Whether the file at `path` is a Bruker data file, by what it holds: the magic of a binary RAW file of any version, or
/// a zip archive with BRML's `Experiment0/DataContainer.xml`. Its name does not count. Safe to call from several threads.
bool is_bruker_data_file(const std::string& path);

/// Reads every range or scan of the Bruker file at `path` (RAW versions 1 to 4, or BRML). The layouts, units and the
/// files refused are in ADR-0138. Throws IoError, naming the file and the range, for a version or scan that is not read,
/// a truncated range, or intensities that are not counts. `name` is the file's in those texts, when the one at `path` is
/// a copy of it.
BrukerData read_bruker_data(const std::string& path, const std::string& name = {});

}  // namespace edi

#endif
