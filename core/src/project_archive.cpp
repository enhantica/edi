// SPDX-License-Identifier: BSD-3-Clause
#include "edi/ascii_text.hpp"
#include "edi/project_archive.hpp"
#include "atomic_publish.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <regex>
#include <sstream>
#include <system_error>
#include <utility>
#include <vector>

#include "crysta/analysis.hpp"
#include "crysta/model.hpp"
#include "crysta/project_output.hpp"
#include "edi/display.hpp"
#include "edi/history.hpp"
#include "edi/io.hpp"
#include "edi/scan.hpp"
#include "edi/nexus.hpp"
#include "edi/online_link.hpp"
#include "edi/project_files.hpp"
#include "edi/safe_names.hpp"
#include "environment.hpp"
#include "file_lock.hpp"
#include "miniz.h"
#include "whole_file.hpp"

#if defined(_WIN32)
#include <process.h>
#include "windows_sdk.hpp"
#else
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>

#include <cerrno>
#endif

namespace fs = std::filesystem;

namespace edi {

bool system_file(const std::string& name) {
    return name == ".DS_Store" || name.starts_with("._") || name == "Thumbs.db" || name == "desktop.ini";
}

namespace {

bool excluded(const fs::path& relative) {
    for (const fs::path& part : relative) {
        const std::string name = part.string();
        if (hidden_name(name) || name == "__pycache__" || name == "build") {
            return true;
        }
    }
    const std::string file = relative.filename().string();
    return file.ends_with(".edi-staged") || file.ends_with(".pyc");
}

std::string read_bytes(const fs::path& path) {
    std::optional<std::string> bytes = detail::whole_file(path);
    if (!bytes) throw IoError("cannot read " + path.string());
    return std::move(*bytes);
}

MZ_TIME_T modification_time(const fs::path& path) {
    std::error_code error;
    const fs::file_time_type written = fs::last_write_time(path, error);
    if (error) {
        return 0;
    }
    // The file clock's epoch is unspecified: its offset from the system clock now carries the time
    // across.
    const auto system = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        written - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
    return static_cast<MZ_TIME_T>(std::chrono::system_clock::to_time_t(system));
}

// The writer's archive, ended whichever way the work leaves.
struct Writer {
    mz_zip_archive zip{};
    bool open = false;
    ~Writer() {
        if (open) {
            mz_zip_writer_end(&zip);
        }
    }
};

struct Reader {
    mz_zip_archive zip{};
    bool open = false;
    ~Reader() {
        if (open) {
            mz_zip_reader_end(&zip);
        }
    }
};

// A member name that stays inside the project folder: relative, with no drive, no backslash and no
// `..` component.
// An archive member, or a file to archive, is a path only when safe_relative_path admits it under `rule`; a
// directory member carries one trailing '/'.
bool admitted_member(std::string name, NameRule rule) {
    if (!name.empty() && name.back() == '/') name.pop_back();
    return admitted_name(name, true, rule);
}

// A member with a hidden part: the writer never stores one (`excluded`), so a reader leaves it out.
bool hidden_member(std::string_view name) {
    for (std::size_t start = 0; start <= name.size();) {
        const std::size_t end = std::min(name.find('/', start), name.size());
        if (hidden_name(name.substr(start, end - start))) return true;
        start = end + 1;
    }
    return false;
}

// Files and folders macOS and Windows add to a folder, or to an archive of it, by themselves. They are no part of the
// project and nobody put them there, so they are left out without a word.
bool system_member(std::string_view name) {
    static constexpr std::array<std::string_view, 8> added{
        "__macosx", ".ds_store", ".appledouble", ".trashes", ".spotlight-v100", ".fseventsd", "desktop.ini", "thumbs.db"};
    for (std::size_t start = 0; start <= name.size();) {
        const std::size_t end = std::min(name.find('/', start), name.size());
        const std::string part = ascii_lower(std::string(name.substr(start, end - start)));
        if (part.starts_with("._") || std::find(added.begin(), added.end(), part) != added.end()) return true;
        start = end + 1;
    }
    return false;
}

void report_left_out(const std::vector<std::string>& hidden, const WarningSink& on_warning) {
    if (hidden.empty() || !on_warning) return;
    constexpr std::size_t kNamed = 3;
    std::string names;
    for (std::size_t index = 0; index < std::min(hidden.size(), kNamed); ++index)
        names += (index > 0 ? ", " : "") + shown_name(hidden[index]);
    if (hidden.size() > kNamed) names += " and " + std::to_string(hidden.size() - kNamed) + " more";
    on_warning("hidden files in the archive (a file or folder name starting with '.') were left out: " + names);
}

bool is_link(const mz_zip_archive_file_stat& stat) {
    // The Unix mode sits in the upper half of the external attributes; 0120000 is a symbolic link.
    return ((stat.m_external_attr >> 16) & 0170000U) == 0120000U;
}

}  // namespace

bool stored_member_excluded(const std::string& relative) { return excluded(fs::path(relative)); }

std::vector<std::string> project_archive_members(const std::string& directory) {
    const fs::path root(directory);
    std::error_code error;
    if (!fs::is_directory(root, error)) {
        throw IoError("not a project directory: " + directory);
    }
    std::vector<std::string> members;
    for (fs::recursive_directory_iterator it(root, error), end; !error && it != end;
         it.increment(error)) {
        // Named by where the entry is in the folder, never where a link leads.
        const fs::path relative = it->path().lexically_relative(root);
        std::error_code status;
        if (excluded(relative)) {
            if (it->is_directory(status)) {
                it.disable_recursion_pending();
            }
            continue;
        }
        const std::string name = relative.generic_string();
        // A link to a file is archived as that file under the link's own name; a link to a folder, or one that
        // leads nowhere, is refused rather than left out.
        if (it->is_symlink(status)) {
            if (fs::is_directory(it->path(), status)) {
                throw IoError("cannot archive " + name + ": it is a link to a folder");
            }
            if (!fs::is_regular_file(it->path(), status)) {
                throw IoError("cannot archive " + name + ": it is a link to no file");
            }
            members.push_back(name);
        } else if (it->is_regular_file(status)) {
            members.push_back(name);
        }
    }
    if (error) {
        throw IoError("cannot list " + directory + ": " + error.message());
    }
    std::sort(members.begin(), members.end());
    for (std::size_t index = 0; index < members.size(); ++index) {
        if (!admitted_member(members[index], NameRule::project) ||
            (index > 0 && members[index] == members[index - 1])) {
            throw IoError("cannot archive " + shown_name(members[index]) + ": not a single name inside the project");
        }
    }
    return members;
}

namespace {

// Each member of a finished archive stored as a Unix regular file readable by everyone and writable by its owner
// (0644), as Qt's writer stores them: miniz leaves the mode out, and an extractor that applies stored modes would
// otherwise write files nobody can read. The central directory's records are walked from its end record.
void give_members_unix_modes(std::string& archive) {
    const auto u16 = [&archive](std::size_t at) {
        return static_cast<unsigned>(static_cast<unsigned char>(archive[at])) |
               static_cast<unsigned>(static_cast<unsigned char>(archive[at + 1])) << 8U;
    };
    const auto u32 = [&u16](std::size_t at) { return u16(at) | u16(at + 2) << 16U; };
    const auto u64 = [&u32](std::size_t at) {
        return static_cast<std::uint64_t>(u32(at)) | static_cast<std::uint64_t>(u32(at + 4)) << 32U;
    };
    const auto put32 = [&archive](std::size_t at, unsigned value) {
        for (int byte = 0; byte < 4; ++byte) {
            archive[at + static_cast<std::size_t>(byte)] = static_cast<char>((value >> (8 * byte)) & 0xFFU);
        }
    };
    constexpr std::size_t kEndRecord = 22;
    if (archive.size() < kEndRecord || u32(archive.size() - kEndRecord) != 0x06054b50U) {
        throw IoError("cannot finish the archive: no end of its central directory");
    }
    const std::size_t end = archive.size() - kEndRecord;
    // An offset the archive states, checked against its end before it indexes the bytes (size_t is 32 bits on the web).
    const auto offset = [end](std::uint64_t value) {
        if (value > end) {
            throw IoError("cannot finish the archive: an offset lies past its end");
        }
        return static_cast<std::size_t>(value);
    };
    std::uint64_t entries = u16(end + 10);
    std::size_t at = u32(end + 16);
    // A ZIP64 archive (more members, or a larger directory, than the end record holds) keeps the full count and
    // offset in the ZIP64 end record, which its locator, just before the end record, names. A maximal value alone is
    // no proof: a classic archive of exactly 65,535 members holds 0xFFFF there, with no locator.
    constexpr std::size_t kLocator = 20;
    const bool locator = end >= kLocator && u32(end - kLocator) == 0x07064b50U;
    if ((entries == 0xFFFFU || at == 0xFFFFFFFFU) && locator) {
        const std::size_t record = offset(u64(end - kLocator + 8));
        if (record + 56 > end || u32(record) != 0x06064b50U) {
            throw IoError("cannot finish the archive: its ZIP64 end record does not read");
        }
        entries = u64(record + 32);
        at = offset(u64(record + 48));
    }
    for (std::uint64_t entry = 0; entry < entries; ++entry) {
        if (at + 46 > end || u32(at) != 0x02014b50U) {
            throw IoError("cannot finish the archive: its central directory does not read");
        }
        archive[at + 5] = 3;                    // made by Unix, so the mode below is read
        put32(at + 38, 0100644U << 16U);        // a regular file, rw-r--r--
        at += 46 + u16(at + 28) + u16(at + 30) + u16(at + 32);
    }
}

}  // namespace

// An archive of members whose bytes `body` reads and whose time `time` gives.
template <typename Body, typename Time>
std::string archive_of(const std::vector<std::string>& members, const Body& body,
                       const Time& time) {
    Writer writer;
    if (!mz_zip_writer_init_heap(&writer.zip, 0, 0)) {
        throw IoError("cannot start an archive");
    }
    writer.open = true;
    for (std::size_t index = 0; index < members.size(); ++index) {
        const std::string& member = members[index];
        const std::string data = body(index);
        MZ_TIME_T written = time(index);
        if (!mz_zip_writer_add_mem_ex_v2(&writer.zip, member.c_str(), data.data(), data.size(),
                                         nullptr, 0, MZ_DEFAULT_LEVEL, 0, 0, &written, nullptr, 0,
                                         nullptr, 0)) {
            throw IoError("cannot add " + member + " to the archive");
        }
    }
    void* buffer = nullptr;
    std::size_t size = 0;
    if (!mz_zip_writer_finalize_heap_archive(&writer.zip, &buffer, &size)) {
        throw IoError("cannot finish the archive");
    }
    const std::unique_ptr<void, decltype(&mz_free)> owned(buffer, &mz_free);
    std::string archive(static_cast<const char*>(buffer), size);
    give_members_unix_modes(archive);
    return archive;
}

namespace {
// What a link rewrite does: write an archive (the links move from the stage to the archive's own path, and each
// linked file is recorded), open a marked archive (the links move to the unpacked folder, and a file that is not the
// one recorded is not used), open an archive written before the mark (a link leaving the project is not followed),
// or move a copy of a project folder (the links move, nothing else).
enum class LinkRule { write, open, open_old, move };

// A relative path every system reads alike: '/'-separated, with no root, no drive and no '\'. Anything else (a
// Windows path read on Linux, D:run.xye, a share) is left as written, for Locate.
bool portable_relative(const std::string& link) {
    if (link.empty() || link.front() == '/' || link.find('\\') != std::string::npos) return false;
    const std::size_t colon = link.find(':');
    return colon == std::string::npos || colon > link.find('/');
}

bool leaves_folder(const std::string& link) {
    if (!portable_relative(link)) return true;
    const fs::path normal = fs::path(link).lexically_normal();
    return !normal.empty() && *normal.begin() == "..";
}

// Where a link that may not be followed points instead: a place inside the project nothing ever makes, so the
// experiment opens as Data not found and Locate repairs it.
constexpr std::string_view kNotFound = ".edi-link-not-found/";

std::string unfollowed(const std::string& link) {
    std::string name = link;
    if (const std::size_t cut = name.find_last_of("/\\:"); cut != std::string::npos) name = name.substr(cut + 1);
    return std::string(kNotFound) + (name.empty() || name == ".." ? std::string("data") : name);
}

// The value of a one-line item `_<category>.<item> value`, or none.
std::optional<std::string> item_value(const std::string& line, std::string_view category, std::string_view item) {
    const std::string tag = "_" + std::string(category) + "." + std::string(item);
    if (!line.starts_with(tag) || (line.size() > tag.size() && line[tag.size()] != ' ' && line[tag.size()] != '\t'))
        return std::nullopt;
    const TextCategory read = text_category("data_x\n" + line + '\n', category);
    if (read.names != std::vector<std::string>{std::string(item)} || read.rows.empty() || read.rows.front().empty())
        return std::nullopt;
    return read.rows.front().front();
}

// The item's line with `value`: `line` with its value replaced, or a new one.
std::string item_line(std::string_view category, std::string_view item, const std::string& value, std::string line = {}) {
    const std::string tag = "_" + std::string(category) + "." + std::string(item);
    if (line.empty()) line = tag + " x";
    std::string written = with_text_value("data_x\n" + line + '\n', category, 0, item, value);
    written = written.substr(written.find(tag));
    while (!written.empty() && written.back() == '\n') written.pop_back();
    return written;
}

std::vector<std::string> lines_of(const std::string& text) {
    std::vector<std::string> lines;
    for (std::size_t at = 0; at <= text.size();) {
        const std::size_t end = std::min(text.find('\n', at), text.size());
        lines.push_back(text.substr(at, end - at));
        at = end + 1;
    }
    return lines;
}

std::string joined_lines(const std::vector<std::string>& lines) {
    std::string out;
    for (std::size_t k = 0; k < lines.size(); ++k) {
        out += lines[k];
        if (k + 1 < lines.size()) out += '\n';
    }
    return out;
}

// Where one data block names the linked data of one category: the lines of its link and of its checksum, and whether
// the data has an address or a collection instead.
struct LinkLines {
    std::optional<std::size_t> link, digest;
    bool remote = false;
};

LinkLines link_lines(const std::vector<std::string>& lines, std::size_t block, std::size_t end,
                     std::string_view category, std::string_view key) {
    std::optional<std::size_t> link, digest;
    bool remote = false;
    bool inside = false;
    for (std::size_t k = block; k < end; ++k) {
        if (lines[k].starts_with(';')) inside = !inside;
        if (inside || !lines[k].starts_with('_')) continue;
        if (item_value(lines[k], category, key)) link = k;
        if (item_value(lines[k], category, "digest")) digest = k;
        for (const char* other : {"collection_id", "url"})
            if (const auto value = item_value(lines[k], category, other); value && !value->empty()) remote = true;
    }
    return {link, digest, remote};
}

// The SHA-256 of the file at `path`, or empty when no regular file is there.
std::string regular_file_sha256(const std::string& path) {
    std::error_code error;
    return fs::is_regular_file(path, error) ? online::file_sha256(path) : std::string();
}

// Adds the checksum of the file `written` links to after its link's line, unless one is recorded, and answers whether
// it did. `place` becomes the not-found place when the file is not the one its checksum names.
bool record_checksum(std::vector<std::string>& lines, std::size_t link, std::string_view category,
                     const std::string& from, const std::string& written, const std::optional<std::string>& recorded,
                     const std::map<std::string, std::string>& held, std::string& place) {
    bool added = false;
    // The file's SHA-256 as it is now, a series' HDF5 file too, so an archive opened later uses it
    // only while it is the same. A digest already recorded is never replaced: a file that no longer
    // matches it is written as not found.
    const std::string reached = linked_data_file(from, written);
    const std::string now = regular_file_sha256(reached);
    std::optional<std::string> kept = recorded;
    if (!kept) {
        const auto found = held.find(fs::path(reached).lexically_normal().string());
        if (found != held.end()) kept = found->second;
    }
    if (kept) {
        if (!recorded) {
            lines[link] += '\n' + item_line(category, "digest", *kept);
            added = true;
        }
        if (now != *kept) place = unfollowed(written);
    } else if (!now.empty()) {
        lines[link] += '\n' + item_line(category, "digest", now);
        added = true;
    }
    return added;
}

// `place`, or the not-found place when what is there is not proven to be the linked file.
std::string proven_place(const std::string& to, const std::string& place, const std::string& written, bool file,
                         const std::optional<std::string>& recorded) {
    // Data outside the archive is used only while its recorded SHA-256 proves it is the file that was
    // linked. A scan folder records none, so it opens as not found until Locate confirms it. A place
    // where nothing is keeps its link, which then names what is missing.
    const std::string reached = linked_data_file(to, place);
    std::error_code error;
    if (fs::exists(reached, error) && (!file || !recorded || regular_file_sha256(reached) != *recorded))
        return unfollowed(written);
    return place;
}

// The text of one of crysta's kScanRowFiles with `data` as the folder in every row. crysta's relinked_scan_rows only
// writes the same folder as another place reads it; the column is chosen as it does there.
std::string rows_naming(const std::string& text, const std::string& data) {
    if (data.find_first_of(",\"\r\n") != std::string::npos) return text;  // no plain cell holds such a name
    std::vector<std::string> lines = lines_of(text);
    if (lines.empty()) return text;
    const std::string header = "," + lines.front() + ",";
    // A scan of one experiment names a point by its file; a joint point's key has no folder.
    std::size_t column = header.find(",file_path,");
    if (column == std::string::npos) column = header.find(",point,");
    if (column == std::string::npos) return text;
    const auto before = std::ranges::count(header.substr(0, column), ',');
    for (std::size_t line = 1; line < lines.size(); ++line) {
        std::size_t start = 0;
        for (auto cell = before; cell > 0 && start != std::string::npos; --cell) {
            start = lines[line].find(',', start);
            if (start != std::string::npos) ++start;
        }
        if (start == std::string::npos) continue;
        const std::size_t slash = lines[line].substr(0, lines[line].find(',', start)).rfind('/');
        if (slash == std::string::npos || slash <= start) continue;
        lines[line].replace(start, slash - start, data);
    }
    return joined_lines(lines);
}

// The scan's folder as a project's text declares it, and as the relinked text does.
struct ScanLink {
    std::string written, place;
};

// One data block, lines `block` to `end`: its link items, by line. Answers whether a line changed.
bool relink_block(std::vector<std::string>& lines, std::size_t block, std::size_t end, const std::string& from,
                  const std::string& to, LinkRule rule, const std::map<std::string, std::string>& held,
                  std::optional<ScanLink>& scan) {
    bool moved = false;
    for (const std::string_view category : {std::string_view("data_source"), std::string_view("edi_data_source"),
                                            std::string_view("sequential_fit"), std::string_view("edi_sequential_fit")}) {
        const bool file = category.ends_with("data_source");
        const std::string_view key = file ? "path" : "data_dir";
        const auto [link, digest, remote] = link_lines(lines, block, end, category, key);
        if (!link || remote) continue;
        const std::string written = item_value(lines[*link], category, key).value_or(std::string());
        // A link already marked as not found keeps that mark until Locate puts it right.
        if (written.starts_with(kNotFound)) continue;
        const std::optional<std::string> recorded =
            digest ? item_value(lines[*digest], category, "digest") : std::nullopt;
        std::string place = written;
        if (rule == LinkRule::open_old) {
            if (leaves_folder(written)) place = unfollowed(written);
        } else if (portable_relative(written)) {
            place = crysta::relink_sequential_data_dir(from, written, to);
        }
        if (file && rule == LinkRule::write) {
            if (record_checksum(lines, *link, category, from, written, recorded, held, place)) moved = true;
        }
        if (rule == LinkRule::open && leaves_folder(written)) {
            place = proven_place(to, place, written, file, recorded);
        }
        if (!file && !place.starts_with(kNotFound)) scan = ScanLink{written, place};
        if (place != written) {
            const std::size_t cut = lines[*link].find('\n');
            lines[*link] = item_line(category, key, place, lines[*link].substr(0, cut)) +
                           (cut == std::string::npos ? std::string() : lines[*link].substr(cut));
            moved = true;
        }
    }
    return moved;
}

// The text files of `folder` whose links `rule` changes, each with its new text. Only items declared on a line of
// their own are read, never a line inside a ';' text field such as a description (ADR-0069).
// `held`: the SHA-256 the open project holds for each linked file, by the file's absolute place, used where the text
// records none (the project writer records a checksum only for a collection's file).
// The rows of a scan's result files name each measured file by its folder, so they move with the scan's own link.
std::map<std::string, std::string> relinked_members(const fs::path& folder, const std::vector<std::string>& members,
                                                    const std::string& from, const std::string& to, LinkRule rule,
                                                    const std::map<std::string, std::string>& held = {}) {
    std::map<std::string, std::string> changed;
    std::optional<ScanLink> scan;
    for (const std::string& name : members) {
        if (!name.ends_with(".edi")) continue;
        const std::string text = read_bytes(folder / fs::path(name));
        std::vector<std::string> lines = lines_of(text);
        bool moved = false;
        bool field = false;
        std::size_t block = 0;
        for (std::size_t k = 0; k < lines.size(); ++k) {
            if (lines[k].starts_with(';')) field = !field;
            if (!field && lines[k].starts_with("data_")) {
                if (relink_block(lines, block, k, from, to, rule, held, scan)) moved = true;
                block = k;
            }
        }
        if (relink_block(lines, block, lines.size(), from, to, rule, held, scan)) moved = true;
        if (!moved) continue;
        std::string out = joined_lines(lines);
        if (out != text) changed.emplace(name, std::move(out));
    }
    // An archive without the mark was read from an unknown folder: its rows stay as they are, like its links.
    if (rule == LinkRule::open_old) return changed;
    // Rows of the scan's own folder name it as the relinked text does, whichever way they spelled it.
    const bool own = scan && scan_results_name(folder.string(), from, scan->written);
    for (const char* file : crysta::kScanRowFiles) {
        const std::string name = std::string("analysis/") + file;
        if (std::find(members.begin(), members.end(), name) == members.end()) continue;
        const std::string text = read_bytes(folder / fs::path(name));
        std::string rows = own ? rows_naming(text, scan->place)
                               : crysta::relinked_scan_rows(text, from, to, {});  // an absolute folder stays
        if (rows != text) changed.emplace(name, std::move(rows));
    }
    return changed;
}
}  // namespace

std::string project_archive_bytes(const std::string& directory) { return project_archive_bytes(directory, {}); }

std::string project_archive_bytes(const std::string& directory, const std::map<std::string, std::string>& replaced) {
    const std::vector<std::string> members = project_archive_members(directory);
    const auto path = [&](std::size_t index) {
        return fs::path(directory) / fs::path(members[index]);
    };
    return archive_of(
        members,
        [&](std::size_t index) {
            const auto found = replaced.find(members[index]);
            return found == replaced.end() ? read_bytes(path(index)) : found->second;
        },
        [&](std::size_t index) { return modification_time(path(index)); });
}

std::string archive_bytes(const std::vector<std::pair<std::string, std::string>>& members) {
    std::vector<std::string> names;
    names.reserve(members.size());
    for (const auto& member : members) {
        names.push_back(member.first);
    }
    const MZ_TIME_T now = std::time(nullptr);
    return archive_of(
        names, [&](std::size_t index) { return members[index].second; },
        [&](std::size_t) { return now; });
}

namespace {
// A project saved as HDF5 (ADR-0130) rather than as a .zip: by its name's extension, `.h5` in any case.
bool h5_name(const fs::path& path) {
    std::string extension = path.extension().string();
    extension = ascii_lower(std::move(extension));
    return extension == ".h5";
}
}  // namespace

// The folder `parent`, made when missing and resolved, again on each attempt: another writer may remove an empty
// parent it made between the two.
static fs::path made_parent(const fs::path& parent) {
    std::error_code error;
    for (int attempt = 0; attempt < 100; ++attempt) {
        fs::create_directories(parent, error);
        const fs::path resolved = fs::canonical(parent, error);
        if (!error) return resolved;
    }
    throw IoError("cannot make the folder " + parent.string() + ": " + error.message());
}

namespace {
// The mark of an archive whose links are read from where the archive lies (ADR-0069): a .zip's comment; an HDF5
// project carries it as an attribute of its file collection (nexus::project_h5_links_marked).
constexpr std::string_view kLinksMark = "edi links: archive";

std::string marked_zip(std::string bytes) {
    // The end record is the last 22 bytes while the archive has no comment; its last two give the comment's length.
    if (bytes.size() < 22 || bytes.compare(bytes.size() - 22, 4, "PK\x05\x06") != 0) return bytes;
    bytes[bytes.size() - 2] = static_cast<char>(kLinksMark.size() & 0xffU);
    bytes[bytes.size() - 1] = static_cast<char>(kLinksMark.size() >> 8U);
    return bytes.append(kLinksMark);
}

bool links_marked(const std::string& path) {
    if (h5_name(path)) return nexus::project_h5_links_marked(path);
    std::ifstream in(path, std::ios::binary);
    const auto tail = static_cast<std::streamoff>(22 + kLinksMark.size());
    std::string end(static_cast<std::size_t>(tail), '\0');
    if (!in.seekg(-tail, std::ios::end) || !in.read(end.data(), tail)) return false;
    return end.starts_with("PK\x05\x06") && static_cast<unsigned char>(end[20]) == kLinksMark.size() && end[21] == 0 &&
           end.ends_with(kLinksMark);
}
}  // namespace

namespace {
#if !defined(_WIN32)
// The mode and group of `made`, or of the open file `fd`. Where the group cannot be given, its own gets no more than
// every user has.
void give_access(const fs::path& made, mode_t mode, gid_t group, int fd = -1) {
    struct stat own{};
    if ((fd < 0 ? ::stat(made.c_str(), &own) : ::fstat(fd, &own)) != 0) return;
    const auto same = static_cast<uid_t>(-1);
    if (own.st_gid != group && (fd < 0 ? ::lchown(made.c_str(), same, group) : ::fchown(fd, same, group)) != 0)
        mode = static_cast<mode_t>(mode & (~static_cast<mode_t>(S_IRWXG | S_ISGID) | ((mode & S_IRWXO) << 3)));
    if ((fd < 0 ? ::chmod(made.c_str(), mode) : ::fchmod(fd, mode)) != 0) return;  // a file system without modes, or it stays private
}
#endif

// Who may open a project folder or archive a save makes at a new name in `place` (ADR-0137): see set_new_folder_access.
// An archive takes the same of the folder or archive at `source`, but nobody may run it.
void set_new_access([[maybe_unused]] const fs::path& made, [[maybe_unused]] const fs::path& place,
                    [[maybe_unused]] const std::string& source, [[maybe_unused]] bool folder) {
#if defined(_WIN32)
    std::error_code ignored;
    if (folder) fs::permissions(made, fs::perms::all, fs::perm_options::replace, ignored);
#else
    struct stat own{};
    struct stat at{};
    struct stat model{};
    if (::stat(made.c_str(), &own) != 0) return;  // it stays private
    // What an entry made new gets: a copy is no more open than that, whatever its project allows.
    const mode_t mask = ::umask(0);
    ::umask(mask);
    const mode_t usual = (folder ? 0777 : 0666) & ~mask;
    mode_t mode = usual;
    gid_t group = own.st_gid;
    if (!source.empty() && ::stat(source.c_str(), &model) == 0 &&
        (S_ISDIR(model.st_mode) || (!folder && S_ISREG(model.st_mode)))) {
        mode = folder ? (model.st_mode & (07000 | usual)) | S_IRWXU : (model.st_mode & usual) | S_IRUSR | S_IWUSR;
        group = model.st_gid;
    }
    // A folder that hands its own group on (set-group-ID) decides the group.
    if (::stat(place.c_str(), &at) == 0 && (at.st_mode & S_ISGID) != 0) {
        group = at.st_gid;
        if (folder) mode |= S_ISGID;
    }
    give_access(made, mode, group);
#endif
}

// An archive that replaces one keeps that one's permissions and group; at a new name it takes those of `source`.
void set_archive_access(const fs::path& staged, const fs::path& target, const std::string& source,
                        [[maybe_unused]] bool replace) {
#if !defined(_WIN32)
    struct stat earlier{};
    if (replace && ::stat(target.c_str(), &earlier) == 0 && S_ISREG(earlier.st_mode)) {
        give_access(staged, earlier.st_mode & 07777, earlier.st_gid);
        return;
    }
#endif
    set_new_access(staged, target.parent_path(), source, false);
}

// A disk may keep a file's new name before its bytes: a power cut then leaves an empty archive
// where the earlier one was. So the draft is on the disk before it gets its name, and a disk that
// refuses it leaves the earlier archive in place.
void flush_draft(const fs::path& staged, const std::string& archive) {
    try {
        crysta::output::flush_to_disk(staged);
    } catch (const std::runtime_error&) {
        std::error_code ignored;
        fs::remove(staged, ignored);
        throw IoError("cannot write " + archive + ": the disk did not take the whole file");
    }
}

// Puts the new name on the disk too. A drive that cannot (some network drives) still holds a whole
// archive, the earlier one or this one, so its refusal is not a failed save.
void flush_name(const fs::path& target) {
    try {
        crysta::output::flush_to_disk(target.parent_path());
    } catch (const std::runtime_error&) {  // NOLINT(bugprone-empty-catch)
    }
}
}  // namespace

namespace {
std::string computer_name();

// What a draft of a save over the archive `target` holds in its file `mark`, on this computer.
std::string draft_mark(const fs::path& target) {
    return "edi draft of " + target.filename().string() + " " + computer_name() + "\n";
}

// The private folder a save of a project into its own archive writes its draft in. The lock comes before the mark, so
// a marked folder whose lock is free belongs to a save that was stopped.
struct DraftFolder {
    fs::path path;
    detail::LockHandle lock = detail::kNoLock;
    explicit DraftFolder(const fs::path& target) : path(detail::fresh_archive_directory_at("publish", target.parent_path().string())) {}
    DraftFolder(const DraftFolder&) = delete;
    DraftFolder& operator=(const DraftFolder&) = delete;
    ~DraftFolder() {
        if (lock != detail::kNoLock) detail::drop_lock(lock);
        try {
            remove_archive_directory(path.string());
        } catch (...) {  // NOLINT(bugprone-empty-catch): the next save removes a marked one
        }
    }
    void mark(const fs::path& target) {
        lock = detail::take_lock(path / "lock");
        if (lock != detail::kNoLock) std::ofstream(path / "mark", std::ios::binary) << draft_mark(target);
    }
};

// Removes what stopped saves over the archive `target` left beside it, once a later save is in place. A folder that
// holds anything but a draft's own files stays.
void remove_stopped_drafts(const fs::path& target) try {
    const std::regex own_name(R"(publish-\d+-\d+-\d+)");  // fresh_archive_directory_at's
    std::error_code error;
    std::vector<fs::path> drafts;
    for (fs::directory_iterator it(target.parent_path(), error), end; !error && it != end; it.increment(error))
        if (std::regex_match(it->path().filename().string(), own_name) &&
            fs::is_directory(fs::symlink_status(it->path(), error)) &&
            fs::is_regular_file(fs::symlink_status(it->path() / "mark", error)) &&
            detail::whole_file(it->path() / "mark") == draft_mark(target))
            drafts.push_back(it->path());
    for (const fs::path& draft : drafts) {
        const auto own = [](const fs::directory_entry& entry) {
            const fs::path name = entry.path().filename();
            return name == "archive" || name == "lock" || name == "mark";
        };
        if (!std::all_of(fs::directory_iterator(draft), fs::directory_iterator(), own)) continue;
        const detail::LockHandle held = detail::take_lock(draft / "lock");
        if (held == detail::kNoLock) continue;  // that save is still at work
        detail::drop_lock(held);
        for (const char* file : {"archive", "lock", "mark"}) fs::remove(draft / file, error);
        fs::remove(draft, error);
    }
} catch (const std::exception&) {  // NOLINT(bugprone-empty-catch): the save is done; the next one looks again
}
}  // namespace

// `source`: the project's own folder or archive, whose permissions an archive at a new name takes (ADR-0137).
// `seen`: the file to replace as the user confirmed it; one that differs right before the rename stays. It keeps the
// name `kept`, made before that look: the file looked at is the one that stays.
// What was written, read before anyone else can reach it, for a fresh archive and one over `seen`.
static std::shared_ptr<const ProjectFiles> write_project_archive_impl(const std::string& directory, const std::string& archive,bool replace,
                                       const Project* project = nullptr, const std::string& source = {},
                                       const ProjectFiles* seen = nullptr, const std::string& kept = {}) {
    const fs::path folder = fs::weakly_canonical(fs::path(directory));
    const fs::path requested=fs::path(archive);
    const fs::path target=replace?fs::weakly_canonical(requested)
                                 :made_parent(fs::absolute(requested).parent_path())/requested.filename();
    const auto [inner, outer] =
        std::mismatch(folder.begin(), folder.end(), target.begin(), target.end());
    if (inner == folder.end()) {
        throw IoError("cannot write the archive " + archive +
                      " inside the project folder it archives");
    }
    const bool h5 = h5_name(target);
    // ADR-0137: the members are read under the project's lock, after any write left part way is settled, so the
    // archive holds one state of the folder.
    const std::shared_ptr<void> project_lock = lock_project(directory);
    recover_project_writes(directory);
    recover_scan_publication(directory);  // a stopped results publication too, so the archive holds whole results
    const std::vector<std::string> members = project_archive_members(directory);
    std::map<std::string, std::string> held;
    if (project != nullptr) {
        for (const auto& experiment : project->experiments) {
            if (experiment->data_digest.empty() || experiment->data_path.empty() || !experiment->collection_id.empty())
                continue;
            held.emplace(fs::path(linked_data_file(*project, experiment->data_path)).lexically_normal().string(),
                         experiment->data_digest);
        }
    }
    const auto links =
        relinked_members(fs::path(directory), members, directory, target.string(), LinkRule::write, held);
    const std::string bytes = h5 ? std::string() : marked_zip(project_archive_bytes(directory, links));
    // Every save writes its draft in a folder of its own beside the archive (ADR-0137): a draft two saves of the
    // same archive shared could be renamed into place while the other still writes it. Replacing or fresh, only
    // the last rename differs.
    DraftFolder own_draft(target);
    const fs::path& private_root = own_draft.path;
    std::error_code status;
    // The draft of a new archive, or of one in another's place, can be the only copy of its project: it is not marked.
    if (replace && seen == nullptr && fs::is_regular_file(target, status)) own_draft.mark(target);
    const fs::path staged = private_root / "archive";
    if (h5) {
        // The same members a .zip holds, each a dataset of the HDF5 project.
        try {
            nexus::write_project_h5(directory, members, staged.string(), links);
        } catch (const std::invalid_argument& error) {
            std::error_code ignored;
            fs::remove(staged, ignored);
            // The user knows the archive by its own name, not by its draft's.
            std::string text = error.what();
            const std::string draft = staged.string();
            for (std::size_t at = text.find(draft); at != std::string::npos; at = text.find(draft, at + archive.size()))
                text.replace(at, draft.size(), archive);
            throw IoError(text);
        }
    } else {
        std::ofstream stream(staged, std::ios::binary | std::ios::trunc);
        const bool written = stream && stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size())) &&
                             stream.flush();
        stream.close();  // closing reports a failed final write; the destructor would drop it
        if (!written || stream.fail()) {
            std::error_code ignored;
            fs::remove(staged, ignored);
            throw IoError("cannot write " + archive);
        }
    }
    // Nobody else reaches the draft in its private folder, so its permissions are set before it gets its name.
    set_archive_access(staged, target, source, replace);
    flush_draft(staged, archive);
    std::shared_ptr<ProjectFiles> written;
    if (!replace || seen != nullptr) {
        written = std::make_shared<ProjectFiles>(*read_project_files(staged.string()));
        written->place = fs::weakly_canonical(target).string();
        written->digests = {{target.filename().string(), written->digests.at(staged.filename().string())}};
        written->members = members;
    }
    if (!replace) {
        detail::publish_fresh_project_path(staged.string(), target.string());
        flush_name(target);
        return written;
    }
    std::shared_ptr<void> archive_lock;
    std::error_code error;
    if (seen != nullptr) {
        archive_lock = lock_project(target.string());
        fs::create_hard_link(target, kept, error);
        if (const fs::path copied = private_root / "earlier";
            error && error != std::errc::file_exists && fs::copy_file(target, copied, error)) {
            flush_draft(copied, archive);
            detail::publish_fresh_project_path(copied.string(), kept);
        }
        if (error == std::errc::no_such_file_or_directory)
            throw detail::NameTakenError(archive + " is gone after it was chosen to be replaced");
        if (error) throw IoError("cannot keep the earlier " + archive + " as " + kept + ": nothing was replaced");
        flush_name(kept);
        if (target.string() != seen->place || !fs::is_regular_file(fs::symlink_status(requested)) ||
            stopped_save_beside(target.string(), true) ||
            read_project_files(target.string())->digests != seen->digests) {
            fs::remove(kept, error);
            throw detail::NameTakenError(archive + " changed after it was chosen to be replaced");
        }
    }
    fs::rename(staged, target, error);
    if (error) {
        // A network drive can report a failure after it replaced the file, so the second name stays.
        fs::remove(staged, error);
        throw IoError(seen == nullptr ? "cannot write " + archive
                                      : "edi could not check whether the new " + archive +
                                            " was written. The earlier file is kept as " + kept + ".");
    }
    flush_name(target);
    remove_stopped_drafts(target);
    return written;
}

