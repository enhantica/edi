// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_GSAS_RECORDS_HPP
#define EDI_GSAS_RECORDS_HPP

#include <array>
#include <cstddef>
#include <iosfwd>
#include <string>
#include <vector>

#include "edi/gsas_data.hpp"
#include "edi/instrument_file.hpp"
#include "instrument_text.hpp"

// The records of a GSAS data file as written, before any unit or normalisation: what read_gsas_data and the FullProf
// import share, each with its own rules on top.
namespace edi::detail {

struct GsasBankRecords {
    std::string record;                 // the BANK line
    int number = 0;
    std::size_t channels = 0;           // NCHAN
    std::string binning;                // BINTYP
    std::array<std::string, 4> coefficients;  // BCOEF as written; empty when left out
    std::string type;                   // TYPE, STD when left out
    std::vector<std::string> comments;  // the # lines before this bank's record
    std::vector<std::string> lines;     // the data records
};

struct GsasFileRecords {
    std::string title;
    std::vector<std::string> preamble;  // every line between the title and the first bank
    std::vector<GsasBankRecords> banks;
    std::vector<std::string> trailing;  // the # lines after the last bank
};

// Splits the file into its banks. `where` names the file in a refusal (IoError). Without `keep_lines` the data records
// are passed over.
GsasFileRecords gsas_records(std::istream& file, const std::string& where, bool keep_lines = true);

struct GsasColumns {
    std::vector<double> x, y, sigma;
    std::vector<std::string> x_text;  // each x as written, in free-format records
};

// Writes one GSAS pattern as the plain columns a scan's fit reads: its title and comments, `TEMP <K>` and the detector
// angle where the header gives them, then x (as `x_text` spells it, when given), y and s.u. Refuses (IoError, naming `name`) when it cannot be written.
void write_plain_copy(const std::string& path, const GsasHeader& header, const std::vector<std::string>& comments,
                      const std::vector<double>& x, const std::vector<double>& y, const std::vector<double>& sigma,
                      const std::string& name, const std::vector<std::string>& x_text = {});

// ALT records: x, y and the uncertainty in columns of 8, 7 and 5, four points to a line, the numbers as written.
GsasColumns gsas_alt_columns(const GsasBankRecords& bank, const std::string& where);
// FXY and FXYE records: one point to a line in free format, with or without its uncertainty.
GsasColumns gsas_free_columns(const GsasBankRecords& bank, bool with_sigma, const std::string& where);

// A GSAS instrument parameter file given as text: the records of one histogram of a GSAS project (.EXP), keyed as a
// `.prm` keys them (`INS  1 ICONS`), read by the `.prm` reader. A CW profile's trns and shft are read as the sample's
// line shifts. `path` names the project in a refusal, with the line of the text.
InstrumentFile read_gsas_prm_text(const std::string& path, const std::string& text);
// The GSAS constant-wavelength TCH widths, written to an instrument bank: Gaussian variances in centidegrees²,
// Lorentzian X (1/cos θ), Y (tan θ) and Z in centidegrees, and the two FCJ apertures. Jana writes the same terms.
void cw_widths(instrument_text::Bank& bank, double u, double v, double w, double x, double y, double z, double s_l,
               double h_l, bool z_given);

}  // namespace edi::detail

#endif
