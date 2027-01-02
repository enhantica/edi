// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "edi/safe_names.hpp"

/// Linked measured data (ADR-0130): what a project saves about data it reads from the web instead of holding, the
/// digest of a source of several files, the shared cache every interface reads, and the block table that binds a
/// piecewise read to the saved identity. The core decides; an interface supplies the transport.
namespace edi {
struct ExperimentBase;
}

namespace edi::online {

/// The size of one piece of a file read by range: 4 MiB, the last piece shorter.
inline constexpr std::uint64_t block_size = 4194304;

/// A link to data on the web, as `_data_source` saves it. A link names one source, `url` or `collection_id`, never
/// both, and one content identity: `digest` is the lowercase SHA-256 of the file, or of the file list for a source
/// of several files (`file_list_digest`), with `bytes` the total size. `blocks_digest` binds a block table and is
/// present only when the link may be read in pieces; `member` is a dataset path inside an HDF5 file; `file_count`
/// is the number of files of a source of several files.
struct DataLink {
    std::string url;
    std::string collection_id;
    std::string digest;
    long long bytes = -1;
    std::string blocks_digest;
    std::string member;
    long long file_count = -1;

    bool empty() const noexcept { return url.empty() && collection_id.empty(); }
    /// A source of several files, linked by its file list.
    bool several() const noexcept { return file_count > 1; }
};

/// The link an experiment's `_data_source` saves, from its tags alone.
DataLink data_link(const ExperimentBase& experiment);

/// Forget every link of an experiment's data (new data replaced it): path, collection entry, URL and their identity.
void clear_data_link(ExperimentBase& experiment);

/// Whether `text` is a SHA-256 written as 64 hex digits, either case.
bool is_digest(std::string_view text);

/// Why `link` cannot be saved or used, naming the `_data_source` field, or empty when it is sound: both sources, a
/// digest that is not 64 hex digits, a negative size, a block-table digest without a source, a file count below 1.
std::string link_problem(const DataLink& link);

/// One file of a source of several files: its name (one plain segment) and the SHA-256 of its bytes.
struct ListedFile {
    std::string name;
    std::string sha256;
    long long bytes = -1;
};

/// Sort `files` the way crysta's folder scan sorts names, bytewise ascending, and refuse a duplicate or unsafe name.
void sort_file_list(std::vector<ListedFile>& files);

/// Refuse a list that is not in bytewise ascending order with unique, safe names and 64-hex digests, naming the first
/// offending file. An index entry and `build_collection.py check` require that order.
void check_file_list(const std::vector<ListedFile>& files);

/// The text a file list's digest is taken over: `<name>\t<sha256>\n` per file, in list order, digests lowercase.
/// Refuses a list `check_file_list` refuses.
std::string file_list_text(const std::vector<ListedFile>& files);

/// The SHA-256 of `file_list_text(files)`.
std::string file_list_digest(const std::vector<ListedFile>& files);

struct Entry;
/// An index entry's files as a file list: each file's name and digest. Refuses files from more than one folder, or
/// a list `check_file_list` refuses; an entry of several files is a scan its index must publish in that form.
std::vector<ListedFile> entry_members(const Entry& entry);

/// SHA-256 over bytes that arrive in pieces, for a download hashed as it is written.
class Sha256Stream {
   public:
    Sha256Stream();
    ~Sha256Stream();
    Sha256Stream(const Sha256Stream&) = delete;
    Sha256Stream& operator=(const Sha256Stream&) = delete;
    Sha256Stream(Sha256Stream&&) noexcept;
    Sha256Stream& operator=(Sha256Stream&&) noexcept;
    void update(std::string_view bytes);
    /// The digest, lowercase hex. Ends the stream.
    std::string hex();

