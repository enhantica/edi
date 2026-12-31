// live_examples: The shipped-model inventory reads the actual app catalogue.
#include "../../fixtures/projects/example_roots.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <numbers>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "assistant_sequence/by_stages.hpp"
#include "edi/categories.hpp"
#include "edi/fit_sequence.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"
#include "json.hpp"

namespace {
namespace fs = std::filesystem;

// A private copy of the measured LBCO HRPT example. The held-retry case
// uses the same range as the engine-boundary stage trace.
struct Example {
    fs::path directory = fs::temp_directory_path() /
                         ("edi-sequence-stepper-" +
                          std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    explicit Example(bool narrow, double high = 64.0) {
        fs::copy(fs::path(__FILE__).parent_path() / "../../../" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project",
                 directory, fs::copy_options::recursive);
        if (!narrow) return;
        // Keep just the measured points in the chosen range.
        const auto experiment = directory / "experiments/hrpt.edi";
        std::ifstream input(experiment);
        std::string text, line;
        bool data = false;
        while (std::getline(input, line)) {
            if (data && !line.empty() && std::isdigit(static_cast<unsigned char>(line[0]))) {
                const double two_theta = std::stod(line);
                if (two_theta < 52.0 || two_theta > high) continue;
            }
            data = data || line == "_data.intensity_meas_su";
            text += line + "\n";
        }
        input.close();
        REQUIRE_MESSAGE(data, "The example holds its measured points in the experiment file");
        std::ofstream(experiment) << text;
    }

    ~Example() {
        std::error_code error;
        fs::remove_all(directory, error);
    }

    // Nothing is marked free: every run here begins with its stages, not with one fit of everything.
    edi::Project load() const {
        auto project = edi::load_project(directory.string());
        for (auto& entry : edi::parameter_entries(project))
            if (entry.parameter) entry.parameter->free = false;
        return project;
    }
};

const std::string lorentz_y = "experiment.instrument_profile.broad_lorentz_y";

edi::FitSequenceOptions narrowed(edi::Project& project, bool with_scale = false) {
    edi::FitSequenceOptions options;
    options.subset = {"experiment.instrument_profile.broad_lorentz_x", lorentz_y};
    if (with_scale) options.subset.push_back("experiment.linked_structures[lbco].scale");
    return byStages(project, options);
}

// Every parameter's value, standard uncertainty and free flag: the model state a fit leaves on the project.
std::string parameters_of(edi::Project& project) {
    std::ostringstream text;
    text.precision(17);
    for (auto& entry : edi::parameter_entries(project)) {
        if (!entry.parameter) continue;
        const auto& su = entry.parameter->uncertainty.get();
        text << entry.path << ' ' << static_cast<double>(entry.parameter->value) << ' ';
        if (su.is_known()) text << *su.number();
        else text << (su.is_unknown() ? '?' : '-');
        text << ' ' << static_cast<bool>(entry.parameter->free) << '\n';
    }
    return text.str();
}

}  // namespace

TEST_CASE("Stepping through a held retry reports what the single call reports") {
    const Example example(true, 93.0);
    const auto stop_after_retry = [](bool& reduced) {
        edi::FitSequenceCallbacks callbacks;
        callbacks.on_stage = [&reduced](const edi::FitSequenceStageOutcome& stage) {
            reduced |= stage.status == "reduced";
        };
        callbacks.should_cancel = [&reduced] { return reduced; };
        return callbacks;
    };
    auto whole = example.load();
    const auto options = narrowed(whole, true);
    const auto initial = parameters_of(whole);
    bool whole_reduced = false;
    const auto expected = edi::run_fit_sequence(whole, options, stop_after_retry(whole_reduced));
    REQUIRE_MESSAGE((whole_reduced && expected.status == "cancelled"),
                    "The measured fixture must reach a reduced refit and then cancel");

    auto stepped = example.load();
    bool reduced = false;
    const auto callbacks = stop_after_retry(reduced);
    edi::FitSequenceRun run(stepped, options);
    REQUIRE_MESSAGE(!run.finished(), "A resolvable scope plans the run instead of refusing it");
    std::size_t retried = run.plan().stages.size();
    while (!run.finished() && run.next_stage() < run.plan().stages.size()) {
        const auto index = run.next_stage();
        const auto outcome = run.run_stage(stepped, index, callbacks);
        // A stop before the next stage may leave no outcome, but a stop after a
        // settled retry must not hide that retry from the caller.
        if (run.finished() && outcome.name.empty()) break;
        CHECK_MESSAGE(outcome.name == run.plan().stages[index].name,
                      "Each step returns its own stage's outcome");
        REQUIRE_MESSAGE(!run.report().stages.empty(), "A reported stage must appear in the report");
        CHECK_MESSAGE(run.report().stages.back().status == outcome.status,
                      "The report so far ends with the stage just run");
        if (outcome.status == "reduced") {
            retried = index;
            CHECK_MESSAGE((outcome.fits.size() == 2 && outcome.fits.front().kind == "first" &&
                           outcome.fits.back().kind == "retry"),
                          "The reduced stage must have fitted its held set after its first fit");
            CHECK_MESSAGE(!outcome.retry_removed.empty(), "The retry names what it held");
        }
        CHECK_MESSAGE(parameters_of(stepped) == initial,
                      "The caller's project retains its values and Free flags on cancellation");
    }
    CHECK_MESSAGE(retried < run.plan().stages.size(),
                  "The stepped run reaches the same held retry");
    const auto& report = run.finish(stepped, callbacks);
    CHECK_MESSAGE(report.status == "cancelled", "The stop after the retry cancels the stepped run");
    CHECK_MESSAGE(edi::fit_sequence_report_json(report) == edi::fit_sequence_report_json(expected),
                  "The stepped run reports the retry exactly as the single call does");
    CHECK_MESSAGE(parameters_of(stepped) == parameters_of(whole),
                  "Both cancelled paths leave the same project state");
}

TEST_CASE("Finishing a stepped fit sequence gives the single call's report and project") {
    const Example example(true);
    edi::FitSequenceOptions options;
    options.subset = {"experiment.linked_structures[lbco].scale"};

    auto whole = example.load();
    options = byStages(whole, options);
    std::vector<std::string> whole_stages;
    edi::FitSequenceCallbacks whole_callbacks;
    whole_callbacks.on_stage = [&](const edi::FitSequenceStageOutcome& stage) { whole_stages.push_back(stage.name); };
    const auto expected = edi::run_fit_sequence(whole, options, whole_callbacks);
    REQUIRE_MESSAGE(expected.status == "completed", "The scale-only LBCO sequence completes");

    auto stepped = example.load();
    edi::FitSequenceRun run(stepped, options);
    std::vector<std::string> stepped_stages;
    edi::FitSequenceCallbacks callbacks;
    callbacks.on_stage = [&](const edi::FitSequenceStageOutcome& stage) { stepped_stages.push_back(stage.name); };
    for (std::size_t index = 0; index < run.plan().stages.size(); ++index) {
        REQUIRE_MESSAGE(run.next_stage() == index, "The run offers the planned stages in order");
        run.run_stage(stepped, index, callbacks);
        REQUIRE_MESSAGE(!run.finished(), "No scale-only stage hands back");
    }
    CHECK_THROWS_AS_MESSAGE(run.run_stage(stepped, run.next_stage(), callbacks), std::logic_error,
                            "There is no planned stage after the last one");
    const auto& report = run.finish(stepped, callbacks);
    CHECK_MESSAGE(run.finished(), "Finishing ends the run");
    CHECK_MESSAGE(stepped_stages == whole_stages, "Both paths announce the same stages in the same order");
    CHECK_MESSAGE(edi::fit_sequence_report_json(report) == edi::fit_sequence_report_json(expected),
                  "The stepped run reports exactly what the single call reports");
    CHECK_MESSAGE(parameters_of(stepped) == parameters_of(whole),
                  "The stepped run leaves every parameter exactly as the single call does");
    CHECK_MESSAGE(&run.finish(stepped, callbacks) == &report, "Finishing again returns the same report");
}

TEST_CASE("A fit sequence run refuses an unknown scope and steps only in order") {
    const Example example(false);
    auto project = example.load();
    edi::FitSequenceOptions unknown;
    unknown.experiments = {"no-such-experiment"};
    edi::FitSequenceRun refused(project, unknown);
    CHECK_MESSAGE(refused.finished(), "An unknown experiment refuses the run when it is planned");
    CHECK_MESSAGE(refused.report().status == "refused", "The refusal is the run's report");
    CHECK_MESSAGE(edi::fit_sequence_report_json(refused.finish(project)) ==
                      edi::fit_sequence_report_json(edi::run_fit_sequence(project, unknown)),
                  "The refused run reports what the single call reports");
    CHECK_THROWS_AS_MESSAGE(refused.run_stage(project, 0), std::logic_error, "A finished run takes no stage");

    edi::FitSequenceRun run(project, narrowed(project, true));
    REQUIRE_MESSAGE(run.plan().stages.size() > 1, "The LBCO plan has several stages");
    CHECK_THROWS_AS_MESSAGE(run.run_stage(project, 1), std::logic_error, "A stage cannot be skipped");
    CHECK_MESSAGE(run.next_stage() == 0, "A refused step leaves the run where it was");
}

TEST_CASE("Cancelling a stepped fit sequence restores the project the way the single call does") {
    const Example example(false);
    const auto cancel_on_second = [](int& asked) {
        edi::FitSequenceCallbacks callbacks;
        callbacks.on_stage = [&asked](const edi::FitSequenceStageOutcome&) { ++asked; };
        callbacks.should_cancel = [&asked] { return asked >= 1; };
        return callbacks;
    };
    auto start = example.load();
    auto whole = example.load();
    int whole_asked = 0;
    const auto expected = edi::run_fit_sequence(whole, narrowed(whole), cancel_on_second(whole_asked));
    REQUIRE_MESSAGE(expected.status == "cancelled", "Cancelling after the first stage cancels the sequence");

    auto stepped = example.load();
    int asked = 0;
    const auto callbacks = cancel_on_second(asked);
    edi::FitSequenceRun run(stepped, narrowed(stepped));
    while (!run.finished() && run.next_stage() < run.plan().stages.size())
        run.run_stage(stepped, run.next_stage(), callbacks);
    CHECK_MESSAGE(run.finished(), "A cancelled stage finishes the run before its planned stages run out");
    CHECK_MESSAGE(run.report().status == "cancelled", "The stepped run is cancelled");
    CHECK_MESSAGE(edi::fit_sequence_report_json(run.report()) == edi::fit_sequence_report_json(expected),
                  "The cancelled stepped run reports what the cancelled single call reports");
    CHECK_MESSAGE(parameters_of(whole) == parameters_of(start), "The cancelled single call leaves every parameter as it was");
    CHECK_MESSAGE(parameters_of(stepped) == parameters_of(start), "The cancelled stepped run leaves every parameter as it was");
}

TEST_CASE("Cancelling the last fit of a sequence leaves the project as it was") {
    const Example example(true);
    edi::FitSequenceOptions options;
    options.subset = {"experiment.linked_structures[lbco].scale", lorentz_y};
    auto project = example.load();
    const auto start = parameters_of(project);
    edi::FitSequenceRun run(project, byStages(project, options));
    while (!run.finished() && run.next_stage() < run.plan().stages.size()) run.run_stage(project, run.next_stage());
    REQUIRE_MESSAGE(!run.finished(), "No group hands the project back");

    // The groups are done, and only the fit of everything together is left to run.
    bool begun = false;
    edi::FitSequenceCallbacks callbacks;
    callbacks.on_iteration = [&begun](const auto&...) { begun = true; };
    callbacks.should_cancel = [&begun] { return begun; };
    const auto& report = run.finish(project, callbacks);
    CHECK_MESSAGE(report.status == "cancelled", "A stop during the last fit cancels the sequence");
    CHECK_MESSAGE(report.project_restored, "The report says that the project was not changed");
    REQUIRE_MESSAGE(!report.stages.empty(), "The report keeps the stages that ran");
    CHECK_MESSAGE(report.stages.back().name == "everything", "The fit of everything is the one that was stopped");
    CHECK_MESSAGE(report.stages.back().status == "cancelled", "The stopped fit is marked as cancelled");
    CHECK_MESSAGE(report.stages.back().reason == "cancelled", "The stopped fit says why");
    CHECK_MESSAGE(parameters_of(project) == start, "The accepted stages are not written to the project");
}

TEST_CASE("A fit sequence that does not match the project it is written to is refused") {
    const Example example(true);
    edi::FitSequenceOptions options;
    options.subset = {"experiment.linked_structures[lbco].scale"};
    auto project = example.load();
    edi::FitSequenceRun run(project, byStages(project, options));
    while (!run.finished() && run.next_stage() < run.plan().stages.size()) run.run_stage(project, run.next_stage());
    REQUIRE_MESSAGE(!run.finished(), "No scale-only stage hands back");

    auto other = example.load();
    other.experiments.clear();  // the fitted experiment is gone, so its values have nowhere to go
    const auto start = parameters_of(other);
    const auto& report = run.finish(other);
    CHECK_MESSAGE(report.status == "refused", "A result that cannot be written is refused");
    CHECK_MESSAGE(report.reason == "internal_error: The fitted experiments do not match", "The reason names the cause");
    CHECK_MESSAGE(report.project_restored, "The report says that the project was not changed");
    CHECK_MESSAGE(!report.result.has_value(), "A refused run reports no fit result");
    CHECK_MESSAGE(report.parameters.empty(), "A refused run reports no fitted parameters");
    CHECK_MESSAGE(report.banks.empty(), "A refused run reports no dataset figures");
    CHECK_MESSAGE(report.n_points == 0, "A refused run counts no points");
    CHECK_MESSAGE(report.n_free == 0, "A refused run counts no free parameters");
    CHECK_MESSAGE(parameters_of(other) == start, "The project keeps its values and flags");
}

TEST_CASE("Plain and staged fits distinguish pure Gaussian from a fitted zero Lorentzian width") {
    // At 1990..2010 us this cubic P m -3 m phase has only its d=2 first shell.
    // The bank's Gaussian variance is 25. For cancellation, gamma0=4, gamma1=-4
    // and gamma2=1 give H_L=(d-2)^2, exactly zero at the reflection and never negative.
    const std::string structure = R"EDI(data_phase
_edi.schema_version 3
_cell.length_a 2
_cell.length_b 2
_cell.length_c 2
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
_space_group.name_h_m "P m -3 m"
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.wyckoff_letter
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_type
_atom_site.adp_iso
Fe Fe a 0 0 0 1 Biso 0
)EDI";
    const std::string experiment = R"EDI(data_bank
_edi.schema_version 3
_experiment_type.sample_form powder
_experiment_type.radiation_probe neutron
_experiment_type.scattering_type bragg
_experiment_type.beam_mode "time-of-flight"
_peak_profile.function tof_pseudo_voigt
_peak_profile.cutoff_widths 8
_instrument_profile.broad_gauss_sigma_0 25
_instrument_profile.broad_gauss_sigma_1 0
_instrument_profile.broad_gauss_sigma_2 0
_instrument.calib_d_to_tof_offset 0
_instrument.calib_d_to_tof_linear 1000
_instrument.calib_d_to_tof_quadratic 0
_instrument.setup_twotheta_bank 90
_background.type polynomial
_background.origin 2000
loop_
_background.id
_background.order
_background.coef
c0 0 0
loop_
_linked_structure.structure_id
_linked_structure.scale
phase 1
)EDI";
    std::ostringstream data;
    data << "\nloop_\n_data.time_of_flight\n_data.intensity_meas\n_data.intensity_meas_su\n";
    for (int time = 1990; time <= 2010; ++time) data << time << " 0 1\n";

    const std::string gammaPath = "experiment.instrument_profile.broad_lorentz_gamma_0";
    const std::string sigmaPath = "experiment.instrument_profile.broad_gauss_sigma_0";
    for (const std::string scenario : {"pure", "cancellation", "free-zero"}) {
        CAPTURE(scenario);
        const bool cancellation = scenario == "cancellation";
        const bool freeZero = scenario == "free-zero";
        const std::string gamma0 = cancellation ? "4" : freeZero ? "0()" : "0";
        auto input = edi::experiment_from_edi_text(
            experiment + "_instrument_profile.broad_lorentz_gamma_0 " + gamma0 +
            "\n_instrument_profile.broad_lorentz_gamma_1 " + (cancellation ? "-4" : "0") +
            "\n_instrument_profile.broad_lorentz_gamma_2 " + (cancellation ? "1" : "0") + data.str());
        edi::Project project;
        project.structures.assign(
            {std::make_shared<edi::Structure>(edi::structure_from_edi_text(structure))});
        project.experiments.assign({std::make_shared<edi::BraggPdExperiment>(input)});
        auto& bank = project.experiment();
        auto measured = bank.data.value();
        project.calculate();
        REQUIRE_MESSAGE(!bank.refln.position.empty(),
                        "The fitted range contains the authored first shell");
        for (const double d : bank.refln.d_spacing)
            REQUIRE_MESSAGE(d == doctest::Approx(2.0),
                            "Only the d=2 shell is in the witness's width domain");

        // What a fit varied is its own list (ADR-0152), never read from Free or from brackets.
        std::set<std::string> fitted;
        if (freeZero) {
            for (const auto& slot : edi::named_slots(project))
                if (slot.unique_name.ends_with(".broad_lorentz_gamma_0")) fitted.insert(slot.unique_name);
            REQUIRE_MESSAGE(fitted.size() == 1, "The bank has the one Lorentzian term the fit varied");
        }
        const auto plain = edi::fit_width_check(project, fitted);
        if (scenario == "pure") {
            CHECK_MESSAGE(plain.empty(),
                          "A fixed pure Gaussian gives the finished plain fit no width message");
        } else {
            CHECK_MESSAGE(plain.size() == 1, "A finished plain fit reports the exact zero once");
            if (!plain.empty()) {
                CHECK_MESSAGE(plain[0].starts_with("width_lorentz:"),
                              "The plain diagnosis names the Lorentzian family");
                CHECK_MESSAGE(plain[0].ends_with("bank:bank phase:phase"),
                              "The plain diagnosis identifies the bank and phase");
            }
        }

        // The calculated intensities are solver inputs only. The exact zero oracle is
        // the authored width formula. A fixed, explicitly declared background prevents
        // the sequence from replacing it with an estimated background before fitting.
        measured.intensity_meas = bank.data->intensity_calc.values();
        if (scenario == "pure") {
            // A fit without any residual has an s.u. of 0, which counts as unknown (ADR-0092 of crysta). A residual odd
            // about the reflection keeps the width at its start, as the peak's derivative by its width is even.
            auto counts = measured.intensity_meas.get();
            const std::size_t middle = counts.size() / 2;
            for (std::size_t step = 1; step <= middle; ++step) {
                counts[middle - step] += 0.5;
                counts[middle + step] -= 0.5;
            }
            measured.intensity_meas = counts;
        }
        bank.data = measured;
        const auto find_parameter = [](auto& entries, const std::string& path) {
            return std::find_if(entries.begin(), entries.end(), [&](const auto& entry) {
                return entry.path == path && entry.parameter;
            });
        };
        if (cancellation) {
            auto parameters = edi::parameter_entries(project);
            const auto gaussian = find_parameter(parameters, sigmaPath);
            REQUIRE_MESSAGE(gaussian != parameters.end(), "The cancellation fit can vary its Gaussian variance");
            gaussian->parameter->value = 36.0;
        }
        // Exercise profile admission for both zero-width cases. The pure Gaussian
        // control also fits a Gaussian profile term, leaving all Lorentzian terms fixed.
        const std::string& varied = freeZero ? gammaPath : sigmaPath;
        edi::FitSequenceOptions options;
        options.subset = {varied};
        edi::FitSequenceRun run(project, options);
        run.begin();
        bool reached = false;
        bool marked = false;
        while (!run.finished()) {
            const auto planned = run.next_inputs();
            REQUIRE_MESSAGE(planned.has_value(),
                            "The staged run reaches a real fit at the authored profile");
            const auto ends = run.run_fit(project);
            if (const auto trial = run.trial(); trial && planned->free.contains(varied)) {
                auto returned = *trial;
                auto parameters = edi::parameter_entries(returned);
                const auto gamma = find_parameter(parameters, gammaPath);
                REQUIRE_MESSAGE(gamma != parameters.end(),
                                "The real staged result has the authored Lorentzian term");
                CHECK_MESSAGE(gamma->parameter->value.get() == (cancellation ? 4.0 : 0.0),
                              "The staged result reaches the exact authored boundary, without a "
                              "negative overshoot");
                CHECK_MESSAGE(gamma->parameter->free == freeZero,
                              "Only the free-zero trial varies its Lorentzian term");
                reached = true;
            }
            const auto diagnosed = [](const std::string& reason) {
                return reason.starts_with("check_failed:width_lorentz:") &&
                       reason.ends_with("bank:bank phase:phase");
            };
            for (const auto& stage : ends) {
                marked = marked || diagnosed(stage.reason);
                for (const auto& attempt : stage.fits)
                    marked = marked || diagnosed(attempt.reason);
            }
        }
        REQUIRE_MESSAGE(reached,
                        "The staged path executes a fit with the intended free-width status");
        CHECK_MESSAGE(
            marked == (scenario != "pure"),
            "ADR-0152 judges the stage at the same Gaussian and exact-zero boundary as plain Fit");
        if (scenario == "pure") {
            // Review 13 F4: the adopted last stage can leave a varied member
            // at its exact start, where the difference-only Undo rows omit it.
            const auto& outcome = run.finish(project);
            REQUIRE_MESSAGE(outcome.status == "completed",
                            "The physical Gaussian stage completes and is actually adopted");
            auto parameters = edi::parameter_entries(project);
            const auto sigma = find_parameter(parameters, sigmaPath);
            REQUIRE_MESSAGE(sigma != parameters.end(), "The adopted stage exposes its Gaussian coordinate");
            CHECK_MESSAGE(sigma->parameter->value.get() == 25.0,
                          "The matched observations leave the varied Gaussian at its exact authored start");
            CHECK_MESSAGE(edi::fit_width_check(project).empty(),
                          "An adopted Gaussian stage does not mark its fixed zero Lorentzian");
            const Example scratch(false);
            const auto folder = scratch.directory / "adopted";
            edi::save_project(project, folder.string());
            std::ifstream input_file(folder / "analysis/analysis.edi");
            const std::string saved{std::istreambuf_iterator<char>{input_file}, {}};
            const auto header = saved.find("_fit_result_parameter.id");
            REQUIRE_MESSAGE(header != std::string::npos,
                            "The staged result persists its member identities independently of Undo");
            const auto end = saved.find("\n\n", header);
            const auto members = saved.substr(header, end == std::string::npos ? end : end - header);
            CHECK_MESSAGE(members.find("broad_gauss_sigma_0") != std::string::npos,
                          "The exact-start Gaussian remains a recorded member of the adopted final stage");
            CHECK_MESSAGE(members.find("broad_lorentz_gamma_0") == std::string::npos,
                          "The final staged member list excludes the fixed Lorentzian");
            auto reopened = edi::load_project(folder.string());
            CHECK_MESSAGE(edi::fit_width_check(reopened).empty(),
                          "The reopened adopted Gaussian still has no false width verdict");
        }
    }

    // Review 10 F4 and the 11:46 decision: only (100) has a free Lorentzian term.
    // The (110) reflection is also inside the measured range and is pure Gaussian.
    const std::string special = R"EDI(
