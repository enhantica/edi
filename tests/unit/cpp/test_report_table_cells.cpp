// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <regex>
#include <string>
#include <vector>

#include "edi/report_html.hpp"

// The table cells of a report, written out by hand: a number is split at its decimal point, and its
// column's widths count the characters on each side of the point.

namespace {
// The web table that shows `table`, from its opening tag to its closing one.
std::string web_table(const edi::ReportTable& table) {
    edi::ReportModel model;
    model.name = "cells";
    model.relations.push_back(edi::ReportCategory{"values", "Values", {}, table});
    edi::ReportView view;
    view.kind = edi::ReportViewKind::Relations;
    const std::string html = edi::report_view_html(model, view);
    const auto start = html.find("<table class=\"wide-table\">");
    REQUIRE_MESSAGE(start != std::string::npos, "The view holds the table");
    const auto end = html.find("</table>", start);
    REQUIRE_MESSAGE(end != std::string::npos, "The table is closed");
    return html.substr(start, end + 8 - start);
}

// The only cell of a table with one column and one row.
std::string web_cell(const std::string& text) {
    edi::ReportTable table;
    table.columns = {"v"};
    table.rows = {{text}};
    const std::string html = web_table(table);
    const std::string before = "<tbody>\n<tr>";
    const auto start = html.find(before);
    REQUIRE_MESSAGE(start != std::string::npos, "The table has a row for " << text);
    const auto begin = start + before.size();
    return html.substr(begin, html.find("</tr>", begin) - begin);
}

// A number in its cell: the characters its column has on each side, then its two parts.
std::string number_text(int left_width, int right_width, const std::string& left, bool point,
                        const std::string& right) {
    return "<span class=\"number\" style=\"--number-left: " + std::to_string(left_width) +
           "ch; --number-right: " + std::to_string(right_width) +
           "ch\"><span class=\"number-left\">" + left + "</span>" +
           (point ? "<span class=\"number-dot\">.</span><span class=\"number-right\">"
                  : "<span class=\"number-right number-joined\">") +
           right + "</span></span>";
}

std::string number_cell(int left_width, int right_width, const std::string& left, bool point,
                        const std::string& right) {
    return "<td class=\"numeric\">" + number_text(left_width, right_width, left, point, right) +
           "</td>";
}

struct Split {
    std::string text;
    int left_width, right_width;
    std::string left;
    bool point;
    std::string right;
};

// The s.u. cell of the fit results' table for one parameter, without its closing tag.
std::string marked_cell(const std::string& su_cell) {
    edi::ReportParameter parameter;
    parameter.value = 3.0;
    parameter.start = 4.0;
    parameter.free = true;
    parameter.fitted = true;
    parameter.name = "length_a";
    parameter.start_cell = "4";
    parameter.value_cell = "3";
    parameter.su_cell = su_cell;
    parameter.su_poor = true;
    edi::ReportModel model;
    model.name = "cells";
    model.fitted = true;  // without fitted values there is no table
    model.parameters = {parameter};
    edi::ReportView view;
    view.kind = edi::ReportViewKind::FitResults;
    const std::string html = edi::report_view_html(model, view);
    // From 4 to 3 is a quarter down.
    CHECK_MESSAGE(html.find("<td class=\"change\">25.0%<svg class=\"change-arrow\"") !=
                      std::string::npos,
                  "The change is a percentage with an arrow icon");
    CHECK_MESSAGE(html.find("<th class=\"change\">change</th>") != std::string::npos,
                  "The change column's heading has the column's class");
    const auto su = html.find(" title=\"" + edi::su_poor_text() + "\"");
    REQUIRE_MESSAGE(su != std::string::npos, "The s.u. cell gives its reason in the title");
    const auto start = html.rfind("<td", su);
    return html.substr(start, html.find("</td>", su) - start);
}
}  // namespace

TEST_CASE("A report's number is split at its decimal point") {
    const std::vector<Split> numbers{
        {"3.88", 1, 2, "3", true, "88"},
        {"-1.5(2)", 2, 4, "-1", true, "5(2)"},
        {"\u22120.5", 2, 1, "\u22120", true, "5"},
        {"+7", 2, 0, "+7", false, ""},
        {".5", 0, 1, "", true, "5"},
        {"5.", 1, 0, "5", true, ""},
        {"611(16)", 3, 4, "611", false, "(16)"},
        {"90 deg", 2, 4, "90", false, "&#160;deg"},
        {"3.88 \u00c5", 1, 4, "3", true, "88 \u00c5"},
        {"4e-5", 1, 3, "4", false, "e-5"},
        {"1.2E+03", 1, 5, "1", true, "2E+03"},
        // 8, 7, the times sign, 1, 0, the superscript minus, 1 and 0: eight characters.
        {"1.87\u00d710\u207b\u00b9\u2070", 1, 8, "1", true, "87\u00d710\u207b\u00b9\u2070"},
        {"2\u00d710\u00b3", 1, 4, "2", false, "\u00d710\u00b3"},
        {"1.5(2)\u00d710\u2075", 1, 8, "1", true, "5(2)\u00d710\u2075"},
    };
    for (const Split& number : numbers) {
        const std::string expected = number_cell(number.left_width, number.right_width,
                                                 number.left, number.point, number.right);
        CHECK_MESSAGE(web_cell(number.text) == expected, "The parts of " << number.text);
    }
}

