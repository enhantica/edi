// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_GSAS_DATA_HPP
#define EDI_GSAS_DATA_HPP

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "edi/model.hpp"

namespace edi {

/// What a GSAS data file says about one detector bank. Mantid writes the angle, the flight path and DIFC in a comment
/// before the bank; a value the file does not give is empty.
struct GsasBankHeader {
    int number = 0;                           ///< the number in the BANK record
    std::optional<double> twotheta;           ///< detector angle, degrees
    std::optional<double> total_flight_path;  ///< source to detector, m
    std::optional<double> d_to_tof_linear;    ///< DIFC, µs/Å
    std::optional<double> temperature;        ///< K, from the comments before this bank
};

/// What a GSAS data file says beside its points.
struct GsasHeader {
    std::string title;                          ///< the first line, without blanks at its ends
    std::optional<double> temperature;          ///< K, the first bank's that has one, else from `T=<value>K` in the title
    std::optional<double> primary_flight_path;  ///< source to sample, m
    std::vector<GsasBankHeader> banks;          ///< in file order, without the incident beam monitor (bank 0)
};

/// Reads the header values of the GSAS data file at `path` without reading its points, whatever the file's extension
/// and whether or not its layout is one read_gsas_data takes. Throws IoError when the file cannot be read, has no BANK
/// record or holds two banks of one number. Safe to call from several threads.
GsasHeader read_gsas_header(const std::string& path);

/// The angle and DIFC in the lines before the points of a text file, which Mantid writes into
/// an .xye file: `# tth 152.911deg, DIFC 20752.1`. Either may be missing, and both are for a file
/// that cannot be opened.
GsasBankHeader read_bank_heading(const std::string& path);

/// One bank's points: x in degrees of 2θ, or the centre of the bin in µs with the intensity per µs.
struct GsasPattern {
    GsasBankHeader bank;
    std::vector<double> x;
    std::vector<double> y;
    std::vector<double> sigma;
    std::vector<std::string> x_text;  ///< each x as the file writes it; none when x is converted or generated
    bool derived = false;        ///< the uncertainties are from the counts (STD, FXY), not the file's own
    std::size_t unweighted = 0;  ///< points left out: a positive intensity with no uncertainty
    std::string uncertainties;   ///< what is said when the file's own count as missing and √counts take their place
};

struct GsasData {
    GsasHeader header;
    std::vector<std::string> comments;  ///< the comment lines as written, in file order
    std::vector<GsasPattern> patterns;  ///< one for each of header.banks
};

/// Reads every bank of the GSAS data file at `path` as measured data of `beam_mode`. The layouts, the x units and how
/// the intensity is normalised are in ADR-0136. Throws IoError, naming the file and the bank, for a layout that is not
/// read, a truncated bank, or a file that does not decide its bin widths. `name` is the file's in those texts, when the one
/// at `path` is a copy of it.
GsasData read_gsas_data(const std::string& path, BeamModeEnum beam_mode, const std::string& name = {});

}  // namespace edi

#endif