loop_
_special_reflection.structure_id
_special_reflection.index_h
_special_reflection.index_k
_special_reflection.index_l
_special_reflection.broad_gauss_sigma_0
_special_reflection.broad_lorentz_gamma_0
_special_reflection.calib_d_to_tof_offset
phase 1 0 0 0 0() 0
loop_
_data.time_of_flight
_data.intensity_meas
_data.intensity_meas_su
)EDI";
    std::ostringstream specialData;
    for (int time = 1380; time <= 2020; time += 4) specialData << time << " 0 1\n";
    edi::Project sample;
    sample.structures.assign(
        {std::make_shared<edi::Structure>(edi::structure_from_edi_text(structure))});
    sample.experiments.assign({std::make_shared<edi::BraggPdExperiment>(
        edi::experiment_from_edi_text(experiment + special + specialData.str()))});
    auto& bank = sample.experiment();
    auto measured = bank.data.value();
    sample.calculate();
    const auto containsSpacing = [&](const double d) {
        return std::any_of(bank.refln.d_spacing.begin(), bank.refln.d_spacing.end(),
                           [d](double value) { return std::abs(value - d) < 1e-10; });
    };
    REQUIRE_MESSAGE(containsSpacing(2.0), "The special 100 reflection has its authored two-angstrom spacing");
    REQUIRE_MESSAGE(containsSpacing(std::numbers::sqrt2), "The same bank has the ordinary 110 Gaussian control");
    measured.intensity_meas = bank.data->intensity_calc.values();
    bank.data = measured;
    const auto entries = edi::parameter_entries(sample);
    const auto term = std::find_if(entries.begin(), entries.end(), [](const auto& entry) {
        return entry.category == "special_reflection" && entry.name == "broad_lorentz_gamma_0";
    });
    REQUIRE_MESSAGE(term != entries.end(), "The reflection's own width resolves as an independently selectable parameter");
    const auto path = term->path;
    const auto isSpecialFinding = [&](const std::string& reason) {
        return reason.starts_with("width_lorentz:") && reason.find(path) != std::string::npos &&
               reason.ends_with("bank:bank phase:phase");
    };
    auto plainSample = sample;
    const auto result = plainSample.fit();
    REQUIRE_MESSAGE(result.status != edi::FitStatus::ERROR, "The ordinary fit finishes at the authored special-reflection boundary");
    const auto& plainWidth = plainSample.experiment().special_reflections[0]->broad_lorentz_gamma_0;
    CHECK_MESSAGE(plainWidth.free.get(), "The special reflection retains its one free Lorentzian term");
    REQUIRE_MESSAGE(plainWidth.value.get() == 0.0, "The finished ordinary fit ends at exact zero");
    const auto plain = edi::fit_width_check(plainSample);
    CHECK_MESSAGE(plain.size() == 1, "Only the free-zero special reflection is diagnosed, leaving the ordinary reflection unmarked");
    CHECK_MESSAGE(std::any_of(plain.begin(), plain.end(), isSpecialFinding),
                  "The plain diagnosis names the special reflection's own zero term");
    auto negative = sample;
    negative.experiment().special_reflections[0]->broad_lorentz_gamma_0.value = -3.5;
    const auto negativeFindings = edi::fit_width_check(negative);
    CHECK_MESSAGE(negativeFindings.size() == 1, "The negative control still leaves the ordinary reflection unmarked");
    CHECK_MESSAGE(std::any_of(negativeFindings.begin(), negativeFindings.end(), isSpecialFinding),
                  "A negative special width is diagnosed separately from the exact-zero result");

    edi::FitSequenceOptions options;
    options.subset = {path};
    edi::FitSequenceRun run(sample, options);
    run.begin();
    bool exactZero = false;
    bool diagnosed = false;
    while (!run.finished()) {
        const auto inputs = run.next_inputs();
        REQUIRE_MESSAGE(inputs.has_value(), "The staged special-reflection check reaches real fit inputs");
        const auto outcomes = run.run_fit(sample);
        if (inputs->free.contains(path)) {
            REQUIRE_MESSAGE(inputs->free.size() == 1, "The staged fit varies only the special reflection's width");
            const auto trial = run.trial();
            REQUIRE_MESSAGE(trial, "The special-reflection fit reaches a candidate");
            auto fitted = *trial;
            REQUIRE_MESSAGE(fitted.experiment().special_reflections.size() == 1, "The fitted candidate retains the special reflection");
            const auto& width = fitted.experiment().special_reflections[0]->broad_lorentz_gamma_0;
            CHECK_MESSAGE(width.value.get() == 0.0, "The tested staged width ends exactly at zero, without negative overshoot");
            exactZero = exactZero || width.value.get() == 0.0;
        }
        for (const auto& stage : outcomes) {
            const auto matches = [&](const std::string& reason) {
                constexpr std::string_view prefix = "check_failed:";
                return reason.starts_with(prefix) && isSpecialFinding(reason.substr(prefix.size()));
            };
            diagnosed = diagnosed || matches(stage.reason);
            for (const auto& fit : stage.fits)
                diagnosed = diagnosed || matches(fit.reason);
        }
    }
    CHECK_MESSAGE(exactZero, "The real sequence evaluates a free special width at exactly zero");
    CHECK_MESSAGE(diagnosed, "The sequence marks the special Lorentzian width even when it alone varied");
}

