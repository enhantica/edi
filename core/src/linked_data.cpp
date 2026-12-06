// SPDX-License-Identifier: BSD-3-Clause
#include "edi/linked_data.hpp"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

#include "edi/hdf5_blocks.hpp"
#include "edi/io.hpp"
#include "edi/model.hpp"
#include "edi/nexus.hpp"
#include "edi/online_link.hpp"
#include "edi/safe_names.hpp"
#include "edi/scan.hpp"

namespace edi::online {

namespace {
// Said before why the source could not be reached when the cache held a copy that failed its check (I3).
constexpr std::string_view kDamaged = "the data cache's copy does not match its SHA-256 checksum, and ";

std::string lower_digest(std::string digest) {
    for (char& c : digest) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    return digest;
}

std::string file_bytes(const std::string& path, std::uint64_t first, std::uint64_t count) {
    std::ifstream in(path, std::ios::binary);
    std::string bytes(static_cast<std::size_t>(count), '\0');
    in.seekg(static_cast<std::streamoff>(first));
    in.read(bytes.data(), static_cast<std::streamsize>(count));
    if (!in) return {};
    return bytes;
}

std::string whole_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return {};
    const std::streamoff size = in.tellg();
    return size > 0 ? file_bytes(path, 0, static_cast<std::uint64_t>(size)) : std::string();
}

// Every read a fit makes of a series: its layout, each point's rows and what the file says of its instrument.
void read_series(const std::string& path) {
    const nexus::Layout layout = nexus::layout(path);
    for (std::size_t point = 0; point < layout.points(); ++point) nexus::read_rows(path, layout, point);
    try {
        nexus::metadata(path, layout);
    } catch (const std::invalid_argument&) {
        if (nexus::missing_block(path)) throw;  // a refused value is the loader's to report, not this read's
    }
}

// A web-linked HDF5 series read block by block (I7): the block table from the cache, else from `<address>.blocks`,
// must match the link before any block is used; each block comes from the sparse copy when it still matches the
// table, else by HTTP range, checked against the table before libhdf5 sees it. Nothing, so the caller reads the file
// whole, when no table matches or the host does not serve the range asked. Once every block is here the whole file
// is checked against the link's digest and becomes the cached file.
std::optional<std::string> read_blocks(const BraggPdExperiment& experiment, const std::string& name,
                                       const Transport& transport, const RangeTransport& ranges) {
    const std::string& digest = experiment.data_digest;
    const std::string table_name = name + ".blocks";
    std::string text;
    const std::optional<std::string> cached = cached_file(digest, table_name, experiment.data_blocks_digest);
    if (cached) {
        text = whole_file(*cached);
    } else {
        std::string address = experiment.data_url;
        if (const std::size_t query = address.find_first_of("?#"); query != std::string::npos) address.resize(query);
        const Reply reply = transport(address + ".blocks");
        if (!reply.ok) {
            if (reply.outage) throw Unreachable(reply.error);
            return std::nullopt;
        }
        text = reply.bytes;
    }
    if (!block_table_problem(text, data_link(experiment)).empty()) return std::nullopt;
    if (!cached) publish_file(digest, table_name, experiment.data_blocks_digest, text);
    const BlockTable table = parse_block_table(text);
    std::string copy = block_copy(digest, name, table.bytes);
    nexus::serve_blocks(copy, table.bytes, table.block);
    std::size_t present = 0;
    for (;;) {
        try {
            read_series(copy);
            break;
        } catch (const std::invalid_argument&) {
            const std::optional<std::uint64_t> missing = nexus::missing_block(copy);
            if (!missing || *missing >= table.blocks.size()) {
                nexus::stop_serving(copy);
                throw;
            }
            const BlockRange asked{*missing, *missing * table.block,
                                   std::min(*missing * table.block + table.block, table.bytes) - 1};
            const std::uint64_t count = asked.last - asked.first + 1;
            if (sha256_hex(file_bytes(copy, asked.first, count)) != table.blocks[*missing]) {
                const RangeReply answer = ranges(experiment.data_url, asked.first, asked.last);
                if (!answer.reply.ok) {
                    nexus::stop_serving(copy);
                    if (answer.reply.outage) throw Unreachable(answer.reply.error);
                    return std::nullopt;
                }
                if (!serves_range(answer.status, answer.content_range, asked, table.bytes) ||
                    answer.reply.bytes.size() != count) {
                    nexus::stop_serving(copy);
                    return std::nullopt;
                }
                if (sha256_hex(answer.reply.bytes) != table.blocks[*missing]) {
                    nexus::stop_serving(copy);
                    throw std::invalid_argument("experiment '" + experiment.name + "': block " +
                                                std::to_string(*missing) + " of " + experiment.data_url +
                                                " does not match the SHA-256 checksum of its block table");
                }
                std::fstream out(copy, std::ios::binary | std::ios::in | std::ios::out);
                out.seekp(static_cast<std::streamoff>(asked.first));
                out.write(answer.reply.bytes.data(), static_cast<std::streamsize>(count));
                out.close();
                if (!out) {
                    nexus::stop_serving(copy);
                    throw std::invalid_argument("cannot write " + copy);
                }
            }
            nexus::add_block(copy, *missing);
            ++present;
        }
    }
    if (present < table.blocks.size()) return copy;
    // Every block is here: the whole file is checked once and published in place of the copy.
    nexus::stop_serving(copy);
    const std::string whole = whole_file(copy);
    if (sha256_hex(whole) != lower_digest(digest))
        throw std::invalid_argument("experiment '" + experiment.name + "': the data at " + experiment.data_url +
                                    " no longer matches the SHA-256 checksum the project saved");
    return publish_file(digest, name, digest, whole);
}
}  // namespace

