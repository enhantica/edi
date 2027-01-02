// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_SCAN_HPP
#define EDI_SCAN_HPP

#include "edi/online_link.hpp"
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "edi/io.hpp"
#include "edi/model.hpp"
#include "edi/scan_views.hpp"

namespace crysta {
struct ScanPoints;
}  // namespace crysta

namespace edi {

/// A scan project's datasets, read for viewing one at a time: the files crysta's sequential driver fits, in its
/// order, the measured pattern and extracted values of one of them, and the rows the driver wrote to
/// `analysis/results.csv`. Listing reads only the directory; no data file is opened until one is asked for.
struct ScanDatasets {
    std::string directory;           ///< The scan's data directory, resolved as the driver resolves it.
    std::vector<std::string> files;  ///< The file names in fitting order; a series of joint fits' point keys.
    /// A series of joint fits (several experiments, one file pattern each): its experiments in project order and,
    /// per point, one file per experiment. Empty for a scan of one experiment.
    std::vector<std::string> experiments;
    std::vector<std::vector<std::string>> point_files;
    /// A series' incomplete points: some experiment has no file for the point, or two. Listed with the files the
    /// point has and why, never fitted.
    struct IncompletePoint {
        std::string key;
        std::vector<std::string> files;
        std::string reason;
    };
    std::vector<IncompletePoint> incomplete;
    /// Whether `key` is an incomplete point's. A row an earlier run wrote for it is the scan's own, not another scan's,
    /// and counts for nothing: the next fit takes it out.
    bool is_incomplete(const std::string& key) const {
        for (const IncompletePoint& point : incomplete)
            if (point.key == key) return true;
        return false;
    }
    /// What keeps the checked views of linked data this listing names (online::VerifiedView): a worker reading
    /// through a copy of the listing keeps its files whatever cache upkeep runs meanwhile. Empty for local data.
    std::shared_ptr<const void> hold;
    /// An HDF5 series: `directory` is its one file and `files` its point keys, whether or not the file is there now.
    bool series = false;
    /// The SHA-256 the project records for a series' file, empty when it records none. A point saved under another name
    /// of the file is read only while this proves the file (read_scan_dataset).
    std::string series_digest{};
    bool joint() const { return !experiments.empty(); }
};

/// The datasets of `project`'s declared scan (crysta::sequential_scan_files). Throws with the driver's message on
/// an undeclared scan, a project with no directory, a missing directory or no matching file.
ScanDatasets scan_datasets(const Project& project);
/// Copies a scan's data file into `directory` and returns the copy's name. A GSAS data file becomes a text file
/// `<stem>.xye` of x, y and s.u., with its title and comments and, where it gives them, the lines
/// `TEMP <K>` and `# detector_twotheta=<degrees>`; any other file is copied as it is. With `whole_name` the text file is
/// `<name>.xye`, so files that differ in their extension alone stay apart. `as` stands for
/// the file's own name in the copy's, when given. Throws IoError naming the file when it cannot be read or copied, holds several banks, or its name is taken in `directory`.
std::string copy_scan_file(const std::string& from, const std::string& directory, BeamModeEnum beam_mode, bool whole_name = false,
                           const std::string& as = {});
/// Why the files are not of one kind, or empty: some are GSAS data files by what they hold, and the others are not. The first
/// file of the smaller part is named.
std::string mixed_files_refusal(const std::vector<std::string>& paths);
/// Why a scan of separate files cannot read the one at `path`, or empty: a GSAS data file (gsas_data_refusal), or a NeXus
/// or HDF5 file, which is read as one pattern of an experiment or as a series in one file (ADR-0130).
std::string scan_file_refusal(const std::string& path);
/// Why the measured files of one folder are no scan, or empty: a scan takes one kind of file, text or GSAS. The file that differs
/// is named, with scan_file_refusal's reason where it has one. What a file holds counts, not its extension alone.
std::string scan_folder_refusal(const std::vector<std::string>& paths);
/// What a fit asks before it starts: throws scan_file_refusal's text for the first such file of `project`'s declared scan
/// whose extension names another format than text. No other file is opened, as a long scan would wait for all of them: the
/// fit checks each one when it reaches it, and leaves out one of another format with its reason. A Joint fit of the scan
/// reads all its files first and has every one checked. Nothing for a project without a scan, with an HDF5 series, or
/// whose files cannot be listed, which no reader reaches either. `stop` ends it early.
void check_scan_files(const Project& project, const std::function<bool()>& stop = {});
/// Each way a project takes a scan or a series asks this before it does: throws scan_file_refusal's text for the first
/// such file, every file checked, and each text file also needs a row the scan can read: a file with only a header is
/// named here, before the project takes any. A fit does not ask it, so a saved scan keeps fitting its other files.
void check_new_scan_files(const Project& project, const std::function<bool()>& stop = {});
/// The same check of `paths`, the files a scan is about to take.
void check_new_scan_files(const std::vector<std::string>& paths, const std::function<bool()>& stop = {});
/// The datasets of `project`'s scan as `demand`'s file list names them, before the project reads from it.
ScanDatasets demand_datasets(const Project& project, const ScanDemand& demand);

/// Finishes or undoes a parametric fit's publication of `directory`'s results that a crash interrupted;
/// nothing when none was. Throws when the folder cannot be changed.
void recover_scan_publication(const std::string& directory);

/// Every file of the scan's folder its datasets name: a scan's files, or a series' files of every point, incomplete
/// points included. What copying a linked scan into the project carries and what its size counts (ADR-0088 point 3).
std::vector<std::string> scan_data_files(const ScanDatasets& datasets);
/// The files on disk a scan is read from, by path: each file scan_data_files names, inside the scan's folder, or for
/// a series in one HDF5 file that one file, whose points are keys inside it and never files of a folder. What a save
/// receipt hashes, what the project's size counts and what checking the scan reads.
std::vector<std::string> scan_source_files(const ScanDatasets& datasets);

/// ADR-0088 point 4: for each point key of a series of joint fits, whether a file it was fitted from has changed since:
/// a `results_experiments.csv` row of the point records a size or modification time the file no longer has, or the
/// file is gone. A point without rows is not changed. Only the named points' files are looked at; nothing is read
/// from them. All false for a scan of one experiment or without the file.
std::vector<bool> scan_points_changed(const Project& project, const ScanDatasets& datasets,
                                      const std::vector<std::string>& points);

/// The scan's template dataset in effect: `_sequential_fit.template_file` when declared, else the first file of the
/// scan's listing; empty when there is neither. A scan's report is this dataset's, and its fit record keeps this
/// dataset's correlation pairs (edi ADR-0034), so the report shows the same pairs in the app and from the saved files.
std::string effective_scan_template_file(const Project& scan, const ScanDatasets& datasets);
/// The same, listing the scan's files itself; the declared file, or empty, when they cannot be listed.
std::string effective_scan_template_file(const Project& scan);

/// One dataset's measured pattern, read as the driver reads it, on the axis of `mode`; an HDF5 series point's
/// axis converted by the file's own calibration, else `known` (the experiment's), as the fit converts it.
PdDataBase read_scan_dataset(const std::string& directory, const std::string& file, BeamModeEnum mode,
                             const InstrumentPreset& known = {}, const std::string& series_digest = {});

/// The values the scan's extract rules take from one dataset file, in rule order.
std::vector<std::string> scan_extract_values(const Project& project, const std::string& directory,
                                             const std::string& file);

/// A number as `analysis/results.csv` spells it: the whole token, in the C locale whatever the process locale is.
/// False for anything else (an empty or partial token, a decimal comma).
bool parse_scan_number(std::string_view token, double& value);

/// One fitted parameter's two columns in `analysis/results.csv`.
struct ScanParameterColumns {
    std::string name;
    std::size_t value = 0;
    std::size_t uncertainty = 0;
};

/// One agreement-factor column of `analysis/results.csv` (`fit_result.r_*`): a value with no s.u. column.
struct ScanFactorColumn {
    std::string name;
    std::size_t value = 0;
};

/// A recorded `results.csv` value as the Evolution view shows it: an agreement factor is kept as a fraction and shown
/// in percent (ADR-0089); χ² and parameters stay as recorded.
double scan_display_value(const std::string& name, double recorded);

/// The largest magnitude a chart point may have, on every route that draws one.
inline constexpr double kScanChartLimit = 1e300;

/// What `analysis/results.csv` records, checked, with one small entry per dataset: no row's parameter cells are kept
/// (`read_scan_row` reads one row at its offset). The header must be crysta's: `file_path`,
/// `fit_result.reduced_chi_square`, `fit_result.success`, `fit_result.iterations`, one column per extract rule's
/// target in rule order, then each parameter's value and `.uncertainty`, and optional fit-condition columns, every name once. Every complete row must
/// have the header's width, name a file of the scan once, and carry finite numbers (uncertainties not negative). A
/// last row cut short, without its line break or with too few cells, is left out: a run is still writing it, or ended
/// while it did (`cut_row`). Anything else refuses the whole file: `error` says why and no row is kept.
struct ScanResultIndex {
    struct Row {
        std::int64_t offset = -1;  ///< where the row starts in the file; -1: the dataset has no row
        /// The row's cells as indexed (scan_row_digest): a read at the offset that finds other cells is another
        /// results generation, refused as changed rather than shown beside this index's facts.
        std::uint64_t digest = 0;
        double reduced_chi_square = 0.0;
        bool converged = false;
        int iterations = 0;
        std::vector<std::string> extracted;  ///< the extract rules' cells, in rule order
        std::string termination;  ///< why its fit stopped, from the result row, or a legacy ledger; empty when not recorded
        /// From crysta's `analysis/scan-notes.csv`: the file's rows skipped for an intensity at or below zero, whether the
        /// whole file was skipped, for having no intensity above zero or a fit that could not start (it then has no
        /// row), and why its fit refused (a file that has a row has a failed one, with `nan` where the fit produced
        /// nothing). A refused file the notes do not name says that its reason was not written.
        std::size_t negative_points = 0;
        bool skipped = false;
        std::string refusal;
        bool noted = false;  ///< the notes file has a row for it
        /// The digest of the data its fit read (`start.file_sha256`); empty where the row records none.
        std::string file_digest;
        bool changed = false;  ///< its data are other data now (mark_changed_rows), so the next fit fits it again
        /// Its recorded Rp and Rwp, in the order of ScanFileRecord::factors: every experiment together, then each
        /// bank's in a series of several (from a whole read). Empty where the files record none.
        std::vector<ScanFileRecord::Factors> agreement;
    };
    std::string error;
    /// The folder the rows on disk name when it is not the scan's: no row is kept then, and `error` is empty.
    std::string other_folder;
    bool other_folder_unproven = false;  ///< the system could not follow the path, so it may be the scan's after all
    bool cut_row = false;       ///< the last row is incomplete: its dataset has none and is fitted again
    std::optional<std::size_t> cut_dataset;  ///< the dataset that row names, unless it was cut within the name
    std::vector<std::string> header;
    /// The columns, resolved by name: the file, χ², success and iteration count; each extract rule's (its target's
    /// column, else its id's; -1 when the file has none); the parameters' value/uncertainty pairs.
    std::size_t file = 0, chi = 0, success = 0, iterations = 0;
    /// The scan directory as crysta writes it before each file name (`<data_dir>/`).
    std::string directory;
    std::vector<std::ptrdiff_t> extract;
    std::vector<ScanParameterColumns> parameters;
    /// Each point's agreement factors, in the file's order; none in an older file.
    std::vector<ScanFactorColumn> factors;
    /// The fixed inputs a point's fit used: `input.<column>` cells after every other column, a value without an
    /// s.u., by the parameter's results column name (the `input.` taken off).
    std::vector<ScanFactorColumn> inputs;
    /// What each point's fit started from: `start.<column>` cells, a value without an s.u., by the results column name
    /// (a bank's own as `<bank>.<column>`); none in an older file, and empty where a row records none.
    std::vector<ScanFactorColumn> starts;
    std::ptrdiff_t digest = -1;  ///< the column of each row's file digest; -1 in a file that records none
    std::vector<Row> rows;      ///< by dataset place
    std::int64_t end = 0;       ///< the offset after the last complete row (0: no file)
    std::size_t fitted = 0;     ///< datasets with a row
    std::size_t changed = 0;    ///< of those, the ones whose data changed since (mark_changed_rows)
    std::size_t unlisted = 0;   ///< whole rows of a series' points that miss a file now, so are no dataset
    std::size_t skipped = 0;    ///< datasets skipped: no intensity above zero, or the fit could not start
    std::int64_t notes_end = 0; ///< the offset after the last complete notes line read (0: none read)
};
/// A results file that is there must read whole, but for a cut last row; `writing`: a run is appending to it, so its
/// header may be incomplete too.
ScanResultIndex index_scan_results(const Project& project, const ScanDatasets& datasets, bool writing = false);
/// As above, with the datasets' places a caller already holds (`scan_places`), so they are not built again.
ScanResultIndex index_scan_results(const Project& project, const ScanDatasets& datasets,
                                   const std::unordered_map<std::string, std::size_t>& places, bool writing = false);

/// What this machine remembers of the files of a scan's folder: each file's size, time and digest when it was last read.
/// It is kept in the local data cache, never in the project, so a folder opened again is read only where a file's size
/// or time differs, or the file is not remembered (ADR-0026).
class ScanFileMemory {
   public:
    explicit ScanFileMemory(const ScanDatasets& datasets);
    /// The digest of dataset `place`'s data as they are now, as crysta records it with a fit, and adds to `read` how many
    /// files it had to read. Empty for an HDF5 series and where a file is not here or cannot be read, which is no change.
    std::string digest(const ScanDatasets& datasets, std::size_t place, std::size_t& read);
    /// The same from memory alone: empty where a file's size or time differs or it is not remembered. Reads no file.
    std::string remembered(const ScanDatasets& datasets, std::size_t place) const;
    /// Writes what was read since to the cache. A cache that cannot be written is no fault: the files are read again.
    void save() noexcept;

