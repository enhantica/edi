// SPDX-License-Identifier: BSD-3-Clause
// Undo of a structure change, of an experiment setting and of one background point: what comes back, and what is
// refused with nothing written. The project is written by hand: the phase alpha with a cell length of 4 and one row
// of each kind in the experiment bank, whose background points a, b and c stand at 10, 20 and 30 with intensities
// 100, 200 and 300 under a pattern measured at 5, 15, 25 and 35.
#include <doctest/doctest.h>

#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "edi/edit.hpp"
#include "edi/model.hpp"

namespace {

using Action = edi::BackgroundPointInput::Action;
using Rows = std::vector<std::string>;

edi::LineSegment point(const std::string& id, double position, double intensity) {
    edi::LineSegment result;
    result.id = id;
    result.position = position;
    result.intensity.value = intensity;
    return result;
}

edi::LinkedStructure alpha_link(double scale) {
    edi::LinkedStructure link;
    link.structure_id = "alpha";
    link.scale.value = scale;
    return link;
}

void fill(edi::Project& project) {
    project.structures[0]->name = "alpha";
    project.structures[0]->cell.length_a.value = 4.0;

    edi::BraggPdExperiment& bank = *project.experiments[0];
    bank.name = "bank";
    bank.experiment_type.beam_mode = edi::BeamModeEnum::CONSTANT_WAVELENGTH;
    bank.instrument.setup_wavelength.emplace(1.5);
    bank.linked_structures.clear();
    bank.linked_structures.push_back(alpha_link(2.5));
    edi::PrefOrient texture;
    texture.structure_id = "alpha";
    texture.march_r.value = 0.75;
    bank.preferred_orientation.push_back(texture);
    edi::ExtractedIntensity reflection;
    reflection.id = "1";
    reflection.structure_id = "alpha";
    reflection.f_squared.value = 36.0;
    bank.extracted_intensities.push_back(reflection);
    edi::SampleBroadening broadening;
    broadening.structure_id = "alpha";
    broadening.broad_gauss_size.value = 6.0;
    bank.sample_broadening.push_back(broadening);
    edi::MicrostructureShape shape;
    shape.structure_id = "alpha";
    shape.length_1.value = 120.0;
    bank.microstructure_shape.push_back(shape);
    edi::SizeCoefficient size("alpha", "first", 3.0);
    size.id = "1";
    bank.size_coefficients.push_back(size);
    edi::StrainCoefficient strain("alpha", "first", 0.5);
    strain.id = "1";
    bank.strain_coefficients.push_back(strain);

    bank.background.push_back(point("a", 10, 100));
    bank.background.push_back(point("b", 20, 200));
    bank.background.push_back(point("c", 30, 300));
    edi::PdDataBase data;
    data.two_theta = std::vector<double>{5, 15, 25, 35};
    data.intensity_meas = std::vector<double>{1, 2, 3, 4};
    bank.data = data;
}

void clear_phase_rows(edi::BraggPdExperiment& bank) {
    bank.linked_structures.clear();
    bank.preferred_orientation.clear();
    bank.extracted_intensities.clear();
    bank.sample_broadening.clear();
    bank.microstructure_shape.clear();
    bank.size_coefficients.clear();
    bank.strain_coefficients.clear();
}

void name_parameter(edi::Project& project, const std::string& id, const std::string& name) {
    edi::ParameterAlias alias;
    alias.id = id;
    alias.parameter_unique_name = name;
    project.aliases.push_back(alias);
}

edi::RelationsUndo saved_parameter(const std::string& name, double value) {
    edi::RelationsUndo related;
    edi::RelationsUndo::ParameterState state;
    state.unique_name = name;
    state.value = value;
    state.uncertainty = 0.25;
    state.free = true;
    related.parameters.push_back(state);
    return related;
}

edi::FitResultRecord result_of(int iterations) {
    edi::FitResultRecord result;
    result.iterations = iterations;
    return result;
}

// The background rows in order, as "<id> <position> <intensity>" in whole numbers.
Rows listed(const edi::ExperimentBase& bank) {
    Rows result;
    for (const auto& row : bank.background)
        result.push_back(row->id.value() + " " + std::to_string(static_cast<int>(row->position.get())) + " " +
                         std::to_string(static_cast<int>(row->intensity.value.get())));
    return result;
}

std::shared_ptr<edi::BackgroundPointChange> prepare(edi::Project& project, const edi::BackgroundPointInput& input) {
    return edi::prepare_background_point(project, project.experiment(), input, 10, 100, 10, 10, true);
}

const edi::BackgroundPointInput kAdd{Action::Add, "d", 15, 150, false};
const edi::BackgroundPointInput kChange{Action::Update, "b", 21, 210, false};

}  // namespace

