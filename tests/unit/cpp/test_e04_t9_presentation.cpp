#include <doctest/doctest.h>
#include <bit>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <tuple>
#include "e04_t9_support.hpp"
#include "edi/palette.hpp"

TEST_CASE("E04-T9 D3 generator preserves endpoints and linear interpolation") {
    const auto out = e04_t9_fixture::interpolate({10, 20, 40}, {2, 6, 8}, {10, 15, 20, 30, 40});
    CHECK_MESSAGE(((out == std::vector<double>{2, 4, 6, 7, 8})),
                  " P12 deterministic stress input uses closed-form interpolation");
    auto stress = e04_t9_fixture::stress();
    CHECK_MESSAGE((stress.experiment().data->axis().size() == 50000),
                  " L1 D3 has exactly 50000 points");
    auto original = edi::load_project(e04_t9_fixture::echidna);
    CHECK_MESSAGE((stress.experiment().data->axis().front() == original.experiment().data->axis().front()),
                  " D3 retains the committed axis lower endpoint");
    CHECK_MESSAGE((stress.experiment().data->axis().back() == original.experiment().data->axis().back()),
                  " D3 retains the committed axis upper endpoint");
}

#if __has_include("edi/presentation.hpp")
#include "edi/presentation.hpp"
#include <crysta/analysis.hpp>
#include <crysta/computed.hpp>
#include <crysta/model.hpp>

