// A project kept as one file: the new archive is on the disk before it takes the earlier one's
// name, and a disk that refuses it leaves the earlier archive as it was. A power cut cannot be
// made here, so the order of the system calls is looked at: this program's own fsync and rename
// stand before the C library's. Linux only.
#ifdef __linux__
#include <doctest/doctest.h>
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "edi/io.hpp"
#include "edi/project_archive.hpp"

namespace {
namespace fs = std::filesystem;

struct Step {
    std::string call;
    std::string path;
    std::string to;
};
std::vector<Step>* g_steps = nullptr;  // where the calls are written down, while a test watches
std::string g_refused;                 // fsync refuses the entry whose path ends in this

std::string text_of(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// A folder with a project and an archive of it, whose project then changed.
class Box {
   public:
    explicit Box(const std::string& kind) {
        fs::remove_all(root_);
        fs::create_directories(root_ / "work/structures");
        fs::create_directories(root_ / "kept");
        std::ofstream(root_ / "work/project.edi")
            << "_edi.schema_version 3\n_metadata.name iron\n";
        archive = root_ / "kept" / ("p" + kind);
        edi::write_project_archive((root_ / "work").string(), archive.string());
        earlier = text_of(archive);
        std::ofstream(root_ / "work/notes.txt") << "a later remark";
    }
    Box(const Box&) = delete;
    Box& operator=(const Box&) = delete;
    Box(Box&&) = delete;
    Box& operator=(Box&&) = delete;
    ~Box() {
        g_steps = nullptr;
        g_refused.clear();
        std::error_code ignored;
        fs::remove_all(root_, ignored);
    }
    void save() const { edi::write_project_archive((root_ / "work").string(), archive.string()); }
    // Entries beside the archive, itself included.
    std::ptrdiff_t entries() const {
        return std::distance(fs::directory_iterator(root_ / "kept"), {});
    }

    fs::path archive;
    std::string earlier;

   private:
    fs::path root_ = fs::canonical(fs::temp_directory_path()) /
                     ("edi-archive-on-disk-" + std::to_string(::getpid()));
};
}  // namespace

extern "C" {
int fsync(int fd) {
    std::error_code error;
    const std::string path =
        fs::read_symlink("/proc/self/fd/" + std::to_string(fd), error).string();
    if (g_steps != nullptr) g_steps->push_back({"flush", path, {}});
    if (!g_refused.empty() && path.ends_with(g_refused)) {
        errno = EIO;
        return -1;
    }
    return static_cast<int>(::syscall(SYS_fsync, fd));
}

int rename(const char* from, const char* to) noexcept {
    if (g_steps != nullptr) g_steps->push_back({"move", from, to});
    return static_cast<int>(::syscall(SYS_renameat2, AT_FDCWD, from, AT_FDCWD, to, 0));
}
}  // extern "C"

TEST_CASE("a saved archive is on the disk before it replaces the earlier one") {
    for (const std::string kind : {".zip", ".h5"}) {
        CAPTURE(kind);
        const Box box(kind);
        std::vector<Step> steps;
        g_steps = &steps;
        box.save();
        g_steps = nullptr;
        const auto move = std::find_if(steps.begin(), steps.end(), [&](const Step& step) {
            return step.call == "move" && step.to == box.archive.string();
        });
        REQUIRE_MESSAGE(move != steps.end(), "the new archive is moved over the earlier one");
        const auto flushed = [&](const std::string& path, auto from, auto to) {
            return std::any_of(from, to, [&](const Step& step) {
                return step.call == "flush" && step.path == path;
            });
        };
        CHECK_MESSAGE(flushed(move->path, steps.begin(), move), "its bytes are on the disk first");
        CHECK_MESSAGE(flushed(box.archive.parent_path().string(), move, steps.end()),
                      "then its name");
        CHECK_MESSAGE(text_of(box.archive) != box.earlier, "the archive holds the later project");
        CHECK_MESSAGE(box.entries() == 1, "nothing is left beside the archive");
    }
}

TEST_CASE("a disk that refuses a saved archive leaves the earlier one") {
    for (const std::string kind : {".zip", ".h5"}) {
        CAPTURE(kind);
        const Box box(kind);
        g_refused = "/archive";
        std::string said;
        try {
            box.save();
        } catch (const edi::IoError& refusal) {
            said = refusal.what();
        }
        CHECK_MESSAGE(said.find(box.archive.string()) != std::string::npos,
                      "the refusal names the user's file");
        CHECK_MESSAGE(text_of(box.archive) == box.earlier,
                      "the earlier archive is as it was, byte for byte");
        CHECK_MESSAGE(box.entries() == 1, "nothing is left beside it");
        g_refused.clear();
        box.save();
        CHECK_MESSAGE(text_of(box.archive) != box.earlier, "the next save goes through");
    }
}

TEST_CASE("a drive that cannot flush a folder still takes a saved archive") {
    const Box box(".zip");
    g_refused = "/kept";
    CHECK_NOTHROW_MESSAGE(box.save(),
                          "the archive is whole either way, so the save is not refused");
    CHECK_MESSAGE(text_of(box.archive) != box.earlier, "the archive holds the later project");
}
#endif  // __linux__
