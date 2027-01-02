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
using Targets = std::map<std::string, Target>;

Targets d1b_targets(const std::filesystem::path& path) {
    std::ifstream input(path);
    input.imbue(std::locale::classic());
    REQUIRE_MESSAGE(input.good(), "The frozen FullProf summary targets are present");
    Targets targets;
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

/// What six free parameters change the sum of weighted squares by where there is nothing to find:
/// the 95 % point of chi-squared with six degrees of freedom, times the reduced chi-squared of
/// these data. Fits that stop within it describe the data equally well.
double chance(const Targets& unrestrained) {
    return 12.59 * unrestrained.at("agreement.Chi2").value;
}

/// The highest sum of weighted squares that is as good as FullProf's unrestrained fit.
double highest_sum(const Targets& unrestrained, std::size_t degrees_of_freedom) {
    const auto& chi2 = unrestrained.at("agreement.Chi2");
    return (chi2.value + chi2.tolerance) * static_cast<double>(degrees_of_freedom) +
           chance(unrestrained);
}

/// With `unrestrained` the fit is freer than the FullProf fit of `targets`, so it may end lower,
/// and higher only by chance.
void check_agreement(const edi::FitResultRecord& fit, const Targets& targets,
                     const Targets* unrestrained) {
    const std::map<std::string, std::optional<double>> values{
        {"Rp", fit.prof_r_factor},
        {"Rwp", fit.prof_wr_factor},
        {"Rexp", fit.prof_wr_expected},
        {"Chi2", fit.reduced_chi_square},
    };
    for (const auto& [label, value] : values) {
        CAPTURE(label);
        REQUIRE_MESSAGE(value.has_value(), "The fit exposes each all-included agreement factor");
        if (unrestrained && label != "Rexp") {
            const auto& factor = targets.at("agreement." + label);
            const double observed = *value * (label == "Chi2" ? fit.degrees_of_freedom : 100);
            const double limit = label == "Chi2"
                                     ? highest_sum(*unrestrained, fit.degrees_of_freedom)
                                     : factor.value + factor.tolerance;
            CAPTURE(observed);
            CAPTURE(limit);
            CHECK_MESSAGE(observed <= limit,
                          "The unrestrained fit ends no higher than FullProf's but for chance");
            continue;
        }
        check_summary_value(*value * (label == "Chi2" ? 1 : 100),
                            targets.at("agreement." + label));
    }
    CHECK_MESSAGE(fit.degrees_of_freedom == targets.at("agreement.dof").value,
                  "The fit and FullProf use the same all-included degrees of freedom");
}

/// The free magnetic modes against FullProf's fit without restraints, within its s.u. The data
/// above the ordering temperature do not determine them, and the s.u. of this fit, which grow as a
/// mode nears 0, set no limit.
void check_undetermined_modes(const edi::Structure& structure, const Targets& unrestrained) {
    double overlap = 0;
    int compared = 0;
    for (const auto& mode : structure.mode_amplitudes) {
        const auto row = unrestrained.find(mode->id.value());
        if (row == unrestrained.end() || row->second.free != 1) continue;
        ++compared;
        overlap += mode->value.value.get() * row->second.value /
                   (row->second.tolerance * row->second.tolerance);
    }
    REQUIRE_MESSAGE(compared == 6, "The fit has the six free magnetic modes of the FullProf fit");
    for (const auto& mode : structure.mode_amplitudes) {
        const auto row = unrestrained.find(mode->id.value());
        if (row == unrestrained.end() || row->second.free != 1) continue;
        CAPTURE(row->first);
        check_summary_value((overlap < 0 ? -1 : 1) * mode->value.value.get(), row->second);
    }
}

void check_modes(const edi::Structure& structure, const Targets& targets, std::size_t count,
                 const Targets* unrestrained) {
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
        if (unrestrained && id.starts_with("magnetic.") && expected.free == 1) continue;
        check_summary_value(sign * mode->value.value.get(), expected);
    }
    if (unrestrained) check_undetermined_modes(structure, *unrestrained);
}

