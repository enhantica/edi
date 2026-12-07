// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <filesystem>
#include <string>

#include "edi/io.hpp"
#include "edi/symmetry.hpp"

namespace {
void check_child(const char* bns, const char* symbol, const char* setting) {
    const auto path = std::filesystem::path(__FILE__).parent_path() /
                      "../../fixtures/magnetic_k_set/ceb6-settings" / (std::string(bns) + ".edi");
    const auto child = edi::load_structure_edi_file(path.string());
    CHECK_MESSAGE(
        (child.magnetic->group.number_bns == bns && child.magnetic->group.name_bns == symbol),
        "The loaded child retains the ISO-MAG BNS identity");
    CHECK_MESSAGE(edi::held_magnetic_setting(child) == setting,
                  "The displayed setting is the independently verified quarter-entry transform");
    CHECK_MESSAGE(edi::letter_source(child) == edi::LetterSource::Magnetic,
                  "The type IV group verifies in its working setting for the structure page");
}
}  // namespace

TEST_CASE("CeB6 57.387 loads in its quarter-entry magnetic setting") {
    check_child("57.387", "P_bbcm", "-c,-1/2a-1/2b,-1/4a+1/4b;0,3/8,0");
}

TEST_CASE("CeB6 62.450 loads in its quarter-entry magnetic setting") {
    check_child("62.450", "P_anma", "-1/2a-1/2b,-1/4a+1/4b,-c;0,3/8,0");
}
