// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

#include "edi/io.hpp"

namespace {
namespace fs = std::filesystem;

struct DataFolder {
    fs::path directory = fs::temp_directory_path() / ("edi-dataset-names-" + std::to_string(std::random_device{}()));

    DataFolder() { fs::create_directory(directory); }
    ~DataFolder() { fs::remove_all(directory); }

    std::string write(const std::string& name, const std::string& text) const {
        const auto path = directory / name;
        std::ofstream(path) << text;
        return path.string();
    }
};
}  // namespace

TEST_CASE("A loaded pattern is named after its file with the characters a saved name allows") {
    const DataFolder folder;
    const auto file = folder.write("pattern.xye", "3001 10 1\n3004 12 2\n3010 16 3\n");
    edi::BraggPdExperiment original;
    original.name = "before";
    original.experiment_type.beam_mode = edi::BeamModeEnum::TIME_OF_FLIGHT;
    original.instrument.name = "D20";
    original.instrument.facility = "ILL";

    // A saved name holds ASCII letters, digits, '_' and '-', so each space and bracket becomes '_'.
    const auto renamed = edi::experiment_with_plain_data(original, file, "my scan (1).xye", true);
    CHECK_MESSAGE(renamed.experiment.name.value() == "my_scan__1_",
                  "Each character a saved name cannot hold becomes '_'");
    CHECK_MESSAGE(renamed.file_name == "my scan (1).xye", "The file keeps its own name");
    CHECK_MESSAGE((renamed.experiment.instrument.name.empty() && renamed.experiment.instrument.facility.empty()),
                  "New data does not take over the instrument and facility of the old data (ADR-0054)");
    REQUIRE_MESSAGE(renamed.experiment.data, "The pattern has measured columns");
    CHECK_MESSAGE((renamed.experiment.data->axis() == std::vector<double>{3001, 3004, 3010}),
                  "The axis is the file's first column");
    CHECK_MESSAGE((renamed.experiment.data->intensity_meas.get() == std::vector<double>{10, 12, 16}),
                  "The intensities are the file's second column");
    CHECK_MESSAGE((renamed.experiment.data->intensity_meas_su.get() == std::vector<double>{1, 2, 3}),
                  "The uncertainties are the file's third column");

    // Windows reserves NUL for a device, so no file can be saved under it.
    const auto reserved = edi::experiment_with_plain_data(original, file, "NUL.xye", true);
    CHECK_MESSAGE(reserved.experiment.name.value() == "before", "A name no file can have leaves the experiment's name");

    const auto kept = edi::experiment_with_plain_data(original, file, "other.xye", false);
    CHECK_MESSAGE(kept.experiment.name.value() == "before",
                  "The experiment keeps its name when the file's is not wanted");
}

TEST_CASE("A reflection file of several datasets gives each its own rows and name") {
    const DataFolder folder;
    // FullProf's columns: h k l, F2, its uncertainty, the dataset code, then two columns not used here.
    const auto file = folder.write("sample.int",
                                   "Reflections of three datasets\n(3i4,2f12.4,i4,2f8.4)\n1.375 0 0\n"
                                   "2 1 3 9 .3 2 1.3 84\n1 2 3 -4 .7 7 1.5 88\n"
                                   "2 1 3 12 .4 2 1.7 92\n3 1 2 5 .2 4 1.9 94\n");
    edi::BraggPdExperiment original;
    original.name = "before";
    original.experiment_type.sample_form = edi::SampleFormEnum::SINGLE_CRYSTAL;
    original.experiment_type.beam_mode = edi::BeamModeEnum::CONSTANT_WAVELENGTH;
    original.instrument.setup_wavelength = edi::Parameter{2.5};
    original.reflections.emplace();

    const auto loaded = edi::experiment_with_plain_data(original, file, true);
    CHECK_MESSAGE(loaded.points == 4, "The file holds four weighted reflections");
    CHECK_MESSAGE((loaded.dataset_codes == std::vector<std::int32_t>{2, 4, 7}),
                  "The datasets come in the order of their codes");
    REQUIRE_MESSAGE(loaded.more.size() == 2, "Each further dataset becomes one more experiment");
    const std::vector<const edi::BraggPdExperiment*> datasets{&loaded.experiment, &loaded.more[0], &loaded.more[1]};
    const std::vector<std::string> names{"sample_2", "sample_4", "sample_7"};
    const std::vector<std::vector<std::int32_t>> index_h{{2, 2}, {3}, {1}};
    const std::vector<std::vector<double>> intensities{{9, 12}, {5}, {-4}};
    const std::vector<std::vector<double>> uncertainties{{0.3, 0.4}, {0.2}, {0.7}};
    for (std::size_t index = 0; index < datasets.size(); ++index) {
        const auto& dataset = *datasets[index];
        CHECK_MESSAGE(dataset.name.value() == names[index], "The code follows the file's name: " << names[index]);
        REQUIRE_MESSAGE(dataset.reflections, "The dataset has measured reflections");
        CHECK_MESSAGE((dataset.reflections->index_h.get() == index_h[index]),
                      "The dataset holds only its own reflections");
        CHECK_MESSAGE((dataset.reflections->intensity_meas.get() == intensities[index]),
                      "The intensities are the dataset's own");
        CHECK_MESSAGE((dataset.reflections->intensity_meas_su.get() == uncertainties[index]),
                      "The uncertainties are the dataset's own");
        CHECK_MESSAGE(!dataset.calculation_only, "A dataset with reflections is a measured one");
        REQUIRE_MESSAGE(dataset.instrument.setup_wavelength, "The dataset has a wavelength");
        CHECK_MESSAGE(dataset.instrument.setup_wavelength->value.get() == 1.375, "The wavelength is the file's");
    }
}
