// SPDX-License-Identifier: BSD-3-Clause
// EasyDiffraction writes the one link of a single crystal as plain items. CIF 1.1 reads items as a
// loop of one row, so the link, one atom site and one reflection must read the same in both forms.
#include <doctest/doctest.h>

#include <array>
#include <cmath>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "edi/io.hpp"
#include "edi/model.hpp"

namespace {

namespace fs = std::filesystem;
using Row = std::vector<std::pair<std::string, std::string>>;

std::string as_items(const std::string& category, const Row& row) {
    std::string text;
    for (const auto& [name, value] : row) text += category + name + " " + value + "\n";
    return text;
}

std::string as_loop(const std::string& category, const Row& row) {
    std::string names = "loop_\n";
    std::string cells;
    for (const auto& [name, value] : row) {
        names += category + name + "\n";
        cells += value + " ";
    }
    return names + cells + "\n";
}

// The files that EasyDiffraction 0.21.1 (PyPI) writes for one iron atom and four reflections, with
// Project.save_as. One change: its `_extinction.type becker-coppens`, with model, mosaicity and
// radius, is `none` here, as edi does not know that type.
const std::string kProject =
    "_edi.schema_version 1\n\n_metadata.name             iron_crystal\n_metadata.title            "
    "\"Untitled Project\"\n"
    "_metadata.description      ?\n_metadata.created          \"24 Dec 2026 07:55:19\"\n"
    "_metadata.last_modified    \"24 Dec 2026 07:55:19\"\n_metadata.timestamp        "
    "?\n\n_rendering_plot.type auto\n\n"
    "_report.cif false\n_report.html true\n_report.tex false\n_report.pdf "
    "false\n_report.html_offline false\n\n"
    "_rendering_table.type auto\n\n_rendering_structure.type auto\n\n_verbosity.fit full\n";
const std::string kAnalysis =
    "_edi.schema_version 1\n\n_fitting_mode.type single\n\n_minimizer.type \"lmfit (leastsq)\"\n"
    "_minimizer.max_iterations 1000\n_minimizer.chi_square_change_tolerance 0.00000001\n"
    "_minimizer.parameter_change_tolerance 0.00000001\n_minimizer.gradient_tolerance 0.\n";
const std::string kIron =
    "data_iron\n\n_edi.schema_version 1\n\n_cell.length_a 3.5\n_cell.length_b 3.5\n_cell.length_c "
    "3.5\n"
    "_cell.angle_alpha 90.\n_cell.angle_beta 90.\n_cell.angle_gamma 90.\n\n_space_group.name_h_m "
    "\"P m -3 m\"\n"
    "_space_group.coord_system_code 1\n\n_geom.min_bond_distance_cutoff "
    "0.\n_geom.bond_distance_inc 0.25\n\n"
    "loop_\n_atom_site.id\n_atom_site.type_symbol\n_atom_site.fract_x\n_atom_site.fract_y\n_atom_"
    "site.fract_z\n"
    "_atom_site.wyckoff_letter\n_atom_site.multiplicity\n_atom_site.occupancy\n_atom_site.adp_"
    "iso\n_atom_site.adp_type\n"
    "Fe Fe 0. 0. 0. a 1 1. 0.5 Biso\n";
const std::string kLinkItems =
    "_linked_structure.structure_id iron\n_linked_structure.scale 2.00(30)\n";
const std::string kLinkLoop =
    "loop_\n_linked_structure.structure_id\n_linked_structure.scale\niron 2.00(30)\n";

std::string written_crystal(bool time_of_flight, const std::string& link) {
    const std::string beam = time_of_flight ? "time-of-flight" : "\"constant wavelength\"";
    std::string text =
        "data_bank\n\n_edi.schema_version 1\n\n_experiment_type.sample_form \"single crystal\"\n"
        "_experiment_type.beam_mode " +
        beam +
        "\n_experiment_type.radiation_probe neutron\n"
        "_experiment_type.scattering_type bragg\n\n_diffrn.ambient_temperature ?\n"
        "_diffrn.ambient_pressure ?\n_diffrn.ambient_magnetic_field "
        "?\n_diffrn.ambient_electric_field ?\n\n"
        "_calculator.type cryspy\n\n_extinction.type none\n\n" +
        link + "\n";
    if (!time_of_flight) {
        text +=
            "_instrument.setup_wavelength 1.5406\n_instrument.setup_wavelength_2 0.\n"
            "_instrument.setup_wavelength_2_to_1_ratio 0.\n\n";
    }
    text +=
        "loop_\n_refln.id\n_refln.d_spacing\n_refln.sin_theta_over_lambda\n_refln.index_h\n_refln."
        "index_k\n"
        "_refln.index_l\n_refln.intensity_meas\n_refln.intensity_meas_su\n_refln.intensity_calc\n";
    if (time_of_flight) {
        return text +
               "_refln.wavelength\n1 0. 0. 1 0 0 300. 3. 0. 1.\n2 0. 0. 1 1 0 290. 3. 0. 1.1\n"
               "3 0. 0. 1 1 1 280. 3. 0. 1.2\n4 0. 0. 2 0 0 270. 3. 0. 1.3\n";
    }
    return text +
           "1 0. 0. 1 0 0 300. 3. 0.\n2 0. 0. 1 1 0 290. 3. 0.\n3 0. 0. 1 1 1 280. 3. 0.\n"
           "4 0. 0. 2 0 0 270. 3. 0.\n";
}

// A project folder, removed at the end with what was saved beside it.
class Folder {
   public:
    Folder(const std::string& structure, const std::string& experiment) {
        std::random_device random;
        root_ = fs::temp_directory_path() /
                ("edi-crystal-" + std::to_string(random()) + std::to_string(random()));
        put("project.edi", kProject);
        put("analysis/analysis.edi", kAnalysis);
        put("structures/iron.edi", structure);
        put("experiments/bank.edi", experiment);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    ~Folder() {
        std::error_code ignored;
        fs::remove_all(root_, ignored);
    }
    edi::Project load() const {
        return edi::load_project(root_.string(), [](const std::string&) {});
    }
    std::string beside() const { return (root_ / "saved").string(); }
    // What a save of the project writes for its structure and its experiment.
    std::string saved() const {
        edi::save_project(load(), beside());
        return read("structures/iron.edi") + read("experiments/bank.edi");
    }

   private:
    void put(const std::string& name, const std::string& text) const {
        fs::create_directories((root_ / name).parent_path());
        std::ofstream(root_ / name, std::ios::binary) << text;
    }
    std::string read(const std::string& name) const {
        std::ifstream file(root_ / "saved" / name, std::ios::binary);
        return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    }
    fs::path root_;
};

bool holds(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

std::string refusal(const std::string& structure, const std::string& experiment) {
    try {
        const Folder folder(structure, experiment);
        (void)folder.load();
    } catch (const std::exception& error) {
        return error.what();
    }
    return "opens";
}

const std::string kNeutron =
    "_experiment_type.radiation_probe neutron\n_experiment_type.scattering_type bragg\n"
    "_experiment_type.beam_mode \"constant wavelength\"\n";
std::string crystal(const std::string& rows) {
    return "data_bank\n_edi.schema_version 5\n_experiment_type.sample_form \"single crystal\"\n" +
           kNeutron + "_instrument.setup_wavelength 1\n" + rows;
}
std::string powder(const std::string& rows) {
    return "data_bank\n_edi.schema_version 5\n_experiment_type.sample_form powder\n" + kNeutron +
           "_peak_profile.function cwl_tch_pseudo_voigt\n_peak_profile.cutoff_widths 20\n"
           "_instrument_profile.broad_gauss_u 0\n"
           "_instrument_profile.broad_gauss_v 0\n_instrument_profile.broad_gauss_w 0.1\n"
           "_instrument_profile.broad_lorentz_x 0\n_instrument_profile.broad_lorentz_y 0\n"
           "_instrument.setup_wavelength 2\n_instrument.calib_twotheta_offset 0\n"
           "loop_\n_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n28 2 1\n29 50 "
           "1\n30 2 1\n" +
           rows;
}
std::string iron(const std::string& method, const std::string& site) {
    return "data_iron\n_edi.schema_version 5\n_structure.calc_method " + method +
           "\n_space_group.name_h_m \"P 1\"\n_cell.length_a 4\n_cell.length_b 4\n_cell.length_c "
           "4\n"
           "_cell.angle_alpha 90\n_cell.angle_beta 90\n_cell.angle_gamma 90\n" +
           site;
}

// A free value with its uncertainty, a free one without, a fixed one, and a letter left open.
const Row kSite{{"id", "Fe"},
                {"type_symbol", "Fe"},
                {"adp_type", "Biso"},
                {"fract_x", "0.12(3)"},
                {"fract_y", "0.25()"},
                {"fract_z", "0.375"},
                {"wyckoff_letter", "?"},
                {"occupancy", "0.90(5)"},
                {"adp_iso", "0.50(2)"}};
const Row kLink{
    {"structure_id", "iron"}, {"scale", "2.0(3)"}, {"enabled", "true"}, {"extinction", "."}};
const Row kReflection{{"index_h", "1"},
                      {"index_k", "0"},
                      {"index_l", "2"},
                      {"intensity_meas", "10"},
                      {"intensity_meas_su", "0.5"}};

}  // namespace

TEST_CASE("a single crystal that EasyDiffraction wrote opens, calculates, saves and opens again") {
    for (const bool time_of_flight : {false, true}) {
        CAPTURE(time_of_flight);
        const Folder folder(kIron, written_crystal(time_of_flight, kLinkItems));
        const auto check = [](edi::Project project) {
            const auto& bank = *project.experiments[0];
            REQUIRE_MESSAGE(bank.linked_structures.size() == 1,
                            "The one link of the crystal to its structure is read");
            const edi::LinkedStructure& link = *bank.linked_structures[0];
            CHECK_MESSAGE(link.structure_id.value() == "iron",
                          "The link names the structure the file names");
            CHECK_MESSAGE(link.scale.value.get() == 2.0, "The scale is the one the file gives");
            CHECK_MESSAGE(link.scale.uncertainty.get().value_or(0) == doctest::Approx(0.3),
                          "The uncertainty of the scale is the one in the file's brackets");
            CHECK_MESSAGE(link.scale.free.get(), "The scale is free, as its brackets say");

            // One atom at the origin: scale b^2 exp(-2 B s^2), s = sin(theta)/lambda = sqrt(h^2 +
            // k^2 + l^2) / (2 a), with b = 0.945e-12 cm for iron (Sears, Neutron News 3 (1992)
            // 26), B = 0.5 and a = 3.5 angstrom.
            project.calculate();
            const std::vector<double> calculated(bank.reflections->intensity_calc.begin(),
                                                 bank.reflections->intensity_calc.end());
            REQUIRE_MESSAGE(calculated.size() == 4,
                            "Each of the four reflections gets an intensity");
            const std::array<int, 4> squares{1, 2, 3, 4};
            for (std::size_t row = 0; row < 4; ++row) {
                CHECK_MESSAGE(
                    calculated[row] ==
                        doctest::Approx(2 * 0.945 * 0.945 * std::exp(-squares[row] / 49.0))
                            .epsilon(1e-6),
                    "Each intensity is the one calculated by hand for iron at the origin");
            }
        };
        check(folder.load());
        const std::string saved = folder.saved();
        CHECK_MESSAGE(
            holds(saved, "loop_\n_linked_structure.structure_id\n_linked_structure.scale\n"),
            "A save writes the link as a loop, whichever form was read");
        check(edi::load_project(folder.beside(), [](const std::string&) {}));
        if (time_of_flight) continue;
        const bool as_from_the_loop =
            saved == Folder(kIron, written_crystal(time_of_flight, kLinkLoop)).saved();
        CHECK_MESSAGE(as_from_the_loop, "The items and the loop give the same saved text");
    }
}

TEST_CASE("a link, an atom site and a reflection read alike as items and as a loop") {
    for (const std::string method : {"rietveld", "le_bail", "pawley"}) {
        CAPTURE(method);
        const Folder folder(iron(method, as_items("_atom_site.", kSite)),
                            powder(as_items("_linked_structure.", kLink)));
        const edi::Project project = folder.load();
        REQUIRE_MESSAGE(project.structures[0]->atom_sites.size() == 1,
                        "The one atom site written as items is read");
        const edi::AtomSite& site = *project.structures[0]->atom_sites[0];
        CHECK_MESSAGE(site.fract_x.value.get() == 0.12,
                      "The x coordinate has the value typed as an item");
        CHECK_MESSAGE(site.fract_x.uncertainty.get().value_or(0) == doctest::Approx(0.03),
                      "The x uncertainty is the one typed in brackets");
        CHECK_MESSAGE(site.fract_x.free.get(),
                      "Brackets with an uncertainty make the x coordinate free");
        CHECK_MESSAGE(site.fract_y.free.get(), "Empty brackets make the y coordinate free");
        CHECK_FALSE_MESSAGE(site.fract_y.uncertainty.get().has_value(),
                            "Empty brackets give the y coordinate no uncertainty");
        CHECK_MESSAGE(site.fract_z.value.get() == 0.375,
                      "The z coordinate has the value typed as an item");
        CHECK_FALSE_MESSAGE(site.fract_z.free.get(), "A value without brackets stays fixed");
        // The one position of P 1 is `a`.
        CHECK_MESSAGE(site.wyckoff_letter.value() == "a",
                      "An unknown site letter becomes a, the only position of P 1");
        CHECK_MESSAGE(project.experiments[0]->linked_structures[0]->scale.value.get() == 2.0,
                      "The scale of the link is the one typed as an item");
        if (method != "rietveld") continue;  // The save writes the same rows for every method.
        const bool same = folder.saved() == Folder(iron(method, as_loop("_atom_site.", kSite)),
                                                   powder(as_loop("_linked_structure.", kLink)))
                                                .saved();
        CHECK_MESSAGE(same, "The items and the loops of a powder give the same saved text");
    }

    const std::string sites = iron("rietveld", as_loop("_atom_site.", kSite));
    const Folder folder(
        sites, crystal(as_items("_linked_structure.", kLink) + as_items("_refln.", kReflection)));
    const edi::Project project = folder.load();
    const edi::BraggPdExperiment& bank = *project.experiments[0];
    CHECK_FALSE_MESSAGE(
        bank.calculation_only,
        "A crystal with a measured reflection is not taken for a calculation only");
    REQUIRE_MESSAGE(bank.reflections->size() == 1, "The one reflection written as items is read");
    CHECK_MESSAGE(bank.reflections->index_l.get().at(0) == 2,
                  "The reflection has the index typed as an item");
    CHECK_MESSAGE(bank.reflections->intensity_meas_su.get().at(0) == 0.5,
                  "The reflection has the uncertainty typed as an item");
    const bool same =
        folder.saved() == Folder(sites, crystal(as_loop("_linked_structure.", kLink) +
                                                as_loop("_refln.", kReflection)))
                              .saved();
    CHECK_MESSAGE(same, "The items and the loops of a crystal give the same saved text");
}

TEST_CASE("the reflections of a powder are kept to be shown and not used, as items or as a loop") {
    const std::string sites = iron("rietveld", as_loop("_atom_site.", kSite));
    const std::string link = as_loop("_linked_structure.", kLink);
    Row row = kReflection;
    row.emplace_back("id", "7");
    for (const std::string& rows : {as_items("_refln.", row), as_loop("_refln.", row)}) {
        const Folder folder(sites, powder(link + rows));
        const edi::Project project = folder.load();
        const auto& carried = project.experiments[0]->carried_reflections;
        REQUIRE_MESSAGE(carried.has_value(),
                        "The reflections in a powder's file are kept to be shown");
        CHECK_MESSAGE(carried->rows.get().at(0).back() == "7",
                      "The kept row still holds the name the file gives it");
        CHECK_FALSE_MESSAGE(project.experiments[0]->reflections.has_value(),
                            "The kept reflections are not used, as a powder calculates its own");
        CHECK_FALSE_MESSAGE(holds(folder.saved(), "_refln."),
                            "A save does not write the reflections that are only shown");
    }
}

TEST_CASE("items of these categories that are not one whole row refuse with their name") {
    const std::string sites = iron("rietveld", as_loop("_atom_site.", kSite));
    const std::string link = as_loop("_linked_structure.", kLink);
    for (const std::string method : {"rietveld", "le_bail"}) {
        CHECK_MESSAGE(holds(refusal(iron(method, "_atom_site.fract_x 0\n"), powder(link)),
                            "_atom_site.fract_x is given without _atom_site.id"),
                      "A coordinate without the name of its site is refused for every method");
    }
    CHECK_MESSAGE(holds(refusal(sites + "_atom_site.multiplicity 1\n", powder(link)),
                        "_atom_site.multiplicity is an item beside a loop"),
                  "An item beside the loop of atom sites is refused, as its value would be lost");
    CHECK_MESSAGE(holds(refusal(sites, crystal("_linked_structure.structure_id iron\n")),
                        "missing required column _linked_structure.scale"),
                  "A link without its scale is refused by the missing name");
    CHECK_MESSAGE(holds(refusal(sites, crystal(link + "_linked_structure.magnetic_d_min 1\n")),
                        "_linked_structure.magnetic_d_min is an item beside a loop"),
                  "An item beside the loop of links is refused, as its value would be lost");
    for (const std::string& experiment :
         {crystal(link + "_refln.index_k 1\n"), powder(link + "_refln.index_k 1\n")}) {
        CHECK_MESSAGE(
            holds(refusal(sites, experiment), "_refln.index_k is given without _refln.index_h"),
            "A reflection without its first index is refused, for a crystal and a powder");
    }
    // The uncertainty of a fixed coordinate has a category of its own and is a column of the
    // sites' loop.
    CHECK_MESSAGE(
        holds(refusal(iron("rietveld", as_items("_atom_site.", kSite) +
                                           "_edi_atom_site.fract_z_uncertainty 0.01\n"),
                      powder(link)),
              "_edi_atom_site.fract_z_uncertainty is a loop column"),
        "The uncertainty of a fixed coordinate is refused as an item, as it is always a column");

    // A name that says U on a site declared with B values, as in a loop.
    Row site = kSite;
    site.back().first = "U_iso_or_equiv";
    for (const std::string& written :
         {as_loop("_atom_site.", site), as_items("_atom_site.", site)}) {
        CHECK_MESSAGE(holds(refusal(iron("rietveld", written), powder(link)),
                            "the type and the name disagree"),
                      "A U name on a site declared with a B value is refused in both forms");
    }
    site = kSite;
    site[2].second = "Bani";
    const Row tensor{{"id", "Fe"},  {"U_11", "0.01"}, {"U_22", "0.01"}, {"U_33", "0.01"},
                     {"U_12", "0"}, {"U_13", "0"},    {"U_23", "0"}};
    CHECK_MESSAGE(holds(refusal(iron("rietveld", as_items("_atom_site.", site) +
                                                     as_items("_atom_site_aniso.", tensor)),
                                powder(link)),
                        "the type and the name disagree"),
                  "A U tensor on a site declared with a B tensor is refused as items too");
}
