// SPDX-License-Identifier: BSD-3-Clause
#include "edi/hdf5_blocks.hpp"

#include <algorithm>
#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>

#ifdef EDI_HAS_HDF5
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <new>

#include <H5FDdevelop.h>
#include <H5Ppublic.h>
#endif

namespace edi::nexus {

namespace {

struct Served {
    std::uint64_t size = 0;
    std::uint64_t block = 0;
    std::set<std::uint64_t> present;
    std::optional<std::uint64_t> missing;
};

std::mutex& lock() {
    static std::mutex held;
    return held;
}

std::map<std::string, Served>& served() {
    static std::map<std::string, Served> held;
    return held;
}

}  // namespace

void serve_blocks(const std::string& path, std::uint64_t size, std::uint64_t block) {
    if (block == 0) throw std::invalid_argument("a block of 0 bytes");
    const std::lock_guard guard(lock());
    Served& one = served()[path];
    if (one.size != size || one.block != block) one = Served{size, block, {}, {}};
}

void add_block(const std::string& path, std::uint64_t index) {
    const std::lock_guard guard(lock());
    const auto found = served().find(path);
    if (found == served().end()) throw std::invalid_argument(path + " is not served block by block");
    found->second.present.insert(index);
    found->second.missing.reset();
}

std::optional<std::uint64_t> missing_block(const std::string& path) {
    const std::lock_guard guard(lock());
    const auto found = served().find(path);
    if (found == served().end()) return std::nullopt;
    return found->second.missing;
}

void stop_serving(const std::string& path) {
    const std::lock_guard guard(lock());
    served().erase(path);
}

#ifdef EDI_HAS_HDF5

namespace {

// One open file: the public part libhdf5 fills, then the sparse copy and the addresses libhdf5 tracks.
struct BlockFile {
    H5FD_t pub;  // first, as every driver's file must begin
    std::string path;
    std::ifstream stream;
    haddr_t eoa = 0;
    haddr_t eof = 0;
};

H5FD_t* open_file(const char* name, unsigned flags, hid_t, haddr_t) {
    if ((flags & H5F_ACC_RDWR) != 0) return nullptr;  // read only
    std::uint64_t size = 0;
    {
        const std::lock_guard guard(lock());
        const auto found = served().find(name);
        if (found == served().end()) return nullptr;
        size = found->second.size;
    }
    auto* file = new (std::nothrow) BlockFile;  // NOLINT(cppcoreguidelines-owning-memory): libhdf5 owns it until close
    if (file == nullptr) return nullptr;
    std::memset(&file->pub, 0, sizeof(file->pub));
    file->path = name;
    file->stream.open(name, std::ios::binary);
    if (!file->stream) {
        delete file;  // NOLINT(cppcoreguidelines-owning-memory)
        return nullptr;
    }
    file->eof = static_cast<haddr_t>(size);
    return &file->pub;
}

herr_t close_file(H5FD_t* handle) {
    delete reinterpret_cast<BlockFile*>(handle);  // NOLINT(cppcoreguidelines-owning-memory,cppcoreguidelines-pro-type-reinterpret-cast)
    return 0;
}

int compare(const H5FD_t* a, const H5FD_t* b) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return reinterpret_cast<const BlockFile*>(a)->path.compare(reinterpret_cast<const BlockFile*>(b)->path);
}

herr_t query(const H5FD_t*, unsigned long* flags) {
    if (flags != nullptr) *flags = 0;
    return 0;
}

haddr_t get_eoa(const H5FD_t* handle, H5FD_mem_t) {
    return reinterpret_cast<const BlockFile*>(handle)->eoa;  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
}

herr_t set_eoa(H5FD_t* handle, H5FD_mem_t, haddr_t address) {
    reinterpret_cast<BlockFile*>(handle)->eoa = address;  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
    return 0;
}

haddr_t get_eof(const H5FD_t* handle, H5FD_mem_t) {
    return reinterpret_cast<const BlockFile*>(handle)->eof;  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
}

// A read inside present blocks comes from the sparse copy; past the end of the file it is zeros, as libhdf5 expects.
// A read that needs a missing block fails and records it, so the caller can fetch it.
herr_t read_file(H5FD_t* handle, H5FD_mem_t, hid_t, haddr_t address, size_t size, void* buffer) {
    auto* file = reinterpret_cast<BlockFile*>(handle);  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
    auto* out = static_cast<char*>(buffer);
    const std::uint64_t end = address + size;
    const std::uint64_t inside = std::min<std::uint64_t>(end, file->eof);
    if (address < inside) {
        const std::lock_guard guard(lock());
        const auto found = served().find(file->path);
        if (found == served().end()) return -1;
        Served& one = found->second;
        for (std::uint64_t index = address / one.block; index * one.block < inside; ++index) {
            if (one.present.count(index) == 0) {
                one.missing = index;
                return -1;
            }
        }
    }
    if (address < inside) {
        file->stream.clear();
        file->stream.seekg(static_cast<std::streamoff>(address));
        file->stream.read(out, static_cast<std::streamsize>(inside - address));
        if (!file->stream) return -1;
    }
    const std::uint64_t filled = address < inside ? inside - address : 0;
    std::memset(out + filled, 0, size - static_cast<size_t>(filled));
    return 0;
}

herr_t write_refused(H5FD_t*, H5FD_mem_t, hid_t, haddr_t, size_t, const void*) { return -1; }

hid_t driver() {
    static const hid_t id = [] {
        H5FD_class_t cls{};
        cls.version = H5FD_CLASS_VERSION;
        cls.value = static_cast<H5FD_class_value_t>(580);  // a value outside libhdf5's reserved range
        cls.name = "edi_blocks";
        cls.maxaddr = static_cast<haddr_t>(INT64_MAX);
        cls.fc_degree = H5F_CLOSE_WEAK;
        cls.open = open_file;
        cls.close = close_file;
        cls.cmp = compare;
        cls.query = query;
        cls.get_eoa = get_eoa;
        cls.set_eoa = set_eoa;
        cls.get_eof = get_eof;
        cls.read = read_file;
        cls.write = write_refused;
        const H5FD_mem_t map[] = H5FD_FLMAP_DICHOTOMY;
        std::memcpy(cls.fl_map, map, sizeof(map));
        return H5FDregister(&cls);
    }();
    return id;
}

}  // namespace

std::int64_t block_driver_for(const std::string& path) {
    {
        const std::lock_guard guard(lock());
        if (served().count(path) == 0) return -1;
    }
    return driver();
}

#else

std::int64_t block_driver_for(const std::string&) { return -1; }

#endif

}  // namespace edi::nexus
