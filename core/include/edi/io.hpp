// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_IO_HPP
#define EDI_IO_HPP

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string_view>
#include <set>
#include <stdexcept>
#include <exception>
#include <string>
#include <utility>
#include <vector>

#include "edi/model.hpp"

// edi project I/O (ADR-0009 — product logic in the core, not the binding). Reads/writes the
// declarative `.edi` project format and reads CIF structures, shaped after diffraction-lib's io module
// (the `_category.item` STAR layout + line-segment background + joint-fit analysis) without importing
// its code. Every entry point fails closed: malformed input raises `edi::IoError` and no partial model
// escapes. The crysta engine is never consulted here — parity with crysta's loader is proven by the
// gate comparing values, not by sharing code.

namespace edi {
struct Diagnostic;

// Raised for every structured I/O failure (missing/truncated file, unknown block, non-finite numeric,
// wrong-format handoff). Maps to a Python exception at the binding boundary.
class IoError : public std::runtime_error {
   public:
    explicit IoError(const std::string& message) : std::runtime_error(message) {}
};

/// A save refused because another program changed the project's files (project_files.hpp).
class ChangedElsewhere : public IoError {
   public:
    ChangedElsewhere(const std::string& refusal, const std::string& advice)
        : IoError(refusal + " " + advice), refusal_size_(refusal.size()) {}
    /// The refusal without the advice that ends it.
    std::string found() const { return std::string(what()).substr(0, refusal_size_); }

   private:
    std::size_t refusal_size_;
};

namespace detail {
// The file whose reading failed most recently on this thread (reading_file); empty when none did.
std::string& failed_file();
}  // namespace detail

// Runs `read`; when it throws, records `path` as the file whose reading failed unless a read nested inside it (a
// data file an experiment names) already recorded its own. The exception passes on unchanged.
template <class Read>
decltype(auto) reading_file(const std::string& path, Read&& read) {
    try {
        return read();
    } catch (...) {
        if (detail::failed_file().empty()) detail::failed_file() = path;
        throw;
    }
}

// The same for a stretch of code: while a ReadingScope lives, an exception leaving it records `path` (unless a read
// nested inside recorded its own). For interpreting one input file across several statements.
class ReadingScope {
   public:
    explicit ReadingScope(std::string path) : path_(std::move(path)), active_(std::uncaught_exceptions()) {}
    ReadingScope(const ReadingScope&) = delete;
    ReadingScope& operator=(const ReadingScope&) = delete;
    ~ReadingScope() {
        // Recording the path is a courtesy to the message: a failure to copy it must not end the program.
        try {
            if (std::uncaught_exceptions() > active_ && detail::failed_file().empty()) detail::failed_file() = path_;
        } catch (...) {
        }
    }

