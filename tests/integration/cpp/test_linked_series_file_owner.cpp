// SPDX-License-Identifier: BSD-3-Clause
// A linked series of joint fits whose file patterns overlap, as run1.xye and run1_hr.xye do under
// run*.xye and run*_hr.xye. Which file belongs to which experiment is written by hand below, and
// the same series kept in the project is the reference for the fit.
#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <regex>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "edi/io.hpp"
#include "edi/linked_data.hpp"
#include "edi/model.hpp"
#include "edi/online_fetch.hpp"
#include "edi/online_link.hpp"
#include "edi/scan.hpp"

namespace {
namespace fs = std::filesystem;
namespace online = edi::online;

using Names = std::vector<std::string>;
using Patterns = std::vector<std::pair<std::string, std::string>>;  // experiment, file pattern
using Files = std::map<std::string, std::string>;

const std::string address = "https://data.example.org/runs/";

// The temporary folder of one case, with a data cache of its own.
struct Workplace {
    const std::string previous = online::cache_root();
    const fs::path root =
        fs::temp_directory_path() / ("edi-linked-owner-" + std::to_string(std::random_device{}()));

    Workplace() {
        if (!fs::create_directory(root)) throw std::runtime_error("the folder already exists");
        online::set_cache_root((root / "cache").string());
    }
    ~Workplace() {
        online::set_cache_root(previous);
        std::error_code error;
        fs::remove_all(root, error);
    }
};

std::string read_text(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    REQUIRE_MESSAGE(input.good(), "The file can be read: " << path.string());
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

void write_text(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

// Files whose intensities all differ, so a file read for another experiment changes the fit.
Files measured(const Names& names) {
    Files files;
    int level = 14;
    for (const std::string& name : names) {
        level += 7;
        std::string text;
        for (int angle = 40; angle <= 70; angle += 2)
            text += std::to_string(angle) + " " + std::to_string(angle + level) + " 1\n";
        files[name] = text;
    }
    return files;
}

// A saved project of one scan with an experiment per pattern.
edi::Project scan_project(const fs::path& root, const Patterns& patterns) {
    const fs::path fixture = fs::path(__FILE__).parent_path().parent_path().parent_path() /
                             "fixtures" / "analysis_filters" / "project";
    fs::create_directories(root);
    fs::copy_file(fixture / "project.edi", root / "project.edi");
    fs::copy(fixture / "structures", root / "structures", fs::copy_options::recursive);
    std::string analysis =
        "_edi.schema_version 3\n_fitting_mode.type sequential\n_sequential_fit.data_dir data\n\n"
        "loop_\n_sequential_fit_experiment.experiment_id\n_sequential_fit_experiment.file_"
        "pattern\n";
    for (const auto& [name, pattern] : patterns) {
        std::string experiment = read_text(fixture / "experiments" / "east.edi");
        experiment.replace(0, std::string("data_east").size(), "data_" + name);
        write_text(root / "experiments" / (name + ".edi"), experiment);
        analysis += name + " '" + pattern + "'\n";
    }
    write_text(root / "analysis" / "analysis.edi", analysis);
    return edi::load_project(root.string());
}

// Links the project's scan to a web folder that holds `files`.
void link(edi::Project& project, const Files& files) {
    std::vector<online::ListedFile> listed;
    for (const auto& [name, text] : files)
        listed.push_back({name, online::sha256_hex(text), static_cast<long long>(text.size())});
    edi::BraggPdExperiment& first = *project.experiments.front();
    first.data_url = address;
    first.data_file_count = static_cast<long long>(files.size());
    first.data_digest = online::file_list_digest(listed);
}

online::Transport serving(const Files& files) {
    return [files](const std::string& url, std::uint64_t) {
        online::Reply reply;
        std::string page;
        for (const auto& [name, text] : files) {
            page += "<a href=\"" + name + "\">" + name + "</a>\n";
            if (url == address + name) {
                reply.ok = true;
                reply.bytes = text;
            }
        }
        if (url == address) {
            reply.ok = true;
            reply.bytes = page;
        }
        if (!reply.ok) reply.error = "HTTP 404";
        return reply;
    };
}

std::string refusal(edi::Project& project, const Files& files) {
    try {
        (void)online::prepare_linked_data(project, {}, serving(files));
    } catch (const std::invalid_argument& error) {
        return error.what();
    }
    return {};
}

// The table without the folder and the time stamp of each file: a linked file is read elsewhere.
std::string without_places(const std::string& table) {
    static const std::regex place(
        R"((^|\n)([^,\n]*,[^,\n]*,)(?:[^,\n]*/)?([^,/\n]*,[^,\n]*,)[0-9]+)");
    return std::regex_replace(table, place, "$1$2$3");
}

bool has(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

const Files two_banks = measured({"run1.xye", "run1_hr.xye", "run2.xye", "run2_hr.xye"});

}  // namespace

TEST_CASE("A linked series gives a file of two patterns to the narrower one") {
    Patterns patterns{{"bank", "run*.xye"}, {"fine", "run*_hr.xye"}};
    SUBCASE("the wide pattern first") {}
    SUBCASE("the narrow pattern first") { std::swap(patterns[0].second, patterns[1].second); }
    const Workplace place;
    edi::Project linked = scan_project(place.root / "linked", patterns);
    link(linked, two_banks);
    REQUIRE_NOTHROW_MESSAGE(online::prepare_linked_data(linked, {}, serving(two_banks)),
                            "Each file has one owner, so the series is not refused");

    const edi::ScanDatasets listed = edi::scan_datasets(linked);
    REQUIRE_MESSAGE(listed.experiments == (Names{"bank", "fine"}), "Both experiments are listed");
    CHECK_MESSAGE(listed.files == (Names{"1", "2"}), "The series has its two points and no other");
    CHECK_MESSAGE(listed.incomplete.empty(), "No point lacks a file");
    REQUIRE_MESSAGE(listed.point_files.size() == 2, "Each point has its files");
    const std::size_t fine = patterns[0].second == "run*.xye" ? 1 : 0;
    for (std::size_t point = 0; point < 2; ++point) {
        const std::string number = std::to_string(point + 1);
        CHECK_MESSAGE(listed.point_files[point][fine] == "run" + number + "_hr.xye",
                      "The narrower pattern's experiment reads the file with the added text");
        CHECK_MESSAGE(listed.point_files[point][1 - fine] == "run" + number + ".xye",
                      "The wider pattern's experiment reads the other file");
    }
}

TEST_CASE("A linked series with overlapping patterns fits as the same files in the project") {
    const Patterns patterns{{"bank", "run*.xye"}, {"fine", "run*_hr.xye"}};
    const Workplace place;
    edi::Project linked = scan_project(place.root / "linked", patterns);
    link(linked, two_banks);
    REQUIRE_NOTHROW_MESSAGE(online::prepare_linked_data(linked, {}, serving(two_banks)),
                            "The linked series is ready to fit");
    for (const auto& [name, text] : two_banks) write_text(place.root / "kept/data" / name, text);
    edi::Project kept = scan_project(place.root / "kept", patterns);
    (void)linked.fit_sequential();
    (void)kept.fit_sequential();
    for (const std::string table : {"results.csv", "results_experiments.csv"}) {
        const std::string expected = read_text(place.root / "kept/analysis" / table);
        CHECK_MESSAGE(std::count(expected.begin(), expected.end(), '\n') > 2,
                      "The reference fit has a row for each point");
        CHECK_FALSE_MESSAGE(has(expected, "refused"), "The reference fit ends well at each point");
        CHECK_MESSAGE(without_places(read_text(place.root / "linked/analysis" / table)) ==
                          without_places(expected),
                      "The linked series gives the same numbers: " << table);
    }
}

TEST_CASE("A linked series refuses a file without one owner") {
    Patterns patterns;
    Names names;
    std::string file;
    SUBCASE("equal patterns") {
        patterns = {{"bank", "run*.xye"}, {"fine", "run*.xye"}};
        names = {"run1.xye", "run2.xye"};
        file = "run1.xye";
    }
    SUBCASE("neither pattern is narrower") {
        patterns = {{"bank", "run*_hr.xye"}, {"fine", "run1*.xye"}};
        names = {"run1_hr.xye", "run1_lr.xye", "run2_hr.xye"};
        file = "run1_hr.xye";
    }
    SUBCASE("the narrower pattern cuts the files' numbers") {
        patterns = {{"bank", "run*.xye"}, {"fine", "run1*.xye"}};
        names = {"run2.xye", "run12.xye"};
        file = "run12.xye";
    }
    const Workplace place;
    const Files files = measured(names);
    edi::Project linked = scan_project(place.root / "linked", patterns);
    link(linked, files);
    const std::string why = refusal(linked, files);
    CAPTURE(why);
    REQUIRE_FALSE_MESSAGE(why.empty(), "The series is refused before a fit");
    CHECK_MESSAGE(has(why, file), "The refusal names the file");
    CHECK_MESSAGE(has(why, "'bank'"), "The refusal names the first experiment");
    CHECK_MESSAGE(has(why, "'fine'"), "The refusal names the second experiment");
    CHECK_MESSAGE(linked.linked_scan_folder.empty(), "A refused series is not left ready to fit");
}
