// SPDX-License-Identifier: BSD-3-Clause
// Peak widths that would not calculate once rounded keep all their digits in a copy kept in the background
// and in an experiment that stands beside one whose text is applied. A fit of the CeO2 standard gave the widths: at
// its last reflection the squared width is a small difference of large terms.
#include "../../fixtures/projects/example_roots.hpp"

#include <doctest/doctest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "edi/categories.hpp"
#include "edi/io.hpp"
#include "edi/model.hpp"

namespace {

namespace fs = std::filesystem;

const std::vector<std::pair<std::string, std::string>> kWidths{
    {"broad_gauss_u", "-0.0004377529700376052(0.000023)"},
    {"broad_gauss_v", "0.0009830427612604626(0.000076)"},
    {"broad_gauss_w", "0.0008842087200011039(0.000031)"}};

std::string read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

void write(const fs::path& path, const std::string& text) { std::ofstream(path, std::ios::binary) << text; }

// The line of `item` with `value` in place of what it states.
std::string with_item(std::string text, const std::string& item, const std::string& value) {
    const std::size_t from = text.find("\n" + item + " ");
    REQUIRE_MESSAGE(from != std::string::npos, "The example states " << item);
    const std::size_t start = from + item.size() + 2;
    return text.replace(start, text.find('\n', start) - start, value);
}

// One measured point in `step`, so a fit takes a moment.
std::string thinned(const std::string& text, int step) {
    const std::string last = "_data.intensity_meas_su\n";
    const std::size_t data = text.find(last) + last.size();
    std::istringstream rows(text.substr(data));
    std::string out = text.substr(0, data);
    int at = 0;
    for (std::string row; std::getline(rows, row);)
        if (at++ % step == 0) out += row + "\n";
    return out;
}

// The round robin with the fitted widths of its standard, in a folder that goes with the case.
class RoundRobin {
   public:
    explicit RoundRobin(bool standard_alone) {
        std::random_device random;
        root = fs::temp_directory_path() / ("edi-exact-widths-" + std::to_string(random()) + std::to_string(random()));
        fs::create_directories(root);
        fs::copy(fs::path(__FILE__).parent_path() / "../../../" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-xray-cwl_ceo2-round-robin/project",
                 root / "project", fs::copy_options::recursive);
        std::string text = thinned(read(root / "project/experiments/standard.edi"), standard_alone ? 40 : 10);
        for (const auto& [name, value] : kWidths) text = with_item(text, "_instrument_profile." + name, value);
        write(root / "project/experiments/standard.edi", text);
        const fs::path sample = root / "project/experiments/sample.edi";
        if (!standard_alone) {
            write(sample, thinned(read(sample), 10));
            return;
        }
        fs::remove(sample);
        const fs::path analysis = root / "project/analysis/analysis.edi";
        write(analysis, with_item("\n" + read(analysis), "_fitting_mode.type", "single") +
                            "\n_minimizer.max_iterations 3\n");
    }
    ~RoundRobin() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
    RoundRobin(const RoundRobin&) = delete;
    RoundRobin& operator=(const RoundRobin&) = delete;

    edi::Project load(const std::string& name = "project") const { return edi::load_project((root / name).string()); }

    fs::path root;
};

void check_widths(const edi::Project& project) {
    int found = 0;
    for (const edi::NamedParameter& named : edi::named_parameters(project))
        for (const auto& [name, value] : kWidths)
            if (named.unique_name == "standard.instrument_profile." + name) {
                ++found;
                INFO(named.unique_name);
                CHECK_MESSAGE(named.parameter->value.get() == std::strtod(value.c_str(), nullptr),
                              "A width the calculation needs exactly keeps all its digits");
            }
    CHECK_MESSAGE(found == 3, "The three widths of the standard are there");
}

}  // namespace

TEST_CASE("a copy kept in the background has the values of the fitted project and can be fitted") {
    const RoundRobin folder(true);
    // A value with digits below its uncertainty, which a save would drop.
    const fs::path file = folder.root / "project/experiments/standard.edi";
    write(file, with_item(read(file), "_instrument.calib_twotheta_offset", "-0.0312345678901234(0.0021)"));
    const edi::Project fitted = folder.load();
    check_widths(fitted);
    edi::save_project_copy(fitted, (folder.root / "copy").string());
    edi::Project copy = folder.load("copy");
    const auto expected = edi::named_parameters(fitted), kept = edi::named_parameters(copy);
    REQUIRE_MESSAGE(kept.size() == expected.size(), "The copy has the parameters of the project");
    for (std::size_t at = 0; at < kept.size(); ++at) {
        INFO(expected[at].unique_name);
        CHECK_MESSAGE(kept[at].unique_name == expected[at].unique_name, "The parameters stand in the same order");
        CHECK_MESSAGE(kept[at].parameter->value.get() == expected[at].parameter->value.get(),
                      "A copy to be opened again has every digit");
    }
    copy.calculate();
    CHECK_MESSAGE(copy.fit().reduced_chi_square > 0, "The opened copy is fitted as the project would be");
}

TEST_CASE("a text applied to one experiment leaves the exact widths of the other") {
    const RoundRobin folder(false);
    const edi::Project project = folder.load();
    check_widths(project);
    const std::string file = "experiments/sample.edi";
    const std::string text =
        with_item(read(folder.root / "project" / file), "_instrument.calib_twotheta_offset", "0.0125");
    const edi::Project applied = edi::project_with_file_text(project, file, text);
    int found = 0;
    for (const edi::NamedParameter& named : edi::named_parameters(applied))
        if (named.unique_name == "sample.instrument.calib_twotheta_offset") {
            ++found;
            CHECK_MESSAGE(named.parameter->value.get() == 0.0125, "The typed value is applied");
        }
    CHECK_MESSAGE(found == 1, "The sample has its zero offset");
    check_widths(applied);
}
