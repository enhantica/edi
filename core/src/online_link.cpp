// SPDX-License-Identifier: BSD-3-Clause
#include "edi/online_link.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <thread>

#include "edi/model.hpp"
#include "edi/online_fetch.hpp"
#include "edi/safe_names.hpp"
#include "edi/scan_demand.hpp"
#include "whole_file.hpp"

#if defined(_WIN32)
#include "windows_sdk.hpp"
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace edi::online {
namespace {
namespace fs = std::filesystem;

std::string lower(std::string text) {
    for (char& c : text)
        if (c >= 'A' && c <= 'F') c = static_cast<char>(c - 'A' + 'a');
    return text;
}

std::mutex& root_mutex() {
    static std::mutex mutex;
    return mutex;
}
std::string& chosen_root() {
    static std::string root;
    return root;
}

std::string environment(const char* name) {
#if defined(_WIN32)
    char* value = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&value, &length, name) != 0 || value == nullptr) return {};
    const std::unique_ptr<char, decltype(&std::free)> held(value, &std::free);
    return std::string(value);
#else
    const char* value = std::getenv(name);
    return value == nullptr ? std::string() : std::string(value);
#endif
}

// The folder QStandardPaths::CacheLocation names for organisation and application "EasyDiffraction".
std::string platform_cache_root() {
#if defined(_WIN32)
    const std::string base = environment("LOCALAPPDATA");
    if (base.empty()) return {};
    return (fs::path(base) / "EasyDiffraction" / "EasyDiffraction" / "cache").string();
#elif defined(__APPLE__)
    const std::string home = environment("HOME");
    if (home.empty()) return {};
    return (fs::path(home) / "Library" / "Caches" / "EasyDiffraction" / "EasyDiffraction").string();
#else
    std::string base = environment("XDG_CACHE_HOME");
    if (base.empty() || !fs::path(base).is_absolute()) {
        const std::string home = environment("HOME");
        if (home.empty()) return {};
        base = (fs::path(home) / ".cache").string();
    }
    return (fs::path(base) / "EasyDiffraction" / "EasyDiffraction").string();
#endif
}

fs::path entry_path(const std::string& digest) {
    if (!is_digest(digest)) throw std::invalid_argument("not a SHA-256 digest: " + shown_name(digest));
    const std::string root = cache_root();
    if (root.empty()) throw std::invalid_argument("no cache folder: set EDI_CACHE_DIR");
    return fs::path(root) / "data" / lower(digest);
}

fs::path member_path(const std::string& digest, const std::string& name) {
    return entry_path(digest) / safe_relative_path(name);
}

// Whether `path` is inside the cache with every folder from the cache root down to its parent a real folder, not a
// link: only then is a path derived from the cache root the place it names.
bool inside_real_cache(const fs::path& path) {
    const std::string root = cache_root();
    if (root.empty()) return false;
    const fs::path relative = path.lexically_normal().lexically_relative(fs::path(root).lexically_normal());
    if (relative.empty() || *relative.begin() == ".." || *relative.begin() == ".") return false;
    std::error_code ec;
    fs::path at = root;
    fs::path parent = relative.parent_path();
    for (const fs::path& step : parent) {
        at /= step;
        const fs::file_status status = fs::symlink_status(at, ec);
        if (ec || !fs::is_directory(status) || fs::is_symlink(status)) return false;
    }
    return true;
}

// Every removal in the cache: never through a link put in place of a folder above it, which would remove what the
// link points at instead.
void remove_cached(const fs::path& path, std::error_code& ec, bool all = false) {
    if (!inside_real_cache(path)) {
        ec = std::make_error_code(std::errc::operation_not_permitted);
        return;
    }
    if (all)
        fs::remove_all(path, ec);
    else
        fs::remove(path, ec);
}

// Makes `folder` inside the cache one folder at a time, each one checked to be a real folder before the next is made
// in it: a link put in place of the digest folder or one of its children is never written or created through.
void make_cache_folder(const fs::path& folder) {
    const fs::path root = fs::path(cache_root());
    const fs::path relative = folder.lexically_normal().lexically_relative(root.lexically_normal());
    if (relative.empty() || *relative.begin() == "..") throw std::invalid_argument(folder.string() + " is outside the cache");
    std::error_code ec;
    fs::create_directories(root, ec);
    fs::path at = root;
    for (const fs::path& step : relative) {
        at /= step;
        if (!fs::exists(fs::symlink_status(at, ec))) {
            fs::create_directory(at, ec);
            if (ec) throw std::invalid_argument("cannot create " + at.string());
        }
        const fs::file_status status = fs::symlink_status(at, ec);
        if (ec || !fs::is_directory(status) || fs::is_symlink(status))
            throw std::invalid_argument(at.string() + " in the data cache is not a folder");
    }
}

void touch(const fs::path& folder) {
    std::error_code ec;
    fs::last_write_time(folder, fs::file_time_type::clock::now(), ec);
}

constexpr std::size_t kCopyBlock = std::size_t{1} << 20;

// Hands `bytes` to `take` a block at a time, so that a scan file's copy ends with the program (scan_copy_point).
template <typename Take>
void in_blocks(std::string_view bytes, Take take) {
    for (; !bytes.empty(); bytes.remove_prefix(std::min(bytes.size(), kCopyBlock))) {
        scan_copy_point();
        take(bytes.substr(0, kCopyBlock));
    }
}
void write_blocks(std::ostream& out, std::string_view bytes) {
    in_blocks(bytes, [&](std::string_view block) { out.write(block.data(), static_cast<std::streamsize>(block.size())); });
}

std::string private_suffix() {
    thread_local std::mt19937_64 random{std::random_device{}()};
    return std::to_string(random() % 1000000000000ULL);
}

void publish_by_rename(const fs::path& staged, const fs::path& target) {
    std::error_code ec;
    fs::rename(staged, target, ec);
    if (ec) {
        remove_cached(staged, ec);
        throw std::invalid_argument("cannot write " + target.string());
    }
    touch(target.parent_path());
}

std::uint64_t folder_size(const fs::path& folder) {
    std::uint64_t total = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code size_ec;
        if (it->is_regular_file(size_ec)) {
            const auto size = it->file_size(size_ec);
            if (!size_ec) total += size;
        }
    }
    return total;
}

// The entries open projects read from, by owner (hold_cache_entries).
std::mutex& held_lock() {
    static std::mutex lock;
    return lock;
}
std::map<const void*, std::set<std::string>>& held_entries() {
    static std::map<const void*, std::set<std::string>> held;
    return held;
}

bool kept(const std::string& name, const std::vector<std::string>& keep) {
    if (std::any_of(keep.begin(), keep.end(), [&](const std::string& digest) { return lower(digest) == name; }))
        return true;
    const std::lock_guard guard(held_lock());
    return std::any_of(held_entries().begin(), held_entries().end(),
                       [&](const auto& owner) { return owner.second.count(name) != 0; });
}

