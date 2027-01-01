// SPDX-License-Identifier: BSD-3-Clause
// A scan's files are listed by the numbers in their names, scan_2 before scan_10, whether they lie in a folder or are
// named by the file list of a linked scan that is still to be fetched. A scan with rows written by name keeps the order
// of its rows.
#include "../../fixtures/projects/example_roots.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <system_error>
#include <vector>

#include "edi/io.hpp"
#include "edi/model.hpp"
#include "edi/scan.hpp"
#include "edi/scan_demand.hpp"

namespace {

namespace fs = std::filesystem;
using Names = std::vector<std::string>;

const Names kByNumber{"scan_1.xye", "scan_2.xye", "scan_10.xye"};
const Names kByName{"scan_1.xye", "scan_10.xye", "scan_2.xye"};

class Scan {
   public:
    Scan() {
        std::random_device random;
        root = fs::temp_directory_path() / ("edi-numbered-scan-" + std::to_string(random()) + std::to_string(random()));
        fs::copy(fs::path(__FILE__).parent_path() / "../../../" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project", root,
                 fs::copy_options::recursive);
        fs::create_directories(root / "scan");
        for (const std::string& name : kByNumber) std::ofstream(root / "scan" / name)
                << "20 100 10\n20.1 110 10\n20.2 90 9\n";
    }
    ~Scan() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
    Scan(const Scan&) = delete;
    Scan& operator=(const Scan&) = delete;

    edi::Project open(bool reverse) const {
        edi::Project project = edi::load_project(root.string());
        project.sequential_fit.data_dir = "scan";
        project.sequential_fit.file_pattern = "*.xye";
        project.sequential_fit.reverse = reverse;
        return project;
    }

    void rows(const Names& names) const {
        std::ofstream out(root / "analysis/results.csv");
        out << "file_path,fit_result.success\n";
        for (const std::string& name : names) out << "scan/" << name << ",True\n";
    }

    fs::path root;
};

// The same files as a linked scan lists them, none of them fetched.
Names linked(const edi::Project& project, const Scan& scan) {
    std::vector<edi::online::ListedFile> members;
    for (const std::string& name : kByName) members.push_back({name, std::string(64, 'a'), 40});
    const auto demand = std::make_shared<edi::ScanDemand>(edi::online::DataLink{}, members, edi::online::MemberFetch{},
                                                          (scan.root / "scan").string());
    return edi::demand_datasets(project, *demand).files;
}

Names reversed(Names names) {
    std::reverse(names.begin(), names.end());
    return names;
}

}  // namespace

TEST_CASE("a scan is listed by the numbers in its file names, linked or in a folder") {
    const Scan scan;
    for (const bool reverse : {false, true}) {
        CAPTURE(reverse);
        const edi::Project project = scan.open(reverse);
        const Names expected = reverse ? reversed(kByNumber) : kByNumber;
        CHECK_MESSAGE(edi::scan_datasets(project).files == expected, "A folder's files stand by their numbers");
        CHECK_MESSAGE(linked(project, scan) == expected, "A linked scan lists its files in the same order");
    }
}

TEST_CASE("a scan with rows written by name is listed by name, linked or in a folder") {
    const Scan scan;
    scan.rows({"scan_1.xye", "scan_10.xye"});
    const edi::Project project = scan.open(false);
    CHECK_MESSAGE(edi::scan_datasets(project).files == kByName, "The rows there are keep their place");
    CHECK_MESSAGE(linked(project, scan) == kByName, "A linked scan goes on in the order it was begun");
}