   private:
    struct Entry {
        std::uintmax_t size = 0;
        std::int64_t time = 0;  ///< the file's modification time, in ticks of the file clock
        std::int64_t read = 0;  ///< when it was read, on the same clock
        std::string digest;
    };
    std::string point_digest(const ScanDatasets& datasets, std::size_t place,
                             const std::function<std::string(const std::string&)>& of) const;
    std::string key_;  ///< the folder's name in the cache
    std::unordered_map<std::string, Entry> files_;
    bool added_ = false;
};
/// Marks the rows whose data are other data now: `changed` by dataset place. In one fit of the whole scan the shared
/// values come from every file, so one changed file marks every row. Returns whether any mark moved.
bool mark_changed_rows(const Project& project, ScanResultIndex& index, std::vector<bool> changed);

/// A digest of a row's cells (FNV-1a, each cell followed by a separator no cell holds).
std::uint64_t scan_row_digest(const std::vector<std::string>& cells) noexcept;

/// Checks one row's cells against an accepted index's header (as `index_scan_results` checks a row) and returns its
/// facts with the place of the dataset it names; throws, saying why, for a row that does not belong.
using ScanPlaces = std::unordered_map<std::string, std::size_t>;
/// Each dataset's place by its file name.
ScanPlaces scan_places(const ScanDatasets& datasets);
/// The refusal of a file whose reason the notes do not hold.
inline constexpr const char* kReasonNotWritten = "the run ended before the reason was written";

/// Whether a scan state file (results.csv, results-provenance.csv, scan-notes.csv) is there. Absent is allowed; a
/// path that exists must be a regular file or a link to one. Anything else throws std::invalid_argument, starting
/// with `label`, rather than reading as no state or as an empty file; crysta applies the same rule. Every reader
/// of those files asks this before it opens one.
bool scan_state_present(const std::filesystem::path& path, const std::string& label);
/// crysta's `analysis/scan-notes.csv` (file_path, negative_points, skipped_dataset, refusal), read from byte
/// `from` onto `index`; returns the offset after the last complete line. A file that is there must be whole and
/// well formed: the header, four cells a row, negative_points a decimal integer of at most 12 digits,
/// skipped_dataset True or False, a scan file named once. Anything else throws std::invalid_argument saying why,
/// since the skipped and refused files cannot then be known. `writing`: a last line still being written is left
/// for the next read. The CLI (`edi fit`) and crysta's resume read the file by the same rule.
std::int64_t read_scan_notes(const Project& project, const ScanPlaces& places, ScanResultIndex& index,
                             std::int64_t from, bool writing);
/// What a scan's results and notes say about its skipped and refused files, as `edi fit` reports them: read by the
/// results index, so by the same rule. Throws std::invalid_argument with the index's own message when the results or
/// the notes cannot be read by their rules.
struct ScanNotesReport {
    std::size_t fitted = 0;           ///< datasets whose results row holds a fit that was not refused, converged or not
    std::size_t skipped = 0;          ///< datasets skipped: no intensity above zero, or the fit could not start
    std::size_t negative_points = 0;  ///< rows skipped for an intensity at or below zero, over every dataset
    std::vector<std::pair<std::string, std::string>> refused;  ///< (file, why) per refused dataset
    std::vector<std::string> empty;   ///< the skipped datasets noted without a reason: no intensity above zero
};
ScanNotesReport scan_notes_report(const Project& project);
/// Why the project's scan fitted none of its files, by the first cause noted: what `edi fit` ends with, as a failure.
/// Empty when a file was fitted, by this run or an earlier one, and for a fit that is no scan.
std::string scan_unfitted_reason(const Project& project);
/// The file a row names: its `file_path` cell is `<data_dir>/<file>` as crysta writes it, or the bare file name;
/// empty for any other path (a file of another directory is not this scan's, whatever its name).
std::string scan_row_file(const ScanResultIndex& index, const std::vector<std::string>& cells);
std::pair<std::size_t, ScanResultIndex::Row> scan_row_facts(const Project& project, const ScanPlaces& places,
                                                           const ScanResultIndex& index,
                                                           const std::vector<std::string>& cells);

/// Whether a results column is a value crysta derives from the fitted ones rather than fits: a moment's spherical form
/// or a linked structure's weight fraction. Its value may be undefined in a converged row.
bool scan_derived_column(const std::string& name);
/// Display units for a derived results column, empty for fractions and unrecognized columns.
std::string_view scan_derived_column_units(std::string_view name);

/// Display units of a results column no parameter of the project has: a derived value's or a size or strain
/// coefficient's of an earlier model; empty for any other.
std::string scan_column_units(const std::string& name);

/// The cells of the row that starts at `offset`; throws when the file has no complete row there.
std::vector<std::string> read_scan_row(const Project& project, std::int64_t offset);

/// The parameters a scan's evolution charts list, the Evolution tab's and the report's: every free parameter of the
/// template by its unique name, listed before any dataset is fitted, then each one `analysis/results.csv` records
/// that is not free (any more), by its column, in the file's order, then the agreement factors it records.
std::vector<std::string> evolution_parameters(const Project& project, const ScanResultIndex& index);

/// One point of a parameter's evolution: a fitted dataset's value and s.u., at its x.
struct EvolutionPoint {
    double x = 0.0;
    double y = 0.0;
    double su = 0.0;
    std::size_t dataset = 0;  ///< the dataset's place in the scan
};

/// Visits each point of `parameter` (a unique name or a results column) in `analysis/results.csv`, reading the file
/// once while it still has the index's header: each row naming a file of the scan that holds a fit result (a refused
/// file's row does not) and whose value, s.u. and x are finite numbers, the error bar's ends within ±1e300. x is the
/// first extract rule's value when `by_value` and the scan has a rule, else the dataset's place counted from 1. A
/// parameter the file does not record has no point; a results path that is there but not a regular file throws.
void evolution_series(const Project& project, const ScanPlaces& places, const ScanResultIndex& index,
                      const std::string& parameter, bool by_value,
                      const std::function<void(const EvolutionPoint&)>& visit);

/// The same for several parameters in one read of the file: `visit` gets each point with its parameter's place in
/// `parameters`, row by row. A report draws every parameter's chart from one read.
void evolution_series(const Project& project, const ScanPlaces& places, const ScanResultIndex& index,
                      const std::vector<std::string>& parameters, bool by_value,
                      const std::function<void(std::size_t, const EvolutionPoint&)>& visit);

/// ADR-0088 point 1: files of a series of joint fits grouped by name, one group per experiment. In each name the
/// first run of digits that differs between the names becomes `*`; names sharing the result form a group, in the
/// order their first file comes. Names that do not split this way (one name, no differing digits, or a different
/// number of digit runs) come back as one group per name, with the name as its pattern.
struct SeriesGroup {
    std::string pattern;
    std::vector<std::string> files;
};
std::vector<SeriesGroup> group_series_files(const std::vector<std::string>& names);

/// ADR-0088 point 1: declares `project` a series of joint fits over the folder `data_dir`, one experiment per group:
/// the experiment `template_experiment` takes the first group's pattern and each further group a copy of it, named
/// after its pattern (the `*` and the extension dropped, the ends trimmed of `_` and `-`, a `_copy` suffix when
/// taken). The experiments form the experiment set `set_id`, the template first. No data file is read. Returns the
/// experiments' names in group order. Throws std::invalid_argument for an unknown template, no group, a project of
/// more than one experiment, or a set id or membership already taken, and changes nothing when it throws.
std::vector<std::string> declare_series_of_joint_fits(Project& project, const std::string& template_experiment,
                                                      const std::string& data_dir,
                                                      const std::vector<SeriesGroup>& groups,
                                                      const std::string& set_id);

/// The files of a series given to the detector banks a project already has (edi ADR-0135): grouped by name as above,
/// then each group to the bank its GSAS headers' detector angle names (match_detector_banks).
struct SeriesBank {
    std::string experiment;
    std::optional<double> angle;  ///< detector_angle of the experiment
};
struct BankSeries {
    std::vector<SeriesGroup> groups;  ///< one per bank, in the banks' order
    struct LeftOut {
        SeriesGroup group;
        std::optional<double> angle;  ///< empty when the files state none
    };
    std::vector<LeftOut> left_out;  ///< the groups of no bank
};
/// Throws std::invalid_argument when a bank gets no group, a match is unclear, or the files of one group state
/// different angles. Only the files' headers are read.
BankSeries group_series_by_bank(const std::vector<SeriesBank>& banks, const std::string& folder,
                                const std::vector<std::string>& names);

/// Declares `project` a series over the folder `data_dir`, its experiments as they are, in order, each reading its
/// group's file pattern. No data file is read.
void declare_series_on_banks(Project& project, const std::string& data_dir, const std::vector<SeriesGroup>& groups);

/// Writes the one bank of the GSAS file `from` into `directory` as `<stem>.xye` with copy_scan_file, its rows and
/// uncertainties taken as a load's, and returns that name: the fit of a series reads plain columns. `whole_name`
/// keeps the extension, `<name>.xye`, for groups that only their extensions tell apart; `as`, when given, is the name
/// to write instead of the source's, as in copy_scan_file.
std::string copy_gsas_point(const std::string& from, const std::string& directory, bool whole_name = false,
                            const std::string& as = {});

/// The rule that reads each point's temperature from the `TEMP <K>` line of its file, which may be absent.
SequentialExtractRule temperature_rule(const std::string& id);

/// After measured data replaced `before` in `experiment`: the scales and the background follow when the new intensities
/// are per µs and the old ones were FullProf's, per ms (ADR-0096). Returns whether they did.
bool follow_intensity_unit(BraggPdExperiment& experiment, const PdDataBase& before);

/// Crysta's series layout for the current model and its historical result names. The current header and refusal rule
/// describe a fit now. Recorded names describe the columns a saved fit actually wrote. Copies share the model layout.
class SeriesBankRule {
   public:
    SeriesBankRule() = default;
    explicit SeriesBankRule(const Project& project);
    bool empty() const { return rule_ == nullptr; }
    const std::vector<std::string>& header() const;
    /// Each experiment's parameter columns of header() its rows write a value in (names without the datablock), project
    /// order; empty when there is no rule.
    std::vector<std::vector<std::string>> owned_columns() const;
    std::vector<std::vector<std::string>> recorded_columns(const std::vector<std::string>& stored_header) const;
    std::vector<std::string> recorded_point_columns(const std::vector<std::string>& stored_header) const;
    /// Why `row` is refused, empty when it is admitted; `point_files`: the point's file of each experiment, project
    /// order; `succeeded`: the point's results.csv row records success.
    std::string refusal(const std::vector<std::string>& row, const std::vector<std::string>& point_files,
                        bool succeeded) const;

