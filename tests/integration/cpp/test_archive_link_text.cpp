// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>

#include "edi/project_archive.hpp"

namespace {
namespace fs = std::filesystem;

// The SHA-256 of the three bytes "abc", the example FIPS 180 publishes.
constexpr const char* kAbcDigest = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";

void write_text(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

std::string text_of(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

// Four data blocks: a link beside a text field that quotes one, a link with the checksum of another file, a link with
// an address, and a link to a file that is not there. `added` follows the first link.
std::string experiments_text(const std::string& first, const std::string& added, const std::string& second,
                             const std::string& fourth) {
    return "data_first\n_experiment.description\n;\n_data_source.path ../quoted.xye\n;\n_data_source.path " + first +
           "\n" + added + "_instrument.name one\n\ndata_second\n_data_source.path " + second +
           "\n_data_source.digest " + std::string(64, '0') +
           "\ndata_third\n_data_source.path ../measured.xye\n_data_source.url https://example.org/measured.xye\n"
           "data_fourth\n_data_source.path " +
           fourth + "\n";
}

// A folder with the measured file, a scan folder and a project that links to both.
struct LinkedProject {
    fs::path root = fs::canonical(fs::temp_directory_path()) /
                    ("edi-link-text-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    LinkedProject() {
        write_text(root / "measured.xye", "abc");
        write_text(root / "scans/a.xye", "1 2 3\n");
        write_project(root / "project");
        fs::create_directories(root / "far");
    }
    ~LinkedProject() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
    LinkedProject(const LinkedProject&) = delete;
    LinkedProject& operator=(const LinkedProject&) = delete;

    static void write_project(const fs::path& folder) {
        write_text(folder / "project.edi", "_edi.schema_version 3\n");
        write_text(folder / "analysis/analysis.edi", "_sequential_fit.data_dir ../scans\n");
        write_text(folder / "experiments/linked.edi",
                   experiments_text("../measured.xye", "", "../measured.xye", "../absent.xye"));
    }
    // The archive lies one folder deeper than the project folder does.
    [[nodiscard]] std::string archive() const { return (root / "far/linked.zip").string(); }
};
}  // namespace

TEST_CASE("An archive stores each link from its own place and the checksum of the linked file") {
    const LinkedProject linked;
    edi::write_project_archive((linked.root / "project").string(), linked.archive());
    // This unpacking changes no link, so it shows the text the archive holds.
    const fs::path stored =
        edi::unpack_project_archive(text_of(linked.archive()), (linked.root / "stored").string());
    CHECK(text_of(stored / "experiments/linked.edi") ==
          experiments_text("../../measured.xye", std::string("_data_source.digest ") + kAbcDigest + "\n",
                           ".edi-link-not-found/measured.xye", "../../absent.xye"));
    CHECK(text_of(stored / "analysis/analysis.edi") == "_sequential_fit.data_dir ../../scans\n");
    CHECK(text_of(stored / "project.edi") == "_edi.schema_version 3\n");
}

TEST_CASE("An opened archive follows a link only to the file whose checksum it holds") {
    const LinkedProject linked;
    edi::write_project_archive((linked.root / "project").string(), linked.archive());
    const std::string digest = std::string("_data_source.digest ") + kAbcDigest + "\n";

    const fs::path same = edi::unpack_project_file(linked.archive(), (linked.root / "same").string());
    CHECK(text_of(same / "experiments/linked.edi") ==
          experiments_text("../measured.xye", digest, ".edi-link-not-found/measured.xye", "../absent.xye"));
    // A scan folder has no checksum.
    CHECK(text_of(same / "analysis/analysis.edi") == "_sequential_fit.data_dir .edi-link-not-found/scans\n");

    write_text(linked.root / "measured.xye", "abd");
    const fs::path changed = edi::unpack_project_file(linked.archive(), (linked.root / "changed").string());
    CHECK(text_of(changed / "experiments/linked.edi") ==
          experiments_text(".edi-link-not-found/measured.xye", digest, ".edi-link-not-found/measured.xye",
                           "../absent.xye"));
}

TEST_CASE("A moved copy of a project folder keeps its links and gets no checksum") {
    const LinkedProject linked;
    const fs::path copy = linked.root / "far/copy";
    LinkedProject::write_project(copy);
    edi::relink_project_folder(copy.string(), (linked.root / "project").string());
    CHECK(text_of(copy / "experiments/linked.edi") ==
          experiments_text("../../measured.xye", "", "../../measured.xye", "../../absent.xye"));
    CHECK(text_of(copy / "analysis/analysis.edi") == "_sequential_fit.data_dir ../../scans\n");
}