// ---- Views: what a reader of linked data reads, never the shared cache entry ----------------------------------------
//
// A view is a checked, read-only copy in `views/<digest>/`, made once per digest and shared by every process, so a
// results file that names a view's files names the same path in the next process. Each process using a view holds a
// shared OS lock on `views/<digest>.lock` (released when the process ends however it ends); a view is removed only
// under the exclusive lock, so never while a process uses it, and never by age. Lock files stay: removing one could
// leave two processes holding locks on two different files of the same name. A process makes its views in its own
// `views/.part-<name>` folder, locked the same way, and renames each into place.

// take_lock: exclusive and at once, or kNoLock when another process holds it.
#if defined(_WIN32)
using LockHandle = HANDLE;
const LockHandle kNoLock = INVALID_HANDLE_VALUE;
LockHandle open_lock_file(const fs::path& path) {
    return CreateFileW(path.wstring().c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                       nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
}
LockHandle lock_file(const fs::path& path, DWORD flags, bool* busy = nullptr) {
    const HANDLE file = open_lock_file(path);
    if (file == INVALID_HANDLE_VALUE) return kNoLock;
    OVERLAPPED at{};
    if (!LockFileEx(file, flags, 0, 1, 0, &at)) {
        const DWORD why = GetLastError();
        if (busy != nullptr) *busy = why == ERROR_LOCK_VIOLATION || why == ERROR_IO_PENDING;
        CloseHandle(file);
        return kNoLock;
    }
    return file;
}
LockHandle take_lock(const fs::path& path) {
    return lock_file(path, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY);
}
LockHandle try_hold(const fs::path& path, bool& busy) { return lock_file(path, LOCKFILE_FAIL_IMMEDIATELY, &busy); }
void drop_lock(LockHandle lock) { CloseHandle(lock); }
#else
using LockHandle = int;
const LockHandle kNoLock = -1;
LockHandle lock_file(const fs::path& path, int operation, bool* busy = nullptr) {
    const int fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) return kNoLock;
    if (::flock(fd, operation) != 0) {
        if (busy != nullptr) *busy = errno == EWOULDBLOCK || errno == EINTR;
        ::close(fd);
        return kNoLock;
    }
    return fd;
}
LockHandle take_lock(const fs::path& path) { return lock_file(path, LOCK_EX | LOCK_NB); }
LockHandle try_hold(const fs::path& path, bool& busy) { return lock_file(path, LOCK_SH | LOCK_NB, &busy); }
void drop_lock(LockHandle lock) { ::close(lock); }
#endif
// Shared, waiting while a process holds it exclusively (removing the view). kNoLock when the file cannot be locked, and
// once this program ends, since that process may be stuck.
LockHandle hold_lock(const fs::path& path) {
    for (;;) {
        bool busy = false;
        const LockHandle lock = try_hold(path, busy);
        if (lock != kNoLock || !busy || scan_waits_ended()) return lock;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

// Removes a view folder, its read-only files included.
void remove_view(const fs::path& folder) {
    std::error_code ec;
    for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code ignored;
        fs::permissions(it->path(), fs::perms::owner_write, fs::perm_options::add, ignored);
    }
    remove_cached(folder, ec, true);
}

// The leases on this process's views, by view folder: a leased view is never removed (release_views). Shared with
// each lease, so a lease ending after the owner (at exit) still has its table.
struct Leases {
    std::mutex lock;
    std::map<std::string, int> count;
};
std::shared_ptr<Leases> leases() {
    static const auto table = std::make_shared<Leases>();
    return table;
}
std::shared_ptr<const void> lease_on(const fs::path& folder) {
    const std::shared_ptr<Leases> table = leases();
    const std::string key = folder.string();
    {
        const std::lock_guard<std::mutex> held(table->lock);
        ++table->count[key];
    }
    return {new int(0), [table, key](const int* lease) {
                delete lease;
                const std::lock_guard<std::mutex> held(table->lock);
                if (--table->count[key] <= 0) table->count.erase(key);
            }};
}
bool leased(const fs::path& folder) {
    const std::shared_ptr<Leases> table = leases();
    const std::lock_guard<std::mutex> held(table->lock);
    return table->count.count(folder.string()) != 0;
}

struct ViewOwner {
    std::mutex lock;
    std::string root;                        // the cache root the views below are in
    fs::path parts;                          // views/.part-<name>, where this process makes its views
    LockHandle parts_held = kNoLock;         // its exclusive lock
    std::map<std::string, LockHandle> held;  // a shared lock on each view this process uses, by digest
    void let_go() {
        for (const auto& [digest, hold] : held) {
            drop_lock(hold);
            try_remove(fs::path(root) / "views" / digest);
        }
        held.clear();
        if (parts_held != kNoLock) {
            remove_view(parts);
            drop_lock(parts_held);
            parts_held = kNoLock;
            std::error_code ignored;
            fs::remove(fs::path(parts.string() + ".lock"), ignored);
        }
    }
    // Removes a view no process holds.
    static void try_remove(const fs::path& folder) {
        const LockHandle probe = take_lock(fs::path(folder.string() + ".lock"));
        if (probe == kNoLock) return;
        remove_view(folder);
        drop_lock(probe);
    }
    // At exit nothing can report a failure, so whatever is left stays for the next sweep.
    ~ViewOwner() {
        try {
            let_go();
        } catch (...) {
        }
    }
};
ViewOwner& view_owner() {
    // let_go() reads the cache root, so its statics are made first and so outlive the owner.
    root_mutex();
    chosen_root();
    static ViewOwner owner;
    return owner;
}

// Removes the views no process holds, and the part folders of processes that have ended; called with the owner's lock
// held. A part folder's lock file goes with it: only its own process ever takes that lock.
void sweep_views(const ViewOwner& owner) {
    const fs::path views = fs::path(owner.root) / "views";
    std::error_code ec;
    std::vector<fs::path> folders;
    for (fs::directory_iterator it(views, ec), end; !ec && it != end; it.increment(ec))
        if (std::error_code kind; it->is_directory(kind) && it->path() != owner.parts &&
                                  !owner.held.contains(it->path().filename().string()))
            folders.push_back(it->path());
    for (const fs::path& folder : folders) {
        // A part folder, or a process's folder of the older layout (`views/<process>/<digest>`), named by digits.
        const std::string name = folder.filename().string();
        const bool part = name.starts_with(".part-") ||
                          std::all_of(name.begin(), name.end(), [](char c) { return c >= '0' && c <= '9'; });
        const fs::path lockfile(folder.string() + ".lock");
        const LockHandle probe = take_lock(lockfile);
        if (probe == kNoLock) continue;  // in use
        remove_view(folder);
        drop_lock(probe);
        if (part) {
            std::error_code ignored;
            fs::remove(lockfile, ignored);
        }
    }
}

// The views folder, with this process's part folder made and locked on first use; called with the owner's lock held.
// Throws when the cache has no root or the lock cannot be taken.
fs::path own_views(ViewOwner& owner) {
    const std::string root = cache_root();
    if (root.empty()) throw std::invalid_argument("no cache folder: set EDI_CACHE_DIR");
    const fs::path views = fs::path(root) / "views";
    if (owner.parts_held != kNoLock && owner.root == root) return views;
    owner.let_go();  // the cache moved (tests set a root each): this process lets its views there go
    owner.root = root;
    make_cache_folder(views);
    std::random_device random;
    for (int attempt = 0; attempt < 8 && owner.parts_held == kNoLock; ++attempt) {
        owner.parts = views / (".part-" + std::to_string(random()) + std::to_string(random()));
        if (fs::exists(owner.parts)) continue;
        owner.parts_held = take_lock(fs::path(owner.parts.string() + ".lock"));
    }
    if (owner.parts_held == kNoLock) throw std::invalid_argument("the data cache's views could not be locked");
    make_cache_folder(owner.parts);
    sweep_views(owner);
    return views;
}

// Copies `from` to `to` and checks the copy against `sha256` (lower case), then makes it read-only. False when the copy
// does not match; nothing stays then.
bool checked_copy(const fs::path& from, const fs::path& to, const std::string& sha256) {
    std::error_code ec;
    bool good = false;
    {
        std::ifstream in(from, std::ios::binary);
        std::ofstream out(to, std::ios::binary | std::ios::trunc);
        std::string block(kCopyBlock, '\0');
        while (in && out) {
            in.read(block.data(), static_cast<std::streamsize>(block.size()));
            write_blocks(out, std::string_view(block).substr(0, static_cast<std::size_t>(in.gcount())));
        }
        out.close();
        good = in.eof() && !in.bad() && out;
    }
    if (good) {
        try {
            good = file_sha256(to.string()) == sha256;
        } catch (const std::invalid_argument&) {
            good = false;
        }
    }
    if (!good) {
        fs::remove(to, ec);
        return false;
    }
    fs::permissions(to, fs::perms::owner_read | fs::perms::group_read | fs::perms::others_read, ec);
    return true;
}

// View `digest`: the folder itself (`leaf` empty, a linked folder's members) or its file `leaf` (a series under its own
// name), made unless it is there. `make` writes into the path `part` it is given, which is then renamed into place, so a
// view appears whole or not at all; when another process put the same view there first, that one is kept (the same
// checked bytes). Answers the path with a lease taken before the lock is released, so nothing removes it in between.
VerifiedView make_view(const std::string& digest, const std::string& leaf,
                       const std::function<void(const fs::path& into, const fs::path& part)>& make) {
    ViewOwner& owner = view_owner();
    const std::lock_guard<std::mutex> held(owner.lock);
    const fs::path folder = own_views(owner) / digest;
    if (!owner.held.contains(digest)) {
        const LockHandle hold = hold_lock(fs::path(folder.string() + ".lock"));
        if (hold == kNoLock) throw std::invalid_argument("the view of " + digest + " could not be locked");
        owner.held.emplace(digest, hold);
    }
    std::error_code ec;
    const fs::path target = leaf.empty() ? folder : folder / leaf;
    if (fs::exists(fs::symlink_status(target, ec))) return {target.string(), lease_on(folder)};
    if (!leaf.empty()) make_cache_folder(folder);
    const fs::path part = owner.parts / (digest + (leaf.empty() ? "" : "-" + leaf) + ".part");
    remove_view(part);
    try {
        make(target, part);
    } catch (...) {
        remove_view(part);
        throw;
    }
    fs::rename(part, target, ec);
    if (ec) {
        remove_view(part);
        std::error_code there;
        if (!fs::exists(fs::symlink_status(target, there)))
            throw std::invalid_argument("the view of " + digest + " could not be kept: " + ec.message());
    }
    return {target.string(), lease_on(folder)};
}

// Lets go of this process's views of digests neither `keep` nor an open project names (evict, Clear); each is removed
// when no other process holds it.
void release_views(const std::vector<std::string>& keep) {
    ViewOwner& owner = view_owner();
    const std::lock_guard<std::mutex> held(owner.lock);
    if (owner.parts_held == kNoLock || owner.root != cache_root()) return;
    std::vector<std::string> gone;
    for (const auto& [digest, hold] : owner.held)
        if (!kept(digest, keep) && !leased(fs::path(owner.root) / "views" / digest)) gone.push_back(digest);
    for (const std::string& digest : gone) {
        drop_lock(owner.held.at(digest));
        owner.held.erase(digest);
        ViewOwner::try_remove(fs::path(owner.root) / "views" / digest);
    }
    sweep_views(owner);
}

std::string join_names(const std::vector<std::string>& names) {
    std::string out;
    for (const auto& name : names) out += (out.empty() ? "" : ", ") + name;
    return out;
}

}  // namespace