void write_project_archive(const std::string& directory,const std::string& archive) {
    write_project_archive_impl(directory,archive,true);
}
void detail::write_project_archive_fresh(const std::string& directory,const std::string& archive) {
    write_project_archive_impl(directory,archive,false);
}
void write_project_archive(const std::string& directory, const std::string& archive, const Project& project) {
    write_project_archive_impl(directory, archive, true, &project);
}
std::shared_ptr<const ProjectFiles> detail::write_project_archive_fresh(const std::string& directory, const std::string& archive,
                                                                       const Project& project, const std::string& source) {
    return write_project_archive_impl(directory, archive, false, &project, source);
}
std::shared_ptr<const ProjectFiles> detail::write_project_archive_over(const std::string& directory, const std::string& archive,
                                                                      const Project& project, const ProjectFiles& seen,
                                                                      const std::string& kept) {
    return write_project_archive_impl(directory, archive, true, &project, {}, &seen, kept);
}

namespace {
// Writes one member's bytes to a new file at `path`, checking the open, the write, the flush and the close.
void write_member(const fs::path& path, const void* data, std::size_t size, const char* name) {
#if defined(_WIN32)
    std::FILE* out = nullptr;
    if (_wfopen_s(&out, path.c_str(), L"wbx") != 0) out = nullptr;
#else
    std::FILE* out = std::fopen(path.c_str(), "wbx");  // a new file only: a repeated member refuses
#endif
    if (out == nullptr) throw IoError(std::string("cannot unpack ") + name);
    const bool written = size == 0 || std::fwrite(data, 1, size, out) == size;
    const bool flushed = std::fflush(out) == 0;
    if (std::fclose(out) != 0 || !written || !flushed) throw IoError(std::string("cannot unpack ") + name);
}

// Each missing folder of `path` under `root` is made owner-only in one step; the caller that publishes the tree gives
// it its final permissions. An existing entry must be a real folder.
void make_member_folders(const fs::path& root, const fs::path& path, const char* name) {
    std::error_code error;
    fs::path made;
    for (const fs::path& part : path.lexically_relative(root)) {
        made /= part;
        const fs::path at = root / made;
        if (fs::is_directory(fs::symlink_status(at, error))) continue;
#if defined(_WIN32)
        if (!fs::create_directory(at, error) || error) throw IoError(std::string("cannot unpack ") + name);
#else
        if (::mkdir(at.c_str(), S_IRWXU) != 0) throw IoError(std::string("cannot unpack ") + name);
#endif
    }
}

// The project folder in an unpacked tree: `root` holding project.edi, or its one folder that does.
std::string unpacked_project_folder(const fs::path& root) {
    std::error_code error;
    if (fs::is_regular_file(root / "project.edi")) {
        return root.string();
    }
    std::vector<fs::path> folders;
    for (const fs::directory_entry& child : fs::directory_iterator(root, error)) {
        if (child.is_directory()) {
            folders.push_back(child.path());
        }
    }
    if (folders.size() == 1 && fs::is_regular_file(folders.front() / "project.edi")) {
        return folders.front().string();
    }
    throw IoError("the archive holds no project: no project.edi at its top or in its one folder");
}

// The project folder in `root`, once every member but the `hidden` ones is there; `on_warning` hears of those.
std::string opened_folder(const fs::path& root, const std::vector<std::string>& hidden, const WarningSink& on_warning) {
    std::string folder;
    try {
        folder = unpacked_project_folder(root);
    } catch (const IoError&) {
        for (const std::string& name : hidden) {
            const std::size_t cut = name.find('/');
            if (cut == std::string::npos || name.substr(cut) != "/project.edi") continue;
            throw IoError("the project in the archive is in the folder '" + shown_name(name.substr(0, cut)) +
                          "', and a folder whose name starts with '.' is not opened: rename it without the '.' and "
                          "make the archive again");
        }
        throw;
    }
    report_left_out(hidden, on_warning);
    return folder;
}

// `target` made as an empty folder to unpack into; refuses one that holds anything.
fs::path empty_unpack_root(const std::string& target) {
    const fs::path root(target);
    std::error_code error;
    if (fs::exists(root, error) && !fs::is_empty(root, error)) {
        throw IoError("cannot unpack into " + target + ": the folder is not empty");
    }
    fs::create_directories(root, error);
    if (error) {
        throw IoError("cannot create " + target + ": " + error.message());
    }
    return root;
}

void empty_folder(const fs::path& root) {
    std::error_code error;
    for (const fs::directory_entry& child : fs::directory_iterator(root, error)) {
        fs::remove_all(child.path(), error);
    }
}

// Writes every checked member that is not hidden under `root` and answers the project folder in it. Every directory,
// open, write, flush and close is checked; the first failure throws.
std::string unpack_members(Reader& reader, const std::vector<mz_zip_archive_file_stat>& entries, const fs::path& root,
                           const WarningSink& on_warning) {
    std::vector<std::string> hidden;
    const auto directory = [&](const fs::path& path, const char* name) { make_member_folders(root, path, name); };
    const mz_uint count = static_cast<mz_uint>(entries.size());
    for (mz_uint index = 0; index < count; ++index) {
        const mz_zip_archive_file_stat& entry = entries[index];
        if (system_member(entry.m_filename)) continue;
        if (hidden_member(entry.m_filename)) {
            if (!entry.m_is_directory) hidden.emplace_back(entry.m_filename);
            continue;
        }
        const fs::path path = root / fs::path(entry.m_filename);
        if (entry.m_is_directory) {
            directory(path, entry.m_filename);
            continue;
        }
        if (is_link(entry)) {
            continue;
        }
        // The reader's own status decides, never the declared size: an empty member still has its local header and
        // checksum read, and a damaged one fails.
        std::vector<char> data(static_cast<std::size_t>(entry.m_uncomp_size));
        char none = 0;
        if (!mz_zip_reader_extract_to_mem(&reader.zip, index, data.empty() ? &none : data.data(), data.size(), 0)) {
            throw IoError(std::string("cannot unpack ") + entry.m_filename);
        }
        directory(path.parent_path(), entry.m_filename);
        write_member(path, data.data(), data.size(), entry.m_filename);
    }
    return opened_folder(root, hidden, on_warning);
}

// An HDF5 project's members, each checked as a .zip's are before anything is written, then streamed to its file.
std::string unpack_h5_members(const std::string& path, const fs::path& root, const WarningSink& on_warning) {
    std::vector<std::string> hidden;
    std::FILE* out = nullptr;
    const auto release = [&out] {
        if (out != nullptr) std::fclose(out);
        out = nullptr;
    };
    try {
        nexus::read_project_h5(
            path,
            [&hidden](const std::vector<nexus::ProjectH5Member>& members) {
                if (members.empty()) throw IoError("the .h5 project holds no files");
                for (const nexus::ProjectH5Member& member : members) {
                    if (!admitted_member(member.name, NameRule::project))
                        throw IoError("the .h5 project names a member that is not a plain name inside its folder: " +
                                      shown_name(member.name));
                    if (hidden_member(member.name) && !system_member(member.name)) hidden.push_back(member.name);
                }
            },
            [&](const std::string& name, std::string_view chunk, bool last) {
                if (hidden_member(name) || system_member(name)) return;
                if (out == nullptr) {
                    const fs::path file = root / fs::path(name);
                    make_member_folders(root, file.parent_path(), name.c_str());
#if defined(_WIN32)
                    if (_wfopen_s(&out, file.c_str(), L"wbx") != 0) out = nullptr;
#else
                    out = std::fopen(file.c_str(), "wbx");  // a new file only
#endif
                    if (out == nullptr) throw IoError("cannot unpack " + name);
                }
                if (!chunk.empty() && std::fwrite(chunk.data(), 1, chunk.size(), out) != chunk.size())
                    throw IoError("cannot unpack " + name);
                if (last) {
                    const bool flushed = std::fflush(out) == 0;
                    const bool closed = std::fclose(out) == 0;
                    out = nullptr;
                    if (!flushed || !closed) throw IoError("cannot unpack " + name);
                }
            });
    } catch (const std::invalid_argument& error) {
        release();
        throw IoError(error.what());
    } catch (...) {
        release();
        throw;
    }
    return opened_folder(root, hidden, on_warning);
}
}  // namespace

