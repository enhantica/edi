// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <cstddef>
#include <limits>
#include <vector>

#include "edi/presentation.hpp"

// The rows a curve keeps for the screen, by the rule written at `decimate_min_max` in the header. Every list of rows
// is worked out by hand from the few points written in the case.

namespace {

using Rows = std::vector<std::size_t>;
using Values = std::vector<double>;

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

}  // namespace

TEST_CASE("A view between two points keeps the point on each side of it") {
    const Values ascending{10, 20, 30, 40}, descending{40, 30, 20, 10}, y{1, 2, 3, 4};
    for (const int columns : {0, 5}) {
        CAPTURE(columns);
        CHECK_MESSAGE((edi::decimate_min_max(ascending, y, y, 22, 28, columns) == Rows{1, 2}),
                      "The line from 20 to 30 crosses the view");
        CHECK_MESSAGE((edi::decimate_min_max(descending, y, y, 22, 28, columns) == Rows{1, 2}),
                      "The line from 30 to 20 crosses the view");
        CHECK_MESSAGE(edi::decimate_min_max(ascending, y, y, 50, 60, columns).empty(),
                      "No line crosses a view beyond the last point");
    }
    const Values gap{1, kNaN, 3, 4};
    CHECK_MESSAGE((edi::decimate_min_max(ascending, gap, gap, 22, 28, 5) == Rows{2}),
                  "A neighbour without a value is not kept");
}

TEST_CASE("A crowded pixel column keeps its first, lowest, highest and last point") {
    const Values x{0, 1, 2, 3, 4, 5, 6, 7};
    const Values y{5, 6, 1, 6, 9, 4, 3, 5};
    CHECK_MESSAGE((edi::decimate_min_max(x, y, y, 0, 7, 1) == Rows{0, 2, 4, 7}),
                  "The least value 1 is in row 2 and the greatest value 9 in row 4");
    const Values low{5, 4, 1, 4, 3, 4, 4, 5}, high{6, 9, 7, 8, 8, 8, 7, 6};
    CHECK_MESSAGE((edi::decimate_min_max(x, low, high, 0, 7, 1) == Rows{0, 1, 2, 7}),
                  "The greatest upper end 9 is in row 1, before the least lower end 1 in row 2");
    CHECK_MESSAGE((edi::decimate_min_max(x, x, x, 0, 7, 1) == Rows{0, 7}),
                  "On a rising line the first point is the lowest and the last the highest, each kept once");
}

TEST_CASE("A new pixel column and a gap each start a new choice of points") {
    const Values x{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    CHECK_MESSAGE((edi::decimate_min_max(x, x, x, 0, 10, 2) == Rows{0, 4, 5, 10}),
                  "Rows 0 to 4 fall in the first of two columns and rows 5 to 10 in the second");
    Values y = x;
    y[5] = kNaN;
    CHECK_MESSAGE((edi::decimate_min_max(x, y, y, 0, 10, 1) == Rows{0, 4, 6, 10}),
                  "The missing row 5 divides the one column into rows 0 to 4 and rows 6 to 10");
}
