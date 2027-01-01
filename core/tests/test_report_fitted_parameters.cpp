// SPDX-License-Identifier: BSD-3-Clause
// The report lists the fitted parameters after the fit result, in the columns of the app's Analysis table, in its web
// page, its PDF and a notebook's fit results alike.
#include <doctest/doctest.h>

#include <cstddef>
#include <set>
#include <stdexcept>
#include <string>

#include "edi/categories.hpp"
#include "edi/display.hpp"
#include "edi/fit_sequence.hpp"
#include "edi/io.hpp"
#include "edi/report_html.hpp"
#include "edi/report_model.hpp"
#include "edi/sharing.hpp"
#include "example_copy.hpp"

namespace {

using edi_tests::ExampleCopy;

// The text of `html` from the heading "Fitted parameters" up to the next one, a cell to a line; empty without it.
std::string fitted_section(const std::string& page) {
    const std::string html = edi_tests::replaced(page, "<wbr>", "");  // where a long name may break
    const auto heading = html.find(">Fitted parameters</h3>");
    if (heading == std::string::npos) return {};
    const auto from = html.find("</h3>", heading) + 5;
    std::string text;
    bool tag = false;
    for (const char c : html.substr(from, html.find("<h", from) - from)) {
        if (c == '<') tag = true;
        else if (c == '>') { tag = false; if (!text.empty() && text.back() != '\n') text += '\n'; }
        else if (!tag && c != '\n') text += c;
    }
    return '\n' + text;
}

std::size_t count(const std::string& text, const std::string& part) {
    std::size_t found = 0;
    for (std::size_t at = text.find(part); at != std::string::npos; at = text.find(part, at + 1)) ++found;
    return found;
}

}  // namespace

TEST_CASE("a report lists the fitted parameters after a fit only") {
    const ExampleCopy copy("pd-neut-cwl_lbco-hrpt");
    edi::Project project = edi::load_project(copy.root());
    edi::ReportModel model = edi::build_report(project, {});
    REQUIRE_FALSE(model.fitted);
    CHECK(fitted_section(edi::report_html(model)).empty());
    CHECK(fitted_section(edi::report_static_html(model, 600.0)).empty());

    project.fit();
    model = edi::build_report(project, {});
    REQUIRE(model.fitted);
    edi::ReportView fit_results;
    fit_results.kind = edi::ReportViewKind::FitResults;
    for (const std::string& html : {edi::report_html(model), edi::report_static_html(model, 600.0),
                                    edi::report_view_html(model, fit_results)}) {
        CAPTURE(html.size());
        CHECK(count(html, ">Fitted parameters</h3>") == 1);
        CHECK(html.find(">Fit result</h3>") < html.find(">Fitted parameters</h3>"));
        const std::string text = fitted_section(html);
        CAPTURE(text);
        CHECK(text.find("\n#\nname\nstart\nvalue\ns.u.\nchange\nmin\nmax\n") != std::string::npos);
        CHECK(text.find("\nlbco \u00B7 Co B iso\n") != std::string::npos);
        CHECK(text.find("\n\u221257.4%\n0\n10\n") != std::string::npos);
        CHECK(text.find("\n+178.2%\n0\n10\n") != std::string::npos);
        CHECK(count(text, "\n-inf\ninf\n") == 11);
    }
}

TEST_CASE("the report of a joint fit tells two patterns' parameters apart") {
    const ExampleCopy copy("pd-neut-tof_ferrite-austenite-beer_joint");
    edi::Project project = edi::load_project(copy.root());
    project.fit_joint();
    const edi::ReportModel model = edi::build_report(project, {});
    for (const std::string& html : {edi::report_html(model), edi::report_static_html(model, 600.0)}) {
        const std::string text = fitted_section(html);
        CHECK(count(text, "\nexpt_n2 \u00B7 TOF offset\n") == 1);
        CHECK(count(text, "\nexpt_s2 \u00B7 TOF offset\n") == 1);
        CHECK(count(text, "\nferrite \u00B7 Fe B iso\n") == 1);
    }
}

TEST_CASE("a Free mark changed after the fit does not change what the report lists as fitted") {
    const ExampleCopy copy("pd-neut-cwl_lbco-hrpt");
    edi::Project project = edi::load_project(copy.root());
    project.fit();
    const std::string fitted = fitted_section(edi::report_html(edi::build_report(project, {})));
    REQUIRE(count(fitted, "\nlbco \u00B7 Co B iso\n") == 1);

    std::size_t changed = 0;
    for (const edi::NamedSlot& slot : edi::named_slots(project)) {
        const bool freed = slot.unique_name == "hrpt.instrument_profile.broad_lorentz_x";
        if (!freed && slot.unique_name != "lbco.atom_site.Co.adp_iso") continue;
        REQUIRE(slot.parameter->free.get() != freed);
        slot.parameter->free = freed;
        ++changed;
    }
    REQUIRE(changed == 2);
    CHECK(fitted_section(edi::report_html(edi::build_report(project, {}))) == fitted);

    // As the saved project opens again.
    edi::save_project(project, copy.root());
    const edi::Project opened = edi::load_project(copy.root());
    const std::string reopened = fitted_section(edi::report_html(edi::build_report(opened, {})));
    CHECK(count(reopened, "\nlbco \u00B7 Co B iso\n") == 1);
    CHECK(count(reopened, "\n") == count(fitted, "\n"));
}

TEST_CASE("the report gives a value without an uncertainty the fit's only while it is fixed") {
    const ExampleCopy copy("pd-neut-cwl_lbco-hrpt");
    edi::Project project = edi::load_project(copy.root());
    project.fit();
    edi::Parameter* typed = nullptr;
    for (const edi::NamedSlot& slot : edi::named_slots(project))
        if (slot.unique_name == "lbco.atom_site.Co.adp_iso") typed = slot.parameter;
    REQUIRE(typed != nullptr);
    const auto su_cell = [&project] {
        for (const edi::ReportParameter& row : edi::build_report(project, {}).parameters)
            if (row.unique_name == "lbco.atom_site.Co.adp_iso") return row.su_cell;
        return std::string("no row");
    };
    const std::string fitted = su_cell();
    REQUIRE(!fitted.empty());
    REQUIRE(typed->free.get());

    // The fitted number typed back.
    typed->uncertainty = crysta::Uncertainty::none();
    CHECK(su_cell().empty());
    typed->free = false;
    CHECK(su_cell() == fitted);
    // Another number.
    typed->value = typed->value.get() + 0.1;
    CHECK(su_cell().empty());
}

namespace {
// What the report gives as the s.u. of `name`.
std::string su_cell_of(const edi::Project& project, const std::string& name) {
    for (const edi::ReportParameter& row : edi::build_report(project, {}).parameters)
        if (row.unique_name == name) return row.su_cell;
    return "no row";
}

edi::Parameter& parameter_of(edi::Project& project, const std::string& name) {
    for (const edi::NamedSlot& slot : edi::named_slots(project))
        if (slot.unique_name == name) return *slot.parameter;
    throw std::logic_error(name);
}
}  // namespace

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
