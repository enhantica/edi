// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_INSTRUMENT_FILE_HPP
#define EDI_INSTRUMENT_FILE_HPP

#include <array>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "edi/model.hpp"

namespace edi {

// An instrument file (ADR-0129): the instrument resolution of one or more banks, read from another program's file, from
// edi's own `.edi` (an instrument file or a project's powder experiment) or from a CIF with an instrument block. A bank is held as
// an experiment carrying only its instrument part: the beam mode, probe and peak type, the width laws, the instrument
// items and the resolution table.
// What loading one bank sets on an experiment (edi ADR-0129 item 7), worked out once when the bank is read and checked
// as a whole before anything changes. `part` holds the instrument part the file states or replaces: the peak type,
// laws, resolution kind, calibration law, every instrument item and slot, and the table. An item in `kept` is not
// stated by the file and stays the experiment's own: an offset or setup item (`own`), or a term the file leaves
// unknown, which stays but leaves the fit (`own_fixed`). `stated` is the record's list: the items the file states,
// except the offsets.
struct InstrumentProfile {  // NOLINT(bugprone-exception-escape): an experiment's move may throw, by the model's rule.
    enum class Keep { own, own_fixed };
    BraggPdExperiment part;
    std::map<std::string, Keep> kept;
    std::vector<std::pair<std::string, double>> stated;
};

struct InstrumentBank {  // NOLINT(bugprone-exception-escape): an experiment's move may throw, by the model's rule.
    std::string name;  // the bank's name in the file ("1", "lab6"); empty for a one-bank file
    BraggPdExperiment experiment;
    // The `.edi` tags the file gave a value, under any spelling the reader accepts; absent only when every instrument item
    // of the bank came from the file.
    std::optional<std::set<std::string>> supplied;
    // The TOF range the file states (FullProf's TOFRG: minimum, step, maximum), when it does.
    std::optional<std::array<double, 3>> tof_range;
    // What reading the bank converted, with the source values and the residual; empty when nothing was.
    std::string note;
    // A bank of a multi-bank file that could not be read: why. Choosing it refuses with this; the other banks stand.
    std::string refusal;
    // What applying the bank sets (finish_instrument_bank).
    InstrumentProfile profile;
};

// The one step every reader ends a bank with: works out its profile from the experiment read and the items the file
// stated, and checks it as a project's reader checks an experiment (check_instrument_readable). Throws what it
// refuses; `where` names the bank.
void finish_instrument_bank(InstrumentBank& bank, const std::string& where, const std::set<std::string>& computed = {});

struct InstrumentFile {
    std::string name;    // the file's base name, as the experiment records it
    std::string format;  // the reading format's key
    std::vector<InstrumentBank> banks;
};

// One instrument file format: its key (written to `_instrument_file.format`), the program as users see it, the
// suffixes it claims (lower case, with the dot, the longest wins across formats), and its reader and writer. A
// format without a writer is read only; the writers are the "Save instrument file as…" formats.
struct InstrumentFormat {
    std::string key;
    std::string program;
    std::vector<std::string> suffixes;
    std::function<InstrumentFile(const std::string& path)> read;
    std::function<void(const ExperimentBase& experiment, const std::string& path)> write;
};

// The formats in the order the Load instrument file dialog lists them.
const std::vector<InstrumentFormat>& instrument_formats();
// The format whose suffix ends the file name (the longest that does), compared without case.
std::optional<InstrumentFormat> instrument_format_for(const std::string& path);
// Reads the file with its format. Throws IoError when no format reads it, and whatever the reader refuses.
InstrumentFile read_instrument_file(const std::string& path);
// Applies one bank of the file to the experiment: the peak type, laws, instrument items and table become the file's,
// fixed, and the file record names it. A zero offset the file states as the instrument's (GSAS, GSAS-II) is taken
// and left free; FullProf's is not instrumental and is not taken. `bank` may be empty only for a one-bank file. Refuses a beam-mode or probe
// mismatch and a bank the file does not hold.
void apply_instrument_file(ExperimentBase& experiment, const InstrumentFile& file, const std::string& bank = {});
// A powder Bragg experiment takes an instrument file at any time; it replaces the instrument the experiment holds,
// from a file or a fit, and keeps its measured data.
bool can_load_instrument_file(const ExperimentBase& experiment);

// The peak width model in effect (edi ADR-0143): "separate" when a phase has a microstructure row, else the
// experiment's own, or, with none, "separate" for an experiment with an instrument file and "combined" otherwise.
std::string width_model(const ExperimentBase& experiment);
// Sets the width model. Going from separate to combined adds each phase's isotropic size and strain to the instrument
// widths, which gives the same widths at every reflection, and removes the microstructure rows. A model that cannot
// be added exactly (an anisotropic one, phases that differ, a resolution table, a profile without the needed widths,
// a term a relation uses) is refused with the reason (std::invalid_argument), and nothing changes.
void set_width_model(ExperimentBase& experiment, const std::string& model);
void load_initial_instrument(ExperimentBase& experiment, const InstrumentFile& file, const std::string& bank = {});
// One experiment and the file's bank to load into it.
struct InstrumentBankLoad {
    ExperimentBase* experiment = nullptr;
    std::string bank;
};
// Loads several banks of one file, all or none: what one would refuse leaves every experiment as it was.
void load_instrument_banks(const std::vector<InstrumentBankLoad>& loads, const InstrumentFile& file);

// Matching the banks of a file to a dataset's (edi ADR-0135), by detector angle and never by number.
// The detector's 2theta (degrees) of a time-of-flight experiment, or of a file's bank that states it and can be read.
std::optional<double> detector_angle(const ExperimentBase& experiment);
std::optional<double> detector_angle(const InstrumentBank& bank);
// How far apart two angles of one bank may be, in degrees.
inline constexpr double detector_angle_tolerance = 1.;
// One dataset bank's match: the index of the file's bank, when one and only one is within the tolerance and no other
// bank of the dataset is near it. `unclear` when some are near but not so: it is the user's to choose.
struct BankMatch {
    std::optional<std::size_t> source;
    bool unclear = false;
};
std::vector<BankMatch> match_detector_banks(const std::vector<std::optional<double>>& banks,
                                            const std::vector<std::optional<double>>& sources);
// The index of the one nearest angle; none when there is no angle, or two are equally near.
std::optional<std::size_t> closest_detector_bank(std::optional<double> bank,
                                                 const std::vector<std::optional<double>>& sources);
// A zero offset several banks of the file share: FullProf writes its last pattern's zero into every bank. `taken` when
// loading a bank takes the file's zero.
struct SharedZero {
    double value = 0.;
    std::vector<std::string> banks;
    bool taken = false;
};
std::optional<SharedZero> shared_zero(const InstrumentFile& file);
// Writes the experiment's instrument part with the named format's writer: exactly the instrument items, without
// standard uncertainties or free flags (a calibration, not a fit state).
void write_instrument_file(const ExperimentBase& experiment, const std::string& path, const std::string& format);

// ADR-0129: every correction a project keeps to an instrument file's terms (`_peak_correction`,
// `_instrument_correction`), which a newly applied file clears.
std::vector<OptionalParameter*> instrument_corrections(ExperimentBase& experiment);

// The experiment's instrument terms by tag, each with its value.
struct InstrumentTerm {
    std::string tag;
    double value = 0.;
};
std::vector<InstrumentTerm> instrument_terms(ExperimentBase& experiment);

// Reads one bank's `.edi` text as an experiment. A tag the experiment reader requires and the text lacks takes a
// placeholder, marked as one, so it never counts as stated. Its readability is checked on the bank's profile.
// A resolution table column the text lacks is listed in `missing_columns` when given, else refused.
BraggPdExperiment instrument_bank_experiment(std::string text, const std::string& where,
                                             std::vector<std::string>* missing_columns = nullptr);

// Whether a parameter's dictionary item belongs to the instrument resolution (crysta's `role`, ADR-0143).
bool is_instrument_item(const ParameterSpec& spec);

}  // namespace edi

#endif
