// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <filesystem>
#include <string>

#include "edi/io.hpp"

namespace {
std::string lab_fixture(const std::string& name) {
    const auto root =
        std::filesystem::path(__FILE__).parent_path().parent_path().parent_path().parent_path();
    return (root / "tests/fixtures/lab_measured/folder" / name).string();
}
}  // namespace

TEST_CASE("PANalytical and Rigaku files are measured data file types in either case") {
    for (const char* name :
         {"pattern.xrdml", "PATTERN.XRDML", "scan.ras", "SCAN.RAS", "scan.rasx", "Scan.Rasx"})
        CHECK_MESSAGE(edi::measured_file_type(name) != edi::MeasuredFileType::None,
                      "The shared file-type list names XRDML, RAS and RASX, so the hint, the "
                      "dialog and a folder offer them: "
                          << name);
}

TEST_CASE("A folder takes a PANalytical, Rigaku or STOE file by what it holds") {
    for (const char* name : {"pattern.xrdml", "pattern.ras", "pattern.rasx", "stoe.raw"})
        CHECK_MESSAGE(
            edi::is_folder_measurement_file(lab_fixture(name), edi::SampleFormEnum::POWDER),
            "A folder of powder data takes the file " << name);
}

TEST_CASE("A folder leaves out a STOE file of a version no reader knows") {
    CHECK_MESSAGE(!edi::is_folder_measurement_file(lab_fixture("stoe-future.raw"),
                                                   edi::SampleFormEnum::POWDER),
                  "A RAW_1.07Powdat file stays out of a folder");
}
