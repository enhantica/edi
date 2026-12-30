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
    std::map<std::string, std::string> digests;  ///< the SHA-256 of each by its name; empty for one that cannot be read
    bool one_file = false;                       ///< `place` is an archive
    /// Of a folder: the note of the archive the project was opened from or last saved to. The project works in a
    /// folder of edi's own, and a save into that folder, as a fit's, is no save of the archive.
    std::shared_ptr<const ProjectFiles> archive;
    /// Of an archive: the files of the project in it, relative to the project, the SHA-256 it had when they were listed,
    /// and the data files and scan folders inside the project that the project read then (bring_back_files).
    std::vector<std::string> members;
    std::string held;
    std::vector<std::string> data;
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
/// The user chose to save over the files as they were in `seen`: a later change is asked about again.
void accept_project_files(const Project& project, std::shared_ptr<const ProjectFiles> seen);

/// A project opened from an archive, or saved to one, works in a temporary folder of edi's own, where the system may
/// remove files while it is open. Each file of the archive (ProjectFiles::members) that is missing there comes back from
/// the archive, while that is still the file it was. Not brought back: what a save writes itself, what edi took away
/// (note_own_files), and data the project read then and reads no more. Answers the files that are nowhere, those edi
/// wrote since included. Nothing for a project in a folder of the user's.
std::vector<std::string> bring_back_files(const Project& project);
/// The same before a save, which is refused when a file is nowhere: IoError, with nothing written.
void require_project_files(const Project& project);
/// edi wrote or took away these files of the project's folder `folder` (names in it, or full paths): until the next save
/// of the archive its copies of them are out of date.
void note_own_files(const std::string& folder, const std::vector<std::string>& written,
                    const std::vector<std::string>& removed);

/// The first three names and how many more there are, for a message.
std::string named_files(const std::vector<std::string>& names);

/// Throws IoError naming the files another program changed at `place`; `advice` ends the message.
void require_unchanged_files(const Project& project, const std::string& place, const std::string& advice);

namespace detail {
/// The note of the archive `file` with the names of its files and the data `project` reads.
std::shared_ptr<const ProjectFiles> with_members(const Project& project, const ProjectFiles& file);
/// The data files and scan folders inside the project's folder that `project` reads, relative to it.
std::vector<std::string> data_places(const Project& project);
/// The archive was saved: its copies are the newest (note_own_files).
void forget_own_files(const std::string& folder);
/// Notes, when it ends, what a fit wrote and took away in `analysis/` of the project's folder.
class OwnResults {
public:
    explicit OwnResults(std::string folder);
    ~OwnResults();
    OwnResults(const OwnResults&) = delete;
    OwnResults& operator=(const OwnResults&) = delete;
    OwnResults(OwnResults&&) = delete;
    OwnResults& operator=(OwnResults&&) = delete;

private:
    std::string folder_;
    std::map<std::string, std::string> before_;
};
}  // namespace detail

}  // namespace edi

#endif
