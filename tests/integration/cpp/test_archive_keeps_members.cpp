// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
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

struct TestWork {
    const std::string previous = old_work_dir();
    const fs::path root = fs::temp_directory_path() /
                          ("edi-lost-members-" + std::to_string(std::random_device{}()));

    TestWork() {
        REQUIRE_MESSAGE(fs::create_directory(root), "The case owns a new private working base");
        if (set_work_dir((root / "work").string()) != 0) {
            fs::remove(root);
            FAIL("The case must isolate archive working files");
        }
    }

    TestWork(const TestWork&) = delete;
    TestWork& operator=(const TestWork&) = delete;
    ~TestWork() {
        set_work_dir(previous);
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }

    static std::string old_work_dir() {
        const char* value = std::getenv("EDI_WORK_DIR");
        return value ? value : "";
    }

    static int set_work_dir(const std::string& value) {
#ifdef _WIN32
        return _putenv_s("EDI_WORK_DIR", value.c_str());
#else
        return value.empty() ? unsetenv("EDI_WORK_DIR") : setenv("EDI_WORK_DIR", value.c_str(), 1);
#endif
    }
};

struct Archive {
    TestWork work;
    const fs::path& root = work.root;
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

TEST_CASE("A reopened archive cannot fit a shorter scan after losing a later point") {
    for (const char* format : {"source.zip", "source.h5"}) {
        CAPTURE(std::string(format));
        const Archive archive(format);
        auto opened = archive.open();
        const fs::path working(opened.scan_data_root);
        opened.path = working.string();
        opened.scan_data_root.clear();
        opened.archive = archive.source.string();
        opened.experiments.front()->linked_structures.front()->scale.free = true;
        REQUIRE_MESSAGE(fs::remove(working / next_frame), "The later measured member is removed");
        REQUIRE_MESSAGE(fs::is_regular_file(working / frame), "The first point remains fit-ready");

        // A whole foreign archive occupies the old name and has the missing member's name.
        const fs::path rival = archive.root / "replacement";
        fs::copy(archive.authored, rival, fs::copy_options::recursive);
        fs::copy_file(rival / frame, rival / next_frame, fs::copy_options::overwrite_existing);
        REQUIRE_MESSAGE(archive.first_bytes != archive.second_bytes, "The two authored observations differ");
        REQUIRE_MESSAGE(bytes_at(rival / next_frame) == archive.first_bytes,
                        "The foreign archive holds the other observation under the missing point's name");
        edi::write_project_archive(rival.string(), archive.source.string());
        const auto foreign = bytes_at(archive.source);

        std::string note;
        try {
            opened.fit_sequential();
        } catch (const std::exception& refusal) {
            note = refusal.what();
        }

        CHECK_MESSAGE(note.find("1.xy") != std::string::npos, "Fit refusal names the later absent point");
        CHECK_FALSE_MESSAGE(fs::exists(working / "analysis/results.csv"),
                            "Fitting cannot publish a shorter result series");
        CHECK_MESSAGE(bytes_at(archive.source) == foreign, "The competing archive stays byte for byte");
    }
}
