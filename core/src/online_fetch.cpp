// SPDX-License-Identifier: BSD-3-Clause
#include "edi/ascii_text.hpp"
#include "edi/online_fetch.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <iterator>
#include <random>
#include <stdexcept>
#include <system_error>
#include <vector>

#if !defined(_WIN32)
#include <sys/stat.h>

#include <cerrno>
#endif

#include "crysta/sha256.hpp"
#include "whole_file.hpp"
#include "edi/io.hpp"
#include "edi/online_link.hpp"
#include "edi/project_archive.hpp"
#include "edi/safe_names.hpp"

namespace edi::online {
namespace {
namespace fs = std::filesystem;

std::string lowercase(std::string text) {
    return ascii_lower(std::move(text));
}

std::string read_file(const fs::path& path) { return edi::detail::whole_file(path).value_or(std::string()); }

// The project folder inside an unpacked archive's folder, as unpack_project_archive answers it: the folder itself when
// it holds project.edi, else its one subfolder that does; empty when neither. Nothing reached through a link counts:
// a folder this code unpacked holds no links, so one there was put there by something else.
std::string project_folder(const fs::path& folder) {
    std::error_code ec;
    const auto plain = [&](const fs::path& path, bool directory) {
        return !fs::is_symlink(path, ec) && (directory ? fs::is_directory(path, ec) : fs::is_regular_file(path, ec));
    };
    if (!plain(folder, true)) return {};
    if (plain(folder / "project.edi", false)) return folder.string();
    std::string found;
    for (const auto& child : fs::directory_iterator(folder, ec)) {
        if (!plain(child.path(), true) || !plain(child.path() / "project.edi", false)) continue;
        if (!found.empty()) return {};
        found = child.path().string();
    }
    return found;
}

// A name beside `target` that nothing else uses, for a file or folder this operation creates and owns.
fs::path private_name(const fs::path& target, const char* suffix) {
    thread_local std::mt19937_64 random{std::random_device{}()};
    return target.parent_path() /
           ("." + target.filename().string() + "." + std::to_string(random() % 1000000000000ULL) + suffix);
}

// Write `bytes` to `target` through a staging file created for this call alone, so an existing file, link or hard
// link at any staging name is never opened or written through. The rename replaces the entry at `target` itself.
void write_through_staging(const fs::path& target, std::string_view bytes) {
    for (int attempt = 0; attempt < 100; ++attempt) {
        const fs::path staging = private_name(target, ".partial");
        // "x" fails when anything at all has the name, a dangling link included.
#if defined(_WIN32)
        std::FILE* out = nullptr;
        if (_wfopen_s(&out, staging.c_str(), L"wbx") != 0) out = nullptr;
#else
        std::FILE* out = std::fopen(staging.c_str(), "wbx");
#endif
        if (out == nullptr) {
            std::error_code ec;
            if (fs::symlink_status(staging, ec).type() != fs::file_type::not_found) continue;
            throw IoError("Cannot write " + target.string());
        }
        const bool written = std::fwrite(bytes.data(), 1, bytes.size(), out) == bytes.size();
        if (std::fclose(out) != 0 || !written) {
            std::error_code ec;
            fs::remove(staging, ec);
            throw IoError("Cannot write " + target.string());
        }
        std::error_code ec;
        fs::rename(staging, target, ec);
        if (ec) {
            fs::remove(staging, ec);
            throw IoError("Cannot write " + target.string());
        }
        return;
    }
    throw IoError("Cannot write " + target.string() + ": no free staging name");
}

// The completion marker of an unpacked project folder: a hidden file beside it holding the archive's SHA-256, written
// last, after the folder is in place. Only a folder with its matching marker is a finished download.
fs::path marker_of(const fs::path& folder) { return folder.parent_path() / ("." + folder.filename().string() + ".complete"); }

bool plain_file(const fs::path& path) {
    std::error_code ec;
    return !fs::is_symlink(path, ec) && fs::is_regular_file(path, ec);
}

// Create `path` as a new folder only its owner can enter, in one step, so it is never visible with wider permissions;
// false without an error when the name is taken.
bool private_directory(const fs::path& path, std::error_code& ec) {
    ec.clear();
#if defined(_WIN32)
    return fs::create_directory(path, ec);  // a new folder is the user's own under their profile's ACLs
#else
    if (::mkdir(path.c_str(), S_IRWXU) == 0) return true;
    if (errno != EEXIST) ec = std::error_code(errno, std::generic_category());
    return false;
#endif
}

// Give a complete unpacked tree its final folder permissions before it is published: the owner keeps full access, so
// the tree can always be traversed and removed again, and group and others get what `destination` grants them. The
// folders are listed first, while all of them are still owner-only, and every filesystem call is checked on its own;
// the first failure throws and nothing is published.
void finish_permissions(const fs::path& staging, const fs::path& destination) {
    std::error_code ec;
    const auto refuse = [&](const fs::path& at) {
        throw IoError("Cannot set the permissions of " + at.string() + ": " + ec.message());
    };
    const fs::file_status parent = fs::status(destination.empty() ? fs::path(".") : destination, ec);
    if (ec) refuse(destination);
    const fs::perms shared =
        fs::perms::owner_all | (parent.permissions() & (fs::perms::group_all | fs::perms::others_all));
    std::vector<fs::path> folders;
    fs::recursive_directory_iterator it(staging, ec);
    if (ec) refuse(staging);
    for (const fs::recursive_directory_iterator end; it != end;) {
        const fs::file_status entry = it->symlink_status(ec);
        if (ec) refuse(it->path());
        if (fs::is_directory(entry)) folders.push_back(it->path());
        it.increment(ec);
        if (ec) refuse(staging);
    }
    folders.push_back(staging);
    for (const fs::path& folder : folders) {
        fs::permissions(folder, shared, fs::perm_options::replace, ec);
        if (ec) refuse(folder);
    }
}

// Whether the folder `path` is in may be written into but not listed, as a drop box on a shared drive.
bool in_unlisted_folder(const fs::path& path) {
    const fs::path parent = path.parent_path();
    std::error_code ec;
    const fs::directory_iterator entries(parent.empty() ? fs::path(".") : parent, ec);
    return ec == std::errc::permission_denied;
}

// The lock of a project folder about to be looked at or replaced, once an exchange of it that was stopped part way is
// settled. Only a list of the folder it is in shows such an exchange, so without one nothing is settled, and
// replacing a folder is refused before anything moves. A file or a link with its name is refused: neither is ever
// replaced or followed.
std::shared_ptr<void> settled(const Placement& where, bool overwrite) {
    if (where.folder.empty()) return {};
    std::error_code ec;
    if (const auto there = fs::symlink_status(where.folder, ec); fs::exists(there) && !fs::is_directory(there))
        throw IoError(where.folder + " is a file or a link, not a folder; move it away or choose another destination");
    auto lock = edi::lock_project(where.folder);
    if ((overwrite && fs::is_directory(where.folder)) || !in_unlisted_folder(where.folder)) edi::recover_project_writes(where.folder);
    return lock;
}

// Why a download that was not asked to overwrite leaves `folder` alone.
IoError occupied(const std::string& folder) {
    return IoError(folder + " exists and is not a complete download of this project; overwrite it or choose another "
                            "destination");
}

// Give the complete tree `staging` the name `target`. Without `overwrite` a folder made there meanwhile is refused; a
// drive that cannot promise that, or a folder that cannot be listed, gets a plain rename, which replaces no folder that
// holds anything.
void take_name(const fs::path& staging, const fs::path& target, bool overwrite) {
    std::error_code ec;
    const bool listed = !in_unlisted_folder(target);
    if (overwrite && listed && fs::is_directory(target)) return edi::publish_folder(staging.string(), target.string());
    if (!overwrite && listed) {
        try {
            return edi::detail::rename_directory_no_replace(staging.string(), target.string());
        } catch (const edi::detail::NoReplaceUnsupportedError&) {  // NOLINT(bugprone-empty-catch) renamed below
        }
    }
    fs::rename(staging, target, ec);
    if (ec == std::errc::directory_not_empty || ec == std::errc::file_exists || ec == std::errc::not_a_directory)
        throw edi::detail::NameTakenError(ec.message());
    if (ec) throw IoError(ec.message());
}

// Put the complete tree `staging` at `target`, whose lock the caller holds, and write its marker. An old folder goes
// only once the new one has the name; when it stays, so does its marker.
void put_in_place(const fs::path& staging, const fs::path& target, const std::string& digest, bool overwrite) {
    std::error_code ec;
    const fs::path marker = marker_of(target);
    const std::optional<std::string> earlier = plain_file(marker) ? std::optional(read_file(marker)) : std::nullopt;
    const auto mark = [&marker](const std::string& text) {
        try {
            write_through_staging(marker, text);
        } catch (const IoError&) {  // NOLINT(bugprone-empty-catch) without it the next download asks before it replaces
        }
    };
    fs::remove(marker, ec);
    try {
        take_name(staging, target, overwrite);
    } catch (const std::exception& refusal) {
        if (earlier && fs::exists(fs::symlink_status(target, ec))) mark(*earlier);
        if (!overwrite && dynamic_cast<const edi::detail::NameTakenError*>(&refusal) != nullptr)
            throw occupied(target.string());
        throw IoError("Cannot put " + target.string() + " in place: " + refusal.what());
    }
    mark(digest);
}

// Unpack into a folder this call creates and owns beside `target`, then put the complete tree in place. Every filesystem
// step is checked; on any failure the staging folder goes, and what was at `target` stays with its marker.
std::string unpack_staged(std::string_view bytes, const fs::path& target, const std::string& digest, bool overwrite) {
    std::error_code ec;
    fs::path staging;
    for (int attempt = 0; attempt < 100 && staging.empty(); ++attempt) {
        const fs::path name = private_name(target, ".unpacking");
        if (private_directory(name, ec)) staging = name;
        else if (ec) throw IoError("Cannot create a folder beside " + target.string() + ": " + ec.message());
    }
    if (staging.empty()) throw IoError("Cannot unpack " + target.string() + ": no free staging name");
    std::string inside;
    try {
        inside = fs::path(unpack_project_archive(bytes, staging.string(), NameRule::collection))
                     .lexically_relative(staging)
                     .string();
        finish_permissions(staging, target.parent_path());
        put_in_place(staging, target, digest, overwrite);
    } catch (...) {
        fs::remove_all(staging, ec);
        throw;
    }
    return inside.empty() || inside == "." ? target.string() : (target / inside).string();
}

// Refuse to take or replace a file at `where` that can be another entry's: one of the same name, in another folder of
// the collection. Only this entry's digest shows that the file is its own. Case is ignored, as on macOS and Windows.
void refuse_other_entry(const Index& index, const std::string& destination, const Entry& entry, const File& file,
                        const Placement& where) {
    std::error_code ec;
    if (!where.folder.empty() || fs::symlink_status(where.file, ec).type() == fs::file_type::not_found) return;
    const std::string place = lowercase(where.file);
    for (const Entry& other : index.entries) {
        if (other.id == entry.id) continue;
        for (const File& theirs : other.files) {
            if (theirs.path == file.path) continue;
            const Placement taken = placement(destination, other, theirs);
            if (!taken.folder.empty() || lowercase(taken.file) != place) continue;
            if (!file.sha256.empty() && plain_file(where.file) &&
                content_mismatch(read_file(where.file), file) == Mismatch::none)
                return;
            throw IoError(where.file + " exists and can be the file of '" + other.id +
                          "', which has the same name; overwrite it or choose another destination");
        }
    }
}

bool digits_only(const std::string& text) {
    return !text.empty() && text.size() < 10 &&
           std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; });
}

}  // namespace

