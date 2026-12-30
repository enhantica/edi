// SPDX-License-Identifier: BSD-3-Clause
// A magnetic structure keeps the symmetry-mode rows of its file, and they name its sites: a
// renamed site is renamed there too. Each expected text is the file's own with the site's name
// replaced by hand.
#include "../../fixtures/projects/example_roots.hpp"

#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "edi/io.hpp"
#include "edi/model.hpp"
#include "edi/symmetry.hpp"

namespace {

using Texts = std::vector<std::string>;
const std::filesystem::path kExamples =
    std::filesystem::path(__FILE__).parent_path() / "../../../" EDI_TEST_FIXED_EXAMPLES_DIR;

edi::Structure example_structure(const std::string& path) {
    std::ifstream in(kExamples / path);
    REQUIRE_MESSAGE(in.good(), "The example structure file can be opened");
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

}  // namespace

TEST_CASE("one of two sites split from a parent site takes its own rows only") {
    edi::Structure structure =
        example_structure("pd-neut-tof_ho2bacuo5-wish/project/structures/Ho2BaCuO5.edi");
    const Texts labels = column(structure, "_iso_magneticmode_label");
    REQUIRE_FALSE_MESSAGE(labels.empty(), "The example names its magnetic modes");

    rename_site(structure, "Ho1_1", "HoA");
    const Texts moments = column(structure, "_iso_deltamoment_label");
    CHECK_MESSAGE(moments.at(0) == "HoA_dmy",
                  "The moment row of the renamed site has the new name");
    CHECK_MESSAGE(moments.at(1) == "Ho1_2_dmy", "The moment row of the other site keeps its name");
    const Texts shifts = column(structure, "_iso_deltacoordinate_label");
    CHECK_MESSAGE(shifts.at(0) == "HoA_dx", "The shift row of the renamed site has the new name");
    CHECK_MESSAGE(shifts.at(1) == "Ho1_2_dx", "The shift row of the other site keeps its name");
    CHECK_MESSAGE(column(structure, "_iso_coordinate_label").at(0) == "HoA_x",
                  "The coordinate row of the renamed site has the new name");
    CHECK_MESSAGE(column(structure, "_iso_coordinate_formula").at(0) == "\"0.28795 + HoA_dx\"",
                  "The formula uses the new name and keeps its number and quotes");
    // `[Ho1:e:mag]` is the parent's site, which both sites come from.
    CHECK_MESSAGE(column(structure, "_iso_magneticmode_label") == labels,
                  "The mode labels stay, as they name the parent site of both");
    CHECK_NOTHROW_MESSAGE(edi::sync_mode_amplitudes(structure),
                          "The amplitudes can still be read from the renamed rows");
}

TEST_CASE("a site renamed and back leaves the mode rows as the file has them") {
    edi::Structure structure =
        example_structure("pd-neut-cwl_ho2banio5-d1b/project/structures/Ho2BaNiO5_14_80.edi");
    const auto rows = structure.magnetic->kept_iso;
    rename_site(structure, "HO", "Ho9");
    CHECK_MESSAGE(structure.magnetic->kept_iso != rows,
                  "The mode rows change with the name of their site");
    rename_site(structure, "Ho9", "HO");
    CHECK_MESSAGE(structure.magnetic->kept_iso == rows,
                  "Renaming the site back gives every row character for character");
}

TEST_CASE("a new name that a bare word cannot hold is quoted") {
    edi::Structure structure =
        example_structure("pd-neut-cwl_ho2banio5-d1b/project/structures/Ho2BaNiO5_14_80.edi");
    rename_site(structure, "HO", "data_1");  // `data_` opens a block
    CHECK_MESSAGE(column(structure, "_iso_deltamoment_label").front() == "\"data_1_dmx\"",
                  "The new name is in quotes, as it would open a new block without them");
}

TEST_CASE("a rename that the mode rows cannot follow changes nothing") {
    edi::Structure structure =
        example_structure("pd-neut-cwl_ho2banio5-d1b/project/structures/Ho2BaNiO5_14_80.edi");
    const auto refused = [&structure](const std::string& to, const std::string& named) {
        const auto rows = structure.magnetic->kept_iso;
        std::string message;
        try {
            rename_site(structure, "HO", to);
        } catch (const std::invalid_argument& error) {
            message = error.what();
        }
        CAPTURE(message);
        CHECK_MESSAGE(
            message.find("site 'HO' cannot be renamed to '" + to + "'") != std::string::npos,
            "The refusal names the site and the new name");
        CHECK_MESSAGE(message.find(named) != std::string::npos,
                      "The refusal names the row that cannot follow");
        CHECK_MESSAGE(structure.atom_sites[1]->id.value() == "HO",
                      "The site keeps its name after the refusal");
        CHECK_MESSAGE(structure.atom_site_moment[0]->id.value() == "HO",
                      "The moment keeps its name after the refusal");
        CHECK_MESSAGE(structure.magnetic->kept_iso == rows,
                      "Every mode row stays as it was after the refusal");
    };
    refused("Ho*2", "_iso_magneticmode_label");  // `*` ends a coefficient in a formula

    // A row of a kind edi does not know.
    structure.magnetic.modify([](edi::MagneticDescription& magnetic) {
        magnetic.kept_iso.push_back({{"_iso_example_details"}, {{"'moves HO along c'"}}, false});
    });
    refused("Ho9", "_iso_example_details");
}