std::string unpack_project_archive(std::string_view bytes, const std::string& target, NameRule rule,
                                   const WarningSink& on_warning) {
    Reader reader;
    if (bytes.empty() || !mz_zip_reader_init_mem(&reader.zip, bytes.data(), bytes.size(), 0)) {
        throw IoError("the file is not a .zip archive");
    }
    reader.open = true;
    // The end record's last two bytes give the length of the comment after it, which miniz does not check. The record is
    // the one miniz took: the last with that mark and all its 22 bytes.
    const std::string_view end = bytes.substr(bytes.rfind("PK\x05\x06", bytes.size() - 22));
    if (end.size() - 22 < static_cast<unsigned char>(end[20]) + 256U * static_cast<unsigned char>(end[21]))
        throw IoError("the .zip archive is not complete");
    const mz_uint count = mz_zip_reader_get_num_files(&reader.zip);
    if (count == 0) {
        throw IoError("the .zip archive is empty");
    }
    std::vector<mz_zip_archive_file_stat> entries(count);
    for (mz_uint index = 0; index < count; ++index) {
        if (!mz_zip_reader_file_stat(&reader.zip, index, &entries[index])) {
            throw IoError("the .zip archive is damaged");
        }
        if (!admitted_member(entries[index].m_filename, rule)) {
            throw IoError(std::string("the archive names a member that is not a plain name inside its folder: ") +
                          shown_name(entries[index].m_filename));
        }
        if (!entries[index].m_is_supported) {
            throw IoError(
                std::string(
                    "the archive's member cannot be read (encrypted or an unknown method): ") +
                entries[index].m_filename);
        }
    }
    const fs::path root = empty_unpack_root(target);
    // On any failure the folder is emptied again, so a half-unpacked project is never left to be opened.
    try {
        return unpack_members(reader, entries, root, on_warning);
    } catch (...) {
        empty_folder(root);
        throw;
    }
}

