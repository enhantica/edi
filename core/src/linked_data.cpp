// SPDX-License-Identifier: BSD-3-Clause
#include "edi/linked_data.hpp"

#include <algorithm>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

#include "edi/io.hpp"
#include "edi/model.hpp"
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
}  // namespace

void fill_linked_data(Project& project, const std::vector<std::string>& sources, const Transport& transport) {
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
            throw Unreachable("linked data not available offline: " + id + ": " +
                              (held_before ? std::string(kDamaged) : std::string()) + error.what());
        }
    }
    // An HDF5 series' template point, from the file the project links.
    prepare_hdf5_series(project);
}

}  // namespace edi::online
