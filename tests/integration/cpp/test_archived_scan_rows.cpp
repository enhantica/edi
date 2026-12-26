// SPDX-License-Identifier: BSD-3-Clause
// A scan's results name each measured file with its folder. In a .zip or .h5 project those folders
// read from the archive's own place, as the scan's folder does. The expected texts are written out
// by hand from the places of the folders below.
#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "edi/project_archive.hpp"

namespace fs = std::filesystem;

namespace {
void write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}
std::string read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
std::string rows(const std::string& folder) {
    return "file_path,fit_result.success\n" + folder + "/p1.dat,True\n" + folder + "/p2.dat,True\n";
}
std::string counts(const std::string& folder) {
    return "point,experiment,structure,rows\n" + folder + "/p1.dat,sim,phase,2\n";
}
std::string declared(const std::string& folder) {
    return "data_analysis\n_sequential_fit.data_dir " + folder + "\n_sequential_fit.file_pattern *.dat\n";
}

// work/data/scan holds the measured files; the project's folder is some/deep/stage.
struct Places {
    fs::path root = fs::canonical(edi::fresh_archive_directory("rows-test"));
    fs::path stage = root / "some/deep/stage";
    fs::path work = root / "work";
    explicit Places(const std::string& folder) {
        write(work / "data/scan/p1.dat", "1 2 3\n");
        write(work / "data/scan/p2.dat", "1 2 3\n");
        write(stage / "project.edi", "data_project\n");
        write(stage / "analysis/analysis.edi", declared(folder));
        write(stage / "analysis/results.csv", rows(folder));
        write(stage / "analysis/results_intensity_counts.csv", counts(folder));
    }
    Places(const Places&) = delete;
    Places& operator=(const Places&) = delete;
    ~Places() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
};
}  // namespace

TEST_CASE("the results of a linked scan move into an archive and out of it with the scan's folder") {
    const Places at("../../../work/data/scan");
    // Unpacked by hand beside the data, the .zip's project continues where the folder left off.
    const std::string zip = (at.work / "saved.zip").string();
    edi::write_project_archive(at.stage.string(), zip);
    const fs::path by_hand(edi::unpack_project_archive(read(zip), (at.work / "saved").string()));
    CHECK(read(by_hand / "analysis/analysis.edi") == declared("../data/scan"));
    CHECK(read(by_hand / "analysis/results.csv") == rows("../data/scan"));
    CHECK(read(by_hand / "analysis/results_intensity_counts.csv") == counts("../data/scan"));
    // The project that was archived keeps its own rows.
    CHECK(read(at.stage / "analysis/results.csv") == rows("../../../work/data/scan"));

    for (const char* name : {"saved.zip", "saved.h5"}) {
        const std::string archive = (at.work / name).string();
        edi::write_project_archive(at.stage.string(), archive);
        const fs::path opened(edi::unpack_project_file(archive, (at.root / "a/b" / name).string()));
        CHECK(read(opened / "analysis/results.csv") == rows("../../../work/data/scan"));
        CHECK(read(opened / "analysis/results_intensity_counts.csv") == counts("../../../work/data/scan"));
    }
}

TEST_CASE("a copied project folder's results still name the scan's files") {
    const Places at("../../../work/data/scan");
    const fs::path copy = at.root / "copy";
    fs::copy(at.stage, copy, fs::copy_options::recursive);
    edi::relink_project_folder(copy.string(), at.stage.string());
    CHECK(read(copy / "analysis/analysis.edi") == declared("../work/data/scan"));
    CHECK(read(copy / "analysis/results.csv") == rows("../work/data/scan"));
}

TEST_CASE("results that name no linked folder, and those of an older archive, stay as they are") {
    for (const char* folder : {"scans/sim", "D:/data/scan"}) {
        const Places at(folder);
        const std::string zip = (at.work / "saved.zip").string();
        edi::write_project_archive(at.stage.string(), zip);
        const fs::path opened(edi::unpack_project_file(zip, (at.root / "opened").string()));
        CHECK(read(opened / "analysis/results.csv") == rows(folder));
    }
    const Places at("../../../work/data/scan");
    const fs::path old = at.work / "old.zip";  // no mark: written as up to 26.20
    write(old, edi::project_archive_bytes(at.stage.string()));
    const fs::path opened(edi::unpack_project_file(old.string(), (at.root / "opened").string()));
    CHECK(read(opened / "analysis/results.csv") == rows("../../../work/data/scan"));
}
