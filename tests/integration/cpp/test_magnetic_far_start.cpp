// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <filesystem>

#include "edi/fit_notes.hpp"
#include "edi/io.hpp"
#include "edi/model.hpp"

// A fit raises a free moment the data do not see to 1 uB. Here that start is far off: the manganese beside the
// cobalt has a form-factor coefficient of -1449, so 1 uB of it gives a pattern a million times too high. The fit
// must then end where it ends from the values in the file. Windows runs this case too: `cpp-test` in CI's
// Windows test job.
TEST_CASE("A fit comes back from a start far above the data") {
    const auto path = std::filesystem::path(__FILE__).parent_path() / "../../fixtures/magnetic_far_start/project";
    auto project = edi::load_project(path.string());
    project.path.clear();
    project.metadata.path.clear();  // a fit writes its results beside the project
    const auto result = project.fit();
    const auto& fit = project.fit_result;
    REQUIRE_MESSAGE((fit.reduced_chi_square.has_value() && fit.degrees_of_freedom > 0), "The fit gives its agreement");
    const double chi_square = *fit.reduced_chi_square * static_cast<double>(fit.degrees_of_freedom);
    CAPTURE(result.iterations);
    CAPTURE(chi_square);
    CHECK_MESSAGE(result.converged, "The fit reaches its end");
    // The lowest chi-squared of these data with two ions, from the closed-form pattern (README.md beside the project).
    const double lowest = 188.674;
    CHECK_MESSAGE(chi_square == doctest::Approx(lowest).epsilon(1e-3), "The fit ends at the lowest chi-squared of the data");
    // That start gave way to the values in the file, so the results do not say that it changed them.
    CHECK_MESSAGE(edi::fit_notes_text(edi::fit_notes(project)).empty(), "A start that was not kept is not told");
}
