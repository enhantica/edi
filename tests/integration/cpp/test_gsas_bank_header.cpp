// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <array>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <random>
#include <string>

#include "edi/gsas_data.hpp"
#include "edi/io.hpp"

TEST_CASE("GSAS detector metadata retain bank temperatures and ignore the monitor") {
    const auto root = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path().parent_path();
    const auto path = root / "tests/fixtures/gsas_measured/temperatures.gsa";
    const auto header = edi::read_gsas_header(path.string());
    REQUIRE_MESSAGE(header.banks.size() == 3, "The detector inventory excludes the incident monitor");
    CHECK_MESSAGE((header.banks[0].number == 3 && header.banks[0].temperature == 281.375),
                  "The first detector keeps the temperature of its preceding GSAS comment");
    CHECK_MESSAGE((header.banks[1].number == 7 && header.banks[1].temperature == 304.625),
                  "The second detector keeps its own measured temperature");
    CHECK_MESSAGE((header.banks[2].number == 9 && !header.banks[2].temperature),
                  "A detector without a temperature does not inherit another bank's value");
}

namespace {
namespace fs = std::filesystem;

struct BankFixture {
    fs::path directory = fs::temp_directory_path() / ("edi-gsas-bank-" + std::to_string(std::random_device{}()));

    BankFixture() { fs::create_directory(directory); }
    ~BankFixture() { fs::remove_all(directory); }

    fs::path write_banks(const std::array<std::optional<double>, 3>& difc) const {
        const auto path = directory / "bank-calibration.gsa";
        std::ofstream out(path);
        out << "Synthetic powder observations\n";
        const std::array<int, 3> bank{7, 3, 9};
        const std::array<double, 3> angles{87.5, 96.25, 78.5};
        for (std::size_t index = 0; index < bank.size(); ++index) {
            if (difc[index])
                out << "# Total flight path 16.25m, tth " << angles[index] << "deg, DIFC " << *difc[index] << '\n';
            out << "BANK " << bank[index] << " 4 4 RALF 96000 64 96000 0.00067 FXYE\n"
                << "3000 20 2\n3002 48 4\n3006 128 8\n3014 180 9\n";
        }
        return path;
    }
};

edi::BraggPdExperiment supplied_detector() {
    edi::BraggPdExperiment original;
    original.name = "detector";
    original.experiment_type.beam_mode = edi::BeamModeEnum::TIME_OF_FLIGHT;
    original.instrument.calib_d_to_tof_linear.value = 5000;
    original.instrument.calib_d_to_tof_linear.placeholder = false;
    original.instrument.setup_twotheta_bank.value = 111.5;
    original.peak.broad_gauss_sigma_0.value = 37.5;
    return original;
}
}  // namespace

TEST_CASE("GSAS unnumbered calibration requires one detector within five percent") {
    const BankFixture fixture;
    const auto original = supplied_detector();
    const auto unique = fixture.write_banks({6200, 5110, std::nullopt});
    const auto matched = edi::experiment_with_plain_data(original, unique.string(), false);
    REQUIRE_MESSAGE(matched.more.size() == 2, "All three authored detector banks are admitted");
    CHECK_MESSAGE(matched.experiment.instrument.calib_d_to_tof_linear.value.get() == 6200,
                  "The earlier out-of-range bank uses its own file calibration");
    CHECK_MESSAGE(matched.more[0].instrument.calib_d_to_tof_linear.value.get() == 5000,
                  "The uniquely matching second bank keeps the supplied calibration");
    CHECK_MESSAGE(matched.more[0].peak.broad_gauss_sigma_0.value.get() == 37.5,
                  "The uniquely matching second bank also keeps the supplied profile");
    CHECK_MESSAGE(!edi::experiment_calibration(matched.more[1]).d_to_tof_linear,
                  "An unmatched bank without a DIFC still needs calibration from the user");

    for (const auto& ambiguous : {std::array<std::optional<double>, 3>{5110, 4930, 6200},
                                  std::array<std::optional<double>, 3>{}}) {
        const auto file = fixture.write_banks(ambiguous);
        std::string refusal;
        try {
            const auto admitted = edi::experiment_with_plain_data(original, file.string(), false);
            (void)admitted;
        } catch (const edi::IoError& error) {
            refusal = error.what();
        }
        CHECK_MESSAGE((refusal.find(file.filename().string()) != std::string::npos &&
                       refusal.find("new experiment") != std::string::npos),
                      "An ambiguous or uncalibrated GSAS file names its source and offers loading as a new experiment");
        CHECK_MESSAGE(original.instrument.calib_d_to_tof_linear.value.get() == 5000,
                      "The refusal preserves the supplied experiment calibration");
        const edi::DatasetBanks separate{.separate = true};
        const auto added = edi::experiment_with_plain_data(original, file.string(), file.string(), true, separate);
        REQUIRE_MESSAGE(added.more.size() == 2, "The same file can instead be added as a new experiment");
        CHECK_MESSAGE(edi::experiment_calibration(added.experiment).d_to_tof_linear == ambiguous[0],
                      "A separate experiment only takes the calibration given for that bank by the file");
    }

    const auto far = fixture.write_banks({6200, 6800, 7200});
    const auto fresh = edi::experiment_with_plain_data(original, far.string(), false);
    REQUIRE_MESSAGE(fresh.more.size() == 2, "A file with usable geometry for all new banks loads");
    CHECK_MESSAGE(fresh.calibration_left_out, "The load reports that the original calibration matched none of the file banks");
    CHECK_MESSAGE((fresh.experiment.instrument.calib_d_to_tof_linear.value.get() == 6200 &&
                   fresh.more[0].instrument.calib_d_to_tof_linear.value.get() == 6800 &&
                   fresh.more[1].instrument.calib_d_to_tof_linear.value.get() == 7200),
                  "When no bank matches, each detector uses the geometry written in the file");
}