namespace {
bool identical(double a, double b) {
    return (std::isnan(a) && std::isnan(b)) || std::bit_cast<std::uint64_t>(a) == std::bit_cast<std::uint64_t>(b);
}
const edi::PatternSeries& series(const edi::PatternPresentation& p, edi::SeriesKind kind) {
    auto it = std::find_if(p.series.begin(), p.series.end(), [=](const auto& s) { return s.kind == kind; });
    REQUIRE_MESSAGE((it != p.series.end()), " I16 every available category has its presentation series");
    return *it;
}
template<class Column>
void compare_points(const edi::PatternSeries& s, const Column& x, const Column& y) {
    std::set<std::size_t> rows;
    REQUIRE_MESSAGE((s.rows.size() == s.points.size()), " I16 every presented point carries row provenance");
    for (std::size_t i = 0; i < s.points.size(); ++i) {
        if (std::isnan(s.points[i].x)) {
            CHECK_MESSAGE((std::isnan(s.points[i].y)), " I20 a gap has NaN on both coordinates");
            continue;
        }
        const auto r = s.rows[i];
        REQUIRE_MESSAGE((r < x.size() && r < y.size()), " I16 provenance is within the independent category");
        CHECK_MESSAGE((identical(s.points[i].x, x[r])), " I16 x carries crysta's axis bits");
        CHECK_MESSAGE((identical(s.points[i].y, y[r])), " I14 values carry crysta's category bits");
        rows.insert(r);
    }
    std::size_t finite = 0;
    for (std::size_t i = 0; i < x.size(); ++i) if (std::isfinite(y[i])) ++finite;
    CHECK_MESSAGE((rows.size() == finite), " I17 full-resolution mode keeps every finite source row");
}
// Full-array oracle: enumerate each bin/run, independent of the production decimator and pixel helper.
std::set<std::size_t> oracle(const std::vector<double>& x, const std::vector<double>& low,
                             const std::vector<double>& high, double left, double right, int width) {
    std::set<std::size_t> keep;
    std::map<std::pair<int,int>, std::vector<std::size_t>> bins;
    int run = 0;
    bool gap = true;
    for (std::size_t r = 0; r < x.size(); ++r) {
        if (std::isnan(low[r]) || std::isnan(high[r])) { gap = true; continue; }
        if (gap) { ++run; gap = false; }
        if (x[r] < left || x[r] > right) continue;
        const int bin = std::clamp(static_cast<int>(std::floor((x[r] - left) / (right - left) * width)), 0, width - 1);
        bins[{run, bin}].push_back(r);
    }
    for (const auto& [key, rs] : bins) {
        (void)key;
        if (rs.size() <= 4) { keep.insert(rs.begin(), rs.end()); continue; }
        keep.insert(rs.front()); keep.insert(rs.back());
        keep.insert(*std::min_element(rs.begin(), rs.end(), [&](auto a, auto b) { return low[a] < low[b]; }));
        keep.insert(*std::max_element(rs.begin(), rs.end(), [&](auto a, auto b) { return high[a] < high[b]; }));
    }
    auto first = std::find_if(x.begin(), x.end(), [&](double v) { return v >= left; });
    auto end = std::find_if(x.begin(), x.end(), [&](double v) { return v > right; });
    const auto keep_neighbour = [&](std::size_t row) {
        if (!std::isnan(low[row]) && !std::isnan(high[row])) keep.insert(row);
    };
    if (first != x.begin()) keep_neighbour(static_cast<std::size_t>(first - x.begin() - 1));
    if (end != x.end()) keep_neighbour(static_cast<std::size_t>(end - x.begin()));
    return keep;
}
void exercise_decimator(const std::vector<double>& x, const std::vector<double>& lo,
                        const std::vector<double>& hi) {
    for (const int width : {1, 7, 400, 1200, 2400}) for (double fraction : {0.0, 0.17}) {
        const double left = x.front() + fraction * (x.back() - x.front());
        const double right = x.back() - fraction * (x.back() - x.front());
        const auto actual = edi::decimate_min_max(x, lo, hi, left, right, width);
        const auto expected = oracle(x, lo, hi, left, right, width);
        CHECK_MESSAGE((std::is_sorted(actual.begin(), actual.end())), " I17 kept rows are ascending");
        const std::set<std::size_t> retained(actual.begin(), actual.end());
        CHECK_MESSAGE((retained.size() == actual.size()), " I17 a retained row appears only once");
        CHECK_MESSAGE((std::all_of(actual.begin(), actual.end(), [&](auto row) {
            return row < x.size() && !std::isnan(lo[row]) && !std::isnan(hi[row]);
        })), " ADR-0021 excluded NaN rows are gaps, including outside viewport edges");
        // The invariant chooses an extremum value, not an arbitrary tied row.
        // Require bin/run first and last rows separately, then compare all extrema.
        std::map<std::pair<int,int>,std::vector<std::size_t>> bins;
        int run=0; bool gap=true;
        for (std::size_t r=0;r<x.size();++r) {
            if (std::isnan(lo[r]) || std::isnan(hi[r])) { gap=true; continue; }
            if (gap) { ++run; gap=false; }
            if (x[r]<left || x[r]>right) continue;
            int bin=std::clamp(static_cast<int>(std::floor((x[r]-left)/(right-left)*width)),0,width-1);
            bins[{run,bin}].push_back(r);
        }
        for (const auto& [key,rs] : bins) {
            (void)key;
            CHECK_MESSAGE((retained.count(rs.front()) && retained.count(rs.back())),
                          " I17 each pixel run retains its first and last visible row");
            double full_low=std::numeric_limits<double>::infinity(), kept_low=full_low;
            double full_high=-full_low, kept_high=full_high;
            for (auto r:rs) {
                full_low=std::min(full_low,lo[r]); full_high=std::max(full_high,hi[r]);
                if (retained.count(r)) { kept_low=std::min(kept_low,lo[r]); kept_high=std::max(kept_high,hi[r]); }
            }
            CHECK_MESSAGE((kept_low==full_low && kept_high==full_high),
                          " I18 independent per-pixel full-resolution low and high extrema survive decimation");
        }
        for (auto row:expected) if (x[row]<left || x[row]>right)
            CHECK_MESSAGE(retained.count(row)==1, " I17 viewport keeps the immediate adjacent row beyond each edge");
    }
}
}  // namespace