TEST_CASE("Undo of a structure change puts back the structure and every phase row") {
    edi::Project project;
    fill(project);
    name_parameter(project, "cell", "alpha.cell.length_a");
    auto before = edi::capture_structures(project);
    auto& bank = project.experiment();
    project.structure().cell.length_a.value = 5.0;
    clear_phase_rows(bank);
    project.aliases.clear();

    edi::Edit::restore_structures(project, std::move(before))();
    CHECK(project.structure().cell.length_a.value.get() == 4.0);
    REQUIRE(bank.linked_structures.size() == 1);
    CHECK(bank.linked_structures[0]->scale.value.get() == 2.5);
    REQUIRE(bank.preferred_orientation.size() == 1);
    CHECK(bank.preferred_orientation[0]->march_r.value.get() == 0.75);
    REQUIRE(bank.extracted_intensities.size() == 1);
    CHECK(bank.extracted_intensities[0]->f_squared.value.get() == 36.0);
    REQUIRE(bank.sample_broadening.size() == 1);
    CHECK(bank.sample_broadening[0]->broad_gauss_size.value.get() == 6.0);
    REQUIRE(bank.microstructure_shape.size() == 1);
    CHECK(bank.microstructure_shape[0]->length_1.value.get() == 120.0);
    REQUIRE(bank.size_coefficients.size() == 1);
    CHECK(bank.size_coefficients[0]->value.value.get() == 3.0);
    REQUIRE(bank.strain_coefficients.size() == 1);
    CHECK(bank.strain_coefficients[0]->value.value.get() == 0.5);
    REQUIRE(project.aliases.size() == 1);
    CHECK(project.aliases[0]->parameter_unique_name.value() == "alpha.cell.length_a");
}

TEST_CASE("Undo of a structure change puts back the experiment values and the fit result kept with it") {
    edi::Project project;
    fill(project);
    auto before = edi::capture_structures(project);
    before.related = saved_parameter("bank.background.a.intensity", 110.0);
    before.fit_result = result_of(7);
    auto& bank = project.experiment();
    project.structure().cell.length_a.value = 5.0;

    edi::Edit::restore_structures(project, std::move(before))();
    CHECK(project.structure().cell.length_a.value.get() == 4.0);
    CHECK(bank.background[0]->intensity.value.get() == 110.0);
    CHECK(bank.background[0]->intensity.uncertainty.get() == 0.25);
    CHECK(bank.background[0]->intensity.free.get());
    CHECK(bank.background[1]->intensity.value.get() == 200.0);
    CHECK(project.fit_result.iterations == 7);
}

TEST_CASE("Undo of a structure change that no longer fits the project writes nothing") {
    edi::Project project;
    fill(project);
    const auto before = edi::capture_structures(project);
    project.structure().cell.length_a.value = 5.0;
    clear_phase_rows(project.experiment());

    auto half = before;
    half.fit_result = result_of(7);
    CHECK_THROWS_AS(edi::Edit::restore_structures(project, half)(), std::invalid_argument);

    edi::BraggPdExperiment removed;
    auto elsewhere = before;
    elsewhere.experiments[0].experiment = &removed;
    CHECK_THROWS_AS(edi::Edit::restore_structures(project, elsewhere)(), std::invalid_argument);

    // The first name is of no point; the second is of the structure, which its own rows put back.
    for (const std::string name : {"bank.background.gone.intensity", "alpha.cell.length_a"}) {
        CAPTURE(name);
        auto unknown = before;
        unknown.related = saved_parameter(name, 1.0);
        unknown.fit_result = result_of(7);
        CHECK_THROWS_AS(edi::Edit::restore_structures(project, unknown)(), std::invalid_argument);
    }
    CHECK(project.structure().cell.length_a.value.get() == 5.0);
    CHECK(project.experiment().linked_structures.empty());
    CHECK(project.fit_result.iterations == 0);
}

