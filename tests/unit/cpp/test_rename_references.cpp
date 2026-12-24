// A rename changes what an object is called, never what the project says: every row and every
// parameter name that held the old name holds the new one, the calculated pattern stays, and a
// refused rename changes nothing.
#include <doctest/doctest.h>

#include <cmath>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "edi/io.hpp"
#include "edi/model.hpp"

namespace {

using Names = std::vector<std::string>;

// Two structures, `ncaf` and `iron`, both linked by the experiment `wish`.
std::unique_ptr<edi::Project> two_phases() {
    auto project = std::make_unique<edi::Project>();
    project->structures.clear();  // a new project holds an unnamed one of each
    project->experiments.clear();
    for (const char* name : {"ncaf", "iron"}) {
        edi::Structure structure;
        structure.name = name;
        edi::AtomSite site;
        site.id = "Fe";
        site.type_symbol = "Fe";
        structure.atom_sites.push_back(site);
        project->structures.push_back(structure);
    }
    edi::BraggPdExperiment wish;
    wish.name = "wish";
    wish.linked_structures.front()->structure_id = "ncaf";
    edi::LinkedStructure second;
    second.structure_id = "iron";
    wish.linked_structures.push_back(second);
    edi::LineSegment point;
    point.id = "7";
    wish.background.push_back(point);
    project->experiments.push_back(wish);
    return project;
}

void share(edi::Project& project, const Names& names) {
    for (const std::string& name : names) {
        edi::ParametricSharedParameter shared;
        shared.parameter_unique_name = name;
        project.sequential_fit.shared.push_back(shared);
        edi::ParametricFitStart start;
        start.point = "scan_01.dat";
        start.parameter_unique_name = name;
        project.sequential_fit.starts.push_back(start);
    }
}

Names shared(const edi::Project& project) {
    Names out;
    for (const auto& row : project.sequential_fit.shared)
        out.push_back(row->parameter_unique_name.value());
    return out;
}

Names starts(const edi::Project& project) {
    Names out;
    for (const auto& row : project.sequential_fit.starts)
        out.push_back(row->parameter_unique_name.value());
    return out;
}

// The rows a series, a set and a file of several datasets keep for the experiment `name`.
void add_experiment_rows(edi::Project& project, const std::string& name) {
    edi::SequentialFitExperiment series;
    series.experiment_id = name;
    project.sequential_fit.experiments.push_back(series);
    edi::ExperimentSet set;
    set.id = "banks";
    set.template_experiment_id = name;
    project.experiment_sets.push_back(set);
    edi::ExperimentSetMember member;
    member.experiment_id = name;
    member.set_id = "banks";
    project.experiment_set_members.push_back(member);
    edi::ExperimentDataset dataset;
    dataset.dataset_id = name;
    dataset.experiment_id = "run";
    project.experiment_datasets.push_back(dataset);
}

Names experiment_rows(const edi::Project& project) {
    return {project.sequential_fit.experiments.front()->experiment_id.value(),
            project.experiment_sets.front()->template_experiment_id.value(),
            project.experiment_set_members.front()->experiment_id.value(),
            project.experiment_datasets.front()->dataset_id.value(),
            project.experiment_datasets.front()->experiment_id.value()};
}

}  // namespace

TEST_CASE("a structure rename carries its size and strain coefficients") {
    const auto project = two_phases();
    edi::ExperimentBase& wish = *project->experiments.front();
    wish.size_coefficients.push_back(edi::SizeCoefficient("ncaf", "Y00", 1.0));
    wish.size_coefficients.push_back(edi::SizeCoefficient("iron", "Y00", 2.0));
    wish.strain_coefficients.push_back(edi::StrainCoefficient("ncaf", "S400", 3.0));
    wish.strain_coefficients.push_back(edi::StrainCoefficient("iron", "S400", 4.0));
    edi::ExtractedIntensity held;
    held.structure_id = "ncaf";
    wish.extracted_intensities_before_fit = std::vector<edi::ExtractedIntensity>{held};

    project->structures.front()->name = "garnet";

    CHECK(wish.size_coefficients[0]->structure_id.value() == "garnet");
    CHECK(wish.size_coefficients[1]->structure_id.value() == "iron");
    CHECK(wish.strain_coefficients[0]->structure_id.value() == "garnet");
    CHECK(wish.strain_coefficients[1]->structure_id.value() == "iron");
    CHECK(wish.extracted_intensities_before_fit->front().structure_id.value() == "garnet");
}

