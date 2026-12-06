#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace edi::nexus {

/// Reads of the HDF5 file at `path` served block by block (edi ADR-0130): `path` is a sparse copy of a `size`-byte
/// file that holds only the blocks `add_block` names, each `block` bytes. While a path is served, every edi read of
/// it goes through this driver. A read that needs a missing block fails, and `missing_block` then names that block,
/// so the caller fetches and checks it, adds it and runs the read again. libhdf5 itself still runs only on the
/// worker; the fetch happens on the caller's thread.
void serve_blocks(const std::string& path, std::uint64_t size, std::uint64_t block);
void add_block(const std::string& path, std::uint64_t index);
/// The first block the last failed read of `path` needed, if a missing block failed it.
std::optional<std::uint64_t> missing_block(const std::string& path);
/// Whether `path` is served, and the driver's id (an `hid_t`) when it is, else -1.
std::int64_t block_driver_for(const std::string& path);
void stop_serving(const std::string& path);

}  // namespace edi::nexus