   private:
    std::string path_;
    int active_;
};

// The file the last failed load on this thread was reading (reading_file), cleared as it is taken; take it once
// before a load to start clean. A refusal that is not about one file's contents (a name clash) records none.
inline std::string take_failed_file() { return std::exchange(detail::failed_file(), std::string()); }

// Load a declarative `.edi` project directory (structures/, experiments/, analysis/) into a
// Project: the single structure, every experiment bank (sorted by filename), and the analysis
// fitting mode. THE ONE LOADER: a successful return PROVES the project is complete, with the
// postconditions selected by what each experiment file declares —
//   * an embedded `_data` loop  -> fit-ready: the loop is non-empty, declares all required
//     columns, and every value is finite with a strictly positive sigma;
//   * a `_data_range.<axis>_min/_max/_step` grid -> calculation-only: the generated axis carries
//     no observation and the fit entry points refuse;
//   * neither, or both, is a load-time IoError naming the offending file.
// Any violation throws before the Project escapes — a partially-loaded project is
// unrepresentable, and after a fit-ready load refinement cannot fail for a data reason.
//
// The loader's two warnings (an unsupported `_minimizer.type`, a directory without
// `project.edi`) go to `std::cerr`, exactly as the CLI and `import edi` have always printed them,
// unless the caller passes `on_warning`; then each message goes only to the sink. The app passes
// one so it can show the warnings to its user.
using WarningSink = std::function<void(const std::string&)>;
// A warning with the project file it comes from, relative to the project (`experiments/d20.edi`), or empty when no
// one file is its source (a relation over several).
using SourcedWarningSink = std::function<void(const std::string& file, const std::string& message)>;
// `path` is the project's folder, its `project.edi`, a ZIP archive (ADR-0052), or another program's project file that
// an importer reads (edi/project_import.hpp, ADR-0098). An archive is unpacked into a temporary folder first. An
// imported project holds its data in memory and has no save location.
Project load_project(const std::string& path, const WarningSink& on_warning = {});
// Ordinary GUI Open/Text restoration also accepts saved construction states with absent
// structures, experiments or data. Present content and all held-structure references still
// pass the same parser/integrity checks; no placeholder members are manufactured.
// The original overload above remains the strict complete-model contract for non-GUI users.
enum class ProjectLoadMode : std::uint8_t { Complete, Construction };
Project load_project(const std::string& path, ProjectLoadMode mode, const WarningSink& on_warning = {});
// The same, each warning with the project file it comes from, as a Text tab's edit gives them, so the app can tell
// which warnings a later edit of that file settles.
Project load_project(const std::string& path, ProjectLoadMode mode, const SourcedWarningSink& on_warning);
// The same for a copy the program keeps of a project saved nowhere yet: no message names its folder.
Project load_kept_copy(const std::string& directory, const SourcedWarningSink& on_warning);

// Structures and experiments enter an open project from files. Every structure and experiment
// text these loads and the project loader read goes through one check first: crysta decides once,
// from the names the text spells as written, whether it is a CIF. A CIF is read by crysta, which
// writes the `.edi` text a save would write for what it builds, and edi reads that text; any other
// text is read as it is. No file suffix decides anything. A text crysta refuses, or one without
// the project format's `_edi.schema_version`, is refused naming the file, and what crysta reports
// goes to `on_warning`, else to stderr. An experiment file must also declare its type — all four
// `_experiment_type` axes — and a type edi's experiment class implements (powder + bragg); a
// project directory keeps the loader's presence-tracked axes. Nothing is changed by a load: adding
// is the separate step below. The `_edi_file` and `_cif_file` names are the older spellings.
Structure load_structure_file(const std::string& path, const WarningSink& on_warning = {});
Structure load_structure_edi_file(const std::string& path);
Structure load_structure_cif_file(const std::string& path);
BraggPdExperiment load_experiment_file(const std::string& path, const WarningSink& on_warning = {});
BraggPdExperiment load_experiment_edi_file(const std::string& path);
// A batch, checked as a whole before anything is added: every file as above, each name unique
// against the project and within the batch, and each linked structure one the project holds. The
// first refusal names its file.
// ADR-0134: a file with several blocks or a declared bank dataset carries file membership.
bool experiment_edi_is_grouped(const std::string& path);
// Grouped blocks are loaded in file order. A caller must supply `members` to take their membership.
// `going` is asked before each file; once it answers false the files read so far are returned, for the caller to drop.
std::vector<BraggPdExperiment> load_experiment_edi_files(const Project& project,
                                                         const std::vector<std::string>& paths,
                                                         const WarningSink& on_warning = {},
                                                         std::vector<ExperimentDataset>* members = nullptr,
                                                         const std::function<bool()>& going = {});
// ADR-0134: copies of the datasets `datasets` (indices into project.experiments) with fresh names; an experiment of
// several datasets also gets a fresh experiment name, and `members` its rows.
std::vector<BraggPdExperiment> experiment_copies(const Project& project, const std::vector<std::size_t>& datasets,
                                                 std::vector<ExperimentDataset>& members);
// Add a loaded structure: refused when the project already holds one (edi persists one structure
// per project — load_project reads one, save_project refuses more).
void add_loaded_structure(Project& project, Structure structure);
// Whether two structures have the same symmetry, cell, sites, moments and modes by their stored numbers, not as a save
// rounds them. Names, view settings, bond cutoffs, s.u. and free flags do not count. Each is first completed by its
// symmetry, as an open project completes it.
bool same_structure_content(const Structure& one, const Structure& other);
// The same with everything else that goes when one replaces the other: s.u., free flags, the
// values a fit started from, view settings and bond cutoffs. Only the name does not count.
bool same_structure_state(const Structure& one, const Structure& other);
// Refuses an experiment that links a structure the project does not hold, before a project-aware
// import adds it: `where` leads the message, and `source` names the file it came from. A detached
// experiment, from a factory, is checked when it is saved or calculated instead.
void require_held_links(const Project& project, const BraggPdExperiment& experiment,
                        const std::string& where = {}, const std::string& source = {});
// Add a loaded experiment: refused when its name is already in the project (upstream's collection
// `add` replaces by key; edi refuses rather than silently replacing — divergence D-k), or when it
// links a structure the project does not hold.
void add_loaded_experiment(Project& project, BraggPdExperiment experiment);
// Rename an experiment of the project, the adder's rule: refused when the new name is already in the
// project, so a rename never makes two experiments share one name.
void rename_experiment(Project& project, ExperimentBase& experiment, const std::string& name);
// ADR-0134: a dataset is an independent block or several detector banks sharing a name.
struct DatasetGroup {
    std::string name;
    std::vector<std::size_t> blocks;
    bool banked = false;
};

// Indices refer to `project.experiments`; the flat list preserves the file's block order.
struct ExperimentGroup {
    std::string name;
    std::vector<std::size_t> blocks;
    std::vector<DatasetGroup> datasets;
};
// The project's experiments: each file of several data_ blocks one experiment (named by the file), and each other block
// an experiment of its own. The experiments follow the order of their first datasets; a row naming no block is ignored.
std::vector<ExperimentGroup> experiment_groups(const Project& project);
// ADR-0134: the file a dataset block is saved in, relative to the project directory: experiments/<experiment>.edi for a
// dataset of an experiment of several, else experiments/<block>.edi.
std::string experiment_file(const Project& project, const std::string& block);
// The part of an experiment file's `text` that is the block `block`: from its data_ line to the next one, data_ lines
// inside a text field not counted, as the reader cuts it. A text of one block is that block; a text of several gives
// nothing for a block it lacks.
std::string block_section(const std::string& text, const std::string& block);
// The text with the block `block`'s section replaced by `section`. A text of one block is replaced whole; a text of
// several lacking the block gets `section` after its own blocks.
std::string with_block_section(const std::string& text, const std::string& block, const std::string& section);
// The names of a file's data blocks, in order (none for a text without a data_ line).
std::vector<std::string> data_block_names(const std::string& text);
// A file's text cut into its data blocks as the reader cuts it, anything before the first header kept with the first;
// a text of one block or none comes back whole.
std::vector<std::string> data_block_sections(const std::string& text);
/// Whether `text` opens with the CIF 2.0 heading `#\#CIF_2.0` (after an optional byte-order mark), and the text
/// without that line. A save writes the heading first; the Text tab never shows it (the owner, 2026-12-18), and an
/// apply of a text without it puts it back when the file has it (ProjectViewModel::applyText).
bool has_cif2_heading(const std::string& text);
std::string without_cif2_heading(const std::string& text);
std::string with_cif2_heading_line(const std::string& text);
// ADR-0134: the membership rows made true again after blocks were removed or replaced: a row naming no block goes, and
// an experiment left with one unlabelled block loses its row, as a reopen reads it.
void settle_experiment_datasets(Project& project);
// ADR-0134: refuses (IoError) a dataset of no experiment named as an experiment of several datasets: both would be
// saved as experiments/<name>.edi.
void require_distinct_experiment_files(const Project& project);
// The experiment holding the block `dataset` (an index into `project.experiments`), or -1.
int experiment_group_of(const std::vector<ExperimentGroup>& groups, std::size_t dataset);
// Declare that `datasets` (block names) form the experiment `name`, saved as experiments/<name>.edi with their blocks,
// replacing any earlier membership of each. A single dataset named as its experiment needs no row and gets none.
void set_experiment_datasets(Project& project, const std::string& name, const std::vector<std::string>& datasets);
// A copy of one of the project's experiments, for Duplicate experiment: everything it holds, its data included,
// but no fit result, under the first name of `<name>_copy`, `<name>_copy2`, … that no experiment of the project has
// (compared as a save compares names, without letter case). The caller adds it (Edit::create_experiment).
BraggPdExperiment experiment_copy(const Project& project, const BraggPdExperiment& experiment);
// The same for a structure, Duplicate structure: no experiment links to the copy (Edit::add_structure).
Structure structure_copy(const Project& project, const Structure& structure);
// A new project holding no structure and no experiment (`Project()` carries a default of each).
Project empty_project(const std::string& name, const std::string& description);

// The `.edi` text a save writes for one block of the project — the file crysta's writer produces,
// byte for byte, taken from a save into a scratch directory that is removed afterwards. A writer
// refusal (several structures, a calculation-only experiment) is thrown as the IoError
// save_project throws.
enum class BlockKind : std::uint8_t { PROJECT, STRUCTURE, EXPERIMENT, ANALYSIS };
std::string block_edi_text(const Project& project, BlockKind kind, const std::string& name = {});

// The instrument resolution as a project's reader admits it, the same check its load runs (crysta's loader holds the
// same rules): the CW line shifts' sum finite; the table kind exactly when there are knots, none under the crossover
// law; knots finite and strictly ascending with a Gaussian width of at least 0; and under the crossover law the
// polynomial quadratic and rates 0 and fixed. Throws DomainValidationError naming `where`.
void check_instrument_readable(const ExperimentBase& experiment, const std::string& where);
namespace detail {
// While one lives, an experiment read leaves the resolution and TOF domain checks to its caller so an instrument
// CIF can report all missing terms first. A resolution table column the read
// finds missing is listed in `missing_columns` instead of refused, so the caller can name every missing item at once;
// it never becomes a column of zeros.
struct DeferInstrumentCheck {
    DeferInstrumentCheck();
    ~DeferInstrumentCheck();
    std::vector<std::string> missing_columns;
    static DeferInstrumentCheck* current();
    DeferInstrumentCheck(const DeferInstrumentCheck&) = delete;
    DeferInstrumentCheck& operator=(const DeferInstrumentCheck&) = delete;

private:
    DeferInstrumentCheck* outer_;
};
}  // namespace detail

// The same texts for a caller that asks for several of one project: the project is saved at the first one and read
// from there for the rest. It is for one question about an unchanged project, never to keep.
class BlockTexts {
   public:
    explicit BlockTexts(const Project& project);
    ~BlockTexts();
    BlockTexts(const BlockTexts&) = delete;
    BlockTexts& operator=(const BlockTexts&) = delete;
    std::string text(BlockKind kind, const std::string& name = {});