TEST_CASE("E04-T9 gate 1 every CLI presentation equals crysta's independently loaded categories") {
    auto latp = edi::load_project(e04_t9::linked_latp_scan);
    CHECK_MESSAGE((latp.sequential_fit.template_file == "latp_312.dat" &&
                   latp.experiment().collection_id == "pd-xray-cwl_latp-bm01_scan-scan-files" &&
                   latp.experiment().data_file_count == 73 && !latp.experiment().data),
                  "The linked LATP scan retains its declared template and remote members without opening measurements");
    auto wish = edi::load_project(e04_t9::linked_wish_scan);
    CHECK_MESSAGE((wish.experiment().collection_id == "pd-neut-tof_y2cugamn4o12-wish_scan-32p-scan-files" &&
                   wish.experiment().data_file_count == 128 && !wish.experiment().data),
                  "The linked WISH scan retains its declared remote members without opening measurements");
    const auto paths = e04_t9::projects();
    REQUIRE_MESSAGE((!paths.empty()), " gate 1 committed CLI corpus is nonempty");
    for (const auto& path : paths) {
        INFO(path);
        auto reference = crysta::load_project(e04_t9::reference_project(path));
        e04_t9::load_scan_observations(reference, path);
        auto project = e04_t9::load_calculation_input(path);
        project.calculate();
        REQUIRE_MESSAGE((project.experiments.size() == reference.experiments.size()),
                        " gate 1 every independently loaded bank is covered");
        for (std::size_t b = 0; b < project.experiments.size(); ++b) {
            auto& experiment = reference.experiments[b];
            const auto& computed = crysta::current(reference, experiment);
            const auto source = edi::capture_pattern(project, b);
            const auto p = edi::present_pattern(source, {});
            REQUIRE_MESSAGE((p.current), " I22 successful calculation presents current columns");
            const auto& live = *project.experiments[b];
            if (live.experiment_type.effective_sample_form() == edi::SampleFormEnum::SINGLE_CRYSTAL) {
                REQUIRE_MESSAGE((!live.data && live.reflections),
                                "A declared single crystal has a reflection category and no powder pattern");
                REQUIRE_MESSAGE((experiment.reflections.get()),
                                "The independent single-crystal load retains its measured reflections");
                const auto& rows = *live.reflections;
                const auto& input = *experiment.reflections.get();
                const auto& expected = computed.refln().intensity_calc;
                REQUIRE_MESSAGE((rows.size() == input.size() && !expected.empty()),
                                "Single-crystal presentation covers every independently loaded reflection");
                REQUIRE_MESSAGE((source.refln_calc && source.refln_calc->size() == expected.size() &&
                                 (rows.size() == 0 || expected.size() == rows.size())),
                                "Single-crystal capture retains measured-order or resolution-generated calculated reflections");
                CHECK_MESSAGE((!source.x && !source.meas && !source.su && !source.calc &&
                               !source.bkg && !source.resid && p.series.empty()),
                              "Single-crystal capture does not invent powder curves");
                for (std::size_t r = 0; r < expected.size(); ++r)
                    CHECK_MESSAGE((identical((*source.refln_calc)[r], expected[r]) &&
                                   identical(rows.intensity_calc[r], expected[r])),
                                  "Every calculated reflection equals the independent engine, including data-free crystals");
                for (std::size_t r = 0; r < rows.size(); ++r) {
                    CHECK_MESSAGE((rows.index_h[r] == input.index_h[r] &&
                                   rows.index_k[r] == input.index_k[r] && rows.index_l[r] == input.index_l[r]),
                                  "Single-crystal Miller indices retain the independent input order");
                    CHECK_MESSAGE((identical(rows.intensity_meas[r], input.intensity[r]) &&
                                   identical(rows.intensity_meas_su[r], input.sigma[r])),
                                  "Single-crystal measured values and uncertainties retain independent input bits");
                    CHECK_MESSAGE((identical((*source.refln_calc)[r], expected[r]) &&
                                   identical(rows.intensity_calc[r], expected[r])),
                                  "Captured single-crystal values retain the independent calculated bits");
                }
                continue;
            }
            REQUIRE_MESSAGE((experiment.data.get() && live.data),
                            "Every declared powder project retains its pattern before category access");
            const auto& data = *experiment.data;
            compare_points(series(p, edi::SeriesKind::Calculated), data.grid, computed.data().intensity_calc);
            compare_points(series(p, edi::SeriesKind::Background), data.grid, computed.data().intensity_bkg);
            if (experiment.calculation_only) {
                CHECK_MESSAGE((std::none_of(p.series.begin(), p.series.end(), [](const auto& s) {
                    return s.kind == edi::SeriesKind::Measured || s.kind == edi::SeriesKind::Residual;
                })), " I16 a calculation has no measured or residual presentation series");
            } else {
                compare_points(series(p, edi::SeriesKind::Measured), data.grid, data.intensity);
                compare_points(series(p, edi::SeriesKind::Residual), data.grid, crysta::residual(experiment));
                const auto& measured = series(p, edi::SeriesKind::Measured);
                REQUIRE_MESSAGE((measured.bar_low.size() == measured.points.size() && measured.bar_high.size() == measured.points.size()),
                                " I16 uncertainty ends remain aligned with measured provenance");
                for (std::size_t i = 0; i < measured.rows.size(); ++i) {
                    auto r = measured.rows[i];
                    CHECK_MESSAGE((identical(measured.bar_low[i], data.intensity[r] - data.sigma[r])),
                                  " I16 lower bar is the independent measured minus one su");
                    CHECK_MESSAGE((identical(measured.bar_high[i], data.intensity[r] + data.sigma[r])),
                                  " I16 upper bar is the independent measured plus one su");
                }
            }
            const auto& reflections = computed.refln();
            std::set<std::pair<std::size_t, bool>> tick_rows;
            for (const auto& tick : p.series) {
                if (tick.kind != edi::SeriesKind::BraggTicks) continue;
                for (std::size_t i = 0; i < tick.rows.size(); ++i) {
                    const auto row = tick.rows[i];
                    if (row >= reflections.size()) continue;
                    CHECK_MESSAGE(identical(tick.points[i].x, reflections.position[row]),
                                  "Bragg tick positions match the independent Crysta reflections");
                    tick_rows.emplace(row, tick.id.ends_with("/magnetic"));
                }
            }

            std::set<std::pair<std::size_t, bool>> visible_ticks;
            const auto exclusions = crysta::excluded_region_ranges(experiment.excluded_regions);
            const bool has_contributions = reflections.f_squared_calc.size() == reflections.size() &&
                                           reflections.f_m_perp_squared_calc.size() == reflections.size();
            for (std::size_t row = 0; row < reflections.size(); ++row) {
                const double position = reflections.position[row];
                const bool excluded = std::any_of(exclusions.begin(), exclusions.end(), [=](const auto& bounds) {
                    return position >= std::min(bounds.first, bounds.second) &&
                           position <= std::max(bounds.first, bounds.second);
                });
                if (!(position >= data.grid[0] && position <= data.grid[data.grid.size() - 1]) || excluded) continue;
                if (!has_contributions) {
                    visible_ticks.emplace(row, false);
                    continue;
                }
                const double nuclear = reflections.f_squared_calc[row];
                const double magnetic = reflections.f_m_perp_squared_calc[row];
                if ((!std::isfinite(nuclear) && !std::isfinite(magnetic)) || nuclear > 0.0) {
                    visible_ticks.emplace(row, false);
                }
                if (magnetic > 0.0) {
                    visible_ticks.emplace(row, true);
                }
            }
            CHECK_MESSAGE(tick_rows == visible_ticks,
                          "Full-resolution Bragg ticks cover each visible positive contribution and each unsplit extraction row");
        }
    }
}

