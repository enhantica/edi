#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>

#if __has_include("edi/report_model.hpp")
#include "../../project_copy.hpp"
#include "canonical_encoding.hpp"
#include "edi/background_estimate.hpp"
#include "edi/io.hpp"
#include "edi/presentation.hpp"
#include "edi/report_model.hpp"
#include "edi/scan.hpp"
#include "edi/structure_scene.hpp"
#define HAS_REPORT_MODEL 1
#endif

TEST_CASE("Report JSON carries shortest-roundtrip doubles without dropping fields") {
#ifdef HAS_REPORT_MODEL
    edi::ReportModel model;
    model.generated = "2026-10-13 16:00 UTC";
    model.name = "numeric_model";
    model.correlations.emplace();
    auto& input = *model.correlations;
    const std::array<double, 4> values{.1, -0.0, std::numeric_limits<double>::denorm_min(),
                                       std::numeric_limits<double>::max()};
    input.labels = {"p0", "p1"};
    input.values.assign(values.begin(), values.end());
    input.available = 2;
    input.level = .125;
    input.empty_text = "independent chart text";
    const auto text = edi::report_to_json(model);
    const auto restored = edi::report_from_json(text);
    REQUIRE_MESSAGE(restored.correlations.has_value(),
                    "The versioned report JSON retains its actual numeric correlation payload");
    const auto& output = *restored.correlations;
    REQUIRE_MESSAGE(output.values.size() == values.size(),
                    "Every actual numeric payload field survives the schema-one round trip");
    CHECK_MESSAGE((restored.schema_version == 1 && restored.generated == model.generated &&
                   restored.name == model.name),
                  "The schema and fixed UTC timestamp survive JSON unchanged");
    for (std::size_t index = 0; index < values.size(); ++index) {
        CHECK_MESSAGE((std::bit_cast<std::uint64_t>(output.values[index]) ==
                       std::bit_cast<std::uint64_t>(values[index])),
                      "JSON keeps decimal, signed-zero, subnormal and maximal finite double bits");
    }
    CHECK_MESSAGE((output.labels == input.labels && output.available == input.available &&
                   output.level == input.level && output.empty_text == input.empty_text),
                  "JSON retains each chart's identities, count, threshold and display text");
    CHECK_MESSAGE((edi::report_to_json(restored) == text),
                  "The actual report model re-serializes with byte-identical canonical JSON");
#else
    FAIL_CHECK("The planned versioned core report model must exist");
#endif
}

TEST_CASE("Report JSON retains hostile UTF8 text and encodes nonfinite values as null") {
#ifdef HAS_REPORT_MODEL
    edi::ReportModel model;
    model.generated = "2026-10-13 16:00 UTC";
    model.title = "Co\"Si\" <b>&amp;</b></script><script>alert(1)</script>\t"
                  "\xe2\x80\xa8\xe2\x80\xa9\xf0\x9d\x9b\x82";
    model.authors = "Ada Lovelace; Émile O'Brien";
    model.description = "A backslash \\ and an apostrophe '";
    model.correlations.emplace();
    model.correlations->labels = {"p0", "p1"};
    model.correlations->values = {.1, std::numeric_limits<double>::quiet_NaN(),
                                 std::numeric_limits<double>::infinity(),
                                 -std::numeric_limits<double>::infinity()};
    const auto text = edi::report_to_json(model);
    CHECK_MESSAGE((text.find("NaN") == std::string::npos &&
                   text.find("Infinity") == std::string::npos && text.find("null") != std::string::npos),
                  "Nonfinite numeric payloads are valid JSON null instead of nonstandard tokens");
    const auto restored = edi::report_from_json(text);
    CHECK_MESSAGE((restored.title == model.title && restored.authors == model.authors &&
                   restored.description == model.description),
                  "JSON recovers every hostile UTF8 text without HTML or entity interpretation");
    CHECK_MESSAGE((edi::report_to_json(restored) == text),
                  "Null and escaped text retain canonical report JSON bytes");
#else
    FAIL_CHECK("The planned versioned core report model must exist");
#endif
}