bool is_digest(std::string_view text) {
    return text.size() == 64 && std::all_of(text.begin(), text.end(), [](char c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
           });
}

std::string link_problem(const DataLink& link) {
    if (!link.url.empty() && !link.collection_id.empty())
        return "names both a URL (_data_source.url) and a collection entry (_data_source.collection_id); keep one";
    if (!link.digest.empty() && !is_digest(link.digest))
        return "_data_source.digest is not a SHA-256 of 64 hex digits";
    if (!link.blocks_digest.empty() && !is_digest(link.blocks_digest))
        return "_data_source.blocks_digest is not a SHA-256 of 64 hex digits";
    if (link.empty() && (!link.blocks_digest.empty() || link.file_count >= 0))
        return "_data_source.blocks_digest and file_count describe a URL or collection link, and none is named";
    if (!link.empty() && link.digest.empty())
        return "a URL or collection link needs its _data_source.digest";
    if (link.bytes < -1) return "_data_source.bytes is negative";
    if (link.file_count != -1 && link.file_count < 1) return "_data_source.file_count is below 1";
    if (link.several() && !link.blocks_digest.empty())
        return "_data_source.blocks_digest belongs to one file, not to a source of several files";
    return {};
}

DataLink data_link(const ExperimentBase& experiment) {
    DataLink link;
    link.url = experiment.data_url;
    link.collection_id = experiment.collection_id;
    link.digest = experiment.data_digest;
    link.bytes = experiment.data_bytes ? static_cast<long long>(*experiment.data_bytes) : -1;
    link.blocks_digest = experiment.data_blocks_digest;
    link.member = experiment.data_member;
    link.file_count = experiment.data_file_count ? static_cast<long long>(*experiment.data_file_count) : -1;
    return link;
}

void clear_data_link(ExperimentBase& experiment) {
    experiment.data_path.clear();
    experiment.collection_id.clear();
    experiment.data_digest.clear();
    experiment.data_url.clear();
    experiment.data_bytes.reset();
    experiment.data_blocks_digest.clear();
    experiment.data_blocks.clear();
    experiment.data_member.clear();
    experiment.data_file_count.reset();
}