TEST_CASE("E04-T9 gate 2 independent pixel extrema over corpus and stress measurements") {
    auto paths = e04_t9::projects();
    paths.push_back("D3");
    for (const auto& path : paths) {
        INFO(path);
        auto project = path == "D3" ? e04_t9_fixture::stress() : e04_t9::load_calculation_input(path);
        project.calculate();
        const auto reference_path = path == "D3" ? e04_t9_fixture::echidna : path;
        auto reference = crysta::load_project(e04_t9::reference_project(reference_path));
        e04_t9::load_scan_observations(reference, reference_path);
        REQUIRE_MESSAGE((project.experiments.size() == reference.experiments.size()),
                        " gate 2 independently loaded experiment modes cover every bank");
        for (std::size_t b = 0; b < project.experiments.size(); ++b) {
            const auto s = edi::capture_pattern(project, b);
            const auto& experiment = *project.experiments[b];
            if (experiment.experiment_type.effective_sample_form() == edi::SampleFormEnum::SINGLE_CRYSTAL) {
                REQUIRE_MESSAGE((!experiment.data && experiment.reflections),
                                "A declared single crystal exposes reflections instead of a powder pattern");
                const auto& rows = *experiment.reflections;
                REQUIRE_MESSAGE((s.current && s.refln_calc && !s.refln_calc->empty() &&
                                 s.refln_calc->size() == rows.intensity_calc.size() &&
                                 (rows.size() == 0 || s.refln_calc->size() == rows.size())),
                                "Single-crystal capture retains every current calculated value for measured or data-free inputs");
                for (int width : {1, 7, 400, 1200, 2400}) {
                    edi::PatternView view;
                    view.columns = width;
                    const auto shown = edi::present_pattern(s, view);
                    CHECK_MESSAGE((shown.current && shown.series.empty()),
                                  "Every pixel width retains single-crystal currency without creating powder curves");
                }
                for (std::size_t r = 0; r < rows.intensity_calc.size(); ++r)
                    CHECK_MESSAGE((std::isfinite((*s.refln_calc)[r]) &&
                                   identical((*s.refln_calc)[r], rows.intensity_calc[r])),
                                  "Every single-crystal calculated reflection survives capture without decimation");
                continue;
            }
            REQUIRE_MESSAGE((s.x && s.calc && s.bkg),
                            " gate 2 every fixture exposes its axis and calculated curves");
            for (const auto& column : {s.calc.samples(), s.bkg}) exercise_decimator(*s.x, *column, *column);
            if (reference.experiments[b].calculation_only) {
                CHECK_MESSAGE((!s.meas && !s.su && !s.resid),
                              " gate 2 calculation-only experiments have no measured, su or residual curve");
                continue;
            }
            REQUIRE_MESSAGE((s.meas && s.su && s.resid),
                            " gate 2 measured fixtures expose every measured, su and residual curve");
            for (auto column : {s.meas, s.resid}) exercise_decimator(*s.x, *column, *column);
            auto low = *s.meas, high = low;
            for (std::size_t i = 0; i < low.size(); ++i) { low[i] -= (*s.su)[i]; high[i] += (*s.su)[i]; }
            exercise_decimator(*s.x, low, high);
        }
    }
}