TEST_CASE("GSAS new detector banks discard imported FullProf resolution and corrections") {
    const auto root = fs::path(__FILE__).parent_path() / "../../fixtures/instrument_resolution/fullprof/res5-table";
    const BankFixture fixture;
    fs::copy_file(root / "case.pcr", fixture.directory / "case.pcr");
    fs::copy_file(root / "pearl-table.irf", fixture.directory / "pearl-table.irf");
    std::ofstream(fixture.directory / "case.dat") << "3001 10 1\n3004 12 1\n3010 16 1\n";
    const auto imported = edi::load_project((fixture.directory / "case.pcr").string());
    REQUIRE_MESSAGE(imported.experiments.size() == 1, "The authored FullProf control supplies one calibrated detector");
    const auto original = imported.experiments[0];
    REQUIRE_MESSAGE(original->peak.resolution_kind == "table", "The instrument companion supplies a FullProf profile table");
    REQUIRE_MESSAGE(original->instrument.correction_calib_d_to_tof_quadratic,
                    "The FullProf control independently supplies a quadratic correction alongside the instrument calibration");
    CHECK_MESSAGE(original->instrument.correction_calib_d_to_tof_quadratic->value.get() == 1.759,
                  "The imported correction uses the value written in the FullProf control");

    const auto source = fixture.write_banks({6200, 6450, std::nullopt});
    const edi::DatasetBanks existing{.blocks = {{"bank3", std::make_shared<const edi::BraggPdExperiment>(*original)}}};
    const auto replaced = edi::experiment_with_plain_data(*original, source.string(), source.string(), false, existing);
    REQUIRE_MESSAGE(replaced.more.size() == 2, "The input holds the matched bank and two new detectors");
    const auto& matched = replaced.more[0];
    CHECK_MESSAGE(matched.peak.resolution_kind == "table", "The known bank keeps its own imported profile table");
    CHECK_MESSAGE((matched.instrument.correction_calib_d_to_tof_quadratic &&
                   matched.instrument.correction_calib_d_to_tof_quadratic->value.get() == 1.759),
                  "The known bank keeps its own imported correction despite changed input geometry");
    const auto& with_header = replaced.experiment;
    CHECK_MESSAGE((with_header.instrument.calib_d_to_tof_linear.value.get() == 6200 &&
                   with_header.instrument.setup_twotheta_bank.value.get() == 87.5),
                  "An unmatched bank uses only its own authored DIFC and angle");
    const auto& without_header = replaced.more[1];
    CHECK_MESSAGE(!edi::experiment_calibration(without_header).d_to_tof_linear,
                  "An unmatched bank without geometry has no supplied calibration");
    CHECK_MESSAGE(without_header.instrument.setup_twotheta_bank.value.get() ==
                      edi::BraggPdExperiment{}.instrument.setup_twotheta_bank.value.get(),
                  "The detector angle without a header stays at its fresh experiment value");
    for (const auto* fresh : {&with_header, &without_header}) {
        CHECK_MESSAGE((!fresh->instrument.correction_calib_d_to_tof_linear &&
                       !fresh->instrument.correction_calib_d_to_tof_quadratic),
                      "An unmatched detector cannot inherit the FullProf instrument correction");
        CHECK_MESSAGE((fresh->peak.resolution_kind != "table" && fresh->peak_table.empty()),
                      "A new detector does not borrow another bank's locked resolution profile");
    }
}
