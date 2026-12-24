// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "edi/edit.hpp"
#include "edi/presentation.hpp"
#include "edi/scan.hpp"

// A pattern's numbers as CSV (ADR-0145): one header row, then one row per measured point. The axis and the measured
// columns have the fewest digits that read back as the same value, the calculated intensities as many decimals as the
// file's measured ones, at least two. The columns are the `_data` items of an .edi file without their category,
// a structure's calculated contribution in a column of its own: `intensity_calc_nuclear[si]`,
// `intensity_calc_magnetic[cosio]`. A value that is not there (an excluded point's calculated one) is an empty cell.

namespace edi {

/// Why a calculated pattern has no file: a reflection's surface roughness factor is negative.
class NotPhysicalPattern : public std::invalid_argument {
    using std::invalid_argument::invalid_argument;
};

/// A powder pattern captured on its own axis, named `axis` in the header ("two_theta" or "time_of_flight"). The
/// columns a source does not hold are left out: a calculated pattern without data has no measured ones.
std::string pattern_csv(const PatternSource& source, std::string_view axis);

/// The header's name of an experiment's own axis, "two_theta" or "time_of_flight".
std::string pattern_axis_name(const Project& project, std::size_t index);

/// `source`, the pattern shown for the experiment at `index`, as a file. Refused (NotPhysicalPattern) when it holds a
/// calculated curve and the fit of the values it was calculated from ended not physical, or the curve itself is not.
std::string shown_pattern_csv(const Project& project, std::size_t index, const PatternSource& source);

/// The shown data of experiment `index`: its powder pattern, or a single crystal's reflections (the indices,
/// `sin_theta_over_lambda`, F² measured with its s.u. and calculated, in the order the experiment holds them). Empty
/// when there is nothing to write. Owner thread.
std::string experiment_csv(const Project& project, std::size_t index);
/// A single crystal's reflections as a running fit's chart shows them: F² calculated is `frame`, the fit's iteration,
/// and the nuclear and magnetic parts, which belong to the model's own calculation, are left out. Owner thread.
std::string shown_reflections_csv(const Project& project, std::size_t index, const std::vector<double>& frame);

/// `name` as a file or folder name by the rule pattern_file_names applies: a character a name cannot hold on some
/// system becomes `_`, and a long name is cut.
std::string export_file_stem(const std::string& name);
/// File names, without a folder, for the patterns of `datasets` (file names, or a series' point keys): each dataset's
/// name without its file extension, then `_<experiment>` when `experiments` lists more than one. A character a file
/// name cannot hold on some system becomes `_`, and a name already taken, letter case aside, gets `_2`, `_3`, ….
/// One list per dataset, one name per experiment.
std::vector<std::vector<std::string>> pattern_file_names(const std::vector<std::string>& datasets,
                                                         const std::vector<std::string>& experiments);

/// Where a fit with "Save patterns" on writes, inside the project.
inline constexpr const char* kPatternsFolder = "analysis/patterns";

/// What saving a scan's patterns will write, estimated from the shown dataset's points and columns.
struct PatternOutput {
    std::size_t files = 0;
    std::uint64_t bytes = 0;
    /// Enough output to ask first: above 500 files or 100 MB.
    bool large() const { return files > 500 || bytes > 100'000'000; }
};
PatternOutput estimate_scan_patterns(const Project& scan, std::size_t datasets);
/// The same for a fit of the scan, from counts the caller holds: `datasets` of a `fresh` one, else those not yet
/// `processed`; none for a parametric fit, which writes no pattern file. A run that may make a new pass over every
/// file counts as fresh: one with pending start values, which is when a start is on a fitted point or needs a new input
/// column.
PatternOutput estimate_fit_patterns(const Project& scan, std::size_t datasets, std::size_t processed, bool fresh);

/// A scan dataset's parameter values as its results row records them, over the template's: a parameter the results do
/// not record keeps the template's value, or the fixed input the dataset's fit used. An empty row gives the template's
/// values. A value's start is what the dataset's fit started from, where crysta saved it with the row (`start.`
/// cells); an older row, or one without that cell, leaves Start and Change blank. A template's value keeps no start and
/// no undefined s.u.: which dataset the fit that left them measured is not known here. How the row's fit ended comes with
/// the values.
Edit::ScanValues scan_dataset_values(const Project& scan, const ScanResultIndex& index,
                                     const std::vector<std::string>& row);

/// Whether the dataset at `place` has a stored fit that produced values: a row with a finite reduced chi-square,
/// converged or not. A refused fit's row holds none.
bool scan_row_fitted(const ScanResultIndex& index, std::size_t place);

/// A Joint series point's per-experiment values (`results_experiments.csv`) over `values`, read from `scan` against
/// its check `own`.
void overlay_series_point(Edit::ScanValues& values, const Project& scan, const ScanDatasets& listing,
                          int place, const SeriesPointCheck& own);

/// A point's pending starts over its values, as the next Fit starts it: its own, and in a parametric fit a shared name's
/// start at every point. Applied last, after the series overlay, so a bank row never covers an edit.
void overlay_point_starts(Edit::ScanValues& values, const Project& scan,
                          const std::vector<std::string>& files, int place);

/// A running fit's latest values of a point, by results column, over its shown values: each a value alone, without the
/// s.u., Start or mark its results row gave. Applied last, after the series overlay and the pending starts.
void overlay_live_values(Edit::ScanValues& values, const std::map<std::string, double>& live);

/// A dataset's values as the app, the report and the pattern export show them: its results row over the template's, a
/// Joint series point's per-experiment rows, then, for the app's live view (`pending_starts`), its pending starts.
Edit::ScanValues scan_point_values(const Project& scan, const ScanDatasets& listing,
                                   const ScanResultIndex& index, int place,
                                   const std::vector<std::string>& row, const SeriesPointCheck& own,
                                   bool pending_starts = true);

/// The scan's template shown for a dataset with no stored result to read: its values stay, without the Start, the
/// undetermined s.u. or the marks of the last fit, which may have been of another dataset.
void show_template_alone(Project& shown);

/// The patterns of a scan's datasets, each recalculated from the parameters its fit stored; a dataset without a result
/// is calculated with the template's, as the app shows it. Holds its own copy of the project, so it may be used on
/// another thread than the project's. Reads the results from a copy it takes when made, so a fit, Reset or Undo
/// meanwhile changes nothing it writes.
/// A scan dataset's saved results as the export and the report give them (edi ADR-0145): the template with the
/// dataset's values over it (scan_point_values, without the pending starts the app shows), the dataset's data and
/// extracted intensities, relations applied. A fit that produced no values (a refusal) leaves the template's, as the
/// app shows an unfitted dataset. `rule` is the series' bank rule, read only for a Joint series. Throws when a row or
/// the data cannot be read.
Project scan_point_model(const Project& scan, const ScanDatasets& listing, const ScanResultIndex& index,
                         const SeriesBankRule& rule, std::size_t place);

class ScanPatterns {
   public:
    /// Reads the scan's listing and its results index. Throws as scan_datasets does, and when analysis/results.csv is
    /// there but cannot be read.
    explicit ScanPatterns(const Project& scan);
    /// The same over `listing`, the datasets and names as they were listed before, so a dataset added to the folder
    /// since is not written.
    ScanPatterns(const Project& scan, ScanDatasets listing);
    std::size_t datasets() const { return listing_.files.size(); }
    const std::string& dataset(std::size_t place) const { return listing_.files.at(place); }
    /// One file name per experiment.
    const std::vector<std::string>& names(std::size_t place) const { return names_.at(place); }
    /// Whether the dataset's fit stored values: not one never fitted, skipped or refused.
    bool fitted(std::size_t place) const;
    /// One CSV text per experiment; throws when the dataset cannot be read or calculated.
    std::vector<std::string> csv(std::size_t place) const;