void sort_file_list(std::vector<ListedFile>& files) {
    std::sort(files.begin(), files.end(),
              [](const ListedFile& a, const ListedFile& b) { return a.name < b.name; });
    for (std::size_t i = 0; i < files.size(); ++i) {
        safe_relative_path(files[i].name);
        if (i > 0 && files[i].name == files[i - 1].name)
            throw std::invalid_argument("the source lists " + shown_name(files[i].name) + " twice");
    }
}

void check_file_list(const std::vector<ListedFile>& files) {
    if (files.empty()) throw std::invalid_argument("the source lists no files");
    for (std::size_t i = 0; i < files.size(); ++i) {
        const ListedFile& file = files[i];
        safe_relative_path(file.name);
        if (!is_digest(file.sha256))
            throw std::invalid_argument(shown_name(file.name) + " has no SHA-256 of 64 hex digits");
        // std::string compares bytewise as unsigned char, the order crysta's folder scan sorts names in.
        if (i > 0 && !(files[i - 1].name < file.name))
            throw std::invalid_argument("the source lists " + shown_name(file.name) +
                                        (files[i - 1].name == file.name ? " twice" : " out of name order, after " +
                                                                                      shown_name(files[i - 1].name)));
    }
}

std::string file_list_text(const std::vector<ListedFile>& files) {
    check_file_list(files);
    std::string text;
    for (const auto& file : files) text += file.name + '\t' + lower(file.sha256) + '\n';
    return text;
}

std::string file_list_digest(const std::vector<ListedFile>& files) { return sha256_hex(file_list_text(files)); }

std::vector<ListedFile> entry_members(const Entry& entry) {
    std::vector<ListedFile> members;
    std::string folder;
    for (std::size_t i = 0; i < entry.files.size(); ++i) {
        const File& file = entry.files[i];
        const auto slash = file.path.rfind('/');
        const std::string parent = slash == std::string::npos ? std::string() : file.path.substr(0, slash);
        if (i > 0 && parent != folder) throw std::invalid_argument("its files lie in more than one folder");
        folder = parent;
        members.push_back({file.path.substr(slash == std::string::npos ? 0 : slash + 1), file.sha256, file.bytes});
    }
    check_file_list(members);
    return members;
}

std::string file_sha256(const std::string& path) {
    std::ifstream in(fs::path(path), std::ios::binary);
    if (!in) throw std::invalid_argument("cannot read " + path);
    Sha256Stream hash;
    std::string buffer(1 << 20, '\0');
    while (in) {
        scan_copy_point();
        in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const auto got = in.gcount();
        if (got > 0) hash.update(std::string_view(buffer.data(), static_cast<std::size_t>(got)));
    }
    if (in.bad()) throw std::invalid_argument("cannot read " + path);
    return hash.hex();
}

std::string file_number([[maybe_unused]] const std::string& path) {
#if defined(_WIN32)
    const HANDLE file = CreateFileW(fs::path(path).wstring().c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return {};
    // The whole number: the older, shorter one can be two files' on some volumes.
    FILE_ID_INFO known{};
    const bool read = GetFileInformationByHandleEx(file, FileIdInfo, &known, sizeof known) != 0;
    CloseHandle(file);
    const auto& number = known.FileId.Identifier;
    if (!read || std::ranges::all_of(number, [](unsigned byte) { return byte == 0; })) return {};
    std::string out = ' ' + std::to_string(known.VolumeSerialNumber);
    for (const unsigned byte : number) out += ':' + std::to_string(byte);
    return out;
#else
    return {};
#endif
}

std::string block_table_text(const BlockTable& table) {
    std::string text = "edi-blocks/1\n" + std::to_string(table.bytes) + ' ' + lower(table.digest) + ' ' +
                       std::to_string(table.block) + '\n';
    for (const auto& digest : table.blocks) text += lower(digest) + '\n';
    return text;
}

BlockTable parse_block_table(const std::string& text) {
    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line) || line != "edi-blocks/1")
        throw std::invalid_argument("the block table does not start with edi-blocks/1");
    if (!std::getline(in, line)) throw std::invalid_argument("the block table has no header line");
    BlockTable table;
    {
        std::istringstream header(line);
        std::string bytes, digest, block, extra;
        header >> bytes >> digest >> block;
        const bool numbers = !bytes.empty() && !block.empty() &&
                             std::all_of(bytes.begin(), bytes.end(), [](char c) { return c >= '0' && c <= '9'; }) &&
                             std::all_of(block.begin(), block.end(), [](char c) { return c >= '0' && c <= '9'; }) &&
                             bytes.size() <= 19 && block.size() <= 19;
        if (!numbers || !is_digest(digest) || (header >> extra) ||
            line != bytes + ' ' + digest + ' ' + block)
            throw std::invalid_argument("the block table's header is not '<bytes> <sha256> <block size>'");
        table.bytes = std::stoull(bytes);
        table.digest = lower(digest);
        table.block = std::stoull(block);
    }
    if (table.block != block_size) throw std::invalid_argument("the block table's block size is not 4194304");
    while (std::getline(in, line)) {
        if (!is_digest(line)) throw std::invalid_argument("the block table has a line that is not a SHA-256");
        table.blocks.push_back(lower(line));
    }
    if (!text.empty() && text.back() != '\n') throw std::invalid_argument("the block table does not end a line");
    const std::uint64_t expected = (table.bytes + table.block - 1) / table.block;
    if (table.blocks.size() != expected)
        throw std::invalid_argument("the block table lists " + std::to_string(table.blocks.size()) + " blocks, not " +
                                    std::to_string(expected));
    return table;
}

BlockTable block_table_of(std::string_view bytes) {
    BlockTable table;
    table.bytes = bytes.size();
    table.digest = sha256_hex(bytes);
    for (std::size_t offset = 0; offset < bytes.size(); offset += static_cast<std::size_t>(block_size))
        table.blocks.push_back(sha256_hex(bytes.substr(offset, static_cast<std::size_t>(block_size))));
    return table;
}

BlockTable file_block_table(const std::string& path) {
    std::ifstream in(fs::path(path), std::ios::binary);
    if (!in) throw std::invalid_argument("cannot read " + path);
    BlockTable table;
    Sha256Stream whole;
    std::string buffer(static_cast<std::size_t>(block_size), '\0');
    while (in) {
        in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const auto got = in.gcount();
        if (got <= 0) break;
        const std::string_view piece(buffer.data(), static_cast<std::size_t>(got));
        whole.update(piece);
        table.blocks.push_back(sha256_hex(piece));
        table.bytes += static_cast<std::uint64_t>(got);
    }
    if (in.bad()) throw std::invalid_argument("cannot read " + path);
    table.digest = whole.hex();
    return table;
}

std::string enroll_blocks(const std::string& digest, const std::string& name, const std::string& path) {
    const BlockTable table = file_block_table(path);
    if (table.digest != lower(digest))
        throw std::invalid_argument(path + " does not match the digest it is linked by");
    const std::string text = block_table_text(table);
    publish_file(digest, name + ".blocks", sha256_hex(text), text);
    return text;
}

