// SPDX-License-Identifier: BSD-3-Clause
// The files a .zip holds beside its project's folder, which a save into it would remove
// (ADR-0052).
#include <doctest/doctest.h>

#include <string>
#include <utility>
#include <vector>

#include "edi/project_archive.hpp"

TEST_CASE("a zip names the files beside its project's folder") {
    const auto beside = [](const std::vector<std::string>& names) {
        std::vector<std::pair<std::string, std::string>> members;
        for (const std::string& name : names) members.emplace_back(name, "text");
        return edi::files_beside_project_in(edi::archive_bytes(members));
    };
    CHECK_MESSAGE(beside({"lbco/project.edi", "lbco/notes.txt", "b.xye", "README.txt"}) ==
                      "README.txt, b.xye",
                  "The files beside the project's folder are named in order");
    CHECK_MESSAGE(beside({"5", "4", "3", "2", "1", "lbco/project.edi"}) == "1, 2, 3 and 2 more",
                  "The first three files are named and the others counted");
    // What a system adds by itself is nobody's file.
    CHECK_MESSAGE(beside({"lbco/project.edi", ".DS_Store", "._lbco", "Thumbs.db", "desktop.ini",
                          "__MACOSX/._lbco"})
                      .empty(),
                  "Files that a system adds by itself are not named");
    // With project.edi at the top every file is the project's.
    CHECK_MESSAGE(beside({"project.edi", "README.txt", "old/project.edi"}).empty(),
                  "With the project at the top every file belongs to it");
    // No project: nothing is said about an archive edi would not open.
    CHECK_MESSAGE(beside({"README.txt", "lbco/old/project.edi"}).empty(),
                  "An archive that holds no project at its place names no file");
    CHECK_MESSAGE(edi::files_beside_project_in("").empty(),
                  "An empty text names no file beside a project");
    CHECK_MESSAGE(edi::files_beside_project_in("not an archive").empty(),
                  "A text that is no archive names no file");
}
