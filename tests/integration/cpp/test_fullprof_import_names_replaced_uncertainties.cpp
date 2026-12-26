// A single crystal imported from FullProf: an uncertainty of zero or below counts as 2 there, and
// the import does the same and says for how many reflections of which file. That FullProf takes 2
// was seen by running it (8.40): its output for the file as it is equals the one for the same file
// with 2 written in, and differs with 1 or 4.
#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include "edi/io.hpp"
#include "edi/project_import.hpp"

namespace {
namespace fs = std::filesystem;
fs::path example() { return "knowledge/fitting/fullprof/sc-neut-cwl_pr2nio4-5c2"; }
std::string read(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

struct Import {
    std::vector<double> su;
    std::vector<std::string> notes;
};
Import import(const std::vector<std::string>& first_three) {
    const fs::path box = fs::temp_directory_path() / "edi-fullprof-su";
    fs::remove_all(box);
    fs::create_directories(box);
    fs::copy_file(example() / "start.pcr", box / "start.pcr");
    std::istringstream in(read(example() / "start.int"));
    std::ofstream out(box / "start.int", std::ios::binary);
    std::size_t row = 0;
    for (std::string line; std::getline(in, line); ++row) {
        if (row >= 3 && row < 6)
            line.replace(
                24, 12, std::string(12 - first_three[row - 3].size(), ' ') + first_three[row - 3]);
        out << line << '\n';
    }
    out.close();
    Import result;
    const edi::Project project =
        edi::import_project((box / "start.pcr").string(),
                            [&](const std::string& said) { result.notes.push_back(said); });
    const auto& rows = project.experiments.front()->reflections.value();
    result.su.assign(rows.intensity_meas_su.begin(), rows.intensity_meas_su.end());
    fs::remove_all(box);
    return result;
}

// The notes that speak of a replaced uncertainty.
std::vector<std::string> said(const Import& import) {
    std::vector<std::string> found;
    for (const std::string& note : import.notes)
        if (note.find("uncertainty of zero or below") != std::string::npos) found.push_back(note);
    return found;
}
}  // namespace

TEST_CASE("a FullProf import says how many reflection uncertainties it replaced by 2") {
    struct Case {
        std::vector<std::string> written;
        std::vector<double> held;
        std::string note;
    };
    for (const Case& c :
         {Case{{"0.0000", "-1.0000", "0.0000"}, {2, 2, 2}, " 3 reflections of start.int"},
          Case{{"0.0000", "5.9017", "0.4000"}, {2, 5.9017, 0.4}, " 1 reflection of start.int"},
          Case{{"0.0001", "5.9017", "0.4000"}, {0.0001, 5.9017, 0.4}, ""}}) {
        CAPTURE(c.note);
        const Import got = import(c.written);
        REQUIRE_MESSAGE(got.su.size() > 3, "the reflections are read");
        for (std::size_t i = 0; i < 3; ++i)
            CHECK_MESSAGE(got.su[i] == doctest::Approx(c.held[i]), "the value FullProf takes");
        const auto notes = said(got);
        REQUIRE_MESSAGE(notes.size() == (c.note.empty() ? 0U : 1U),
                        "said once, and only where a value was replaced");
        if (!notes.empty())
            CHECK_MESSAGE(notes.front().find(c.note) != std::string::npos,
                          "with the number and the file: " << notes.front());
    }
}
