// SPDX-License-Identifier: BSD-3-Clause
// A file of several patterns loaded again in the place of its dataset: each bank keeps its own block, whatever the format.
#include <doctest/doctest.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "edi/io.hpp"
#include "example_copy.hpp"

namespace {

using edi_tests::ExampleCopy;
using Block = std::shared_ptr<edi::BraggPdExperiment>;

// What a reader gives for a file of two patterns, as the one of NeXus files does; each says its bank's DIFC.
edi::DataFileRead two_patterns(const edi::BraggPdExperiment& experiment, const std::string& first, const std::string& second) {
    const auto pattern = [](const std::string& bank, double difc) {
        edi::PlainDataRows rows;
        for (int i = 0; i < 20; ++i) {
            rows.x.push_back(5000.0 + 10.0 * i);
            rows.y.push_back(100.0 + i);
            rows.sigma.push_back(10.0);
        }
        rows.bank = bank;
        rows.preset.d_to_tof_linear = difc;
        return rows;
    };
    edi::DataFileRead read;
    read.source_path = "reduced.nxs";
    read.kind = edi::data_kind(experiment);
    read.pattern = pattern(first, 7000.0);
    read.pattern.banks.push_back(pattern(second, 9000.0));
    return read;
}

// The blocks of a load put in the project as the app does: the banks of one dataset.
std::vector<Block> put(edi::Project& project, const edi::PlainDataLoad& load) {
    REQUIRE(load.banked_dataset.has_value());
    const std::string dataset = load.banked_dataset.value_or("");
    REQUIRE(load.more.size() == 1);
    std::vector<Block> blocks{std::make_shared<edi::BraggPdExperiment>(load.experiment),
                              std::make_shared<edi::BraggPdExperiment>(load.more.front())};
    std::vector<std::shared_ptr<edi::ExperimentDataset>> members;
    for (const Block& block : blocks) {
        auto member = std::make_shared<edi::ExperimentDataset>();
        member->dataset_id = block->name.value();
        member->experiment_id = dataset;
        member->shared_dataset = dataset;
        members.push_back(member);
    }
    project.experiments.assign({blocks[0], blocks[1]});
    project.experiment_datasets.assign({members[0], members[1]});
    project.adopt_experiments();
    return blocks;
}

}  // namespace

TEST_CASE("each bank keeps its own values when its file is loaded again") {
    for (const auto& names : {std::pair<std::string, std::string>{"bank1", "bank2"}, {"scan1", "scan2"}, {"back_scattering", "low_angle"}}) {
        CAPTURE(names.first);
        const ExampleCopy copy("pd-neut-tof_si-sepd");
        edi::Project project = edi::load_project(copy.root());
        const edi::BraggPdExperiment start = *project.experiments.front();
        const std::vector<Block> banks =
            put(project, edi::experiment_with_read(start, two_patterns(start, names.first, names.second), false));

        // As a fit of each bank leaves them.
        for (int at = 0; at < 2; ++at) {
            edi::BraggPdExperiment& bank = *banks[static_cast<std::size_t>(at)];
            bank.peak.broad_gauss_sigma_1.value = 11.0 + at;
            bank.linked_structures.front()->scale.value = 21.0 + at;
            REQUIRE(!bank.background.empty());
            bank.background.front()->intensity.value = 31.0 + at;
        }

        for (std::size_t selected = 0; selected < 2; ++selected) {
            CAPTURE(selected);
            const edi::BraggPdExperiment& target = *banks[selected];
            for (const bool separate : {false, true}) {
                CAPTURE(separate);
                const edi::PlainDataLoad load =
                    edi::experiment_with_read(target, two_patterns(target, names.first, names.second), false,
                                              edi::dataset_banks(project, target, separate));
                REQUIRE(load.more.size() == 1);
                const edi::BraggPdExperiment* loaded[] = {&load.experiment, &load.more.front()};
                for (int at = 0; at < 2; ++at) {
                    CAPTURE(at);
                    CHECK(loaded[at]->peak.broad_gauss_sigma_1.value.get() == 11.0 + at);
                    CHECK(loaded[at]->linked_structures.front()->scale.value.get() == 21.0 + at);
                    CHECK(loaded[at]->background.front()->intensity.value.get() == 31.0 + at);
                    // What the file says of the bank is taken, as for a file of one pattern.
                    CHECK(loaded[at]->instrument.calib_d_to_tof_linear.value.get() == 7000.0 + 2000.0 * at);
                    CHECK(loaded[at]->data->intensity_meas.size() == 20);
                }
                CHECK(load.continued == std::vector<bool>{true, true});
            }
        }
    }
}