struct Sha256Stream::Impl {
    crysta::Sha256 hash;
};
Sha256Stream::Sha256Stream() : impl_(new Impl) {}
Sha256Stream::~Sha256Stream() { delete impl_; }
Sha256Stream::Sha256Stream(Sha256Stream&& other) noexcept : impl_(other.impl_) { other.impl_ = nullptr; }
Sha256Stream& Sha256Stream::operator=(Sha256Stream&& other) noexcept {
    if (this != &other) {
        delete impl_;
        impl_ = other.impl_;
        other.impl_ = nullptr;
    }
    return *this;
}
void Sha256Stream::update(std::string_view bytes) { impl_->hash.update(bytes); }
std::string Sha256Stream::hex() { return impl_->hash.hex(); }

Mismatch content_mismatch(std::string_view bytes, const File& file) {
    if (file.bytes >= 0 && static_cast<long long>(bytes.size()) != file.bytes) return Mismatch::size;
    if (!file.sha256.empty() && sha256_hex(bytes) != lowercase(file.sha256)) return Mismatch::digest;
    return Mismatch::none;
}

std::string content_problem(std::string_view bytes, const File& file, const std::string& name) {
    switch (content_mismatch(bytes, file)) {
        case Mismatch::size:
            return name + " has " + std::to_string(bytes.size()) + " bytes, not the " + std::to_string(file.bytes) +
                   " the index records";
        case Mismatch::digest:
            return name + " does not match the digest the index records";
        case Mismatch::none:
            break;
    }
    return {};
}

