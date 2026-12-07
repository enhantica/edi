#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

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
/// Whether `path` is served. No HDF5 call, so any thread may ask.
bool is_served(const std::string& path);
/// The registration that answers reads of `path` now, by an id no other registration has had, or 0 when it is not
/// served. What was read under one registration is not what another one serves. No HDF5 call.
std::uint64_t serving_of(const std::string& path);
/// The driver's id (an `hid_t`) for a served `path`, else -1. Registers the driver with libhdf5 the first time, so it
/// is asked only on the HDF5 worker.
std::int64_t block_driver_for(const std::string& path);

/// Before a read of a served `path`: drops held blocks past the memory bound (never during a read, so one read's
/// blocks stay together) and forgets the last missing block.
void begin_block_read(const std::string& path);
/// The first block the last read of `path` needed and did not hold, if any. A read libhdf5 reported as a success (an
/// existence probe answering "absent") may still have missed one.
std::optional<std::uint64_t> missing_block(const std::string& path);
/// Fetch block `index` of `path` through its `fetch` on this thread and hold it. Throws what `fetch` throws, or
/// std::invalid_argument for a block of the wrong size.
void fetch_block(const std::string& path, std::uint64_t index);
/// Fetch every block of `path` from block `from` on through its `fetch`, in order, without holding them: what `fetch`
/// gives is checked and kept where it keeps it (a sparse copy). Answers the block count once all are fetched, so a
/// caller interrupted by what `fetch` throws goes on from the block it got to (`progress`, updated as it goes).
std::uint64_t fetch_remaining(const std::string& path, std::uint64_t from, std::uint64_t* progress);

}  // namespace edi::nexus