   private:
    class Saved;
    const Project& project_;
    std::unique_ptr<Saved> saved_;
};

// ADR-0016: THE composition of an entity document's path from a datablock name — crysta's
// `datablock_key` (an empty name is `kind`'s default) and `entity_path`, reached through the
// adapter, so edi has no naming policy of its own. `kind` is "structure" or "experiment"; the
// result is `directory/<kind>s/<key>.edi`. Refuses (std::invalid_argument) a name outside the
// persisted-name domain.
std::string entity_path(const std::string& directory, const std::string& kind,
                        const std::string& name);
// Every file a save writes, in the loader's read order (project, structures, experiments,
// analysis), each as its path relative to the project directory and its text.
std::vector<std::pair<std::string, std::string>> project_edi_files(const Project& project);
/// Crysta's scan-run fingerprint of the persisted fit inputs.
std::string scan_template_identity(const Project& project);
std::string saved_scan_template_identity(const Project& project);
// A scan run record with its template identity `before` replaced by `after`, every other byte kept; empty when the
// record holds another (crysta::replace_scan_run_template).
std::optional<std::string> replace_scan_run_template(std::string_view record, std::string_view before,
                                                     std::string_view after);

struct ModeFamilyTextResult {
    bool consumed_reference = false;
    std::vector<std::string> rebased;
    std::vector<std::string> consumed_uncertainties;
};

// A Text tab's edit read as opening a project reads it (edi ADR-0017 §7): the project saved to a scratch
// folder, its file at `relative` replaced by `text`, and the folder loaded, every check of an open run on it.
// The project is not touched; the copy keeps its path. Throws the loader's refusal.
// A text that changes the observations of an experiment holding measured data is refused, unless `changed_data` takes the
// names of those experiments.
Project project_with_file_text(const Project& project, const std::string& relative, const std::string& text,
                               const WarningSink& on_warning = {},
                               std::vector<std::string>* changed_modes = nullptr,
                               ModeFamilyTextResult* mode_families = nullptr,
                               std::vector<std::string>* changed_data = nullptr);
// The same, each warning with its source file, so the caller can tell the applied file's warnings from others'.
Project project_with_file_text(const Project& project, const std::string& relative, const std::string& text,
                               const SourcedWarningSink& on_warning,
                               std::vector<std::string>* changed_modes = nullptr,
                               ModeFamilyTextResult* mode_families = nullptr,
                               std::vector<std::string>* changed_data = nullptr);

// The crystal system of a space-group setting, named by crysta (its resolver and
// per-setting freedom map); throws what crysta's resolver throws for an unknown setting.
std::string crystal_system_name(const SpaceGroup& space_group);
// The IT number of a space-group setting as crysta resolves it — the number crysta's writer writes
// when `_space_group.it_number` is absent; throws what crysta's resolver throws.
int space_group_it_number(const SpaceGroup& space_group);
// One setting of crysta's space-group table, as the app's space-group pickers list it.
struct SpaceGroupSettingName {
    int it_number = 0;
    std::string name_h_m;
    std::string coord_system_code;  // "" for IT 1 and IT 2
    int setting = 0;                // ordinal within its space group; 0 is the ITA default setting
};
// Every setting crysta resolves, by IT number and then in its table's order.
std::vector<SpaceGroupSettingName> space_group_settings();
// The setting a space-group edit chooses (the owner, 2026-10-06), so name, code and IT number never contradict
// one another: a name or an IT number takes that group's default setting (its lowest ordinal, the ITA one), a
// code the setting of `it_number` carrying it. Names compare without spaces. Empty when crysta's table has none.
std::optional<SpaceGroupSettingName> space_group_setting_for_name(const std::string& name);
std::optional<SpaceGroupSettingName> space_group_setting_for_number(int it_number);
std::optional<SpaceGroupSettingName> space_group_setting_for_code(int it_number, const std::string& code);
// Whether two Hermann-Mauguin names are one name, spaces aside.
bool same_space_group_name(const std::string& a, const std::string& b);
// A chosen setting written whole: the name, the code and the IT number, which is stored when `declare_number`
// or when the group already stores one. Assignments only.
void assign_space_group_setting(SpaceGroup& group, const SpaceGroupSettingName& setting, bool declare_number);
// The rotations of a space-group setting's operations in fractional coordinates (row-major), by operation id
// - 1, as crysta numbers them; throws what crysta's resolver throws for an unknown setting.
std::vector<std::array<int, 9>> space_group_rotations(const SpaceGroup& space_group);

// Write a Project back out as a `.edi` project directory (inverse of load_project: structures,
// experiments, analysis). Each bank's embedded `_data` loop is written back IFF present, so
// presence round-trips — a complete project stays complete, a model-only one stays model-only.
void save_project(const Project& project, const std::string& directory);
/// While it lives, keeps what a save on this thread left out: the correlations of a scan's start dataset whose file
/// name the saved table cannot hold (`mesuré.dat`).
class UnsavedCorrelations {
   public:
    UnsavedCorrelations();
    ~UnsavedCorrelations();
    UnsavedCorrelations(const UnsavedCorrelations&) = delete;
    UnsavedCorrelations& operator=(const UnsavedCorrelations&) = delete;
    /// What to tell the user of the last save; empty when it left out none.
    const std::string& note() const { return note_; }
    /// The writer's word on the save it made, to the innermost live one.
    static void say(std::string note);