std::string location_url(const std::string& base, const std::string& path) {
    // A web address's file has no base: its path is the full URL.
    if (base.empty()) return path;
    std::string root = base;
    while (!root.empty() && root.back() == '/') root.pop_back();
    return root + '/' + path;
}

FileRead::FileRead(std::vector<std::string> bases, std::string path) : bases_(std::move(bases)), path_(std::move(path)) {
    next();
}

FileRead::FileRead(std::vector<std::string> bases, const File& expected)
    : bases_(std::move(bases)), path_(expected.path), check_(true), expected_(expected) {
    next();
}

void FileRead::next() {
    if (position_ >= bases_.size()) {
        done_ = true;
        unreachable_ = true;
        if (error_.empty()) error_ = "No location to read " + path_ + " from";
        return;
    }
    url_ = location_url(bases_[position_], path_);
}

void FileRead::answered(std::string bytes) {
    if (done_) return;
    done_ = true;
    error_.clear();  // an earlier location's outage is not this read's outcome
    if (check_) {
        const auto slash = path_.find_last_of('/');
        error_ = content_problem(bytes, expected_, slash == std::string::npos ? path_ : path_.substr(slash + 1));
        if (!error_.empty()) return;
    }
    served_by_ = bases_[position_];
    bytes_ = std::move(bytes);
}

