// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace edi::nexus {

/// Gives the verified bytes of one block of a file served block by block, or throws (online::Unreachable when the
/// host could not be reached, std::invalid_argument for a refusal or a block that fails its check).
using BlockFetch = std::function<std::string(std::uint64_t index)>;

/// Reads of the HDF5 file at `path` served block by block (edi ADR-0130): `path` names a `size`-byte file read in
/// blocks of `block` bytes. While a path is served, every edi read of it goes through this driver, and the bytes a
/// read returns are only bytes `fetch` gave, kept in memory, so a file changed on disk after a check never reaches a
/// read. A read that needs a block not held fails inside libhdf5 and records it; the reader (`read_with_blocks`)
/// then fetches it on its own thread and runs the read again, so only the blocks a read touches are fetched.
/// The path stays served while the returned handle lives; serving it again stacks a newer registration, which answers
/// until its own handle goes, so one owner never replaces or ends another's. A sparse copy (named `.blocks-…`) that
/// nothing serves any more is never read as an ordinary file.
using Serving = std::shared_ptr<const void>;
[[nodiscard]] Serving serve_blocks(const std::string& path, std::uint64_t size, std::uint64_t block, BlockFetch fetch);
/// The id of the registration a serve_blocks handle keeps, as serving_of answers it; 0 for an empty handle.
std::uint64_t serving_id(const Serving& serving);
/// Whether `path` is served. No HDF5 call, so any thread may ask.
bool is_served(const std::string& path);
/// The registration that answers reads of `path` now, by an id no other registration has had, or 0 when it is not
/// served. What was read under one registration is not what another one serves. No HDF5 call.
std::uint64_t serving_of(const std::string& path);
/// The driver's id (an `hid_t`) for `path` when this thread's pin names a registration still serving it, else -1. Registers the driver with libhdf5 the first time, so it
/// is asked only on the HDF5 worker.
std::int64_t block_driver_for(const std::string& path);

/// What one read keeps to: the path, its registration, and the read's own record of the first block it needed and
/// did not hold. The record belongs to that read alone, so two reads of one registration never share it.
struct ReadPin {
    std::string path;
    std::uint64_t serving = 0;
    std::shared_ptr<std::optional<std::uint64_t>> missing;
};

/// One read and its retries keep to the registration of `path` that answered when the read began (`serving`, from
/// serving_of): while this lives on a thread, libhdf5 opens `path` there through that registration only, and refuses
/// once it has gone, even when a newer one serves the path. Worker::run carries it to the HDF5 worker with its job.
/// The first form gives the read a record of its own for its missing block.
class ServingScope {
   public:
    ServingScope(std::string path, std::uint64_t serving);
    explicit ServingScope(ReadPin pin);
    ~ServingScope();
    ServingScope(const ServingScope&) = delete;
    ServingScope& operator=(const ServingScope&) = delete;
    ServingScope(ServingScope&&) = delete;
    ServingScope& operator=(ServingScope&&) = delete;

   private:
    ReadPin previous_;
};
/// The pin a ServingScope set on this thread, or an empty path.
ReadPin pinned_serving();

/// Whether registration `serving` of `path` still serves it.
bool is_serving(const std::string& path, std::uint64_t serving);
/// Before a read of a served `path` under registration `serving`: drops held blocks past the memory bound (never
/// during a read, so one read's blocks stay together) and clears this thread's pinned read's missing block.
void begin_block_read(const std::string& path, std::uint64_t serving);
/// The first block this thread's pinned read of `path` under `serving` needed and did not hold, if any; nothing when no
/// such read is pinned here. A read libhdf5 reported as a success (an existence probe answering "absent") may still
/// have missed one.
std::optional<std::uint64_t> missing_block(const std::string& path, std::uint64_t serving);
/// Fetch block `index` of `path` through registration `serving`'s `fetch` on this thread and hold it there. Throws
/// what `fetch` throws, or std::invalid_argument for a block of the wrong size or a registration that has gone.
void fetch_block(const std::string& path, std::uint64_t serving, std::uint64_t index);
/// Fetch every block of `path` from block `from` on through its `fetch`, in order, without holding them: what `fetch`
/// gives is checked and kept where it keeps it (a sparse copy). Answers the block count once all are fetched, so a
/// caller interrupted by what `fetch` throws goes on from the block it got to (`progress`, updated as it goes).
std::uint64_t fetch_remaining(const std::string& path, std::uint64_t serving, std::uint64_t from,
                              std::uint64_t* progress);

/// The same, for the registration a read of `path` on this thread keeps to: the one a ServingScope pinned, else 0. A
/// read never adopts whichever registration is newest: a served copy read without its own is refused.
std::uint64_t serving_for_read(const std::string& path);
void begin_block_read(const std::string& path);
std::optional<std::uint64_t> missing_block(const std::string& path);
void fetch_block(const std::string& path, std::uint64_t index);
std::uint64_t fetch_remaining(const std::string& path, std::uint64_t from, std::uint64_t* progress);

}  // namespace edi::nexus