TEST_CASE(
    "a project with strain coefficients calculates the same pattern after its structure is "
    "renamed") {
    edi::Project project =
        edi::load_project("docs/user/cli/pd-neut-cwl_lamn-3t2/project", [](const std::string&) {});
    project.calculate();
    const auto pattern = [&project] {
        const auto& column = project.experiment().data->intensity_calc;
        std::vector<double> points(column.begin(), column.end());
        std::erase_if(points,
                      [](double value) { return !std::isfinite(value); });  // the excluded ones
        return points;
    };
    const std::vector<double> before = pattern();
    REQUIRE(before.size() > 100);
    project.structure().name = "lmo";
    REQUIRE_NOTHROW(project.calculate());
    CHECK(pattern() == before);
}

TEST_CASE("Shared and the pending starts follow every rename") {
    const auto project = two_phases();
    share(*project, {"wish.linked_structure.ncaf.scale", "wish.linked_structure.iron.scale",
                     "ncaf.atom_site.Fe.adp_iso", "iron.atom_site.Fe.adp_iso",
                     "wish.background.7.intensity"});

    project->structures.front()->name = "garnet";
    CHECK(shared(*project) == Names{"wish.linked_structure.garnet.scale",
                                    "wish.linked_structure.iron.scale",
                                    "garnet.atom_site.Fe.adp_iso", "iron.atom_site.Fe.adp_iso",
                                    "wish.background.7.intensity"});
    project->experiments.front()->name = "hrpt";
    CHECK(shared(*project) == Names{"hrpt.linked_structure.garnet.scale",
                                    "hrpt.linked_structure.iron.scale",
                                    "garnet.atom_site.Fe.adp_iso", "iron.atom_site.Fe.adp_iso",
                                    "hrpt.background.7.intensity"});
    project->structures.front()->atom_sites.front()->id = "Fe1";
    project->experiments.front()->background.front()->id = "8";
    const Names all{"hrpt.linked_structure.garnet.scale", "hrpt.linked_structure.iron.scale",
                    "garnet.atom_site.Fe1.adp_iso", "iron.atom_site.Fe.adp_iso",
                    "hrpt.background.8.intensity"};
    CHECK(shared(*project) == all);
    CHECK(starts(*project) == all);
}

TEST_CASE("renaming an experiment leaves a structure of the same name alone") {
    const auto project = two_phases();
    project->experiments.front()->name = "iron";
    share(*project, {"iron.linked_structure.iron.scale", "iron.atom_site.Fe.adp_iso"});
    edi::rename_experiment(*project, *project->experiments.front(), "beer");
    CHECK(shared(*project) ==
          Names{"beer.linked_structure.iron.scale", "iron.atom_site.Fe.adp_iso"});
    CHECK(starts(*project) == shared(*project));
}

TEST_CASE("a row left from a removed parameter gives way to the renamed one") {
    const auto project = two_phases();
    share(*project, {"garnet.atom_site.Fe.adp_iso", "ncaf.atom_site.Fe.adp_iso"});
    project->structures.front()->name = "garnet";
    CHECK(shared(*project) == Names{"garnet.atom_site.Fe.adp_iso"});
}

TEST_CASE("an experiment's series, set and dataset rows follow a plain rename") {
    const auto project = two_phases();
    add_experiment_rows(*project, "wish");
    project->single_fit_experiment = "wish";
    project->experiments.front()->name = "hrpt";
    CHECK(experiment_rows(*project) == Names{"hrpt", "hrpt", "hrpt", "hrpt", "run"});
    CHECK(project->single_fit_experiment == "hrpt");
}

