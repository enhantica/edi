// SPDX-License-Identifier: BSD-3-Clause
#include "edi/project_files.hpp"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <system_error>
#include <utility>

#include "edi/history.hpp"
#include "edi/io.hpp"
#include "edi/model.hpp"
#include "edi/online_fetch.hpp"
#include "edi/online_link.hpp"
#include "identity_bridge.hpp"
#include "whole_file.hpp"
#if __has_include("crysta/seen_documents.hpp")  // drop the guard when the pin moves
#include "crysta/seen_documents.hpp"
#endif

namespace edi {
namespace {

namespace fs = std::filesystem;

// One place has one name, whichever link leads to it.
std::string full_path(const std::string& place) {
    fs::path path = fs::absolute(fs::path(place)).lexically_normal();
    if (path.filename().empty()) path = path.parent_path();
    std::error_code error;
    const fs::path real = fs::weakly_canonical(path, error);
    return error ? path.string() : real.string();
}

// CR LF counts as LF, so a checkout or a sync that turns line ends changes nothing. Empty for a file that cannot be
// read, which equals no other.
std::string text_digest(const fs::path& file) {
#if __has_include("crysta/seen_documents.hpp")  // drop the guard when the pin moves
    const std::optional<std::string> text = detail::whole_file(file);
    return text ? crysta::document_digest(*text) : std::string();
#else
    const std::optional<std::string> text = detail::whole_file(file);
    if (!text) return {};
    if (text->find("\r\n") == std::string::npos) return online::sha256_hex(*text);
    std::string lines;
    lines.reserve(text->size());
    for (std::size_t at = 0; at < text->size(); ++at) {
        if (text->compare(at, 2, "\r\n") != 0) lines += (*text)[at];
    }
    return online::sha256_hex(lines);
#endif
}

// The texts of a project's folder that a save writes new.
std::map<std::string, std::string> folder_digests(const fs::path& root) {
#if __has_include("crysta/seen_documents.hpp")  // drop the guard when the pin moves
    return crysta::project_documents(root);
#else
    std::map<std::string, std::string> digests;
    const auto add = [&](const fs::path& file) {
        std::error_code error;
        if (fs::is_regular_file(file, error)) digests[file.lexically_relative(root).generic_string()] = text_digest(file);
    };
    add(root / "project.edi");
    for (const char* folder : {"structures", "experiments"}) {
        // A `.cif` beside a `.edi` of its name is not read, but a save takes it away.
        std::vector<std::string> beside;
        for (const std::string& file : detail::project_structure_files((root / folder).string(), &beside)) add(file);
        for (const std::string& file : beside) add(file);
    }
    add(root / "analysis" / "analysis.edi");
    add(root / "reports" / "report.edi");
    return digests;
#endif
}

// The note to keep once the files of `now` are known. A folder's note takes the archive's along: `edi fit` on one file
// saves into the unpacked folder first, and the archive written after it is still the one to compare (ADR-0137).
std::shared_ptr<const ProjectFiles> beside_archive(const std::shared_ptr<const ProjectFiles>& known,
                                                   std::shared_ptr<const ProjectFiles> now) {
    if (!known || !now || now->one_file) return now;
    const std::shared_ptr<const ProjectFiles>& archive = known->one_file ? known : known->archive;
    if (!archive || now->archive == archive) return now;
    auto both = std::make_shared<ProjectFiles>(*now);
    both->archive = archive;
    return both;
}

// What is known of `place`: the project's folder, or the archive beside it.
std::shared_ptr<const ProjectFiles> known_at(const std::shared_ptr<const ProjectFiles>& known,
                                             const std::string& place) {
    if (!known) return nullptr;
    if (known->place == place) return known;
    return known->archive && known->archive->place == place ? known->archive : nullptr;
}

}  // namespace

std::shared_ptr<const ProjectFiles> read_project_files(const std::string& place) {
    auto files = std::make_shared<ProjectFiles>();
    files->place = full_path(place);
    const fs::path root(files->place);
    std::error_code error;
    if (fs::is_regular_file(root, error)) {
        files->one_file = true;
        files->digests[root.filename().string()] = online::file_sha256(root.string());
    } else {
        files->digests = folder_digests(root);
    }
    return files;
}

std::vector<std::string> changed_files(const ProjectFiles& before, const ProjectFiles& now) {
    std::vector<std::string> names;
    for (const auto& [name, digest] : now.digests) {
        const auto found = before.digests.find(name);
        if (found == before.digests.end() || digest.empty() || found->second != digest) names.push_back(name);
    }
    return names;
}

void remember_project_files(const Project& project, const std::string& place) {
    std::shared_ptr<const ProjectFiles> now = read_project_files(place);
    if (now->one_file) {
        now = detail::with_members(project, *now);
        detail::forget_own_files(link_folder(project));
    }
    project.link()->files = beside_archive(project.link()->files, std::move(now));
}

void remember_project_file(const Project& project, const std::string& place, const std::string& name) {
    const std::shared_ptr<const ProjectFiles>& known = project.link()->files;
    if (!known || known->place != full_path(place)) return;
    auto files = std::make_shared<ProjectFiles>(*known);
    files->digests[name] = text_digest(fs::path(files->place) / fs::path(name));
    project.link()->files = std::move(files);
}

std::vector<std::string> files_changed_elsewhere(const Project& project, const std::string& place,
                                                 std::shared_ptr<const ProjectFiles>* now) {
    const std::shared_ptr<const ProjectFiles> known = known_at(project.link()->files, full_path(place));
    if (!known) return {};
    const std::shared_ptr<const ProjectFiles> there = read_project_files(place);
    if (now != nullptr) *now = there;
    return changed_files(*known, *there);
}

void accept_project_files(const Project& project, std::shared_ptr<const ProjectFiles> seen) {
    if (!seen) return;
    const std::shared_ptr<const ProjectFiles> known = project.link()->files;
    if (seen->one_file) {
        auto note = std::make_shared<ProjectFiles>(*seen);
        if (!note->held.empty()) {  // written by edi
            note->data = detail::data_places(project);
            detail::forget_own_files(link_folder(project));
        } else if (const ProjectFiles* earlier = !known || known->one_file ? known.get() : known->archive.get()) {
            // Another program's file: the project's files are still those of the archive it was read from.
            note->members = earlier->members;
            note->held = earlier->held;
            note->data = earlier->data;
        }
        seen = std::move(note);
    }
    project.link()->files = beside_archive(known, std::move(seen));
}

std::string named_files(const std::vector<std::string>& names) {
    constexpr std::size_t named = 3;
    std::string text;
    for (std::size_t index = 0; index < std::min(names.size(), named); ++index) {
        text.append(index == 0 ? "" : ", ").append(names[index]);
    }
    if (names.size() > named) text += " and " + std::to_string(names.size() - named) + " more";
    return text;
}

void require_unchanged_files(const Project& project, const std::string& place, const std::string& advice) {
    const std::vector<std::string> changed = files_changed_elsewhere(project, place);
    if (changed.empty()) return;
    throw ChangedElsewhere("the project was not saved: another program changed " + named_files(changed) +
                               " since the project was opened or last saved.",
                           advice);
}

}  // namespace edi