   private:
    struct Impl;
    Impl* impl_;
};

/// The SHA-256 of a file's bytes, read in pieces; refuses a file it cannot read.
std::string file_sha256(const std::string& path);

/// On Windows, which file `path` names now, by its volume and its number there: another file put in its place has
/// another. Empty elsewhere, where a file's change time tells that, and where Windows gives no whole number.
std::string file_number(const std::string& path);

/// The block table of one file: its header binds it to the file's size and digest, then one SHA-256 per block.
struct BlockTable {
    std::uint64_t bytes = 0;
    std::string digest;
    std::uint64_t block = block_size;
    std::vector<std::string> blocks;
};

/// The table's text: `edi-blocks/1`, then `<bytes> <sha256> <block size>`, then one digest per line.
std::string block_table_text(const BlockTable& table);

/// Parse a block table, refusing anything but the exact form `block_table_text` writes, a block count that does not
/// cover the size, or a block size other than 4 MiB.
BlockTable parse_block_table(const std::string& text);

/// The table for `bytes`.
BlockTable block_table_of(std::string_view bytes);
/// The table for the file at `path`, read one block at a time; refuses a file it cannot read.
BlockTable file_block_table(const std::string& path);
/// Enrols a downloaded file for reads in blocks (ADR-0130 §5): writes its table as `<name>.blocks` into the cache
/// entry `digest` and answers the table's text, which the link saves as `blocks`, its SHA-256 as `blocks_digest`.
/// Refuses a file whose digest is not `digest`.
std::string enroll_blocks(const std::string& digest, const std::string& name, const std::string& path);

/// Why `text` may not be used for `link`, or empty: the link must carry a block-table digest, the text must hash to
/// it, and the table's header must equal the link's size and digest. A table that fails is never read.
std::string block_table_problem(const std::string& text, const DataLink& link);

/// The byte ranges of the blocks holding `[offset, offset + length)` in a file of `size` bytes, inclusive, as an HTTP
/// `Range` names them.
struct BlockRange {
    std::uint64_t index = 0;
    std::uint64_t first = 0;
    std::uint64_t last = 0;
};
std::vector<BlockRange> blocks_for(std::uint64_t size, std::uint64_t offset, std::uint64_t length);

/// Whether a range answer serves exactly the range asked: status 206 and that `Content-Range`. Anything else means
/// the host serves no ranges.
bool serves_range(int status, const std::string& content_range, const BlockRange& asked, std::uint64_t size);

// ---- The cache ------------------------------------------------------------------------------------------------

/// The cache's root folder: the one `set_cache_root` named, else `EDI_CACHE_DIR`, else the folder the app's
/// `QStandardPaths::CacheLocation` names on this platform, so the app, CLI and Python share one cache.
std::string cache_root();
/// The app names its cache folder at start; an empty name goes back to the default.
void set_cache_root(const std::string& folder);

/// The default limit of the cache: 5 GB.
inline constexpr std::uint64_t default_cache_limit = 5000000000ULL;

/// The folder of a cache entry, `<root>/data/<digest>`.
std::string cache_entry(const std::string& digest);

/// A verified file in the cache: the path of `<entry>/<name>` when it exists and hashes to `sha256`. A file that does
/// not is deleted, so the next read fetches it again. Marks the entry used.
std::optional<std::string> cached_file(const std::string& digest, const std::string& name, const std::string& sha256);

/// Publish `bytes` as `<entry>/<name>` after checking them against `sha256`; refuses bytes that differ. Written
/// through a staging file and a rename, so a failed write publishes nothing. Answers the path.
std::string publish_file(const std::string& digest, const std::string& name, const std::string& sha256,
                         std::string_view bytes);

/// Publish the file at `staged` (a download written and hashed as it arrived) as `<entry>/<name>` by rename, after
/// checking its digest; a mismatch deletes it.
std::string publish_staged(const std::string& digest, const std::string& name, const std::string& sha256,
                           const std::string& staged);

/// A staging path for a download into the entry `digest`, private to this call.
std::string staging_file(const std::string& digest, const std::string& name);

/// The entry `digest`'s sparse copy of a file read block by block (I7): `size` bytes, holding only the blocks written
/// into it. Made when missing; never used as the verified whole file.
std::string block_copy(const std::string& digest, const std::string& name, std::uint64_t size);

/// The old app cache's file for a collection link, `<root>/collection/<sha256>-<name>`: moved into the entry when it
/// still matches, deleted when it does not. An empty name takes the one such file's. Answers the entry's path, or
/// nothing.
std::optional<std::string> adopt_legacy(const std::string& sha256, const std::string& name);

/// The cache's size in bytes, every entry counted, the older collection/ folder included.
std::uint64_t cache_size();

/// Delete least-recently-used entries until the cache holds at most `limit` bytes; the entries `keep` names (the
/// open project's links) are never deleted. Answers the bytes freed.
std::uint64_t evict(std::uint64_t limit, const std::vector<std::string>& keep);

/// Delete every entry but those `keep` names (Clear in Preferences).
void clear_cache(const std::vector<std::string>& keep);

/// What the cache keeps about the files of the scan folder `key` (a digest; ScanFileMemory writes it), or nothing.
std::optional<std::string> kept_scan_files(const std::string& key);
/// Keeps `text` for it, whole or not at all; throws std::invalid_argument when it cannot be written. Clear removes it.
void keep_scan_files(const std::string& key, const std::string& text);

/// The entries an open project reads from, which evict and clear_cache keep whatever they are asked to keep, so upkeep
/// never removes data a project is using. Each call replaces what `owner` held; an empty list releases it.
void hold_cache_entries(const void* owner, const std::vector<std::string>& digests);
/// Every digest some owner holds (hold_cache_entries), sorted: what the browser's persistent cache records as this
/// tab's holds.
std::vector<std::string> held_cache_digests();

// ---- A source of several files ------------------------------------------------------------------------------------

/// What `prepare_scan` reads one member with: its bytes, or why not and whether every location was unreachable.
struct MemberReply {
    bool ok = false;
    std::string bytes;
    std::string error;
    bool outage = false;
};
using MemberFetch = std::function<MemberReply(const ListedFile& member)>;

/// The cache entry of a linked source of several files when it holds the link's files, their file list hashing to
/// `link.digest`: its absolute path, read with no network. Other files in the entry are removed, so it then holds
/// exactly the link's files. Empty when the files are not there; nothing is removed then.
std::optional<std::string> cached_files(const DataLink& link);
/// A view and what keeps it: the view is not removed while its lease lives, in this process, whatever evict or
/// clear_cache are asked. Copy the lease to whatever reads the path (a project copy carries it).
struct VerifiedView {
    std::string path;
    std::shared_ptr<const void> lease;
};
/// A private view of the verified cache entry `folder` of a linked source of several files: a folder holding exactly
/// the members its file list (hashing to `link.digest`) names, each a read-only copy checked against the list. What
/// reads a linked scan's files reads this view, never the shared entry, so an entry later changed in place, replaced
/// or removed cannot reach it. A view is made once per digest (`views/<digest>`) and shared by every process, so its
/// files keep their paths from one process to the next; it lives while a process uses it, until that process ends or
/// evict or clear_cache find it kept by nothing and leased by no reader, and goes when no process holds it, whatever
/// its age. Throws std::invalid_argument when a member does not match its list.
VerifiedView verified_view(const DataLink& link, const std::string& folder);
/// The same for one verified cache file `path` of content `digest` (a linked series read whole): a read-only copy
/// checked against `digest`, under the file's own name, so links to the same bytes under different names each read
/// their own. `names` is the rule the name must meet: a user's own file outside any cache keeps any name the project
/// rule admits (accents, spaces).
VerifiedView verified_file_view(const std::string& digest, const std::string& path,
                                NameRule names = NameRule::collection);

/// For `file` in a folder of the data cache, the SHA-256 the folder's verified list records for it: what a read of
/// that member must find. Nothing for a folder outside the cache. Refuses a cache folder whose list is missing or
/// damaged, and a name the list does not hold.
std::optional<std::string> listed_member_digest(const std::string& directory, const std::string& file);

/// Whether the cache holds an entry folder for `digest`, whatever it contains: a cached read that then fails found a
/// damaged copy, which a refusal names.
bool cache_has_entry(const std::string& digest);

/// The members of a cached source of several files whose copy is missing or no longer matches the verified list
/// written beside the entry when it was filled; their damaged copies are removed. Empty when nothing is known to be
/// damaged.
std::vector<std::string> damaged_members(const DataLink& link);

/// Make the cache entry of a linked source of several files hold exactly its members, each checked, and answer the
/// entry's absolute path. `members` are the source's files as its index or listing names them; a member without a
/// digest is checked through the file-list digest. A member already cached and matching is not read again; an extra
/// or altered file in the entry is removed. The file list must hash to `link.digest` and number `link.file_count`;
/// otherwise nothing is kept and the source is refused as changed. Throws Unreachable naming the members it could not
/// read when every location was unreachable, std::invalid_argument for anything else.
std::string prepare_files(const DataLink& link, std::vector<ListedFile> members, const MemberFetch& fetch);

// ---- A source of several files read on demand -------------------------------------------------------------------
// Its members are fetched one at a time, as a view or a fit asks for them, never all at once (the owner, 2026-12-09).

/// Sort `members` and refuse them unless they are the link's files: their number, a digest of each one's own, and the
/// list's digest. Nothing is fetched.
void check_member_list(const DataLink& link, std::vector<ListedFile>& members);
/// The view of `link` read on demand: the folder verified_view names, holding the members made local so far, each a
/// read-only copy checked against its own digest, growing as demand_member adds them. Made empty the first time; the
/// lease keeps it.
VerifiedView demand_view(const DataLink& link);
/// Make one member of `link` local in its demand view: from the cache entry when that holds it unchanged, else read
/// through `fetch`, checked against its digest and kept in the entry. The network read holds no lock. Throws
/// Unreachable when every location was unreachable, std::invalid_argument otherwise.
void demand_member(const DataLink& link, const ListedFile& member, const MemberFetch& fetch);

}  // namespace edi::online