TEST_CASE("Undo of a phase change puts back the links, the background and the size and strain rows") {
    edi::Project project;
    fill(project);
    auto& bank = project.experiment();
    edi::ExperimentControlsUndo before;
    before.experiment = &bank;
    before.links.emplace();
    before.links->push_back(*bank.linked_structures[0]);
    before.background.emplace();
    before.background->push_back(*bank.background[0]);
    before.broadening.emplace();
    before.broadening->push_back(*bank.sample_broadening[0]);
    before.shape.emplace();
    before.shape->push_back(*bank.microstructure_shape[0]);
    before.size.emplace();
    before.size->push_back(*bank.size_coefficients[0]);
    before.strain.emplace();
    before.strain->push_back(*bank.strain_coefficients[0]);
    before.shared = Rows{"alpha.cell.length_a"};
    before.related = saved_parameter("bank.instrument.setup_wavelength", 1.25);
    before.fit_result = result_of(7);
    clear_phase_rows(bank);

    edi::Edit::restore_experiment_controls(project, std::move(before))();
    REQUIRE(bank.linked_structures.size() == 1);
    CHECK(bank.linked_structures[0]->scale.value.get() == 2.5);
    CHECK(listed(bank) == Rows{"a 10 100"});
    REQUIRE(bank.sample_broadening.size() == 1);
    CHECK(bank.sample_broadening[0]->broad_gauss_size.value.get() == 6.0);
    REQUIRE(bank.microstructure_shape.size() == 1);
    CHECK(bank.microstructure_shape[0]->length_1.value.get() == 120.0);
    REQUIRE(bank.size_coefficients.size() == 1);
    CHECK(bank.size_coefficients[0]->value.value.get() == 3.0);
    REQUIRE(bank.strain_coefficients.size() == 1);
    CHECK(bank.strain_coefficients[0]->value.value.get() == 0.5);
    REQUIRE(project.sequential_fit.shared.size() == 1);
    CHECK(project.sequential_fit.shared[0]->parameter_unique_name.value() == "alpha.cell.length_a");
    CHECK(bank.instrument.setup_wavelength->value.get() == 1.25);
    CHECK(bank.instrument.setup_wavelength->uncertainty.get() == 0.25);
    CHECK(bank.instrument.setup_wavelength->free.get());
    CHECK(project.fit_result.iterations == 7);
}

TEST_CASE("Undo of a profile range or a dataset weight puts back that number and the fit result") {
    edi::Project project;
    fill(project);
    auto& bank = project.experiment();
    bank.peak.cutoff_fwhm = 30.0;
    bank.dataset_weight = 4.0;

    edi::ExperimentControlsUndo range;
    range.experiment = &bank;
    range.cutoff_fwhm = 12.5;
    range.fit_result = result_of(7);
    edi::Edit::restore_experiment_controls(project, std::move(range))();
    CHECK(bank.peak.cutoff_fwhm == 12.5);
    CHECK(bank.dataset_weight == 4.0);
    CHECK(project.fit_result.iterations == 7);

    edi::ExperimentControlsUndo weight;
    weight.experiment = &bank;
    weight.dataset_weight = 2.0;
    weight.fit_result = result_of(8);
    edi::Edit::restore_experiment_controls(project, std::move(weight))();
    CHECK(bank.peak.cutoff_fwhm == 12.5);
    CHECK(bank.dataset_weight == 2.0);
    CHECK(project.fit_result.iterations == 8);
}

TEST_CASE("Undo of an experiment setting that is incomplete or no longer fits writes nothing") {
    edi::Project project;
    fill(project);
    auto& bank = project.experiment();
    const auto refused = [&project](const edi::ExperimentControlsUndo& before) {
        CHECK_THROWS_AS(edi::Edit::restore_experiment_controls(project, before)(), std::invalid_argument);
    };
    edi::ExperimentControlsUndo nothing;
    nothing.experiment = &bank;
    nothing.fit_result = result_of(7);
    refused(nothing);

    auto two = nothing;
    two.cutoff_fwhm = 12.5;
    two.dataset_weight = 2.0;
    refused(two);

    auto without_result = nothing;
    without_result.cutoff_fwhm = 12.5;
    without_result.fit_result.reset();
    refused(without_result);

    auto links = nothing;
    links.links = std::vector<edi::LinkedStructure>{alpha_link(9.0)};
    refused(links);  // the other parameters are missing

    // The first name is of no parameter; the second is of the link, which its own row puts back.
    for (const std::string name : {"bank.instrument.gone", "bank.linked_structure.alpha.scale"}) {
        CAPTURE(name);
        auto unknown = links;
        unknown.related = saved_parameter(name, 1.0);
        refused(unknown);
    }

    edi::BraggPdExperiment removed;
    auto elsewhere = nothing;
    elsewhere.experiment = &removed;
    elsewhere.cutoff_fwhm = 12.5;
    refused(elsewhere);

    CHECK(bank.peak.cutoff_fwhm == 20.0);
    CHECK(bank.dataset_weight == 1.0);
    REQUIRE(bank.linked_structures.size() == 1);
    CHECK(bank.linked_structures[0]->scale.value.get() == 2.5);
    CHECK(project.fit_result.iterations == 0);
}

