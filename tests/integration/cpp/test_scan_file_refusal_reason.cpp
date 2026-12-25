// A file added to a scan is refused with the reason the fit would give; one without a row keeps
// the general sentence. The files are written here, and the expected line numbers are counted in
// them.
#include <doctest/doctest.h>

#include <edi/scan.hpp>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {
struct Folder {
    fs::path root = fs::temp_directory_path() / "edi-scan-file-reason";
    Folder() {
        fs::remove_all(root);
        fs::create_directories(root);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    ~Folder() { fs::remove_all(root); }

    // What the check says of a file with these bytes; empty when it takes the file.
    std::string said(const std::string& name, const std::string& bytes) const {
        const std::string path = (root / name).string();
        std::ofstream(path, std::ios::binary) << bytes;
        try {
            edi::check_new_scan_files(std::vector<std::string>{path});
        } catch (const std::exception& refusal) {
            return refusal.what();
        }
        return {};
    }
};

bool has(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}
}  // namespace

TEST_CASE("a file that a scan cannot read is refused with its reason") {
    const Folder folder;
    CHECK_MESSAGE(folder.said("good.dat", "10 100 10\n11 90 9\n").empty(),
                  "a file of x, y and s.u. is taken");

    std::string utf16 = "\xff\xfe";
    for (const char letter : std::string("10 100 10\n")) {
        utf16 += letter;
        utf16 += '\0';
    }
    const std::string encoded = folder.said("utf16.dat", utf16);
    CHECK_MESSAGE(has(encoded, "UTF-16"), "the encoding is named");
    CHECK_MESSAGE(has(encoded, "UTF-8"), "the encoding to save it in is named");

    const std::string commas = folder.said("commas.dat", "# x, y, su\n10.0,100,10\n11.0,90,9\n");
    CHECK_MESSAGE(has(commas, "line 2"), "the first row with commas is the second line");
    CHECK_MESSAGE(has(commas, "not by commas"), "the separator is named");

    const std::string header = folder.said("header.dat", "# x y su\n");
    CHECK_MESSAGE(has(header, "no measured points"), "a file without a row has no other reason");
    CHECK_MESSAGE(!has(header, "line 1"), "and no line is blamed");

    for (const std::string& refusal : {encoded, commas, header})
        CHECK_MESSAGE(!has(refusal, folder.root.string()), "the file is named without its folder");
}
