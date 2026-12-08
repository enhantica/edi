#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "edi/io.hpp"
#include "edi/model.hpp"
#include "edi/project_import.hpp"

namespace {
struct ImportDirectory {
    std::filesystem::path path;
    explicit ImportDirectory(const std::string& name)
        : path(std::filesystem::temp_directory_path() /
               ("edi-import-" + name + "-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))) {
        if (!std::filesystem::create_directory(path)) throw std::runtime_error("Test directory already exists");
    }
    ~ImportDirectory() { std::filesystem::remove_all(path); }
};

edi::Project stub_project() {
    const auto fixture = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() /
                         "fixtures/constraint_expressions/project";
    auto result = edi::load_project(fixture.string());
    auto& structure = *result.structures[0];
    structure.cell.length_a.value = 5.123456;
    structure.cell.length_a.free = true;
    return result;
}
}  // namespace

TEST_CASE("Deferred TOF data checks the fixed phase width before publishing observations") {
    const std::string bank_text = R"(data_bank
_edi.schema_version 3
_experiment_type.sample_form powder
_experiment_type.radiation_probe neutron
_experiment_type.scattering_type bragg
_experiment_type.beam_mode time-of-flight
_instrument.setup_twotheta_bank 60
_instrument.calib_d_to_tof_offset 0
_instrument.calib_d_to_tof_linear 1000
_instrument.calib_d_to_tof_quadratic 0
_instrument.calib_d_to_tof_reciprocal 0
_peak.type tof-ikeda-carpenter
_peak.cutoff_fwhm 8
_peak.rise_alpha_0 1
_peak.rise_alpha_1 0
_peak.decay_beta_0 10
_peak.storage_kappa 3
_peak.broad_gauss_sigma_0 1
_peak.broad_gauss_sigma_1 0
_peak.broad_gauss_sigma_2 0
_peak.broad_gauss_size 0
_peak.broad_gauss_strain 0
_peak.broad_lorentz_gamma_0 1
_peak.broad_lorentz_gamma_1 0
_peak.broad_lorentz_gamma_2 0
_peak.broad_lorentz_size 0
_peak.broad_lorentz_strain 0
loop_
_linked_structure.structure_id
_linked_structure.scale
_linked_structure.fixed_peak_profile
phase 1 .
second 1 )";
    const auto check_arrival = [&](const std::string& declaration) {
        // At fast time 1 us, the fixed variances of 16 and 81 give sigma/tau of 4 and 9.
        for (const int variance : {16, 81}) {
            CAPTURE(variance);
            ImportDirectory scratch("deferred-width");
            auto bank = edi::experiment_from_edi_text(
                bank_text + "\"broad_gauss_sigma_0=" + std::to_string(variance) + "\"\n" +
                declaration);
            REQUIRE_FALSE_MESSAGE(
                bank.data.has_value(),
                "The public factory can stage these rates before the grid exists");
            REQUIRE_MESSAGE(bank.linked_structures.size() == 2,
                            "A deferred bank must already hold its two linked phases");
            const auto data_path = bank.data_path;
            const auto collection_id = bank.collection_id;
            const auto data = scratch.path / "measurements.dat";
            {
                std::ofstream output(data);
                output << "2990 12 1\n2995 14 2\n3000 16 3\n";
                output.close();
                REQUIRE_MESSAGE(output.good(),
                                "The deferred measurement file must be written in full");
            }
            if (variance == 81) {
                CHECK_THROWS_WITH_AS_MESSAGE(
                    edi::read_linked_file(bank, data.string()), doctest::Contains("domain"),
                    edi::IoError, "The arrived grid must refuse the phase's ratio above eight");
                CHECK_FALSE_MESSAGE(bank.data.has_value(),
                                    "A refused phase must leave the experiment awaiting data");
            } else {
                REQUIRE_NOTHROW_MESSAGE(edi::read_linked_file(bank, data.string()),
                                        "The arrived grid admits the phase's ratio of four");
                REQUIRE_MESSAGE(bank.data.has_value(),
                                "The admitted file publishes measured data");
                const auto& grid = bank.data->axis();
                const std::vector<double> expected{2990, 2995, 3000};
                CHECK_MESSAGE(std::vector<double>(grid.begin(), grid.end()) == expected,
                              "The admitted phase preserves the exact deferred observation grid");
                CHECK_MESSAGE(bank.linked_structures.back()->fixed_peak_profile.get() ==
                                  "broad_gauss_sigma_0=16",
                              "The admitted grid preserves the second phase's fixed variance");
            }
            CHECK_MESSAGE((bank.data_path == data_path && bank.collection_id == collection_id),
                          "Resolving the grid preserves its original source declaration");
        }
    };
    SUBCASE("Linked data awaiting relocation") {
        check_arrival("_data_source.path measurements.dat\n");
    }
    SUBCASE("Collection data awaiting a local copy") {
        check_arrival("_data_source.collection_id 'two-phase-profile'\n");
    }
}

