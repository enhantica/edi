#include <doctest/doctest.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "edi/data_load.hpp"
#include "edi/edit.hpp"
#include "edi/io.hpp"
#include "edi/model.hpp"
#include "edi/project_import.hpp"
#include "edi/scan.hpp"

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
const std::string tof_bank_text = R"(data_bank
_edi.schema_version 6
_experiment_type.sample_form powder
_experiment_type.radiation_probe neutron
_experiment_type.scattering_type bragg
_experiment_type.beam_mode time-of-flight
_instrument.setup_twotheta_bank 60
_instrument.calib_d_to_tof_offset 0
_instrument.calib_d_to_tof_linear 1000
_instrument.calib_d_to_tof_quadratic 0
_instrument.calib_d_to_tof_reciprocal 0
_peak_profile.function tof_ikeda_carpenter
_peak_profile.cutoff_widths 8
_instrument_profile.rise_alpha_0 1
_instrument_profile.rise_alpha_1 0
_instrument_profile.decay_beta_0 10
_instrument_profile.storage_kappa 3
_instrument_profile.broad_gauss_sigma_0 1
_instrument_profile.broad_gauss_sigma_1 0
_instrument_profile.broad_gauss_sigma_2 0
_instrument_profile.broad_lorentz_gamma_0 1
_instrument_profile.broad_lorentz_gamma_1 0
_instrument_profile.broad_lorentz_gamma_2 0
loop_
_microstructure.structure_id
_microstructure.size_model
_microstructure.strain_model
_microstructure.size_gauss
_microstructure.strain_gauss
_microstructure.size_lorentz
_microstructure.strain_lorentz
phase none none 0 0 0 0
loop_
_linked_structure.structure_id
_linked_structure.scale
_linked_structure.fixed_peak_profile
phase 1 .
second 1 )";
}  // namespace

