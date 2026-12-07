// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <locale>
#include <map>
#include <optional>
#include <string>

#include "edi/io.hpp"
#include "edi/model.hpp"

namespace {

struct Target {
    double value;
    double tolerance;
    int free;
};

std::map<std::string, Target> d1b_targets(const std::filesystem::path& path) {
    std::ifstream input(path);
    input.imbue(std::locale::classic());
    REQUIRE_MESSAGE(input.good(), "The frozen FullProf summary targets are present");
    std::map<std::string, Target> targets;
    std::string key;
    Target row{};
    while (input >> key >> row.value >> row.tolerance >> row.free) {
        REQUIRE_MESSAGE(targets.emplace(key, row).second,
                        "Each FullProf quantity has one identity in the frozen comparison");
    }
    REQUIRE_MESSAGE(input.eof(), "Every row of the frozen summary table is consumed");
    return targets;
}

void check_summary_value(double observed, const Target& expected) {
    CAPTURE(observed);
    CAPTURE(expected.value);
    CAPTURE(expected.tolerance);
    CHECK_MESSAGE(
        std::abs(observed - expected.value) <= expected.tolerance,
        "The fitted quantity agrees with the FullProf summary within its printed tolerance");
}

void check_agreement(const edi::FitResultRecord& fit,
                     const std::map<std::string, Target>& targets, bool compare_chi2) {
    const std::map<std::string, std::optional<double>> values{
        {"Rp", fit.prof_r_factor},
        {"Rwp", fit.prof_wr_factor},
        {"Rexp", fit.prof_wr_expected},
        {"Chi2", fit.reduced_chi_square},
    };
    for (const auto& [label, value] : values) {
        if (label == "Chi2" && !compare_chi2) continue;
        CAPTURE(label);
        REQUIRE_MESSAGE(value.has_value(), "The fit exposes each all-included agreement factor");
        check_summary_value(*value * (label == "Chi2" ? 1 : 100),
                            targets.at("agreement." + label));
    }
    CHECK_MESSAGE(fit.degrees_of_freedom == targets.at("agreement.dof").value,
                  "The fit and FullProf use the same all-included degrees of freedom");
}

void check_modes(const edi::Structure& structure, const std::map<std::string, Target>& targets,
                 std::size_t count) {
    REQUIRE_MESSAGE(
        structure.mode_amplitudes.size() == count,
        "The main phase keeps every coded FullProf magnetic and displacement amplitude");
    double domain_overlap = 0;
    for (const auto& mode : structure.mode_amplitudes) {
        const std::string id = mode->id.value();
        if (id.starts_with("magnetic.")) {
            domain_overlap += mode->value.value.get() * targets.at(id).value;
        }
    }
    // Unpolarized powder intensities leave one simultaneous magnetic reversal ambiguous.
    const double magnetic_sign = domain_overlap < 0 ? -1 : 1;
    for (const auto& mode : structure.mode_amplitudes) {
        const std::string id = mode->id.value();
        CAPTURE(id);
        const auto& expected = targets.at(id);
        const double sign = id.starts_with("magnetic.") ? magnetic_sign : 1;
        CHECK_MESSAGE(mode->value.free.get() == (expected.free == 1),
                      "The fitted mode keeps the freedom of its original PCR codeword");
        check_summary_value(sign * mode->value.value.get(), expected);
    }
}

void check_phases(const edi::Project& project, const std::map<std::string, Target>& targets) {
    const auto& links = project.experiments[0]->linked_structures;
    REQUIRE_MESSAGE(links.size() == 2, "The fit retains both D1B contributions");
    for (std::size_t index = 0; index < project.structures.size(); ++index) {
        const std::string phase = "phase" + std::to_string(index + 1);
        CAPTURE(phase);
        const auto& structure = *project.structures[index];
        const auto& cell = structure.cell;
        const double values[]{cell.length_a.value.get(),   cell.length_b.value.get(),
                              cell.length_c.value.get(),   cell.angle_alpha.value.get(),
                              cell.angle_beta.value.get(), cell.angle_gamma.value.get()};
        for (std::size_t coordinate = 0; coordinate < std::size(values); ++coordinate) {
            CAPTURE(coordinate);
            check_summary_value(values[coordinate],
                                targets.at(phase + ".cell." + std::to_string(coordinate)));
        }
        REQUIRE_MESSAGE(links[index]->structure_id.value() == structure.name.value(),
                        "The fitted scale belongs to the corresponding FullProf phase");
        check_summary_value(links[index]->scale.value.get(), targets.at(phase + ".scale"));
    }
}

edi::Project load_symmetric_ht(const std::filesystem::path& path) {
    auto project = edi::load_project(path.string());
    REQUIRE_MESSAGE(project.experiments.size() == 1,
                    "The symmetric HT control retains its observed bank");
    REQUIRE_MESSAGE(project.experiment().peak.type.value_or("") == "cwl-tch-pseudo-voigt",
                    "The HT chi-square comparison uses the symmetric TCH profile without FCJ");
    return project;
}

void check_matched_ht_chi2(const std::filesystem::path& endpoint,
                          const std::filesystem::path& profile,
                          const std::map<std::string, Target>& targets) {
    auto project = load_symmetric_ht(endpoint);
    project.calculate();
    const auto& data = *project.experiment().data;
    const auto& axis = data.axis();
    const auto& observed = data.intensity_meas.get();
    const auto& sigma = data.intensity_meas_su.get();
    REQUIRE_MESSAGE((axis.size() == 400 && observed.size() == axis.size() &&
                     sigma.size() == axis.size() && data.intensity_calc.size() == axis.size() &&
                     data.calc_status.size() == axis.size()),
                    "The matched calculation publishes a complete D1B observed bank");

    std::ifstream plot(profile);
    plot.imbue(std::locale::classic());
    std::string header;
    for (int line = 0; line < 3; ++line) {
        REQUIRE_MESSAGE(static_cast<bool>(std::getline(plot, header)),
                        "The captured FullProf bank has its plot header");
    }
    double edi_residual = 0;
    double fullprof_residual = 0;
    for (std::size_t channel = 0; channel < axis.size(); ++channel) {
        double angle{}, count{}, calculated{}, difference{}, background{};
        REQUIRE_MESSAGE(
            static_cast<bool>(plot >> angle >> count >> calculated >> difference >> background),
            "FullProf printed a residual for every D1B channel");
        CAPTURE(channel);
        REQUIRE_MESSAGE(std::abs(axis[channel] - angle) <= 0.00005,
                        "The channel angle agrees to four printed decimal places");
        // FullProf zeroes the first reported channel and keeps the initial background at the last.
        // Compare the 398 interior channels (10.2 to 89.6 degrees) in both engines.
        if (channel == 0 || channel + 1 == axis.size()) continue;
        REQUIRE_MESSAGE((data.calc_status[channel] == "incl" && count > 0 && sigma[channel] > 0),
                        "Both calculations include every interior channel with a positive weight");
        REQUIRE_MESSAGE(observed[channel] == count,
                        "The matched residuals use the same observed count on each channel");
        const double edi_difference = (count - data.intensity_calc[channel]) / sigma[channel];
        edi_residual += edi_difference * edi_difference;
        fullprof_residual += difference * difference / count;
    }
    REQUIRE_MESSAGE((plot >> std::ws).eof(), "The captured plot contains exactly one D1B bank");
    // Both models retain the same parameter count when two observations are omitted.
    const double shared_dof = targets.at("agreement.dof").value - 2;
    const double edi_chi2 = edi_residual / shared_dof;
    const double fullprof_chi2 = fullprof_residual / shared_dof;
    const double tolerance = targets.at("agreement.Chi2").tolerance;
    CAPTURE(edi_chi2);
    CAPTURE(fullprof_chi2);
    CAPTURE(tolerance);
    CHECK_MESSAGE(std::abs(edi_chi2 - fullprof_chi2) <= tolerance,
                  "Chi2 at FullProf's final parameters agrees to its printed precision");
}

void check_symmetric_ht_fit(const std::filesystem::path& path,
                            const std::map<std::string, Target>& targets) {
    auto project = load_symmetric_ht(path);
    const auto result = project.fit();
    REQUIRE_MESSAGE((result.iterations > 0 && result.converged),
                    "The symmetric HT fit reaches convergence after evaluating the observed bank");
    const auto& fit = project.fit_result;
    REQUIRE_MESSAGE(fit.reduced_chi_square.has_value(), "The converged symmetric fit exposes Chi2");
    CHECK_MESSAGE(fit.degrees_of_freedom == targets.at("agreement.dof").value,
                  "Both symmetric fits count the same all-included degrees of freedom");
    const double ceiling = targets.at("agreement.Chi2").value;
    CAPTURE(*fit.reduced_chi_square);
    CAPTURE(ceiling);
    CHECK_MESSAGE(*fit.reduced_chi_square <= ceiling,
                  "The symmetric fit from the archive starts reaches FullProf's converged Chi2 or lower");
}

void fit_d1b(const std::string& name, std::size_t mode_count, bool symmetric_chi2 = false) {
    const auto root =
        std::filesystem::path(__FILE__).parent_path() / "../../fixtures/symmetry_mode_fitting/d1b";
    const auto targets = d1b_targets(root / (name + ".tsv"));
    REQUIRE_MESSAGE(
        targets.size() == mode_count + 19,
        "The reference includes every amplitude, the two phase records and agreement factors");
    auto project = edi::load_project((root / "Sequential-Modes" / (name + ".pcr")).string());
    REQUIRE_MESSAGE(project.structures.size() == 2, "The D1B control imports both of its phases");
    REQUIRE_MESSAGE(project.experiments.size() == 1,
                    "The D1B control imports its single observed bank");
    REQUIRE_MESSAGE(project.structures[0]->mode_amplitudes.size() == mode_count,
                    "The D1B importer admits the complete mode basis before the solver runs");
    const auto result = project.fit();
    REQUIRE_MESSAGE(result.iterations > 0, "The linked native solver evaluates the D1B fit");
    REQUIRE_MESSAGE(project.fit_result.held(),
                    "The completed D1B fit publishes its agreement record");
    CHECK_MESSAGE(result.converged, "The D1B fit reaches its convergence criterion");
    check_modes(*project.structures[0], targets, mode_count);
    check_phases(project, targets);
    check_agreement(project.fit_result, targets, !symmetric_chi2);
    if (symmetric_chi2) {
        const auto controls = root / "Sequential-Modes";
        check_matched_ht_chi2(controls / (name + "-symmetric-final.pcr"),
                              root / "FullProf-8.50" / (name + "-symmetric_01.plt"), targets);
        check_symmetric_ht_fit(controls / (name + "-symmetric.pcr"), targets);
    }
}

}  // namespace

TEST_CASE("D1B high-temperature mode fit reaches the FullProf summary") {
    fit_d1b("HoBaCuO-HT_y0modes", 36, true);
}

TEST_CASE("D1B low-temperature mode fit reaches the FullProf summary") {
    fit_d1b("HoBaCuO-LT_y0modes", 72);
}