std::string block_table_problem(const std::string& text, const DataLink& link) {
    if (link.blocks_digest.empty()) return "the link carries no block-table digest, so it is read whole";
    if (sha256_hex(text) != lower(link.blocks_digest)) return "the block table does not match the link's digest";
    BlockTable table;
    try {
        table = parse_block_table(text);
    } catch (const std::invalid_argument& error) {
        return error.what();
    }
    if (table.digest != lower(link.digest) || static_cast<long long>(table.bytes) != link.bytes)
        return "the block table describes other bytes than the link";
    return {};
}

std::vector<BlockRange> blocks_for(std::uint64_t size, std::uint64_t offset, std::uint64_t length) {
    std::vector<BlockRange> out;
    if (length == 0 || offset >= size) return out;
    const std::uint64_t end = std::min(size, offset + length);
    for (std::uint64_t index = offset / block_size; index * block_size < end; ++index) {
        const std::uint64_t first = index * block_size;
        out.push_back({index, first, std::min(size, first + block_size) - 1});
    }
    return out;
}

bool serves_range(int status, const std::string& content_range, const BlockRange& asked, std::uint64_t size) {
    if (status != 206) return false;
    const std::string expected = "bytes " + std::to_string(asked.first) + '-' + std::to_string(asked.last) + '/';
    if (content_range.rfind(expected, 0) != 0) return false;
    const std::string total = content_range.substr(expected.size());
    return total == "*" || total == std::to_string(size);
}

std::string cache_root() {
    {
        std::lock_guard lock(root_mutex());
        if (!chosen_root().empty()) return chosen_root();
    }
    std::string variable = environment("EDI_CACHE_DIR");
    if (!variable.empty()) return variable;
    return platform_cache_root();
}

void set_cache_root(const std::string& folder) {
    std::lock_guard lock(root_mutex());
    chosen_root() = folder;
}

std::string cache_entry(const std::string& digest) { return entry_path(digest).string(); }

std::optional<std::string> cached_file(const std::string& digest, const std::string& name, const std::string& sha256) {
    const fs::path path = member_path(digest, name);
    std::error_code ec;
    if (!fs::is_regular_file(fs::symlink_status(path, ec))) return std::nullopt;
    std::string found;
    try {
        found = file_sha256(path.string());
    } catch (const std::invalid_argument&) {
        return std::nullopt;
    }
    if (found != lower(sha256)) {
        remove_cached(path, ec);
        return std::nullopt;
    }
    touch(path.parent_path());
    return path.string();
}

std::string staging_file(const std::string& digest, const std::string& name) {
    const fs::path target = member_path(digest, name);
    make_cache_folder(target.parent_path());
    return (target.parent_path() / ("." + target.filename().string() + "." + private_suffix() + ".partial")).string();
}

std::string block_copy(const std::string& digest, const std::string& name, std::uint64_t size) {
    const fs::path target = member_path(digest, name);
    std::error_code ec;
    make_cache_folder(target.parent_path());
    // A hidden name, so no reader takes it for the checked whole file; the extension stays, so it reads as HDF5.
    const fs::path copy = target.parent_path() / (".blocks-" + target.filename().string());
    const fs::file_status status = fs::symlink_status(copy, ec);
    if (fs::exists(status) && !fs::is_regular_file(status)) {
        // A link or a folder in its place is never written through: it goes, and a regular file is made.
        remove_cached(copy, ec, true);
        if (ec) throw std::invalid_argument("cannot replace " + copy.string());
    }
    if (!fs::is_regular_file(fs::symlink_status(copy, ec)) || fs::file_size(copy, ec) != size) {
        { std::ofstream made(copy, std::ios::binary | std::ios::trunc); }
        fs::resize_file(copy, size, ec);  // sparse where the file system allows
        if (ec) throw std::invalid_argument("cannot make " + copy.string());
    }
    return copy.string();
}

std::string publish_staged(const std::string& digest, const std::string& name, const std::string& sha256,
                           const std::string& staged) {
    const fs::path target = member_path(digest, name);
    std::string found;
    try {
        found = file_sha256(staged);
    } catch (const std::invalid_argument&) {
        found.clear();
    }
    if (found != lower(sha256)) {
        std::error_code ec;
        remove_cached(staged, ec);
        throw std::invalid_argument(shown_name(name) + " does not match the digest the link records");
    }
    publish_by_rename(staged, target);
    return target.string();
}

std::string publish_file(const std::string& digest, const std::string& name, const std::string& sha256,
                         std::string_view bytes) {
    Sha256Stream hash;
    in_blocks(bytes, [&](std::string_view block) { hash.update(block); });
    if (hash.hex() != lower(sha256))
        throw std::invalid_argument(shown_name(name) + " does not match the digest the link records");
    const std::string staged = staging_file(digest, name);
    try {
        std::ofstream out(fs::path(staged), std::ios::binary | std::ios::trunc);
        write_blocks(out, bytes);
        out.close();
        if (!out) throw std::invalid_argument("cannot write " + staged);
        return publish_staged(digest, name, sha256, staged);
    } catch (...) {
        std::error_code ec;
        remove_cached(staged, ec);
        throw;
    }
}

std::optional<std::string> adopt_legacy(const std::string& sha256, const std::string& given) {
    const std::string root = cache_root();
    if (root.empty() || !is_digest(sha256)) return std::nullopt;
    const std::string prefix = lower(sha256) + "-";
    std::error_code ec;
    std::string name = given;
    if (name.empty()) {
        // A link without its file's name: the one old file under this digest gives it.
        for (fs::directory_iterator it(fs::path(root) / "collection", ec), end; !ec && it != end; it.increment(ec)) {
            const std::string file = it->path().filename().string();
            if (!file.starts_with(prefix)) continue;
            if (!name.empty()) return std::nullopt;
            name = file.substr(prefix.size());
        }
        if (name.empty() || !admitted_name(name)) return std::nullopt;
    }
    const fs::path legacy = fs::path(root) / "collection" / (prefix + safe_relative_path(name).string());
    if (!fs::is_regular_file(fs::symlink_status(legacy, ec))) return std::nullopt;
    std::string found;
    try {
        found = file_sha256(legacy.string());
    } catch (const std::invalid_argument&) {
    }
    if (found != lower(sha256)) {
        remove_cached(legacy, ec);
        return std::nullopt;
    }
    const fs::path target = member_path(sha256, name);
    try {
        make_cache_folder(target.parent_path());
    } catch (const std::invalid_argument&) {
        return std::nullopt;
    }
    fs::rename(legacy, target, ec);
    if (ec) return std::nullopt;
    touch(target.parent_path());
    return target.string();
}

std::uint64_t cache_size() {
    const std::string root = cache_root();
    if (root.empty()) return 0;
    // With the older collection/ folder, which clear_cache removes too.
    return folder_size(fs::path(root) / "data") + folder_size(fs::path(root) / "views") + folder_size(fs::path(root) / "collection");
}

void hold_cache_entries(const void* owner, const std::vector<std::string>& digests) {
    std::set<std::string> held;
    for (const std::string& digest : digests)
        if (is_digest(digest)) held.insert(lower(digest));
    const std::lock_guard guard(held_lock());
    if (held.empty()) {
        held_entries().erase(owner);
    } else {
        held_entries()[owner] = std::move(held);
    }
}