bool is_project_archive(const std::string& path) {
    std::string extension = fs::path(path).extension().string();
    extension = ascii_lower(std::move(extension));
    std::error_code error;
    return (extension == ".zip" || extension == ".h5") && fs::is_regular_file(fs::path(path), error);
}

namespace {
std::string unpack_project_members(const std::string& path, const std::string& target, const WarningSink& on_warning) {
    if (h5_name(path)) {
        // The HDF5 project's members, through the archive's own checks: the same names admitted, the same folder
        // left, or nothing. Each is streamed to its file, never held whole.
        const fs::path root = empty_unpack_root(target);
        try {
            return unpack_h5_members(path, root, on_warning);
        } catch (...) {
            empty_folder(root);
            throw;
        }
    }
    std::optional<std::string> bytes = detail::whole_file(path);
    if (!bytes) throw IoError("cannot read " + path);
    return unpack_project_archive(std::move(*bytes), target, NameRule::project, on_warning);
}

void remember_files_beside(const fs::path& root, const fs::path& folder);
}  // namespace

void relink_project_folder(const std::string& folder, const std::string& from) {
    // Only these files hold links. The others stay in the folder, so their names need not suit an archive.
    std::vector<std::string> members;
    std::error_code error;
    for (fs::recursive_directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        const fs::path relative = it->path().lexically_relative(folder);
        std::error_code status;
        if (excluded(relative)) {
            if (it->is_directory(status)) it.disable_recursion_pending();
        } else if (it->is_regular_file(status) &&
                   (relative.extension() == ".edi" || relative.parent_path() == "analysis")) {
            members.push_back(relative.generic_string());
        }
    }
    if (error) throw IoError("cannot list " + folder + ": " + error.message());
    for (const auto& [name, text] :
         relinked_members(fs::path(folder), members, from, folder, LinkRule::move)) {
        const fs::path file = fs::path(folder) / fs::path(name);
        fs::remove(file);
        write_member(file, text.data(), text.size(), name.c_str());
    }
}