TEST_CASE("Shipped example models give no parameter a false finished-fit mark") {
    const auto root = fs::path(__FILE__).parent_path() / "../../..";
    std::ifstream input(root / test_example_roots::live_app / "metadata.json");
    REQUIRE_MESSAGE(input.is_open(), "The witness reads the complete shipped Examples catalogue");
    const auto catalogue = edi::json::parse({std::istreambuf_iterator<char>(input), {}});
    const auto& examples = catalogue.at("examples").object("examples");
    REQUIRE_MESSAGE(!examples.empty(),
                    "The shipped catalogue provides real models for the fit check");
    bool checked_special_reflections = false;
    for (const auto& [id, metadata] : examples) {
        CAPTURE(id);
        const auto& sources = metadata.at("sources").array("example sources");
        const auto record = std::find_if(sources.begin(), sources.end(), [](const auto& source) {
            return fs::path(source.string("example source")).filename() == "project.edi";
        });
        REQUIRE_MESSAGE(record != sources.end(),
                        "Each shipped example identifies its actual project");
        auto model =
            edi::load_project((root / record->string("project source")).parent_path().string());
        if (id == "pd-neut-tof_ho2bacuo5-wish") {
            checked_special_reflections = std::ranges::any_of(
                model.experiments,
                [](const auto& experiment) { return !experiment->special_reflections.empty(); });
            REQUIRE_MESSAGE(checked_special_reflections,
                            "The WISH example exercises special reflections");
        }
        // These are the examples' shipped starting models. Check the same path-bearing judgments
        // the app turns into red parameter cells, without starting edits or refinement on the
        // corpus.
        const auto values = edi::fit_value_failures(model);
        CHECK_MESSAGE(values.empty(), "A shipped example must not mark a value: " << id);
        for (const std::string& width : edi::fit_width_check(model)) {
            INFO(width);
            const auto paths = width.find(':');
            const auto bank = width.find(" bank:");
            const bool names_value =
                (width.starts_with("width_gauss:") || width.starts_with("width_lorentz:")) &&
                paths != std::string::npos && bank != std::string::npos &&
                width.substr(paths + 1, bank - paths - 1).find_first_not_of(' ') !=
                    std::string::npos;
            CHECK_FALSE_MESSAGE(names_value,
                                "A shipped profile must not give a parameter a false width mark");
            if (id == "pd-neut-tof_ho2bacuo5-wish")
                CHECK_FALSE_MESSAGE(
                    width.starts_with("check_unavailable:width:"),
                    "The fit check can evaluate widths on the WISH special-reflection example");
        }
    }
    REQUIRE_MESSAGE(checked_special_reflections,
                    "The full inventory includes the reported special-reflection regression");
}
