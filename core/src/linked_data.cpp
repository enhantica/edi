// SPDX-License-Identifier: BSD-3-Clause
#include "edi/linked_data.hpp"

#include <optional>
#include <stdexcept>

#include "edi/io.hpp"
#include "edi/model.hpp"
#include "edi/online_link.hpp"
#include "edi/safe_names.hpp"

namespace edi::online {

void fill_linked_data(Project& project, const std::vector<std::string>& sources, const Transport& transport) {
    std::optional<Index> index;
    std::vector<std::string> bases = sources;
    std::string unreachable;
    for (auto& held : project.experiments) {
        BraggPdExperiment& experiment = *held;
        if (experiment.collection_id.empty() || holds_measured_data(experiment)) continue;
        if (!is_digest(experiment.data_digest))
            throw std::invalid_argument("experiment '" + experiment.name +
                                        "' links a collection entry without a SHA-256 digest");
        std::optional<std::string> path;
        // The file's own name comes with the project; the index is read only for a file the cache lacks.
        if (!experiment.data_file.empty() && admitted_name(experiment.data_file)) {
            path = cached_file(experiment.data_digest, experiment.data_file, experiment.data_digest);
            if (!path) path = adopt_legacy(experiment.data_digest, experiment.data_file);
        }
        if (!path) {
            try {
                if (!index) index = parse_index(read_index(bases, transport));
            } catch (const Unreachable& error) {
                unreachable += (unreachable.empty() ? "" : "; ") + experiment.collection_id + ": " + error.what();
                continue;
            }
            const Entry* entry = find(*index, experiment.collection_id);
            if (entry == nullptr || entry->files.empty())
                throw std::invalid_argument("experiment '" + experiment.name + "' links the collection entry '" +
                                            experiment.collection_id + "', which the collection does not list");
            File file = entry->files.front();
            file.sha256 = experiment.data_digest;  // the link's digest decides, not the index's
            std::string bytes;
            try {
                bytes = read_through(FileRead(bases, file), transport);
            } catch (const Unreachable& error) {
                unreachable += (unreachable.empty() ? "" : "; ") + experiment.collection_id + ": " + error.what();
                continue;
            }
            path = publish_file(experiment.data_digest, file_name(file), experiment.data_digest, bytes);
        }
        read_linked_file(experiment, *path);
    }
    if (!unreachable.empty()) throw Unreachable("linked data not available offline: " + unreachable);
}

}  // namespace edi::online