TEST_CASE("a bank the dataset does not have starts from the selected one") {
    const ExampleCopy copy("pd-neut-tof_si-sepd");
    edi::Project project = edi::load_project(copy.root());
    const edi::BraggPdExperiment start = *project.experiments.front();
    const std::vector<Block> banks = put(project, edi::experiment_with_read(start, two_patterns(start, "bank1", "bank2"), false));
    banks[0]->peak.broad_gauss_sigma_1.value = 11.0;
    banks[1]->peak.broad_gauss_sigma_1.value = 12.0;
    const edi::PlainDataLoad load = edi::experiment_with_read(*banks[1], two_patterns(*banks[1], "bank1", "bank3"), false,
                                                              edi::dataset_banks(project, *banks[1]));
    CHECK(load.experiment.peak.broad_gauss_sigma_1.value.get() == 11.0);
    CHECK(load.more.front().peak.broad_gauss_sigma_1.value.get() == 12.0);
    CHECK(load.continued == std::vector<bool>{true, false});
}

namespace {

// What the file above says for a pattern of its own.
edi::DataFileRead one_pattern(const edi::BraggPdExperiment& experiment) {
    edi::DataFileRead read = two_patterns(experiment, "bank1", "bank2");
    read.pattern.banks.clear();
    read.pattern.bank.clear();
    read.pattern.preset.d_to_tof_offset = -3.0;
    read.pattern.preset.d_to_tof_quadratic = 1.5;
    return read;
}

const edi::PlainDataLoad::Calibration& loaded_over(const edi::Project& project, edi::PlainDataLoad& load, bool separate = false) {
    const edi::BraggPdExperiment& experiment = *project.experiments.front();
    load = edi::experiment_with_read(experiment, one_pattern(experiment), false, edi::dataset_banks(project, experiment, separate));
    REQUIRE(load.calibration.size() == 1);
    return load.calibration.front();
}

void list_fitted(edi::Project& project, const std::string& item, double value, double su) {
    edi::FittedParameter row;
    row.unique_name = project.experiments.front()->name.value() + "." + item;
    row.value = value;
    row.uncertainty = crysta::Uncertainty::known(su);
    project.fit_result.set_members({row});
}

constexpr const char* kLinear = "instrument.calib_d_to_tof_linear";
constexpr const char* kOffset = "instrument.calib_d_to_tof_offset";
constexpr const char* kQuadratic = "instrument.calib_d_to_tof_quadratic";

}  // namespace

