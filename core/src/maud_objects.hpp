// SPDX-License-Identifier: BSD-3-Clause
// The objects of a MAUD analysis (`.par`), as the MAUD instrument reader walks them (ADR-0129), for the MAUD project
// importer (ADR-0142): one walk of MAUD's object markers serves both.
#ifndef EDI_MAUD_OBJECTS_HPP
#define EDI_MAUD_OBJECTS_HPP

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "edi/instrument_file.hpp"
#include "edi/io.hpp"
#include "instrument_text.hpp"

namespace edi::detail {

// One value, as the lexer read it, and its line. The line keeps MAUD's comments, where `#ref` and `#equalTo` sit.
struct MaudItem {
    instrument_text::CifToken value;
    std::size_t line = 0;
};

// One `#subordinateObject_` object: its lower-cased name, its lines, the enclosing object and its own items, loop
// values included. A data set that holds an instrument names that instrument's bank.
struct MaudNode {
    std::string name;
    std::size_t first = 0, end = 0;
    std::optional<std::size_t> parent;
    std::map<std::string, std::vector<MaudItem>> items;
    std::optional<std::string> bank;
};

struct MaudAnalysis {
    std::vector<MaudNode> objects;  // in file order, across data blocks
    InstrumentFile instruments;     // as read_maud reads them
};

// Refuses a file with no MAUD instrument, as read_maud does.
MaudAnalysis read_maud_analysis(instrument_text::Source& file);

// A MAUD analysis as a project (ADR-0142), for the project importers.
Project import_maud_project(const std::string& path, const WarningSink& on_warning = {});

}  // namespace edi::detail

#endif