#ifdef HAS_REPORT_MODEL
namespace {
template <class Viewport>
void check_report_viewport(Viewport viewport) {
    CHECK_MESSAGE((viewport.width == 800 && viewport.height == 600 && viewport.top_band == 0),
                  "The shared report viewport retains its declared dimensions and no top band");
    if constexpr (requires { viewport.side_band; }) {
        // Before: {800, 600, 0}. After: reserve 120 px at both sides for the legend.
        CHECK_MESSAGE(viewport.side_band == 120,
                      "Every report renderer starts from the shared viewport with its legend clearance");
    } else {
        FAIL_CHECK("The shared report viewport must reserve the owner's legend bands");
    }
}
template <class Options>
void check_optional_group_order(Options options) {
    const auto project = edi::empty_project("empty_report", "independent option input");
    options.generated = "2026-10-13 16:00 UTC";
    if constexpr (requires { options.hidden; }) {
        options.hidden = {"reflections", "charts"};
        const auto model = edi::build_report(project, options);
        CHECK_MESSAGE(model.generated == options.generated,
                      "An explicit report timestamp remains the supplied UTC text");
        options.hidden = {"charts", "reflections"};
        CHECK_MESSAGE((edi::report_to_json(edi::build_report(project, options)) ==
                       edi::report_to_json(model)),
                      "Reordering optional exclusion keys never reorders or changes report records");
    } else {
        FAIL_CHECK("The current report API excludes optional groups while always retaining its records");
    }
}
}

#endif

TEST_CASE("Report options retain section order and an explicitly fixed UTC timestamp") {
#ifdef HAS_REPORT_MODEL
    check_optional_group_order(edi::ReportOptions{});
    check_report_viewport(edi::kReportViewport);
#else
    FAIL_CHECK("The planned versioned core report builder must exist");
#endif
}

