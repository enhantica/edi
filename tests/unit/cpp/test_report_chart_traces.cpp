// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "json.hpp"
#include "report_json.hpp"

// The traces an HTML report hands to its chart library, each compared whole: its members, their order and their
// values. Every number is worked out by hand from the points, bar ends and style written in the case.

namespace {

using edi::json::Array;
using edi::json::Object;
using edi::json::Value;

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

edi::PatternSeries series_of(edi::SeriesKind kind, edi::Pane pane, const std::string& id, const std::string& label,
                             const std::vector<edi::PresentedPoint>& points) {
    edi::PatternSeries series;
    series.kind = kind;
    series.pane = pane;
    series.id = id;
    series.label = label;
    series.style = "drawn";
    series.points = points;
    series.rows.assign(points.size(), 0);
    return series;
}

// The JSON of the one trace of a report whose only chart holds `series`.
std::string trace_of(const edi::PatternSeries& series, const std::vector<edi::SeriesStyle>& styles,
                     const std::vector<std::string>& hover = {}, const edi::AxisDescription& main = {},
                     const edi::AxisDescription& residual = {}) {
    edi::ReportModel model;
    model.pattern_styles = styles;
    edi::ReportExperiment experiment;
    experiment.id = "bank";
    experiment.pattern.presentation.series = {series};
    experiment.pattern.presentation.y_main = main;
    experiment.pattern.presentation.y_residual = residual;
    experiment.pattern.hover = {hover};
    model.experiments = {experiment};
    const Value document = edi::json::parse(edi::detail::report_html_model_json(model));
    const Array& traces =
        document.at("experiments").array("experiments").at(0).at("pattern").at("browser").at("traces").array("traces");
    REQUIRE_MESSAGE(traces.size() == 1, "A chart of one series has one trace");
    return edi::json::write(traces.front());
}

}  // namespace

TEST_CASE("A report's structure curve is an opaque outline over a fill down to its background") {
    auto series = series_of(edi::SeriesKind::StructureCurve, edi::Pane::Main, "structure/a", "A",
                            {{1, 10}, {2, 763.9085429582981}, {3, 20}});
    series.bar_low = {1, 2, 3};
    // 10, 20 and 30 hexadecimal are 16, 32 and 48; the style's opacity is the fill's. Seven significant digits of
    // 763.9085429582981 are 763.9085.
    const Object expected{{"type", "scatter"},
                          {"name", "<span style=\"color:#102030\">A</span>"},
                          {"x", Array{1, 2, 3}},
                          {"y", Array{10, 763.9085, 20}},
                          {"xaxis", "x"},
                          {"yaxis", "y"},
                          {"mode", "lines"},
                          {"connectgaps", false},
                          {"opacity", 1},
                          {"line", Object{{"dash", "solid"}, {"color", "#102030"}, {"width", 1.5}}},
                          {"hovertemplate", ""},
                          {"fill", "toself"},
                          {"fill_back", Array{1, 2, 3}},
                          {"fillcolor", "rgba(16,32,48,0.25)"},
                          {"hoverinfo", "skip"}};
    CHECK(trace_of(series, {{"drawn", "#102030", "#FFFFFF", "line+fill", 1.5, 0.25, 0}}) == edi::json::write(expected));
}

TEST_CASE("A report's measured points carry their markers, both bar lengths and their read-out") {
    auto series = series_of(edi::SeriesKind::Measured, edi::Pane::Main, "meas", "Measured",
                            {{1, 100}, {kNaN, kNaN}, {3, 110}});
    series.bar_low = {90, kNaN, kNaN};
    series.bar_high = {112, kNaN, 122};
    edi::AxisDescription main;
    main.min = 20;
    // 112 - 100 = 12 and 100 - 90 = 10; a gap has no bar; 122 - 110 = 12, and a bar without a lower end reaches the
    // bottom of the pane, 110 - 20 = 90.
    const Object expected{{"type", "scatter"},
                          {"name", "<span style=\"color:#0C2238\">Measured</span>"},
                          {"x", Array{1, Value(nullptr), 3}},
                          {"y", Array{100, Value(nullptr), 110}},
                          {"xaxis", "x"},
                          {"yaxis", "y"},
                          {"mode", "lines+markers"},
                          {"connectgaps", false},
                          {"opacity", 0.5},
                          {"line", Object{{"dash", "solid"}, {"color", "#0C2238"}, {"width", 1}}},
                          {"hovertemplate", "%{text}<extra></extra>"},
                          {"marker", Object{{"color", "#0C2238"}, {"size", 3}}},
                          {"error_y", Object{{"type", "data"},
                                             {"symmetric", false},
                                             {"thickness", 1},
                                             {"width", 0},
                                             {"array", Array{12, Value(nullptr), 12}},
                                             {"arrayminus", Array{10, Value(nullptr), 90}},
                                             {"color", "#0C2238"}}}};
    CHECK(trace_of(series, {{"drawn", "#0C2238", "#FFFFFF", "line+markers+bars", 1, 0.5, 3}}, {"first", "", "third"},
                   main) == edi::json::write(expected));
}

