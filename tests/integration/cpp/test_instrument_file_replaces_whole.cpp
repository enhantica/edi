// An instrument file saved over an earlier one replaces it whole or not at all.
#ifndef _WIN32  // file permissions of a POSIX system
#include <doctest/doctest.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

#include <csignal>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "instrument_text.hpp"

namespace {
namespace fs = std::filesystem;

std::string held(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

struct Folder {
    fs::path path;
    Folder() {
        std::string name = (fs::temp_directory_path() / "edi-instrument-XXXXXX").string();
        REQUIRE_MESSAGE(mkdtemp(name.data()) != nullptr, "the test needs a folder of its own");
        path = name;
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    ~Folder() {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
    [[nodiscard]] long files() const {
        return std::distance(fs::directory_iterator(path), fs::directory_iterator());
    }
};

// No file of this process grows past `bytes` while it lives: a write then fails as on a full disk.
struct SmallDisk {
    rlimit before{};
    void (*signal)(int);
    explicit SmallDisk(rlim_t bytes) : signal(std::signal(SIGXFSZ, SIG_IGN)) {
        getrlimit(RLIMIT_FSIZE, &before);
        rlimit now = before;
        now.rlim_cur = bytes;
        setrlimit(RLIMIT_FSIZE, &now);
    }
    SmallDisk(const SmallDisk&) = delete;
    SmallDisk& operator=(const SmallDisk&) = delete;
    ~SmallDisk() {
        setrlimit(RLIMIT_FSIZE, &before);
        std::signal(SIGXFSZ, signal);
    }
};

const std::string earlier = "! my instrument, with my notes\nLam1 1.5406\n";
const std::string later(20000, 'x');

std::string refusal(const fs::path& path, const std::string& text) {
    try {
        edi::instrument_text::write_text(path.string(), text);
    } catch (const edi::IoError& error) {
        return error.what();
    }
    return {};
}
}  // namespace

TEST_CASE("a disk without room keeps the earlier instrument file") {
    const Folder folder;
    const fs::path file = folder.path / "a.prm";
    std::ofstream(file) << earlier;
    std::string said;
    {
        const SmallDisk disk(4096);
        said = refusal(file, later);
    }
    CHECK_MESSAGE(said.find("a.prm") != std::string::npos, "the refusal names the file");
    CHECK_MESSAGE(held(file) == earlier, "the earlier file is there byte for byte");
    CHECK_MESSAGE(folder.files() == 1, "nothing is left beside it");
    {
        const SmallDisk disk(4096);
        said = refusal(folder.path / "new.prm", later);
    }
    CHECK_MESSAGE(!said.empty(), "a new file that does not fit is refused too");
    CHECK_MESSAGE(folder.files() == 1, "no half of a new file stays");
}

TEST_CASE("an instrument file saved again keeps its link, permissions and place") {
    const Folder folder;
    const fs::path file = folder.path / "a.prm", link = folder.path / "link.prm";
    std::ofstream(file) << earlier;
    REQUIRE_MESSAGE(chmod(file.c_str(), 0640) == 0, "the test sets the permissions");
    fs::create_symlink("a.prm", link);
    CHECK_MESSAGE(refusal(link, later).empty(), "a write through a link is taken");
    CHECK_MESSAGE(fs::is_symlink(link), "the link stays a link");
    CHECK_MESSAGE(held(file) == later, "its file has the new text");
    CHECK_MESSAGE((fs::status(file).permissions() & fs::perms::mask) == fs::perms(0640),
                  "the permissions stay");
    CHECK_MESSAGE(folder.files() == 2, "nothing is left beside them");
    CHECK_MESSAGE(refusal(folder.path / "new.prm", later).empty(), "a new file is written");
    CHECK_MESSAGE(held(folder.path / "new.prm") == later, "whole");
    CHECK_MESSAGE(refusal("/dev/null", later).empty(), "a device is written directly");
    // Two names of one file: the other name keeps what it had or gets the new text, never half.
    fs::create_hard_link(file, folder.path / "twin.prm");
    CHECK_MESSAGE(refusal(file, earlier).empty(), "a file with two names is written");
    const std::string twin = held(folder.path / "twin.prm");
    MESSAGE("the other name of the file has the ",
            std::string(twin == earlier ? "new" : "earlier"), " text");
    CHECK_MESSAGE((twin == earlier || twin == later), "the other name holds a whole file");
}

TEST_CASE("a write-protected instrument file is not replaced") {
    if (geteuid() == 0) return;  // the administrator may write everywhere
    const Folder folder;
    const fs::path file = folder.path / "a.prm";
    std::ofstream(file) << earlier;
    REQUIRE_MESSAGE(chmod(file.c_str(), 0440) == 0, "the test protects the file");
    CHECK_MESSAGE(refusal(file, later).find("a.prm") != std::string::npos, "refused by name");
    CHECK_MESSAGE(held(file) == earlier, "the file is as it was");
    CHECK_MESSAGE(folder.files() == 1, "nothing is left beside it");
    // A folder that takes no new file, with a file the user may write.
    REQUIRE_MESSAGE(chmod(file.c_str(), 0640) == 0, "the file may be written");
    REQUIRE_MESSAGE(chmod(folder.path.c_str(), 0555) == 0, "its folder may not");
    const std::string said = refusal(file, later);
    chmod(folder.path.c_str(), 0755);
    MESSAGE("a writable file in a protected folder: ",
            said.empty() ? std::string("written") : said);
    CHECK_MESSAGE(held(file) == (said.empty() ? later : earlier), "whole, or as it was");
}
#endif
