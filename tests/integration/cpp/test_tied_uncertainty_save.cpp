// SPDX-License-Identifier: BSD-3-Clause
// What symmetry sets has the uncertainty that follows from its source, in the open project, after a save and in the
// reopened files alike (ADR-0152). For a length or a displacement equal to its source it is the source's own number.
#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "edi/edit.hpp"
#include "edi/io.hpp"
#include "edi/model.hpp"
#include "edi/symmetry.hpp"

namespace {
namespace fs = std::filesystem;

struct Scratch {
    fs::path path = fs::temp_directory_path() /
                    ("edi-tied-uncertainty-" +
                     std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Scratch() { fs::create_directory(path); }
    ~Scratch() { fs::remove_all(path); }
};

// The measured cubic La0.5Ba0.5CoO3 pattern with `structure` in place of its structure, and nothing free in it.
edi::Project measured_with(const Scratch& scratch, const std::string& structure) {
    const auto source = fs::path(__FILE__).parent_path() / "../../fixtures/constraint_samples/lbco-hrpt";
    const auto input = scratch.path / "input";
    fs::copy(source, input, fs::copy_options::recursive);
    std::ofstream(input / "structures/lbco.edi") << "data_lbco\n_edi.schema_version 2\n" << structure;
    std::ofstream(input / "analysis/analysis.edi")
        << "_edi.schema_version 2\n_fitting_mode.type single\n_minimizer.type crysta\n";
    auto project = edi::load_project(input.string());
    for (const auto& entry : edi::parameter_entries(project)) {
        if (entry.parameter != nullptr) entry.parameter->free = false;
    }
    return project;
}

const std::string sites = R"(
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
La La 0 0 0 1 0.5 Biso
Co Co 0.5 0.5 0.5 1 0.5 Biso
)";

std::string cell(const std::string& group) {
    return "_cell.length_a 3.89\n_cell.length_b 3.89\n_cell.length_c 3.89\n"
           "_cell.angle_alpha 90\n_cell.angle_beta 90\n_cell.angle_gamma 90\n"
           "_space_group.name_h_m \"" + group + "\"\n";
}

// An edit as the app and Python make it: written, then what symmetry sets follows, its uncertainty included.
void apply(edi::Project& project, edi::Edit edit) {
    edit();
    REQUIRE_MESSAGE(edi::apply_relations(project), "What symmetry sets follows the edit");
}

using Values = std::vector<const edi::Parameter*>;

// The first is the source; each of the others equals it by symmetry.
void check_tied(const Values& values, const std::string& when) {
    const auto& source = values.front()->uncertainty.get();
    REQUIRE_MESSAGE(source.is_known(), "The fitted source has a known uncertainty " << when);
    CHECK_MESSAGE(*source > 0, "The fitted source has a positive uncertainty " << when);
    for (std::size_t at = 1; at < values.size(); ++at) {
        const auto& tied = values[at]->uncertainty.get();
        CAPTURE(at);
        CHECK_MESSAGE(values[at]->value.get() == values.front()->value.get(),
                      "A value equal to its source by symmetry follows it " << when);
        REQUIRE_MESSAGE(tied.is_known(), "The tied value has the uncertainty that follows from its source " << when);
        CHECK_MESSAGE(*tied == doctest::Approx(*source).epsilon(1e-9),
                      "A value equal to its source has the source's own uncertainty " << when);
    }
}

// A number typed over a fitted one has no uncertainty, and nothing that follows from it has one (ADR-0152).
void check_typed(const Values& values, const std::string& when) {
    for (std::size_t at = 0; at < values.size(); ++at) {
        CAPTURE(at);
        CHECK_MESSAGE(values[at]->value.get() == values.front()->value.get(),
                      "A value equal to its source by symmetry follows it " << when);
        CHECK_MESSAGE(values[at]->uncertainty.get().is_none(),
                      "A typed value and what follows from it have no uncertainty " << when);
    }
}

template <typename Read>
void check_typed_saves(const edi::Project& edited, const Scratch& scratch, const Read& read) {
    edi::Project open(edited);
    const auto folder = scratch.path / "with its source typed";
    fs::create_directory(folder);
    edi::save_project(open, folder.string());
    edi::adopt_saved_project(open, folder.string());
    check_typed(read(open), "after the save");
    edi::Project reopened = edi::load_project(folder.string());
    check_typed(read(reopened), "after reopening");
}

// Saved both ways: over its own files, as Python and the command line do, and from a copy whose settled state the
// open project then takes, as the app does.
template <typename Read>
void check_saves(const edi::Project& fitted, const Scratch& scratch, const std::string& state, const Read& read) {
    INFO("Saved " << state);
    for (const bool through_copy : {false, true}) {
        CAPTURE(through_copy);
        edi::Project open(fitted);
        const auto folder = scratch.path / (state + (through_copy ? " as the app" : " directly"));
        fs::create_directory(folder);
        const double before = *read(open).front()->uncertainty.get();
        if (through_copy) {
            edi::Project staged(open);
            edi::save_project(staged, folder.string());
            edi::adopt_saved_project(staged, folder.string());
            edi::adopt_settled_project(open, staged);
        } else {
            edi::save_project(open, folder.string());
            edi::adopt_saved_project(open, folder.string());
        }
        check_tied(read(open), "after the save");
        // A save rounds an uncertainty to the two digits its file states, so by at most one part in twenty.
        CHECK_MESSAGE(*read(open).front()->uncertainty.get() == doctest::Approx(before).epsilon(0.05),
                      "The save keeps the source's uncertainty to the digits its file states");
        edi::Project reopened = edi::load_project(folder.string());
        check_tied(read(reopened), "after reopening");
        CHECK_MESSAGE(*read(reopened).front()->uncertainty.get() == *read(open).front()->uncertainty.get(),
                      "The open project and its reopened files state the same uncertainty");
    }
}
}  // namespace