std::vector<std::string> held_cache_digests() {
    const std::lock_guard guard(held_lock());
    std::set<std::string> all;
    for (const auto& [owner, digests] : held_entries()) all.insert(digests.begin(), digests.end());
    return {all.begin(), all.end()};
}

std::uint64_t evict(std::uint64_t limit, const std::vector<std::string>& keep) {
    const std::string root = cache_root();
    if (root.empty()) return 0;
    struct Entry {
        fs::path path;
        fs::file_time_type used;
        std::uint64_t size = 0;
    };
    std::vector<Entry> entries;
    std::uint64_t total = 0;
    std::error_code ec;
    for (fs::directory_iterator it(fs::path(root) / "data", ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code entry_ec;
        if (!it->is_directory(entry_ec)) continue;
        const std::uint64_t size = folder_size(it->path());
        total += size;
        if (kept(it->path().filename().string(), keep)) continue;
        entries.push_back({it->path(), fs::last_write_time(it->path(), entry_ec), size});
    }
    // Views count against the limit: those of ended processes and of digests nothing keeps go first.
    const std::uint64_t viewed = folder_size(fs::path(root) / "views");
    if (total + viewed > limit) release_views(keep);
    const std::uint64_t left = folder_size(fs::path(root) / "views");
    std::uint64_t freed = viewed - std::min(viewed, left);
    total += viewed;
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.used < b.used; });
    for (const auto& entry : entries) {
        if (total - freed <= limit) break;
        std::error_code remove_ec;
        remove_cached(entry.path, remove_ec, true);
        if (!remove_ec) freed += entry.size;
        remove_cached(fs::path(entry.path.string() + ".files"), remove_ec);
    }
    return freed;
}

void clear_cache(const std::vector<std::string>& keep) {
    const std::string root = cache_root();
    if (root.empty()) return;
    std::error_code ec;
    for (fs::directory_iterator it(fs::path(root) / "data", ec), end; !ec && it != end; it.increment(ec)) {
        // An entry's verified file list (`<digest>.files`) goes and stays with its entry.
        std::string name = it->path().filename().string();
        if (name.size() > 6 && name.compare(name.size() - 6, 6, ".files") == 0) name.resize(name.size() - 6);
        if (kept(name, keep)) continue;
        std::error_code remove_ec;
        remove_cached(it->path(), remove_ec, true);
    }
    remove_cached(fs::path(root) / "collection", ec, true);
    release_views(keep);
}

std::vector<std::string> damaged_members(const DataLink& link) {
    std::vector<std::string> damaged;
    if (!link.several() || !is_digest(link.digest) || cache_root().empty()) return damaged;
    const fs::path folder = entry_path(link.digest);
    const std::optional<std::string> text = edi::detail::whole_file(fs::path(folder.string() + ".files"));
    if (!text) return damaged;
    if (sha256_hex(*text) != lower(link.digest)) return damaged;  // a list that is not the link's says nothing
    std::istringstream lines(*text);
    for (std::string line; std::getline(lines, line);) {
        const std::size_t tab = line.find('\t');
        if (tab == std::string::npos) continue;
        const std::string name = line.substr(0, tab);
        if (!admitted_name(name)) continue;  // never a path outside the entry, whatever the list says
        const fs::path path = folder / name;
        std::error_code ec;
        bool intact = false;
        if (fs::is_regular_file(fs::symlink_status(path, ec))) {
            try {
                intact = file_sha256(path.string()) == line.substr(tab + 1);
            } catch (const std::invalid_argument&) {
            }
        }
        if (intact) continue;
        damaged.push_back(name);
        remove_cached(path, ec);  // damaged bytes never stay where a later read could take them
    }
    return damaged;
}

bool cache_has_entry(const std::string& digest) {
    if (!is_digest(digest) || cache_root().empty()) return false;
    std::error_code ec;
    return fs::is_directory(fs::symlink_status(entry_path(digest), ec));
}

namespace {
// The verified list beside a folder entry (outside it, so a scan never lists it): what later reads of a member check
// its bytes against, and what names a member whose cached copy was damaged later.
void write_file_list(const fs::path& folder, const std::vector<ListedFile>& members) {
    std::error_code ec;
    const fs::path list_path(folder.string() + ".files");
    const fs::file_status status = fs::symlink_status(list_path, ec);
    if (fs::exists(status) && !fs::is_regular_file(status)) remove_cached(list_path, ec, true);
    if (fs::exists(fs::symlink_status(list_path, ec)) && !fs::is_regular_file(fs::symlink_status(list_path, ec)))
        return;
    std::ofstream list(list_path, std::ios::binary | std::ios::trunc);
    list << file_list_text(members);
}

// The names and digests a saved list gives, or nothing when a line names no file the cache keeps.
std::optional<std::map<std::string, std::string>> saved_list_members(const std::string& text) {
    std::map<std::string, std::string> members;
    std::istringstream lines(text);
    for (std::string line; std::getline(lines, line);) {
        const std::size_t tab = line.find('\t');
        if (tab == std::string::npos || !admitted_name(line.substr(0, tab))) return std::nullopt;
        members[line.substr(0, tab)] = line.substr(tab + 1);
    }
    return members;
}

// Whether every member is a file in the entry with the bytes its digest names.
bool holds_members(const fs::path& folder, const std::map<std::string, std::string>& members) {
    std::error_code ec;
    for (const auto& [name, sha256] : members) {
        if (!fs::is_regular_file(fs::symlink_status(folder / name, ec))) return false;
        try {
            if (file_sha256((folder / name).string()) != sha256) return false;
        } catch (const std::invalid_argument&) {
            return false;
        }
    }
    return true;
}

// Removes what the list does not name from an entry whose members were checked; false when something stays.
bool remove_unlisted(const fs::path& folder, const std::map<std::string, std::string>& members) {
    std::error_code ec;
    std::vector<fs::path> extra;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
        if (members.count(it->path().filename().string()) == 0) extra.push_back(it->path());
    if (ec) return false;
    for (const fs::path& path : extra) {
        remove_cached(path, ec, true);
        if (ec) return false;
    }
    return true;
}

// The entry when it holds every member its saved list `text` names, with everything else in it removed; nothing, and
// nothing removed, when a member is missing or changed.
std::optional<std::string> folder_by_saved_list(const fs::path& folder, const std::string& text, long long file_count) {
    const std::optional<std::map<std::string, std::string>> members = saved_list_members(text);
    if (!members) return std::nullopt;
    if (static_cast<long long>(members->size()) != file_count) return std::nullopt;
    if (!holds_members(folder, *members)) return std::nullopt;
    if (!remove_unlisted(folder, *members)) return std::nullopt;
    touch(folder);
    return folder.string();
}

// Every file in the entry with the digest of its bytes, or nothing when it cannot be listed or read whole or holds
// something else than files.
std::optional<std::vector<ListedFile>> files_in_entry(const fs::path& folder) {
    std::error_code ec;
    std::vector<ListedFile> files;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (!fs::is_regular_file(it->symlink_status(ec))) return std::nullopt;
        try {
            files.push_back({it->path().filename().string(), file_sha256(it->path().string())});
        } catch (const std::invalid_argument&) {
            return std::nullopt;
        }
    }
    if (ec) return std::nullopt;
    return files;
}

