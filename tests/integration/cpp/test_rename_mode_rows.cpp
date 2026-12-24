// SPDX-License-Identifier: BSD-3-Clause
// A magnetic structure keeps the symmetry-mode rows of its file, and they name its sites. A
// renamed site is renamed there too, so the structure calculates the same pattern and opens with
// its modes after a save.
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "edi/io.hpp"
#include "edi/model.hpp"
#include "edi/symmetry.hpp"

namespace {

using Texts = std::vector<std::string>;
const std::filesystem::path kExamples =
    std::filesystem::path(__FILE__).parent_path() / "../../../docs/user/cli";

const char* const kHo2BaNiO5 = "pd-neut-cwl_ho2banio5-d1b/project/structures/Ho2BaNiO5_14_80.edi";

edi::Structure example_structure(const std::string& path) {
    std::ifstream in(kExamples / path);
    REQUIRE(in.good());
    std::ostringstream text;
    text << in.rdbuf();
    return edi::structure_from_edi_text(text.str());
}

void rename_site(edi::Structure& structure, const std::string& from, const std::string& to) {
    for (const auto& site : structure.atom_sites) {
        if (site->id.value() == from) {
            site->id = to;
            return;
        }
    }
    FAIL("no site " << from);
}

// The cells of one column of the kept mode rows, as the file spells them.
Texts column(const edi::Structure& structure, const std::string& tag) {
    Texts out;
    for (const auto& declaration : structure.magnetic->kept_iso) {
        for (std::size_t c = 0; c < declaration.names.size(); ++c) {
            if (declaration.names[c] != tag) continue;
            for (const auto& row : declaration.rows) out.push_back(row.at(c));
        }
    }
    return out;
}

std::vector<double> pattern(edi::Project& project) {
    project.calculate();
    const auto& calculated = project.experiment().data->intensity_calc;
    std::vector<double> out(calculated.begin(), calculated.end());
    std::erase_if(out, [](double value) { return !std::isfinite(value); });  // excluded points
    return out;
}

std::vector<double> amplitudes(const edi::Structure& structure) {
    std::vector<double> out;
    for (const auto& row : structure.mode_amplitudes) out.push_back(row->value.value.get());
    return out;
}

double largest_difference(const std::vector<double>& a, const std::vector<double>& b) {
    REQUIRE(a.size() == b.size());
    double largest = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i) largest = std::max(largest, std::abs(a[i] - b[i]));
    return largest;
}

}  // namespace

TEST_CASE("a renamed magnetic site keeps its modes and its pattern") {
    edi::Project project = edi::load_project(
        (kExamples / "pd-neut-cwl_ho2banio5-d1b/project").string(), [](const std::string&) {});
    const std::vector<double> before = pattern(project);
    REQUIRE(before.size() > 100);

    rename_site(project.structure(), "HO", "Ho9");
    INFO("every mode row names the site by its new name, and the parent's label stays");
    CHECK(column(project.structure(), "_iso_deltamoment_label") ==
          Texts{"Ho9_dmx", "Ho9_dmy", "Ho9_dmz", "NI_dmx", "NI_dmy", "NI_dmz"});
    CHECK(column(project.structure(), "_iso_moment_label") ==
          Texts{"Ho9_mx", "Ho9_my", "Ho9_mz", "NI_mx", "NI_my", "NI_mz"});
    CHECK(column(project.structure(), "_iso_moment_formula").front() == "\"0 + Ho9_dmx\"");
    CHECK(column(project.structure(), "_iso_magneticmode_label").front() ==
          "Immm[1/2,0,1/2]mR1+(a;0)[Ho9:j:mag]m1(a)");
    INFO("a name has no part in the intensities");
    CHECK(largest_difference(pattern(project), before) == 0.0);
}

TEST_CASE("a renamed magnetic site keeps its modes through a save") {
    edi::Project project = edi::empty_project("modes", "");
    project.structures.push_back(std::make_shared<edi::Structure>(example_structure(kHo2BaNiO5)));
    edi::Structure& structure = *project.structures.front();
    const std::vector<double> modes = amplitudes(structure);
    REQUIRE(modes.size() == 6);
    rename_site(structure, "HO", "Ho9");
    const edi::Structure again = edi::structure_from_edi_text(
        edi::block_edi_text(project, edi::BlockKind::STRUCTURE, structure.name.value()));
    INFO(
        "the saved file opens with the same mode family and amplitudes, which it holds with five "
        "decimals");
    CHECK(again.mode_families == Texts{"mag"});
    CHECK_FALSE(again.magnetic->mode_family_refused);
    CHECK(largest_difference(amplitudes(again), modes) < 1e-4);
    CHECK(column(again, "_iso_deltamoment_label").front() == "Ho9_dmx");
}

TEST_CASE("modes switched off come back unchanged after a site is renamed") {
    edi::Structure structure = example_structure(kHo2BaNiO5);
    const std::vector<double> modes = amplitudes(structure);
    REQUIRE(modes.size() == 6);
    edi::set_structure_mode_families(structure, {});
    REQUIRE(structure.mode_amplitudes.empty());
    rename_site(structure, "HO", "Ho9");
    std::vector<std::string> rebased;
    edi::set_structure_mode_families(structure, {"mag"}, &rebased);
    INFO("the amplitudes of the file come back under the new name");
    CHECK(rebased.empty());  // the file's own modes, not new ones
    CHECK(largest_difference(amplitudes(structure), modes) < 1e-4);
    CHECK(column(structure, "_iso_deltamoment_label").front() == "Ho9_dmx");
}
