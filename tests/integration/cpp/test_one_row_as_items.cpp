// SPDX-License-Identifier: BSD-3-Clause
// A table of one row may be written as plain items (CIF 1.1): the same data as a loop of that row.
// So edi has to read both forms alike, or refuse the items by name; it must never drop them. All
// expected values are the typed ones.
#include <doctest/doctest.h>

#include <algorithm>
#include <exception>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "edi/edit.hpp"
#include "edi/history.hpp"
#include "edi/io.hpp"
#include "edi/model.hpp"

namespace {

namespace fs = std::filesystem;
using Row = std::vector<std::pair<std::string, std::string>>;

std::string items(const std::string& category, const Row& row) {
    std::string text;
    for (const auto& [name, value] : row) text += category + name + " " + value + "\n";
    return text;
}

std::string loop(const std::string& category, const Row& row) {
    std::string names = "loop_\n";
    std::string cells;
    for (const auto& [name, value] : row) {
        names += category + name + "\n";
        cells += value + " ";
    }
    return names + cells + "\n";
}

const std::string kSchema = "_edi.schema_version 3\n";
const std::string kNewSchema = "_edi.schema_version 5\n";
const std::string kCell =
    "_cell.length_a 4\n_cell.length_b 4\n_cell.length_c 4\n"
    "_cell.angle_alpha 90\n_cell.angle_beta 90\n_cell.angle_gamma 90\n";
const std::string kCubic = "_space_group.name_h_m \"P m -3 m\"\n";

std::string site(const std::string& adp_type) {
    return loop("_atom_site.", {{"id", "Fe"},
                                {"type_symbol", "Fe"},
                                {"adp_type", adp_type},
                                {"fract_x", "0"},
                                {"fract_y", "0"},
                                {"fract_z", "0"},
                                {"occupancy", "1"},
                                {"adp_iso", "0.5"}});
}
const std::string kIron = "data_iron\n" + kSchema + kCell + kCubic + site("Biso");
const std::string kMagnetic =
    "data_iron\n" + kSchema + kCell + site("Biso") +
    loop("_space_group_symop_magn_operation.", {{"id", "1"}, {"xyz", "x,y,z,+1"}});

const std::string kNeutron =
    "_experiment_type.radiation_probe neutron\n_experiment_type.scattering_type bragg\n"
    "_experiment_type.beam_mode \"constant wavelength\"\n";
std::string powder(const std::string& schema, const std::string& phase) {
    return "data_bank\n" + schema + "_experiment_type.sample_form powder\n" + kNeutron +
           "_peak_profile.function cwl_tch_pseudo_voigt\n_peak_profile.cutoff_widths 20\n"
           "_instrument_profile.broad_gauss_u 0\n_instrument_profile.broad_gauss_v 0\n"
           "_instrument_profile.broad_gauss_w 0.1()\n_instrument_profile.broad_lorentz_x 0\n"
           "_instrument_profile.broad_lorentz_y 0\n_instrument.setup_wavelength 2\n"
           "_instrument.calib_twotheta_offset 0\n" +
           phase +
           // Around the reflection (1 0 0), at 2 asin(2 / (2 * 4)) = 28.96 degrees.
           "loop_\n_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n"
           "28 2 1\n28.4 9 1\n28.7 30 1\n29 50 1\n29.3 31 1\n29.6 9 1\n30 2 1\n";
}
const Row kPhase{{"structure_id", "iron"}, {"scale", "1()"}};
const std::string kLinked = loop("_linked_structure.", kPhase);

std::string crystal(const std::string& phase, const std::string& reflections) {
    return "data_bank\n" + kSchema + "_experiment_type.sample_form \"single crystal\"\n" +
           kNeutron + "_instrument.setup_wavelength 1\n" + phase + reflections;
}
const Row kReflection{{"index_h", "1"},
                      {"index_k", "0"},
                      {"index_l", "0"},
                      {"intensity_meas", "10"},
                      {"intensity_meas_su", "1"}};
const std::string kReflections = loop("_refln.", kReflection);

// Free: the Gaussian width W and the scale. The one constraint ties the first to the second.
const std::string kAliases =
    "loop_\n_alias.id\n_alias.parameter_unique_name\n"
    "width bank.instrument_profile.broad_gauss_w\nscale bank.linked_structure.iron.scale\n";
const Row kTie{{"id", "tie"}, {"expression", "\"width = 0.6 * scale\""}};

// A project folder with the given analysis and report, removed at the end with what was saved
// beside it.
class Folder {
   public:
    explicit Folder(const std::string& analysis, const std::string& report = {}) {
        std::random_device random;
        root_ = fs::temp_directory_path() /
                ("edi-one-row-" + std::to_string(random()) + std::to_string(random()));
        put("project.edi", kSchema + "_metadata.name rows\n");
        put("analysis/analysis.edi", kSchema + analysis);
        put("reports/report.edi", kSchema + report);
        put("structures/iron.edi", kIron);
        put("experiments/bank.edi", powder(kSchema, kLinked));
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

   private:
    void put(const std::string& name, const std::string& text) const {
        fs::create_directories((root_ / name).parent_path());
        std::ofstream(root_ / name, std::ios::binary) << text;
    }
    fs::path root_;
};

template <typename Read>
std::string refusal(const Read& read) {
    try {
        (void)read();
    } catch (const std::exception& error) {
        return error.what();
    }
    return "opens";
}
std::string structure_refusal(const std::string& text) {
    return refusal([&text] { return edi::structure_from_edi_text(text); });
}
std::string experiment_refusal(const std::string& text) {
    return refusal([&text] { return edi::experiment_from_edi_text(text); });
}
std::string analysis_refusal(const std::string& text) {
    const Folder folder(text);
    return refusal([&folder] { return folder.load(); });
}
bool holds(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

}  // namespace

TEST_CASE("a constraint given as items ties its parameter in the fit, and a save keeps it") {
    const Folder folder(kAliases + items("_constraint.", kTie));
    edi::Project project = folder.load();
    REQUIRE_MESSAGE(project.constraints.size() == 1,
                    "The one constraint written as items is read");
    CHECK_MESSAGE(project.constraints[0]->id.value() == "tie",
                  "The constraint keeps the name typed as an item");
    CHECK_MESSAGE(project.constraints[0]->expression.value() == "width = 0.6 * scale",
                  "The constraint keeps the expression typed as an item");

    (void)project.fit();
    // Of the two parameters marked free, the scale alone is fitted; the width follows it.
    CHECK_MESSAGE(project.fit_result.n_free_parameters == 1,
                  "Only the scale is fitted, as the constraint gives the width");
    const auto& bank = *project.experiments[0];
    CHECK_MESSAGE(bank.peak.broad_gauss_w->value.get() ==
                      doctest::Approx(0.6 * bank.linked_structures[0]->scale.value.get()),
                  "The width still follows the scale after the fit");

    edi::save_project(project, folder.beside());
    const edi::Project again = edi::load_project(folder.beside(), [](const std::string&) {});
    REQUIRE_MESSAGE(again.constraints.size() == 1,
                    "The saved project opens with its one constraint");
    CHECK_MESSAGE(again.constraints[0]->expression.value() == "width = 0.6 * scale",
                  "The saved constraint keeps its expression");
}

TEST_CASE("one row of each category of the analysis and the report may stand as items") {
    const std::string analysis =
        "_fit_result.result_kind deterministic\n_fit_result.success "
        "true\n_sequential_fit.data_dir scan\n" +
        items("_alias.", {{"id", "width"},
                          {"parameter_unique_name", "bank.instrument_profile.broad_gauss_w"}}) +
        items("_joint_fit.", {{"experiment_id", "bank"}, {"weight", "0.25"}}) +
        items("_fit_parameter.",
              {{"id", "bank.broad_gauss_w"}, {"start_value", "0.3"}, {"start_uncertainty", "."}}) +
        items("_fit_parameter_correlation.",
              {{"id", "1"},
               {"source_kind", "deterministic"},
               {"parameter_unique_name_i", "bank.instrument_profile.broad_gauss_w"},
               {"parameter_unique_name_j", "bank.linked_structure.iron.scale"},
               {"correlation", "0.7"}}) +
        items("_fit_result_bank.",
              {{"experiment_id", "bank"}, {"n_data_points", "7"}, {"prof_wr_factor", "0.12"}}) +
        items("_fit_result_phase.",
              {{"experiment_id", "bank"}, {"structure_id", "iron"}, {"bragg_r_factor", "0.04"}}) +
        items("_sequential_fit_extract.", {{"id", "t"},
                                           {"target", "temperature"},
                                           {"pattern", "T(.*)K"},
                                           {"required", "false"}}) +
        items("_sequential_fit_experiment.",
              {{"experiment_id", "bank"}, {"file_pattern", "a*.dat"}}) +
        items("_parametric_fit_shared.", {{"parameter_unique_name", "iron.cell.length_a"}}) +
        items("_experiment_set.", {{"id", "all"}, {"template_experiment_id", "bank"}}) +
        items("_experiment_set_member.", {{"experiment_id", "bank"}, {"set_id", "all"}});
    const Folder folder(analysis,
                        items("_report_file.", {{"name", "a.html"},
                                                {"format", "html"},
                                                {"saved", "2026-12-24T01:00:00Z"},
                                                {"project_last_modified", "2026-12-24T01:00:00Z"},
                                                {"digest", "abc"}}));
    const edi::Project project = folder.load();
    const auto& bank = *project.experiments[0];
    REQUIRE_MESSAGE(project.aliases.size() == 1, "The one alias written as items is read");
    CHECK_MESSAGE(project.aliases[0]->id.value() == "width",
                  "The alias keeps the name typed as an item");
    CHECK_MESSAGE(bank.dataset_weight == 0.25,
                  "The weight of the pattern in the joint fit is the typed one");
    CHECK_MESSAGE(bank.peak.broad_gauss_w->start_value.get().value_or(0) == 0.3,
                  "The start value of the fitted parameter is the typed one");
    // A bare `.` is no uncertainty, not the number 0.
    CHECK_FALSE_MESSAGE(bank.peak.broad_gauss_w->start_uncertainty.get().has_value(),
                        "A bare point means no start uncertainty, not the number 0");
    REQUIRE_MESSAGE(project.fit_result.correlations.size() == 1,
                    "The one correlation written as items is read");
    CHECK_MESSAGE(project.fit_result.correlations[0]->correlation.get() == 0.7,
                  "The correlation has the value typed as an item");
    CHECK_MESSAGE(bank.fit_n_data_points == 7,
                  "The number of points in the result is the typed one");
    CHECK_MESSAGE(bank.linked_structures[0]->fit_bragg_r_factor == 0.04,
                  "The Bragg R factor of the structure is the typed one");
    const edi::SequentialFitConfig& scan = project.sequential_fit;
    REQUIRE_MESSAGE(scan.extract.size() == 1, "The one rule that reads a scan value is read");
    CHECK_MESSAGE(scan.extract[0]->pattern.value() == "T(.*)K",
                  "The rule keeps the pattern typed as an item");
    CHECK_FALSE_MESSAGE(scan.extract[0]->required.get(), "The rule is optional, as its item says");
    REQUIRE_MESSAGE(scan.experiments.size() == 1, "The one experiment of the scan is read");
    CHECK_MESSAGE(scan.experiments[0]->file_pattern.value() == "a*.dat",
                  "The file pattern of the scan's experiment is the typed one");
    REQUIRE_MESSAGE(scan.shared.size() == 1, "The one shared parameter of the scan is read");
    REQUIRE_MESSAGE(project.experiment_sets.size() == 1, "The one set of experiments is read");
    CHECK_MESSAGE(project.experiment_sets[0]->template_experiment_id.value() == "bank",
                  "The set keeps the template experiment typed as an item");
    REQUIRE_MESSAGE(project.experiment_set_members.size() == 1,
                    "The one member of the set is read");
    CHECK_MESSAGE(project.experiment_set_members[0]->set_id.value() == "all",
                  "The member names the set typed as an item");
    REQUIRE_MESSAGE(project.report_files.size() == 1,
                    "The one report file written as items is read");
    CHECK_MESSAGE(project.report_files[0]->digest.value() == "abc",
                  "The report file keeps the digest typed as an item");
}

TEST_CASE("one row of each category of a structure or an experiment may stand as items") {
    const edi::Structure plain = edi::structure_from_edi_text(
        kIron + items("_scattering_length.", {{"type_symbol", "Fe"}, {"length_fm", "5.5"}}) +
        items("_geom_bond_rule.", {{"element_1", "Fe"},
                                   {"element_2", "Fe"},
                                   {"min_distance", "1"},
                                   {"max_distance", "3"},
                                   {"enabled", "true"}}));
    REQUIRE_MESSAGE(plain.scattering_lengths_fm->size() == 1,
                    "The one scattering length written as items is read");
    CHECK_MESSAGE(plain.scattering_lengths_fm->at("Fe") == 5.5,
                  "The scattering length of iron is the typed one");
    REQUIRE_MESSAGE(plain.geom.bond_rules->size() == 1,
                    "The one bond rule written as items is read");
    CHECK_MESSAGE(plain.geom.bond_rules->begin()->second.max_distance == 3.0,
                  "The longest bond of the rule is the typed one");

    const edi::Structure tensor = edi::structure_from_edi_text(
        "data_iron\n" + kSchema + kCell + "_space_group.name_h_m \"P 1\"\n" + site("Bani") +
        items("_atom_site_aniso.", {{"id", "Fe"},
                                    {"adp_11", "1"},
                                    {"adp_22", "2"},
                                    {"adp_33", "9"},
                                    {"adp_12", "0"},
                                    {"adp_13", "0"},
                                    {"adp_23", "0"}}));
    REQUIRE_MESSAGE(tensor.atom_site_aniso.size() == 1,
                    "The one displacement tensor written as items is read");
    CHECK_MESSAGE(tensor.atom_site_aniso[0]->adp_33.value.get() == 9.0,
                  "The tensor holds the component typed as an item");

    const edi::Structure magnetic = edi::structure_from_edi_text(
        kMagnetic +
        items("_atom_site_moment.", {{"label", "Fe"},
                                     {"crystalaxis_x", "0"},
                                     {"crystalaxis_y", "0"},
                                     {"crystalaxis_z", "2"}}) +
        items("_magnetic_form_factor.", {{"type_symbol", "Fe"}, {"ion", "Fe3+"}}) +
        items("_atom_type_scat.", {{"symbol", "Fe"},
                                   {"neutron_magnetic_j0_A1", "0.4"},
                                   {"neutron_magnetic_j0_a2", "10"},
                                   {"neutron_magnetic_j0_B1", "0.3"},
                                   {"neutron_magnetic_j0_b2", "5"},
                                   {"neutron_magnetic_j0_C1", "0.2"},
                                   {"neutron_magnetic_j0_c2", "2"},
                                   {"neutron_magnetic_j0_D", "0.1"},
                                   {"neutron_magnetic_source", "''"}}) +
        items("_parent_propagation_vector.", {{"id", "k1"}, {"kxkykz", "0,0,0"}}) +
        items("_space_group_magn_transforms.",
              {{"id", "7"}, {"Pp_abc", "a,b,c;0,0,0"}, {"source", "BNS"}}) +
        items("_irrep_", {{"id", "GM1+"}, {"dimension", "1"}}));
    REQUIRE_MESSAGE(magnetic.atom_site_moment.size() == 1,
                    "The one magnetic moment written as items is read");
    CHECK_MESSAGE(magnetic.atom_site_moment[0]->crystalaxis_z.value.get() == 2.0,
                  "The moment has the component typed as an item");
    REQUIRE_MESSAGE(magnetic.magnetic_form_factors.size() == 1,
                    "The one magnetic form factor written as items is read");
    CHECK_MESSAGE(magnetic.magnetic_form_factors[0]->ion.value() == "Fe3+",
                  "The form factor names the ion typed as an item");
    REQUIRE_MESSAGE(magnetic.magnetic->radial_coefficients.size() == 1,
                    "The one row of magnetic scattering coefficients is read");
    CHECK_MESSAGE(magnetic.magnetic->radial_coefficients[0].second.source == "''",
                  "The quoted empty source of the coefficients stays as it is written");
    REQUIRE_MESSAGE(magnetic.magnetic->propagation_vectors.size() == 1,
                    "The one propagation vector written as items is read");
    CHECK_MESSAGE(magnetic.magnetic->propagation_vectors[0].second == "0,0,0",
                  "The propagation vector has the components typed as an item");
    REQUIRE_MESSAGE(magnetic.magnetic->transforms.size() == 1,
                    "The one transform to the magnetic group is read");
    CHECK_MESSAGE(magnetic.magnetic->transforms[0].first == "7",
                  "The transform keeps the name typed as an item");
    REQUIRE_MESSAGE(magnetic.magnetic->irrep_rows.size() == 1,
                    "The one irreducible representation written as items is read");
    CHECK_MESSAGE(magnetic.magnetic->irrep_rows[0].first == "GM1+",
                  "The representation keeps the name typed as an item");

    const Row region{{"start", "1"}, {"end", "2.5"}, {"axis", "d_spacing"}, {"id", "low"}};
    const edi::BraggPdExperiment measured = edi::experiment_from_edi_text(
        crystal(kLinked, kReflections) + items("_excluded_region.", region) +
        items("_excluded_reflection.", {{"index_h", "2"}, {"index_k", "1"}, {"index_l", "0"}}));
    REQUIRE_MESSAGE(measured.excluded_regions.size() == 1,
                    "The one excluded region written as items is read");
    CHECK_MESSAGE(measured.excluded_regions[0]->id.value() == "low",
                  "The excluded region keeps the name typed as an item");
    CHECK_MESSAGE(measured.excluded_regions[0]->second.get() == 2.5,
                  "The excluded region ends where its item says");
    REQUIRE_MESSAGE(measured.excluded_reflections.size() == 1,
                    "The one excluded reflection written as items is read");
    CHECK_MESSAGE(measured.excluded_reflections[0]->index_h.get() == 2,
                  "The excluded reflection has the index typed as an item");
}

TEST_CASE("a row that came as items is edited, undone and redone as any other") {
    const Folder folder(kAliases + items("_constraint.", kTie));
    edi::Project project = folder.load();
    REQUIRE_MESSAGE(project.constraints.size() == 1,
                    "The constraint written as items is read before it is edited");
    const auto change = [&project](const edi::Edit& edit) {
        const edi::Capture before = edi::capture(project, edi::Footprint::relations());
        edit();
        return edi::changed_slots(before, edi::capture(project, edi::Footprint::relations()));
    };
    const auto named = [&project] {
        return project.constraints.size() == 1 ? project.constraints[0]->id.value() : "";
    };

    const auto renamed = change(edi::Edit::rename_constraint(*project.constraints[0], "tied"));
    CHECK_MESSAGE(named() == "tied", "The rename gives the constraint its new name");
    const auto erased = change(edi::Edit::erase_constraint(project, 0));
    CHECK_MESSAGE(project.constraints.empty(), "The delete takes the one constraint away");
    edi::restore_slots(project, erased, edi::Side::Before, edi::link_folder(project));
    CHECK_MESSAGE(named() == "tied", "Undo of the delete brings the renamed constraint back");
    edi::restore_slots(project, renamed, edi::Side::Before, edi::link_folder(project));
    CHECK_MESSAGE(named() == "tie", "Undo of the rename brings the first name back");
    CHECK_MESSAGE(project.constraints[0]->expression.value() == "width = 0.6 * scale",
                  "Undo keeps the expression the items gave");
    edi::restore_slots(project, renamed, edi::Side::After, edi::link_folder(project));
    CHECK_MESSAGE(named() == "tied", "Redo of the rename gives the new name again");
}

TEST_CASE(
    "items that are not one whole row, or of a category that is always a loop, refuse with their "
    "name") {
    // Two constraints as items: a loop holds them.
    CHECK_MESSAGE(
        holds(analysis_refusal(
                  "_constraint.expression \"a = 1\"\n_constraint.expression \"b = 2\"\n"),
              "_constraint.expression is given twice"),
        "Two constraints as items are refused, as only a loop holds two rows");
    CHECK_MESSAGE(holds(analysis_refusal("_constraint.id tie\n"),
                        "_constraint.id is given without _constraint.expression"),
                  "A constraint without its expression is refused by the item it has");
    // The words fit a row of items and a loop.
    const Row half{{"id", "width"}};
    for (const std::string& written : {loop("_alias.", half), items("_alias.", half)}) {
        CHECK_MESSAGE(
            holds(analysis_refusal(written),
                  "a row or loop is missing required column _alias.parameter_unique_name"),
            "A row without a required value is refused in the same words for items and a loop");
    }
    // A loop and items of one category: the id would be lost.
    CHECK_MESSAGE(
        holds(analysis_refusal(
                  kAliases +
                  "loop_\n_constraint.expression\n\"width = 0.6 * scale\"\n_constraint.id tie\n"),
              "_constraint.id is an item beside a loop"),
        "An item beside the loop of its category is refused, as its value would be lost");
    CHECK_MESSAGE(holds(experiment_refusal(powder(kSchema, kLinked) + "_excluded_region.end 29\n"),
                        "_excluded_region.end is given without _excluded_region.start"),
                  "The end of an excluded region without its start is refused");

    // One operation as an item does not make a structure magnetic.
    CHECK_MESSAGE(
        holds(structure_refusal(kIron + "_space_group_symop_magn_operation.xyz x,y,z,+1\n"),
              "_space_group_symop_magn_operation.xyz is a loop column"),
        "One symmetry operation as an item is refused and makes no structure magnetic");
    CHECK_MESSAGE(
        holds(structure_refusal(kMagnetic + "_space_group_symop_magn_centering.xyz x,y,z,+1\n"),
              "_space_group_symop_magn_centering.xyz is a loop column"),
        "A magnetic centring as an item is refused, as it is always a loop");
    CHECK_MESSAGE(holds(structure_refusal("data_iron\n" + kSchema + kCell + kCubic +
                                          "_structure.calc_method le_bail\n_atom_site.id Fe\n"),
                        "missing required column _atom_site.type_symbol"),
                  "An atom site without its element is refused by the missing name");
    // A U name for the tensor of a site declared with B values, as in a loop.
    const Row tensor{{"id", "Fe"},  {"U_11", "0.01"}, {"U_22", "0.01"}, {"U_33", "0.01"},
                     {"U_12", "0"}, {"U_13", "0"},    {"U_23", "0"}};
    for (const std::string& written :
         {loop("_atom_site_aniso.", tensor), items("_atom_site_aniso.", tensor)}) {
        CHECK_MESSAGE(
            holds(structure_refusal("data_iron\n" + kSchema + kCell +
                                    "_space_group.name_h_m \"P 1\"\n" + site("Bani") + written),
                  "the type and the name disagree"),
            "U names on a site declared with B values are refused, as items and as a loop");
    }
    const std::string separate =
        powder(kNewSchema, kLinked) + "_peak_profile.width_model separate\n";
    CHECK_MESSAGE(
        holds(experiment_refusal(separate + items("_microstructure.", {{"structure_id", "iron"},
                                                                       {"size_model", "isotropic"},
                                                                       {"size_lorentz", "0.1"}})),
              "_microstructure.structure_id must be in a phase loop"),
        "Size values of one phase as items are refused, as they belong in a phase loop");
    CHECK_MESSAGE(holds(experiment_refusal(separate + "_microstructure_shape.shape ellipsoid\n"),
                        "_microstructure_shape.shape must be in a phase loop"),
                  "The shape of one phase as an item is refused, as it belongs in a phase loop");
}
