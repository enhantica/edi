// SPDX-License-Identifier: BSD-3-Clause
// ADR-0052: an archive of a project holds no hidden file (any part of its name starting with '.'),
// so opening one leaves such members out and names them. The expected folders are written by hand
// from that rule.
#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "edi/io.hpp"
#include "edi/nexus.hpp"
#include "edi/project_archive.hpp"

namespace {

namespace fs = std::filesystem;
using Files = std::map<std::string, std::string>;

struct Folder {
    fs::path path = fs::temp_directory_path() /
                    ("edi-hidden-members-" + std::to_string(std::random_device{}()));
    Folder() { fs::create_directories(path); }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    ~Folder() {
        std::error_code error;
        fs::remove_all(path, error);
    }
};

void put(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

Files files_in(const fs::path& folder) {
    Files found;
    for (const auto& entry : fs::recursive_directory_iterator(folder)) {
        if (!entry.is_regular_file()) continue;
        std::ifstream in(entry.path(), std::ios::binary);
        found[entry.path().lexically_relative(folder).generic_string()] =
            std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    return found;
}

const std::string kProject = "_edi.schema_version 3\n\n_metadata.name t\n";

const std::vector<std::pair<std::string, std::string>> kMembers{
    {"project.edi", kProject},
    {".private", "a"},
    {".notes/plan.txt", "b"},
    {"analysis/.draft", "c"},
    {"analysis/.old/run/results.csv", "d"},
    {"notes/a.b.txt", "a point inside a name is no hidden file"},
    {"notes/end.", ""},
};

// Every member but the last, whose name no archive may hold.
std::vector<std::pair<std::string, std::string>> members() {
    return {kMembers.begin(), kMembers.end() - 1};
}

const Files kKept{{"project.edi", kProject},
                  {"notes/a.b.txt", "a point inside a name is no hidden file"}};

// The warnings of opening an archive of `stored`.
std::string open_warnings(const Folder& folder,
                          const std::vector<std::pair<std::string, std::string>>& stored) {
    const std::string file = (folder.path / "project.zip").string();
    put(file, edi::archive_bytes(stored));
    std::string text;
    (void)edi::load_project(
        file, edi::ProjectLoadMode::Construction,
        edi::WarningSink([&text](const std::string& warning) { text += warning + "\n"; }));
    return text;
}

}  // namespace

TEST_CASE("a zip archive unpacks without its hidden members") {
    const Folder folder;
    const std::string target = (folder.path / "unpacked").string();
    CHECK_MESSAGE(edi::unpack_project_archive(edi::archive_bytes(members()), target) == target,
                  "The project opens from the folder that was asked for");
    CHECK_MESSAGE(files_in(target) == kKept,
                  "Every member but the hidden ones is unpacked unchanged");
}

TEST_CASE("a project in the archive's one top folder unpacks beside hidden ones") {
    const Folder folder;
    const std::string target = (folder.path / "unpacked").string();
    const std::string bytes = edi::archive_bytes(
        {{"lab6/project.edi", "p"}, {"lab6/.draft", "a"}, {".trash/project.edi", "b"}});
    CHECK_MESSAGE(
        fs::path(edi::unpack_project_archive(bytes, target)) == fs::path(target) / "lab6",
        "The hidden folder does not count as a second top folder");
    CHECK_MESSAGE(files_in(target) == (Files{{"lab6/project.edi", "p"}}),
                  "Only the project's own file is unpacked");
}

TEST_CASE("an HDF5 project unpacks without its hidden members") {
    if (!edi::nexus::available()) return;
    const Folder folder;
    std::vector<std::string> names;
    for (const auto& [name, text] : members()) {
        put(folder.path / "project" / name, text);
        names.push_back(name);
    }
    const std::string file = (folder.path / "project.h5").string();
    edi::nexus::write_project_h5((folder.path / "project").string(), names, file);
    const std::string target = (folder.path / "unpacked").string();
    CHECK_MESSAGE(edi::unpack_project_file(file, target) == target,
                  "The project opens from the folder that was asked for");
    CHECK_MESSAGE(files_in(target) == kKept,
                  "The same members are left out as from a zip archive");
}

TEST_CASE("files the system adds by itself are left out without a warning") {
    const Folder folder;
    std::vector<std::pair<std::string, std::string>> stored{members().front()};
    for (const char* name :
         {".DS_Store", "notes/._plan.txt", "__MACOSX/lab6/x.txt", ".AppleDouble/x",
          ".Spotlight-V100/x", ".Trashes/501/x", ".fseventsd/x", "notes/desktop.ini",
          "notes/Thumbs.db", "Desktop.ini"})
        stored.emplace_back(name, "x");
    stored.emplace_back("notes/plan._1.txt", "kept");
    const std::string target = (folder.path / "unpacked").string();
    CHECK_MESSAGE(edi::unpack_project_archive(edi::archive_bytes(stored), target) == target,
                  "The project opens from the folder that was asked for");
    CHECK_MESSAGE(
        files_in(target) == (Files{{"project.edi", kProject}, {"notes/plan._1.txt", "kept"}}),
        "Files the system adds are left out, and a point inside a name is kept");
    CHECK_MESSAGE(open_warnings(folder, stored).find("left out") == std::string::npos,
                  "Nobody put these files there, so no warning names them");
}

TEST_CASE("an archive whose only folder starts with a point says why it does not open") {
    const Folder folder;
    const std::string target = (folder.path / "unpacked").string();
    std::string refusal;
    try {
        (void)edi::unpack_project_archive(edi::archive_bytes({{".lab6/project.edi", kProject}}),
                                          target);
    } catch (const edi::IoError& error) {
        refusal = error.what();
    }
    CHECK_MESSAGE(refusal.find("in the folder '.lab6'") != std::string::npos,
                  "The refusal names the hidden folder that holds the project");
    CHECK_MESSAGE(refusal.find("rename it without the '.'") != std::string::npos,
                  "The refusal says to rename the folder without its point");
    CHECK_MESSAGE((!fs::exists(target) || fs::is_empty(target)),
                  "A refused archive leaves no file behind");
}

TEST_CASE("a name that is not plain still refuses the whole archive") {
    const Folder folder;
    const std::string target = (folder.path / "unpacked").string();
    CHECK_THROWS_AS_MESSAGE(edi::unpack_project_archive(edi::archive_bytes(kMembers), target),
                            edi::IoError,
                            "A name that ends with a point refuses the whole archive");
    CHECK_THROWS_AS_MESSAGE(
        edi::unpack_project_archive(
            edi::archive_bytes({{"project.edi", "p"}, {".x/../../y", "a"}}), target),
        edi::IoError, "A hidden member with a path out of the folder is refused, not left out");
    CHECK_MESSAGE((!fs::exists(target) || fs::is_empty(target)),
                  "A refused archive leaves no file behind");
}

TEST_CASE("opening an archive names the hidden files it left out") {
    const Folder folder;
    CHECK_MESSAGE(
        open_warnings(folder, members())
                .find("left out: .private, .notes/plan.txt, analysis/.draft and 1 more\n") !=
            std::string::npos,
        "The warning names the first three hidden files and counts the rest");
    CHECK_MESSAGE(open_warnings(folder, {members().front()}).find("left out") == std::string::npos,
                  "An archive without hidden files gives no such warning");
}