std::vector<std::string> move_scan_results(const std::string& folder, const std::string& data) {
    std::vector<std::string> changed;
    for (const char* file : crysta::kScanRowFiles) {
        const std::string name = std::string("analysis/") + file;
        const fs::path path = fs::path(folder) / name;
        std::error_code error;
        if (!fs::is_regular_file(path, error)) continue;
        const std::string text = read_bytes(path);
        const std::string rows = rows_naming(text, data);
        if (rows == text) continue;
        crysta::output::replace_file(folder, path.string(), rows);
        changed.push_back(name);
    }
    return changed;
}

std::string unpack_project_file(const std::string& path, const std::string& target, const WarningSink& on_warning) {
    const std::string folder = unpack_project_members(path, target, on_warning);
    remember_files_beside(target, folder);
    const LinkRule rule = links_marked(path) ? LinkRule::open : LinkRule::open_old;
    for (const auto& [name, text] : relinked_members(fs::path(folder), project_archive_members(folder), path, folder, rule)) {
        const fs::path file = fs::path(folder) / fs::path(name);
        fs::remove(file);
        write_member(file, text.data(), text.size(), name.c_str());
    }
    return folder;
}

namespace {

fs::path temporary_base() {
    std::error_code error;
    return fs::temp_directory_path(error) / "edi-archives";
}

// Where opened archives are unpacked: the user's state folder, which stays while a project is open however long. A
// temporary folder is cleaned by the system after some days, and a cache whenever it likes. Empty where there is none.
fs::path own_base() {
    if (const std::string chosen = detail::environment("EDI_WORK_DIR"); !chosen.empty()) return fs::absolute(chosen);
#if defined(__EMSCRIPTEN__)
    return {};
#else
    fs::path base;
#if defined(_WIN32)
    base = detail::environment("LOCALAPPDATA");
#elif defined(__APPLE__)
    base = fs::path(detail::environment("HOME")) / "Library" / "Application Support";
#else
    base = detail::environment("XDG_STATE_HOME");
    if (!base.is_absolute()) base = fs::path(detail::environment("HOME")) / ".local" / "state";
#endif
    return base.is_absolute() ? base / "EasyDiffraction" / "EasyDiffraction" / "projects" : fs::path();
#endif
}

// This computer's folder there: a home folder can be shared by several, and a process id tells of one alone.
std::string computer_name() {
#if defined(_WIN32)
    std::string name = detail::environment("COMPUTERNAME");
#else
    std::string name(256, '\0');
    if (::gethostname(name.data(), name.size() - 1) != 0) name.assign(1, '\0');
    name.resize(name.find('\0'));
#endif
    std::string plain = "on-";
    for (const char c : name) plain += std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '-' ? c : '_';
    return plain;
}

long this_process() {
#if defined(_WIN32)
    return static_cast<long>(_getpid());
#else
    return static_cast<long>(getpid());
#endif
}

// The directories this process made, removed when it ends normally.
struct Made {
    std::mutex mutex;
    std::vector<fs::path> paths;
    // The files an archive unpacked into one of them held beside its project's folder.
    std::map<fs::path, std::vector<std::string>> beside;
    std::map<fs::path, std::vector<std::string>> results;  // the scan results edi read or wrote in them last
    std::map<fs::path, std::map<std::string, std::string>> scan_folders;  // archived_scan_folder, by the declared one
    std::map<fs::path, detail::LockHandle> locks;