// Whether the list of the files `chosen` hashes to `wanted`.
bool hashes_to(std::vector<ListedFile> chosen, const std::string& wanted) {
    try {
        sort_file_list(chosen);
        return file_list_digest(chosen) == wanted;
    } catch (const std::invalid_argument&) {
        return false;
    }
}

// The next combination of `pick.size()` indices out of `total`, in lexicographic order; false after the last one.
bool next_combination(std::vector<std::size_t>& pick, std::size_t total) {
    const std::size_t count = pick.size();
    std::size_t at = count;
    while (at > 0 && pick[at - 1] == total - count + at - 1) --at;
    if (at == 0) return false;
    ++pick[at - 1];
    for (std::size_t i = at; i < count; ++i) pick[i] = pick[i - 1] + 1;
    return true;
}

// Removes the files of the entry that are not among the chosen ones; false when one stays.
bool remove_others(const fs::path& folder, const std::vector<ListedFile>& files, const std::vector<ListedFile>& chosen) {
    std::set<std::string> keep;
    for (const auto& file : chosen) keep.insert(file.name);
    for (const auto& file : files) {
        if (keep.count(file.name) != 0) continue;
        std::error_code remove_ec;
        remove_cached(folder / file.name, remove_ec);
        if (remove_ec) return false;
    }
    return true;
}

// Files that are not the link's (copied in by hand, left by another program): the members are the subset whose
// list hashes to the link's digest. The others go, so the scan reads exactly the members (I13). Bounded: a
// folder with many strangers is fetched again instead.
std::optional<std::string> folder_by_search(const fs::path& folder, const std::vector<ListedFile>& files, std::size_t count,
                                            const std::string& wanted) {
    std::vector<std::size_t> pick(count);
    for (std::size_t i = 0; i < count; ++i) pick[i] = i;
    for (int tries = 0; tries < 4096; ++tries) {
        std::vector<ListedFile> chosen;
        chosen.reserve(count);
        for (const std::size_t i : pick) chosen.push_back(files[i]);
        if (hashes_to(chosen, wanted)) {
            if (!remove_others(folder, files, chosen)) return std::nullopt;
            sort_file_list(chosen);
            write_file_list(folder, chosen);
            touch(folder);
            return folder.string();
        }
        if (!next_combination(pick, files.size())) break;
    }
    return std::nullopt;
}
}  // namespace

std::optional<std::string> cached_files(const DataLink& link) {
    if (!link.several() || !is_digest(link.digest)) return std::nullopt;
    const fs::path folder = entry_path(link.digest);
    std::error_code ec;
    if (!fs::is_directory(fs::symlink_status(folder, ec))) return std::nullopt;
    const std::string wanted = lower(link.digest);
    // The verified list saved beside the entry names the members: each must be here and match its digest; anything
    // else in the entry goes, so the scan reads exactly the members (I13), however many strangers there are.
    if (const std::optional<std::string> text = edi::detail::whole_file(fs::path(folder.string() + ".files"));
        text && fs::is_regular_file(fs::symlink_status(fs::path(folder.string() + ".files"), ec))) {
        if (sha256_hex(*text) == wanted) return folder_by_saved_list(folder, *text, link.file_count);
    }
    const std::optional<std::vector<ListedFile>> found = files_in_entry(folder);
    if (!found) return std::nullopt;
    std::vector<ListedFile> files = *found;
    if (link.file_count < 1 || static_cast<long long>(files.size()) < link.file_count) return std::nullopt;
    if (static_cast<long long>(files.size()) == link.file_count) {
        if (!hashes_to(files, wanted)) return std::nullopt;
        sort_file_list(files);
        write_file_list(folder, files);
        touch(folder);
        return folder.string();
    }
    return folder_by_search(folder, files, static_cast<std::size_t>(link.file_count), wanted);
}

VerifiedView verified_view(const DataLink& link, const std::string& folder) {
    const std::string wanted = lower(link.digest);
    if (!is_digest(wanted)) throw std::invalid_argument("not a SHA-256 digest: " + shown_name(link.digest));
    const std::optional<std::string> text = edi::detail::whole_file(fs::path(folder + ".files"));
    if (!text) throw std::invalid_argument(folder + " has no checked file list");
    if (sha256_hex(*text) != wanted) throw std::invalid_argument("the file list of " + folder + " is damaged");
    std::vector<std::pair<std::string, std::string>> members;
    std::istringstream lines(*text);
    for (std::string line; std::getline(lines, line);) {
        const std::size_t tab = line.find('\t');
        const std::string name = tab == std::string::npos ? std::string() : line.substr(0, tab);
        if (!admitted_name(name)) throw std::invalid_argument(std::string("the file list of ").append(folder).append(" names '").append(name).append("'"));
        members.emplace_back(name, line.substr(tab + 1));
    }
    if (static_cast<long long>(members.size()) != link.file_count)
        throw std::invalid_argument("the file list of " + folder + " names " + std::to_string(members.size()) +
                                    " files, not the " + std::to_string(link.file_count) + " the link records");
    const auto copy = [&folder](const std::string& name, const std::string& sha256, const fs::path& to) {
        if (!checked_copy(fs::path(folder) / name, to, sha256))
            throw std::invalid_argument(name + " in the downloaded copy of the linked folder does not match its "
                                        "checked file list: download the project's linked data again");
    };
    VerifiedView view = make_view(wanted, {}, [&](const fs::path&, const fs::path& part) {
        make_cache_folder(part);
        for (const auto& [name, sha256] : members) copy(name, sha256, part / name);
    });
    // Reads on demand fill the same folder a file at a time (demand_view), so it may hold only some of them yet.
    for (const auto& [name, sha256] : members)
        make_view(wanted, name, [&](const fs::path&, const fs::path& part) { copy(name, sha256, part); });
    return view;
}

VerifiedView verified_file_view(const std::string& digest, const std::string& path, NameRule names) {
    const std::string wanted = lower(digest);
    if (!is_digest(wanted)) throw std::invalid_argument("not a SHA-256 digest: " + shown_name(digest));
    // The file keeps its own name: a reader names points by it (a DanMAX key), so two links to the same bytes under
    // different names each read their own.
    const std::string name = fs::path(path).filename().string();
    if (!admitted_name(name, false, names))
        throw std::invalid_argument("'" + name + "' is not a file name the cache keeps");
    // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks): MSVC's shared_ptr owns the lease's control block
    return make_view(wanted, name, [&](const fs::path&, const fs::path& part) {
        if (!checked_copy(path, part, wanted))
            throw std::invalid_argument(path + " does not match the SHA-256 checksum the project saved");
    });
}

