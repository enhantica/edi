// SPDX-License-Identifier: BSD-3-Clause
// `analysis/patterns-index.csv`: whose pattern each file of `analysis/patterns` holds (ADR-0145).
// The files themselves name neither their dataset nor their fit, and a name may have been another
// dataset's in an earlier listing.
#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace edi::detail {

/// Beside the folder, not in it: it is written whenever the results are, also when the folder
/// refuses a removal.
inline constexpr const char* kPatternsIndex = "analysis/patterns-index.csv";

/// The fit a file is of, by what its results row says of it.
struct PatternFit {
    double reduced_chi_square = 0.0;
    int iterations = 0;
    /// Whether both are one fit: the same iterations and χ² to 1 part in 1000, more than a save
    /// rounds.
    bool same(const PatternFit& other) const;
};

/// One file of the folder. `current`: it holds the pattern of `fit`. Otherwise it is to be
/// removed, or was about to be replaced when the run stopped, and is nobody's result.
struct PatternEntry {
    std::string file;
    std::string dataset;
    std::string experiment;  ///< empty for a scan of one experiment
    bool current = false;
    std::optional<PatternFit> fit;  ///< none when it is not known
};

/// The index's rows, the last one of each file, without those that say it is gone. Nothing when
/// there is no index; throws std::runtime_error for one that cannot be read.
std::optional<std::vector<PatternEntry>> read_pattern_index(const std::string& root);
/// The index file holding `entries`.
std::string pattern_index_text(const std::vector<PatternEntry>& entries);
/// The line that records `entry`, or, with `gone`, that its file is no longer there.
std::string pattern_index_line(const PatternEntry& entry, bool gone = false);

/// The scan's fitted datasets by name, from `analysis/results.csv`: the fit each row records, none
/// for one that ended not physical. Nothing when there is no such file.
std::optional<std::map<std::string, std::optional<PatternFit>>> pattern_fits(
    const std::string& root);

}  // namespace edi::detail