   private:
    struct Rule;
    std::shared_ptr<const Rule> rule_;
};
/// The model's name resolver, the point's files and its result status. A recorded point must have one valid row for
/// each bank. Rows of a point that results.csv does not record are a torn tail.
struct SeriesPointCheck {
    SeriesBankRule rule;
    std::vector<std::string> files;
    bool recorded = false;
    bool succeeded = false;
    /// The point's results.csv row as the caller's index accepted it (its offset and scan_row_digest; -1: not
    /// checked). Its bank rows are read only while that row is still there, under the same publication lock, so a
    /// set published again since (a fit elsewhere) is refused rather than mixed with the accepted one.
    std::int64_t offset = -1;
    std::uint64_t digest = 0;
};
SeriesPointCheck series_point_check(const SeriesBankRule& rule, const ScanDatasets& datasets,
                                    const ScanResultIndex& index, std::size_t place);

/// ADR-0089 point 4: each experiment's divisor in a series' merged d view at the point `point`: its first enabled
/// linked structure's scale as `analysis/results_experiments.csv` records it for the point, else the template's
/// value; 1 where neither is a positive finite number. In project order.
std::vector<double> series_point_scales(const Project& project, const std::string& point,
                                        const SeriesPointCheck& check);

/// ADR-0088: what a series of joint fits' point wrote for its experiments' own parameters, from
/// `analysis/results_experiments.csv`, by unique parameter name: the value and its s.u., unknown where the row says
/// `nan`.
/// Empty before the point is fitted, or for a scan of one experiment.
struct SeriesPointValue {
    double value = 0.0;
    crysta::Uncertainty uncertainty;
};
std::map<std::string, SeriesPointValue> series_point_values(const Project& project, const std::string& point,
                                                            const SeriesPointCheck& check);
/// edi ADR-0114 §6: the extracted intensities each experiment holds when a Le Bail or Pawley scan's point `point` is
/// shown, from `analysis/results_intensities.csv` and `analysis/results_intensity_counts.csv`, made from `project`'s
/// (the template's) rows: each group the point counts holds the point's rows by orbit, with the point's values and
/// s.u., a row the template holds keeping its free flag and a new Pawley row free, and no row where it counts none.
/// The template's rows only for a point results.csv does not record (`recorded`); nullopt for a scan whose structures
/// are all Rietveld. In project order. A recorded point's record is checked by crysta's own resume check
/// (crysta::verify_scan_point_intensities): a lost file, a lost or cut group, a duplicate orbit or a row of an unknown
/// experiment or structure throws, saying which.
std::optional<std::vector<std::vector<ExtractedIntensity>>> scan_point_intensities(const Project& project,
                                                                                    const std::string& point,
                                                                                    bool recorded);
/// Checks a recorded series point's per-experiment rows (`check`) by the rule: every experiment's row there and each
/// admitted. Throws, saying why; changes nothing.
void check_series_point_rows(const Project& project, const std::string& point, const SeriesPointCheck& check);

/// ADR-0089 point 5: the summary of one Map or Stacked row of a series over [d_min, d_max] at `columns` columns: the
/// point's pattern of each experiment in `experiments` (places in project order), read from its file on the d axis by
/// that experiment's calibration as fitted at the point (the template's before; crysta's rule for `_data.d_spacing`)
/// and divided by its entry in `scales`; for one
/// experiment its columns, for several their merge (All experiments merged). Each pattern is released once summarised.
/// Throws std::out_of_range for a point or experiment the datasets do not hold, and as read_scan_dataset does.
ScanColumns series_row_columns(const Project& project, const ScanDatasets& datasets, std::size_t point,
                               const std::vector<std::size_t>& experiments, const std::vector<double>& scales,
                               double d_min, double d_max, std::size_t columns, const SeriesPointCheck& check);

/// ADR-0089 point 5: one row of a series as a pattern on the d axis for the Stacked and Map views: the point's pattern
/// of each experiment in `experiments` (places in project order), put on d as series_row_columns does and divided by
/// its entry in `scales`, the experiments' points together in order of d. Each point keeps its experiment's place and
/// whether that experiment's excluded regions leave it out: at one d another experiment's point can be fitted. `excluded`
/// is what some experiment leaves out, its unmeasured points included, and none covers with neighbouring fitted points of
/// its own; `breaks` marks the fitted points it parts from the one before (line_breaks). Throws as series_row_columns does.
struct SeriesRowPattern {
    std::vector<double> d, intensity;
    std::vector<int> experiment;    // its place in the project
    std::vector<char> out;          // 1 where that experiment's excluded regions hold it
    std::vector<char> breaks;
    std::vector<std::pair<double, double>> excluded;  // on d, in order
};
SeriesRowPattern series_row_pattern(const Project& project, const ScanDatasets& datasets, std::size_t point,
                                    const std::vector<std::size_t>& experiments, const std::vector<double>& scales,
                                    const SeriesPointCheck& check);

/// A series of joint fits' per-experiment parameters (ADR-0089): the value columns of `analysis/results_experiments.csv`,
/// by their names without the datablock. Every free experiment parameter first, as the series will write them, so the
/// list is full before any point is fitted; then those recorded that are no longer free, read point by point as
/// evolution_experiment_point reads them from the caller's checked index (an open session's), so a column is listed
/// exactly when its curve has a point. Empty for a scan of one experiment.
std::vector<std::string> evolution_experiment_parameters(const Project& project, const ScanResultIndex& index,
                                                         const ScanDatasets& datasets);
/// The same columns for each experiment of the series, in project order: those its rows write a value in (planned) or
/// hold one in (recorded), so each has a curve there. Each list starts with the point's chi-square.
std::vector<std::vector<std::string>> evolution_experiment_parameter_lists(const Project& project,
                                                                           const ScanResultIndex& index,
                                                                           const ScanDatasets& datasets);

/// Visits each point of a per-experiment parameter of a series of joint fits, read from
/// `analysis/results_experiments.csv`: the experiment's place in project order and the point, its x as
/// evolution_series takes it from the point's `results.csv` row. A refused point has no points.
/// Every recorded point's rows are held to `rule` (`datasets`: the points' files); a row it refuses throws.
void evolution_experiment_series(const Project& project, const ScanPlaces& places, const ScanResultIndex& index,
                                 const SeriesBankRule& rule, const ScanDatasets& datasets,
                                 const std::string& parameter, bool by_value,
                                 const std::function<void(std::size_t, const EvolutionPoint&)>& visit);
/// The points evolution_experiment_series visits for one point (`point_key`), read through the point's own rows: a
/// fit adds them as each point's row arrives, without reading the file again.
void evolution_experiment_point(const Project& project, const ScanPlaces& places, const ScanResultIndex& index,
                                const SeriesBankRule& rule, const ScanDatasets& datasets,
                                const std::string& parameter, bool by_value, const std::string& point_key,
                                const std::function<void(std::size_t, const EvolutionPoint&)>& visit);

/// The template dataset (`_sequential_fit.template_file`), checked by the scan's source (ADR-0130). A folder scan, or
/// a linked scan whose files are prepared: `file` must be one of the scan's files as its listing names them
/// (crysta::check_sequential_template_file). A linked scan not yet prepared, and with `folder_may_be_missing` a folder
/// that is not there (ADR-0069, as the app opens one): `file` must be a plain name its pattern selects, with no network or cache read. An HDF5 series
/// (`_data_source.member`): a point key of decimal digits. Throws, naming the file, for anything else; reads no file.
void check_scan_template_file(const Project& project, const std::string& file, bool folder_may_be_missing = false);

/// The folder of the project's scan, or the file of its HDF5 series, when it is not there, else empty; empty too for
/// data from a collection or the web, downloaded when needed.
std::string missing_scan_folder(const Project& project);

/// The experiment whose `_data_source` links a scan of several files (`file_count` above 1), or null for a scan read
/// from a folder (ADR-0130).
const BraggPdExperiment* linked_scan_experiment(const Project& project);

/// The experiment whose `_data_source.member` names an HDF5 series, or null (ADR-0130).
const BraggPdExperiment* hdf5_series_experiment(const Project& project);

/// An HDF5 series' points for crysta's scan driver: one key per row of the member
/// dataset, zero-padded to the width of the last index, each read through the HDF5 worker when the fit takes it.
/// A series linked from the collection or a web address reads `Project::linked_series_file`, its verified copy in the
/// data cache. Throws std::invalid_argument when the file is missing or not yet downloaded, or does not hold the
/// member as a series on the experiment's axis.
std::shared_ptr<const crysta::ScanPoints> hdf5_series_points(const Project& project);
/// A linked scan read on demand, for its fit: its listing from the file list, each file (or each point's files) made
/// local just before the fit reads it (the owner, 2026-12-09). Null for any other scan.
std::shared_ptr<const crysta::ScanPoints> demand_scan_points(const Project& project,
                                                             const std::function<bool()>& cancelled = {});

/// Makes an opened HDF5 series' template hold its template point (the saved key, else the first point), once the
/// project is whole; nothing for a project without a series, a template that holds data, or a linked series whose file
/// has not been downloaded yet. Throws as
/// hdf5_series_points does, or naming a key that is not one of the points.
void prepare_hdf5_series(Project& project);

/// A linked scan's declaration, checked at open with no network or cache: `_sequential_fit` is declared and the
/// project holds no folder of that name beside the link; an HDF5 series (`_data_source.member`) needs
/// `_sequential_fit` too. Does nothing for a folder scan.
void check_linked_scan_declaration(const Project& project);

/// The scan's configuration as crysta reads its data: the saved `_sequential_fit`, except that a linked scan's
/// `data_dir` is the absolute path of its verified cache folder (`Project::linked_scan_folder`). The one place that
/// copy is made; nothing saves it. Throws when a linked scan's data has not been prepared.
SequentialFitConfig scan_runtime_config(const Project& project);

/// Prepare a linked scan's files (ADR-0130): from the cache when its entry holds exactly the linked files, else
/// through `online::prepare_files` with the members `members` lists and `fetch` reads. Then every file must be
/// selected by exactly one of the saved patterns. Sets `Project::linked_scan_folder` and answers it. Throws
/// online::Unreachable when the files cannot be reached, std::invalid_argument naming the file or field otherwise.
/// A scan read on demand is given to `listed` once its file list is checked, before any of its files is read.
/// The demand a project's scan was read through before, with the hold on its folder: a new preparation of the same
/// checked list carries it on, so the requests already out in its slots are the ones it waits for.
struct PreviousScanDemand {
    std::shared_ptr<ScanDemand> demand;
    std::shared_ptr<const void> hold;
};
std::string prepare_scan(Project& project, const std::function<std::vector<online::ListedFile>()>& members,
                         const online::MemberFetch& fetch,
                         const std::function<void(const std::shared_ptr<ScanDemand>&)>& listed = {},
                         const PreviousScanDemand& previous = {});

/// Makes `file` the template dataset: the template experiment's data becomes that file's, read as the driver reads
/// it, and `_sequential_fit.template_file` names it. No parameter changes; a refusal changes nothing.
void set_scan_template_file(Project& project, const std::string& file);

/// The scan file a linked scan's experiment takes its data from: the template file, or with several experiments, of
/// which one links the files of all, the file its own `_data_source.file_name` names. Empty when it holds data already
/// or names no file.
std::string linked_template_file(const Project& project);

/// Makes the linked experiment hold `linked_template_file`'s data, read from the prepared folder.
void read_linked_template(Project& project);

/// For a calculation of a linked scan whose prepared experiment holds no data yet, as one naming no template file does:
/// its data are then the first file's. `_sequential_fit.template_file` and the fit record stay as they are.
void read_linked_scan_start(Project& project);

/// The `analysis/results.csv` column of a parameter's unique name: the same name, except that an instrument
/// parameter drops its `calib_` or `setup_` prefix, as diffraction-lib's results name it (`d20.instrument.twotheta_offset`).
std::string scan_results_column(const std::string& unique_name);

/// The unit of an extract rule's target, as a column heading shows it (`K` for a temperature), or empty.
std::string scan_target_unit(const std::string& target);

}  // namespace edi

#endif  // EDI_SCAN_HPP