TEST_CASE("A report's dashed curve with upper bar ends alone has no lower bar length") {
    auto series =
        series_of(edi::SeriesKind::Background, edi::Pane::Main, "bkg", "Background", {{1, 10}, {2, 20}});
    series.bar_high = {12, 25};
    const Object none{{"edi_renderer_number", "NaN"}};
    // 12 - 10 = 2 and 25 - 20 = 5; a style without a finite opacity draws an opaque curve.
    const Object expected{{"type", "scatter"},
                          {"name", "<span style=\"color:#8A8A8A\">Background</span>"},
                          {"x", Array{1, 2}},
                          {"y", Array{10, 20}},
                          {"xaxis", "x"},
                          {"yaxis", "y"},
                          {"mode", "lines"},
                          {"connectgaps", false},
                          {"opacity", 1},
                          {"line", Object{{"dash", "dash"}, {"color", "#8A8A8A"}, {"width", 2}}},
                          {"hovertemplate", ""},
                          {"error_y", Object{{"type", "data"},
                                             {"symmetric", false},
                                             {"thickness", 1},
                                             {"width", 0},
                                             {"array", Array{2, 5}},
                                             {"arrayminus", Array{none, none}},
                                             {"color", "#8A8A8A"}}},
                          {"hoverinfo", "skip"}};
    CHECK(trace_of(series, {{"drawn", "#8A8A8A", "#FFFFFF", "dash+bars", 2, kNaN, 0}}) == edi::json::write(expected));
}

TEST_CASE("A report's residual is named by its axis title and keeps the page's hover") {
    const auto series =
        series_of(edi::SeriesKind::Residual, edi::Pane::Residual, "resid", "Residual", {{1, -2}, {3, 2}});
    edi::AxisDescription residual;
    residual.segments = {{"meas", "first"}, {" - ", ""}, {"calc", "second"}};
    const Object expected{{"type", "scatter"},
                          {"name",
                           "<span style=\"color:#333333\">Residual (</span><span style=\"color:#111111\">meas</span> - "
                           "<span style=\"color:#222222\">calc</span><span style=\"color:#333333\">)</span>"},
                          {"x", Array{1, 3}},
                          {"y", Array{-2, 2}},
                          {"xaxis", "x"},
                          {"yaxis", "y3"},
                          {"mode", "lines"},
                          {"connectgaps", false},
                          {"opacity", 1},
                          {"line", Object{{"dash", "solid"}, {"color", "#333333"}, {"width", 1}}},
                          {"hovertemplate", ""}};
    CHECK(trace_of(series,
                   {{"first", "#111111", "#FFFFFF", "line", 1, 1, 0},
                    {"second", "#222222", "#FFFFFF", "line", 1, 1, 0},
                    {"drawn", "#333333", "#FFFFFF", "line", 1, 1, 0}},
                   {}, {}, residual) == edi::json::write(expected));
}

TEST_CASE("A report's magnetic tick row says so in its name, with or without a style") {
    const auto series =
        series_of(edi::SeriesKind::BraggTicks, edi::Pane::Bragg, "bragg/a/magnetic", "A", {{1.75, 1}});
    const auto expected = [](const std::string& colour, Object line) {
        const std::string name = "<span style=\"color:" + colour + "\">Bragg peaks · A (magnetic)</span>";
        return edi::json::write(Object{{"type", "scatter"},
                                       {"name", name},
                                       {"x", Array{1.75}},
                                       {"y", Array{1}},
                                       {"xaxis", "x"},
                                       {"yaxis", "y2"},
                                       {"mode", "lines"},
                                       {"connectgaps", false},
                                       {"opacity", 1},
                                       {"line", std::move(line)},
                                       {"hovertemplate", "%{text}<extra></extra>"}});
    };
    CHECK(trace_of(series, {{"drawn", "#123456", "#FFFFFF", "line", 1, 1, 0}}, {"(1 2 3)"}) ==
          expected("#123456", Object{{"dash", "solid"}, {"color", "#123456"}, {"width", 1}}));
    CHECK(trace_of(series, {}, {"(1 2 3)"}) == expected("undefined", Object{{"dash", "solid"}}));
}
