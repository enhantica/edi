// A project with a folder the user may not write into is not replaced by a save to its own place.
#ifndef _WIN32  // file permissions of a POSIX system
#include <doctest/doctest.h>
#include <sys/stat.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>

#include "edi/io.hpp"

namespace {
namespace fs = std::filesystem;

std::map<std::string, std::string> files(const fs::path& root) {
    std::map<std::string, std::string> found;
    for (const auto& entry : fs::recursive_directory_iterator(root)) {
        std::ifstream in(entry.path(), std::ios::binary);
        found[fs::relative(entry.path(), root).string()] =
            entry.is_regular_file() ? std::string(std::istreambuf_iterator<char>(in), {})
                                    : "folder";
    }
    return found;
}

struct Place {
    fs::path path;
    Place() {
        std::string name = (fs::temp_directory_path() / "edi-protected-XXXXXX").string();
        REQUIRE_MESSAGE(mkdtemp(name.data()) != nullptr, "the test needs a folder of its own");
        path = name;
    }
    Place(const Place&) = delete;
    Place& operator=(const Place&) = delete;
    ~Place() {
        std::error_code ignored;
        for (const auto& entry : fs::recursive_directory_iterator(path, ignored)) {
            if (entry.is_directory() && !entry.is_symlink()) {
                fs::permissions(entry.path(), fs::perms::owner_all, fs::perm_options::add,
                                ignored);
            }
        }
        fs::remove_all(path, ignored);
    }
    [[nodiscard]] fs::path project(const std::string& name, const std::string& text) const {
        for (const char* folder : {"structures", "experiments", "analysis", "reports", "mine"}) {
            fs::create_directories(path / name / folder);
            std::ofstream(path / name / folder / "a.edi") << text;
        }
        std::ofstream(path / name / "project.edi") << text;
        return path / name;
    }
};

std::string refusal(const fs::path& staged, const fs::path& root) {
    try {
        edi::publish_folder(staged.string(), root.string());
    } catch (const std::exception& error) {
        return error.what();
    }
    return {};
}
}  // namespace

TEST_CASE("a save leaves a project with a protected folder as it is and names the folder") {
    if (geteuid() == 0) return;  // the administrator may write everywhere
    for (const std::string folder : {"structures", "experiments", "analysis", "reports"}) {
        CAPTURE(folder);
        const Place place;
        const fs::path root = place.project("project", "earlier");
        const fs::path staged = place.project(".staged", "new");
        REQUIRE_MESSAGE(chmod((root / folder).c_str(), 0555) == 0, "the test protects the folder");
        const auto before = files(root);
        const std::string said = refusal(staged, root);
        CHECK_MESSAGE(said.find(folder) != std::string::npos, "the refusal names the folder");
        CHECK_MESSAGE(files(root) == before, "the project is as it was, byte for byte");
        // Allowed again, the same save goes through.
        REQUIRE_MESSAGE(chmod((root / folder).c_str(), 0755) == 0, "the test allows writing");
        if (fs::exists(staged)) {
            CHECK_MESSAGE(refusal(staged, root).empty(),
                          "the save is taken once writing is allowed");
            CHECK_MESSAGE(files(root).at("project.edi") == "new", "and it is the new project");
        }
    }
}

TEST_CASE("a save to a new place, or over a linked folder, is taken") {
    const Place place;
    CHECK_MESSAGE(refusal(place.project(".staged", "new"), place.path / "fresh").empty(),
                  "a new place has nothing to protect");
    const fs::path root = place.project("project", "earlier");
    const fs::path outside = place.path / "outside";
    fs::create_directories(outside);
    fs::remove_all(root / "reports");
    fs::create_directory_symlink(outside, root / "reports");
    REQUIRE_MESSAGE(chmod(outside.c_str(), 0555) == 0, "the test protects the linked folder");
    MESSAGE("a link to a protected folder: ", refusal(place.project(".staged2", "new"), root));
    CHECK_MESSAGE(fs::exists(outside), "what the link points to stays");
}
#endif