void fill_linked_data(Project& project, const std::vector<std::string>& sources, const Transport& transport,
                      const RangeTransport& ranges) {
    std::optional<Index> index;
    std::vector<std::string> bases = sources;
    std::string unreachable;
    for (auto& held : project.experiments) {
        BraggPdExperiment& experiment = *held;
        if (holds_measured_data(experiment)) continue;
        // A linked scan's template reads its data from the scan's prepared files (prepare_scan). A linked HDF5 series
        // fetches its whole file like a single linked file, checked against the digest; the HDF5 reader then reads
        // its points from there.
        if (experiment.data_file_count && *experiment.data_file_count > 1) continue;
        if (!experiment.data_member.empty() && experiment.collection_id.empty() && experiment.data_url.empty())
            continue;
        if (!experiment.data_url.empty()) {
            if (!is_digest(experiment.data_digest))
                throw std::invalid_argument("experiment '" + experiment.name +
                                            "' links a web address without a SHA-256 digest");
            // The cache is keyed by the digest; the name is the file's own, else the address's last segment.
            std::string name = experiment.data_file;
            if (name.empty() || !admitted_name(name)) {
                const std::string& url = experiment.data_url;
                name = url.substr(url.find_last_of('/') + 1);
                if (const std::size_t query = name.find_first_of("?#"); query != std::string::npos) name.resize(query);
            }
            if (!admitted_name(name)) name = "data";
            const bool held_before = cache_has_entry(experiment.data_digest);
            std::optional<std::string> path = cached_file(experiment.data_digest, name, experiment.data_digest);
            if (!path && ranges && !experiment.data_member.empty() && !experiment.data_blocks_digest.empty()) {
                try {
                    path = read_blocks(experiment, name, transport, ranges);
                } catch (const Unreachable& error) {
                    unreachable += (unreachable.empty() ? "" : "; ") + experiment.data_url + ": " + error.what();
                    continue;
                }
            }
            if (!path) {
                const Reply reply = transport(experiment.data_url);
                if (!reply.ok) {
                    if (!reply.outage)
                        throw std::invalid_argument("experiment '" + experiment.name + "': " + experiment.data_url +
                                                    ": " + reply.error);
                    unreachable += (unreachable.empty() ? "" : "; ") + experiment.data_url + ": " +
                                   (held_before ? std::string(kDamaged) : std::string()) + reply.error;
                    continue;
                }
                if (sha256_hex(reply.bytes) != lower_digest(experiment.data_digest))
                    throw std::invalid_argument("experiment '" + experiment.name + "': the data at " +
                                                experiment.data_url + " no longer matches the SHA-256 checksum the project saved");
                path = publish_file(experiment.data_digest, name, experiment.data_digest, reply.bytes);
            }
            if (!experiment.data_member.empty()) project.linked_series_file = *path;
            read_linked_file(experiment, *path);
            continue;
        }
        if (experiment.collection_id.empty()) continue;
        if (!is_digest(experiment.data_digest))
            throw std::invalid_argument("experiment '" + experiment.name +
                                        "' links a collection entry without a SHA-256 digest");
        std::optional<std::string> path;
        const bool held_before = cache_has_entry(experiment.data_digest);
        // The file's own name comes with the project; the index is read only for a file the cache lacks.
        if (!experiment.data_file.empty() && admitted_name(experiment.data_file)) {
            path = cached_file(experiment.data_digest, experiment.data_file, experiment.data_digest);
            if (!path) path = adopt_legacy(experiment.data_digest, experiment.data_file);
        } else {
            path = adopt_legacy(experiment.data_digest, std::string());
        }
        if (!path) {
            try {
                if (!index) index = parse_index(read_index(bases, transport));
            } catch (const Unreachable& error) {
                unreachable += (unreachable.empty() ? "" : "; ") + experiment.collection_id + ": " +
                               (held_before ? std::string(kDamaged) : std::string()) + error.what();
                continue;
            }
            const Entry* entry = find(*index, experiment.collection_id);
            if (entry == nullptr || entry->files.empty())
                throw std::invalid_argument("experiment '" + experiment.name + "' links the collection entry '" +
                                            experiment.collection_id + "', which the collection does not list");
            // An entry of several files: the experiment's own file, by its name.
            auto listed = entry->files.begin();
            if (entry->files.size() > 1) {
                const std::string& own = experiment.data_file;
                listed = std::find_if(entry->files.begin(), entry->files.end(), [&](const File& f) {
                    return !own.empty() && (f.path == own || f.path.ends_with("/" + own));
                });
                if (listed == entry->files.end())
                    throw std::invalid_argument("experiment '" + experiment.name + "' links the collection entry '" +
                                                experiment.collection_id + "', which does not list its file '" +
                                                own + "'");
            }
            File file = *listed;
            file.sha256 = experiment.data_digest;  // the link's digest decides, not the index's
            std::string bytes;
            try {
                bytes = read_through(FileRead(bases, file), transport);
            } catch (const Unreachable& error) {
                unreachable += (unreachable.empty() ? "" : "; ") + experiment.collection_id + ": " +
                               (held_before ? std::string(kDamaged) : std::string()) + error.what();
                continue;
            }
            path = publish_file(experiment.data_digest, file_name(file), experiment.data_digest, bytes);
        }
        if (!experiment.data_member.empty()) project.linked_series_file = *path;
        read_linked_file(experiment, *path);
    }
    if (!unreachable.empty()) throw Unreachable("linked data not available offline: " + unreachable);
    // A linked scan's files (P4): from the cache when it holds exactly them, else from the collection entry's file
    // list, each checked against its digest and the list against the link's.
    if (const BraggPdExperiment* scan = linked_scan_experiment(project)) {
        if (scan->collection_id.empty())
            throw std::invalid_argument("experiment '" + scan->name +
                                        "' links a scan from a web address, which only the app reads so far");
        const std::string id = scan->collection_id;
        const bool held_before = cache_has_entry(scan->data_digest);
        const Entry* entry = nullptr;
        const auto entry_of = [&]() -> const Entry& {
            if (entry != nullptr) return *entry;
            if (!index) index = parse_index(read_index(bases, transport));
            entry = find(*index, id);
            if (entry == nullptr)
                throw std::invalid_argument("experiment '" + scan->name + "' links the collection entry '" + id +
                                            "', which the collection does not list");
            return *entry;
        };
        try {
        prepare_scan(
            project, [&] { return entry_members(entry_of()); },
            [&](const ListedFile& member) {
                MemberReply reply;
                const Entry& listed = entry_of();
                const auto file = std::find_if(listed.files.begin(), listed.files.end(), [&](const File& f) {
                    return f.path == member.name || f.path.ends_with("/" + member.name);
                });
                if (file == listed.files.end()) {
                    reply.error = "the collection entry does not list it";
                    return reply;
                }
                try {
                    reply.bytes = read_through(FileRead(bases, *file), transport);
                    reply.ok = true;
                } catch (const Unreachable& error) {
                    reply.error = error.what();
                    reply.outage = true;
                } catch (const std::exception& error) {
                    reply.error = error.what();
                }
                return reply;
            });
        } catch (const Unreachable& error) {
            std::string damage = held_before ? std::string(kDamaged) : std::string();
            if (held_before) {
                const std::vector<std::string> damaged = damaged_members(data_link(*scan));
                if (!damaged.empty()) {
                    std::string names;
                    for (const auto& name : damaged) names += (names.empty() ? "" : ", ") + name;
                    damage = "the data cache's copy of " + names + " does not match its SHA-256 checksum, and ";
                }
            }
            throw Unreachable("linked data not available offline: " + id + ": " + damage + error.what());
        }
    }
    // An HDF5 series' template point, from the file the project links.
    prepare_hdf5_series(project);
}

}  // namespace edi::online