void FileRead::failed(const std::string& message, bool outage) {
    if (done_) return;
    error_ = message;
    if (!outage) {
        done_ = true;
        return;
    }
    ++position_;
    next();
}

std::vector<const Entry*> listing(const Index& index, const std::string& kind) {
    std::vector<const Entry*> out;
    for (const Entry& entry : index.entries)
        if (kind.empty() || entry.kind == kind) out.push_back(&entry);
    // As diffraction-lib lists them: entries with a learning order first, in that order, then the rest by id.
    std::stable_sort(out.begin(), out.end(), [](const Entry* a, const Entry* b) {
        const bool ordered_a = a->order >= 0, ordered_b = b->order >= 0;
        if (ordered_a != ordered_b) return ordered_a;
        if (ordered_a && a->order != b->order) return a->order < b->order;
        return a->id < b->id;
    });
    return out;
}

const Entry& resolve(const Index& index, const std::string& name, const std::string& kind) {
    // An id of digits only, such as a run number, is an id first.
    const Entry* entry = find(index, name);
    const bool row_number = entry == nullptr && digits_only(name);
    if (row_number) {
        const auto rows = listing(index);
        const auto row = std::stoul(name);
        if (row < 1 || row > rows.size())
            throw std::invalid_argument("No row " + name + " in the listing; it has rows 1 to " +
                                        std::to_string(rows.size()) + ". Use the id in saved code.");
        entry = rows[row - 1];
    }
    if (entry != nullptr && (kind.empty() || entry->kind == kind)) return *entry;
    if (row_number)
        throw std::invalid_argument("Row " + name + " of the listing is '" + entry->id + "' of kind " + entry->kind +
                                    ", not " + kind + ". A number counts the entries of every kind. Use the id in saved "
                                    "code.");
    throw std::invalid_argument("No entry '" + name + "'" + (kind.empty() ? "" : " of kind " + kind) +
                                " in the collection; list it to see the ids");
}

std::string file_name(const File& file) {
    return safe_relative_path(file.path.substr(file.path.find_last_of('/') + 1)).string();
}

