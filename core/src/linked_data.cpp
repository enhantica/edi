// SPDX-License-Identifier: BSD-3-Clause
#include "edi/ascii_text.hpp"
#include "edi/linked_data.hpp"

#include <algorithm>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

#include "edi/hdf5_blocks.hpp"
#include "edi/io.hpp"
#include "edi/model.hpp"
#include "edi/nexus.hpp"
#include "edi/online_link.hpp"
#include "edi/online_location.hpp"
#include "edi/safe_names.hpp"
#include "edi/scan.hpp"
#include "edi/scan_demand.hpp"
#include "whole_file.hpp"

namespace edi::online {

namespace {
// Said before why the source could not be reached when the cache held a copy that failed its check (I3).
constexpr std::string_view kDamaged = "the data cache's copy does not match its SHA-256 checksum, and ";

std::string file_bytes(const std::string& path, std::uint64_t first, std::uint64_t count) {
    std::ifstream in(path, std::ios::binary);
    std::string bytes(static_cast<std::size_t>(count), '\0');
    in.seekg(static_cast<std::streamoff>(first));
    in.read(bytes.data(), static_cast<std::streamsize>(count));
    if (!in) return {};
    return bytes;
}

}  // namespace

std::optional<ServedSeries> serve_series_blocks(const BraggPdExperiment& experiment, const std::string& name,
                                                const std::string& url, const std::string& text,
                                                const RangeTransport& ranges, const FileTransport& to_file,
                                                const std::function<std::vector<std::string>()>& locate) {
    if (!block_table_problem(text, data_link(experiment)).empty()) return std::nullopt;
    const std::string& digest = experiment.data_digest;
    auto table = std::make_shared<const BlockTable>(parse_block_table(text));
    std::string copy = block_copy(digest, name, table->bytes);
    // Set when the host answers a range request with anything but that range: the file is then read whole.
    auto no_ranges = std::make_shared<bool>(false);
    // The addresses, given or found the first time a block is not held, and the one in use: a read moves on only when
    // one cannot be reached. Reads of one registration can run on several threads, so they share these under a lock,
    // never held while `locate` runs (in the browser it may stop to wait for an answer). `label` names the file.
    struct Where {
        std::mutex lock;
        std::vector<std::string> addresses;
        std::size_t at = 0;
    };
    auto where = std::make_shared<Where>();
    if (!url.empty()) where->addresses.push_back(url);
    const std::string label = url.empty() ? name : url;
    nexus::Serving serving = nexus::serve_blocks(copy, table->bytes, table->block,
                        [copy, table, no_ranges, ranges, to_file, where, locate, label, digest, name,
                         who = experiment.name](std::uint64_t index) -> std::string {
        if (index >= table->blocks.size()) throw std::invalid_argument(label + ": block " + std::to_string(index) + " is past the file");
        const auto at = static_cast<std::size_t>(index);  // in range, so it fits a 32-bit (WebAssembly) size_t
        const BlockRange asked{index, index * table->block, std::min(index * table->block + table->block, table->bytes) - 1};
        const std::uint64_t count = asked.last - asked.first + 1;
        std::string bytes = file_bytes(copy, asked.first, count);
        if (bytes.size() == count && sha256_hex(bytes) == table->blocks[at]) return bytes;
        // No ranges from this host (now, or at any block later than the first): the file whole, once, written to a
        // staging file as it arrives (never more than the link's size) and checked against the link before any of it
        // is used, fills the copy, which serves every block after it.
        bool known = false;
        {
            const std::lock_guard<std::mutex> held(where->lock);
            known = !where->addresses.empty();
        }
        if (!known && locate) {
            std::vector<std::string> found;
            try {
                found = locate();
            } catch (const std::invalid_argument&) {  // NOLINT(bugprone-empty-catch): not listed; the whole read says so
            }
            const std::lock_guard<std::mutex> held(where->lock);
            if (where->addresses.empty()) where->addresses = std::move(found);
        }
        // The address in use, or empty when there is none left; `next` moves past one that could not be reached.
        const auto current = [&where]() -> std::string {
            const std::lock_guard<std::mutex> held(where->lock);
            return where->at < where->addresses.size() ? where->addresses[where->at] : std::string();
        };
        const auto next = [&where](const std::string& failed) {
            const std::lock_guard<std::mutex> held(where->lock);
            if (where->at < where->addresses.size() && where->addresses[where->at] == failed) ++where->at;
            return where->at < where->addresses.size();
        };
        const auto whole = [&](const std::string& why) -> std::string {
            *no_ranges = true;
            if (!to_file || current().empty()) throw std::invalid_argument(label + " " + why + ", and it cannot be read whole here");
            const std::string staged = staging_file(digest, name);
            const auto drop = [&staged] {
                std::error_code ignored;
                std::filesystem::remove(staged, ignored);
            };
            FileReply reply;
            for (std::string from = current();; from = current()) {
                reply = to_file(from, staged, table->bytes);
                if (reply.ok || !reply.outage || !next(from)) break;
            }
            if (!reply.ok) {
                drop();
                if (reply.outage) throw Unreachable(reply.error);
                throw std::invalid_argument(label + ": " + reply.error);
            }
            if (reply.bytes != table->bytes || file_sha256(staged) != table->digest) {
                drop();
                throw std::invalid_argument("experiment '" + who + "': " + label +
                                            " does not match the SHA-256 checksum the project saved");
            }
            // Into the copy itself, a block at a time, so the file the reader has open is the one that fills.
            {
                std::ifstream in(staged, std::ios::binary);
                std::fstream out(copy, std::ios::binary | std::ios::in | std::ios::out);
                std::string piece(static_cast<std::size_t>(table->block), '\0');
                while (in && out) {
                    in.read(piece.data(), static_cast<std::streamsize>(piece.size()));
                    out.write(piece.data(), in.gcount());
                }
                out.flush();
                const bool written = static_cast<bool>(out) && in.eof();
                if (!written) {
                    drop();
                    throw std::invalid_argument(copy + " could not be written");
                }
            }
            // The block handed back comes from the staged file just checked, never a reread of the shared copy, and
            // matches its own line of the table as a ranged block does.
            std::string block = file_bytes(staged, asked.first, count);
            drop();
            if (block.size() != count || sha256_hex(block) != table->blocks[at])
                throw std::invalid_argument("experiment '" + who + "': block " + std::to_string(index) + " of " + label +
                                            " does not match the SHA-256 checksum of its block table");
            return block;
        };
        if (!ranges || current().empty()) return whole("is read whole: no range reader or address was given");
        RangeReply answer;
        for (std::string from = current();; from = current()) {
            answer = ranges(from, asked.first, asked.last);
            if (answer.reply.ok || !answer.reply.outage || !next(from)) break;
        }
        if (!answer.reply.ok) {
            if (answer.reply.outage) throw Unreachable(answer.reply.error);
            throw std::invalid_argument(label + ": " + answer.reply.error);
        }
        if (!serves_range(answer.status, answer.content_range, asked, table->bytes) || answer.reply.bytes.size() != count)
            return whole("did not serve the range asked");
        if (sha256_hex(answer.reply.bytes) != table->blocks[at])
            throw std::invalid_argument("experiment '" + who + "': block " + std::to_string(index) + " of " + label +
                                        " does not match the SHA-256 checksum of its block table");
        // Kept in the sparse copy for the next session, which checks it against the table again before using it.
        std::fstream out(copy, std::ios::binary | std::ios::in | std::ios::out);
        out.seekp(static_cast<std::streamoff>(asked.first));
        out.write(answer.reply.bytes.data(), static_cast<std::streamsize>(count));
        return answer.reply.bytes;
    });
    const std::uint64_t id = nexus::serving_id(serving);
    return ServedSeries{copy, no_ranges, std::move(serving), id};
}

std::string complete_served_series(const BraggPdExperiment& experiment, const std::string& path, std::uint64_t serving,
                                   std::uint64_t* next) {
    nexus::fetch_remaining(path, serving, *next, next);
    return keep_fetched_file(experiment.data_digest, linked_cache_name(experiment), path);
}

namespace {

// A web-linked HDF5 series read block by block (I7): the block table the project saved, else the cache's, else
// `<address>.blocks`, must match the link before any block is used. The file is then served block by block (nexus::serve_blocks): each
// block a read needs comes from the sparse copy when it still matches the table, else by HTTP range, checked against
// the table before libhdf5 sees it. Only what is read is fetched: the layout here, then the points a fit, a view or
// a template read asks for, in their own order, so a canceled or resumed fit fetches nothing it does not read.
// Nothing, so the caller reads the file whole, when no table matches or the host does not serve the first range asked.
std::optional<ServedSeries> read_blocks(const BraggPdExperiment& experiment, const std::string& name,
                                        const std::string& url, const Transport& transport,
                                        const RangeTransport& ranges, const FileTransport& to_file,
                                        const std::function<std::vector<std::string>()>& locate = {}) {
    const std::string& digest = experiment.data_digest;
    const std::string table_name = name + ".blocks";
    std::string text;
    // The project's own copy of the table first, then the cache's, then the host's.
    const bool saved = !experiment.data_blocks.empty() && block_table_problem(experiment.data_blocks, data_link(experiment)).empty();
    const std::optional<std::string> cached =
        saved ? std::nullopt : cached_file(digest, table_name, experiment.data_blocks_digest);
    if (saved) {
        text = experiment.data_blocks;
    } else if (cached) {
        text = edi::detail::whole_file(*cached).value_or(std::string());
    } else {
        // Only now are the addresses needed, when the project and the cache hold no table; the next is tried only when
        // one cannot be reached.
        std::vector<std::string> addresses;
        if (!url.empty()) addresses.push_back(url);
        else if (locate) {
            try {
                addresses = locate();
            } catch (const std::invalid_argument&) {
                return std::nullopt;  // not listed: the whole read says so
            }
        }
        if (addresses.empty()) return std::nullopt;
        Reply reply;
        for (std::string address : addresses) {
            if (const std::size_t query = address.find_first_of("?#"); query != std::string::npos) address.resize(query);
            reply = transport(address + ".blocks", block_table_bound(experiment.data_bytes));
            if (reply.ok || !reply.outage) break;
        }
        if (!reply.ok) {
            if (reply.outage) throw Unreachable(reply.error);
            return std::nullopt;
        }
        text = reply.bytes;
    }
    if (!block_table_problem(text, data_link(experiment)).empty()) return std::nullopt;
    if (!saved && !cached) publish_file(digest, table_name, experiment.data_blocks_digest, text);
    std::optional<ServedSeries> served = serve_series_blocks(experiment, name, url, text, ranges, to_file, locate);
    if (!served) return std::nullopt;
    try {
        const nexus::ServingScope pin(served->path, served->id);
        nexus::layout(served->path);
    } catch (...) {
        const bool whole = *served->no_ranges;
        served.reset();  // its handle goes, so the copy is no longer served
        if (whole) return std::nullopt;
        throw;
    }
    return served;
}

// The files of the link's entry in a folder that serves an edi index, which lists entries and no plain files: the entry
// whose file list has the saved digest.
std::vector<LocatedFile> indexed_files(const Location& located, const DataLink& link) {
    const std::string unlisted = "the collection at " + located.index_base + " no longer lists the files the project links";
    if (!located.index) throw std::invalid_argument(unlisted);
    for (const Entry& entry : located.index->entries) {
        if (static_cast<long long>(entry.files.size()) != link.file_count || !link.several()) continue;
        if (file_list_digest(entry_members(entry)) != ascii_lower(link.digest)) continue;
        std::vector<LocatedFile> files;
        files.reserve(entry.files.size());
        for (const File& file : entry.files)
            files.push_back({file_name(file), location_url(located.index_base, file.path), file.sha256, file.bytes});
        return files;
    }
    throw std::invalid_argument(unlisted);
}

// A scan linked by a folder's web address (P4, P5: a GitHub folder at its commit, or a folder an HTTP server lists):
// from the cache when it holds exactly the linked files, else listed again from the address and each file read from
// where the listing says, every file checked through the saved file list.
void prepare_web_scan(Project& project, const BraggPdExperiment& scan, const Transport& transport,
                      const std::function<void(const std::shared_ptr<edi::ScanDemand>&)>& listed,
                      const PreviousScanDemand& previous) {
    const std::string url = scan.data_url;
    const bool held_before = cache_has_entry(scan.data_digest);
    // A scan read on demand keeps the member fetch after this returns, so what it reads from is its own.
    struct Source {
        std::string url;
        DataLink link;
        Transport transport;
        std::mutex lock;
        std::optional<Location> located;
        // A folder whose listing gives no SHA-256 (an HTTP server's) has its files read first, to hash them: the saved
        // file list's digest then checks what was read, as it checks a listed digest.
        std::map<std::string, std::string> read;
    };
    auto source = std::make_shared<Source>();
    source->url = url;
    source->link = data_link(scan);
    source->transport = transport;
    const auto location = [](Source& from) -> Location {
        const std::lock_guard held(from.lock);
        if (!from.located) from.located = resolve_location(from.url, from.transport);
        if (!from.located->folder) throw std::invalid_argument(from.url + " is no longer a folder");
        if (from.located->index && from.located->files.empty()) from.located->files = indexed_files(*from.located, from.link);
        return *from.located;
    };
    const auto read_file = [](const Source& from, const LocatedFile& file) {
        MemberReply reply;
        const Reply answer = from.transport(file.url, body_bound(file.bytes));
        reply.ok = answer.ok;
        reply.bytes = answer.bytes;
        reply.error = answer.error;
        reply.outage = answer.outage;
        return reply;
    };
    try {
        prepare_scan(
            project,
            [source, location, read_file, sample = scan.experiment_type.effective_sample_form()] {
                const Location located = location(*source);
                // The files the load took: all of an index's entry, and of a folder without one its measurements.
                std::vector<LocatedFile> files;
                for (const LocatedFile& file : located.files)
                    if (located.index || is_folder_measurement(file.name, sample)) files.push_back(file);
                // Asked before each next file, and before an earlier refusal is told: a stop says nothing of the folder.
                const auto check_stop = [&source] {
                    if (scan_wait_cancelled()) throw ScanClosed(source->url);
                };
                const auto listed_as = [&](const std::vector<LocatedFile>& chosen) {
                    std::vector<ListedFile> members;
                    for (const LocatedFile& file : chosen) {
                        check_stop();
                        ListedFile member{file.name, file.sha256, file.bytes};
                        if (member.sha256.empty()) {
                            std::unique_lock held(source->lock);
                            auto kept = source->read.find(file.name);
                            if (kept == source->read.end()) {
                                held.unlock();
                                const MemberReply reply = read_file(*source, file);
                                if (!reply.ok) {
                                    if (reply.outage) throw Unreachable(file.name + ": " + reply.error);
                                    throw std::invalid_argument(file.name + ": " + reply.error);
                                }
                                held.lock();
                                kept = source->read.insert_or_assign(file.name, reply.bytes).first;
                            }
                            member.sha256 = sha256_hex(kept->second);
                            member.bytes = static_cast<long long>(kept->second.size());
                        }
                        members.push_back(std::move(member));
                    }
                    sort_file_list(members);
                    return members;
                };
                // A link saved before a scan took every measurement of its folder has the text files only, beside a NeXus
                // file: then those, or the files of one extension, if they are exactly the saved ones. A choice of another
                // size is not read at all.
                std::vector<std::vector<LocatedFile>> choices{files};
                if (!located.index) {
                    std::map<std::string, std::vector<LocatedFile>> by_extension;
                    // The earlier versions' text types: those of patterns and reflections, not GSAS.
                    std::vector<LocatedFile> text;
                    std::vector<LocatedFile> patterns;
                    for (const LocatedFile& file : located.files) {
                        const MeasuredFileType type = measured_file_type(file.name);
                        if (type == MeasuredFileType::Text || type == MeasuredFileType::Reflections) text.push_back(file);
                        if (type == MeasuredFileType::Text) patterns.push_back(file);
                    }
                    for (const LocatedFile& file : files)
                        by_extension[ascii_lower(std::filesystem::path(file.name).extension().string())].push_back(file);
                    if (text.size() != patterns.size()) choices.push_back(std::move(text));
                    choices.push_back(std::move(patterns));
                    for (auto& [extension, alike] : by_extension) choices.push_back(std::move(alike));
                }
                std::optional<std::vector<ListedFile>> other;
                std::exception_ptr unread;  // a choice with a file that cannot be read says nothing of the next one
                for (const std::vector<LocatedFile>& choice : choices) {
                    if (static_cast<long long>(choice.size()) != source->link.file_count) continue;
                    std::vector<ListedFile> members;
                    try {
                        members = listed_as(choice);
                    } catch (const ScanClosed&) {
                        throw;  // stopped: no word on the choice, and no other one is read
                    } catch (const std::exception&) {
                        if (!unread) unread = std::current_exception();
                        continue;
                    }
                    if (file_list_digest(members) == ascii_lower(source->link.digest)) return members;
                    if (!other) other = std::move(members);
                }
                check_stop();
                if (unread) std::rethrow_exception(unread);
                if (other) return *other;  // its checksum is refused by the caller
                // A file renamed since to a name edi does not save is missing from the list: say so.
                std::vector<std::string> left_out;
                for (const std::string& name : located.left_out)
                    if (is_folder_measurement(name, sample)) left_out.push_back(name);
                if (!left_out.empty())
                    throw std::invalid_argument("the folder lists " + std::to_string(files.size()) + " files edi reads, not the " +
                                                std::to_string(source->link.file_count) + " the link records; " +
                                                left_out_names_text(left_out));
                std::vector<ListedFile> members;  // and here the number of files
                members.reserve(files.size());
                for (const LocatedFile& file : files) members.push_back({file.name, file.sha256, file.bytes});
                return members;
            },
            [source, location, read_file](const ListedFile& member) {
                {
                    const std::lock_guard held(source->lock);
                    if (const auto kept = source->read.find(member.name); kept != source->read.end()) {
                        MemberReply reply;
                        reply.ok = true;
                        reply.bytes = kept->second;
                        return reply;
                    }
                }
                const Location located = location(*source);
                const auto file = std::find_if(located.files.begin(), located.files.end(),
                                               [&](const LocatedFile& f) { return f.name == member.name; });
                if (file == located.files.end()) {
                    MemberReply reply;
                    reply.error = "the folder no longer lists it";
                    return reply;
                }
                return read_file(*source, *file);
            },
            listed, previous);
    } catch (const Unreachable& error) {
        throw Unreachable("linked data not available offline: " + url + ": " +
                          (held_before ? std::string(kDamaged) : std::string()) + error.what());
    }
}

}  // namespace

std::string keep_fetched_file(const std::string& digest, const std::string& name, const std::string& local) {
    if (const std::optional<std::string> held = cached_file(digest, name, digest)) return *held;
    const std::string staged = staging_file(digest, name);
    std::filesystem::copy_file(local, staged, std::filesystem::copy_options::overwrite_existing);
    return publish_staged(digest, name, digest, staged);
}

void keep_fetched_series(ExperimentBase& experiment, const std::string& name, const std::string& kept) {
    experiment.data_blocks = enroll_blocks(experiment.data_digest, name, kept);
    experiment.data_blocks_digest = sha256_hex(experiment.data_blocks);
}

std::string keep_fetched_files(const DataLink& link, std::vector<ListedFile> members, const MemberFetch& fetch) {
    return prepare_files(link, std::move(members), fetch);
}

std::string linked_cache_name(const BraggPdExperiment& experiment) {
    std::string name = experiment.data_file;
    if (name.empty() || !admitted_name(name)) {
        const std::string& url = experiment.data_url;
        name = url.substr(url.find_last_of('/') + 1);
        if (const std::size_t query = name.find_first_of("?#"); query != std::string::npos) name.resize(query);
    }
    return admitted_name(name) ? name : std::string("data");
}

namespace {

// The index is read once, and only for a file the cache lacks. read_index puts the source that answered first; the
// files are then read from there too. Reads may run on several threads: the first read of the index, and the
// order of the sources, change under one lock (held across that read, a blocking call here).
struct SharedCollection {
    std::mutex lock;
    std::optional<Index> index;
    std::vector<std::string> bases;
};

// The sources in the order to read them, as read when the index is first read.
std::shared_ptr<const std::vector<std::string>> bases_of(SharedCollection& shared) {
    const std::lock_guard<std::mutex> held(shared.lock);
    return std::make_shared<const std::vector<std::string>>(shared.bases);
}

// Entry `id` of the shared index, which is read here when it has not been yet.
const Entry& entry_of(SharedCollection& shared, const Transport& transport, const std::string& id) {
    {
        const std::lock_guard<std::mutex> held(shared.lock);
        if (!shared.index) shared.index = parse_index(read_index(shared.bases, transport));
    }
    const Entry* entry = find(*shared.index, id);  // set once, never changed after
    if (entry == nullptr || entry->files.empty())
        throw std::invalid_argument("which the collection does not list");
    return *entry;
}

// Entry `id`'s file `own` as one entry lists it: the file of that name, or for a link saved without a name (older
// projects) the entry's only file. A named file is never stood in for by another, even an entry's only one.
std::optional<File> listed_in(const Entry* entry, const std::string& own) {
    if (entry == nullptr || entry->files.empty()) return std::nullopt;
    if (own.empty()) return entry->files.size() == 1 ? std::optional<File>(entry->files.front()) : std::nullopt;
    const auto found = std::find_if(entry->files.begin(), entry->files.end(), [&](const File& f) {
        return f.path == own || f.path.ends_with("/" + own);
    });
    return found == entry->files.end() ? std::nullopt : std::optional<File>(*found);
}

// Location `at`'s own listing of the file: the shared index for the location that served it, that location's own
// index otherwise, so a location is only ever asked for the path its own index gives. Empty when its index does
// not list the file; `reached` is false when that index could not be read.
std::optional<File> own_listing(SharedCollection& shared, const Transport& transport,
                                const std::vector<std::string>& bases, std::size_t at, const std::string& id,
                                const std::string& own, bool& reached) {
    reached = true;
    if (at == 0) {
        try {
            return listed_in(&entry_of(shared, transport, id), own);
        } catch (const std::invalid_argument&) {
            return std::nullopt;
        }
    }
    const Reply reply = transport(location_url(bases[at], "index.json"), kMetadataBytes);
    if (!reply.ok) {
        reached = false;
        return std::nullopt;
    }
    try {
        const Index other = parse_index(reply.bytes);
        return listed_in(find(other, id), own);
    } catch (const std::invalid_argument&) {
        return std::nullopt;  // a broken index lists nothing
    }
}

// Entry `id`'s file `own`, read whole, never more than `limit` bytes.
CollectionFile read_collection_file(SharedCollection& shared, const Transport& transport, const std::string& id,
                                    const std::string& own, std::uint64_t limit) {
    // The first index that answers decides the order (none answering is an outage); one not listing the entry
    // still lets the other locations be asked.
    try {
        entry_of(shared, transport, id);
    } catch (const std::invalid_argument&) {  // NOLINT(bugprone-empty-catch): asked below, location by location
    }
    const auto bases = bases_of(shared);
    CollectionFile out;
    // Each location in turn, read at the path its own index gives; the next only when one cannot be reached or
    // does not list the file. A wrong answer (size or content) stops here: the caller checks the digest.
    for (std::size_t at = 0; at < bases->size(); ++at) {
        bool reached = true;
        const std::optional<File> found = own_listing(shared, transport, *bases, at, id, own, reached);
        if (!reached) {
            out.reply.error = (*bases)[at] + " could not be reached";
            out.reply.outage = true;
            continue;
        }
        if (!found) continue;
        File file = *found;
        file.sha256.clear();  // the link's digest decides, checked by the caller
        out.name = file_name(file);
        try {
            // Never more than the link records, whatever the index says.
            out.reply.bytes = read_through(FileRead({(*bases)[at]}, file).at_most(limit), transport);
            out.reply = {true, std::move(out.reply.bytes), {}, false};
            return out;
        } catch (const Unreachable& error) {
            out.reply.error = error.what();
            out.reply.outage = true;
        }
    }
    // A location that lists the file has answered with it above, or could not be reached.
    if (!out.reply.outage) throw std::invalid_argument("which does not list its file '" + own + "'");
    return out;
}

// The web addresses entry `id`'s file `own` is read from by range, in the order to try them.
std::vector<std::string> collection_file_addresses(SharedCollection& shared, const Transport& transport,
                                                   const std::string& id, const std::string& own) {
    try {
        entry_of(shared, transport, id);
    } catch (const std::invalid_argument&) {  // NOLINT(bugprone-empty-catch): asked below, location by location
    }
    const auto bases = bases_of(shared);
    const auto web = [](const std::string& url) { return url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0; };
    // Every web location whose own index lists the file, at the path that index gives, the one that served the
    // first index first; a folder location has no ranges.
    std::vector<std::string> addresses;
    bool listed = false;
    for (std::size_t at = 0; at < bases->size(); ++at) {
        if (!web(location_url((*bases)[at], "index.json"))) continue;
        bool reached = true;
        if (const std::optional<File> found = own_listing(shared, transport, *bases, at, id, own, reached)) {
            listed = true;
            addresses.push_back(location_url((*bases)[at], found->path));
        }
    }
    if (!listed) throw std::invalid_argument("which does not list its file '" + own + "'");
    return addresses;
}

// One member of the several-file entry `id`.
MemberReply read_collection_member(SharedCollection& shared, const Transport& transport, const std::string& id,
                                   const ListedFile& member) {
    MemberReply reply;
    const Entry& listed = entry_of(shared, transport, id);
    const auto file = std::find_if(listed.files.begin(), listed.files.end(), [&](const File& f) {
        return f.path == member.name || f.path.ends_with("/" + member.name);
    });
    if (file == listed.files.end()) {
        reply.error = "the collection entry does not list it";
        return reply;
    }
    try {
        // Never more than the saved file list records for it.
        reply.bytes = read_through(FileRead(*bases_of(shared), *file).at_most(body_bound(member.bytes)), transport);
        reply.ok = true;
    } catch (const Unreachable& error) {
        reply.error = error.what();
        reply.outage = true;
    } catch (const ScanClosed&) {
        throw;  // stopped: no word on the source
    } catch (const std::exception& error) {
        reply.error = error.what();
    }
    return reply;
}

}  // namespace

CollectionReader collection_reader(const std::vector<std::string>& sources, const Transport& transport) {
    auto shared = std::make_shared<SharedCollection>();
    shared->bases = sources;
    CollectionReader reader;
    reader.file = [shared, transport](const std::string& id, const std::string& own, std::uint64_t limit) {
        return read_collection_file(*shared, transport, id, own, limit);
    };
    reader.members = [shared, transport](const std::string& id) {
        return entry_members(entry_of(*shared, transport, id));
    };
    reader.address = [shared, transport](const std::string& id, const std::string& own) {
        return collection_file_addresses(*shared, transport, id, own);
    };
    reader.member = [shared, transport](const std::string& id, const ListedFile& member) {
        return read_collection_member(*shared, transport, id, member);
    };
    return reader;
}

PreparedData fill_linked_data(Project& project, const std::vector<std::string>& sources, const Transport& transport,
                              const RangeTransport& ranges, const FileTransport& to_file) {
    return prepare_linked_data(project, collection_reader(sources, transport), transport, ranges, to_file);
}

PreparedData prepare_linked_data(Project& project, const CollectionReader& files, const Transport& transport,
                                 const RangeTransport& ranges, const FileTransport& streamed) {
    const FileTransport to_file = streamed ? streamed : file_transport_of(transport);
    // Once this read is done, however it ends, the cache is held to its limit; this project's entries stay.
    struct HoldCache {
        const Project& project;
        explicit HoldCache(const Project& held) : project(held) {}
        HoldCache(const HoldCache&) = delete;
        HoldCache(HoldCache&&) = delete;
        HoldCache& operator=(HoldCache&&) = delete;
        HoldCache& operator=(const HoldCache&) = delete;
        ~HoldCache() {
            try {
                std::vector<std::string> keep;
                for (const auto& experiment : project.experiments)
                    if (!experiment->data_digest.empty()) keep.push_back(experiment->data_digest);
                evict(default_cache_limit, keep);
            } catch (...) {  // NOLINT(bugprone-empty-catch): eviction is upkeep; the read's own outcome stands
            }
        }
    } const hold{project};
    PreparedData prepared;
    prepared.files.resize(project.experiments.size());
    std::string unreachable;
    const auto note = [&unreachable](const std::string& what) { unreachable += (unreachable.empty() ? "" : "; ") + what; };
    for (std::size_t at = 0; at < project.experiments.size(); ++at) {
        BraggPdExperiment& experiment = *project.experiments[at];
        // A linked scan's template reads its data from the scan's prepared files (prepare_scan).
        if (experiment.data_file_count && *experiment.data_file_count > 1) continue;
        const bool web = !experiment.data_url.empty();
        if (!web && experiment.collection_id.empty()) continue;
        const std::string what = web ? experiment.data_url : experiment.collection_id;
        if (!is_digest(experiment.data_digest))
            throw std::invalid_argument("experiment '" + experiment.name + "' links " +
                                        (web ? "a web address" : "a collection entry") + " without a SHA-256 digest");
        // A series' points are read from its file after this, so its copy is checked every time; a single file's data
        // is read here once, so an experiment that holds it keeps it when the copy has gone.
        const bool series = !experiment.data_member.empty();
        const bool held = holds_measured_data(experiment);
        const bool held_before = cache_has_entry(experiment.data_digest);
        const std::string name = web ? linked_cache_name(experiment) : experiment.data_file;
        std::optional<std::string> path;
        if (!name.empty() && admitted_name(name)) path = cached_file(experiment.data_digest, name, experiment.data_digest);
        if (!path && !web) path = adopt_legacy(experiment.data_digest, admitted_name(name) ? name : std::string());
        if (!path && held && !series) {
            // The copy it was read from failed its check and was deleted: the data in memory was checked when it was
            // read, so it is kept, and the user hears why the copy has gone.
            if (held_before && admitted_name(name))
                prepared.warnings.push_back("experiment '" + experiment.name + "': " + std::string(kDamaged) +
                                            "it was deleted; the experiment keeps the data it already holds");
            continue;
        }
        // A series with a block table is read by range from its web address, or from its collection file's.
        // A collection file's address is looked up only when a block or the table must come from the host, so a series
        // whose table and read blocks are held reads offline.
        std::string range_url;
        std::function<std::vector<std::string>()> locate;
        if (!path && series && ranges && !experiment.data_blocks_digest.empty()) {
            if (web) {
                range_url = experiment.data_url;
            } else if (files.address) {
                locate = [address = files.address, id = experiment.collection_id, file = experiment.data_file] {
                    return address(id, file);
                };
            }
        }
        if (!range_url.empty() || locate) {
            try {
                if (std::optional<ServedSeries> served =
                        read_blocks(experiment, name, range_url, transport, ranges, to_file, locate)) {
                    path = served->path;
                    prepared.served = true;
                    prepared.serving = served->serving;
                    prepared.series_serving = served->id;
                }
            } catch (const Unreachable& error) {
                note(what + ": " + error.what());
                continue;
            }
        }
        // Written to a staging file as it arrives, never more than the link's size, and published only once its digest
        // matches: a web link's file, or a collection file at the web address its collection gives. False when the
        // host could not be reached (noted); throws when it answered with anything but the linked file.
        const auto stream = [&](const std::string& from, bool noted = true) {
            const std::string staged = staging_file(experiment.data_digest, name);
            const std::uint64_t limit = experiment.data_bytes.value_or(kUnsizedBytes);
            const FileReply got = to_file(from, staged, limit);
            const auto drop = [&staged] {
                std::error_code ignored;
                std::filesystem::remove(staged, ignored);
            };
            if (!got.ok) {
                drop();
                if (!got.outage) throw std::invalid_argument("experiment '" + experiment.name + "': " + what + ": " + got.error);
                if (noted) note(what + ": " + (held_before ? std::string(kDamaged) : std::string()) + got.error);
                return false;
            }
            const std::string mismatch = "experiment '" + experiment.name + "': the data at " + what +
                                         " no longer matches the SHA-256 checksum the project saved";
            if (experiment.data_bytes && got.bytes != *experiment.data_bytes) {
                drop();
                throw std::invalid_argument(mismatch);
            }
            try {
                path = publish_staged(experiment.data_digest, name, experiment.data_digest, staged);
            } catch (const std::invalid_argument&) {
                throw std::invalid_argument(mismatch);  // publish_staged has deleted it
            }
            return true;
        };
        if (!path && web && !stream(experiment.data_url)) continue;
        if (!path && !web && streamed && files.address && admitted_name(name)) {
            // Each web location in turn, the next only when one cannot be reached; when none can, the whole read below
            // walks every location, folders included, and says what failed.
            std::vector<std::string> located;
            try {
                located = files.address(experiment.collection_id, experiment.data_file);
            } catch (const std::invalid_argument&) {  // NOLINT(bugprone-empty-catch): not listed; the read below says so
            } catch (const Unreachable&) {            // NOLINT(bugprone-empty-catch): no index answered; likewise
            }
            for (const std::string& from : located)
                if (stream(from, false)) break;
        }
        if (!path) {
            Reply reply;
            std::string keep = name;
            {
                CollectionFile file;
                try {
                    file = files.file(experiment.collection_id, experiment.data_file,
                                      experiment.data_bytes.value_or(kUnsizedBytes));
                } catch (const Unreachable& error) {
                    note(what + ": " + (held_before ? std::string(kDamaged) : std::string()) + error.what());
                    continue;
                } catch (const std::invalid_argument& error) {
                    throw std::invalid_argument("experiment '" + experiment.name + "' links the collection entry '" +
                                                what + "', " + error.what());
                }
                reply = std::move(file.reply);
                keep = file.name;
            }
            if (!reply.ok) {
                if (!reply.outage) throw std::invalid_argument("experiment '" + experiment.name + "': " + what + ": " + reply.error);
                note(what + ": " + (held_before ? std::string(kDamaged) : std::string()) + reply.error);
                continue;
            }
            if (sha256_hex(reply.bytes) != ascii_lower(experiment.data_digest))
                throw std::invalid_argument("experiment '" + experiment.name + "': the data at " + what +
                                            " no longer matches the SHA-256 checksum the project saved");
            path = publish_file(experiment.data_digest, keep, experiment.data_digest, reply.bytes);
        }
        // Left without its data rather than with wrong ones, as a file on this computer is; the other links are read.
        const std::string refusal = [&] {
            const nexus::ServingScope pin(*path, series ? prepared.series_serving : 0);
            return linked_data_refusal(experiment, *path);
        }();
        if (!refusal.empty()) {
            prepared.refused.push_back("experiment '" + experiment.name + "': its data was not read: " + refusal);
            prepared.warnings.push_back(prepared.refused.back());
            if (series) {
                prepared.served = false;
                prepared.serving.reset();
                prepared.series_serving = 0;
                project.linked_series_file.clear();
                project.linked_series_file_hold.reset();
                project.linked_series_serving = 0;
            }
            continue;
        }
        prepared.files[at] = *path;
        if (series) {
            // A file read whole is read through a private link to the verified file, never the shared cache entry.
            VerifiedView view{*path, nullptr};
            if (prepared.series_serving == 0) view = verified_file_view(experiment.data_digest, *path);
            const std::string reads = view.path;
            project.linked_series_file = reads;
            project.linked_series_file_hold = view.lease;
            prepared.series_file_hold = view.lease;
            project.linked_series_serving = prepared.series_serving;  // 0 for a file read whole
            prepared.series_file = reads;
        } else {
            read_linked_file(experiment, *path);
        }
    }
    if (!unreachable.empty()) throw Unreachable("linked data not available offline: " + unreachable);
    // A linked scan's files (P4): from the cache when it holds exactly them, else from the collection entry's or the
    // folder's file list, each checked against its digest and the list against the link's. Checked again every time,
    // so a file changed or added in the folder since never reaches the fit.
    if (const BraggPdExperiment* scan = linked_scan_experiment(project)) {
        // A demand this project already reads through is carried on when the list checks the same (prepare_scan).
        const PreviousScanDemand previous{project.linked_scan_demand, project.linked_scan_folder_hold};
        project.linked_scan_folder.clear();
        project.linked_scan_folder_hold.reset();
        project.linked_scan_demand.reset();
        if (scan->collection_id.empty()) {
            prepare_web_scan(project, *scan, transport, files.listed, previous);
        } else {
            const std::string id = scan->collection_id;
            const bool held_before = cache_has_entry(scan->data_digest);
            try {
                // The fetch is kept for a scan read on demand, so it holds its own copy of the reader.
                prepare_scan(
                    project, [&] { return files.members(id); },
                    [files, id](const ListedFile& member) { return files.member(id, member); }, files.listed,
                    previous);
            } catch (const std::invalid_argument& error) {
                const std::string text = error.what();
                if (!text.starts_with("which ")) throw;
                throw std::invalid_argument("experiment '" + scan->name + "' links the collection entry '" + id + "', " + text);
            } catch (const Unreachable& error) {
                std::string damage = held_before ? std::string(kDamaged) : std::string();
                if (held_before) {
                    const std::vector<std::string> damaged = damaged_members(data_link(*scan));
                    if (!damaged.empty()) {
                        std::string names;
                        for (const auto& each : damaged) names += (names.empty() ? "" : ", ") + each;
                        damage = "the data cache's copy of " + names + " does not match its SHA-256 checksum, and ";
                    }
                }
                throw Unreachable("linked data not available offline: " + id + ": " + damage + error.what());
            }
        }
        prepared.scan_folder = project.linked_scan_folder;
        prepared.scan_folder_hold = project.linked_scan_folder_hold;
        prepared.scan_demand = project.linked_scan_demand;
    }
    // An HDF5 series' template point, from the file the project links.
    prepare_hdf5_series(project);
    return prepared;
}

}  // namespace edi::online
