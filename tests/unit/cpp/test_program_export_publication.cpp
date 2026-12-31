// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <stdexcept>
#include <string>
#include <system_error>

#include "edi/model.hpp"
#include "program_export.hpp"

namespace {
namespace fs = std::filesystem;

struct ExportDirectory {
    const fs::path path =
        fs::temp_directory_path() / ("edi-export-publication-" + std::to_string(std::random_device{}()));

    ExportDirectory() {
        REQUIRE_MESSAGE(fs::create_directory(path), "The publication test owns a fresh workspace");
    }

    ~ExportDirectory() {
        std::error_code error;
        fs::remove_all(path, error);
    }
};

void write_file(const fs::path& path, const char* text) {
    std::ofstream out(path, std::ios::binary);
    out << text;
    out.close();
    REQUIRE_MESSAGE(out.good(), "The fixture writes its intended file bytes");
}

std::string read_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
}  // namespace

TEST_CASE("Project export refuses unlisted files before publication") {
    const ExportDirectory workspace;
    const edi::Project project;
    const auto sentinel = workspace.path / "keep.txt";
    const auto existing = workspace.path / "existing";
    const auto destination = workspace.path / "copy";
    REQUIRE_MESSAGE(fs::create_directory(existing), "The fixture has a neighboring project folder");
    write_file(sentinel, "outside the private folder\n");
    write_file(existing / "keep.bin", "existing project bytes\n");

    const auto write_listed = [](const fs::path& output) {
        write_file(output / "project.inp", "main job\n");
        write_file(output / "bank.XYE", "pattern data\n");
        write_file(output / "export_notes.txt", "export notes\n");
        write_file(output / "fit_results.txt", "fit results\n");
    };

    for (const char* unlisted : {"unexpected.bin", "unexpected.txt"}) {
        SUBCASE(unlisted) {
            fs::path staged_output;
            const auto writer = [&](const fs::path& output) {
                staged_output = output;
                CHECK_MESSAGE(!fs::exists(destination), "The final path is absent while the fixture writer runs");
                CHECK_MESSAGE(output != destination, "The writer receives a private output folder");
                write_listed(output);
                write_file(output / unlisted, "unexpected export file\n");
            };
            const auto rejection = std::string(unlisted) + " is not listed";
            CHECK_THROWS_WITH_AS_MESSAGE(
                edi::program_export::publish(project, "topas", destination.string(), "project.inp", writer),
                doctest::Contains(rejection.c_str()), std::logic_error,
                "The shared publisher refuses and names the unlisted file");
            REQUIRE_MESSAGE(!staged_output.empty(), "The offending file came from the invoked writer");
            CHECK_MESSAGE(!fs::exists(destination), "A refused export leaves the destination absent");
            CHECK_MESSAGE(!fs::exists(staged_output), "Refusal removes the private output directory");
            CHECK_MESSAGE(!fs::exists(staged_output.parent_path()), "Refusal removes the enclosing staging directory");
            CHECK_MESSAGE(read_file(sentinel) == "outside the private folder\n",
                          "Refusal preserves the neighboring file bytes");
            CHECK_MESSAGE(read_file(existing / "keep.bin") == "existing project bytes\n",
                          "Refusal preserves files in the neighboring project");
        }
    }

    SUBCASE("listed files and named sidecars") {
        const auto main =
            edi::program_export::publish(project, "topas", destination.string(), "project.inp", write_listed);
        CHECK_MESSAGE(fs::path(main) == destination / "project.inp", "A valid export returns its published job");
        CHECK_MESSAGE(read_file(main) == "main job\n", "The listed job is published with its bytes");
        CHECK_MESSAGE(read_file(destination / "bank.XYE") == "pattern data\n",
                      "A listed extension is accepted in uppercase");
        CHECK_MESSAGE(read_file(destination / "export_notes.txt") == "export notes\n",
                      "The documented notes sidecar is published");
        CHECK_MESSAGE(read_file(destination / "fit_results.txt") == "fit results\n",
                      "The documented fit results sidecar is published");
    }
}