TEST_CASE("E04-T9 display seams have closed-form nonidentity values") {
    CHECK_MESSAGE((edi::to_display(2500, edi::YScale::Sqrt) == 50), " seam 3 square root maps intensity units");
    CHECK_MESSAGE((edi::to_display(-4, edi::YScale::Sqrt) == -2), " I21 signed sqrt retains negative intensities");
    CHECK_MESSAGE((edi::to_display(1000, edi::YScale::Log10) == 3), " I21 log uses base ten");
    for (double v : {0., -5.}) CHECK_MESSAGE((std::isnan(edi::to_display(v, edi::YScale::Log10))), " I21 nonpositive log values are gaps");
    CHECK_MESSAGE((edi::from_display(-2, edi::YScale::Sqrt) == -4), " seam 3 inverse signed sqrt retains sign");
    CHECK_MESSAGE((edi::from_display(3, edi::YScale::Log10) == 1000), " seam 3 inverse log recovers original units");
    for (const auto& [d, scale, text] : std::vector<std::tuple<double,edi::YScale,std::string>>{
        {3,edi::YScale::Log10,"1000"},{6,edi::YScale::Log10,"1e+06"},
        {50,edi::YScale::Sqrt,"2500"},{-2,edi::YScale::Sqrt,"-4"},{1.5,edi::YScale::Linear,"1.5"}})
        CHECK_MESSAGE((edi::axis_label(d, scale) == text), " seam 14 axis labels use original units and C-locale six-digit formatting");
    CHECK_MESSAGE((edi::pixel_columns(401, 1.25) == 501), " seam 8 device pixel columns floor the scaled width");
    CHECK_MESSAGE((edi::pixel_columns(333, 1.5) == 499), " seam 8 fractional device ratio is not rounded up");
    CHECK_MESSAGE((edi::pixel_columns(.4, 1) == 1), " seam 8 subpixel width retains one column");
}