TEST_CASE("a term of the calibration a fit gave stays when data are loaded over it") {
    const ExampleCopy copy("pd-neut-tof_si-sepd");
    edi::Project project = edi::load_project(copy.root());
    edi::InstrumentBase& own = project.experiments.front()->instrument;
    edi::assign_value(own.calib_d_to_tof_linear, 7476.91);
    edi::assign_value(own.calib_d_to_tof_offset, -9.25);
    edi::assign_value(own.calib_d_to_tof_quadratic, -1.54);
    edi::PlainDataLoad load;

    SUBCASE("no term fitted: each is the file's, and the old ones are told") {
        const auto& told = loaded_over(project, load);
        CHECK(told.kept.empty());
        CHECK(told.replaced == std::vector<std::pair<std::string, double>>{{kOffset, -9.25}, {kLinear, 7476.91}, {kQuadratic, -1.54}});
        CHECK(load.experiment.instrument.calib_d_to_tof_linear.value.get() == 7000.0);
    }
    SUBCASE("one fitted, with its uncertainty") {
        own.calib_d_to_tof_linear.uncertainty = crysta::Uncertainty::known(0.02);
        const auto& told = loaded_over(project, load);
        CHECK(told.kept == std::vector<std::string>{kLinear});
        CHECK(told.replaced == std::vector<std::pair<std::string, double>>{{kOffset, -9.25}, {kQuadratic, -1.54}});
        CHECK(load.experiment.instrument.calib_d_to_tof_linear.value.get() == 7476.91);
        CHECK(load.experiment.instrument.calib_d_to_tof_offset.value.get() == -3.0);
        const auto& data = load.experiment.data;
        CHECK((data ? data->intensity_meas.size() : 0) == 20);
    }
    SUBCASE("one fitted and typed over since") {
        own.calib_d_to_tof_linear.uncertainty = crysta::Uncertainty::known(0.02);
        list_fitted(project, kLinear, 7476.91, 0.02);
        edi::assign_value(own.calib_d_to_tof_linear, 7480.0);
        CHECK(loaded_over(project, load).kept.empty());
        CHECK(load.experiment.instrument.calib_d_to_tof_linear.value.get() == 7000.0);
    }
    SUBCASE("one fitted and fixed since, known by the fit's list, and still known at the next load") {
        list_fitted(project, kLinear, 7476.9114, 0.02);
        CHECK(loaded_over(project, load).kept == std::vector<std::string>{kLinear});
        project.experiments.assign({std::make_shared<edi::BraggPdExperiment>(load.experiment)});
        project.adopt_experiments();
        edi::clear_fit_result(project);
        CHECK(loaded_over(project, load).kept == std::vector<std::string>{kLinear});
        CHECK(load.experiment.instrument.calib_d_to_tof_linear.value.get() == 7476.91);
    }
    SUBCASE("one fitted, in a project saved and opened again, free or fixed since") {
        for (const bool free : {true, false}) {
            CAPTURE(free);
            own.calib_d_to_tof_linear.free = free;
            own.calib_d_to_tof_linear.uncertainty = crysta::Uncertainty::known(0.02);
            list_fitted(project, kLinear, 7476.9114, 0.02);
            project.fit_result.result_kind = "deterministic";
            project.fit_result.success = true;
            edi::save_project(project, copy.root());
            edi::Project opened = edi::load_project(copy.root());
            CHECK(loaded_over(opened, load).kept == std::vector<std::string>{kLinear});
        }
    }
    SUBCASE("one fitted, in the template of a series, which has another name") {
        own.calib_d_to_tof_linear.uncertainty = crysta::Uncertainty::known(0.02);
        edi::BraggPdExperiment first = *project.experiments.front();
        first.name = "series_a";
        edi::DatasetBanks over;
        over.fitted.emplace("series_a", edi::fitted_conversion(project, *project.experiments.front()));
        load = edi::experiment_with_read(first, one_pattern(first), false, over);
        REQUIRE(load.calibration.size() == 1);
        CHECK(load.calibration.front().kept == std::vector<std::string>{kLinear});
        CHECK(load.experiment.instrument.calib_d_to_tof_linear.value.get() == 7476.91);
    }
    SUBCASE("a new experiment started from a fitted one takes the file's, and nothing is told") {
        own.calib_d_to_tof_linear.uncertainty = crysta::Uncertainty::known(0.02);
        const auto& told = loaded_over(project, load, true);
        CHECK(told.kept.empty());
        CHECK(told.replaced.empty());
        CHECK(load.experiment.instrument.calib_d_to_tof_linear.value.get() == 7000.0);
    }
    SUBCASE("a first load takes the file's, and nothing is told") {
        project.experiments.front()->data.reset();
        project.experiments.front()->calculation_only = true;
        const auto& told = loaded_over(project, load);
        CHECK(told.kept.empty());
        CHECK(told.replaced.empty());
        CHECK(load.experiment.instrument.calib_d_to_tof_linear.value.get() == 7000.0);
    }
}

