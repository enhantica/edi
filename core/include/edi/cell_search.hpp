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
    std::function<bool()> should_cancel;           ///< asked between the calculations and trial cells
};

/// One value the search changed.
struct CellSearchChange {
    std::string path;
    double start = 0.0;
    double value = 0.0;
};

struct CellSearchResult {
    std::string reason;                     ///< why nothing changed; empty exactly when `changes` is not
    std::string structure;                  ///< the main phase, the only one searched
    std::vector<CellSearchChange> changes;  ///< the lengths, then the 2theta offsets
    double score_start = 0.0;  ///< how well the peaks agree, 0 to 1, before the search and at its end
    double score = 0.0;
    double explained = 0.0;    ///< the part of the strongest measured peaks the cell found has a reflection for
    double by_chance = 0.0;    ///< the part a cell with as many reflections anywhere would have by chance
    double sure = 0.0;         ///< how far `explained` is above that, in standard deviations of chance
    std::size_t peaks = 0;     ///< how many strong peaks were asked
    int calculations = 0;  ///< full calculations of the pattern
    int cells = 0;         ///< trial cells compared
    double seconds = 0.0;
    /// The largest relative change of a length.
    double largest_change = 0.0;
};

/// Looks for the cell lengths of the main phase and the 2theta offsets at which its calculated reflections lie on the
/// measured peaks, and writes them onto `project` when they agree clearly better than its own values and leave hardly
/// any strong measured peak without a reflection, clearly fewer than chance would. A cell at the edge of the range is
/// not taken. The main phase is the one with the largest share of the calculated pattern; when that is not clear,
/// nothing changes. Every other phase keeps its cell, but a magnetic phase of its own in the same crystal follows.
/// Angles stay, and lengths tied by symmetry follow. The project's peak widths and background are not used. A
/// time-of-flight offset is not searched. The search works on a copy and writes all values together at the end: one that
/// finds nothing, a Stop or an exception leaves the project as it was, with its uncertainties. A search that would be
/// too much work is not begun; that depends on the project alone, not on the computer. `changes` holds what to write
/// back when the fit that follows does not end lower. Never throws for a pattern it cannot use: `reason` says why. A
/// structure whose symmetry modes from a file need its cell keeps it.
CellSearchResult search_cell(Project& project, const CellSearchOptions& options = {});

/// Writes the values before the search back.
void undo_cell_search(Project& project, const CellSearchResult& result);

}  // namespace edi

#endif  // EDI_CELL_SEARCH_HPP
