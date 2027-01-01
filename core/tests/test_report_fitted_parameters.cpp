// SPDX-License-Identifier: BSD-3-Clause
// A fitted value stands in the report with its s.u. in the group it belongs to, and no table repeats them all.
#include <doctest/doctest.h>

#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "edi/categories.hpp"
#include "edi/display.hpp"
#include "edi/edit.hpp"
#include "edi/fit_sequence.hpp"
#include "edi/io.hpp"
#include "edi/report_html.hpp"
#include "edi/report_model.hpp"
#include "edi/sharing.hpp"
#include "example_copy.hpp"

namespace {

using edi_tests::ExampleCopy;

edi::Parameter& parameter_of(edi::Project& project, const std::string& name) {
    for (const edi::NamedSlot& slot : edi::named_slots(project))
        if (slot.unique_name == name) return *slot.parameter;
    throw std::logic_error(name);
}

// What the report gives as the s.u. of `name`.
std::string su_cell_of(const edi::Project& project, const std::string& name) {
    for (const edi::ReportParameter& row : edi::build_report(project, {}).parameters)
        if (row.unique_name == name) return row.su_cell;
    return "no row";
}

// Every text of one group of `block`, each once.
std::set<std::string> group_texts(const edi::ReportModel& model, const std::string& block, const std::string& group) {
    std::set<std::string> texts;
    const auto add = [&](const auto& blocks) {
        for (const auto& item : blocks) {
            if (item.id != block) continue;
            for (const edi::ReportCategory& category : item.categories) {
                if (category.id != group) continue;
                for (const auto& row : category.rows) texts.insert(row.text);
                for (const auto& row : category.table.rows) texts.insert(row.begin(), row.end());
            }
        }
    };
    add(model.structures);
    add(model.experiments);
    return texts;
}

// The fitted values of `project` whose text with its s.u. is missing from their group.
std::vector<std::string> missing(const edi::Project& project, const std::set<std::string>& groups) {
    const edi::ReportModel model = edi::build_report(project, {});
    std::vector<std::string> out;
    std::set<std::string> seen;
    for (const edi::ReportParameter& row : model.parameters) {
        if (!row.fitted || !groups.contains(row.category)) continue;
        seen.insert(row.category);
        if (row.text.find('(') == std::string::npos || !group_texts(model, row.datablock, row.category).contains(row.text))
            out.push_back(row.unique_name + " " + row.text);
    }
    for (const std::string& group : groups)
        if (!seen.contains(group)) out.push_back("nothing fitted in " + group);
    return out;
}

// The text of a page without its tags, which align the digits of a column.
std::string plain(const std::string& html) {
    std::string text;
    bool tag = false;
    for (const char c : html) {
        if (c == '<') tag = true;
        else if (c == '>') tag = false;
        else if (!tag) text += c;
    }
    return text;
}

}  // namespace

TEST_CASE("the report has no table of all fitted parameters") {
    const ExampleCopy copy("pd-neut-cwl_lbco-hrpt");
    edi::Project project = edi::load_project(copy.root());
    project.fit();
    const edi::ReportModel model = edi::build_report(project, {});
    REQUIRE(model.fitted);
    for (const std::string& html : {edi::report_html(model), edi::report_static_html(model, 600.0)}) {
        CHECK(html.find(">Fitted parameters</h3>") == std::string::npos);
        CHECK(html.find(">Parameters</h3>") == std::string::npos);
    }
}

TEST_CASE("every fitted value of a magnetic structure stands with its s.u. in its group") {
    for (const auto& [example, groups] :
         {std::pair<const char*, std::set<std::string>>{"pd-neut-cwl_cosio-d20_2k",
                                                        {"atom_site_moment", "magnetic_form_factor", "atom_site"}},
          std::pair<const char*, std::set<std::string>>{"pd-neut-cwl_ceb6-d20", {"iso_magneticmode"}}}) {
        CAPTURE(example);
        const ExampleCopy copy(example);
        edi::Project project = edi::load_project(copy.root());
        project.fit();
        edi::save_project(project, copy.root());
        const edi::Project opened = edi::load_project(copy.root());
        CHECK(missing(opened, groups) == std::vector<std::string>{});
    }
}

TEST_CASE("what a fit varies without a group on its page stands in the report too") {
    const ExampleCopy copy("pd-neut-tof_ho2bacuo5-wish");
    const edi::Project project = edi::load_project(copy.root());
    edi::ReportOptions options;
    options.hidden = {"charts", "correlations", "reflections", "data", "evolution"};
    const edi::ReportModel model = edi::build_report(project, options);
    std::set<std::string> found;
    for (const edi::ReportParameter& row : model.parameters) {
        const std::string name = row.unique_name.substr(row.unique_name.rfind('.') + 1);
        if (!row.free || (row.category != "special_reflection" && name != "extinction")) continue;
        CAPTURE(row.unique_name);
        CHECK(group_texts(model, row.datablock, row.category).contains(row.text));
        found.insert(name);
    }
    CHECK(found == std::set<std::string>{"broad_gauss_sigma_0", "broad_lorentz_gamma_0", "calib_d_to_tof_offset", "extinction"});
}

