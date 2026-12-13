// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#include "edi/online_link.hpp"
#include "edi/online_location.hpp"

namespace {
namespace online = edi::online;
namespace fs = std::filesystem;

// Python hashlib over the byte inputs used below.
constexpr auto one = "4355a46b19d348dc2f57c046f8ef63d4538ebb936000f3c9ee954a27460dd865";
constexpr auto two = "53c234e5e8472b6ac51c1ae1cab3fe06fad053beb8ebfd8977b010655bfdd3c3";
constexpr auto original = "88d4266fd4e6338d13b845fcf289579d209c897823b9217da3e161936f031589";
constexpr auto other = "17f488f768db8fbe7a408a9469203c61e03b5fe43214b95a00e7c0c52d2fd933";

struct ScopedCache {
    const std::string previous = online::cache_root();
    const fs::path directory =
        fs::temp_directory_path() / ("edi-online-link-" + std::to_string(std::random_device{}()));

    ScopedCache() {
        if (!fs::create_directory(directory)) throw std::runtime_error("cache fixture already exists");
        online::set_cache_root(directory.string());
    }

    ~ScopedCache() {
        online::set_cache_root(previous);
        std::error_code error;
        fs::remove_all(directory, error);
    }
};
}  // namespace

TEST_CASE("Online file list binds lexical member names and digests") {
    const std::vector<online::ListedFile> canonical{{"p001.xye", one, 2}, {"p002.xye", two, 2}};
    CHECK_MESSAGE(online::file_list_digest(canonical) ==
                      "54deeb33adc76c5ea3418ffaa9a22910242ac985289cabd6a5292eb34aba4bb8",
                  "The list hashes UTF-8 name tab digest newline in member order");
    std::vector<online::ListedFile> reversed{canonical.rbegin(), canonical.rend()};
    CHECK_THROWS_WITH_MESSAGE(online::file_list_digest(reversed), doctest::Contains("p001.xye"),
                              "The index rejects reversed order before calculating a digest");

    std::vector<online::ListedFile> numeric{{"p9.xye", one, 2}, {"p10.xye", two, 2}};
    online::sort_file_list(numeric);
    REQUIRE_MESSAGE(numeric.size() == 2, "Directory ordering retains both verified member names");
    CHECK_MESSAGE(numeric[0].name == "p10.xye", "File order is bytewise rather than numeric");
    numeric.push_back(numeric.back());
    CHECK_THROWS_WITH_MESSAGE(online::sort_file_list(numeric), doctest::Contains("p9.xye"),
                              "A folder listing cannot supply a duplicate member");
}

TEST_CASE("Online ranges align interior and cross-block reads") {
    constexpr std::uint64_t size = 10'485'765;
    const auto interior = online::blocks_for(size, 5'000'000, 100);
    REQUIRE_MESSAGE(interior.size() == 1, "An interior read uses a single containing block");
    CHECK_MESSAGE((interior[0].first == 4'194'304 && interior[0].last == 8'388'607),
                  "The interior read requests exact inclusive aligned bounds");

    const auto crossing = online::blocks_for(size, 8'388'600, 100);
    REQUIRE_MESSAGE(crossing.size() == 2, "Both blocks crossed by the read are required");
    CHECK_MESSAGE((crossing[0].first == 4'194'304 && crossing[0].last == 8'388'607),
                  "The crossing read begins with the entire preceding block");
    CHECK_MESSAGE((crossing[1].first == 8'388'608 && crossing[1].last == 10'485'764),
                  "The final block is shortened to end at the last existing byte");
    CHECK_MESSAGE(online::serves_range(206, "bytes 8388608-10485764/10485765", crossing[1], size),
                  "An exact partial-content receipt admits the requested block");
    CHECK_MESSAGE(!online::serves_range(200, "bytes 8388608-10485764/10485765", crossing[1], size),
                  "An ordinary success response cannot authorize partial content");
    CHECK_MESSAGE(!online::serves_range(206, "bytes 8388607-10485763/10485765", crossing[1], size),
                  "A shifted partial-content receipt cannot stand in for the requested range");
}

TEST_CASE("Online block table must bind both saved digests") {
    const std::string first = std::string{"edi-blocks/1\n4 "} + original + " 4194304\n" + original + '\n';
    const std::string alternate = std::string{"edi-blocks/1\n4 "} + other + " 4194304\n" + other + '\n';
    online::DataLink link;
    link.url = "https://example.invalid/data.h5";
    link.digest = original;
    link.bytes = 4;
    link.blocks_digest = "358b9624fb8775cd37ed2a5ee9bf14f8905ca460b0097c03aaa6b5f6de30f4fc";
    CHECK_MESSAGE(online::block_table_problem(first, link).empty(),
                  "An independently constructed table bound to both digests is admitted");
    CHECK_MESSAGE(!online::block_table_problem(alternate, link).empty(),
                  "Changing the table bytes invalidates the saved table digest");
    link.blocks_digest = "6eb3047ab3bcc625811507fe314ce27682ef33c5416c55055371f1d96bb2f5c4";
    CHECK_MESSAGE(!online::block_table_problem(alternate, link).empty(),
                  "A matching table digest cannot override a different saved file digest");
    link.blocks_digest.clear();
    CHECK_MESSAGE(!online::block_table_problem(first, link).empty(),
                  "A legacy link without a table digest never authorizes block reads");
}