TEST_CASE("each bank's own fitted calibration stays") {
    const ExampleCopy copy("pd-neut-tof_si-sepd");
    edi::Project project = edi::load_project(copy.root());
    const edi::BraggPdExperiment start = *project.experiments.front();
    const std::vector<Block> banks = put(project, edi::experiment_with_read(start, two_patterns(start, "bank1", "bank2"), false));
    for (const Block& bank : banks) edi::assign_value(bank->instrument.calib_d_to_tof_linear, 8000.0);
    banks[1]->instrument.calib_d_to_tof_linear.uncertainty = crysta::Uncertainty::known(0.5);
    const edi::PlainDataLoad load = edi::experiment_with_read(*banks[0], two_patterns(*banks[0], "bank1", "bank2"), false,
                                                              edi::dataset_banks(project, *banks[0]));
    CHECK(load.experiment.instrument.calib_d_to_tof_linear.value.get() == 7000.0);
    CHECK(load.more.front().instrument.calib_d_to_tof_linear.value.get() == 8000.0);
    REQUIRE(load.calibration.size() == 2);
    CHECK(load.calibration[0].replaced == std::vector<std::pair<std::string, double>>{{kLinear, 8000.0}});
    CHECK(load.calibration[1].kept == std::vector<std::string>{kLinear});
}

TEST_CASE("a number of the file is not a fitted one") {
    const ExampleCopy copy("pd-neut-tof_si-sepd");
    edi::Project project = edi::load_project(copy.root());
    edi::BraggPdExperiment& held = *project.experiments.front();
    edi::Parameter& linear = held.instrument.calib_d_to_tof_linear;
    edi::assign_value(linear, 7476.91);
    linear.uncertainty = crysta::Uncertainty::known(0.02);
    // The loaded experiment in the project, and the next load over it: it takes the file's number again.
    const auto next_takes_the_files = [&project](const edi::BraggPdExperiment& loaded) {
        CHECK(loaded.instrument.calib_d_to_tof_linear.uncertainty.get().is_none());
        project.experiments.assign({std::make_shared<edi::BraggPdExperiment>(loaded)});
        project.adopt_experiments();
        edi::clear_fit_result(project);
        edi::assign_value(project.experiments.front()->instrument.calib_d_to_tof_offset, 1.0);
        CHECK(edi::fitted_conversion(project, *project.experiments.front()).empty());
    };

    SUBCASE("a file of several banks over one fitted pattern") {
        const edi::PlainDataLoad load = edi::experiment_with_read(held, two_patterns(held, "bank1", "bank2"), false,
                                                                  edi::dataset_banks(project, held));
        CHECK(load.experiment.instrument.calib_d_to_tof_linear.value.get() == 7000.0);
        CHECK(load.more.front().instrument.calib_d_to_tof_linear.uncertainty.get().is_none());
        next_takes_the_files(load.experiment);
    }
    SUBCASE("a first load, without data before it") {
        held.data.reset();
        held.calculation_only = true;
        next_takes_the_files(edi::experiment_with_read(held, one_pattern(held), false, edi::dataset_banks(project, held)).experiment);
    }
    SUBCASE("a load that is not told what a fit gave") {
        next_takes_the_files(edi::experiment_with_read(held, one_pattern(held), false).experiment);
    }
    SUBCASE("a bank the dataset did not have") {
        linear.uncertainty = crysta::Uncertainty::none();
        const std::vector<Block> banks = put(project, edi::experiment_with_read(held, two_patterns(held, "bank1", "bank2"), false));
        edi::assign_value(banks[0]->instrument.calib_d_to_tof_linear, 8000.0);
        banks[0]->instrument.calib_d_to_tof_linear.uncertainty = crysta::Uncertainty::known(0.5);
        const edi::PlainDataLoad load = edi::experiment_with_read(*banks[0], two_patterns(*banks[0], "bank1", "bank3"), false,
                                                                  edi::dataset_banks(project, *banks[0]));
        CHECK(load.experiment.instrument.calib_d_to_tof_linear.value.get() == 8000.0);
        next_takes_the_files(load.more.front());
    }
    SUBCASE("the same number keeps its uncertainty") {
        edi::assign_value(linear, 7000.0);
        linear.uncertainty = crysta::Uncertainty::known(0.02);
        const edi::PlainDataLoad load = edi::experiment_with_read(held, one_pattern(held), false);
        CHECK(!load.experiment.instrument.calib_d_to_tof_linear.uncertainty.get().is_none());
    }
}