TEST_CASE("Deferred TOF data checks the fixed phase width before publishing observations") {
    const auto check_arrival = [&](const std::string& declaration) {
        // At fast time 1 us, the fixed variances of 16 and 81 give sigma/tau of 4 and 9.
        for (const int variance : {16, 81}) {
            CAPTURE(variance);
            ImportDirectory scratch("deferred-width");
            auto bank = edi::experiment_from_edi_text(
                tof_bank_text + "\"broad_gauss_sigma_0=" + std::to_string(variance) + "\"\n" +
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
                std::ofstream output(data, std::ios::binary);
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
        // The collection declaration names the SHA-256 of the three authored LF-terminated rows.
        check_arrival(
            "_data_source.collection_id 'two-phase-profile'\n"
            "_data_source.digest "
            "75ece4923192050e870c673a065c552cb8a9c2ba1ec3f0b83b46b10115743133\n");
    }
}

TEST_CASE("Incoming TOF grids check the second phase before publishing observations") {
    ImportDirectory scratch("incoming-width");
    const std::filesystem::path scan_directory = scratch.path / "scans";
    REQUIRE_MESSAGE(std::filesystem::create_directory(scan_directory),
                    "The paired grids need an empty scan folder");
    const auto write_grid = [&](const std::string& file, const std::vector<double>& axis) {
        std::ofstream output(scan_directory / file);
        for (const double tof : axis) output << tof << " 12 1\n";
        output.close();
        REQUIRE_MESSAGE(output.good(),
                        "The observation file must contain the complete authored grid");
    };
    const std::vector<double> original{3490, 3495, 3500};
    const std::vector<double> admitted{2990, 2995, 3000};
    const std::vector<double> rejected{990, 995, 1000};
    write_grid("point-0.dat", original);
    write_grid("point-1.dat", admitted);
    write_grid("point-2.dat", rejected);
    const std::string override = "broad_gauss_sigma_0=400 rise_alpha_1=1";
    // At 60 degrees, lambda = d = TOF/1000. ADR-0145 gives 20/(1+d), about 5 and 10
    // on the incoming grids. The shared profile alone is in domain on both.
    edi::Project project;
    project.path = scratch.path.string();
    const edi::Project source = stub_project();
    edi::Structure second(*source.structures.front());
    second.name = "second";
    project.structures.assign({std::make_shared<edi::Structure>(*source.structures.front()),
                               std::make_shared<edi::Structure>(std::move(second))});
    auto bank = edi::experiment_from_edi_text(tof_bank_text + "\"" + override + "\"\n");
    edi::read_linked_file(bank, (scan_directory / "point-0.dat").string());
    project.experiments.assign({std::make_shared<edi::BraggPdExperiment>(std::move(bank))});
    project.adopt_experiments();
    const auto check_bank = [&](const edi::BraggPdExperiment& experiment,
                                const std::vector<double>& expected) {
        REQUIRE_MESSAGE(experiment.data.has_value(),
                        "The admitted experiment holds measured observations");
        const auto axis = experiment.data->axis();
        CHECK_MESSAGE(std::vector<double>(axis.begin(), axis.end()) == expected,
                      "The experiment publishes exactly the admitted grid");
        REQUIRE_MESSAGE(experiment.linked_structures.size() == 2,
                        "Both phases survive grid installation");
        CHECK_MESSAGE(experiment.linked_structures.back()->fixed_peak_profile.get() == override,
                      "The second phase keeps its authored fast time and Gaussian variance");
    };
    const auto point = [&](const std::string& file) {
        return edi::read_scan_dataset(scan_directory.string(), file,
                                      edi::BeamModeEnum::TIME_OF_FLIGHT);
    };
    const auto width_refusal =
        doctest::Contains("phase 'second': Ikeda-Carpenter Gaussian width over fast time");
    edi::DataLoadOptions options;
    options.excluded_regions = false;
    options.background = false;
    options.scale = false;
    SUBCASE("Load data from a plain or captured file") {
        for (const bool captured : {false, true}) {
            CAPTURE(captured);
            edi::Project live(project);
            const auto load = [&](const std::string& file) {
                const auto reader = (scan_directory / file).string();
                auto read =
                    captured
                        ? edi::experiment_with_plain_data(live.experiment(), reader, file, false)
                        : edi::experiment_with_plain_data(live.experiment(), reader, false);
                edi::Project next(live);
                next.experiments.replace_at(
                    0, std::make_shared<edi::BraggPdExperiment>(std::move(read.experiment)));
                next.adopt_experiments();
                edi::apply_load_options(next, 0, options);
                edi::Edit::replace_project(live, std::move(next), {0})();
            };
            REQUIRE_NOTHROW_MESSAGE(load("point-1.dat"),
                                    "Load data admits a grid with sigma/tau near five");
            check_bank(live.experiment(), admitted);
            CHECK_THROWS_WITH_MESSAGE(load("point-2.dat"), width_refusal,
                                      "Load data refuses a grid with sigma/tau near ten");
            check_bank(live.experiment(), admitted);
        }
    }
    SUBCASE("Read the first observations of a new joint series") {
        const auto create = [&](edi::Project& live, const std::string& first) {
            edi::Project next(live);
            const auto names = edi::declare_series_of_joint_fits(
                next, next.experiment().name, "scans", {{"point-*.dat", {first}}}, "series");
            REQUIRE_MESSAGE(names.size() == 1, "The series declares one bank for its file group");
            auto read = edi::experiment_with_plain_data(next.experiment(),
                                                        (scan_directory / first).string(), false);
            next.experiments.replace_at(
                0, std::make_shared<edi::BraggPdExperiment>(std::move(read.experiment)));
            next.adopt_experiments();
            edi::apply_load_options(next, 0, options);
            edi::Edit::replace_project(live, std::move(next))();
        };
        edi::Project accepted(project);
        REQUIRE_NOTHROW_MESSAGE(create(accepted, "point-1.dat"),
                                "A new series admits first observations with sigma/tau near five");
        check_bank(accepted.experiment(), admitted);
        CHECK_MESSAGE(accepted.experiment_sets.size() == 1,
                      "The admitted series publishes its experiment set");
        CHECK_THROWS_WITH_MESSAGE(
            create(project, "point-2.dat"), width_refusal,
            "A new series refuses first observations with sigma/tau near ten");
        check_bank(project.experiment(), original);
        CHECK_MESSAGE(project.experiment_sets.empty(),
                      "Refusal leaves the live project without a series");
    }
    SUBCASE("Select a scan template file") {
        project.sequential_fit.data_dir = "scans";
        project.sequential_fit.file_pattern = "point-*.dat";
        project.sequential_fit.template_file = "point-0.dat";
        REQUIRE_NOTHROW_MESSAGE(edi::set_scan_template_file(project, "point-1.dat"),
                                "The scan template admits a grid with sigma/tau near five");
        check_bank(project.experiment(), admitted);
        CHECK_MESSAGE(project.sequential_fit.template_file == "point-1.dat",
                      "The admitted template file is selected");
        CHECK_THROWS_WITH_MESSAGE(edi::set_scan_template_file(project, "point-2.dat"),
                                  width_refusal,
                                  "The scan template refuses a grid with sigma/tau near ten");
        check_bank(project.experiment(), admitted);
        CHECK_MESSAGE(project.sequential_fit.template_file == "point-1.dat",
                      "Refusal preserves the template file");
    }
    SUBCASE("Show a scan point") {
        REQUIRE_NOTHROW_MESSAGE(
            edi::Edit::scan_view(project, project.experiment(), {}, point("point-1.dat"))(),
            "The scan view admits a point with sigma/tau near five");
        check_bank(project.experiment(), admitted);

        const auto structure = project.structures.front();
        const auto& geometry = structure->current_geometry();
        REQUIRE_MESSAGE((geometry.expanded_atom_sites.size() > 0 && structure->geometry_current()),
                        "The shown structure starts with a populated current geometry");
        const auto geometry_source = structure->geometry_source;

        const auto write_ids = [&] {
            std::vector<std::pair<std::string, std::uint64_t>> identities;
            for (const auto& slot : edi::named_slots(project)) {
                identities.emplace_back(slot.unique_name, slot.parameter->value.written());
            }
            return identities;
        };
        const auto before = write_ids();
        // A dataset with no saved results still projects the template's parameters.
        std::vector<edi::Edit::ScanValue> projection;
        bool projects_cell = false;
        for (const auto& slot : edi::named_slots(project)) {
            const auto& parameter = *slot.parameter;
            projection.push_back({slot.unique_name, parameter.value.get(),
                                  parameter.uncertainty.get(), std::nullopt});
            projects_cell |= slot.parameter == &structure->cell.length_a;
        }
        REQUIRE_MESSAGE(projects_cell, "The dataset projects the held structure's cell length");
        CHECK_THROWS_WITH_MESSAGE(
            edi::Edit::scan_view(project, project.experiment(), std::move(projection),
                                 point("point-2.dat"))(),
            width_refusal, "The scan view refuses a projected point with sigma/tau near ten");
        check_bank(project.experiment(), admitted);
        CHECK_MESSAGE(write_ids() == before,
                      "A refused scan projection keeps every held parameter's write identity");
        CHECK_MESSAGE(
            (structure->geometry_current() && structure->geometry_source == geometry_source),
            "A refused scan projection leaves the same computed geometry current");
    }
    SUBCASE("Promote an admitted shown point to the template") {
        project.sequential_fit.data_dir = "scans";
        project.sequential_fit.file_pattern = "point-*.dat";
        project.sequential_fit.template_file = "point-0.dat";
        const auto promote = [&](const std::string& file) {
            edi::Project shown(project);
            edi::Edit::scan_view(shown, shown.experiment(), {}, point(file))();
            shown.sequential_fit.template_file = file;
            edi::Edit::replace_project(project, std::move(shown))();
        };
        CHECK_THROWS_WITH_MESSAGE(
            promote("point-2.dat"), width_refusal,
            "An out-of-domain point cannot be displayed for template promotion");
        check_bank(project.experiment(), original);
        CHECK_MESSAGE(project.sequential_fit.template_file == "point-0.dat",
                      "Refusal keeps the original template");
        REQUIRE_NOTHROW_MESSAGE(promote("point-1.dat"),
                                "An admitted point can become the template as shown");
        check_bank(project.experiment(), admitted);
        CHECK_MESSAGE(project.sequential_fit.template_file == "point-1.dat",
                      "Promotion selects the admitted file");
    }
    SUBCASE("Show all banks of a joint series point") {
        edi::BraggPdExperiment other(project.experiment());
        other.name = "other";
        project.experiments.push_back(std::move(other));
        project.adopt_experiments();
        const auto show = [&](const std::string& first, const std::string& second) {
            edi::Edit::series_view(project, {}, {point(first), point(second)})();
        };
        REQUIRE_NOTHROW_MESSAGE(show("point-1.dat", "point-1.dat"),
                                "The series view admits both in-domain banks");
        check_bank(*project.experiments[0], admitted);
        check_bank(*project.experiments[1], admitted);
        CHECK_THROWS_WITH_MESSAGE(
            show("point-0.dat", "point-2.dat"), width_refusal,
            "The series view refuses both replacements when the second bank is out of domain");
        check_bank(*project.experiments[0], admitted);
        check_bank(*project.experiments[1], admitted);
    }
}

TEST_CASE("A deferred NeXus bank admits its converted TOF grid under the supplied calibration") {
    const auto path = (std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() /
                       "fixtures/online_links/tof_d_without_calibration.h5")
                          .string();
    auto bank = edi::experiment_from_edi_text(tof_bank_text +
                                              "\"broad_gauss_sigma_0=400 rise_alpha_1=1\"\n");
    bank.instrument.calib_d_to_tof_linear.value = 0.0;
    bank.instrument.calib_d_to_tof_linear.placeholder = true;
    auto kind = edi::data_kind(bank);
    kind.defer_axis = true;
    REQUIRE_FALSE_MESSAGE(kind.known.d_to_tof_linear.has_value(),
                          "The NeXus reader starts without a known TOF calibration");
    auto loaded = edi::experiment_with_read(bank, edi::read_data_file(kind, path, path), false);
    REQUIRE_MESSAGE(loaded.experiment.pending_axis == "d",
                    "The NeXus d coordinates wait for the Load data calibration answers");
    REQUIRE_MESSAGE(loaded.experiment.data.has_value(),
                    "The deferred bank stages the observed pattern before converting its axis");
    const auto raw = loaded.experiment.data->axis();
    REQUIRE_MESSAGE(
        (std::vector<double>(raw.begin(), raw.end()) == std::vector<double>{2, 2.5, 3}),
        "The deferred bank holds the authored axis in angstroms");

    edi::Project admitted;
    admitted.experiments.assign(
        {std::make_shared<edi::BraggPdExperiment>(std::move(loaded.experiment))});
    admitted.adopt_experiments();
    edi::Project rejected(admitted);
    rejected.experiment().linked_structures.back()->fixed_peak_profile =
        "broad_gauss_sigma_0=625 rise_alpha_1=1";
    edi::DataLoadOptions options;
    options.essentials = {{"instrument.calib_d_to_tof_offset", 10},
                          {"instrument.calib_d_to_tof_linear", 1000},
                          {"instrument.calib_d_to_tof_quadratic", 0}};
    options.excluded_regions = false;
    options.background = false;
    options.scale = false;

    // At 60 degrees, lambda = d. The second phase has tau = 1 + d, so at d = 2
    // the two Gaussian variances give sigma/tau = 20/3 (inside) and 25/3 (outside).
    REQUIRE_NOTHROW_MESSAGE(edi::apply_load_options(admitted, 0, options),
                            "Load data admits the in-domain bank after converting d to TOF");
    REQUIRE_MESSAGE(
        (admitted.experiment().data.has_value() && admitted.experiment().pending_axis.empty()),
        "The admitted bank holds observations with no pending axis conversion");
    const auto time = admitted.experiment().data->axis();
    CHECK_MESSAGE(
        (std::vector<double>(time.begin(), time.end()) == std::vector<double>{2010, 2510, 3010}),
        "The admitted axis is Zero plus Dtt1 times each authored d");
    CHECK_THROWS_WITH_AS_MESSAGE(
        edi::apply_load_options(rejected, 0, options),
        doctest::Contains("phase 'second': Ikeda-Carpenter Gaussian width over fast time"),
        edi::IoError, "Load data checks the out-of-domain phase over the converted TOF grid");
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
