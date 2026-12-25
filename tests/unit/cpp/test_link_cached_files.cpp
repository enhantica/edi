// SPDX-License-Identifier: BSD-3-Clause
// The cached folder of a link to several files: which folders are read, which files are removed
// from them, and which folders are left as they are. Every folder here is written by hand.
#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>

#include "edi/online_link.hpp"

namespace {
namespace online = edi::online;
namespace fs = std::filesystem;

// Python hashlib over the one-byte files "a" and "b", and over the two-line lists below.
const std::string first = "ca978112ca1bbdcafac231b39a23dc4da786eff8147c4e72b9807785afee48bb";
const std::string second = "3e23e8160039594a33894f6564e1b1348bbd7a0088d42c4acb73eeaed59c009d";
const std::string list = "p001.xye\t" + first + "\np002.xye\t" + second + "\n";
constexpr auto list_digest = "49e4b53d95a2d00ac3fc19714f383dd02ef34f8b2ad3b3a1c2eba138616ee708";
const std::string outside_list = "../p001.xye\t" + first + "\np002.xye\t" + second + "\n";
constexpr auto outside_list_digest =
    "1c119e3a8c490c131372bbf5226102ada85a88df89086d5959bbac6a8de1c6c4";

void write(const fs::path& path, const std::string& bytes) {
    std::ofstream out(path, std::ios::binary);
    out << bytes;
    if (!out.flush()) throw std::runtime_error("cannot write " + path.string());
}

std::string read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// A cache of its own with the folder of one link of two files.
struct CachedFolder {
    const std::string previous = online::cache_root();
    const fs::path root =
        fs::temp_directory_path() / ("edi-cached-files-" + std::to_string(std::random_device{}()));
    online::DataLink link;
    fs::path folder;
    fs::path saved_list;

    explicit CachedFolder(const std::string& digest = list_digest) {
        if (!fs::create_directory(root)) throw std::runtime_error("the cache folder already exists");
        online::set_cache_root(root.string());
        link.url = "https://example.invalid/scan/";
        link.digest = digest;
        link.file_count = 2;
        folder = online::cache_entry(digest);
        saved_list = folder.string() + ".files";
        fs::create_directories(folder);
    }

    ~CachedFolder() {
        online::set_cache_root(previous);
        std::error_code error;
        fs::remove_all(root, error);
    }

    void add(const std::string& name, const std::string& bytes) const {
        write(folder / name, bytes);
    }

    std::set<std::string> names() const {
        std::set<std::string> found;
        for (const auto& entry : fs::directory_iterator(folder))
            found.insert(entry.path().filename().string());
        return found;
    }

    bool accepted() const {
        const std::optional<std::string> path = online::cached_files(link);
        if (path)
            CHECK_MESSAGE((fs::path(*path) == folder),
                          "An accepted folder is the link's own cache folder");
        return path.has_value();
    }
};

const std::set<std::string> members{"p001.xye", "p002.xye"};
}  // namespace

TEST_CASE("A cached folder with its saved list keeps the listed files only") {
    const CachedFolder cached;
    write(cached.saved_list, list);
    cached.add("p001.xye", "a");
    cached.add("p002.xye", "b");
    cached.add("notes.txt", "c");
    fs::create_directory(cached.folder / "more");
    cached.add("more/p003.xye", "c");
    CHECK_MESSAGE(cached.accepted(), "Both listed files are there with their bytes");
    CHECK_MESSAGE((cached.names() == members),
                  "A file and a folder that the list does not name are removed");
    CHECK_MESSAGE(read(cached.saved_list) == list, "The saved list stays as it was");
}

TEST_CASE("A cached folder that fails its saved list loses no file") {
    const CachedFolder cached;
    write(cached.saved_list, list);
    cached.add("p001.xye", "a");
    cached.add("notes.txt", "c");
    CHECK_MESSAGE(!cached.accepted(), "The second listed file is missing");
    CHECK_MESSAGE((cached.names() == std::set<std::string>{"notes.txt", "p001.xye"}),
                  "A missing file removes nothing");

    cached.add("p002.xye", "c");
    const std::set<std::string> all{"notes.txt", "p001.xye", "p002.xye"};
    CHECK_MESSAGE(!cached.accepted(), "The second listed file has other bytes");
    CHECK_MESSAGE((cached.names() == all), "A changed file removes nothing");

    cached.add("p002.xye", "b");
    online::DataLink three = cached.link;
    three.file_count = 3;
    CHECK_MESSAGE(!online::cached_files(three),
                  "The list names two files and the link records three");
    CHECK_MESSAGE((cached.names() == all), "Another number of files removes nothing");
}

TEST_CASE("A saved list that names a path outside the cached folder is refused") {
    const CachedFolder cached(outside_list_digest);
    write(cached.saved_list, outside_list);
    write(cached.folder.parent_path() / "p001.xye", "a");
    cached.add("p002.xye", "b");
    cached.add("notes.txt", "c");
    CHECK_MESSAGE(!cached.accepted(), "The list matches the link, but one name leaves the folder");
    CHECK_MESSAGE((cached.names() == std::set<std::string>{"notes.txt", "p002.xye"}),
                  "Nothing is removed");
}

TEST_CASE("A cached folder without a usable list is recognised by its files") {
    const CachedFolder cached;
    cached.add("p001.xye", "a");
    cached.add("p002.xye", "b");
    CHECK_MESSAGE(cached.accepted(), "The two files hash to the link's digest");
    CHECK_MESSAGE(read(cached.saved_list) == list, "Their list is saved beside the folder");

    write(cached.saved_list, "p001.xye\t" + first + "\n");
    CHECK_MESSAGE(cached.accepted(), "A list that is not the link's does not decide");
    CHECK_MESSAGE(read(cached.saved_list) == list, "The link's list replaces it");
    CHECK_MESSAGE((cached.names() == members), "Both files stay");
}

TEST_CASE("The link's files are found among others in a folder without a list") {
    const CachedFolder cached;
    cached.add("p001.xye", "a");
    cached.add("p002.xye", "b");
    cached.add("a-first.txt", "a");
    cached.add("p001-copy.xye", "a");
    cached.add("z-last.txt", "b");
    CHECK_MESSAGE(cached.accepted(), "Two of the five files hash to the link's digest");
    CHECK_MESSAGE((cached.names() == members), "The other three are removed");
    CHECK_MESSAGE(read(cached.saved_list) == list,
                  "The list of the two is saved beside the folder");
}

TEST_CASE("A folder without a list that does not hold the link's files stays as it is") {
    const CachedFolder cached;
    cached.add("p001.xye", "a");
    CHECK_MESSAGE(!cached.accepted(), "One file is fewer than the link records");
    cached.add("p002.xye", "c");
    CHECK_MESSAGE(!cached.accepted(), "The two files are not the link's");
    cached.add("notes.txt", "b");
    CHECK_MESSAGE(!cached.accepted(), "No two of the three files are the link's");
    const std::set<std::string> all{"notes.txt", "p001.xye", "p002.xye"};
    CHECK_MESSAGE((cached.names() == all), "Nothing is removed");

    cached.add("p002.xye", "b");
    fs::create_directory(cached.folder / "more");
    CHECK_MESSAGE(!cached.accepted(), "A folder among the files is not looked through");
    CHECK_MESSAGE((cached.names() == std::set<std::string>{"more", "notes.txt", "p001.xye",
                  "p002.xye"}),
                  "Nothing is removed then either");
    CHECK_MESSAGE(!fs::exists(cached.saved_list),
                  "No list is saved for a folder that was not accepted");
}
