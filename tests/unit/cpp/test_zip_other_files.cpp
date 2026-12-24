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
    INFO("the first three names in order, and how many more there are");
    CHECK(beside({"lbco/project.edi", "lbco/notes.txt", "b.xye", "README.txt"}) ==
          "README.txt, b.xye");
    CHECK(beside({"5", "4", "3", "2", "1", "lbco/project.edi"}) == "1, 2, 3 and 2 more");
    // What a system adds by itself is nobody's file.
    CHECK(beside({"lbco/project.edi", ".DS_Store", "._lbco", "Thumbs.db", "desktop.ini",
                  "__MACOSX/._lbco"})
              .empty());
    // With project.edi at the top every file is the project's.
    CHECK(beside({"project.edi", "README.txt", "old/project.edi"}).empty());
    // No project: nothing is said about an archive edi would not open.
    CHECK(beside({"README.txt", "lbco/old/project.edi"}).empty());
    CHECK(edi::files_beside_project_in("").empty());
    CHECK(edi::files_beside_project_in("not an archive").empty());
}