TEST_CASE("One registered converter receives shared naming description and native round trip") {
    edi::register_project_importer({"Witness", {".witness"}, [](const std::string&, const edi::WarningSink&) {
                                       return stub_project();
                                   }});
    ImportDirectory dir("registered");
    const auto input = dir.path / "sample-name.WiTnEsS";
    std::ofstream(input) << "independent input";
    auto project = edi::load_project(input.string());
    CHECK_MESSAGE(project.metadata.name == "sample-name", "Every importer receives source-stem naming");
    CHECK_MESSAGE(project.metadata.description == "Imported from Witness: sample-name.WiTnEsS",
                  "Every importer receives a source-program description");
    CHECK_NOTHROW_MESSAGE(edi::check_import_roundtrip(project, (dir.path / "native").string()),
                          "Every registered importer can use the shared native round-trip check");
    const auto reopened = edi::load_project((dir.path / "native").string());
    CHECK_MESSAGE(reopened.structures[0]->cell.length_a.value.get() == doctest::Approx(5.123456),
                  "The round trip retains the independently supplied noninteger cell length");
    CHECK_MESSAGE(reopened.structures[0]->cell.length_a.free.get(),
                  "The round trip retains the converter's free flag");
}

TEST_CASE("Importer suffix detection ignores case and chooses the longest registered suffix") {
    const auto convert = [](const std::string&, const edi::WarningSink&) { return stub_project(); };
    edi::register_project_importer({"ShortSuffix", {".longtest"}, convert});
    edi::register_project_importer({"LongSuffix", {".PaRt.LoNgTeSt"}, convert});
    auto found = edi::project_importer_for("sample.PART.LONGTEST");
    REQUIRE_MESSAGE(found.has_value(), "Mixed-case input suffixes select a registered converter");
    CHECK_MESSAGE(found->program == "LongSuffix", "A compound suffix wins over an earlier short suffix");
    found = edi::project_importer_for("sample.LONGTEST");
    REQUIRE_MESSAGE(found.has_value(), "The shorter converter remains reachable");
    CHECK_MESSAGE(found->program == "ShortSuffix", "The plain suffix selects its own converter");
    CHECK_MESSAGE(!edi::project_importer_for("sample.longtest.extra"),
                  "Suffix matching never accepts a matching substring inside a different extension");
}

TEST_CASE("Registering an existing suffix is refused even with different case") {
    CHECK_THROWS_AS_MESSAGE(
        edi::register_project_importer({"Duplicate", {".PcR"}, [](const std::string&, const edi::WarningSink&) {
                                           return stub_project();
                                       }}),
        std::invalid_argument, "A new converter cannot take another program's suffix");
    CHECK_MESSAGE(edi::project_importer_for("sample.pcr")->program == "FullProf",
                  "A refused registration leaves the original converter selected");
}

TEST_CASE("An importer supplied description survives the shared post-conversion steps") {
    edi::register_project_importer({"Described", {".described"}, [](const std::string&, const edi::WarningSink&) {
                                       auto project = stub_project();
                                       project.metadata.description = "Source title";
                                       return project;
                                   }});
    const auto project = edi::import_project("sample.described");
    CHECK_MESSAGE(project.metadata.description == "Source title", "A converter's description is retained");
    CHECK_MESSAGE(project.metadata.name == "sample", "Source-stem naming also applies to described projects");
}

TEST_CASE("A converter losing a parameter spec is refused with its program and datablock") {
    edi::register_project_importer({"BrokenSpec", {".brokenspec"}, [](const std::string&, const edi::WarningSink&) {
                                       auto project = stub_project();
                                       project.structures[0]->cell.length_a.spec = nullptr;
                                       return project;
                                   }});
    try {
        edi::import_project("sample.brokenspec");
        FAIL_CHECK("An imported parameter without native metadata must be refused");
    } catch (const edi::IoError& error) {
        const std::string message = error.what();
        INFO(message);
        CHECK_MESSAGE(message.find("BrokenSpec") != std::string::npos,
                      "The missing-metadata refusal identifies the program");
        CHECK_MESSAGE(message.find("phase") != std::string::npos,
                      "The missing-metadata refusal identifies the datablock");
    }
}

TEST_CASE("An experiment parameter without its spec is refused with its program and datablock") {
    edi::register_project_importer({"BrokenInstrument", {".brokeninstrument"},
                                   [](const std::string&, const edi::WarningSink&) {
                                       auto project = stub_project();
                                       project.experiments[0]->instrument.calib_twotheta_offset->spec = nullptr;
                                       return project;
                                   }});
    try {
        edi::import_project("sample.brokeninstrument");
        FAIL_CHECK("An imported instrument parameter without native metadata must be refused");
    } catch (const edi::IoError& error) {
        const std::string message = error.what();
        CHECK_MESSAGE(message.find("BrokenInstrument") != std::string::npos,
                      "The missing-metadata refusal identifies the instrument converter");
        CHECK_MESSAGE(message.find("bank") != std::string::npos,
                      "The missing-metadata refusal identifies the experiment datablock");
    }
}

TEST_CASE("The shared round-trip checker detects parameter metadata loss") {
    ImportDirectory dir("roundtrip-fault");
    auto project = stub_project();
    project.metadata.name = "sample";
    project.structures[0]->cell.length_a.spec = nullptr;
    CHECK_THROWS_AS_MESSAGE(edi::check_import_roundtrip(project, (dir.path / "native").string()), edi::IoError,
                            "The round-trip check must detect metadata reconstructed only after saving");
}
