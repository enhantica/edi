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
    INFO("the folder holds every member but the hidden ones, unchanged");
    CHECK(edi::unpack_project_archive(edi::archive_bytes(members()), target) == target);
    CHECK(files_in(target) == kKept);
}

TEST_CASE("a project in the archive's one top folder unpacks beside hidden ones") {
    const Folder folder;
    const std::string target = (folder.path / "unpacked").string();
    const std::string bytes = edi::archive_bytes(
        {{"lab6/project.edi", "p"}, {"lab6/.draft", "a"}, {".trash/project.edi", "b"}});
    INFO("a hidden folder does not count as a second top folder");
    CHECK(fs::path(edi::unpack_project_archive(bytes, target)) == fs::path(target) / "lab6");
    CHECK(files_in(target) == Files{{"lab6/project.edi", "p"}});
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
    INFO("the same rule as for a .zip");
    CHECK(edi::unpack_project_file(file, target) == target);
    CHECK(files_in(target) == kKept);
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
    INFO("nobody put these there, so nobody is told");
    CHECK(edi::unpack_project_archive(edi::archive_bytes(stored), target) == target);
    CHECK(files_in(target) == Files{{"project.edi", kProject}, {"notes/plan._1.txt", "kept"}});
    CHECK(open_warnings(folder, stored).find("left out") == std::string::npos);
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
    INFO("the message names the folder and what to do, and nothing is left behind");
    CHECK(refusal.find("in the folder '.lab6'") != std::string::npos);
    CHECK(refusal.find("rename it without the '.'") != std::string::npos);
    CHECK((!fs::exists(target) || fs::is_empty(target)));
}

TEST_CASE("a name that is not plain still refuses the whole archive") {
    const Folder folder;
    const std::string target = (folder.path / "unpacked").string();
    INFO("a hidden member with a path out of the folder is refused, not left out");
    CHECK_THROWS_AS(edi::unpack_project_archive(edi::archive_bytes(kMembers), target),
                    edi::IoError);
    CHECK_THROWS_AS(edi::unpack_project_archive(
                        edi::archive_bytes({{"project.edi", "p"}, {".x/../../y", "a"}}), target),
                    edi::IoError);
    CHECK((!fs::exists(target) || fs::is_empty(target)));
}

TEST_CASE("opening an archive names the hidden files it left out") {
    const Folder folder;
    INFO("the first three names and how many more, and no word when there are none");
    CHECK(open_warnings(folder, members())
              .find("left out: .private, .notes/plan.txt, analysis/.draft and 1 more\n") !=
          std::string::npos);
    CHECK(open_warnings(folder, {members().front()}).find("left out") == std::string::npos);
}