TEST_CASE("A report's text that is not a number stays whole") {
    // An open, empty or wrong bracket, an exponent without digits, units without exactly one space
    // before them, a second point, and no digits at all.
    for (const std::string text :
         {"1.5(2", "1.5()", "1.5(x)", "2\u00d710", "2\u00d710\u207b", "1e", "1e+", "90deg",
          "90  deg", "90 5", "5 ", "1.2.3", "-", ".", "abc"}) {
        CHECK_MESSAGE(web_cell(text) == "<td>" + text + "</td>", "Whole text: " << text);
    }
}

TEST_CASE("A report's web table links and wraps names and aligns numbers") {
    edi::ReportTable table;
    table.columns = {"name", "Rwp", "H_G"};
    table.rows = {{"a_b_c", "1.5", "x"}, {"d", "10"}};
    table.links = {{"https://example.org/?p=1&q=2", "", ""}};
    const std::string head =
        "<table class=\"wide-table\">\n<thead>\n<tr><th>name</th><th class=\"numeric-header\">"
        "R<sub>wp</sub></th><th>H<sub>G</sub></th></tr>\n</thead>\n<tbody>\n";
    const std::string link =
        "<a href=\"https://example.org/?p=1&amp;q=2\" target=\"_blank\" rel=\"noopener\">";
    // The value column has two characters before the point (10) and one after it (1.5); the second
    // row is one cell short.
    const std::string first = number_cell(2, 1, "1", true, "5") + "<td>x</td></tr>\n";
    const std::string second = number_cell(2, 1, "10", false, "") + "<td></td></tr>\n";
    CHECK_MESSAGE(web_table(table) == head + "<tr><td>" + link + "a_b_c</a></td>" + first +
                                          "<tr><td>d</td>" + second + "</tbody>\n</table>",
                  "Names stay on one line");
    table.wrap_names = true;
    CHECK_MESSAGE(web_table(table) == head + "<tr><td class=\"wrap\">" + link +
                                          "a_<wbr>b_<wbr>c</a></td>" + first +
                                          "<tr><td class=\"wrap\">d</td>" + second +
                                          "</tbody>\n</table>",
                  "Names may wrap after each underscore");
}

TEST_CASE("A report's marked s.u. carries its reason and its class") {
    const std::string title = " title=\"" + edi::su_poor_text() + "\"";
    CHECK_MESSAGE(marked_cell("7") ==
                      "<td" + title + " class=\"su-flag numeric\">" +
                          number_text(1, 0, "7", false, ""),
                  "A number's cell adds the mark to its own class");
    CHECK_MESSAGE(marked_cell("unknown") == "<td class=\"su-flag\"" + title + ">unknown",
                  "A text cell gets the class of the mark alone");
}

TEST_CASE("A report's static table gives a number two cells") {
    edi::ReportTable table;
    table.columns = {"Label", "Value"};
    table.rows = {{"a_b", "1.25"}, {"c"}, {"d", "90 deg"}};
    edi::ReportModel model;
    model.name = "cells";
    model.sections = {edi::ReportSection::Analysis};
    model.analysis.push_back(edi::ReportCategory{"values", "Values", {}, table});
    const std::string html = edi::report_static_html(model, 400);
    const std::regex cell(
        "<(t[hd]) bgcolor=\"[^\"]*\" align=\"([a-z]+)\"( colspan=\"2\")? "
        "style=\"[^\"]*\">([^<]*)</");
    std::vector<std::string> cells;
    for (auto i = std::sregex_iterator(html.begin(), html.end(), cell);
         i != std::sregex_iterator(); ++i) {
        cells.push_back((*i)[1].str() + " " + (*i)[2].str() + ((*i)[3].matched ? " two" : "") +
                        ": " + (*i)[4].str());
    }
    // A heading over numbers and an empty number span both cells.
    const std::vector<std::string> expected{
        "th left: Label", "th center two: Value",
        "td left: a_b",   "td right: 1",          "td left: .25",
        "td left: c",     "td right two: ",
        "td left: d",     "td right: 90",         "td left: &#160;deg"};
    CHECK_MESSAGE(cells == expected, "Each row's cells, their alignment and their text");
}
