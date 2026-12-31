// SPDX-License-Identifier: BSD-3-Clause
// A copy of a fitted experiment or structure starts without the fit's results. The results are set
// by hand, as a fit leaves them, so every expected value stands in this file.
#include "../../fixtures/projects/example_roots.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "edi/categories.hpp"
#include "edi/edit.hpp"
#include "edi/fit_reading.hpp"
#include "edi/io.hpp"

namespace fs = std::filesystem;

namespace {

const std::string kExample = EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project";

struct Folder {
    fs::path path =
        fs::temp_directory_path() / ("edi-copy-results-" + std::to_string(std::random_device{}()) +
                                     std::to_string(std::random_device{}()));
    Folder() { fs::create_directories(path); }
    ~Folder() { fs::remove_all(path); }
};

// What a fit leaves on a value it varied: 0.5 before, the uncertainty 0.02, and the start for
// Undo.
void fitted(edi::Parameter& parameter) {
    parameter.free = true;
    parameter.uncertainty = 0.02;
    parameter.start_value = 0.5;
    parameter.start_uncertainty = 0.3;
}

// The project's record says what the fit varied: a list, or in an older file only the start
// values.
void record_members(edi::Project& project, const std::set<const edi::Parameter*>& varied) {
    std::vector<edi::FittedParameter> rows;
    for (const edi::NamedSlot& slot : edi::named_slots(project)) {
        if (!varied.contains(slot.parameter)) continue;
        rows.push_back(edi::fitted_parameter(slot.unique_name, slot.parameter->value.get(),
                                             slot.parameter->uncertainty.get()));
    }
    REQUIRE(rows.size() == varied.size());
    project.fit_result.set_members(rows);
}

edi::Project fitted_project() {
    edi::Project project = edi::load_project(kExample);
    edi::FitResultRecord& record = project.fit_result;
    record.result_kind = "deterministic";
    record.success = true;
    record.exit_reason = "done";
    record.scope = "single";
    record.iterations = 7;
    record.n_data_points = 3000;
    record.reduced_chi_square = 1.25;
    record.prof_r_factor = 0.041;
    record.prof_wr_factor = 0.052;
    record.prof_wr_expected = 0.047;
    edi::ExperimentBase& experiment = *project.experiments[0];
    experiment.fit_n_data_points = 3000;
    experiment.fit_prof_r_factor = 0.041;
    experiment.fit_prof_wr_factor = 0.052;
    experiment.fit_prof_wr_expected = 0.047;
    experiment.fit_prof_cr_factor = 0.061;
    experiment.fit_prof_cwr_factor = 0.072;
    experiment.fit_chi_square = 3740.0;
    experiment.fit_exit_reason = "done";
    edi::LinkedStructure& phase = *experiment.linked_structures[0];
    phase.fit_bragg_r_factor = 0.031;
    phase.fit_f_r_factor = 0.022;
    phase.fit_magnetic_r_factor = 0.083;
    phase.scale.value = 9.25;
    fitted(phase.scale);
    // A held value with the uncertainty its file gave.
    experiment.instrument.setup_wavelength->free = false;
    experiment.instrument.setup_wavelength->uncertainty = 0.0004;
    edi::Structure& structure = *project.structures[0];
    fitted(structure.cell.length_a);
    // b follows a: its uncertainty is the fit's as well.
    structure.cell.length_b.dependence = edi::Dependence::SymmetryTied;
    structure.cell.length_b.uncertainty = 0.02;
    record_members(project, {&phase.scale, &structure.cell.length_a});
    return project;
}

void check_no_results(const edi::ExperimentBase& copy) {
    CHECK_FALSE(copy.fit_n_data_points.has_value());
    CHECK_FALSE(copy.fit_prof_r_factor.has_value());
    CHECK_FALSE(copy.fit_prof_wr_factor.has_value());
    CHECK_FALSE(copy.fit_prof_wr_expected.has_value());
    CHECK_FALSE(copy.fit_prof_cr_factor.has_value());
    CHECK_FALSE(copy.fit_prof_cwr_factor.has_value());
    CHECK_FALSE(copy.fit_chi_square.has_value());
    CHECK(copy.fit_exit_reason.empty());
    CHECK(copy.admission == nullptr);
    CHECK_FALSE(copy.extracted_intensities_before_fit.has_value());
    const edi::LinkedStructure& phase = *copy.linked_structures[0];
    CHECK_FALSE(phase.fit_bragg_r_factor.has_value());
    CHECK_FALSE(phase.fit_f_r_factor.has_value());
    CHECK_FALSE(phase.fit_magnetic_r_factor.has_value());
    CHECK_FALSE(phase.scale.start_value.get().has_value());
    CHECK(phase.scale.start_uncertainty.get().is_none());
    CHECK(phase.scale.uncertainty.get().is_none());
}

// The setup stays: values, what is free, the uncertainty of a held value, the regions left out.
void check_setup(const edi::ExperimentBase& copy, const edi::ExperimentBase& source) {
    const edi::LinkedStructure& phase = *copy.linked_structures[0];
    CHECK(phase.scale.value.get() == 9.25);
    CHECK(phase.scale.free.get());
    CHECK(copy.instrument.setup_wavelength->uncertainty.get().number() ==
          std::optional<double>(0.0004));
    CHECK(copy.background.size() == source.background.size());
    CHECK(copy.excluded_regions.size() == source.excluded_regions.size());
}

std::size_t rows_naming(const std::string& text, const std::string& category,
                        const std::string& experiment) {
    std::size_t rows = 0;
    std::size_t at = text.find(category);
    if (at == std::string::npos) return 0;
    const std::size_t end = std::min(text.find("loop_", at), text.size());
    while ((at = text.find("\n" + experiment + " ", at)) < end) {
        ++rows;
        ++at;
    }
    return rows;
}

}  // namespace

