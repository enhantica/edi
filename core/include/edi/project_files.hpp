// SPDX-License-Identifier: BSD-3-Clause
// What a project's files held when edi last read or wrote them, so a save notices another program's changes (ADR-0137).
#ifndef EDI_PROJECT_FILES_HPP
#define EDI_PROJECT_FILES_HPP

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace edi {

class Project;

/// The files a save writes at one place, a project's folder or its archive, by content: a file only touched, one whose
/// line ends a checkout turned, or a drive with coarse times makes no difference.
struct ProjectFiles {
    std::string place;                           ///< the folder or the archive, in full
    std::string named;                           ///< the same as it was given, any link on the way in it
    std::map<std::string, std::string> digests;  ///< the SHA-256 of each by its name; empty for one that cannot be read
    bool one_file = false;                       ///< `place` is an archive
    /// Of a folder: the note of the archive the project was opened from or last saved to. The project works in a
    /// folder of edi's own, and a save into that folder, as a fit's, is no save of the archive.
    std::shared_ptr<const ProjectFiles> archive;
    std::vector<std::string> members;  ///< of an archive: the files of the project in it, relative to the project
};

/// The files at `place` now: of a folder project.edi, the structure and experiment files, analysis/analysis.edi and
/// reports/report.edi; an archive is one file. A fit's results and a scan's files are not among them: a save carries
/// what is on the disk.
std::shared_ptr<const ProjectFiles> read_project_files(const std::string& place);

/// The names that differ or are new in `now`. A file that is gone is no loss: the save writes it again.
std::vector<std::string> changed_files(const ProjectFiles& before, const ProjectFiles& now);

/// Notes that `project` and the files at `place` agree now. Every load and every save of edi's own calls it. The note
/// of a folder keeps the one of the project's archive beside it; the note of an archive stands alone.
void remember_project_files(const Project& project, const std::string& place);
/// The same for the one file `name` of the project's folder `place`, written alone.
void remember_project_file(const Project& project, const std::string& place, const std::string& name);

/// The files at `place`, the project's folder or its archive, another program changed since `project` was read from
/// there or last saved there; none for a place the project was never at. `now`, when given, receives the files as
/// they are there.
std::vector<std::string> files_changed_elsewhere(const Project& project, const std::string& place,
                                                 std::shared_ptr<const ProjectFiles>* now = nullptr);
/// `written` is the note of the copy of `project` a fit ran on, which wrote files of the project: `project` takes it,
/// unless a save or a load of its own has replaced `since`, the note it had when the copy was made.
void take_project_files(const Project& project, const std::shared_ptr<const ProjectFiles>& since,
                        std::shared_ptr<const ProjectFiles> written);
/// The user chose to save over the files as they were in `seen`: a later change is asked about again.
void accept_project_files(const Project& project, std::shared_ptr<const ProjectFiles> seen);

/// The measured files that `project` reads and its archive held, but that are gone from the folder edi unpacked it into:
/// a save would leave them out, and a scan would be fitted without them. `noted` is the open project when `project` is a
/// copy that is saved. None for a project in a folder of the user's own.
std::vector<std::string> missing_measured_files(const Project& project, const Project& noted);
/// The same as text, such as "the measured file data/a.dat" or "the measured files a.dat, b.dat"; empty for none.
std::string missing_measured_text(const Project& project, const Project& noted);
/// The same with the scan results that were lost (lost_scan_results), for a save.
std::string missing_files_text(const Project& project, const Project& noted);
/// Before the archive of `project` is written again: IoError when that would remove any of these files from it.
void require_project_files(const Project& project, const Project& noted);

/// The first three names and how many more there are, for a message.
std::string named_files(const std::vector<std::string>& names);

/// Before any save: throws IoError naming both places when the project's path led to another one as it was last read or
/// saved there, a link on the way turned to something else since. A project without a path is never refused.
void require_same_place(const Project& project);

/// Throws IoError naming the files another program changed at `place`; `advice` ends the message.
void require_unchanged_files(const Project& project, const std::string& place, const std::string& advice);

}  // namespace edi

#endif