    // One that could not be removed whole keeps its lock file, so a later start removes the rest.
    void remove(const fs::path& path) {
        std::error_code ignored;
        fs::remove_all(path, ignored);
        const auto held = locks.find(path);
        if (held == locks.end()) return;
        detail::drop_lock(held->second);
        locks.erase(held);
        if (!fs::exists(path, ignored)) fs::remove(path.string() + ".lock", ignored);
    }
    Made() = default;
    Made(const Made&) = delete;
    Made& operator=(const Made&) = delete;
    Made(Made&&) = delete;
    Made& operator=(Made&&) = delete;
    ~Made() {
        for (const fs::path& path : paths) remove(path);
    }
};

auto recorded_root(std::vector<fs::path>& paths,const fs::path& given) {
    auto found=paths.end();
    for(auto at=paths.begin();at!=paths.end();++at) {
        const auto [inner,outer]=std::mismatch(at->begin(),at->end(),given.begin(),given.end());
        if(inner==at->end() && (found==paths.end() || std::distance(at->begin(),at->end())>std::distance(found->begin(),found->end())))found=at;
    }
    return found;
}

Made& made() {
    static Made directories;
    return directories;
}

// Names for a message: the first three, and how many more there are.
std::string first_names(const std::vector<std::string>& names) {
    constexpr std::size_t kNamed = 3;
    std::string text;
    for (std::size_t index = 0; index < std::min(names.size(), kNamed); ++index) {
        text += (index == 0 ? "" : ", ") + names[index];
    }
    if (names.size() > kNamed) text += " and " + std::to_string(names.size() - kNamed) + " more";
    return text;
}

// Only files can lie there: an archive with a second folder at its top is refused.
void remember_files_beside(const fs::path& root, const fs::path& folder) {
    if (folder == root) return;
    std::vector<std::string> names;
    for (const fs::directory_entry& entry : fs::directory_iterator(root)) {
        std::string name = entry.path().filename().string();
        if (entry.is_regular_file() && !system_file(name)) names.push_back(std::move(name));
    }
    if (names.empty()) return;
    std::sort(names.begin(), names.end());
    const std::lock_guard lock(made().mutex);
    made().beside[root.lexically_normal()] = std::move(names);
}

}  // namespace

std::string files_beside_project(const std::string& folder) {
    const std::lock_guard lock(made().mutex);
    const auto root = recorded_root(made().paths, fs::path(folder).lexically_normal());
    if (root == made().paths.end()) return {};
    const auto found = made().beside.find(*root);
    return found == made().beside.end() ? std::string{} : first_names(found->second);
}

// The names in a .zip's list of members.
static std::vector<std::string> zip_members(Reader& reader) {
    std::vector<std::string> names;
    for (mz_uint index = 0; index < mz_zip_reader_get_num_files(&reader.zip); ++index) {
        mz_zip_archive_file_stat entry{};
        if (!mz_zip_reader_file_stat(&reader.zip, index, &entry)) return {};
        names.emplace_back(entry.m_filename);
    }
    return names;
}

// The names in the list of the archive at `path`, read without its files; none for a file of another kind. IoError when
// the list cannot be read.
static std::vector<std::string> archive_names(const std::string& path) {
    std::vector<std::string> names;
    try {
        if (h5_name(path)) {
            nexus::read_project_h5(
                path,
                [&names](const std::vector<nexus::ProjectH5Member>& members) {
                    for (const nexus::ProjectH5Member& member : members) names.push_back(member.name);
                    throw std::invalid_argument("listed");  // the list is all that is asked for
                },
                {});
        } else {
            // Only the list at the end is read, and miniz gets no memory for one of more than 64 MiB.
            std::ifstream in(path, std::ios::binary);
            Reader reader;
            reader.zip.m_pIO_opaque = &in;
            reader.zip.m_pRead = [](void* file, mz_uint64 at, void* to, std::size_t size) -> std::size_t {
                auto& from = *static_cast<std::ifstream*>(file);
                from.seekg(static_cast<std::streamoff>(at)).read(static_cast<char*>(to), static_cast<std::streamsize>(size));
                return from ? size : 0;
            };
            reader.zip.m_pRealloc = [](void*, void* had, std::size_t items, std::size_t size) {
                return items * size > (std::size_t{64} << 20U) ? nullptr : std::realloc(had, items * size);
            };
            reader.open = mz_zip_reader_init(&reader.zip, fs::file_size(path), 0) != 0;
            if (reader.open) names = zip_members(reader);
            else if (!in || mz_zip_get_last_error(&reader.zip) == MZ_ZIP_ALLOC_FAILED) throw IoError("cannot read the list of " + path);
        }
    } catch (const IoError&) {
        throw;
    } catch (const nexus::UnreadableHdf5&) {
        std::ifstream in(path, std::ios::binary);
        std::string start(4, '\0');
        // A damaged HDF5 file may be a project.
        if (!in.is_open() || (in.read(start.data(), 4) && start == "\x89HDF")) throw IoError("cannot read the list of " + path);
    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch): a file that cannot be read has no names
    }
    std::erase_if(names, [](const std::string& name) { return system_member(name); });
    return names;
}