TEST_CASE("a duplicated experiment holds no result of the fit") {
    edi::Project project = fitted_project();
    const edi::BraggPdExperiment& source = *project.experiments[0];
    SUBCASE("one copy") {
        const edi::BraggPdExperiment copy = edi::experiment_copy(project, source);
        check_no_results(copy);
        check_setup(copy, source);
        CHECK(copy.data->intensity_meas.get() == source.data->intensity_meas.get());
    }
    SUBCASE("every dataset of an experiment") {
        std::vector<edi::ExperimentDataset> members;
        const auto copies = edi::experiment_copies(project, {0}, members);
        REQUIRE(copies.size() == 1);
        check_no_results(copies[0]);
        check_setup(copies[0], source);
    }
    // The source keeps its own.
    CHECK(source.fit_prof_r_factor == std::optional<double>(0.041));
    CHECK(source.linked_structures[0]->scale.uncertainty.get().number() ==
          std::optional<double>(0.02));
}

TEST_CASE("a second data file loaded as a new experiment holds no result of the fit") {
    const Folder folder;
    const std::string file = (folder.path / "second.xye").string();
    std::ofstream(file) << "10.0 100 10\n10.5 120 11\n11.0 90 9\n11.5 95 10\n";
    const edi::Project project = fitted_project();
    const edi::BraggPdExperiment& source = *project.experiments[0];
    const edi::PlainDataLoad load =
        edi::experiment_with_plain_data(edi::experiment_copy(project, source), file, true);
    check_no_results(load.experiment);
    check_setup(load.experiment, source);
    CHECK(load.experiment.name.value() == "second");
    CHECK(load.experiment.data->intensity_meas.get() ==
          std::vector<double>{100.0, 120.0, 90.0, 95.0});
}

TEST_CASE("only the fitted experiment has a result row after a save") {
    const Folder folder;
    edi::Project project = fitted_project();
    const std::string first = project.experiments[0]->name.value();
    edi::Edit::create_experiment(project,
                                 edi::experiment_copy(project, *project.experiments[0]))();
    const std::string copy = project.experiments[1]->name.value();
    CHECK_FALSE(edi::experiment_fit(project, 1).held());
    CHECK(edi::experiment_fit(project, 0).prof_r_factor == std::optional<double>(0.041));
    const std::string saved = (folder.path / "project").string();
    edi::save_project(project, saved);

    std::ifstream in(saved + "/analysis/analysis.edi");
    const std::string text{std::istreambuf_iterator<char>(in), {}};
    CHECK(rows_naming(text, "_fit_result_bank.experiment_id", first) == 1);
    CHECK(rows_naming(text, "_fit_result_bank.experiment_id", copy) == 0);
    CHECK(rows_naming(text, "_fit_result_phase.experiment_id", first) == 1);
    CHECK(rows_naming(text, "_fit_result_phase.experiment_id", copy) == 0);

    const edi::Project opened = edi::load_project(saved);
    REQUIRE(opened.experiments.size() == 2);
    CHECK(opened.experiments[0]->fit_prof_r_factor.has_value());
    check_no_results(*opened.experiments[1]);
    CHECK_FALSE(edi::experiment_fit(opened, 1).held());
}

TEST_CASE("a duplicated structure holds no result of the fit") {
    const edi::Project project = fitted_project();
    const edi::Structure& source = *project.structures[0];
    const edi::Structure copy = edi::structure_copy(project, source);
    CHECK(copy.cell.length_a.value.get() == source.cell.length_a.value.get());
    CHECK(copy.cell.length_a.free.get());
    CHECK_FALSE(copy.cell.length_a.start_value.get().has_value());
    CHECK(copy.cell.length_a.uncertainty.get().is_none());
    CHECK(copy.cell.length_b.uncertainty.get().is_none());
    CHECK(source.cell.length_a.uncertainty.get().number() == std::optional<double>(0.02));
}

TEST_CASE("a copy keeps uncertainties that no fit gave") {
    edi::Project project = edi::load_project(kExample);
    edi::clear_fit_result(project);
    edi::Parameter& a = project.structures[0]->cell.length_a;
    a.uncertainty = 0.0007;
    a.start_value = 3.9;  // a start alone is the user's
    a.start_uncertainty = crysta::Uncertainty::none();
    const edi::Structure copy = edi::structure_copy(project, *project.structures[0]);
    CHECK(copy.cell.length_a.uncertainty.get().number() == std::optional<double>(0.0007));
    CHECK(copy.cell.length_a.start_value.get() == std::optional<double>(3.9));
}

TEST_CASE("a copy from an older result without a list loses what the start values mark") {
    edi::Project project = fitted_project();
    project.fit_result.set_members({});
    project.fit_result.members_recorded = false;
    const edi::BraggPdExperiment copy = edi::experiment_copy(project, *project.experiments[0]);
    check_no_results(copy);
    check_setup(copy, *project.experiments[0]);
}

TEST_CASE("a copy keeps the uncertainty of a value the held fit did not vary") {
    edi::Project project = fitted_project();
    edi::ExperimentBase& source = *project.experiments[0];
    record_members(project, {&project.structures[0]->cell.length_a});
    source.linked_structures[0]->scale.start_value = std::nullopt;
    source.linked_structures[0]->scale.start_uncertainty = crysta::Uncertainty::none();
    const edi::BraggPdExperiment copy = edi::experiment_copy(project, *project.experiments[0]);
    CHECK(copy.linked_structures[0]->scale.uncertainty.get().number() ==
          std::optional<double>(0.02));
    CHECK_FALSE(copy.fit_prof_r_factor.has_value());
}
