// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <map>
#include <optional>
#include <memory>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "edi/io.hpp"
#include "edi/project_files.hpp"
#include "edi/safe_names.hpp"

// A project's `.zip` archive (edi ADR-0052): one archive of the whole project folder, its members
// named relative to the folder, so every surface writes the same archive and reads every other's.
// The desktop app, the web app, the command line and Python all use these functions.

namespace edi {

class Project;

/// Whether a stored copy of a project leaves out `relative` (a path inside it, '/'-separated): any part with a
/// hidden name (edi/safe_names.hpp), `__pycache__` or `build`, and `.pyc` and `.edi-staged` files (ADR-0052). A .zip, a browser place
/// and a download store the same members, and a save plans and checks what they store by this one rule.
bool stored_member_excluded(const std::string& relative);

/// Whether a file name is one that only macOS or Windows writes into a folder, by itself: view settings, thumbnails and
/// a file's attributes. Nothing of the user is in them, so no message names them and none stops a save.
bool system_file(const std::string& name);

// The files a project archive holds, as archive member names ('/'-separated, relative to
// `directory`), sorted: every regular file under the folder except build and cache files: hidden
// names (edi/safe_names.hpp) in any part of the path, `build` and `__pycache__` folders, compiled Python
// (`*.pyc`) and a save's staged files (`*.edi-staged`). Throws IoError when `directory` is not a
// directory.
std::vector<std::string> project_archive_members(const std::string& directory);

// The archive of the project folder `directory`, as bytes. Each member is deflated and carries its
// file's modification time. Throws IoError when a file cannot be read.
// A member in `replaced` is stored as the text given there.
std::string project_archive_bytes(const std::string& directory);
std::string project_archive_bytes(const std::string& directory, const std::map<std::string, std::string>& replaced);

// An archive of the given members (name, bytes), in that order, each deflated: what the browser
// downloads when it hands over several files at once. Throws IoError.
std::string archive_bytes(const std::vector<std::pair<std::string, std::string>>& members);

// Write the archive of the project folder `directory` to `archive`, replacing it: a .zip, or an HDF5 project
// when `archive` ends in `.h5` (ADR-0130). Refuses an archive inside the folder. Throws IoError.
void write_project_archive(const std::string& directory, const std::string& archive);
// The same for the open `project`, whose checksums of its linked files are kept where the folder's text records none
// (ADR-0069).
void write_project_archive(const std::string& directory, const std::string& archive, const Project& project);

// Unpack an archive's bytes into `target` (created when absent) and return the project folder in
// it: `target` when `project.edi` is at the archive's top, or its one top folder holding
// `project.edi`. Every member name must be admitted by safe_relative_path (edi/safe_names.hpp)
// under `rule` before anything is written, or the whole archive refuses: the project grammar for an
// archive the user opens, the collection grammar for one a collection serves. A link is not unpacked, and neither is a
// hidden member (any part of its name is hidden, edi/safe_names.hpp), which no archive edi writes holds; `on_warning` gets one
// message naming the hidden files left out. What macOS and Windows add by themselves (`__MACOSX`, `Thumbs.db`) is left
// out without one. Every directory,
// open, write, flush and close is checked. `target` must be absent or empty; on any failure it is
// emptied again before the IoError naming the member is thrown, so no partial project is left behind.
std::string unpack_project_archive(std::string_view bytes, const std::string& target,
                                   NameRule rule = NameRule::project, const WarningSink& on_warning = {});

// Whether `path` names a project archive: a regular file whose name ends in `.zip`, or `.h5` for a project saved as
// HDF5 (ADR-0130), in any case.
bool is_project_archive(const std::string& path);
/// Whether the file at `path` is itself a project, as an open finds one, and nothing else: its list of members has
/// `project.edi` at the top, or in its one top folder with no file beside that. False for a file of another kind.
/// IoError when the list of a `.zip` cannot be read or takes more than 64 MiB, and for a damaged HDF5 file.
bool holds_project(const std::string& path);

// Unpack the project archive at `path` into `target` as unpack_project_archive does, under the project grammar: a
// `.zip`'s members, or the files an HDF5 project holds in `/entry/edi_project`. Throws IoError.
std::string unpack_project_file(const std::string& path, const std::string& target,
                                const WarningSink& on_warning = {});

/// The same into a new folder of edi's own, for a project that is opened: in the user's state folder (`EDI_WORK_DIR`,
/// when set), which no system cleans while a project is open, or a temporary one where that cannot be written (ADR-0052).
std::string unpack_project_to_open(const std::string& path, const WarningSink& on_warning = {});

/// After a save to an archive from the stage `folder`, which `project` works in from now on: moves it to such a folder
/// too and returns its new place. It stays where it is when that fails or when a relative link leads out of it.
std::string keep_working_folder(Project& project, const std::string& folder);

/// The files of a scan's results in the project folder `folder`, relative to it, with their times.
using ScanResultFiles = std::map<std::string, std::filesystem::file_time_type>;
ScanResultFiles scan_result_files(const std::string& folder);
/// The scan results in `folder`, an opened archive's, are as edi read or wrote them last: after an open, a run, a Reset or
/// a save. Those in `lost` stay lost. Nothing for a folder of the user's.
void note_scan_results(const std::string& folder, const std::vector<std::string>& lost = {});
/// Those noted that are gone, by nothing edi did: a save of the archive would lose them.
std::vector<std::string> lost_scan_results(const std::string& folder);

/// The scan's folder relative to the project's, spelled as on the disk and in the archive (`Scans/` where the project
/// declares `scans` on Windows or Mac), empty for the project's own. Taken from the archive's `members`, or from the disk,
/// at the first call that finds the folder, and the same from then on, whatever the folder is later.
std::string archived_scan_folder(const Project& project, const std::vector<std::string>& members);

/// The files of the project in the archive at `path`, relative to the project, read from the archive's list alone. None
/// when it cannot be read.
std::vector<std::string> project_members_in(const std::string& path);

/// The files an opened archive holds beside its project's folder, for a message: the first three names and how many
/// more there are. Empty when it holds none, or when `folder` is not the one it was unpacked into. A save writes the
/// project's folder only, so rewriting that archive would remove them (ADR-0052).
std::string files_beside_project(const std::string& folder);
/// The same for a `.zip` given as its bytes, read from its list of members only. Empty for anything but a `.zip` with a
/// project in a top folder.
std::string files_beside_project_in(std::string_view zip);
/// The user agreed to lose them: the next save rewrites the archive without asking again.
void drop_files_beside_project(const std::string& folder);

// The links of the copied project folder `folder`, which still read as they did in the folder `from`, made to read
// the same from `folder`. Throws IoError.
void relink_project_folder(const std::string& folder, const std::string& from);

/// The data folder that the saved scan results in the project folder `folder` name, as they spell it, if any.
std::optional<std::string> scan_results_folder(const std::string& folder);

/// Whether the saved results in the project folder `folder` name the scan's data folder `data_dir`, both read from
/// `root`, however either is spelled.
bool scan_results_name(const std::string& folder, const std::string& root, const std::string& data_dir);

/// The rows of a scan's results in the project at `folder` name its data folder `data` from now on: a save copied the
/// files there, or wrote the project with another spelling of the folder. The results files it changed, relative to the
/// project. Ask scan_results_name first: rows of another folder are never to take this name.
std::vector<std::string> move_scan_results(const std::string& folder, const std::string& data);

// A new, empty directory under the system's temporary directory; `kind` starts its name, which also carries this
// process's id. Each one this process makes is removed when the process ends normally.
std::string fresh_archive_directory(const std::string& kind);

// Remove the temporary directory fresh_archive_directory made that holds `path` (an unpacked
// project may sit in its one top folder); nothing for any other path.
void remove_archive_directory(const std::string& path);

namespace detail {
/// Same recorded temporary owner beside an explicitly chosen native destination;
/// its child holds engine sidecars, never a reservation of the final path.
std::string fresh_archive_directory_at(const std::string& kind, const std::string& parent);
/// Same native encoder with an exclusively owned temporary and no-replace final.
void write_project_archive_fresh(const std::string& directory, const std::string& archive);
/// `source`: the project's own folder or archive. The new archive takes its mode, no more open than the umask allows,
/// readable and writable by its owner and run by nobody, and its group as a new folder does (set_new_folder_access).
/// What was written, for accept_project_files.
std::shared_ptr<const ProjectFiles> write_project_archive_fresh(const std::string& directory, const std::string& archive, const Project& project,
                                 const std::string& source = {});
/// The archive over the file at `archive` that `seen` (read_project_files) was read from when the user confirmed it.
/// What was written, for accept_project_files. NameTakenError, with nothing replaced, when that file changed since or is
/// gone, a link is there, or a stopped save keeps its project beside it. The earlier file stays as `kept`, a free name
/// beside it: a second name of the same file, or a copy where the disk has none; without it nothing is replaced. It
/// stays also when the replacing fails: IoError names it.
std::shared_ptr<const ProjectFiles> write_project_archive_over(const std::string& directory, const std::string& archive,
                                                               const Project& project, const ProjectFiles& seen,
                                                               const std::string& kept);
/// Publish a child of an existing recorded temporary root atomically to a fresh
/// final name. Refuses any final collision; owns no user destination reservation.
void publish_fresh_project_path(const std::string& staged, const std::string& target);
/// Something has the name a new project folder or archive was to get.
class NameTakenError : public IoError {
public:
    using IoError::IoError;
};
/// The drive has no rename that refuses a taken name.
class NoReplaceUnsupportedError : public IoError {
public:
    using IoError::IoError;
};
/// Rename `from` to `to`, refusing (NameTakenError) when anything already exists at `to`: what a save publishes never
/// replaces something made meanwhile. A drive that cannot promise that is refused too (NoReplaceUnsupportedError).
void rename_directory_no_replace(const std::string& from, const std::string& to);
/// Who may open the new project folder `made`, by the rule of every save (ADR-0137): a copy takes the mode and group
/// of the project folder `source`, no more open than the umask allows, and its owner may write; a folder that hands its
/// own group on (set-group-ID) decides the group. Where the group cannot be given, the folder's own gets no more than
/// every user has. With an empty `source`, a project that had no folder, it gets the usual mode. `place` is the folder it
/// will be moved to, when that is not the one it is in.
void set_new_folder_access(const std::string& made, const std::string& source, const std::string& place = {});
/// The project's own folder, as the `source` above for a folder of its content; empty for a project that has none:
/// one never saved, opened from an archive or working in a temporary folder of edi's own.
std::string own_project_folder(const Project& project);
/// App cleanup needs the actual recorded ancestor remove_archive_directory would
/// remove, not merely the supplied descendant. Read-only; no new cleanup owner.
std::string archive_directory_root(const std::string& path);
}


/// Whether `path` is in one of the folders edi unpacks archives in.
bool in_archive_directories(const std::string& path);

// Remove what a crash left behind on this computer: a directory edi made and marked, whose lock no process holds and that
// nothing was written in for 30 days, since it may hold the results of a scan. A process does so before it makes its first one.
void remove_stale_archive_directories();

}  // namespace edi
