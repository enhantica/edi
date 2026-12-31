// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_INSTRUMENT_DATA_HPP
#define EDI_INSTRUMENT_DATA_HPP

#include <iosfwd>
#include <optional>
#include <string>
#include <vector>

#include "crysta/analysis.hpp"

namespace edi {

/// What a diffractometer's data file says beside its points. A value the file does not give is empty.
struct InstrumentHeader {
    std::string format;                             ///< the maker, format and version, such as "Bruker RAW version 3"
    std::optional<double> wavelength;               ///< Kα1, Å
    std::optional<double> wavelength_2;             ///< Kα2, Å, given with its ratio
    std::optional<double> wavelength_2_to_1_ratio;  ///< 0 when the file says the beam has one wavelength
    std::string sample;                             ///< the sample's name or id, as written
};

/// One range or scan of the file: x in degrees of 2θ, the intensity in counts with its uncertainty. When the counting
/// time differs between the points, the intensity and its uncertainty are per second.
struct InstrumentScan {
    std::vector<double> x;
    std::vector<double> y;
    std::vector<double> sigma;
    std::vector<std::string> x_text;  ///< each x as the file writes it; none when x is converted or generated
    std::string axis;             ///< the file's name of x, when it says which of the two it is
    bool time_of_flight = false;  ///< what that name says: time of flight, else 2θ
    bool supplied = false;  ///< the file gives the uncertainties; otherwise they are from the counts
    std::vector<crysta::UncertaintyOrigin> origins;  ///< of each row's, when they differ
    std::string note;       ///< what the load says of how the points were read, often empty
    std::optional<double> counting_time;  ///< seconds per point, when every point has the same
    std::optional<double> temperature;    ///< K
    /// The scan's own wavelengths, when the file gives each scan its own (the measurements of an XRDML file). Else the
    /// header's hold.
    std::optional<double> wavelength;
    std::optional<double> wavelength_2;
    std::optional<double> wavelength_2_to_1_ratio;
};

struct InstrumentData {
    InstrumentHeader header;
    std::vector<InstrumentScan> scans;  ///< in file order
};

/// Whose measured data a file holds. Gsas is told by is_gsas_data_file; Cif is a CIF that names
/// powder items, whose x is of either beam mode.
enum class DataMaker { None, Gsas, Bruker, Stoe, Panalytical, Rigaku, Ill, Cif };
/// The maker's name as it is written in a message, empty for None.
std::string maker_name(DataMaker maker);
/// The maker of the diffractometer data file at `path`, by what it holds or by an extension only
/// that maker uses, or None for any other file, a GSAS one included. Safe to call from several
/// threads. Which layouts each maker's reader takes is in ADR-0141.
DataMaker instrument_data_maker(const std::string& path);
/// The same of the file at `path` already open as `file`, in binary mode; it is read from its start.
DataMaker instrument_data_maker(const std::string& path, std::istream& file);

/// Reads every range or scan of the data file at `path`, whose maker instrument_data_maker names. Throws IoError naming
/// the file, its format and the scan for a layout or scan that is not read, a truncated file, or intensities that are
/// not counts. `name` is the file's in those texts, when the one at `path` is a copy of it.
InstrumentData read_instrument_data(const std::string& path, const std::string& name = {});

/// Why the file at `path` is not read, when it is a data file of a known maker in a version no reader takes, or empty.
/// Such a file is not one of a folder's measurements, but loading it says what it is.
std::string unread_instrument_data(const std::string& path, const std::string& name = {});

}  // namespace edi

#endif