TEST_CASE("a refused rename changes nothing") {
    const auto project = two_phases();
    add_experiment_rows(*project, "wish");
    share(*project, {"wish.linked_structure.ncaf.scale", "ncaf.atom_site.Fe.adp_iso"});
    const Names names = shared(*project);
    const Names rows = experiment_rows(*project);
    edi::ExperimentBase& wish = *project->experiments.front();
    wish.strain_coefficients.push_back(edi::StrainCoefficient("ncaf", "S400", 3.0));
    // A link and a dataset row whose structure and experiment are gone hold the wanted names.
    edi::LinkedStructure gone;
    gone.structure_id = "garnet";
    wish.linked_structures.push_back(gone);
    edi::ExperimentDataset left;
    left.dataset_id = "hrpt";
    left.experiment_id = "run";
    project->experiment_datasets.push_back(left);

    CHECK_THROWS_AS(project->structures.front()->name = "iron", std::invalid_argument);
    CHECK_THROWS_AS(project->structures.front()->name = "garnet", std::invalid_argument);
    CHECK_THROWS_AS(project->experiments.front()->name = "hrpt", std::invalid_argument);

    CHECK(project->structures.front()->name.value() == "ncaf");
    CHECK(wish.name.value() == "wish");
    CHECK(wish.linked_structures.front()->structure_id.value() == "ncaf");
    CHECK(wish.strain_coefficients.front()->structure_id.value() == "ncaf");
    CHECK(shared(*project) == names);
    CHECK(starts(*project) == names);
    CHECK(experiment_rows(*project) == rows);
}

TEST_CASE("an experiment rename names the left row that holds the new name") {
    const auto refusal = [](edi::Project& project) -> std::string {
        try {
            project.experiments.front()->name = "hrpt";
        } catch (const std::invalid_argument& error) {
            return error.what();
        }
        return {};
    };
    const std::string start =
        "experiment 'wish' cannot be renamed to 'hrpt': the project has no experiment of that "
        "name, "
        "but a row left from one is still in ";

    const auto scan = two_phases();
    edi::SequentialFitExperiment file;
    file.experiment_id = "hrpt";
    scan->sequential_fit.experiments.push_back(file);
    CHECK(refusal(*scan).starts_with(start +
                                     "the list of the scan's files (_sequential_fit_experiment)"));
    CHECK(scan->experiments.front()->name.value() == "wish");

    const auto set = two_phases();
    edi::ExperimentSetMember member;
    member.experiment_id = "hrpt";
    member.set_id = "ramp";
    set->experiment_set_members.push_back(member);
    CHECK(refusal(*set).starts_with(
        start + "the list of the experiment sets' members (_experiment_set_member)"));

    const auto datasets = two_phases();
    edi::ExperimentDataset left;
    left.dataset_id = "hrpt";
    left.experiment_id = "run";
    datasets->experiment_datasets.push_back(left);
    CHECK(refusal(*datasets).starts_with(start +
                                         "the list of datasets that share an experiment file"));
}

TEST_CASE("a left dataset row is gone after a save") {
    edi::Project project =
        edi::load_project("docs/user/cli/pd-neut-cwl_lamn-3t2/project", [](const std::string&) {});
    edi::ExperimentDataset left;
    left.dataset_id = "gone";
    left.experiment_id = "run";
    project.experiment_datasets.push_back(left);
    const auto folder = std::filesystem::temp_directory_path() / "edi_left_dataset_row";
    std::filesystem::remove_all(folder);
    edi::save_project(project, folder.string());
    edi::Project again = edi::load_project(folder.string(), [](const std::string&) {});
    std::filesystem::remove_all(folder);
    CHECK(again.experiment_datasets.empty());
    CHECK_NOTHROW(again.experiments.front()->name = "gone");
}