std::vector<std::string> project_members_in(const std::string& path) {
    std::vector<std::string> names;
    try {
        names = archive_names(path);
    } catch (const IoError&) {  // NOLINT(bugprone-empty-catch): it was read or written whole just now
    }
    std::string top;
    for (const std::string& name : names) {
        if (name == "project.edi") {
            top.clear();
            break;
        }
        if (const std::size_t cut = name.find('/'); cut != std::string::npos && name.substr(cut) == "/project.edi")
            top = name.substr(0, cut + 1);
    }
    std::vector<std::string> members;
    for (const std::string& name : names)
        if (name.starts_with(top) && !name.ends_with('/')) members.push_back(name.substr(top.size()));
    return members;
}

bool holds_project(const std::string& path) {
    const std::vector<std::string> names = archive_names(path);
    if (names.empty()) return false;
    if (std::ranges::find(names, "project.edi") != names.end()) return true;
    const std::string folder = names.front().substr(0, names.front().find('/')) + '/';
    return std::ranges::find(names, folder + "project.edi") != names.end() &&
           std::ranges::all_of(names, [&folder](const std::string& name) { return name.starts_with(folder); });
}

std::string files_beside_project_in(std::string_view zip) {
    Reader reader;
    if (zip.empty() || !mz_zip_reader_init_mem(&reader.zip, zip.data(), zip.size(), 0)) return {};
    reader.open = true;
    bool in_folder = false;
    std::vector<std::string> names;
    for (std::string& name : zip_members(reader)) {
        if (name == "project.edi") return {};
        const std::size_t cut = name.find('/');
        if (cut != std::string::npos) in_folder = in_folder || name.substr(cut) == "/project.edi";
        else if (!system_file(name)) names.push_back(std::move(name));
    }
    std::sort(names.begin(), names.end());
    return in_folder ? first_names(names) : std::string{};
}

void drop_files_beside_project(const std::string& folder) {
    const std::lock_guard lock(made().mutex);
    const auto root = recorded_root(made().paths, fs::path(folder).lexically_normal());
    if (root != made().paths.end()) made().beside.erase(*root);
}

namespace {

// What the lock file of the work folder `path` holds: nothing else is ever removed as a leftover.
std::string work_folder_mark(const fs::path& path) { return "edi work folder " + path.filename().string() + "\n"; }

// A directory in `base`, with a lock beside it that this process holds as long as it uses the directory.
std::string locked_directory(const std::string& kind, const fs::path& base) {
    static std::once_flag cleaned;
    std::call_once(cleaned, remove_stale_archive_directories);
    std::string path = detail::fresh_archive_directory_at(kind, base.string());
    std::ofstream(path + ".lock", std::ios::binary) << work_folder_mark(path);
    const detail::LockHandle held = detail::take_lock(path + ".lock");
    if (held == detail::kNoLock) {  // never to be taken for one a crash left
        std::error_code ignored;
        fs::remove(path + ".lock", ignored);
        return path;
    }
    const std::lock_guard lock(made().mutex);
    made().locks[path] = held;
    return path;
}

// Where an opened archive's project is worked on: the user's own folder, or the temporary one.
std::string fresh_working_directory(const std::string& kind) {
    try {
        if (const fs::path own = own_base(); !own.empty()) return locked_directory(kind, own / computer_name());
    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch): the temporary folder is left
    }
    return fresh_archive_directory(kind);
}

}  // namespace

ScanResultFiles scan_result_files(const std::string& folder) {
    ScanResultFiles files;
    for (const char* file : crysta::kScanRowFiles) {
        std::error_code error;
        std::string name = std::string("analysis/") + file;
        if (const fs::file_time_type time = fs::last_write_time(fs::path(folder) / name, error); !error) files.emplace(std::move(name), time);
    }
    return files;
}

std::string archived_scan_folder(const Project& project, const std::vector<std::string>& members) {
    const std::string& folder = link_folder(project);
    const std::string& declared = project.sequential_fit.data_dir;
    if (folder.empty() || declared.empty()) return {};
    const std::lock_guard lock(made().mutex);
    const auto root = recorded_root(made().paths, fs::path(folder).lexically_normal());
    std::map<std::string, std::string> none;
    std::map<std::string, std::string>& known = root == made().paths.end() ? none : made().scan_folders[*root];
    if (const auto found = known.find(declared); found != known.end()) return found->second;
    const std::string file = linked_data_file(folder, declared);
    std::error_code error;
    const fs::path real = fs::weakly_canonical(file, error);
    std::string name = (real.lexically_relative(fs::weakly_canonical(folder, error)) / "").generic_string();
    if (name == "./") name.clear();
    if (!fs::is_directory(file, error)) return name;
    std::string seen = "/";  // the last member's folder; members of one folder follow each other
    for (const std::string& member : members) {
        const std::string in = member.substr(0, member.rfind('/') + 1);
        if (in == seen) continue;
        seen = in;
        if (!fs::equivalent(fs::path(folder) / fs::path(in), file, error)) continue;
        name = in;
        break;
    }
    known[declared] = name;
    return name;
}

std::string unpack_project_to_open(const std::string& path, const WarningSink& on_warning) {
    std::string made = fresh_working_directory("open");
    for (bool again = true;; again = false) {
        try {
            std::string folder = unpack_project_file(path, made, on_warning);
            note_scan_results(folder);
            return folder;
        } catch (const IoError&) {
            remove_archive_directory(made);
            if (!again) throw;
        }
        made = fresh_archive_directory("open");  // the user's own folder may be full
    }
}

std::string keep_working_folder(Project& project, const std::string& folder) {
    const fs::path from = fs::path(folder).lexically_normal();
    const auto stays = [&](const std::string& declared) {
        if (declared.empty() || fs::path(declared).is_absolute()) return false;
        const fs::path file = fs::path(linked_data_file(folder, declared)).lexically_normal();
        return std::mismatch(from.begin(), from.end(), file.begin(), file.end()).first != from.end();
    };
    bool linked = stays(project.sequential_fit.data_dir);
    for (const auto& experiment : project.experiments) linked = linked || stays(experiment->data_path);
    std::string kept = folder;
    std::string root;
    try {
        if (!linked) {
            root = fresh_working_directory("saved");
            const fs::path to = fs::path(root) / from.filename();
            std::error_code error;
            fs::rename(from, to, error);
            if (error) fs::copy(from, to, fs::copy_options::recursive);  // another drive
            kept = to.string();
        }
    } catch (const std::exception&) {
        if (!root.empty()) remove_archive_directory(root);
    }
    if (kept != folder) {
        for (std::string* path : {&project.path, &project.metadata.path, &project.scan_data_root})
            if (*path == folder) *path = kept;
        remove_archive_directory(folder);
    }
    note_scan_results(kept);
    (void)archived_scan_folder(project, {});  // the archive was written from this disk
    return kept;
}

void note_scan_results(const std::string& folder, const std::vector<std::string>& lost) {
    std::vector<std::string> names = lost;
    for (const auto& [name, time] : scan_result_files(folder))
        if (std::ranges::find(names, name) == names.end()) names.push_back(name);
    const std::lock_guard lock(made().mutex);
    const auto root = recorded_root(made().paths, fs::path(folder).lexically_normal());
    if (root != made().paths.end()) made().results[*root] = std::move(names);
}

std::vector<std::string> lost_scan_results(const std::string& folder) {
    std::vector<std::string> names;
    {
        const std::lock_guard lock(made().mutex);
        const auto root = recorded_root(made().paths, fs::path(folder).lexically_normal());
        if (root == made().paths.end()) return {};
        if (const auto found = made().results.find(*root); found != made().results.end()) names = found->second;
    }
    for (const auto& [name, time] : scan_result_files(folder)) std::erase(names, name);
    return names;
}

bool in_archive_directories(const std::string& path) {
    std::error_code error;
    const fs::path given = fs::weakly_canonical(fs::path(path), error);
    return std::ranges::any_of(std::array{own_base(), temporary_base()}, [&](const fs::path& base) {
        const fs::path real = fs::weakly_canonical(base, error);
        return !real.empty() && std::mismatch(real.begin(), real.end(), given.begin(), given.end()).first == real.end();
    });
}

std::string fresh_archive_directory(const std::string& kind) {
    return locked_directory(kind, temporary_base());
}
std::string detail::fresh_archive_directory_at(const std::string& kind,const std::string& parent) {
    static std::atomic<unsigned> counter{0};
    std::error_code error;
    std::random_device seed;
    // A bare file name such as `-o x.zip` has an empty parent: that is the working folder.
    const fs::path at = parent.empty() ? fs::path(".") : fs::path(parent);
    // The parent is made and resolved again on every attempt: another writer may remove a parent it made meanwhile.
    for (int attempt = 0; attempt < 100; ++attempt) {
        fs::create_directories(at, error);
        const fs::path base = fs::canonical(at, error);
        if (error) continue;
        const fs::path path =
            base / (kind + "-" + std::to_string(this_process()) + "-" + std::to_string(seed()) +
                    "-" + std::to_string(counter.fetch_add(1)));
        if (fs::create_directory(path, error) && !error) {
            fs::permissions(path,fs::perms::owner_all,fs::perm_options::replace,error);
            if(error){std::error_code ignored;fs::remove(path,ignored);throw IoError("cannot protect the native staging directory");}
            try {
                const std::lock_guard lock(made().mutex);
                made().paths.push_back(path);
            }catch(...) {std::error_code ignored;fs::remove(path,ignored);throw;}
            return path.string();
        }
    }
    throw IoError("cannot create a temporary directory for an archive");
}