Placement placement(const std::string& destination, const Entry& entry, const File& file) {
    // Every name is admitted by safe_relative_path, one plain segment each, so each place is a direct child of the
    // destination by construction.
    const fs::path root(destination);
    Placement where{(root / file_name(file)).string(), {}, entry.kind == "tutorial"};
    if (entry.kind == "project" && file.format == "zip") {
        const std::string name = file.sha256.empty() ? entry.id : entry.id + "-" + lowercase(file.sha256).substr(0, 12);
        where.folder = (root / safe_relative_path(name)).string();
    }
    return where;
}

std::string stored(const Placement& where, const File& file) {
    if (!where.folder.empty()) {
        // A project counts as downloaded only when its marker is there and names this archive's digest.
        const fs::path marker = marker_of(where.folder);
        const bool marked = plain_file(marker) && read_file(marker) == lowercase(file.sha256);
        const std::string project = marked ? project_folder(where.folder) : std::string();
        // A download is unpacked beside its folder, so one without its marker can hold the user's own work.
        std::error_code ec;
        if (project.empty() && fs::symlink_status(where.folder, ec).type() != fs::file_type::not_found)
            throw occupied(where.folder);
        return project;
    }
    if (plain_file(where.file) && (where.keep_edited || content_mismatch(read_file(where.file), file) == Mismatch::none))
        return where.file;
    return {};
}

std::string store(const Placement& where, const File& file, std::string_view bytes, bool overwrite) {
    if (const auto problem = content_problem(bytes, file, where.file); !problem.empty()) throw std::runtime_error(problem);
    const std::shared_ptr<void> lock = settled(where, overwrite);
    if (!overwrite) {
        if (const auto kept = stored(where, file); !kept.empty()) return kept;
    }
    std::error_code ec;
    const fs::path parent = fs::path(where.folder.empty() ? where.file : where.folder).parent_path();
    if (!parent.empty()) {
        fs::create_directories(parent, ec);
        if (ec) throw IoError("Cannot create " + parent.string() + ": " + ec.message());
    }
    if (!where.folder.empty()) return unpack_staged(bytes, where.folder, lowercase(file.sha256), overwrite);
    write_through_staging(where.file, bytes);
    return where.file;
}


const std::vector<std::string>& default_collection_sources() {
    static const std::vector<std::string> sources = {"https://raw.githubusercontent.com/enhantica/edi-data/main",
                                                     "https://data.easydiffraction.org"};
    return sources;
}

const std::string& default_tutorials_source() {
    static const std::string source = "https://easydiffraction.org/tutorials/lessons";
    return source;
}

std::vector<std::string> sources_for(const std::string& source, const char* variable,
                                     const std::vector<std::string>& defaults) {
    if (!source.empty()) return {source};
#if defined(_WIN32)
    char* given = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&given, &length, variable) == 0 && given != nullptr) {
        const std::unique_ptr<char, decltype(&std::free)> held(given, &std::free);
        if (*given != '\0') return {std::string(given)};
    }
#else
    if (const char* given = std::getenv(variable); given != nullptr && *given != '\0') return {given};
#endif
    return defaults;
}

std::uint64_t block_table_bound(std::optional<std::uint64_t> data_bytes) {
    if (!data_bytes) return kMetadataBytes;
    // The header line, then a 64-digit digest and its newline per block, with room for line ends and spacing.
    const std::uint64_t blocks = (*data_bytes + block_size - 1) / block_size;
    return std::min<std::uint64_t>(kMetadataBytes, 1024 + blocks * 68);
}

std::uint64_t body_bound(long long bytes) { return bytes >= 0 ? static_cast<std::uint64_t>(bytes) : kUnsizedBytes; }

std::uint64_t FileRead::limit() const noexcept {
    // A path read by name is metadata unless its caller gives the bound (a measured file it names by path).
    if (!check_) return cap_ != UINT64_MAX ? cap_ : kMetadataBytes;
    return std::min(cap_, body_bound(expected_.bytes));
}

