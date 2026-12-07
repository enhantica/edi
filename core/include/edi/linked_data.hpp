// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "edi/online_fetch.hpp"

namespace edi {
class Project;
struct BraggPdExperiment;
}

/// Reading a project's linked measured data before a fit, once for every interface (ADR-0130): the app, the command
/// line and Python each supply only their transport.
namespace edi::online {

/// Fill each experiment that links one file, a collection entry (`_data_source.collection_id`) or a web address
/// (`_data_source.url`) with its `digest`, and holds no data yet: from the shared cache when it holds the file, else
/// read from the collection at `sources` or from the address through `transport`, checked against the digest,
/// cached, and read into the experiment. A linked scan's files (`_data_source.file_count` above 1) are then
/// prepared from its collection entry (prepare_scan). An HDF5 series is left to its reader. Nothing is read for a project
/// without such links. Throws Unreachable naming the files no location could serve, std::invalid_argument for a
/// file that does not match its link. A web-linked HDF5 series with a block table (`blocks_digest`) is read block by
/// block through `ranges` when the host serves ranges, each block checked against the table, and otherwise
/// downloaded whole (I7).
void fill_linked_data(Project& project, const std::vector<std::string>& sources, const Transport& transport,
                      const RangeTransport& ranges = {});

/// A web-linked HDF5 series served block by block from its sparse copy in the cache (I7): `path` to read it at, and
/// `no_ranges`, set once the host answers a range request with anything but that range, after which the caller reads
/// the file whole.
struct ServedSeries {
    std::string path;
    std::shared_ptr<bool> no_ranges;
};
/// Serves `experiment`'s linked series (its `_data_source.url`, `digest` and `blocks_digest`) from the cache entry's
/// sparse copy named `name`, given the text of its block table: each block a read needs comes from the copy while it
/// matches the table, else through `ranges`, checked against the table before HDF5 sees it and written back into the
/// copy. Nothing when the table does not belong to the link. The serving lasts until nexus::stop_serving.
std::optional<ServedSeries> serve_series_blocks(const BraggPdExperiment& experiment, const std::string& name,
                                                const std::string& text, const RangeTransport& ranges);

/// The name a web-linked file is kept under in its cache entry: the experiment's data file name, else the address's
/// last segment, else `data`. Every interface keeps and looks it up by this one name.
std::string linked_cache_name(const BraggPdExperiment& experiment);

}  // namespace edi::online