TEST_CASE("A cubic cell keeps its tied uncertainties on save and drops them when its length is typed") {
    const Scratch scratch;
    auto project = measured_with(scratch, cell("P m -3 m") + sites);
    const auto lengths = [](edi::Project& from) {
        auto& cell = from.structure().cell;
        return Values{&cell.length_a, &cell.length_b, &cell.length_c};
    };
    project.structure().cell.length_a.free = true;
    REQUIRE_MESSAGE(!project.fit().values.empty(), "The one cell length is fitted to the measured pattern");
    check_tied(lengths(project), "after the fit");
    check_saves(project, scratch, "as fitted", lengths);

    auto& a = project.structure().cell.length_a;
    apply(project, edi::Edit::value(a, a.value.get() + 0.001));
    check_typed(lengths(project), "after its source is typed");
    check_typed_saves(project, scratch, lengths);
}

TEST_CASE("A tied displacement component keeps its uncertainty on save and drops it when its source is typed") {
    const Scratch scratch;
    auto project = measured_with(scratch, cell("P m -3 m") + sites + R"(O O 0 0.5 0.5 1 0.0063 Uani

loop_
_atom_site_aniso.id
_atom_site_aniso.adp_11
_atom_site_aniso.adp_22
_atom_site_aniso.adp_33
_atom_site_aniso.adp_12
_atom_site_aniso.adp_13
_atom_site_aniso.adp_23
O 0.0063 0.0063 0.0063 0 0 0
)");
    // The site 0,1/2,1/2 has the fourfold axis along a, so its second and third components are equal.
    const auto components = [](edi::Project& from) {
        auto& row = *from.structure().atom_site_aniso[0];
        return Values{&row.adp_22, &row.adp_33};
    };
    project.structure().atom_site_aniso[0]->adp_22.free = true;
    REQUIRE_MESSAGE(!project.fit().values.empty(), "The one displacement component is fitted to the measured pattern");
    check_tied(components(project), "after the fit");
    check_saves(project, scratch, "as fitted", components);
    auto& source = project.structure().atom_site_aniso[0]->adp_22;
    apply(project, edi::Edit::value(source, source.value.get() + 0.0005));
    check_typed(components(project), "after its source is typed");
    check_typed_saves(project, scratch, components);
}

TEST_CASE("A length that a new space group ties after a fit saves with its source's uncertainty") {
    const Scratch scratch;
    auto project = measured_with(scratch, cell("P 4/m m m") + sites);
    auto& lengths = project.structure().cell;
    lengths.length_a.free = true;
    REQUIRE_MESSAGE(!project.fit().values.empty(), "The tetragonal length a is fitted to the measured pattern");
    CHECK_MESSAGE(lengths.length_c.uncertainty.get().is_none(), "The fixed tetragonal length c has no uncertainty");
    apply(project, edi::Edit::space_group_name(project.structure().space_group, "P m -3 m"));
    CHECK_MESSAGE(lengths.length_c.value.get() == lengths.length_a.value.get(), "The cubic group makes c equal to a");
    check_saves(project, scratch, "in the new space group", [](edi::Project& from) {
        auto& cell = from.structure().cell;
        return Values{&cell.length_a, &cell.length_b, &cell.length_c};
    });
}