TEST_CASE("a value fixed after its fit keeps the fit's s.u. in its group and in the app's list") {
    const ExampleCopy copy("pd-neut-cwl_lbco-hrpt");
    edi::Project project = edi::load_project(copy.root());
    project.fit();
    const std::string name = "lbco.atom_site.Co.adp_iso";
    edi::Parameter& value = parameter_of(project, name);
    const std::string cell = su_cell_of(project, name);
    REQUIRE(!cell.empty());
    REQUIRE(value.free.get());
    const std::string text = edi::display_text(value, "iucr_19");
    REQUIRE(text.find('(') != std::string::npos);
    REQUIRE(group_texts(edi::build_report(project, {}), "lbco", "atom_site").contains(text));

    value.free = false;
    edi::save_project(project, copy.root());
    edi::Project opened = edi::load_project(copy.root());
    REQUIRE(parameter_of(opened, name).uncertainty.get().is_none());  // a file writes a fixed value without it
    CHECK(su_cell_of(opened, name) == cell);
    CHECK(group_texts(edi::build_report(opened, {}), "lbco", "atom_site").contains(text));
    CHECK(plain(edi::report_html(edi::build_report(opened, {}))).find(text) != std::string::npos);
    CHECK(plain(edi::report_static_html(edi::build_report(opened, {}), 600.0)).find(text) != std::string::npos);

    // Another number is not the fit's.
    parameter_of(opened, name).value = parameter_of(opened, name).value.get() + 0.1;
    CHECK(su_cell_of(opened, name).empty());
    CHECK(group_texts(edi::build_report(opened, {}), "lbco", "atom_site").size() > 1);
    CHECK_FALSE(group_texts(edi::build_report(opened, {}), "lbco", "atom_site").contains(text));
}

TEST_CASE("the report gives a value without an uncertainty the fit's only while it is fixed") {
    const ExampleCopy copy("pd-neut-cwl_lbco-hrpt");
    edi::Project project = edi::load_project(copy.root());
    project.fit();
    const std::string name = "lbco.atom_site.Co.adp_iso";
    edi::Parameter& typed = parameter_of(project, name);
    const std::string fitted = su_cell_of(project, name);
    REQUIRE(!fitted.empty());
    REQUIRE(typed.free.get());

    // The fitted number typed back.
    typed.uncertainty = crysta::Uncertainty::none();
    CHECK(su_cell_of(project, name).empty());
    typed.free = false;
    CHECK(su_cell_of(project, name) == fitted);
    // Another number.
    typed.value = typed.value.get() + 0.1;
    CHECK(su_cell_of(project, name).empty());
}

TEST_CASE("a value symmetry ties to a fitted one is spelled without an s.u., fixed, saved and opened too") {
    const ExampleCopy copy("pd-neut-cwl_lbco-hrpt");
    edi::Project project = edi::load_project(copy.root());
    project.fit();
    // The s.u. the app's table spells for `name`; the report has no row for a tied value.
    const auto spelled = [](edi::Project& shown, const std::string& name) {
        const std::set<std::string> marked = edi::marked_now(shown);
        const edi::Parameter& parameter = parameter_of(shown, name);
        const auto marks = [&marked]() -> const auto& { return marked; };
        const double su = edi::table_uncertainty(shown, parameter, name, marks).value_or(0.0);
        return edi::table_spelling(parameter, su, shown.su_rule).su;
    };
    const std::string fitted = spelled(project, "lbco.cell.length_a");
    REQUIRE(!fitted.empty());
    REQUIRE(parameter_of(project, "lbco.cell.length_b").uncertainty.get().value_or(0.0) > 0.0);
    CHECK(spelled(project, "lbco.cell.length_b").empty());

    parameter_of(project, "lbco.cell.length_a").free = false;
    CHECK(spelled(project, "lbco.cell.length_a") == fitted);
    CHECK(spelled(project, "lbco.cell.length_b").empty());

    edi::save_project(project, copy.root());
    edi::Project opened = edi::load_project(copy.root());
    CHECK(spelled(opened, "lbco.cell.length_a") == fitted);
    CHECK(spelled(opened, "lbco.cell.length_b").empty());
}

TEST_CASE("every member of a shared group keeps the fit's s.u. once it is fixed, saved and opened") {
    const ExampleCopy copy("pd-neut-tof_ferrite-austenite-beer_joint");
    edi::Project project = edi::load_project(copy.root());
    const std::string one = "expt_s2.instrument_profile.broad_gauss_sigma_0";
    const std::string other = "expt_n2.instrument_profile.broad_gauss_sigma_0";
    edi::set_parametric_shared(project, parameter_of(project, one), true);
    project.fit_joint();
    // One row of the list stands for both.
    REQUIRE((project.fit_result.member(one) == nullptr) != (project.fit_result.member(other) == nullptr));
    const std::string fitted = su_cell_of(project, one);
    REQUIRE(!fitted.empty());

    REQUIRE(edi::set_group_free(project, parameter_of(project, one), false));
    edi::save_project(project, copy.root());
    const edi::Project opened = edi::load_project(copy.root());
    CHECK(su_cell_of(opened, one) == fitted);
    CHECK(su_cell_of(opened, other) == fitted);
}
