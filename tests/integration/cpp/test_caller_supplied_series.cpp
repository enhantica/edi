// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#include "crysta/analysis.hpp"
#include "crysta/model.hpp"
#include "edi/pattern_export.hpp"

namespace {
namespace fs = std::filesystem;

struct ScratchProjects {
    const fs::path directory =
        fs::temp_directory_path() / ("edi-caller-series-" + std::to_string(std::random_device{}()));

    ScratchProjects() {
        if (!fs::create_directory(directory)) throw std::runtime_error("series fixture already exists");
    }

    ~ScratchProjects() {
        std::error_code error;
        fs::remove_all(directory, error);
    }
};

std::string read_text(const fs::path& path) {
    std::ifstream input(path);
    REQUIRE_MESSAGE(input.good(), "The series fixture or its fit output can be read: " << path.string());
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

template <typename Source>
void check_caller_series() {
    if constexpr (requires(Source& input) { input.series; input.ready; }) {
        const ScratchProjects scratch;
        const auto fixture = fs::path(__FILE__).parent_path().parent_path().parent_path() /
                             "fixtures" / "analysis_filters" / "project";
        const auto folder = scratch.directory / "folder";
        const auto caller = scratch.directory / "caller";
        const std::vector<std::string> banks{"bank1", "bank2", "bank3", "bank4", "bank5"};
        const std::vector<std::string> points{"p001", "p002", "p003"};
        for (const auto& root : {folder, caller}) {
            fs::create_directories(root / "experiments");
            fs::create_directories(root / "analysis");
            fs::create_directories(root / "data");
            fs::copy_file(fixture / "project.edi", root / "project.edi");
            fs::copy(fixture / "structures", root / "structures", fs::copy_options::recursive);
            std::ofstream analysis(root / "analysis" / "analysis.edi");
            analysis << "_edi.schema_version 3\n_fitting_mode.type sequential\n"
                        "_sequential_fit.data_dir data\n\nloop_\n"
                        "_sequential_fit_experiment.experiment_id\n"
                        "_sequential_fit_experiment.file_pattern\n";
            for (const auto& bank : banks) {
                std::string experiment = read_text(fixture / "experiments" / "east.edi");
                experiment.replace(0, std::string("data_east").size(), "data_" + bank);
                std::ofstream(root / "experiments" / (bank + ".edi")) << experiment;
                analysis << bank << " '*_" << bank << ".xye'\n";
            }
        }

        std::vector<std::string> expected_reads;
        for (std::size_t p = 0; p < points.size(); ++p) {
            for (std::size_t b = 0; b < banks.size(); ++b) {
                const auto name = points[p] + "_" + banks[b] + ".xye";
                std::ofstream input(folder / "data" / name);
                for (int angle = 40; angle <= 70; angle += 2)
                    input << angle << ' ' << (angle + 3 * p + 7 * b) << " 1\n";
                expected_reads.push_back(name);
            }
        }
        auto reference = crysta::load_project(folder.string());
        const auto listed = crysta::sequential_scan_points(reference);
        REQUIRE_MESSAGE(listed.points.size() == points.size(), "The folder oracle contains all authored complete points");
        REQUIRE_MESSAGE(listed.experiments == banks, "The folder oracle contains the five authored banks in project order");
        (void)crysta::fit_project(reference);

        auto deferred = crysta::load_project(caller.string());
        auto source = std::make_shared<Source>();
        auto listing = std::make_shared<crysta::SequentialScanPoints>(listed);
        listing->directory = (caller / "data").string();
        source->series = listing;
        std::vector<std::string> read_points;
        std::vector<std::string> read_banks;
        std::string requested;
        source->ready = [&](const std::string& key) {
            REQUIRE_MESSAGE(std::find(points.begin(), points.end(), key) != points.end(),
                            "The SDK requests only a point listed by the caller");
            read_points.push_back(key);
            requested += key + ' ';
            for (const auto& bank : banks) {
                const auto name = key + "_" + bank + ".xye";
                if (fs::exists(caller / "data" / name)) continue;
                const auto original = folder / "data" / name;
                const auto supplied = caller / "data" / name;
                fs::copy_file(original, supplied);
                fs::last_write_time(supplied, fs::last_write_time(original));
                read_banks.push_back(name);
            }
        };
        deferred.scan_points = source;
        (void)crysta::fit_project(deferred);
        CHECK_MESSAGE(read_points == points, "Each point is requested exactly once in fit order: " << requested);
        CHECK_MESSAGE(read_banks == expected_reads, "The caller serves each of the five banks once for each fit point");
        for (const auto* csv : {"results.csv", "results_experiments.csv"}) {
            const auto expected = read_text(folder / "analysis" / csv);
            for (const auto& key : points)
                REQUIRE_MESSAGE(expected.find(key) != std::string::npos, "The folder fit records every point in its output");
            CHECK_MESSAGE(read_text(caller / "analysis" / csv) == expected,
                          "Caller-supplied banks give the same fitted parameters and outcomes as the folder");
        }
    } else {
        FAIL_CHECK("The pinned Crysta SDK must ask a caller to supply each joint-fit point on demand");
    }
}
}  // namespace

TEST_CASE("Sequential joint fits consume the caller's five banks per point") {
    check_caller_series<crysta::ScanPoints>();
}

TEST_CASE("Automatic scan publication uses the recorded physical outcome of its point") {
    const ScratchProjects scratch;
    const auto input = scratch.directory / "data";
    fs::create_directory(input);
    for (const auto* name : {"first.xye", "second.xye"}) {
        std::ofstream(input / name) << "41 5 1\n42 9 1\n";
    }

    edi::Project scan;
    scan.path = scratch.directory.string();
    scan.fitting_mode = "sequential";
    scan.sequential_fit.data_dir = "data";
    scan.sequential_fit.file_pattern = "*.xye";
    auto experiment = std::make_shared<edi::BraggPdExperiment>();
    experiment->name = "bank";
    scan.experiments.push_back(experiment);

    const auto folder = scratch.directory / "analysis" / "patterns";
    const auto first = folder / "first.csv";
    const auto second = folder / "second.csv";
    edi::PatternSource curve;
    curve.x = std::make_shared<const std::vector<double>>(std::initializer_list<double>{41, 42});
    curve.calc = {std::make_shared<const std::vector<double>>(std::initializer_list<double>{5, 9}),
                  false};
    edi::FittedPatternFiles earlier(scan, scan.path, true);
    REQUIRE_MESSAGE(earlier.starting("first.xye").empty(), "The first point can begin");
    earlier.fitted({curve});
    CHECK_FALSE_MESSAGE(fs::exists(first), "A captured curve waits for the outcome of its own row");
    earlier.ended("first.xye", false);
    REQUIRE_MESSAGE(earlier.starting("second.xye").empty(), "The second point can begin");
    earlier.fitted({curve});
    earlier.ended("second.xye", false);
    REQUIRE_MESSAGE(fs::exists(first), "The physical control publishes the first positive curve");
    REQUIRE_MESSAGE(fs::exists(second), "The physical control publishes the second positive curve");
    const auto unchanged = read_text(second);
    REQUIRE_MESSAGE(unchanged.find("intensity_calc") != std::string::npos,
                    "The earlier output really contains calculated intensities");
    const auto unrelated = scratch.directory / "first.csv";
    std::ofstream(unrelated) << "Other output\n";

    const auto hand_written = folder / "hand-written.csv";
    std::ofstream(hand_written) << "User curve\n";
    edi::FittedPatternFiles refit(scan, scan.path, true);
    REQUIRE_MESSAGE(refit.starting("first.xye").empty(), "The writer can retire the earlier first curve");
    CHECK_FALSE_MESSAGE(fs::exists(first), "Retirement removes the old CSV before the refit starts");
    refit.fitted({curve});
    refit.ended("first.xye", true);
    CHECK_FALSE_MESSAGE(fs::exists(first),
                        "A nonphysical outcome leaves no CSV even for a positive captured curve");
    const std::string problem = refit.problem();
    CHECK_MESSAGE(problem.find("first.xye") != std::string::npos,
                  "The automatic writer identifies the refused point");
    CHECK_MESSAGE(problem.find("not physical") != std::string::npos,
                  "The automatic writer gives the physical reason for refusal");
    CHECK_MESSAGE(read_text(second) == unchanged,
                  "The nonphysical outcome preserves the preceding result for the other point");
    CHECK_MESSAGE(read_text(unrelated) == "Other output\n",
                  "A same-name output outside the managed patterns folder stays intact");
    CHECK_MESSAGE(read_text(hand_written) == "User curve\n",
                  "Files the app did not name survive inside the pattern folder");

    edi::FittedPatternFiles disabled(scan, scan.path, false);
    REQUIRE_MESSAGE(disabled.starting("second.xye").empty(), "The second point can refit with saving off");
    CHECK_FALSE_MESSAGE(fs::exists(second), "A refit removes its old CSV even with saving off");
    disabled.ended("second.xye", false);
    CHECK_FALSE_MESSAGE(fs::exists(second), "A physical refit with saving off leaves the CSV absent");
}
