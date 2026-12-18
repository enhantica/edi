// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "edi/edit.hpp"
#include "edi/presentation.hpp"
#include "edi/scan.hpp"

// A pattern's numbers as CSV (ADR-0145): one header row, then one row per measured point, every number in the fewest
// digits that read back as the same value. The columns are the `_data` items of an .edi file without their category,
// a structure's calculated contribution in a column of its own: `intensity_calc_nuclear[si]`,
// `intensity_calc_magnetic[cosio]`. A value that is not there (an excluded point's calculated one) is an empty cell.

namespace edi {

/// A powder pattern captured on its own axis, named `axis` in the header ("two_theta" or "time_of_flight"). The
/// columns a source does not hold are left out: a calculated pattern without data has no measured ones.
std::string pattern_csv(const PatternSource& source, std::string_view axis);

/// The header's name of an experiment's own axis, "two_theta" or "time_of_flight".
std::string pattern_axis_name(const Project& project, std::size_t index);

/// The shown data of experiment `index`: its powder pattern, or a single crystal's reflections (the indices,
/// `sin_theta_over_lambda`, F² measured with its s.u. and calculated, in the order the experiment holds them). Empty
/// when there is nothing to write. Owner thread.
std::string experiment_csv(const Project& project, std::size_t index);
/// A single crystal's reflections as a running fit's chart shows them: F² calculated is `frame`, the fit's iteration,
/// and the nuclear and magnetic parts, which belong to the model's own calculation, are left out. Owner thread.
std::string shown_reflections_csv(const Project& project, std::size_t index, const std::vector<double>& frame);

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
/// The same for a fit of the scan: every dataset of a `fresh` one, else those without a file yet. A run the fit may
/// make a new pass over every file counts as fresh: a parametric one (Joint over a scan too), which always is, and one
/// with pending start values, which is when a start is on a fitted point or needs a new input column. Throws as
/// scan_datasets does.
PatternOutput estimate_fit_patterns(const Project& scan, bool fresh);

/// A scan dataset's parameter values as its results row records them, over the template's: a parameter the results do
/// not record keeps the template's value, or the fixed input the dataset's fit used. `start_row` is the row its fit
/// started from, for each value's start (none unless `start_known`). An empty row gives the template's values.
std::vector<Edit::ScanValue> scan_dataset_values(const Project& scan, const ScanResultIndex& index,
                                                 const std::vector<std::string>& row,
                                                 const std::vector<std::string>& start_row = {},
                                                 bool start_known = false);

/// The patterns of a scan's datasets, each recalculated from the parameters its fit stored; a dataset without a result
/// is calculated with the template's, as the app shows it. Holds its own copy of the project, so it may be used on
/// another thread than the project's.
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
    /// The dataset's results row as indexed; null without one.
    const ScanResultIndex::Row* row(std::size_t place) const;
    /// One CSV text per experiment; throws when the dataset cannot be read or calculated.
    std::vector<std::string> csv(std::size_t place) const;

   private:
    Project scan_;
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
/// The same for a file that must not replace one: creates it only when nothing has that name, in one step, so a file
/// another writer makes meanwhile is kept, and complete or not at all, so a stopped write leaves no short file under
/// the name. False when one is there. Throws std::runtime_error.
bool create_pattern_file(const std::string& root, const std::string& folder, const std::string& name,
                         const std::string& text);

/// Saves the patterns of a running scan fit into `analysis/patterns` of the project at `root`, as each file's fit left
/// them. After the fit `finish` adds the files of datasets an earlier run fitted that have none yet: only of results
/// rows the fit found when it began and that still hold the same fit (its χ², iterations and convergence, which the
/// engine keeps when it rewrites retained rows in a newer form), and only where no file is there. A file that cannot be
/// written never stops the fit: the first reason is kept in `problem`.
///
/// A `staged` one (a parametric fit, whose results are published as one set at its end) writes into a staging folder
/// of its own, `analysis/patterns/.staging-<token>`, and moves its files into place only on `commit`, which the fit
/// calls once its set is published and while it still holds the project's results. A refused or cancelled fit leaves
/// the earlier files, another fit's staging folder is never touched, and this one's is removed when this ends.
class FittedPatternFiles {
   public:
    FittedPatternFiles(const Project& scan, std::string root, bool staged = false);
    ~FittedPatternFiles();
    FittedPatternFiles(const FittedPatternFiles&) = delete;
    FittedPatternFiles& operator=(const FittedPatternFiles&) = delete;
    FittedPatternFiles(FittedPatternFiles&&) = delete;
    FittedPatternFiles& operator=(FittedPatternFiles&&) = delete;
    void fitted(const std::string& dataset, const std::vector<PatternSource>& patterns);
    /// Moves the staged files into `analysis/patterns`. Nothing for one that is not staged, or already committed.
    void commit();
    /// Writes the missing files of datasets fitted before this run whose rows are unchanged; never replaces a file.
    void finish(const Project& scan, const std::function<bool()>& cancelled);
    std::size_t files() const { return written_.size(); }
    const std::string& problem() const { return problem_; }

   private:
    void write(const std::string& name, const std::string& text);
    void remove_staging() noexcept;
    std::string root_;
    std::string staging_;  // the folder this writer stages into, inside root_
    bool staged_ = false;
    std::vector<std::string> staged_names_;
    std::vector<std::string> axes_;
    ScanDatasets listing_;
    // Each dataset's fit as its results row held it when the fit began; empty: no row.
    struct RowFit {
        double reduced_chi_square = 0.0;
        int iterations = 0;
        bool converged = false;
        bool operator==(const RowFit&) const = default;
    };
    std::vector<std::optional<RowFit>> start_rows_;
    std::vector<std::string> datasets_;
    std::vector<std::vector<std::string>> names_;
    std::unordered_map<std::string, std::size_t> places_;
    std::set<std::string> written_;
    std::string problem_;
};

}  // namespace edi