namespace detail {
namespace {
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
struct Descriptor {
    int fd;
    explicit Descriptor(int opened) : fd(opened) {}
    Descriptor(const Descriptor&) = delete;
    Descriptor& operator=(const Descriptor&) = delete;
    ~Descriptor() {
        if (fd >= 0) ::close(fd);
    }
};
// A finished file's new name on a drive with neither a rename that refuses an existing one nor hard links (ADR-0052):
// copied into a file made new there. False, with errno, when it cannot be made. Nothing there is replaced or removed.
bool copy_to_new_name(const fs::path& from, int parent, const fs::path& to) {
    const Descriptor in(::open(from.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC));
    if (in.fd < 0) return false;
    Descriptor out(::openat(parent, to.filename().c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600));
    if (out.fd < 0) return false;
    std::vector<char> bytes(std::size_t{1} << 20);
    ssize_t got = 0;
    bool whole = true;
    while (whole && (got = ::read(in.fd, bytes.data(), bytes.size())) > 0)
        for (ssize_t done = 0, put = 0; whole && done < got; done += put) {
            put = ::write(out.fd, bytes.data() + done, static_cast<std::size_t>(got - done));
            whole = put > 0;
        }
    struct stat finished{};
    struct stat made{};
    struct stat named{};
    whole = whole && got == 0 && ::fstat(in.fd, &finished) == 0;
    if (whole) give_access(to, finished.st_mode & 07777, finished.st_gid, out.fd);
    whole = whole && ::fsync(out.fd) == 0 && ::fstat(out.fd, &made) == 0;
    // Somebody may have moved it, or its folder, and put another there meanwhile. Some shares make the file number from
    // the name, so the size and the time of the last change count too. The time only before the close, which may set it.
    const auto changed = [](const struct stat& file) {
#if defined(__APPLE__)
        return std::pair(file.st_mtimespec.tv_sec, file.st_mtimespec.tv_nsec);
#else
        return std::pair(file.st_mtim.tv_sec, file.st_mtim.tv_nsec);
#endif
    };
    const auto still_there = [&] {
        return ::lstat(to.c_str(), &named) == 0 && named.st_dev == made.st_dev && named.st_ino == made.st_ino &&
               named.st_size == finished.st_size;
    };
    whole = whole && still_there() && changed(named) == changed(made);
    if (::close(std::exchange(out.fd, -1)) != 0 || !whole || !still_there())
        throw IoError("The copy at " + to.string() + " could not be saved completely. Save under another name.");
    return true;
}
bool not_supported(int code) { return code == ENOTSUP || code == EOPNOTSUPP || code == ENOSYS; }
#endif
// The one move of a stage to its final name, refusing a name that exists.
void move_to_new_name([[maybe_unused]] const fs::path& from,[[maybe_unused]] const fs::path& to) {
#if defined(_WIN32)
    if(!::MoveFileW(from.c_str(),to.c_str())) {
        const DWORD code=::GetLastError();
        if(code==ERROR_ALREADY_EXISTS || code==ERROR_FILE_EXISTS)
            throw NameTakenError("cannot publish "+to.string()+" without replacing an existing entry");
        throw IoError("cannot publish "+to.string()+": "+std::system_category().message(static_cast<int>(code)));
    }
#elif !defined(__EMSCRIPTEN__)
    const Descriptor source(::open(from.parent_path().c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC));
    const Descriptor output(::open(to.parent_path().c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC));
    const bool open=source.fd>=0 && output.fd>=0;
    if(!open || atomic_publish(source.fd,from.filename().c_str(),output.fd,to.filename().c_str(),false)) {
        int code=errno;
        if(open && not_supported(code) && fs::is_regular_file(from)) {
            // Copied only when the hard link itself says so too.
            if(publish_by_link(source.fd,from.filename().c_str(),output.fd,to.filename().c_str())==0)return;
            if(not_supported(errno) && copy_to_new_name(from,output.fd,to))return;
            code=errno;
        }
        // The reason, so a folder made read-only is not reported as another writer.
        if(open && (code==EEXIST || code==ENOTEMPTY || code==ENOTDIR))
            throw NameTakenError("cannot publish "+to.string()+" without replacing an existing entry");
        if(open && (code==ENOTSUP || code==EOPNOTSUPP || code==ENOSYS))
            throw NoReplaceUnsupportedError("this drive cannot add a folder without the risk of replacing one; save as a .zip or .h5 file "
                                            "there, or to a folder on this computer");
        throw IoError("cannot publish "+to.string()+": "+std::generic_category().message(code));
    }
#else
    (void)from;(void)to;
    throw NoReplaceUnsupportedError("atomic folder publication is unavailable on this platform");
#endif
}
}  // namespace
void publish_fresh_project_path(const std::string& staged,const std::string& destination) {
    const fs::path from=fs::absolute(fs::path(staged)).lexically_normal();
    const auto owner=archive_directory_root(from.string());
    if(owner.empty() || from==fs::path(owner))throw IoError("fresh publication has no independent native staging owner");
    fs::path target=fs::absolute(fs::path(destination)).lexically_normal();
    while(target.filename().empty() && target.has_parent_path() && target.parent_path()!=target)target=target.parent_path();
    if(target.filename().empty() || target.filename()=="." || target.filename()=="..")throw IoError("invalid fresh project destination");
    const auto parent=made_parent(target.parent_path());
    target=parent/target.filename();
    std::error_code error;const auto status=fs::symlink_status(from,error);
    if(error || (!fs::is_regular_file(status) && !fs::is_directory(status)))throw IoError("native fresh staging entry is unavailable");
    if(stopped_save_beside(target.string()))throw NameTakenError("a stopped save keeps its project beside "+target.string());
    move_to_new_name(from,target);
}
void rename_directory_no_replace(const std::string& from_path,const std::string& to_path) {
    const fs::path from=fs::absolute(fs::path(from_path)).lexically_normal();
    const fs::path to=fs::absolute(fs::path(to_path)).lexically_normal();
    if(from.filename().empty() || to.filename().empty())throw IoError("invalid folder to publish");
    move_to_new_name(from,to);
}
void set_new_folder_access(const std::string& made, const std::string& source, const std::string& place) {
    set_new_access(fs::path(made), place.empty() ? fs::path(made).parent_path() : fs::path(place), source, true);
}
std::string own_project_folder(const Project& project) {
    const bool own = !project.path.empty() && project.archive.empty() && archive_directory_root(project.path).empty();
    return own ? project.path : std::string{};
}
std::string archive_directory_root(const std::string& path) {
    const fs::path given=fs::path(path).lexically_normal();
    const std::lock_guard lock(made().mutex);
    auto& paths=made().paths;
    const auto found=recorded_root(paths,given);
    return found==paths.end()?std::string{}:found->string();
}
} // namespace detail

void remove_archive_directory(const std::string& path) {
    const fs::path given=fs::path(path).lexically_normal();
    const std::lock_guard lock(made().mutex);
    auto& paths=made().paths;
    const auto found=recorded_root(paths,given);
    if(found!=paths.end()) {
        made().remove(*found);made().beside.erase(*found);made().results.erase(*found);made().scan_folders.erase(*found);paths.erase(found);
    }
}

// Whether `path`, a file or a folder with all in it, was written in the last 30 days, or cannot be told. Links are not
// followed.
static bool written_lately(const fs::path& path) {
    const auto since = fs::file_time_type::clock::now() - std::chrono::hours(24 * 30);
    std::error_code error;
    if (fs::last_write_time(path, error) > since || error) return true;
    if (!fs::is_directory(path, error)) return static_cast<bool>(error);
    for (fs::recursive_directory_iterator it(path, error), end; !error && it != end; it.increment(error))
        if (!it->is_symlink(error) && (fs::last_write_time(it->path(), error) > since || error)) return true;
    return static_cast<bool>(error);
}

static void remove_stale_in(const fs::path& base) {
    std::error_code error;
    if (!fs::is_directory(fs::symlink_status(base, error))) return;
    const std::regex own_name(R"([a-z0-9-]+-\d+-\d+-\d+\.lock)");  // fresh_archive_directory_at's
    std::vector<fs::path> locks;
    for (fs::directory_iterator it(base, error), end; !error && it != end; it.increment(error))
        if (std::regex_match(it->path().filename().string(), own_name) &&
            fs::is_regular_file(fs::symlink_status(it->path(), error)) &&
            detail::whole_file(it->path()) == work_folder_mark(fs::path(it->path()).replace_extension()))
            locks.push_back(it->path());
    for (const fs::path& lock : locks) {
        const fs::path folder = fs::path(lock).replace_extension();
        const detail::LockHandle held = detail::take_lock(lock);
        if (held == detail::kNoLock) continue;  // in use
        const fs::file_type there = fs::symlink_status(folder, error).type();
        const bool old = !written_lately(lock) &&
                         (there == fs::file_type::not_found || (there == fs::file_type::directory && !written_lately(folder)));
        if (old) fs::remove_all(folder, error);
        detail::drop_lock(held);
        if (old && !fs::exists(fs::symlink_status(folder, error))) fs::remove(lock, error);
    }
}

void remove_stale_archive_directories() {
    try {
        remove_stale_in(temporary_base());
        if (const fs::path own = own_base(); !own.empty()) remove_stale_in(own / computer_name());
    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch): what stays is asked about at the next start
    }
}

}  // namespace edi
