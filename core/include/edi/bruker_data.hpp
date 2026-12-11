// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_BRUKER_DATA_HPP
#define EDI_BRUKER_DATA_HPP

#include <optional>
#include <string>
#include <vector>

namespace edi {

/// What a Bruker data file says beside its points. A value the file does not give is empty.
struct BrukerHeader {
    std::string format;                             ///< "Bruker RAW version 1" to "Bruker RAW version 4", or "Bruker BRML"
    std::optional<double> wavelength;               ///< Kα1, Å
    std::optional<double> wavelength_2;             ///< Kα2, Å, given with its ratio
    std::optional<double> wavelength_2_to_1_ratio;  ///< 0 when the file says the beam has one wavelength
    std::string sample;                             ///< the sample's name or id, as written
};

/// One range or scan of a Bruker file: x in degrees of 2θ, the intensity in counts with its uncertainty. When the
/// counting time differs between the points, the intensity and its uncertainty are per second.
struct BrukerScan {
    std::vector<double> x;
    std::vector<double> y;
    std::vector<double> sigma;
    std::optional<double> counting_time;  ///< seconds per point, when every point has the same
    std::optional<double> temperature;    ///< K
};

struct BrukerData {
    BrukerHeader header;
    std::vector<BrukerScan> scans;  ///< in file order
};

/// Whether the file at `path` is a Bruker data file, by what it holds: the magic of a binary RAW file of any version, or
/// a zip archive with BRML's `Experiment0/DataContainer.xml`. Its name does not count. Safe to call from several threads.
bool is_bruker_data_file(const std::string& path);

/// Reads every range or scan of the Bruker file at `path` (RAW versions 1 to 4, or BRML). The layouts, units and the
/// files refused are in ADR-0137. Throws IoError, naming the file and the range, for a version or scan that is not read,
/// a truncated range, or intensities that are not counts. `name` is the file's in those texts, when the one at `path` is
/// a copy of it.
BrukerData read_bruker_data(const std::string& path, const std::string& name = {});

}  // namespace edi

#endif
