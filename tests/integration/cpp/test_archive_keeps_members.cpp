// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

#include "edi/io.hpp"
#include "edi/project_archive.hpp"

namespace fs = std::filesystem;

namespace {
constexpr std::string_view frame = "experiments/scan/0.xy";
constexpr std::string_view next_frame = "experiments/scan/1.xy";

std::string bytes_at(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    REQUIRE(input.is_open());
    return {std::istreambuf_iterator<char>(input), {}};
}

struct Archive {
    fs::path root = edi::fresh_archive_directory("lost-members-test");
    fs::path authored = root / "authored";
    fs::path source;
    fs::path destination = root / "saved";
    std::string first_bytes;
    std::string second_bytes;

    explicit Archive(const char* name) : source(root / name) {
        const auto fixture = fs::path(__FILE__).parent_path() / "../../fixtures/excluded_display/cw-scan";
        fs::copy(fixture, authored, fs::copy_options::recursive);
        first_bytes = bytes_at(authored / frame);
        second_bytes = bytes_at(authored / next_frame);
        // Alter one intensity so that interchanging the two members is observable.
        const std::string intensity = "\n10 100 2\n";
        const auto point = second_bytes.find(intensity);
        REQUIRE(point != std::string::npos);
        second_bytes.replace(point, intensity.size(), "\n10 319 2\n");
        auto second = std::ofstream(authored / next_frame, std::ios::binary);
        second << second_bytes;
        second.close();
        REQUIRE(second.good());
        edi::write_project_archive(authored.string(), source.string());
    }
    Archive(const Archive&) = delete;
    Archive& operator=(const Archive&) = delete;
    ~Archive() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }

    edi::Project open() const {
        auto opened = edi::load_project(source.string());
        REQUIRE_FALSE(opened.scan_data_root.empty());
        REQUIRE_MESSAGE(bytes_at(fs::path(opened.scan_data_root) / frame) == first_bytes, "The first frame opens byte for byte");
        REQUIRE_MESSAGE(bytes_at(fs::path(opened.scan_data_root) / next_frame) == second_bytes, "The second frame opens byte for byte");
        return opened;
    }
};
}  // namespace

TEST_CASE("Saving a reopened archive copies its still-present measured members") {
    for (const char* format : {"source.zip", "source.h5"}) {
        CAPTURE(std::string(format));
        const Archive archive(format);
        const auto opened = archive.open();
        edi::save_project(opened, archive.destination.string());

        CHECK_MESSAGE(bytes_at(archive.destination / frame) == archive.first_bytes,
                      "The complete first measured member is copied");
        CHECK_MESSAGE(bytes_at(archive.destination / next_frame) == archive.second_bytes,
                      "The complete second measured member is copied");
    }
}

TEST_CASE("Saving a reopened archive preserves measured members lost from its temporary folder") {
    for (const char* format : {"source.zip", "source.h5"}) {
        for (const bool whole_folder : {false, true}) {
            CAPTURE(std::string(format));
            CAPTURE(whole_folder);
            const Archive archive(format);
            const auto opened = archive.open();
            const auto source_bytes = bytes_at(archive.source);
            const fs::path working(opened.scan_data_root);
            if (whole_folder) {
                REQUIRE(fs::remove_all(working) > 0);
                REQUIRE_FALSE(fs::exists(working));
            } else {
                REQUIRE(fs::remove(working / frame));
                REQUIRE(bytes_at(working / next_frame) == archive.second_bytes);
            }

            CHECK_NOTHROW_MESSAGE(
                edi::save_project(opened, archive.destination.string()),
                "Cleanup of temporary data must not prevent saving from the intact archive");

            CHECK(bytes_at(archive.source) == source_bytes);
            const bool recovered_first = fs::is_regular_file(archive.destination / frame);
            const bool recovered_second = fs::is_regular_file(archive.destination / next_frame);
            CHECK_MESSAGE(recovered_first, "The saved project must contain " << frame);
            CHECK_MESSAGE(recovered_second, "The saved project must contain " << next_frame);
            if (recovered_first) CHECK(bytes_at(archive.destination / frame) == archive.first_bytes);
            if (recovered_second) CHECK(bytes_at(archive.destination / next_frame) == archive.second_bytes);
        }
    }
}

TEST_CASE("Saving a reopened archive refuses a lost member that the archive can no longer supply") {
    for (const char* format : {"source.zip", "source.h5"}) {
        CAPTURE(std::string(format));
        const Archive archive(format);
        const auto opened = archive.open();
        REQUIRE(fs::remove(fs::path(opened.scan_data_root) / frame));

        // Another program puts a valid archive at the old name without the required scan point.
        const fs::path replacement = archive.root / "replacement";
        fs::copy(archive.authored, replacement, fs::copy_options::recursive);
        REQUIRE(fs::remove(replacement / frame));
        edi::write_project_archive(replacement.string(), archive.source.string());
        const auto before = bytes_at(archive.source);

        std::string note;
        try {
            edi::save_project(opened, archive.destination.string());
        } catch (const edi::IoError& refusal) {
            note = refusal.what();
        }

        CHECK_MESSAGE(note.find(frame) != std::string::npos, "The refusal must name " << frame);
        CHECK(note.find('\n') == std::string::npos);
        CHECK_FALSE(fs::exists(archive.destination));
        CHECK(bytes_at(archive.source) == before);
    }
}
