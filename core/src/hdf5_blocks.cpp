// SPDX-License-Identifier: BSD-3-Clause
#include "edi/hdf5_blocks.hpp"

#include <algorithm>
#include <vector>
#include <cstdint>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>

#ifdef EDI_HAS_HDF5
#include <cstdlib>
#include <cstring>
#include <new>

#include <H5FDdevelop.h>
#include <H5Ppublic.h>
#endif

namespace edi::nexus {

namespace {

// At most this many bytes of verified blocks are held per served file; past it the least recently used go.
constexpr std::uint64_t kHeldBytes = std::uint64_t{64} << 20;

struct Served {
    std::uint64_t size = 0;
    std::uint64_t block = 0;
    BlockFetch fetch;
    std::map<std::uint64_t, std::string> held;  // verified bytes by block
    std::list<std::uint64_t> recent;             // most recently used first
    std::uint64_t held_bytes = 0;
};

std::mutex& lock() {
    static std::mutex held;
    return held;
}

// Each served path's registrations, oldest first, by the id their handle removes; the newest answers.
std::map<std::string, std::vector<std::pair<std::uint64_t, std::shared_ptr<Served>>>>& served() {
    static std::map<std::string, std::vector<std::pair<std::uint64_t, std::shared_ptr<Served>>>> held;
    return held;
}

std::shared_ptr<Served> served_for(const std::string& path) {
    const std::lock_guard guard(lock());
    const auto found = served().find(path);
    return found == served().end() || found->second.empty() ? nullptr : found->second.back().second;
}

// Registration `id` of `path`, or null once its handle has gone.
std::shared_ptr<Served> served_by(const std::string& path, std::uint64_t id) {
    const std::lock_guard guard(lock());
    const auto found = served().find(path);
    if (found == served().end()) return nullptr;
    for (const auto& [each, one] : found->second)
        if (each == id) return one;
    return nullptr;
}

thread_local ReadPin pinned;  // set by ServingScope for one read

// What a serve_blocks handle owns: the registration it removes when it goes.
struct Registration {
    std::string path;
    std::uint64_t id = 0;
};

}  // namespace

Serving serve_blocks(const std::string& path, std::uint64_t size, std::uint64_t block, BlockFetch fetch) {
    if (block == 0) throw std::invalid_argument("a block of 0 bytes");
    auto one = std::make_shared<Served>();
    one->size = size;
    one->block = block;
    one->fetch = std::move(fetch);
    static std::uint64_t next_id = 0;
    std::uint64_t id = 0;
    {
        const std::lock_guard guard(lock());
        id = ++next_id;
        served()[path].emplace_back(id, std::move(one));
    }
    // The handle's end removes its own registration only.
    return {new Registration{path, id}, [](const void* held) {
                const std::unique_ptr<const Registration> owned(static_cast<const Registration*>(held));
                const std::uint64_t mine = owned->id;
                const std::lock_guard guard(lock());
                const auto found = served().find(owned->path);
                if (found == served().end()) return;
                auto& stack = found->second;
                stack.erase(std::remove_if(stack.begin(), stack.end(), [mine](const auto& each) { return each.first == mine; }),
                            stack.end());
                if (stack.empty()) served().erase(found);
            }};
}

bool is_served(const std::string& path) { return served_for(path) != nullptr; }

std::uint64_t serving_id(const Serving& serving) {
    return serving == nullptr ? 0 : static_cast<const Registration*>(serving.get())->id;
}

ServingScope::ServingScope(std::string path, std::uint64_t serving) : previous_(std::move(pinned)) {
    pinned = {std::move(path), serving, std::make_shared<std::optional<std::uint64_t>>()};
}

ServingScope::ServingScope(ReadPin pin) : previous_(std::move(pinned)) { pinned = std::move(pin); }

ServingScope::~ServingScope() { pinned = std::move(previous_); }

ReadPin pinned_serving() { return pinned; }

bool is_serving(const std::string& path, std::uint64_t serving) { return served_by(path, serving) != nullptr; }

std::uint64_t serving_of(const std::string& path) {
    const std::lock_guard guard(lock());
    const auto found = served().find(path);
    return found == served().end() || found->second.empty() ? 0 : found->second.back().first;
}

void begin_block_read(const std::string& path, std::uint64_t serving) {
    const auto one = served_by(path, serving);
    if (one == nullptr) return;
    const std::lock_guard guard(lock());
    if (pinned.missing && pinned.serving == serving && pinned.path == path) pinned.missing->reset();
    while (!one->recent.empty() && one->held_bytes > kHeldBytes) {
        const auto oldest = one->held.find(one->recent.back());
        one->held_bytes -= oldest->second.size();
        one->held.erase(oldest);
        one->recent.pop_back();
    }
}

std::optional<std::uint64_t> missing_block(const std::string& path, std::uint64_t serving) {
    if (!pinned.missing || pinned.serving != serving || pinned.path != path) return std::nullopt;
    const std::lock_guard guard(lock());
    return *pinned.missing;
}

void fetch_block(const std::string& path, std::uint64_t serving, std::uint64_t index) {
    const auto one = served_by(path, serving);
    if (one == nullptr) throw std::invalid_argument(path + " is no longer served by the project that read it");
    if (index * one->block >= one->size) throw std::invalid_argument(path + ": block " + std::to_string(index) + " is past the file");
    std::string bytes = one->fetch(index);
    const std::uint64_t expected = std::min(one->block, one->size - index * one->block);
    if (bytes.size() != expected)
        throw std::invalid_argument(path + ": block " + std::to_string(index) + " has " + std::to_string(bytes.size()) +
                                    " bytes, not " + std::to_string(expected));
    const std::lock_guard guard(lock());
    if (one->held.count(index) != 0) return;
    one->held_bytes += bytes.size();
    one->recent.push_front(index);
    one->held.emplace(index, std::move(bytes));
}

std::uint64_t fetch_remaining(const std::string& path, std::uint64_t serving, std::uint64_t from,
                              std::uint64_t* progress) {
    const auto one = served_by(path, serving);
    if (one == nullptr) throw std::invalid_argument(path + " is no longer served by the project that read it");
    const std::uint64_t count = (one->size + one->block - 1) / one->block;
    for (std::uint64_t index = from; index < count; ++index) {
        if (progress != nullptr) *progress = index;
        const std::string bytes = one->fetch(index);
        const std::uint64_t expected = std::min(one->block, one->size - index * one->block);
        if (bytes.size() != expected)
            throw std::invalid_argument(path + ": block " + std::to_string(index) + " has " +
                                        std::to_string(bytes.size()) + " bytes, not " + std::to_string(expected));
    }
    if (progress != nullptr) *progress = count;
    return count;
}

std::uint64_t serving_for_read(const std::string& path) {
    return pinned.serving != 0 && pinned.path == path ? pinned.serving : 0;
}

void begin_block_read(const std::string& path) { begin_block_read(path, serving_for_read(path)); }

std::optional<std::uint64_t> missing_block(const std::string& path) { return missing_block(path, serving_for_read(path)); }

void fetch_block(const std::string& path, std::uint64_t index) { fetch_block(path, serving_for_read(path), index); }

std::uint64_t fetch_remaining(const std::string& path, std::uint64_t from, std::uint64_t* progress) {
    return fetch_remaining(path, serving_for_read(path), from, progress);
}

#ifdef EDI_HAS_HDF5

namespace {

// One open file: the public part libhdf5 fills, then the sparse copy and the addresses libhdf5 tracks.
struct BlockFile {
    H5FD_t pub{};  // first, as every driver's file must begin
    std::string path;
    std::shared_ptr<Served> served;
    haddr_t eoa = 0;
    haddr_t eof = 0;
};

H5FD_t* open_file(const char* name, unsigned flags, hid_t, haddr_t) {
    if ((flags & H5F_ACC_RDWR) != 0) return nullptr;  // read only
    // A read opens the registration it pinned, never another one serving the same path.
    std::shared_ptr<Served> one = pinned.serving != 0 && pinned.path == name ? served_by(name, pinned.serving) : nullptr;
    if (one == nullptr) return nullptr;
    auto* file = new (std::nothrow) BlockFile;  // NOLINT(cppcoreguidelines-owning-memory): libhdf5 owns it until close
    if (file == nullptr) return nullptr;
    std::memset(&file->pub, 0, sizeof(file->pub));
    file->path = name;
    file->eof = static_cast<haddr_t>(one->size);
    file->served = std::move(one);
    return &file->pub;
}

herr_t close_file(H5FD_t* handle) {
    delete reinterpret_cast<BlockFile*>(handle);  // NOLINT(cppcoreguidelines-owning-memory,cppcoreguidelines-pro-type-reinterpret-cast)
    return 0;
}

// Two opens are the same file only under the same registration: libhdf5 shares an open file it compares equal, and
// two projects can serve one path.
int compare(const H5FD_t* a, const H5FD_t* b) {
    const auto* left = reinterpret_cast<const BlockFile*>(a);   // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
    const auto* right = reinterpret_cast<const BlockFile*>(b);  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
    if (const int by_path = left->path.compare(right->path); by_path != 0) return by_path;
    return std::less<const Served*>{}(left->served.get(), right->served.get())   ? -1
           : std::less<const Served*>{}(right->served.get(), left->served.get()) ? 1
                                                                                 : 0;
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

// A read inside the file comes from held, verified blocks only; past the end of the file it is zeros, as libhdf5
// expects. A block not held fails the read and is recorded, for the reader to fetch.
herr_t read_file(H5FD_t* handle, H5FD_mem_t, hid_t, haddr_t address, size_t size, void* buffer) {
    auto* file = reinterpret_cast<BlockFile*>(handle);  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
    auto* out = static_cast<char*>(buffer);
    Served& one = *file->served;
    const std::uint64_t end = address + size;
    const std::uint64_t inside = std::min<std::uint64_t>(end, file->eof);
    const std::lock_guard guard(lock());
    for (std::uint64_t at = address; at < inside;) {
        const std::uint64_t index = at / one.block;
        const auto found = one.held.find(index);
        if (found == one.held.end()) {
            // Recorded for the read that asked (its pin, carried here by Worker::run), never on the registration.
            if (pinned.missing && !*pinned.missing) *pinned.missing = index;
            return -1;
        }
        const std::uint64_t offset = at - index * one.block;
        const std::uint64_t count = std::min<std::uint64_t>(inside - at, found->second.size() - offset);
        std::memcpy(out + (at - address), found->second.data() + offset, static_cast<size_t>(count));
        at += count;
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
    if (pinned.serving == 0 || pinned.path != path || served_by(path, pinned.serving) == nullptr) return -1;
    return driver();
}

#else

std::int64_t block_driver_for(const std::string&) { return -1; }

#endif

}  // namespace edi::nexus
