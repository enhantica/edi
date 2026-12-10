// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "edi/online_fetch.hpp"
#include "edi/online_link.hpp"

namespace edi {
class Project;
struct BraggPdExperiment;
class ScanDemand;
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
/// downloaded whole (I7). A web-linked file read whole is written to the cache as it arrives through `to_file`, or
/// through `transport` in memory when none is given.
struct PreparedData;
PreparedData fill_linked_data(Project& project, const std::vector<std::string>& sources, const Transport& transport,
                              const RangeTransport& ranges = {}, const FileTransport& to_file = {});

/// Where a collection entry's bytes come from: each interface reads collections its own way (the app also from its
/// bundled examples), and everything after the bytes arrive is prepare_linked_data's. `file` gives the one file of
/// entry `id` named `name` (empty: its only file); `members` lists a several-file entry; `member` reads one member.
/// A reply that is not ok with `outage` set means the source could not be reached.
struct CollectionFile {
    Reply reply;
    std::string name;  // the file's name in the entry, which the cache keeps it under
};
struct CollectionReader {
    /// Entry `id`'s file `name`, read whole, never more than `limit` bytes.
    std::function<CollectionFile(const std::string& id, const std::string& name, std::uint64_t limit)> file;
    std::function<std::vector<ListedFile>(const std::string& id)> members;
    std::function<MemberReply(const std::string& id, const ListedFile& member)> member;
    /// The web addresses entry `id`'s file `name` is read from in blocks by range, in the order to try them: the
    /// location whose index lists it first, then the other web locations (each block is checked against the link's
    /// table, so any of them serves). Empty when there are none. Throws std::invalid_argument when no index that
    /// answered lists it, Unreachable when none could be read.
    std::function<std::vector<std::string>(const std::string& id, const std::string& name)> address;
    /// Told of a scan read on demand once its file list is checked, before any of its files is read.
    std::function<void(const std::shared_ptr<edi::ScanDemand>&)> listed;
};
/// The reader of the collections at `sources` (an index, then each entry's files), through `transport`.
CollectionReader collection_reader(const std::vector<std::string>& sources, const Transport& transport);

/// What prepare_linked_data left each linked experiment reading from: `files[i]`, the verified cache file experiment
/// `i` was read from (empty when it links none, or holds its data and its copy has gone), `scan_folder` a linked scan's
/// verified folder, `series_file` a linked HDF5 series' file (whole, or the sparse copy it is served from).
struct PreparedData {
    std::vector<std::string> files;
    std::string scan_folder;
    std::string series_file;
    bool served = false;
    std::shared_ptr<const void> serving;  // keeps a series read in blocks served; hold it while reading its points
    std::uint64_t series_serving = 0;      // that registration's id (nexus::serving_id), also kept in the project
    // What keeps the checked views scan_folder and series_file (a series read whole) name; copy them to every project
    // that reads those paths.
    std::shared_ptr<const void> scan_folder_hold;
    // A scan prepared on demand: its file list and what is local so far (Project::linked_scan_demand).
    std::shared_ptr<edi::ScanDemand> scan_demand;
    std::shared_ptr<const void> series_file_hold;
    // What the user should hear though nothing failed: a damaged cache copy deleted while the experiment kept the
    // data it already held.
    std::vector<std::string> warnings;
    // The links whose file came and is not read (linked_data_refusal), each with its experiment and the reason, also in
    // `warnings`. `files` is empty there.
    std::vector<std::string> refused;
};

/// The one way linked data reaches a fit, a view, a load or a copy (ADR-0130), whatever the interface: every call
/// checks what the cache holds against the project's links, whether or not the experiment already holds its data,
/// fetches what is missing or no longer matches (by range for a series with a block table), keeps it in the cache,
/// and prepares it (each experiment's data, the scan's folder, the series' template). `files` reads the collections,
/// `transport` web addresses, `ranges` byte ranges, `to_file` a web address's whole file straight to the cache (by
/// default `transport`, in memory). Throws as fill_linked_data does.
PreparedData prepare_linked_data(Project& project, const CollectionReader& files, const Transport& transport,
                                 const RangeTransport& ranges = {}, const FileTransport& to_file = {});

/// A web-linked HDF5 series served block by block from its sparse copy in the cache (I7): `path` to read it at, and
/// `no_ranges`, set once the host answers a range request with anything but that range, after which the caller reads
/// the file whole.
struct ServedSeries {
    std::string path;
    std::shared_ptr<bool> no_ranges;
    std::shared_ptr<const void> serving;  // the path is served while this lives (nexus::serve_blocks)
    std::uint64_t id = 0;                 // its registration, which this series' reads keep to (nexus::ServingScope)
};
/// Serves `experiment`'s linked series (its `digest` and `blocks_digest`) from the cache entry's sparse copy named
/// `name`, given the text of its block table: each block a read needs comes from the copy while it matches the table,
/// else through `ranges` from `url` (its web address, or its collection file's), checked against the table before
/// HDF5 sees it and written back into the copy. Once the host answers a range request with anything but that range,
/// the file is read whole through `to_file` instead, written to a staging file, checked against the link's size and
/// digest and copied into the copy, which then serves every block: a fit that has started goes on. Nothing when the table does not belong
/// to the link. The serving lasts while the answer's `serving` lives. With `url` empty, `locate` gives the address the
/// first time a block is not in the copy, so a series whose blocks are all held reads offline; an empty address then
/// reads the file whole, as a host without ranges does. `locate` may give several addresses (mirrors): a read moves
/// to the next only when one cannot be reached.
std::optional<ServedSeries> serve_series_blocks(const BraggPdExperiment& experiment, const std::string& name,
                                                const std::string& url, const std::string& text,
                                                const RangeTransport& ranges, const FileTransport& to_file,
                                                const std::function<std::vector<std::string>()>& locate = {});

/// Download of a series read in blocks: fetches every block of `path` it does not hold yet through `serving` (its
/// registration, from the experiment's link), from block `*next` on, keeping `*next` at the block it got to so a
/// caller interrupted by what the fetch throws goes on from there. Once all are here and checked against the block
/// table the copy is the whole file: it is kept as such once its digest agrees with `experiment`'s, and its path is
/// answered. Throws what the fetch throws, or std::invalid_argument when the file does not match.
std::string complete_served_series(const BraggPdExperiment& experiment, const std::string& path, std::uint64_t serving,
                                   std::uint64_t* next);

/// What a load route or Download has just fetched, kept in the cache by the same path (ADR-0130). keep_fetched_file
/// copies `local` into the entry of `digest` as `name`, checked against the digest, and answers where it is kept;
/// keep_fetched_series also keeps a series' block table and sets the link's `blocks` and `blocks_digest` from it;
/// keep_fetched_files keeps a scan's files, each checked against `members` and the list against the link.
std::string keep_fetched_file(const std::string& digest, const std::string& name, const std::string& local);
void keep_fetched_series(ExperimentBase& experiment, const std::string& name, const std::string& kept);
std::string keep_fetched_files(const DataLink& link, std::vector<ListedFile> members, const MemberFetch& fetch);

/// The name a web-linked file is kept under in its cache entry: the experiment's data file name, else the address's
/// last segment, else `data`. Every interface keeps and looks it up by this one name.
std::string linked_cache_name(const BraggPdExperiment& experiment);

}  // namespace edi::online
