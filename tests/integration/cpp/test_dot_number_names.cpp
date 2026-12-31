// `.5K.dat` is data taken at half a kelvin, not a hidden file: a dot and then a digit begins a
// number. Every other name with a dot in front stays hidden, in a project archive and in a scan.
#include "../../fixtures/projects/example_roots.hpp"

#include <doctest/doctest.h>

#include <edi/io.hpp>
#include <edi/model.hpp>
#include <edi/project_archive.hpp>
#include <edi/scan.hpp>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {
struct Folder {
    fs::path root = fs::temp_directory_path() / "edi-dot-number-names";
    Folder() {
        fs::remove_all(root);
        fs::create_directories(root);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    ~Folder() { fs::remove_all(root); }
};
}  // namespace

TEST_CASE("a project archive keeps the files whose name is a number with a dot in front") {
    const Folder folder;
    std::string left_out;
    const fs::path project = edi::unpack_project_archive(
        edi::archive_bytes({{"project.edi", "_edi.schema_version 3\n\n_metadata.name t\n"},
                            {"data/.5K.dat", "10 100 10\n"},
                            {"data/.5/run.dat", "10 100 10\n"},
                            {"data/._1.5K.dat", "Mac OS X"},
                            {"data/.build/run.dat", "10 100 10\n"}}),
        (folder.root / "opened").string(), edi::NameRule::project,
        [&left_out](const std::string& note) { left_out += note; });
    CHECK_MESSAGE(fs::exists(project / "data/.5K.dat"), "the file of half a kelvin is kept");
    CHECK_MESSAGE(fs::exists(project / "data/.5/run.dat"), "and a folder with such a name");
    CHECK_MESSAGE(!fs::exists(project / "data/._1.5K.dat"), "the copy macOS adds is left out");
    CHECK_MESSAGE(!fs::exists(project / "data/.build"), "a hidden folder is left out");
    CHECK_MESSAGE(left_out.find("data/.5K.dat") == std::string::npos,
                  "the message does not count the kept file as left out");
    CHECK_MESSAGE(left_out.find("data/.build/run.dat") != std::string::npos,
                  "the message names a file that was left out");
}

TEST_CASE("a scan lists the files whose name is a number with a dot in front") {
    const Folder folder;
    const fs::path root = folder.root / "project";
    fs::copy(EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_cosio-d20_scan-3f/project", root,
             fs::copy_options::recursive);
    const fs::path scan = root / "experiments/d20_scan";
    fs::copy_file(scan / "all594687.dat", scan / ".5K.dat");
    fs::copy_file(scan / "all594687.dat", scan / "._1.5K.dat");
    const std::vector<std::string> listed =
        edi::scan_datasets(edi::load_project(root.string())).files;
    std::vector<std::string> dotted;
    for (const std::string& name : listed)
        if (name.front() == '.') dotted.push_back(name);
    CHECK_MESSAGE(listed.size() == 4, "the three files of the example and the new one are listed");
    CHECK_MESSAGE((dotted == std::vector<std::string>{".5K.dat"}),
                  "of the two with a dot in front only the number is listed");
}
