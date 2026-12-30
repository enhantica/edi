// Files whose name starts with a dot (.DS_Store, the ._name files macOS writes on some drives) are
// no scan files, unless the scan's own pattern starts with a dot, as in a shell. The expected
// names are the ones the test puts there.
#include "../../fixtures/projects/example_roots.hpp"

#include <doctest/doctest.h>

#include <edi/io.hpp>
#include <edi/model.hpp>
#include <edi/scan.hpp>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {
// A copy of a shipped scan example, removed at the end of the test.
struct Copy {
    fs::path root;
    Copy(const std::string& example, const std::string& name)
        : root(fs::temp_directory_path() / ("edi-dot-files-" + name)) {
        fs::remove_all(root);
        fs::copy(fs::path(EDI_TEST_FIXED_EXAMPLES_DIR) / example / "project", root,
                 fs::copy_options::recursive);
    }
    ~Copy() { fs::remove_all(root); }
    void put(const std::string& file) const {
        std::ofstream(root / file, std::ios::binary) << "Mac OS X";
    }
    edi::Project load() const { return edi::load_project(root.string()); }
};

const std::vector<std::string> patterns{"all594687.dat", "all594791.dat", "all594842.dat"};
}  // namespace

TEST_CASE("a scan lists no file whose name starts with a dot") {
    const Copy copy("pd-neut-cwl_cosio-d20_scan-3f", "one");
    copy.put("experiments/d20_scan/._all594687.dat");
    copy.put("experiments/d20_scan/.DS_Store");
    edi::Project project = copy.load();
    CHECK_MESSAGE(edi::scan_datasets(project).files == patterns,
                  "no name that starts with a dot is listed");
    project.sequential_fit.file_pattern = "*";
    CHECK_MESSAGE(edi::scan_datasets(project).files == patterns,
                  "a star does not select a name that starts with a dot");
    project.sequential_fit.file_pattern = "._*.dat";  // asked for by name
    CHECK_MESSAGE(
        (edi::scan_datasets(project).files == std::vector<std::string>{"._all594687.dat"}),
        "a pattern that starts with a dot does");
}

TEST_CASE("a scan announces as many files as it lists") {
    const Copy copy("pd-neut-cwl_cosio-d20_scan-3f", "count");
    copy.put("experiments/d20_scan/._all594687.dat");
    edi::Project project = copy.load();
    int announced = 0;
    try {
        project.fit_sequential(
            {}, {},
            [&announced](const edi::ScanPreamble& start) { announced = start.total_files; }, {},
            [&announced] { return announced > 0; });
    } catch (const std::exception&) {  // the driver's own list is not what is tested here
    }
    CHECK_MESSAGE(announced == 3, "the run announces the three patterns");
}

TEST_CASE("a series of joint fits has no point of files whose name starts with a dot") {
    const Copy copy("pd-neut-tof_ncaf-wish-5bank_scan-6p", "joint");
    const auto before = edi::scan_datasets(copy.load());
    REQUIRE_MESSAGE(before.files.size() == 6, "the example has six points");
    std::vector<std::string> names;
    for (const auto& entry : fs::directory_iterator(copy.root / "data"))
        names.push_back(entry.path().filename().string());
    for (const std::string& name : names) copy.put("data/._" + name);
    const auto after = edi::scan_datasets(copy.load());
    CHECK_MESSAGE(after.files == before.files, "the points stay as they were");
    CHECK_MESSAGE(after.point_files == before.point_files,
                  "the files of each point stay as they were");
}