TEST_CASE("A prepared background point goes in once and comes out once") {
    edi::Project project;
    fill(project);
    const auto& bank = project.experiment();
    const Rows original{"a 10 100", "b 20 200", "c 30 300"};
    const Rows added{"a 10 100", "d 15 150", "b 20 200", "c 30 300"};
    CHECK_THROWS_AS(edi::Edit::background_point(project, nullptr)(), std::invalid_argument);

    const auto prepared = prepare(project, kAdd);
    CHECK_THROWS_AS(edi::Edit::background_point(project, prepared, true)(), std::invalid_argument);
    CHECK(listed(bank) == original);
    edi::Edit::background_point(project, prepared)();
    CHECK(listed(bank) == added);
    CHECK_THROWS_AS(edi::Edit::background_point(project, prepared)(), std::invalid_argument);
    CHECK(listed(bank) == added);
    edi::Edit::background_point(project, prepared, true)();
    CHECK(listed(bank) == original);
    CHECK_THROWS_AS(edi::Edit::background_point(project, prepared, true)(), std::invalid_argument);
    CHECK(listed(bank) == original);
}

TEST_CASE("A prepared background point is refused when what it was made for has changed") {
    const Rows original{"a 10 100", "b 20 200", "c 30 300"};
    const auto refused_after = [&original](const auto& change) {
        edi::Project project;
        fill(project);
        const auto prepared = prepare(project, kChange);
        change(project);
        CHECK_THROWS_AS(edi::Edit::background_point(project, prepared)(), std::invalid_argument);
        CHECK_FALSE(prepared->committed);
        CHECK(listed(project.experiment()) == original);
    };
    refused_after([](edi::Project& project) { name_parameter(project, "level", "bank.background.a.intensity"); });
    refused_after([](edi::Project& project) {
        project.experiment().data->intensity_meas = std::vector<double>{1, 2, 3, 5};
    });
    refused_after([](edi::Project& project) { project.experiment().background[2]->intensity.free = true; });
}

TEST_CASE("Undo of a background point keeps the other points and refuses a changed or named one") {
    edi::Project project;
    fill(project);
    auto& bank = project.experiment();
    const auto changed = prepare(project, kChange);
    edi::Edit::background_point(project, changed)();
    CHECK(listed(bank) == Rows{"a 10 100", "b 21 210", "c 30 300"});

    bank.background[1]->intensity.value = 215.0;
    CHECK_THROWS_AS(edi::Edit::background_point(project, changed, true)(), std::invalid_argument);
    CHECK(listed(bank) == Rows{"a 10 100", "b 21 215", "c 30 300"});
    bank.background[1]->intensity.value = 210.0;

    bank.background[2]->intensity.value = std::numeric_limits<double>::quiet_NaN();
    CHECK_THROWS_AS(edi::Edit::background_point(project, changed, true)(), std::invalid_argument);
    CHECK_FALSE(changed->undone);
    CHECK(bank.background[1]->intensity.value.get() == 210.0);

    bank.background[2]->intensity.value = 330.0;
    edi::Edit::background_point(project, changed, true)();
    CHECK(listed(bank) == Rows{"a 10 100", "b 20 200", "c 30 330"});

    const auto added = prepare(project, kAdd);
    edi::Edit::background_point(project, added)();
    name_parameter(project, "level", "bank.background.d.intensity");
    CHECK_THROWS_AS(edi::Edit::background_point(project, added, true)(), std::invalid_argument);
    CHECK(listed(bank) == Rows{"a 10 100", "d 15 150", "b 20 200", "c 30 330"});
}
