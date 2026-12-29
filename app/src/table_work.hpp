// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_TABLE_WORK_HPP
#define EDI_APP_TABLE_WORK_HPP

#include <cstdint>

namespace edi_app {

// What the tables have cost so far, counted where the work is done, on the GUI thread (ADR-0172). A test reads it before
// and after a step; the app itself never does.
struct TableWork {
    std::uint64_t rows_made = 0;      // table rows created, those made only to be measured included
    std::uint64_t options_built = 0;  // texts and refusals made for the entries of the shared lists
    std::uint64_t name_lookups = 0;   // names asked of an index
    std::uint64_t names_read = 0;     // names gone through to make an index
};

inline TableWork& table_work() {
    static TableWork work;
    return work;
}

}  // namespace edi_app

#endif  // EDI_APP_TABLE_WORK_HPP