TEST_CASE("E04-T9 gaps uncertainty panes freshness and phase placement") {
    auto col = [](std::vector<double> v) { return std::make_shared<const std::vector<double>>(std::move(v)); };
    const auto nan = std::numeric_limits<double>::quiet_NaN();
    edi::PatternSource s;
    s.x = col({10,20,30,40,50}); s.meas = col({100,4,2,3,5}); s.su = col({10,9,1,1,1});
    s.calc = {col({80,nan,nan,2,4}), false}; s.bkg = col({1,nan,nan,1,1}); s.resid = col({20,nan,nan,1,1});
    s.current = true; s.excluded = {{20,30}};
    s.phases = {{"a","Alpha",0,col({20,30,35}),{}},{"b","Beta",1,col({25,40}),{}}};
    edi::PatternView view; view.y_scale = edi::YScale::Sqrt;
    const auto p = edi::present_pattern(s, view);
    const auto& m = series(p, edi::SeriesKind::Measured);
    CHECK_MESSAGE((m.bar_low[0] == doctest::Approx(9.486832980505138)), " seam 6 lower error end transforms after subtracting su");
    CHECK_MESSAGE((m.bar_high[0] == doctest::Approx(10.488088481701515)), " seam 6 upper error end transforms after adding su");
    CHECK_MESSAGE((m.bar_low[1] == doctest::Approx(-2.23606797749979)), " seam 6 signed sqrt bar can cross zero");
    const auto& c = series(p, edi::SeriesKind::Calculated);
    CHECK_MESSAGE((std::count_if(c.points.begin(), c.points.end(), [](auto pt) { return std::isnan(pt.x) && std::isnan(pt.y); }) == 1),
                  " I20 contiguous excluded rows produce one gap, never zero-valued points");
    CHECK_MESSAGE((series(p, edi::SeriesKind::Residual).points[0].y == 20),
                  " I21 residual pane remains linear under main-pane transforms");
    REQUIRE_MESSAGE((p.layout.size() == 3), " I24 three panes describe measured projects with phases");
    CHECK_MESSAGE((p.layout[0].pane == edi::Pane::Main && p.layout[0].stretch == .7),
                  " I24 main pane is first with seven tenths of remaining height");
    CHECK_MESSAGE((p.layout[1].pane == edi::Pane::Bragg && p.layout[1].fixed_px == 36),
                  " seam 15 two phases reserve two 18px rows");
    CHECK_MESSAGE((p.layout[2].pane == edi::Pane::Residual && p.layout[2].stretch == .3),
                  " I24 residual is the bottom pane");
    for (const bool included_only : {false, true}) {
        view.included_only = included_only;
        const auto ticks = edi::present_pattern(s, view);
        for (const auto& [id, position, row, low] :
             std::vector<std::tuple<std::string,double,std::size_t,double>>{
                 {"bragg/a",35,2,1.15},{"bragg/b",40,1,.15}}) {
            const auto it = std::find_if(ticks.series.begin(), ticks.series.end(),
                                         [&](const auto& candidate) { return candidate.id == id; });
            REQUIRE_MESSAGE((it != ticks.series.end()), " I24 both phase rows remain present in both toggle states");
            const auto& tick = *it;
            REQUIRE_MESSAGE((tick.points.size() == 3),
                            " ADR-0044 only the included tick's two endpoints and gap survive in either toggle state");
            CHECK_MESSAGE((tick.points[0].x == position && tick.points[1].x == position &&
                           std::isnan(tick.points[2].x) && std::isnan(tick.points[2].y)),
                          " ADR-0044 excluded boundaries and interior ticks are hidden while every included tick remains");
            REQUIRE_MESSAGE((tick.rows.size() == tick.points.size()), " I16 tick endpoints retain aligned row provenance");
            CHECK_MESSAGE((tick.rows[0] == row), " I16 included ticks keep their original reflection row after masking");
            CHECK_MESSAGE((tick.points[0].y == doctest::Approx(low) && tick.points[1].y == doctest::Approx(low + .7)),
                          " seam 15 first structure is above the second, ticks cover central seventy percent");
        }
    }
    view.included_only = false;
    view.y_scale = edi::YScale::Log10;
    const auto log = edi::present_pattern(s, view);
    CHECK_MESSAGE((std::isnan(series(log, edi::SeriesKind::Measured).bar_low[1])), " I21 nonpositive lower log error end stays NaN");
    auto project = edi::load_project(e04_t9_fixture::silicon); project.calculate();
    project.structure().cell.length_a.value += .125;
    const auto stale = edi::capture_pattern(project, 0);
    CHECK_MESSAGE((!stale.current && !stale.calc && !stale.bkg && !stale.resid && stale.phases.empty()),
                  " I22 stale capture cannot expose computed columns or reflections");
}
TEST_CASE("E04-T9 I17 identity modes and I23 authoritative style colors") {
    const std::vector<double> x{10,11,12,13,14,15}, y{2,8,1,7,4,6};
    const auto all = edi::decimate_min_max(x,y,y,10,15,0);
    CHECK_MESSAGE((all == std::vector<std::size_t>{0,1,2,3,4,5}), " I17 zero columns retain full-resolution visible rows");
    const std::vector<double> disorder{10,13,11,14,12,15};
    CHECK_MESSAGE((edi::decimate_min_max(disorder,y,y,10,15,1) == all), " I17 nonmonotonic axes retain all visible rows");
    CHECK_MESSAGE((edi::decimate_min_max(x,y,y,10,15,2) == all), " I17 pixel columns with at most four rows retain every row");
    // Styling is a unit property: hand-authored columns reach every renderer role.
    // Full physical capture and calculation remain exercised by the corpus integration case above.
    auto col = [](std::vector<double> values) { return std::make_shared<const std::vector<double>>(std::move(values)); };
    edi::PatternSource source;
    source.x = col(x); source.meas = col(y); source.su = col({1,1,1,1,1,1});
    source.calc = {col({1,7,0,6,3,5}), false}; source.bkg = col({1,1,1,1,1,1}); source.resid = col({1,1,1,1,1,1});
    source.phases = {{"phase","Phase",0,col({11,13}),{}}}; source.current = true;
    const auto p = edi::present_pattern(source,{});
    // Owner 2026-10-02,  item 7 requests thinner residual and Bragg lines.
    // Their 1-px values below are labelled regression pins of the chosen style;
    // the positive/thinner invariant separately proves the owner requirement.
    CHECK_MESSAGE(p.y_residual.title == "Residual",
                  " owner chart item 4 names the residual presentation axis Residual");
    // Owner colours: published data/palettes/PROVENANCE.md, ADR-0084. The default
    // table has three experiments; the first spare structure retains role position 2.
    const auto& styles = edi::pattern_style_table();
    for (const auto& [kind, light, dark, width] : std::vector<std::tuple<edi::SeriesKind,std::string,std::string,double>>{
        {edi::SeriesKind::Measured,"#618EC8","#6E92CB",2},
        {edi::SeriesKind::Calculated,"#E5533D","#F26A55",2},
        {edi::SeriesKind::Background,"#8A8A8A","#969696",1},
        {edi::SeriesKind::Residual,"#737373","#B0B0B0",1},
        {edi::SeriesKind::BraggTicks,"#DB7A12","#F5961A",1}}) {
        const auto& s = series(p,kind);
        const auto style = std::find_if(styles.begin(),styles.end(),[&](const auto& v){return v.key==s.style;});
        REQUIRE_MESSAGE(style != styles.end(), " I23 every series resolves to the one authoritative style table");
        if (kind == edi::SeriesKind::Residual || kind == edi::SeriesKind::BraggTicks) {
            const double prior_width = kind == edi::SeriesKind::Residual ? 2.0 : 1.5;
            CHECK_MESSAGE((style->width_px > 0.0 && style->width_px < prior_width),
                          " owner chart item 7 keeps lines visible and thinner than their prior widths");
        }
        CHECK_MESSAGE((style->light == light && style->dark == dark && style->width_px == width),
                      " I23 role styles follow the shared published palette and retained widths; one-pixel widths are labelled regression pins");
        if (kind == edi::SeriesKind::Measured)
            CHECK_MESSAGE(style->marker_px == 5,
                          " I23 ADR-0017 section 15 measured markers have the owner-reviewed size");
    }
    const auto band = std::find_if(styles.begin(),styles.end(),[](const auto& s){return s.light=="#8C8C8C";});
    REQUIRE_MESSAGE(band != styles.end(), " P13 excluded band has the reference grey style");
    CHECK_MESSAGE((band->dark == "#8C8C8C" && band->opacity == .15), " seam 13 band opacity and grey are identical in both themes");
}
#else
#define E04_T9_RED(name) TEST_CASE(name) { FAIL_CHECK(" accepted presentation contract is not implemented on the red-first base"); }
E04_T9_RED(" gate 1 every CLI presentation equals crysta's independently loaded categories")
E04_T9_RED(" gate 2 independent pixel extrema over corpus and stress measurements")
E04_T9_RED(" display seams have closed-form nonidentity values")
E04_T9_RED(" gaps uncertainty panes freshness and phase placement")
E04_T9_RED(" I17 identity modes and I23 authoritative style colors")
#endif
