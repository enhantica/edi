#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include "edi/presentation.hpp"

namespace {
edi::PatternSource::Column column(std::initializer_list<double> values) {
    return std::make_shared<const std::vector<double>>(values);
}
edi::PatternSource input() {
    edi::PatternSource source;
    source.current = true;
    source.x = column({40, 52, 64});
    source.meas = column({20, 33, 25});
    source.su = column({2, 3, 4});
    source.calc = {column({6, 6, 6}), false};
    source.bkg = column({6, 6, 6});
    source.resid = column({14, 27, 19});
    return source;
}
const edi::PatternSeries& by_id(const edi::PatternPresentation& result, const char* id) {
    const auto found = std::find_if(result.series.begin(), result.series.end(),
                                    [id](const auto& row) { return row.id == id; });
    REQUIRE_MESSAGE(found != result.series.end(), "The presentation holds the series " << id);
    return *found;
}
void ys(const edi::PatternSeries& row, const std::vector<double>& expected) {
    REQUIRE_MESSAGE(row.points.size() == expected.size(),
                    "Series " << row.id << " keeps every row");
    for (std::size_t index = 0; index < expected.size(); ++index) {
        CHECK_MESSAGE(row.points[index].y == expected[index],
                      "Series " << row.id << " row " << index);
    }
}
}  // namespace

TEST_CASE("A structure curve stands on the background and fills down to it") {
    auto source = input();
    edi::PatternSource::Component part;
    part.structure_id = "s";
    part.label = "S";
    part.net = column({1, 2, 3});
    source.components.push_back(part);
    edi::PatternView view;
    const auto without = edi::present_pattern(source, view);
    CHECK_MESSAGE(
        std::none_of(without.series.begin(), without.series.end(),
                     [](const auto& row) { return row.kind == edi::SeriesKind::StructureCurve; }),
        "No structure curve unless the view asks for them");
    view.structure_curves = true;
    const auto result = edi::present_pattern(source, view);
    const auto& curve = by_id(result, "structure/s");
    CHECK_MESSAGE(curve.kind == edi::SeriesKind::StructureCurve,
                  "The series is a structure curve");
    ys(curve, {7, 8, 9});  // background 6 plus net 1, 2, 3
    CHECK_MESSAGE((curve.bar_low == std::vector<double>{6, 6, 6}),
                  "Its fill starts at the background");
}

TEST_CASE("A magnetic part stands on its nuclear part, or on zero while that part is hidden") {
    auto source = input();
    edi::PatternSource::Component nuclear;
    nuclear.structure_id = "s";
    nuclear.net = column({1, 2, 3});
    edi::PatternSource::Component magnetic;
    magnetic.structure_id = "s";
    magnetic.magnetic = true;
    magnetic.net = column({10, 10, 10});
    magnetic.base = column({1, 2, 3});
    source.components = {nuclear, magnetic};
    edi::PatternView view;
    view.structure_curves = true;
    const auto shown = edi::present_pattern(source, view);
    ys(by_id(shown, "structure/s/magnetic"), {11, 12, 13});  // base 1, 2, 3 plus net 10
    CHECK_MESSAGE((by_id(shown, "structure/s/magnetic").bar_low == std::vector<double>{1, 2, 3}),
                  "Its fill starts at the part it stands on");
    view.hidden = {"structure/s"};
    const auto alone = edi::present_pattern(source, view);
    ys(by_id(alone, "structure/s/magnetic"), {10, 10, 10});
    CHECK_MESSAGE((by_id(alone, "structure/s/magnetic").bar_low == std::vector<double>{0, 0, 0}),
                  "With its base hidden it rises from zero");
}

TEST_CASE("An uncounted series leaves the main range to the others") {
    edi::PatternView view;
    const auto all = edi::present_pattern(input(), view);
    CHECK_MESSAGE((all.y_main.min == 6 && all.y_main.max == 33),
                  "The range covers calc and bkg at 6 and the measured values up to 33");
    view.uncounted = {"meas"};
    const auto fewer = edi::present_pattern(input(), view);
    CHECK_MESSAGE((fewer.y_main.min == 6 && fewer.y_main.max == 6),
                  "Without the measured series the range is calc and bkg alone");
    ys(by_id(fewer, "meas"), {20, 33, 25});  // still presented
}

TEST_CASE("Subtracting the background lowers measured and calculated and keeps the residual") {
    edi::PatternView view;
    view.subtract_background = true;
    const auto result = edi::present_pattern(input(), view);
    ys(by_id(result, "meas"), {14, 27, 19});  // 20, 33, 25 less 6
    ys(by_id(result, "calc"), {0, 0, 0});
    ys(by_id(result, "bkg"), {0, 0, 0});
    ys(by_id(result, "resid"), {14, 27, 19});
}

TEST_CASE("The y titles name the presented series in order") {
    const auto result = edi::present_pattern(input(), {});
    // The pieces are a pin of today's text.
    std::vector<std::string> main_title, residual_title;
    for (const auto& piece : result.y_main.segments) main_title.push_back(piece.text);
    for (const auto& piece : result.y_residual.segments) residual_title.push_back(piece.text);
    CHECK_MESSAGE((main_title == std::vector<std::string>{"meas", ", ", "calc", ", ", "bkg"}),
                  "The main title lists meas, calc and bkg");
    CHECK_MESSAGE((residual_title == std::vector<std::string>{"meas", " \xE2\x88\x92 ", "calc"}),
                  "The residual title is meas minus calc");
}