#ifdef HAS_REPORT_MODEL
namespace {
template <class Pattern>
decltype(auto) pattern_payload(Pattern& pattern) {
    if constexpr (requires { pattern.presentation; }) return (pattern.presentation);
    else return (pattern);
}
template <class Model>
void carry_presentations(Model model) {
    if constexpr (requires {
                      model.experiments.front().pattern;
                      model.structures.front().scene;
                      model.structures.front().view;
                      model.structures.front().drawing;
                  }) {
        using Pattern = std::remove_cvref_t<decltype(pattern_payload(model.experiments.front().pattern))>;
        using Drawing = std::remove_cvref_t<decltype(model.structures.front().drawing)>;
        CHECK_MESSAGE(((std::is_same_v<Pattern, edi::PatternPresentation>)),
                      "The report keeps the existing full PatternPresentation type");
        CHECK_MESSAGE(((std::is_same_v<Drawing, edi::SceneDrawing>)),
                      "The report keeps the existing SceneDrawing instance contract");
        model.experiments.emplace_back();
        model.structures.emplace_back();
        auto& pattern = pattern_payload(model.experiments.back().pattern);
        edi::PatternSeries measured;
        measured.kind = edi::SeriesKind::Measured;
        measured.id = "meas";
        measured.style = "meas";
        const auto nan = std::numeric_limits<double>::quiet_NaN();
        measured.points = {{1, 100}, {nan, nan}, {3, 110}};
        measured.rows = {0, edi::kNoRow, 2};
        measured.bar_low = {90, nan, 100};
        measured.bar_high = {112, nan, 122};
        pattern.series.push_back(measured);
        pattern.layout = {
            {edi::Pane::Main, .7, 0}, {edi::Pane::Bragg, 0, 36}, {edi::Pane::Residual, .3, 0}};
        auto& structure = model.structures.back();
        edi::SceneAtom left, right;
        left.centre = {0, 0, 0};
        right.centre = {1, 0, 0};
        left.radius = right.radius = .2;
        left.ellipsoid = true;
        left.semi_axes = {.2, .35, .5};
        left.orientation = {std::cos(.3), 0, std::sin(.3), 0};
        edi::ScenePart part;
        part.fraction = 1;
        part.color = {12, 34, 56};
        left.parts.push_back(part);
        right.parts.push_back(part);
        structure.scene.atoms = {left, right};
        edi::SceneBond bond;
        bond.start = left.centre;
        bond.end = right.centre;
        bond.distance = 1;
        bond.color_1 = bond.color_2 = part.color;
        structure.scene.bonds.push_back(bond);
        structure.scene.frame.half_width = structure.scene.frame.half_height = 2;
        structure.scene.frame.target = {.5, 0, 0};
        structure.scene.frame.view_direction = {0, 0, 1};
        structure.scene.frame.view_up = {0, 1, 0};
        structure.view = edi::default_view(structure.scene);
        structure.drawing = edi::scene_drawing(structure.scene, {800, 600, 0});
        REQUIRE_MESSAGE(
            (!structure.drawing.spheres.empty() && !structure.drawing.cylinders.empty()),
            "The independent drawing witness contains atoms and a bond along +x");
        const auto text = edi::report_to_json(model);
        const auto restored = edi::report_from_json(text);
        CHECK_MESSAGE((edi::report_to_json(restored) == text),
                      "Pattern gaps, asymmetric bar ends, pane layout and scene instances survive "
                      "JSON whole");
        const auto& out = pattern_payload(restored.experiments.back().pattern);
        REQUIRE_MESSAGE((out.series.size() == 1 && out.series[0].points.size() == 3),
                        "The report must retain every presented series point including its gap");
        CHECK_MESSAGE(
            (std::isnan(out.series[0].points[1].x) && std::isnan(out.series[0].points[1].y)),
            "A presented NaN gap remains a gap after report serialization");
        CHECK_MESSAGE(
            (out.series[0].bar_low[0] == 90 && out.series[0].bar_high[0] == 112),
            "The report retains unequal bar ends instead of recomputing a symmetric error");
        const auto& drawing = restored.structures.back().drawing;
        REQUIRE_MESSAGE((drawing.spheres.size() == structure.drawing.spheres.size() &&
                         drawing.cylinders.size() == structure.drawing.cylinders.size()),
                        "Every existing-core sphere and half-bond instance remains in the report");
        for (std::size_t i = 0; i < drawing.cylinders.size(); ++i) {
            CHECK_MESSAGE(
                (drawing.cylinders[i].rotation == structure.drawing.cylinders[i].rotation),
                "A bond's nonidentity quaternion must survive the report's serialization");
        }
        CHECK_MESSAGE(
            (drawing.spheres[0].rotation == structure.drawing.spheres[0].rotation &&
             drawing.spheres[0].scale.y == structure.drawing.spheres[0].scale.y),
            "An anisotropic nonidentity ellipsoid keeps the existing core orientation and scale");
    } else {
        FAIL_CHECK("The model must carry the existing pattern, scene, view and drawing outputs");
    }
}
}  // namespace
#endif

TEST_CASE("Report JSON retains existing presentation and drawing outputs at nontrivial seams") {
#ifdef HAS_REPORT_MODEL
    carry_presentations(edi::ReportModel{});
#else
    FAIL_CHECK("The planned report presentation and drawing model must exist");
#endif
}

