// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <filesystem>
#include <string>

#include "edi/io.hpp"

namespace {
std::string bruker_fixture(const std::string& name) {
    const auto root =
        std::filesystem::path(__FILE__).parent_path().parent_path().parent_path().parent_path();
    return (root / "tests/fixtures/bruker_measured/folder" / name).string();
}
}  // namespace

TEST_CASE("Bruker BRML is a measured data file type in either case") {
    for (const char* name : {"pattern.brml", "PATTERN.BRML", "Pattern.Brml"})
        CHECK_MESSAGE(
            edi::measured_file_type(name) != edi::MeasuredFileType::None,
            "The shared file-type list names BRML, so the hint, the dialog and a folder offer it: "
                << name);
    CHECK_MESSAGE(edi::measured_file_type("pattern.raw") != edi::MeasuredFileType::None,
                  "The shared file-type list still names .raw");
}

TEST_CASE("A folder takes a Bruker RAW or BRML file by what it holds") {
    for (const char* name : {"bruker-v3.raw", "bruker-v4.raw", "pattern.BRML"})
        CHECK_MESSAGE(
            edi::is_folder_measurement_file(bruker_fixture(name), edi::SampleFormEnum::POWDER),
            "A folder of powder data takes the Bruker file " << name);
}

TEST_CASE("A folder leaves out a .raw file that no reader recognises") {
    for (const char* name : {"other-vendor.raw", "binary.raw"})
        CHECK_MESSAGE(
            !edi::is_folder_measurement_file(bruker_fixture(name), edi::SampleFormEnum::POWDER),
            "A .raw file without a Bruker or GSAS signature stays out of a folder: " << name);
}