TEST_CASE("Online cache eviction keeps an open project and the newest unused data") {
    const ScopedCache cache;
    constexpr auto active = "ca978112ca1bbdcafac231b39a23dc4da786eff8147c4e72b9807785afee48bb";
    constexpr auto older = "3b64db95cb55c763391c707108489ae18b4112d783300de38e033b4c98c3deaf";
    constexpr auto newest = "64daa44ad493ff28a96effab6e77f1732a3d97d83241581b37dbd70a7a4900fe";
    const auto active_file = online::publish_file(active, "active.xye", active, "a");
    const auto older_file = online::publish_file(older, "older.xye", older, "bb");
    const auto newest_file = online::publish_file(newest, "newest.xye", newest, "ccc");
    const auto now = fs::file_time_type::clock::now();
    fs::last_write_time(online::cache_entry(active), now - std::chrono::hours(3));
    fs::last_write_time(online::cache_entry(older), now - std::chrono::hours(2));
    fs::last_write_time(online::cache_entry(newest), now - std::chrono::hours(1));
    CHECK_MESSAGE(online::evict(4, {active}) == 2, "Eviction frees only the oldest eligible two bytes");
    CHECK_MESSAGE(fs::exists(active_file), "An open project's verified data survives eviction");
    CHECK_MESSAGE(!fs::exists(older_file), "The least recently used eligible entry is evicted");
    CHECK_MESSAGE(fs::exists(newest_file), "The newer eligible entry remains in the cache");
}

TEST_CASE("GitHub file and folder links pin the resolved commit") {
    const std::string commit = "7e21c52fdc7c25f68247244351f775b980ea35ba";
    const std::string body = "{\"sha\":\"" + commit + "\"}";
    const std::string raw = "https://raw.githubusercontent.com/o/r/" + commit + "/d/a.xye";

    online::Resolve blob("https://github.com/o/r/blob/main/d/a.xye");
    CHECK_MESSAGE(blob.url() == "https://api.github.com/repos/o/r/commits/main",
                  "A moving branch is resolved before any file URL is returned");
    blob.answered(body);
    REQUIRE_MESSAGE(blob.ok(), "A resolved commit makes the GitHub file readable");
    CHECK_MESSAGE(blob.location().link_url == raw, "The saved file names the immutable raw URL");

    online::Resolve folder("https://github.com/o/r/tree/v1/d");
    CHECK_MESSAGE(folder.url() == "https://api.github.com/repos/o/r/commits/v1",
                  "A tag is resolved before the directory is listed");
    folder.answered(body);
    CHECK_MESSAGE(folder.url() == "https://api.github.com/repos/o/r/contents/d?ref=" + commit,
                  "The contents request names the same resolved commit");
    folder.answered(R"([{"type":"file","name":"a.xye","path":"d/a.xye"},
                        {"type":"dir","name":"nested","path":"d/nested"}])");
    REQUIRE_MESSAGE(folder.ok(), "A valid GitHub folder listing resolves successfully");
    CHECK_MESSAGE(folder.location().link_url == "https://github.com/o/r/tree/" + commit + "/d",
                  "The directory identity names the immutable commit too");
    REQUIRE_MESSAGE(folder.location().files.size() == 1, "The listed subdirectory is skipped");
    CHECK_MESSAGE(folder.location().files[0].url == raw, "A listed file uses the pinned raw URL");
}

TEST_CASE("HTTP folder listing supplies only direct members when no index exists") {
    const std::string base = "https://example.invalid/data/";
    online::Resolve folder(base);
    CHECK_MESSAGE(folder.url() == base + "index.json", "An edi index is tried first for a plain folder");
    folder.failed("404", false);
    CHECK_MESSAGE(folder.url() == base, "A missing index falls back to the folder listing");
    folder.answered(R"(<a href="p9.xye">p9</a><a href="p10.xye">p10</a>
                        <a href="../">up</a><a href="nested/">nested</a>
                        <a href="nested/p11.xye">p11</a>)");
    REQUIRE_MESSAGE(folder.ok(), "A listing with direct files supplies a usable folder");
    const auto& files = folder.location().files;
    REQUIRE_MESSAGE(files.size() == 2, "Parents and nested members are ignored");
    CHECK_MESSAGE((files[0].url == base + "p10.xye" && files[1].url == base + "p9.xye"),
                  "Listing members resolve relative to the folder and sort bytewise");
}