   private:
    std::shared_ptr<const std::string> snapshot_;  // the copy's folder, removed with the last reader
    Project scan_;                                 // the scan, its results read from the copy
    ScanDatasets listing_;
    ScanResultIndex index_;
    SeriesBankRule rule_;
    std::vector<std::vector<std::string>> names_;
};

/// What an export of a scan's patterns did.
struct PatternsWritten {
    std::size_t files = 0;
    bool cancelled = false;
    std::vector<std::pair<std::string, std::string>> failed;  ///< (dataset, why) for each one not written
};
/// Writes every dataset's patterns through `write` (a file's name and text), telling `progress` the datasets done. A
/// dataset that cannot be read or calculated is left out and reported; a failed write ends the export.
PatternsWritten export_scan_patterns(const ScanPatterns& patterns,
                                     const std::function<void(const std::string& name, const std::string& text)>& write,
                                     const std::function<bool()>& cancelled = {},
                                     const std::function<void(std::size_t)>& progress = {});

/// Writes a file into `folder` (made when missing), inside `root`: a write that fails leaves the file that was there.
/// Throws std::runtime_error.
void write_pattern_file(const std::string& root, const std::string& folder, const std::string& name,
                        const std::string& text);

/// Saves the patterns of a running sequential scan fit into `analysis/patterns` of the project at `root`, each file's
/// pattern as its fit left it, each file replaced whole. The patterns of a fitted dataset are handed over with
/// `fitted` and saved once its row says how its fit ended (`ended`). A dataset that could not be fitted has none, and
/// what an earlier fit saved for it is removed. A file that cannot be made or written never stops
/// the fit: the first reason is kept in `problem`. So is each pattern that is refused, with its dataset and experiment;
/// that dataset then has no file, an older one included, and the others are saved.
class FittedPatternFiles {
   public:
    /// With `saves` false nothing is written: only the earlier files of a dataset whose fit ended not physical go.
    FittedPatternFiles(const Project& scan, std::string root, bool saves = true);
    bool saves() const { return saves_; }
    void fitted(std::vector<PatternSource> patterns);
    void ended(const std::string& dataset, bool not_physical);
    std::size_t files() const { return written_.size(); }
    std::string problem() const;

   private:
    void write(const std::string& name, const std::string& text);
    void remove(const std::string& name);
    std::vector<std::string> names_of_unlisted(const std::string& dataset) const;
    std::string root_;
    bool saves_;
    std::vector<PatternSource> patterns_;  // the dataset's being saved, until its row is written
    std::vector<std::string> axes_;
    std::vector<std::string> experiments_;
    std::vector<std::string> experiment_names_;  // those the file names carry: none for a scan of one experiment
    std::vector<std::vector<std::string>> names_;
    std::unordered_map<std::string, std::size_t> places_;
    std::set<std::string> written_;
    std::string problem_;  // a file could not be written
    std::string refused_;  // patterns that no file takes
};

}  // namespace edi