void check_phases(const edi::Project& project, const Targets& targets) {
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
    REQUIRE_MESSAGE(project.experiment().peak.type.value_or("") == "cwl_tch_pseudo_voigt",
                    "The HT chi-square comparison uses the symmetric TCH profile without FCJ");
    return project;
}

void check_matched_ht_chi2(const std::filesystem::path& endpoint,
                           const std::filesystem::path& profile, const Targets& targets) {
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

/// The sum of weighted squares where every free magnetic mode is held at `amplitude`.
double chi_square_with_modes_held(const std::filesystem::path& path, double amplitude) {
    auto project = edi::load_project(path.string());
    int held = 0;
    for (auto& mode : project.structures[0]->mode_amplitudes) {
        if (!mode->id.value().starts_with("magnetic.") || !mode->value.free.get()) continue;
        mode->value.value = amplitude;
        mode->value.free = false;
        ++held;
    }
    REQUIRE_MESSAGE(held == 6, "All six free magnetic modes are held");
    REQUIRE_MESSAGE(project.fit().converged, "The fit of the other parameters converges");
    const auto& fit = project.fit_result;
    return *fit.reduced_chi_square * fit.degrees_of_freedom;
}

/// Above the ordering temperature there is no moment to find, so six free modes lower chi-squared
/// by chance only.
void check_no_moment_is_found(const std::filesystem::path& path, const edi::FitResultRecord& fit,
                              const Targets& unrestrained) {
    const double fitted = *fit.reduced_chi_square * fit.degrees_of_freedom;
    const double without = chi_square_with_modes_held(path, 0);
    CAPTURE(fitted);
    CAPTURE(without);
    CHECK_MESSAGE(without - fitted < chance(unrestrained),
                  "The six modes describe no more than noise");
    // The limit of chi-squared must be able to refuse moments these data exclude.
    const double excluded = chi_square_with_modes_held(path, 1);
    CAPTURE(excluded);
    CHECK_MESSAGE(excluded > highest_sum(unrestrained, fit.degrees_of_freedom),
                  "Modes of 1 in these data end above FullProf's Chi2");
}

void check_symmetric_ht_fit(const std::filesystem::path& path, const Targets& targets,
                            const Targets& unrestrained) {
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
    CHECK_MESSAGE(
        *fit.reduced_chi_square <= ceiling,
        "The symmetric fit from the archive starts reaches FullProf's converged Chi2 or lower");
    check_undetermined_modes(*project.structures[0], unrestrained);
}

void fit_d1b(const std::string& name, std::size_t mode_count, bool symmetric_chi2 = false) {
    const auto root =
        std::filesystem::path(__FILE__).parent_path() / "../../fixtures/symmetry_mode_fitting/d1b";
    const auto targets = d1b_targets(root / (name + ".tsv"));
    REQUIRE_MESSAGE(
        targets.size() == mode_count + 19,
        "The reference includes every amplitude, the two phase records and agreement factors");
    Targets unrestrained;
    if (symmetric_chi2) unrestrained = d1b_targets(root / (name + "-unrestrained.tsv"));
    const Targets* freer = symmetric_chi2 ? &unrestrained : nullptr;
    const auto control = root / "Sequential-Modes" / (name + ".pcr");
    auto project = edi::load_project(control.string());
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
    check_modes(*project.structures[0], targets, mode_count, freer);
    check_phases(project, targets);
    check_agreement(project.fit_result, targets, freer);
    if (symmetric_chi2) {
        check_no_moment_is_found(control, project.fit_result, unrestrained);
        const auto controls = root / "Sequential-Modes";
        check_matched_ht_chi2(controls / (name + "-symmetric-final.pcr"),
                              root / "FullProf-8.50" / (name + "-symmetric_01.plt"), targets);
        check_symmetric_ht_fit(controls / (name + "-symmetric.pcr"), targets, unrestrained);
    }
}

}  // namespace

TEST_CASE("D1B high-temperature mode fit reaches the FullProf summary") {
    fit_d1b("HoBaCuO-HT_y0modes", 36, true);
}

TEST_CASE("D1B low-temperature mode fit reaches the FullProf summary") {
    fit_d1b("HoBaCuO-LT_y0modes", 72);
}
