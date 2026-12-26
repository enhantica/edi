// SPDX-License-Identifier: BSD-3-Clause
// Where a load's measured data can be read again (edi ADR-0149). A step of the history names these places instead of
// holding the data.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "edi/model.hpp"

namespace edi {

// An experiment's measured data: a pattern or reflections, and the loops its file carried along.
struct MeasuredColumns {
    std::optional<PdDataBase> data;
    std::optional<ReflnDataBase> reflections;
    std::optional<CarriedLoop> carried_reflections;  // a calculation's; not in the digest
    bool carried_calculation = false;  // the file held a calculation; not in the digest, a step keeps its own

    bool empty() const noexcept { return !data && !reflections; }
};
// Without the calculated columns.
MeasuredColumns measured_columns(const ExperimentBase& experiment);
// A copy with no measured or calculated data, which a reader can be given to build on.
BraggPdExperiment without_columns(const BraggPdExperiment& experiment);
// The SHA-256 of the measured columns, over their little-endian values. Two sets with one digest hold the same
// measured numbers; the reflections a calculation wrote into the file are not in it.
std::string columns_digest(const MeasuredColumns& columns);

// One place the data can be read from, and what it gave when it was read.
struct DataPlace {
    std::string path;         // of the file, in full
    std::uint64_t bytes = 0;  // its size, and its SHA-256
    std::string digest;
    std::string columns;  // columns_digest() of what `read` gave
    // Reads the file at `path`, with everything else the load gave its reader. Runs off the GUI thread.
    std::function<MeasuredColumns(const std::string& path)> read;
};
// The place at `path`, whose file gave `columns`. Throws std::invalid_argument when it cannot be read.
DataPlace data_place(const std::string& path, const MeasuredColumns& columns,
                     std::function<MeasuredColumns(const std::string& path)> read);

// The places of one experiment's data, the one to try first in front.
struct DataSource {
    std::vector<DataPlace> places;

    std::size_t bytes() const noexcept;
};
// Why `place` no longer holds the file it named, by its size and digest; empty when it does.
std::string changed_file(const DataPlace& place);
// The data, from the first place that still gives what it gave. Throws std::invalid_argument naming each file and why
// it was not used.
MeasuredColumns read_again(const DataSource& source);

}  // namespace edi