std::optional<std::string> listed_member_digest(const std::string& directory, const std::string& file) {
    const std::string root = cache_root();
    if (root.empty()) return std::nullopt;
    std::error_code ec;
    const fs::path folder = fs::weakly_canonical(fs::absolute(directory), ec);
    if (ec) return std::nullopt;
    const fs::path entries = fs::weakly_canonical(fs::absolute(fs::path(root) / "data"), ec);
    if (ec || folder.parent_path() != entries) return std::nullopt;
    // A folder of the data cache: only what its verified list names is read, and only as the list records it.
    const std::optional<std::string> text = edi::detail::whole_file(fs::path(folder.string() + ".files"));
    if (!text || !fs::is_regular_file(fs::symlink_status(fs::path(folder.string() + ".files"), ec)))
        throw std::invalid_argument("the downloaded copy of " + shown_name(file) +
                                    " has no checked file list: download the project's linked data again");
    if (sha256_hex(*text) != folder.filename().string())
        throw std::invalid_argument("the file list of the downloaded copy of " + shown_name(file) +
                                    " is damaged: download the project's linked data again");
    std::istringstream lines(*text);
    for (std::string line; std::getline(lines, line);) {
        const std::size_t tab = line.find('\t');
        if (tab != std::string::npos && line.substr(0, tab) == file) return line.substr(tab + 1);
    }
    throw std::invalid_argument(shown_name(file) + " is not one of the linked folder's files");
}

std::string prepare_files(const DataLink& link, std::vector<ListedFile> members, const MemberFetch& fetch) {
    if (const std::string problem = link_problem(link); !problem.empty()) throw std::invalid_argument(problem);
    if (!link.several()) throw std::invalid_argument("the link names one file, not a source of several files");
    sort_file_list(members);
    if (static_cast<long long>(members.size()) != link.file_count)
        throw std::invalid_argument("the source now lists " + std::to_string(members.size()) + " files, not the " +
                                    std::to_string(link.file_count) + " the link records");
    const fs::path folder = entry_path(link.digest);
    std::error_code ec;
    make_cache_folder(folder);

    std::set<std::string> names;
    for (const auto& member : members) names.insert(member.name);
    // Anything in the entry that is not a member goes before the driver lists the folder.
    std::vector<fs::path> extra;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().string();
        std::error_code type_ec;
        if (names.count(name) == 0 || !it->is_regular_file(type_ec) || it->is_symlink(type_ec)) extra.push_back(it->path());
    }
    if (ec) throw std::invalid_argument("cannot list " + folder.string() + ": " + ec.message());
    for (const fs::path& path : extra) {
        remove_cached(path, ec, true);
        if (ec) throw std::invalid_argument("cannot remove " + path.string() + " from the data cache: " + ec.message());
    }

    // A member without a digest of its own is checked only through the file-list digest, so one already in the entry
    // is trusted for a first pass and read again when the list does not match.
    std::vector<bool> listed;
    listed.reserve(members.size());
    for (const auto& member : members) listed.push_back(!member.sha256.empty());
    for (int pass = 0; pass < 2; ++pass) {
        std::vector<std::string> unreachable;
        bool trusted = false;
        for (std::size_t i = 0; i < members.size(); ++i) {
            ListedFile& member = members[i];
            const fs::path path = folder / member.name;
            const bool own_digest = listed[i];
            if (own_digest) {
                if (cached_file(link.digest, member.name, member.sha256)) continue;
            } else if (pass == 0 && fs::is_regular_file(fs::symlink_status(path, ec))) {
                member.sha256 = file_sha256(path.string());
                trusted = true;
                continue;
            }
            const MemberReply reply = fetch(member);
            if (!reply.ok) {
                if (reply.outage) {
                    unreachable.push_back(shown_name(member.name));
                    continue;
                }
                throw std::invalid_argument(shown_name(member.name) + ": " + reply.error);
            }
            const std::string found = sha256_hex(reply.bytes);
            if (own_digest && found != lower(member.sha256))
                throw std::invalid_argument(shown_name(member.name) + " does not match the digest its source records");
            member.sha256 = found;
            publish_file(link.digest, member.name, found, reply.bytes);
        }
        if (!unreachable.empty()) throw Unreachable("cannot reach " + join_names(unreachable));
        if (file_list_digest(members) == lower(link.digest)) {
            write_file_list(folder, members);
            break;
        }
        if (pass == 0 && trusted) continue;
        remove_cached(folder, ec, true);
        throw std::invalid_argument("the source's files no longer match the file-list checksum the project saved");
    }
    touch(folder);
    return fs::absolute(folder).string();
}

void check_member_list(const DataLink& link, std::vector<ListedFile>& members) {
    if (const std::string problem = link_problem(link); !problem.empty()) throw std::invalid_argument(problem);
    if (!link.several()) throw std::invalid_argument("the link names one file, not a source of several files");
    sort_file_list(members);
    if (static_cast<long long>(members.size()) != link.file_count)
        throw std::invalid_argument("the source now lists " + std::to_string(members.size()) + " files, not the " +
                                    std::to_string(link.file_count) + " the link records");
    for (const ListedFile& member : members)
        if (!is_digest(member.sha256))
            throw std::invalid_argument(shown_name(member.name) + " has no SHA-256 of its own in the source's list");
    if (file_list_digest(members) != lower(link.digest))
        throw std::invalid_argument("the source's files no longer match the file-list checksum the project saved");
}

namespace {
// The same folder as the whole view of the list (verified_view): a fit's results name its files by that path, so a
// fit read on demand and the next one, read once every file is here, name the same files.
std::string demand_key(const DataLink& link) { return lower(link.digest); }
}  // namespace

VerifiedView demand_view(const DataLink& link) {
    if (!is_digest(link.digest)) throw std::invalid_argument("not a SHA-256 digest: " + shown_name(link.digest));
    // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks): MSVC's shared_ptr owns the lease's control block
    return make_view(demand_key(link), {}, [](const fs::path&, const fs::path& part) { make_cache_folder(part); });
}

void demand_member(const DataLink& link, const ListedFile& member, const MemberFetch& fetch) {
    if (!admitted_name(member.name)) throw std::invalid_argument("'" + member.name + "' is not a file name the cache keeps");
    std::optional<std::string> path = cached_file(link.digest, member.name, member.sha256);
    if (!path) {
        const MemberReply reply = fetch(member);
        if (!reply.ok) {
            if (reply.outage) throw Unreachable("cannot reach " + shown_name(member.name));
            throw std::invalid_argument(shown_name(member.name) + ": " + reply.error);
        }
        path = publish_file(link.digest, member.name, member.sha256, reply.bytes);
    }
    make_view(demand_key(link), member.name, [&](const fs::path&, const fs::path& part) {
        if (!checked_copy(*path, part, member.sha256))
            throw std::invalid_argument(shown_name(member.name) + " does not match the digest its source records");
    });
}

}  // namespace edi::online
