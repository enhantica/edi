// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <filesystem>

#include "edi/gsas_data.hpp"

TEST_CASE("GSAS detector metadata retain bank temperatures and ignore the monitor") {
    const auto root = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path().parent_path();
    const auto path = root / "tests/fixtures/gsas_measured/temperatures.gsa";
    const auto header = edi::read_gsas_header(path.string());
    REQUIRE_MESSAGE(header.banks.size() == 3, "The detector inventory excludes the incident monitor");
    CHECK_MESSAGE((header.banks[0].number == 3 && header.banks[0].temperature == 281.375),
                  "The first detector keeps the temperature of its preceding GSAS comment");
    CHECK_MESSAGE((header.banks[1].number == 7 && header.banks[1].temperature == 304.625),
                  "The second detector keeps its own measured temperature");
    CHECK_MESSAGE((header.banks[2].number == 9 && !header.banks[2].temperature),
                  "A detector without a temperature does not inherit another bank's value");
}