FileTransport file_transport_of(Transport transport) {
    return [transport = std::move(transport)](const std::string& url, const std::string& path, std::uint64_t limit) {
        FileReply answer;
        Reply reply = transport(url, limit);
        if (!reply.ok) {
            answer.error = std::move(reply.error);
            answer.outage = reply.outage;
            return answer;
        }
        if (reply.bytes.size() > limit) {
            answer.error = url + " is longer than the " + std::to_string(limit) + " bytes its link records";
            return answer;
        }
        std::ofstream out(std::filesystem::path(path), std::ios::binary | std::ios::trunc);
        out.write(reply.bytes.data(), static_cast<std::streamsize>(reply.bytes.size()));
        out.close();
        if (!out) {
            answer.error = path + " could not be written";
            return answer;
        }
        answer.ok = true;
        answer.bytes = reply.bytes.size();
        return answer;
    };
}

Reply read_local(const std::string& url, std::uint64_t limit) {
    const std::string path = url.rfind("file://", 0) == 0 ? url.substr(7) : url;
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return {false, {}, path + " does not exist", true};
    if (const std::uintmax_t size = fs::file_size(path, ec); !ec && size > limit)
        return {false, {}, path + " is larger than the " + std::to_string(limit) + " bytes expected", false};
    std::ifstream in(path, std::ios::binary);
    if (!in) return {false, {}, path + " cannot be read", false};
    // Read to the limit and one byte past it, never to the end: the file can grow after its size was taken.
    std::string bytes;
    char chunk[1 << 16];
    while (in && bytes.size() <= limit) {
        const std::uint64_t room = limit + 1 - bytes.size();
        in.read(chunk, static_cast<std::streamsize>(std::min<std::uint64_t>(sizeof chunk, room)));
        bytes.append(chunk, static_cast<std::size_t>(in.gcount()));
    }
    if (in.bad()) return {false, {}, path + " cannot be read", false};
    if (bytes.size() > limit)
        return {false, {}, path + " is larger than the " + std::to_string(limit) + " bytes expected", false};
    return {true, std::move(bytes), {}, false};
}

std::string read_through(FileRead read, const Transport& transport, std::string* served) {
    while (!read.done()) {
        Reply reply = transport(read.url(), read.limit());
        if (reply.ok) read.answered(std::move(reply.bytes));
        else read.failed(reply.error, reply.outage);
    }
    if (!read.ok()) {
        if (read.unreachable()) throw Unreachable(read.error());
        throw std::invalid_argument(read.error());
    }
    if (served != nullptr) *served = read.served_by();
    return read.bytes();
}

std::string read_index(std::vector<std::string>& sources, const Transport& transport) {
    std::string served;
    std::string text = read_through(FileRead(sources, "index.json"), transport, &served);
    const auto first = std::find(sources.begin(), sources.end(), served);
    if (first != sources.end()) std::rotate(sources.begin(), first, first + 1);
    return text;
}

std::string fetch(const std::vector<std::string>& sources, const std::string& index_text, const std::string& id,
                  const std::string& into, const Transport& transport) {
    const Index index = parse_index(index_text);
    const Entry* entry = find(index, id);
    if (entry == nullptr) throw std::invalid_argument("No entry '" + id + "' in the collection");
    const File& file = entry->files.front();
    Placement where = placement(into, *entry, file);
    where.folder.clear();  // the file itself, never unpacked
    return store(where, file, read_through(FileRead(sources, file), transport), true);
}

std::string download(const std::vector<std::string>& sources, const std::string& index_text, const std::string& name,
                     const std::string& kind, const std::string& format, const std::string& destination,
                     bool overwrite, const Transport& transport) {
    const Index index = parse_index(index_text);
    const Entry& entry = resolve(index, name, kind);
    const File* chosen = nullptr;
    for (const File& file : entry.files)
        if (format.empty() || file.format == format) {
            chosen = &file;
            break;
        }
    if (chosen == nullptr) throw std::invalid_argument("Entry '" + entry.id + "' has no " + format + " file");
    const Placement where = placement(destination, entry, *chosen);
    // Before the network, so an old folder is back offline too; the lock goes before it.
    if (const std::shared_ptr<void> lock = settled(where, overwrite); !overwrite) {
        refuse_other_entry(index, destination, entry, *chosen, where);
        if (std::string kept = stored(where, *chosen); !kept.empty()) return kept;
    }
    const std::string bytes = read_through(FileRead(sources, *chosen), transport);
    return store(where, *chosen, bytes, overwrite);
}

}  // namespace edi::online
