// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_CELL_SEARCH_HPP
#define EDI_CELL_SEARCH_HPP

// The search of the unit cell and the zero shift before the first fit of a powder pattern (edi ADR-0171). A fit finds
// only peaks that overlap already; this compares the measured peaks with the calculated positions over a range of cells.

#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "edi/model.hpp"

namespace edi {

struct CellSearchOptions {
    std::vector<std::string> experiments;          ///< the powder experiments to use; empty: every one a fit uses
    std::optional<std::set<std::string>> lengths;  ///< identity paths of the cell lengths it may change; none: every
                                                   ///< length symmetry and constraints leave free
    double range = 0.06;                           ///< the largest relative change of a length
    std::function<bool()> should_cancel;           ///< asked between the calculations and trial cells
};

/// One value the search changed.
struct CellSearchChange {
    std::string path;
    double start = 0.0;
    double value = 0.0;
};

struct CellSearchResult {
    std::string reason;                     ///< why nothing changed; empty when something did
    std::string structure;                  ///< the phase searched first, the strongest one
    std::vector<CellSearchChange> changes;  ///< the lengths, then the 2theta offsets
    double score_start = 0.0;  ///< how well the peaks agree, 0 to 1, before the search and at its end
    double score = 0.0;
    int calculations = 0;  ///< full calculations of the pattern
    int cells = 0;         ///< trial cells compared
    double seconds = 0.0;
    /// The largest relative change of a length.
    double largest_change = 0.0;
};

/// Looks for the cell lengths and 2theta offsets at which the calculated reflections lie on the measured peaks, and
/// writes them onto `project` when they agree clearly better than its own values. Angles, and lengths tied by symmetry,
/// follow or stay. The project's peak widths, scale and background are not used. A time-of-flight offset is not searched.
/// `changes` holds what to write back when the fit that follows does not end lower. Never throws for a pattern it
/// cannot use: `reason` says why.
CellSearchResult search_cell(Project& project, const CellSearchOptions& options = {});

/// Writes the values before the search back.
void undo_cell_search(Project& project, const CellSearchResult& result);

}  // namespace edi

#endif  // EDI_CELL_SEARCH_HPP
