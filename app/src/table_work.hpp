// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_TABLE_WORK_HPP
#define EDI_APP_TABLE_WORK_HPP

#include <cstdint>

namespace edi_app {

// What the tables have cost so far, counted where the work is done, on the GUI thread (ADR-0172). A test reads it before
// and after a step; the app itself never does.
struct TableWork {
    std::uint64_t rows_made = 0;       // table rows created, those made only to be measured included
    std::uint64_t options_built = 0;   // texts and refusals made for the entries of the shared lists
    std::uint64_t options_read = 0;    // texts, names and refusals read from the shared lists, kept ones included
    std::uint64_t texts_measured = 0;  // entries measured for the width of a list
    std::uint64_t links_checked = 0;   // structures, experiments and links gone through to say what may be linked
    std::uint64_t name_lookups = 0;    // names asked of an index
    std::uint64_t names_read = 0;      // names gone through to make an index or a list of choices
};

inline TableWork& table_work() {
    static TableWork work;
    return work;
}

}  // namespace edi_app

#endif  // EDI_APP_TABLE_WORK_HPP
