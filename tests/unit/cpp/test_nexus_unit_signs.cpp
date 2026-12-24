// SPDX-License-Identifier: BSD-3-Clause
// The unit signs of a NeXus axis, by their Unicode code points: Å (U+00C5), its compatibility sign
// (U+212B), å (U+00E5), the micro sign (U+00B5), the Greek μ (U+03BC) and the degree sign °
// (U+00B0).
#include <doctest/doctest.h>

#include <stdexcept>

#include "edi/nexus.hpp"

using edi::nexus::Axis;
using edi::nexus::axis_of_units;

TEST_CASE("an axis in degrees is two-theta whatever the sign") {
    INFO("the sign and the words mean the same unit");
    for (const char* unit : {"deg", "degree", "degrees", "\xC2\xB0"}) {
        CAPTURE(unit);
        CHECK(axis_of_units(unit) == Axis::TwoTheta);
    }
}

TEST_CASE("an axis in angstrom is d or Q whatever the sign") {
    INFO("a length is a d spacing and its inverse is Q");
    for (const char* unit : {"Angstrom", "A", "\xC3\x85", "\xE2\x84\xAB", "\xC3\xA5"}) {
        CAPTURE(unit);
        CHECK(axis_of_units(unit) == Axis::DSpacing);
    }
    for (const char* unit : {"1/Angstrom", "1/A", "1/\xC3\x85", "1/\xE2\x84\xAB", "\xC3\x85^-1",
                             "\xE2\x84\xAB^-1", "\xC3\xA5^-1"}) {
        CAPTURE(unit);
        CHECK(axis_of_units(unit) == Axis::Q);
    }
}

TEST_CASE("an axis in microseconds is time of flight whatever the sign") {
    INFO("the micro sign and the Greek letter look alike and mean the same");
    for (const char* unit : {"us", "microsecond", "\xC2\xB5s", "\xCE\xBCs"}) {
        CAPTURE(unit);
        CHECK(axis_of_units(unit) == Axis::TimeOfFlight);
    }
}

TEST_CASE("another unit is refused, named as the file spells it") {
    INFO("no axis is guessed from a unit edi does not know");
    for (const char* unit : {"nm", "ms", "\xC3\x85\xC3\x85", ""}) {
        CAPTURE(unit);
        CHECK_THROWS_AS(axis_of_units(unit), std::invalid_argument);
    }
    CHECK_THROWS_WITH(
        axis_of_units("\xC3\x85^2"),
        "the axis unit '\xC3\x85^2' is not one edi reads (deg, us, Angstrom, 1/Angstrom)");
}