   private:
    UnsavedCorrelations* outer_;
    std::string note_;
};

// The same for a copy kept in the background, to be opened again: every value has all its digits, so the copy
// calculates and can be fitted as the project, and nothing is calculated while it is written.
void save_project_copy(const Project& project, const std::string& directory);

// Save the project to `directory` and make it the project's directory (Project.path and
// metadata.path) — the binding's save_as rule: the last-modified time advances before the write and
// is restored if the write fails, and the directory is remembered only after it succeeds. The app's
// Save and Save as go through it.
void save_project_as(Project& project, const std::string& directory);
void save_project_as(Project& project, const std::string& directory,
                     std::vector<std::string>& migrated_results);

/// Make `directory` the project's place after a save there succeeded: its path, metadata path and scan data base move
/// together, and a linked scan folder takes the declaration the save wrote for it, so the next calculation and save
/// read the same folder (edi ADR-0069). Save as, the app's staged and adopted saves and Python share it.
void adopt_save_location(Project& project, const std::string& directory);

/// The file a linked experiment reads (`_data_source.path`) in a project at `project_root`.
std::string linked_data_file(const std::string& project_root, const std::string& data_path);
/// The same for `project`: from its folder, or from where it was unpacked while it has none.
std::string linked_data_file(const Project& project, const std::string& data_path);
/// Records the SHA-256 of each linked file outside the project's folder that has none recorded yet, a series' HDF5
/// file too, so every later archive write of the project keeps the file it was first written with (ADR-0069).
void record_linked_file_digests(Project& project);
/// The one read of an outside linked file whose SHA-256 an archive recorded (ADR-0069): a read-only copy of the bytes
/// that were checked, so a file changed or replaced afterwards never reaches a reader, and a fit reads one version
/// throughout. The file's size, modification time and change time are kept from the check and compared on each call;
/// when any of them moved, the file is hashed again. Throws IoError ("Data not found") when it is not there or not
/// the recorded file.
std::string checked_linked_file(const std::string& file, const std::string& digest);
/// Refuses an HDF5 series whose file outside the project is not the one its recorded SHA-256 names.
void require_recorded_series_file(const Project& project);
/// The start dataset of a DanMAX series whose file the user replaced by another one, whose name its points have: the
/// point of the same number there, or the first when it has fewer, read from the new file.
void start_series_at_new_file(Project& project);
/// The file an HDF5 series reads its points from when that file is an outside link with a recorded SHA-256: the
/// checked copy (checked_linked_file). Empty for any other series. Throws IoError when the file is not the recorded one.
std::string recorded_series_view(const Project& project);
/// The outside file and recorded SHA-256 recorded_series_view checks, for a reader that holds neither the project nor
/// its listing's path (a dataset read off the GUI thread). Empty for any other series.
std::pair<std::string, std::string> recorded_series_link(const Project& project);

/// Whether the experiment holds its measured data now: a powder its pattern, a single crystal reflection rows (its
/// list is there even when empty). A linked experiment that does not is waiting for its file.
bool holds_measured_data(const BraggPdExperiment& experiment);
// First observations can replace a calculation grid. A file or collection link already declares observations.
bool can_load_initial_measurements(const ExperimentBase& experiment);

// A type edit may reshape the grid and the instrument. A loaded measurement or calibration fixes the type.
inline std::string experiment_type_refusal(const ExperimentBase& experiment) {
    if (has_instrument_calibration(experiment)) {
        return "experiment '" + experiment.name + "' has a calibrated instrument; choose a new experiment to change its type";
    }
    if (!experiment.calculation_only || !can_load_initial_measurements(experiment)) {
        return "experiment '" + experiment.name + "' holds measured data, which fixes its type";
    }
    return {};
}
/// Why the project cannot keep reading the NeXus file at `path` as this experiment's data, or empty: its x is Q or d and
/// the file has no wavelength (constant wavelength) or d-to-TOF calibration (time of flight) to convert it. The
/// experiment's own would do it once, but a fit changes them, and the data would move when the project is opened again.
std::string moving_axis_refusal(const BraggPdExperiment& experiment, const std::string& path);
/// Whether the file at `path` has a GSAS BANK record in its header, whatever its name. Read as plain columns its
/// intensities would stay multiplied by the bin width and several banks would become one pattern, so every reader of a
/// pattern or of reflections asks this first. read_data_file reads such a file (edi/gsas_data.hpp, ADR-0136).
bool is_gsas_data_file(const std::string& path);
/// Why a project cannot link the file at `path` or read it in place, or empty: it is a GSAS data file, whose patterns are
/// converted when they are loaded and kept in the project. The text names the file `name`, when the one at `path` is a
/// copy of it.
std::string gsas_data_refusal(const std::string& path, const std::string& name = {});
/// The same for a diffractometer data file (edi/instrument_data.hpp, ADR-0141): Bruker, PANalytical, Rigaku, STOE or ILL.
std::string instrument_data_refusal(const std::string& path, const std::string& name = {});
/// The same for a Bruker data file only.
std::string bruker_data_refusal(const std::string& path, const std::string& name = {});
/// Whether the file at `path` is converted when it is loaded, so a project copies it and never links it: a GSAS data
/// file or a diffractometer data file (instrument_data_maker), by what it holds.
bool is_converted_data_file(const std::string& path);
/// The kind of measured data a file's name says it holds, by its extension in either case.
enum class MeasuredFileType {
    None,         ///< no measured data
    Text,         ///< columns of numbers: a pattern, or a single crystal's reflections
    Reflections,  ///< .int and .hkl, reflections only
    Hdf5,         ///< NeXus and HDF5 patterns
    Gsas,         ///< GSAS data files (gsas_data_extensions)
    Bruker,       ///< Bruker .brml files; a Bruker or STOE .raw file has GSAS's extension and is told by what it holds
    Panalytical,  ///< PANalytical .xrdml files
    Rigaku        ///< Rigaku .ras and .rasx files
};
/// The extensions of MeasuredFileType::Text and Reflections, with their dots.
const std::vector<std::string>& text_data_extensions();
/// The usual extensions of GSAS data files, with their dots. The reader goes by what a file holds (is_gsas_data_file).
const std::vector<std::string>& gsas_data_extensions();
/// The extensions of Bruker data files, with their dots. .raw is GSAS's too: the reader goes by what a file holds
/// (is_bruker_data_file).
const std::vector<std::string>& bruker_data_extensions();
/// The extensions of every diffractometer maker's data files (ADR-0141), with their dots: Bruker's and STOE's .raw, .brml,
/// .xrdml, .ras and .rasx. ILL's .dat is a text extension; such a file is told by what it holds.
const std::vector<std::string>& instrument_data_extensions();
MeasuredFileType measured_file_type(const std::string& name);
/// The one rule for which files of a folder are its measurements, for a folder on this computer and at a web address,
/// when it is loaded and when a linked one is listed again: every file but None. A folder loaded as powder data leaves out
/// Reflections too: FullProf writes them beside the patterns. A .raw file is left out by its name, as diffractometers write
/// binary files of that name beside their patterns. Which of them load is the reader's answer (folder_measurement_refusal).
bool is_folder_measurement(const std::string& name, SampleFormEnum sample);
/// The same for a file that can be read: a .raw file with a GSAS BANK record or a Bruker magic is a measurement too.
bool is_folder_measurement_file(const std::string& path, SampleFormEnum sample);
/// Either of the two for a file a saved project links, from this computer or downloaded: the project opens without those
/// data, keeps the link and says why, and its other links are read.
std::string linked_data_refusal(const BraggPdExperiment& experiment, const std::string& path);
/// Reads the linked file at `path` into `experiment` as its measured data, its declarations kept: a powder's pattern
/// or a single crystal's reflections. Throws IoError when it cannot be read, or holds several datasets (a FullProf
/// file's codes), which are copied into the project as separate experiments instead, or is refused by moving_axis_refusal. A powder grid is held to the
/// Ikeda-Carpenter domain (refuse_ikeda_carpenter_domain, naming `where`, else `path`) before the experiment takes it.
/// `uncertainties` takes what the reader says of the file's uncertainties, empty when nothing.
void read_linked_file(BraggPdExperiment& experiment, const std::string& path, const std::string& where = {},
                      std::string* uncertainties = nullptr);
/// Refuses an Ikeda-Carpenter experiment outside crysta's profile domain over its own time-of-flight grid, as every
/// load does: throws IoError naming `where`. Nothing for any other profile.
void refuse_ikeda_carpenter_domain(const BraggPdExperiment& experiment, const std::string& where);
/// The same check over a grid the experiment is about to take (a linked file, a scan's template or
/// shown dataset, a load), so every way a grid arrives refuses alike: nothing for an experiment
/// without a time-of-flight calibration yet (its linear and quadratic terms both 0), which is
/// checked when it gets one.
void refuse_ikeda_carpenter_grid(const BraggPdExperiment& experiment, const PdDataBase& data,
                                 const std::string& where);

/// `name`, a path inside the project, with '/' between its parts: a Windows caller may pass '\\', which no file name
/// holds (safe_names.cpp reserves it), so both separators name the same file.
std::string project_relative_name(std::string name);

/// Whether a save writes `relative` (a '/'-separated path inside the project) again instead of carrying it: the
/// writer's own boundary, as crysta's linked-data ADR states it; a staged save checks what it carried against it
/// (edi ADR-0069).
bool save_regenerates(const std::string& relative);
/// What a save keeps of a `project.edi` text as it was: everything but the fields the writer writes itself.
std::string carried_project_record(const std::string& text);
/// One item of a project record as crysta reads it: its tag (empty for a loop, a comment or a blank line), its
/// value as written (quotes kept) or its text field's lines. Every reader of a project record takes its items from
/// project_record_items, crysta's one tokenizer, so text inside a value is never read as a tag.
struct ProjectRecordItem {
    std::string tag;
    std::string value;
    bool text_field = false;
    bool text_closed = true;
    std::vector<std::string> text;
    std::size_t line = 1;  ///< of its tag, from 1
};
std::vector<ProjectRecordItem> project_record_items(const std::string& text);

// After a save, the open project takes what its saved files hold, exactly what a reopen of `directory` reads: each
// parameter's value and s.u., which the IUCr rule rounds, and the coefficients of the correlation rows the save wrote,
// rounded too; a scan's template then reads its pairs from those rows. Nothing is recalculated; whether anything
// changed. A report saved next stays current after the project is reopened. A project still being built (no
// structure yet, or an experiment without data) is read back as written; a save that cannot be read back throws IoError.
bool adopt_saved_values(Project& project, const std::string& directory);
// The same from `saved`, a project already holding what the files hold (a staged save's copy), with the fit's
// agreement records: no file is read or written. Whether anything changed.
bool adopt_values(Project& project, const Project& saved);

// The save sequence after a successful write of `project` to `directory`, the same on every surface (edi ADR-0052):
// adopt_saved_values, then, when the project holds results (calculated here, or read from its file), calculate
// it from the adopted values and write it again, so the files, the open project and a reopen agree, the calculated
// pattern and R factors included; a project without results whose values changed is written again too, so what the
// save derives from those values follows them. Returns whether any value changed. A project still being built is
// adopted the same way. After a rewrite, verifies parameter values/s.u.s and bank settings from the final
// original files. Throws IoError when readback fails or disagrees with the adopted scientific inputs. `rewritten`,
// when given, gains the carried files a second write changed (a scan's run record), as save_project_as reports them.
bool adopt_saved_project(Project& project, const std::string& directory, std::vector<std::string>* rewritten = nullptr);
/// Save `project` over its own folder, `directory`, so that folder never holds less than the settled state: the
/// sequence above runs in a scratch folder (a scan's data are read where they are, not copied), and only its result is
/// written, once. A refusal before that leaves the folder as it was.
void save_settled_project(Project& project, const std::string& directory);
/// save_settled_project of `copy`, a copy of `project`, over the project's own files in `directory`. Refused, naming the
/// files, when another program changed them since `project` was opened or last saved (project_files.hpp), unless
/// `overwrite`; `advice` ends that refusal.
void save_copy_in_place(const Project& project, Project& copy, const std::string& directory, bool overwrite,
                        const std::string& advice);
/// What a command says to do about such a refusal.
inline constexpr const char* kOverwriteCommand =
    "Run the command again: it then reads the changed files. With --overwrite it saves even when they change meanwhile";
/// save_copy_in_place over the project's own folder, with its last-modified time advanced. Throws with the project as
/// it was when the save fails.
void save_project_in_place(Project& project, bool overwrite = false);
/// The same after a fit: `outcome` takes what the save recorded (take_saved_outcome), so report the fit after it.
/// A fit refused that way is kept (keep_fit_beside).
void save_fitted_project(Project& project, FitResultBase& outcome, bool overwrite = false);
/// A finished fit is not lost with a refused save: the fitted project is saved into a new folder beside `place`, its
/// folder or archive, named after it with `-fitted`. Returns the refusal to give, which names that folder.
/// With `outcome`, the results files of the fit held for it are written into the copy too.
std::string keep_fit_beside(const Project& project, const std::string& place, const ChangedElsewhere& refusal,
                            const FitResultBase* outcome = nullptr);
/// Take what `settled`, a copy of `project` that went through the save sequence (adopt_saved_project), holds: its
/// values and its calculated columns, records and geometry, assigned field by field so every object of `project`
/// stays where it is. Reads and writes no file.
void adopt_settled_project(Project& project, const Project& settled);

// The delegated write — converts the model and calls crysta::save_project. Implemented in
// the adapter (the one crysta-touching TU); edi-only signature (ADR-0003). With `source`, the
// project's files are carried from that folder instead of its own, and no scan data with them.
// What the files are for: the project itself, a copy (save_project_copy), or a text to show, rounded as a save rounds
// but without calculating whether the rounded values still calculate.
enum class SaveFor { Project, Copy, Text };
void save_project_via_crysta(const Project& project, const std::string& directory,
                             const std::string* source = nullptr,
                             std::vector<std::string>* migrated_results = nullptr,
                             SaveFor purpose = SaveFor::Project);
void remember_saved_scan_names(Project& project);
enum class SavedScanFile { Other, PointResults, BankResults };
// Write a staged file, translating the headers of retained result tables when needed.
/// ADR-0137: the one in-place writer of project files, crysta's project write set. Replaces every (file, text) of
/// `files` inside the project folder `root`, or none of them, one writer at a time, through a run folder private to
/// this writer; `based_on`, when given, holds the bytes each new text was made from, and a file that no longer holds
/// them refuses the set unless `rebase(index, what it holds now)` gives the same new text. Throws
/// std::invalid_argument, naming any file a refusal could not put back.
/// `check`, when given, runs under the lock before anything moves and throws to refuse the set.
void replace_project_files(const std::string& root, const std::vector<std::pair<std::string, std::string>>& files,
                           const std::vector<std::string>& based_on = {},
                           const std::function<std::string(std::size_t, const std::string&)>& rebase = {},
                           const std::function<void()>& check = {});
/// ADR-0137: the lock every writer and every load of the project folder `root` holds, kept outside the project so a
/// folder swap at that path keeps it. Held until the last copy of the result goes; a thread holding it takes it again
/// at once. Throws when it cannot be taken.
std::shared_ptr<void> lock_project(const std::string& root);
/// ADR-0137: the locks of several project folders, taken in the one order every saver uses, so two writers each
/// needing two projects never wait on each other.
std::shared_ptr<void> lock_projects(const std::vector<std::string>& roots);
/// ADR-0137: puts the folder `staged` (beside `root`, on the same disk) in place of the project folder `root` through
/// crysta's journalled folder swap, the project's lock held by the caller: until the new folder is in place the
/// earlier one stays under the swap's journal, so a stop leaves it where the next lock holder puts it back.
/// `check_previous` runs on the earlier folder once it is aside and throws to put it back. An earlier project with a
/// folder this user may not write into is refused before anything moves. Throws.
void publish_folder(const std::string& staged, const std::string& root,
                    const std::function<void(const std::string&)>& check_previous = {});
/// ADR-0137: replaces every (file, text) of `files` and takes away every file of `removed` that is there, inside the
/// project folder `root`, as one journalled write set under the project's lock: all of it or none, and a stop leaves
/// what the next load settles. Throws.
void change_project_files(const std::string& root, const std::vector<std::pair<std::string, std::string>>& files,
                          const std::vector<std::string>& removed);
/// ADR-0137: moves the project folder at `root` aside under crysta's folder-swap journal, for a caller that then puts
/// a new folder at `root` in one move, the lock held by the caller. Dropping the result before finish_project_aside
/// puts the earlier folder back when nothing is at `root`; a stop leaves it for the next lock holder. Throws.
std::shared_ptr<void> set_project_aside(const std::string& root);
/// The new folder is in place at the root given to set_project_aside: the earlier one goes.
void finish_project_aside(const std::shared_ptr<void>& aside);
/// ADR-0137: settles, under the project's lock, a write set a stopped writer left part way in `root`; throws, keeping
/// its record, when it cannot.
void recover_project_writes(const std::string& root);
/// Where a project folder opened from `directory` is: where a link at `directory` itself leads, else as given.
std::string real_project_folder(const std::string& directory);
/// Whether a save of the project folder `path` was stopped while it swapped folders, its earlier project kept beside
/// that name. Only looks: recover_project_writes, which an open runs, puts the project back. `unlisted`: the answer for
/// a folder whose entries cannot be read.
bool stopped_save_beside(const std::string& path, bool unlisted = false);
/// Settles everything a stopped writer left part way in the project at `root`, as a load does before it reads: the
/// write set (recover_project_writes), then an interrupted results publication. A reader that looks at the files before
/// it loads calls this first, so it looks at what the load reads. Throws when either cannot be settled.
void settle_project(const std::string& root);
bool write_staged_scan_file(const Project& project, const std::filesystem::path& path,
                            const std::string& text, SavedScanFile kind);
/// The bytes write_staged_scan_file writes for `text`, for a writer putting them through a write set.
std::string scan_file_text(const Project& project, const std::string& text, SavedScanFile kind);
// The fit's agreement records (each bank's, its phases' and every bank's together) recomputed by crysta from the
// project's values, with due background estimates deferred, as a save that adopted rounded values keeps them. A project
// holding no fit result, or one crysta cannot calculate, is left as it is. Whether a save asks for it at all is decided
// in settle_save.
void refresh_agreement_records(Project& project);
// The sentence that tells FitResultBase::results_problem: the scan's results that were kept, or why the table is old.
std::string results_problem_text(const std::string& problem);
/// While the returned object lives, this thread's calculations repeat no warning the calculation behind `project`'s
/// results gave, for a save that calculates its rounded values again.
std::shared_ptr<void> hold_known_warnings(const Project& project);

// The project's report as a CIF, written by crysta from the project a save would write: every item under its default
// CIF name, values with their s.u. Throws std::invalid_argument when crysta cannot convert the project.
std::string cif_report_text(const Project& project);
// Structure `index` alone, as that report writes it: no experiment, fit or relation of the project goes with it. Throws
// std::invalid_argument for values of a fit that ended with a negative surface roughness factor.
std::string cif_structure_text(const Project& project, std::size_t index);

// Save report's write (ADR-0036 §7): `reports/report.edi` of `directory` alone, from the project's report settings and
// saved-report rows, when its text changes, through crysta's writer; whether it wrote.
bool save_report_settings(const Project& project, const std::string& directory);

// The report settings as `reports/report.edi` states them, each one the project leaves at its default written out with
// that value, and the saved-report rows: what the Report page's Text tab shows, never empty. crysta writes the text.
std::string report_settings_text(const Project& project);
// What an apply of `text`, a new text of the project file `relative`, would not apply as given, each item by its current
// name in lower case: the items `read` (the project read with it) does not write back, which an apply would lose, an
// output item counting only when `current` (the file now) holds it; and the items given more than once.
/// An item a text states that the read does not write back, or one its block states twice: the name as given, the
/// block it is in (its index among the text's blocks and its name, empty for a file of one block) and the line of that
/// block's text, counted as the reader counts it (the file's CIF 2.0 heading first), the item is on.
struct UnappliedItem {
    std::string name;
    std::string block_name;
    int block = 0;
    int line = 0;
};
struct UnappliedItems {
    std::vector<UnappliedItem> unknown;
    std::vector<UnappliedItem> repeated;
};
/// Every tag of `text` (an item name as the reader names it, in lower case) with its block and line, as the lexer
/// reads it: a comment or a value spelling a tag is none. `block` says the file is a structure's or an experiment's.
std::vector<UnappliedItem> text_tag_items(const std::string& text, bool block);
/// What the reader says of a text: its refusal, or its warnings.
using TextReader = std::function<std::vector<std::string>(const std::string& text)>;
/// Where the reader's `refusal` of `text` belongs when it names no line itself (a value is checked after the lexer): the
/// one change from `current`, the file as it is now, which reads. Of several, the one without which `read` no longer says
/// it. The place counts as `text_tag_items` counts; empty when no one change is the reason, or without `read`.
std::optional<UnappliedItem> text_refusal_item(const std::string& text, const std::string& current,
                                               const std::string& refusal, bool block, const TextReader& read = {});
/// The reader's refusal of `text` read as one block of the file `where` (an experiment's when `experiment`), or empty
/// when it reads: how the Text tab tells which block of a file of several a refusal names its line in.
std::string text_block_refusal(const std::string& text, const std::string& where, bool experiment);
UnappliedItems unapplied_items(const Project& read, const std::string& relative, const std::string& text,
                               const std::string& current,
                               const ModeFamilyTextResult& mode_families = {});

// A report setting's value checked by crysta's rules, as a file states it (ADR-0036 §7): `tag` is `_report.<item>`,
// `_correlation_chart.threshold` or `_pattern_chart.x_axis`, `value` its text. Throws std::invalid_argument naming the
// item for a value it does not take, or for a tag that is not a report setting.
void check_report_setting(const std::string& tag, const std::string& value);

// The project's relations checked by crysta (a refusal is a DomainValidationError carrying crysta's
// `crysta.domain.constraint_*` codes), every parameter marked with its dependence, and a dependent's
// free flag cleared with crysta's `crysta.domain.dependent_free_ignored` warning to `warn`. The loader
// runs it with `from_file`, where a constrained dependent's bracket is the uncertainty crysta saved
// with it, so one holding a nonzero s.u. loses its free flag without the warning; so does every edit
// of the relations, without `from_file`.
void refresh_relations(Project& project, const WarningSink& warn = {}, bool from_file = false);

// What an .edi text holds by its tags, read with the loaders' own tokenizer (a comment or a quoted text is no tag) and
// every admitted spelling: an experiment (an experiment type), a structure (a cell and no experiment type), or neither
// (a project record, an analysis, text that does not read).
enum class EdiTextKind : std::uint8_t { Other, Structure, Experiment };
EdiTextKind edi_text_kind(const std::string& text);

// Every dependent (a cell sibling, a special-position follower, a constrained parameter) set from
// its relation at the model's current independent values by crysta's one applier, values only.
// Implemented in the adapter (the one crysta-touching TU, ADR-0003). Returns false and changes
// nothing when the model cannot be converted or its relations do not hold; a calculation says why.
bool apply_relations(Project& project);

// The same, refusing instead: crysta's refusal (a relation that cannot hold, a value outside its
// range) propagates, and the model is unchanged. A read that needs the completed values, such as a
// geometry, calls it.
void complete_relations(Project& project);

namespace detail {
bool has_magnetic_moments(const Project& project);
// An edit can repair an incomplete graph, but it cannot write a moment outside its range.
void complete_edit_relations(Project& candidate);
bool has_magnetic_mode_families(const Project& project);
// The completed candidate must preserve the admitted mode bases it changes (ADR-0078).
void check_mode_amplitude_edit(const Project& before, const Project& candidate);
void check_structure_mode_edit(const Structure& before, const Structure& candidate);
void check_mode_amplitude_save(const Project& project);
}  // namespace detail

// The one check of a project's whole constraint graph (every alias resolves, no parameter has two writers, no
// cycle, every value holds): empty when it holds, else crysta's message. A user's edit and the magnetic Add are judged
// by it alike. The project is not changed.
std::string relation_problem(const Project& project);
// crysta's code for a constraint between displacement values of two kinds, such as a B and a U (ADR-0024).
inline constexpr const char* kMixedDisplacementCode = "crysta.domain.constraint_displacement";
// What is said of such constraints: crysta's message on each, that a project opens as saved when it was read so, and
// what waits. Led by the code, which makes it a warning in Python.
std::string mixed_displacement_text(const std::vector<Diagnostic>& mixed, bool opened);
// Every problem the same check reports, each as crysta renders it (a conversion failure as one): what Add compares
// as a multiset, so a new problem behind a retained one is still seen.
std::vector<std::string> relation_problems(const Project& project);
/// The ids a constraint's expression uses, also of one that cannot be parsed.
std::vector<std::string> constraint_aliases(const std::string& expression);
// The problems of `after` that `before` does not hold, each occurrence counted: what a change adds. A problem held
// before is the user's to repair and does not refuse the change.
std::vector<std::string> added_problems(std::vector<std::string> before, const std::vector<std::string>& after);

// Undo's half: apply_relations, then each dependent's e.s.d. back to the one it held before the
// fit (kept in memory by the fit's write-back, or seeded by the loader from a legacy file); one in
// `restored`, which its own start row gave back, keeps that.
void restore_dependents(Project& project, const std::set<const Parameter*>& restored = {});

// Review-9 F1 — the lossless prior-state property on edi's own paths (implemented in the
// adapter, ADR-0003). rebalance_positional_fit_state runs between write_back and the
// completions: it moves the basic's snapshot onto the designated axis (the representative
// when free, else the first free axis — one snapshot per basic), lands the fitted e.s.d. on
// the declared free axes only, and puts a fixed representative's own uncertainty presence
// back. restore_positional_dependents is undo's positional pass: a restored snapshot axis
// derives its basic back onto the representative sign-correctly, free tied axes that did not
// restore their own snapshot take the restored uncertainty, and fixed axes are never touched;
// restore_dependents then completes the values.
void rebalance_positional_fit_state(Structure& structure);
void restore_positional_dependents(Structure& structure,
                                   const std::set<const Parameter*>& restored);

// Review-9 (the start_tied mirror): resolve each loaded _fit_parameter row's free tied companions
// and seed their esd-only snapshots — from the row's start_tied token when the file carries the
// column ('), else from each companion's own coordinate su (under the keep-prior rule that IS the
// prior). A token contradicting the model's free tied set refuses. Implemented in the adapter
// (ADR-0003);
// `where` names the analysis file for error messages.
struct TiedStartRow {
    Parameter* parameter = nullptr;
    bool none = false;  // its `.` cells are no uncertainty (`_fit_start_state`), not an unknown one
    std::optional<std::string> tied;
};
void seed_positional_start_companions(Project& project, const std::vector<TiedStartRow>& rows, const std::string& where);

// Review-10 F2: the loader's own numeric rule — finite, full-token, classic-locale — exported
// so every serialized number the adapter parses (the start_tied payload) crosses the SAME
// boundary as every other number in the format; throws the loader's structured errors.
double parse_edi_double(const std::string& text, const std::string& where);
/// A parameter's value as a file writes it: `5.1` is fixed, `5.1(2)` free with its uncertainty, `5.1()` free without one.
/// Any other text is refused, naming `where`.
Parameter parse_edi_parameter(const std::string& text, const std::string& where);

// Review-8 F4: the ruled absorption family contract at the MUTATION boundary — the one
// spelling shared with the loader. "none" clears the coefficient body (a typed family's
// parameters exist only when the type says so); "cylinder" keeps declared coefficients and
// supplies a missing one as the owner's general default ("0" ⇒ A ≡ 1); any other token throws
// std::invalid_argument. The factory and the public type setter route every supported
// selection through this, so a mutated model always matches what both loaders accept.
void apply_absorption_family(AbsorptionBase& absorption, const std::string& token);
// The surface roughness model switched to `token`, its two parameters started at 0 when they hold no value yet; the other
// model's keep theirs. An unknown word throws std::invalid_argument. The loader and the selector share it.
void apply_surface_roughness_type(SurfaceRoughnessBase& roughness, const std::string& token);
// A single crystal's extinction switched to `token`: the items of that type kept, a missing one
// started at 0 (a missing distribution Gaussian), the rest removed; an unknown type throws
// std::invalid_argument. The loader, the app's selector and the Python `type` setter share it.
void apply_extinction_type(ExtinctionBase& extinction, const std::string& token);

// Undo the last fit (diffraction-lib `undo_fit`, the single-level pre-fit snapshot). Restores each
// parameter carrying persisted start state to its start_value/start_uncertainty, clears the snapshot,
// and reports the structured outcome; with no persisted state it reports was_no_op and changes NOTHING
// (a second undo is a reported no-op by construction). Lives beside the loader because the snapshot is
// persistence state (the analysis.edi _fit_parameter loop); crysta's crysta/analysis.hpp mirrors it.
// An undone model is the PRE-FIT model, so a restoring undo refreshes the stored calculated pattern
// with it — refresh_calculated_pattern(), last, under the same was_no_op guard; an undo that restores
// nothing still changes nothing.
struct UndoFitOutcome {
    std::vector<std::string> restored_parameters;  // fit-state slot ids, walk order
    bool was_no_op = false;
};
UndoFitOutcome undo_fit(Project& project);
// Undo_fit without its last step, the refresh of the stored calculated pattern — for a caller that
// calculates elsewhere (the app's worker). Restores exactly what undo_fit restores.
UndoFitOutcome restore_fit_start(Project& project);
// The last fit's result record (`_fit_result` and each experiment's `_fit_result_bank` share).
// `copy_fit_result` writes `from`'s onto `to`, a project `from` was copied from (experiments by position);
// `clear_fit_result` leaves none. An undo clears it (restore_fit_start), as diffraction-lib's undo does.
void copy_fit_result(Project& to, const Project& from);
// One experiment's share of the last fit (its `_fit_result_bank` row and its phases' `_fit_result_phase` rows),
// from its counterpart in another copy of the project.
void copy_fit_share(ExperimentBase& to, const ExperimentBase& from) noexcept;
void clear_fit_share(ExperimentBase& experiment);
// Everything the last fit left on `copy`, a copy of `original` that no fit has seen: the shares above, the uncertainties
// the fit gave and its start values. Values, free flags and uncertainties that came with a file stay. `project` holds
// the original (null for one no project holds); its fit's list says what that fit varied.
void drop_fit_results(ExperimentBase& copy, const ExperimentBase& original, const Project* project);
void drop_fit_results(Structure& copy, const Structure& original, const Project* project);
void clear_fit_result(Project& project);
// `tag` when its category belongs only to a powder pattern, which a single crystal refuses by name; else empty.
// crysta's list, the one both loaders refuse from.
std::string single_crystal_forbidden_tag(const std::string& tag);
// ADR-0034 I6: a table's rows as a save writes them: numbered 1, 2, … in pair order, `deterministic`, the pair's two
// names and the coefficient, `file` naming the scan file (empty for a single fit).
std::vector<FitParameterCorrelation> correlation_rows(const CorrelationTable& table, const std::string& file);
// ADR-0034: a scan file's new results into a fit record: its bundle by file, with the rows read for the file dropped
// (I7) and, for the template file, the saved rows made from its table (I6), the other files' read rows moving to their
// bundles (hold_template_rows). The cost is the record's own rows, not the scan's pairs.
void adopt_scan_file_result(FitResultRecord& record, const std::string& file,
                            std::shared_ptr<const ScanFileResult> result, const std::string& template_file);
// ADR-0034: a scan record once its template's fit changed. The saved loop holds `template_rows`, the template's rows,
// and each other file's rows in `rows`, as read, move into that file's bundle, unless a fit gave the file one. A read
// row so keeps its id however the template's rows are numbered (I6, I7). Rows of the template file and rows naming no
// file are dropped.
void hold_template_rows(FitResultRecord& record, const std::vector<FitParameterCorrelation>& template_rows,
                        const std::vector<FitParameterCorrelation>& rows, const std::string& template_file);

// Correlation pairs as a record holds them (FitResultRecord::correlations), each keeping its id; a pair with no id, or
// with one an earlier pair took, gets the first free number of 1, 2, … (diffraction-lib numbers its
// `_fit_parameter_correlation` rows so).
std::vector<ItemVec<FitParameterCorrelation>::Ptr> numbered_correlations(
    const std::vector<FitParameterCorrelation>& pairs);

// Build one entity from text (diffraction-lib `StructureFactory.from_cif_str` /
// `ExperimentFactory.from_cif_str`), a CIF or a `.edi` text, by the check above. `where` names the
// text in a refusal (the path, for a file), and crysta's reports go to `on_warning`, else to
// stderr. Fails closed (IoError) as the directory loader does.
Structure structure_from_edi_text(const std::string& text, const std::string& where = "<from_cif_str>",
                                  const WarningSink& on_warning = {});
BraggPdExperiment experiment_from_edi_text(const std::string& text,
                                           const std::string& where = "<from_cif_str>",
                                           const WarningSink& on_warning = {});

/// The type of a new experiment, by its `.edi` tokens (`_experiment_type.*`).
struct ExperimentTypeTokens {
    std::string sample_form = "powder";
    std::string beam_mode = "constant wavelength";
    std::string radiation_probe = "neutron";
    std::string scattering_type = "bragg";
};

/// Every experiment type crysta computes (crysta::supported_experiment_types): the combinations the type selectors
/// offer, each option of one selector allowed only where some type combines it with the other selectors' choices.
std::vector<ExperimentTypeTokens> supported_experiment_types();

/// A new experiment without measured data: a simulation over its beam mode's default calculation grid
/// (`_data_range`, so calculation_only), linked to `structure_id` at scale 1 when that is not empty, with
/// default instrument and peak values and every parameter fixed. Built from `.edi` text by the one
/// experiment builder, so a type token or a name the loader refuses is refused here with its message
/// (IoError).
BraggPdExperiment simulation_experiment(const std::string& name, const ExperimentTypeTokens& type,
                                        const std::string& structure_id);
/// The same, linked to each of `structure_ids` at scale 1 (Create experiment links every structure).
BraggPdExperiment simulation_experiment(const std::string& name, const ExperimentTypeTokens& type,
                                        const std::vector<std::string>& structure_ids);

/// The rows of a plain two- or three-column data file `x y [σ]`, read by crysta's plain-data reader, and what
/// it dropped or changed: lines that are not two or three numbers, rows with y <= 0, repeated
/// x, rows moved by the sort, and rows whose σ was derived from y. Throws IoError when the file cannot be read or
/// keeps no row.
// Instrument values a data file gives (a NeXus file's wavelength or bank calibration, ADR-0130), in edi's units;
// each preset the loaded experiment's field when present. A plain text file gives none.
struct InstrumentPreset {
    std::optional<double> wavelength;          // Å
    std::optional<double> wavelength_2;        // Å, an X-ray tube's second line, given with its ratio
    std::optional<double> wavelength_2_to_1_ratio;  // 0 when the file says the beam has one wavelength
    std::optional<double> d_to_tof_offset;     // µs
    std::optional<double> d_to_tof_linear;     // µs/Å
    std::optional<double> d_to_tof_quadratic;  // µs/Å²
    std::optional<double> d_to_tof_reciprocal; // µs·Å
    std::optional<double> twotheta_bank;       // degrees
};
struct PlainDataRows {
    std::vector<double> x;
    std::vector<double> y;
    std::vector<double> sigma;
    std::size_t skipped = 0;
    std::size_t nonpositive = 0;
    std::size_t duplicates = 0;
    std::size_t reordered = 0;
    std::size_t derived = 0;
    InstrumentPreset preset;
    // Of the bank, as the file gives them (ADR-0134).
    std::optional<double> declared_angle = std::nullopt, declared_difc = std::nullopt;
    // A NeXus or GSAS file of several banks: this pattern is the first bank's, `bank` its label (bank<k> for a
    // data_bank<k> group or a GSAS bank, else the group's name), and `banks` the others, each loaded as a block named
    // `<name>_<label>`. Empty otherwise.
    std::string bank{};
    std::vector<PlainDataRows> banks{};
    // A NeXus axis kept as it is for the popup ("Q" or "d"); empty when converted (DataKind::defer_axis).
    std::string pending_axis{};
    std::size_t unweighted = 0;  // a GSAS file's points with a positive intensity and no uncertainty, left out
    std::vector<std::string> x_text{};  // each x as a text file writes it (PdDataBase::axis_text)
    // What the reader did with the uncertainties the file gives, in crysta's words: the column counts as missing, points
    // were left out of the fit, or wider bins would help. Empty when there is nothing to say.
    std::string uncertainties{};
};
PlainDataRows read_plain_data(const std::string& path);
/// Whether a pattern holds nothing but zeros, as one measured with the beam off does: shown, and used by no fit.
bool only_zero_counts(const std::vector<double>& intensity);

/// What the app and Python say after a load that converted a file as PlainDataLoad::bin_counts.
inline constexpr const char* kGsasBinCountsNote =
    "GSAS time-of-flight data: the intensities were taken as counts per bin, and they and their uncertainties were divided by "
    "the bin widths. Some exports hold other units: see Data formats in the user guide.";
/// A plain-data file read into an experiment (Load data): the experiment as it was, with the file's rows as
/// its measured data, so its type, instrument, peak, background and excluded regions stay.
struct PlainDataLoad {  // NOLINT(bugprone-exception-escape): an experiment's move may throw, by the model's rule.
    BraggPdExperiment experiment;
    std::string file_name;  // the file's own name, without its directory
    std::size_t points = 0;
    std::size_t skipped = 0;
    std::size_t nonpositive = 0;
    std::size_t duplicates = 0;
    std::size_t reordered = 0;
    std::size_t derived = 0;
    // Further detector banks of a NeXus or GSAS dataset, or further datasets of a FullProf reflection file.
    std::vector<BraggPdExperiment> more{};
    // Of `experiment` and each of `more`: whether it is the dataset it was read for, or a bank of it, with other data.
    std::vector<bool> continued{};
    std::size_t unweighted = 0;  // FullProf reflections or GSAS points with an su of 0, read past
    std::vector<std::size_t> skipped_lines{};  // a plain reflection file's lines that are not reflections
    std::vector<std::int32_t> dataset_codes{};  // reflection dataset codes, in returned experiment order
    std::optional<std::string> banked_dataset{};  // the dataset name before adding bank suffixes
    bool bin_counts = false;  // a GSAS time-of-flight file: taken as counts per bin and divided by the bin widths
    bool calibration_left_out = false;  // a GSAS file's banks took none of the experiment's calibration
    // A GSAS file's banks took none of the detector settings of an experiment without a d-to-TOF calibration, and it had some.
    bool settings_left_out = false;
    bool start_angle = false;  // a GSAS time-of-flight file gives no angle for some bank, which keeps the start value
    // PlainDataRows::uncertainties; of several banks each different one, with its bank. Of reflections, whose uncertainties
    // are never changed: that they are all alike or practically zero.
    std::string uncertainties{};
    // Of `experiment` and each of `more`, when it is loaded over measured data: what became of its d-to-TOF conversion
    // (ADR-0134), by item, where the file holds another number.
    struct Calibration {
        std::vector<std::string> kept{};                          // given by a fit, so the file's was left
        std::vector<std::pair<std::string, double>> replaced{};  // the value before the file's
    };
    std::vector<Calibration> calibration{};
};
/// A dataset's detector banks by their names in the file (`bank1`), and whether the file becomes a new experiment beside it.
struct DatasetBanks {
    std::map<std::string, std::shared_ptr<const BraggPdExperiment>> blocks{};
    bool separate = false;
    // The experiment was made for this file: its settings are every bank's, not those of one detector.
    bool made_for_file = false;
    // By block, the terms of its d-to-TOF conversion that a fit gave, by item, each with the uncertainty of that fit: a
    // file loaded over the block leaves them. Empty for a new experiment.
    std::map<std::string, std::map<std::string, crysta::Uncertainty>> fitted{};
};
/// The terms of `experiment`'s d-to-TOF conversion a fit gave, for DatasetBanks::fitted.
std::map<std::string, crysta::Uncertainty> fitted_conversion(const Project& project, const BraggPdExperiment& experiment);
/// The banks of the dataset `experiment` is a block of, as their blocks are named (`<dataset>_bank1`): empty when it is no
/// dataset of several banks. With `separate`, as a new experiment starts from them (experiment_copy).
DatasetBanks dataset_banks(const Project& project, const BraggPdExperiment& experiment, bool separate = false);
/// Whether a datablock name can name its saved file (crysta's rule: ASCII letters, digits, `_` and `-`, and not
/// a Windows reserved device name).
bool persistable_name(const std::string& name);
/// `experiment` with the rows of the plain-data file at `path` as its measured data. With `take_file_name`,
/// the experiment is renamed to the file's name without its extension, when that name can be saved (the caller
/// still checks it against the project's other names). Throws IoError when the file cannot be read or keeps no
/// row.
PlainDataLoad experiment_with_plain_data(const BraggPdExperiment& experiment, const std::string& path,
                                         bool take_file_name);
/// Same reader and assembly, with an internal approved-byte reader path and the original source path
/// for file identity/naming. A reflection capture must preserve the source's case-insensitive
/// .int/plain suffix class; mismatch refuses before reading. No second parser or input authority is introduced.
/// `banks` are the detector banks whose calibration and profile a GSAS file of several banks keeps (dataset_banks).
/// Throws when it has none, the experiment is calibrated, and the file does not show which bank that is for; a new
/// experiment (DatasetBanks::separate) takes the file's values instead.
PlainDataLoad experiment_with_plain_data(const BraggPdExperiment& experiment, const std::string& reader_path,
                                         const std::string& source_path, bool take_file_name, const DatasetBanks& banks = {});
/// The same in two steps, so Load data can parse off the GUI thread and assemble on it (edi ADR-0089 point 7):
/// read_data_file parses the file for a kind of experiment, a powder pattern's rows or a single crystal's
/// reflections read for its beam mode; experiment_with_read assembles the rows on the experiment given then.
/// read_fits says whether that experiment still takes what was read.
struct DataKind {
    bool reflections = false;  // a single crystal's reflections, not a powder pattern
    BeamModeEnum beam_mode = BeamModeEnum::CONSTANT_WAVELENGTH;  // what the reflection reader takes
    // The experiment's wavelength and d-to-TOF conversion, which turn a NeXus Q or d axis into its x when the file
    // gives none (ADR-0130, S7).
    InstrumentPreset known;
    // The app's load, whose popup asks for what a conversion lacks: a NeXus Q or d axis with neither the file nor the
    // experiment giving the value that converts it is kept as it is (ExperimentBase::pending_axis) instead of refused.
    bool defer_axis = false;
};
DataKind data_kind(const BraggPdExperiment& experiment);
/// Turns a pattern a load kept in its file's axis (ExperimentBase::pending_axis) into the experiment's x with the
/// experiment's own wavelength or d-to-TOF conversion, as a NeXus read does; nothing when none is pending. Throws
/// naming the value still missing or a point the wavelength does not reach.
void convert_pending_axis(BraggPdExperiment& experiment);
/// The experiment's own wavelength and d-to-TOF conversion, each left empty while it is the start value nobody set
/// (ADR-0126) or zero: what a NeXus axis conversion falls back on.
InstrumentPreset experiment_calibration(const BraggPdExperiment& experiment);
struct ReflectionRead;
struct DataFileRead {
    std::string source_path;  // the user's file, for its name
    DataKind kind;            // what it was read for
    PlainDataRows pattern;
    std::shared_ptr<const ReflectionRead> reflection;
    bool gsas = false;  // a GSAS file's pattern, whose x and intensities depend on the beam mode it was read for
    bool instrument = false;  // a diffractometer data file's pattern (ADR-0141), read only at constant wavelength
};
DataFileRead read_data_file(const DataKind& kind, const std::string& reader_path, const std::string& source_path);
/// Why the file at `path`, a measurement of a folder by its name, is not one: the reader's own refusal for this kind of
/// experiment, without the file's folder. Empty when the file loads. How many files of a folder pass decides whether it
/// is refused, loaded as one file or asked about, wherever it comes from.
std::string folder_measurement_refusal(const DataKind& kind, const std::string& path);
bool read_fits(const DataFileRead& read, const BraggPdExperiment& experiment);
PlainDataLoad experiment_with_read(const BraggPdExperiment& experiment, DataFileRead read, bool take_file_name,
                                   const DatasetBanks& banks = {});

/// The value and the s.u. (0: none) of a parameter as a file writes it, "1.2367(67)" or "0.0000037(0.00000000809)"; nothing
/// for a text that is no number.
std::optional<std::pair<double, double>> parameter_text_value(const std::string& text);

// Registration-live loader vocabulary (seam 20 / I15): the Python registration seam adds a new
// `_peak_profile.function` token here so the loader and selector accept it without a rebuild — crysta's
// registry-built known_peak_types() pattern, mirrored. Idempotent; a shipped row is never
// overwritten. `peak_type_known` is the selector's fail-closed query.
void register_peak_type(const std::string& token, BeamModeEnum mode);
bool peak_type_known(const std::string& token);
// The beam mode of a known, implemented `_peak_profile.function` token (empty for an unknown or reserved one),
// and every registered token in the registry's order — the selector's supported-set query.
std::optional<BeamModeEnum> peak_type_beam_mode(const std::string& token);
std::vector<std::string> registered_peak_types();
/// Visit registered tokens and their implemented beam modes without copying.
void visit_registered_peak_types(const std::function<void(const std::string&, std::optional<BeamModeEnum>)>& visitor);



}  // namespace edi

#endif  // EDI_IO_HPP