#ifdef HAS_REPORT_MODEL
namespace {
namespace fs = std::filesystem;

std::string report_fixture_bytes(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    REQUIRE_MESSAGE(file.is_open(), "The scan fixture file can be read");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

std::map<fs::path, std::string> report_fixture_files(const fs::path& root) {
    std::map<fs::path, std::string> files;
    for (const auto& entry : fs::recursive_directory_iterator(root)) {
        if (entry.is_regular_file())
            files.emplace(entry.path().lexically_relative(root),
                          report_fixture_bytes(entry.path()));
    }
    return files;
}

enum class ScanReportInput { RefusedResults, UnreadableMeasurement, LegacyAuto, Readable };

void check_due_scan_report(ScanReportInput input) {
    const auto source = fs::path(__FILE__).parent_path() /
                        "../../fixtures/background_estimate/projects/fitted-auto-polynomial";
    const test_support::ProjectCopy copy(source);
    const auto root = copy.path();
    const auto bank = root / "experiments/d20.edi";
    const auto analysis = root / "analysis/analysis.edi";
    const auto results = root / "analysis/results.csv";
    constexpr std::array values{401.0, -117.0, -9.0};
    constexpr std::array errors{0.25, 0.5, 0.75};
    constexpr std::array starts{400.0, -116.0, -8.0};
    constexpr std::array names{"d20.background.0.coef", "d20.background.1.coef",
                               "d20.background.2.coef"};
    const bool legacy = input == ScanReportInput::LegacyAuto;
    const bool refused_csv = input == ScanReportInput::RefusedResults || legacy;
    const bool unreadable_measurement = input == ScanReportInput::UnreadableMeasurement;
    const bool fallback = input != ScanReportInput::Readable;

    auto text = report_fixture_bytes(bank);
    const auto begin = text.find("_background.coef\n");
    REQUIRE(begin != std::string::npos);
    const auto end = text.find("\n\n", begin);
    REQUIRE(end != std::string::npos);
    text.replace(begin, end - begin,
                 "_background.coef\n0 0 401.00(25)\n1 1 -117.0(5)\n2 2 -9.00(75)");
    for (const auto* tag :
         {"_background_estimate.inputs_digest ", "_background_estimate.points_digest "}) {
        const auto start = text.find(tag);
        REQUIRE(start != std::string::npos);
        text.erase(start, text.find('\n', start) + 1 - start);
    }
    std::ofstream(bank) << text;
    auto settled = edi::load_project(root.string());
    auto& seed = settled.experiment();
    edi::retain_background_estimate(seed);
    REQUIRE_FALSE(edi::background_estimate_due(seed));
    if (!legacy) {
        std::ostringstream digests;
        digests << std::hex << std::setfill('0') << "_background_estimate.inputs_digest "
                << std::setw(16) << seed.background_estimate_inputs
                << "\n_background_estimate.points_digest " << std::setw(16)
                << seed.background_estimate_points << '\n';
        const auto settings = text.find("_background_estimate.max_terms 3\n");
        REQUIRE(settings != std::string::npos);
        if (fallback)
            text[settings + std::string_view("_background_estimate.max_terms ").size()] = '1';
        text.insert(settings, digests.str());
        std::ofstream(bank) << text;
    }

    std::ofstream(analysis)
        << "_edi.schema_version 3\n_fitting_mode.type sequential\n"
           "_sequential_fit.data_dir scan\n_sequential_fit.file_pattern *.xy\n"
           "_sequential_fit.template_file p0.xy\n"
           "loop_\n_fit_parameter.id\n_fit_parameter.start_value\n_fit_parameter.start_"
           "uncertainty\n"
           "d20.background.0 400 .\nd20.background.1 -116 .\nd20.background.2 -8 .\n";
    fs::create_directory(root / "scan");
    {
        std::ofstream measured(root / "scan/p0.xy");
        if (unreadable_measurement) {
            measured << "the selected scan has no readable measured data\n";
        } else {
            const auto& data = *seed.data;
            measured << std::setprecision(17);
            for (std::size_t i = 0; i < data.axis().size(); ++i)
                measured << data.axis()[i] << ' ' << data.intensity_meas[i] << ' '
                         << data.intensity_meas_su[i] << '\n';
        }
    }
    if (refused_csv) {
        std::ofstream(results) << "bad_scan_header\n";
    } else {
        std::ofstream csv(results);
        csv << "file_path,fit_result.reduced_chi_square,fit_result.success,fit_result.iterations";
        for (const auto* name : names) csv << ',' << name << ',' << name << ".uncertainty";
        for (const auto* name : names) csv << ",start." << name;
        csv << "\nscan/p0.xy,2,True,1,401,0.25,-117,0.5,-9,0.75,400,-116,-8\n";
    }

    auto project = edi::load_project(root.string());
    const auto& experiment = project.experiment();
    const auto datasets = edi::scan_datasets(project);
    REQUIRE(datasets.files == std::vector<std::string>{"p0.xy"});
    if (refused_csv) {
        REQUIRE_THROWS(edi::scan_notes_report(project));
    } else {
        REQUIRE_NOTHROW(edi::scan_notes_report(project));
    }
    if (unreadable_measurement) {
        REQUIRE_THROWS(
            edi::read_scan_dataset(datasets.directory, "p0.xy", experiment.effective_beam_mode()));
    }
    REQUIRE(edi::background_estimate_mode(experiment) == "auto");
    REQUIRE(edi::background_estimate_due(experiment) == fallback);
    REQUIRE(experiment.background_estimate_points == seed.background_estimate_points);
    const auto check_held_values = [&] {
        REQUIRE(experiment.background_terms.size() == values.size());
        for (std::size_t i = 0; i < values.size(); ++i) {
            const auto& coefficient = experiment.background_terms[i]->coef;
            CHECK(coefficient.value.get() == values[i]);
            CHECK(coefficient.uncertainty.get() == std::optional(errors[i]));
            CHECK(coefficient.start_value.get() == std::optional(starts[i]));
        }
    };
    check_held_values();
    const auto input_digest = experiment.background_estimate_inputs;
    const auto held = edi::detail::canonical_encoding(project);
    const auto disk = report_fixture_files(root);
    edi::ReportOptions options;
    options.hidden = {"charts", "data", "reflections", "correlations", "evolution"};
    const auto report = edi::build_report(project, options);
    CHECK_MESSAGE(edi::detail::canonical_encoding(project) == held,
                  "Preparing the report leaves the loaded project unchanged");
    CHECK(edi::background_estimate_due(experiment) == fallback);
    CHECK(experiment.background_estimate_inputs == input_digest);
    CHECK(experiment.background_estimate_points == seed.background_estimate_points);
    CHECK_MESSAGE(report_fixture_files(root) == disk,
                  "Preparing the report leaves every project file unchanged");

    for (std::size_t i = 0; i < values.size(); ++i) {
        CAPTURE(names[i]);
        const auto parameter =
            std::find_if(report.parameters.begin(), report.parameters.end(),
                         [&](const auto& row) { return row.unique_name == names[i]; });
        CHECK_MESSAGE(parameter != report.parameters.end(),
                      "The report keeps the authored background term");
        if (parameter == report.parameters.end()) continue;
        CHECK_MESSAGE(parameter->value == values[i], "The report keeps the held background value");
        CHECK_MESSAGE(parameter->su == std::optional(errors[i]),
                      "The report keeps the finite fitted s.u.");
        CHECK_FALSE(parameter->su_rank);
        CHECK(parameter->start == (fallback ? std::nullopt : std::optional(starts[i])));
        CHECK(parameter->start_cell.empty() == fallback);
    }
}
}  // namespace
#endif

TEST_CASE("A scan report keeps held background values when its dataset cannot be read") {
#ifdef HAS_REPORT_MODEL
    SUBCASE("Refused results with changed estimate settings") {
        check_due_scan_report(ScanReportInput::RefusedResults);
    }
    SUBCASE("Unreadable measurement with changed estimate settings") {
        check_due_scan_report(ScanReportInput::UnreadableMeasurement);
    }
    SUBCASE("Refused results with no recorded estimate digest") {
        check_due_scan_report(ScanReportInput::LegacyAuto);
    }
    SUBCASE("Readable scan") { check_due_scan_report(ScanReportInput::Readable); }
#else
    FAIL_CHECK("The native report builder must be available");
#endif
}
