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
    REQUIRE(load.more.size() == 1);
    std::vector<Block> blocks{std::make_shared<edi::BraggPdExperiment>(load.experiment),
                              std::make_shared<edi::BraggPdExperiment>(load.more.front())};
    std::vector<std::shared_ptr<edi::ExperimentDataset>> members;
    for (const Block& block : blocks) {
        auto member = std::make_shared<edi::ExperimentDataset>();
        member->dataset_id = block->name.value();
        member->experiment_id = *load.banked_dataset;
        member->shared_dataset = *load.banked_dataset;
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
