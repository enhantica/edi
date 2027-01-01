// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <array>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "edi/io.hpp"
#include "edi/model.hpp"
#include "edi/presentation.hpp"
#include "edi/scan.hpp"

namespace {
namespace fs = std::filesystem;
using Rows = std::vector<std::array<double, 3>>;
constexpr auto tof = edi::BeamModeEnum::TIME_OF_FLIGHT;

// A constant-background fit: 6–7.1 Å on the authored TOF calibration, beyond the
// cubic cell's longest spacing of 3 Å. No reflection contributes to the objective.
constexpr std::string_view crystal = R"(data_crystal
_edi.schema_version 3
_cell.length_a 3
_cell.length_b 3
_cell.length_c 3
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
_space_group.name_h_m 'P 1'
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.wyckoff_letter
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
Si1 Si 0 0 0 a 1 0 Biso
)";
constexpr std::string_view experiment = R"(_edi.schema_version 3
_experiment_type.sample_form powder
_experiment_type.radiation_probe neutron
_experiment_type.scattering_type bragg
_experiment_type.beam_mode 'time-of-flight'
_peak.type tof-pseudo-voigt
_peak.broad_gauss_sigma_0 1
_peak.broad_gauss_sigma_1 0
_peak.broad_gauss_sigma_2 1
_peak.broad_lorentz_gamma_0 1
_peak.broad_lorentz_gamma_1 0
_peak.broad_lorentz_gamma_2 0
_peak.cutoff_fwhm 5
_instrument.calib_d_to_tof_offset 0
_instrument.calib_d_to_tof_linear 1000
_instrument.calib_d_to_tof_quadratic 0
_instrument.setup_twotheta_bank 90
_background.type polynomial
_background.origin 6000
loop_
_background.id
_background.order
_background.coef
c0 0 5()
loop_
_linked_structure.structure_id
_linked_structure.scale
crystal 1
)";
constexpr std::string_view measured =
    "6000 100 2\n6100 144\n6200 81 -3\n6300 64 0\n6400 49 1e-14\n6500 36 4\n"
    "6600 0 2\n6700 -6 3\n6800 0\n6900 -5 -1\n7000 0 0\n7100 -4 1e-14\n";
constexpr std::string_view missing =
    "6000 100\n6100 144\n6200 81\n6300 64\n6400 49\n6500 36\n6600 0\n6700 -6\n";
// The only admitted nonpositive measurements have measured uncertainties (2 and 3).
// Zero/tiny supplied s.u. retains a bin at zero weight, unlike a missing or negative s.u.
const Rows mixed_rows{{6000, 100, 2}, {6100, 144, 12}, {6200, 81, 9}, {6300, 64, 0},
                      {6400, 49, 0}, {6500, 36, 4}, {6600, 0, 2}, {6700, -6, 3},
                      {7000, 0, 0}, {7100, -4, 0}};
const Rows missing_rows{{6000, 100, 10}, {6100, 144, 12}, {6200, 81, 9}, {6300, 64, 8},
                        {6400, 49, 7}, {6500, 36, 6}};

struct Workspace {
    const fs::path root = fs::temp_directory_path() /
                          ("edi-load-rule-" + std::to_string(std::random_device{}()));
    Workspace() { REQUIRE_MESSAGE(fs::create_directory(root), "The test has its own new folder"); }
    ~Workspace() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
    Workspace(const Workspace&) = delete;
    Workspace& operator=(const Workspace&) = delete;

    void write(const fs::path& path, std::string_view text) const {
        fs::create_directories((root / path).parent_path());
        std::ofstream out(root / path);
        out << text;
        REQUIRE_MESSAGE(out.good(), "The authored input was written: " << path.string());
    }

    void project(std::string_view analysis, std::string_view data, std::string name = "bank") const {
        write("project.edi", "_edi.schema_version 3\n");
        write("structures/crystal.edi", crystal);
        write("analysis/analysis.edi", "_edi.schema_version 3\n_minimizer.max_iterations 12\n" + std::string(analysis));
        write_bank(data, name);
    }

    void write_bank(std::string_view source, const std::string& name) const {
        write("experiments/" + name + ".edi", "data_" + name + '\n' + std::string(experiment) + std::string(source));
    }
};

void equal_rows(const std::vector<double>& x, const std::vector<double>& y,
                const std::vector<double>& su, const Rows& truth) {
    CHECK_MESSAGE(x.size() == truth.size(), "The observed grid includes exactly the authored admitted bins");
    REQUIRE_MESSAGE((y.size() == x.size() && su.size() == x.size()), "Each bin carries its intensity and s.u.");
    for (std::size_t i = 0, j = 0; i < truth.size(); ++i) {
        const auto [axis, intensity, sigma] = truth[i];
        CAPTURE(axis);
        while (j < x.size() && x[j] < axis) ++j;
        CHECK_MESSAGE((j < x.size() && x[j] == axis), "This authored coordinate is present");
        if (j == x.size() || x[j] != axis) continue;
        CHECK_MESSAGE(y[j] == intensity, "The signed intensity survives at its own coordinate");
        const bool weight_matches = sigma == 0 ? su[j] == 0 : su[j] == doctest::Approx(sigma).epsilon(1e-11);
        CHECK_MESSAGE(weight_matches,
                      "The bin's s.u. gives its authored 1/s.u.² weight, or zero when unmeasured");
    }
}

void match(const edi::PdDataBase& data, const Rows& truth) {
    equal_rows(data.axis(), data.intensity_meas.get(), data.intensity_meas_su.get(), truth);
}

void match(const edi::PatternSource& data, const Rows& truth) {
    REQUIRE_MESSAGE((data.x && data.meas && data.su), "The fitted pattern publishes all three measured columns");
    equal_rows(*data.x, *data.meas, *data.su, truth);
}

// The weighted constant and raw chi-square test the actual fit, in addition to
// inspecting the input and result grids. The calculation uses only authored data.
void check_fit(const edi::FitResultBase& result, const Rows& truth, std::size_t banks = 1,
               std::size_t result_constants = 1) {
    double sum_w = 0, sum_wy = 0;
    std::size_t used = 0;
    for (const auto& [x, y, su] : truth) {
        if (su == 0) continue;
        const double w = 1 / (su * su);
        sum_w += w;
        sum_wy += w * y;
        ++used;
    }
    const double mean = sum_wy / sum_w;
    double chi = 0;
    for (const auto& [x, y, su] : truth) {
        if (su > 0) chi += (y - mean) * (y - mean) / (su * su);
    }
    CHECK_MESSAGE(result.n_points_fitted == used * banks, "Only authored bins with positive weight enter the fit");
    CHECK_MESSAGE(result.values.size() == result_constants, "The reported fit values contain the expected constants");
    for (const auto& [name, value] : result.values) {
        CAPTURE(name);
        CHECK_MESSAGE(value == doctest::Approx(mean).epsilon(1e-6), "The fit obtains the weighted mean");
    }
    CHECK_MESSAGE(result.reduced_chi_square == doctest::Approx(chi / static_cast<double>(used - 1)).epsilon(1e-6),
                  "Reduced chi-square uses the signed observations and their weights");
}

const fs::path fixtures = fs::path(__FILE__).parent_path() / "../../fixtures/loading_one_rule";
constexpr std::string_view scan = "_sequential_fit.data_dir scan\n_sequential_fit.file_pattern '*.xye'\n";
}  // namespace

TEST_CASE("the single and locally linked powder readers fit the authored signed bins") {
    const Workspace work;
    work.write("source.xye", measured);
    SUBCASE("single raw load") {
        work.project("_fitting_mode.type single\n", "_data_range.time_of_flight_min 6000\n_data_range.time_of_flight_max 7100\n_data_range.time_of_flight_step 100\n");
        auto project = edi::load_project(work.root.string());
        auto data = edi::experiment_with_plain_data(project.experiment(), (work.root / "source.xye").string(), false);
        REQUIRE_MESSAGE(data.experiment.data.has_value(), "The plain reader loaded a measured pattern");
        const auto& pattern = *data.experiment.data;
        match(pattern, mixed_rows);
        check_fit(project.fit(pattern.axis(), pattern.intensity_meas.get(), pattern.intensity_meas_su.get()), mixed_rows);
    }
    SUBCASE("open a local file link") {
        work.project("_fitting_mode.type single\n", "_data_source.path source.xye\n");
        auto project = edi::load_project(work.root.string());
        match(edi::capture_pattern(project, 0), mixed_rows);
        check_fit(project.fit(), mixed_rows);
    }
}

TEST_CASE("folder scan preview and fit preserve the authored bins and weights in every mode") {
    const Workspace work;
    SUBCASE("independent scan") {
        work.write("scan/01.xye", measured);
        work.project("_fitting_mode.type independent\n" + std::string(scan), "_data_source.path scan/01.xye\n");
        auto project = edi::load_project(work.root.string());
        match(edi::read_scan_dataset((work.root / "scan").string(), "01.xye", tof), mixed_rows);
        int fitted = 0;
        const auto result = project.fit_independent({}, {}, {}, {}, {}, [&](const auto&, const auto& pattern) {
            match(pattern().at(0), mixed_rows);
            ++fitted;
        });
        REQUIRE_MESSAGE((result.scan_outcome && fitted == 1), "The independent member actually completed a fit");
        check_fit(*result.scan_outcome, mixed_rows);
    }
    SUBCASE("sequential scan") {
        work.write("scan/01.xye", measured);
        work.write("scan/02.xye", measured);
        work.project("_fitting_mode.type sequential\n" + std::string(scan), "_data_source.path scan/01.xye\n");
        auto project = edi::load_project(work.root.string());
        int fitted = 0;
        const auto result = project.fit_sequential({}, {}, {}, {}, {}, [&](const auto&, const auto& pattern) {
            match(pattern().at(0), mixed_rows);
            ++fitted;
        });
        REQUIRE_MESSAGE((result.scan_outcome && fitted == 2), "Both sequential members actually completed fits");
        check_fit(*result.scan_outcome, mixed_rows);
    }
    SUBCASE("sequential series of two-bank joint fits") {
        work.write("scan/01_a.xye", measured);
        work.write("scan/01_b.xye", measured);
        work.project(
            "_fitting_mode.type sequential\n_sequential_fit.data_dir scan\n"
            "loop_\n_sequential_fit_experiment.experiment_id\n_sequential_fit_experiment.file_pattern\n"
            "bank '*_a.xye'\nsecond '*_b.xye'\n", "_data_source.path scan/01_a.xye\n");
        work.write_bank("_data_source.path scan/01_b.xye\n", "second");
        auto project = edi::load_project(work.root.string());
        int fitted = 0;
        const auto result = project.fit_sequential({}, {}, {}, {}, {}, [&](const auto&, const auto& pattern) {
            const auto banks = pattern();
            REQUIRE_MESSAGE(banks.size() == 2, "The member's joint fit includes both banks");
            for (const auto& bank : banks) match(bank, mixed_rows);
            ++fitted;
        });
        REQUIRE_MESSAGE((result.scan_outcome && fitted == 1), "The joint member actually completed its fit");
        check_fit(*result.scan_outcome, mixed_rows, 2, 2);
    }
    SUBCASE("parametric fit across the scan") {
        work.write("scan/01.xye", measured);
        work.write("scan/02.xye", measured);
        work.project("_fitting_mode.type joint\n" + std::string(scan), "_data_source.path scan/01.xye\n");
        auto project = edi::load_project(work.root.string());
        std::vector<std::vector<double>> grids;
        const auto result = project.fit_parametric({}, {}, {}, {}, {}, {}, [&](const auto& frame) {
            grids.clear();
            for (const auto& point : frame.points) grids.push_back(point.grid);
        });
        REQUIRE_MESSAGE(grids.size() == 2, "The parametric fit evaluated both authored scan members");
        std::vector<double> weighted_axis;
        for (const auto& [x, y, su] : mixed_rows) {
            if (su != 0) weighted_axis.push_back(x);
        }
        for (const auto& grid : grids)
            CHECK_MESSAGE(grid == weighted_axis, "Each parametric member uses exactly the weighted coordinates");
        check_fit(result, mixed_rows, 2);
    }
    SUBCASE("a negative-bin error differs from the ten positive placeholders") {
        std::string source;
        Rows positive;
        for (int i = 0; i < 10; ++i) {
            const int x = 6000 + 100 * i;
            const int su = 10 + i;
            source += std::to_string(x) + " " + std::to_string(su * su) + " 1\n";
            positive.push_back({static_cast<double>(x), static_cast<double>(su * su), static_cast<double>(su)});
        }
        work.write("scan/01.xye", source + "7000 -7 2\n");
        work.project("_fitting_mode.type independent\n" + std::string(scan), "_data_source.path scan/01.xye\n");
        auto project = edi::load_project(work.root.string());
        const auto preview = edi::read_scan_dataset((work.root / "scan").string(), "01.xye", tof);
        const auto& sigma = preview.intensity_meas_su.get();
        REQUIRE_MESSAGE(sigma.size() >= positive.size(), "All positive counts are present in the preview");
        for (std::size_t i = 0; i < positive.size(); ++i)
            CHECK_MESSAGE(sigma[i] == positive[i][2], "A signed bin cannot validate a positive placeholder in preview");
        bool fitted = false;
        project.fit_independent({}, {}, {}, {}, {}, [&](const auto&, const auto& pattern) {
            const auto used = pattern().at(0);
            REQUIRE_MESSAGE(used.su, "The fitted member provides its standard uncertainties");
            REQUIRE_MESSAGE(used.su->size() >= positive.size(), "All positive counts are present in the fit");
            for (std::size_t i = 0; i < positive.size(); ++i)
                CHECK_MESSAGE(used.su->at(i) == positive[i][2], "A signed bin cannot validate a positive placeholder in the fit");
            fitted = true;
        });
        CHECK_MESSAGE(fitted, "The placeholder member actually fitted");
    }
}

TEST_CASE("NeXus series preview and fit agree with the same authored text measurement") {
    for (const bool with_errors : {false, true}) {
        CAPTURE(with_errors);
        const Workspace work;
        const std::string file = with_errors ? "measured.h5" : "missing.h5";
        const Rows& truth = with_errors ? mixed_rows : missing_rows;
        fs::copy_file(fixtures / file, work.root / file);
        work.write("text.xye", with_errors ? measured : missing);
        work.project("_fitting_mode.type sequential\n_sequential_fit.data_dir scan\n_sequential_fit.file_pattern '*'\n",
                     "_data_source.path " + file + "\n_data_source.member /entry/data/I\n");
        auto project = edi::load_project(work.root.string());
        const auto listing = edi::scan_datasets(project);
        REQUIRE_MESSAGE(listing.files.size() == 2, "The NeXus series lists both authored frames");
        match(edi::read_scan_dataset(work.root.string(), "text.xye", tof), truth);
        for (const auto& key : listing.files) {
            CAPTURE(key);
            match(edi::read_scan_dataset(listing.directory, key, tof), truth);
        }
        int fitted = 0;
        const auto result = project.fit_sequential({}, {}, {}, {}, {}, [&](const auto&, const auto& pattern) {
            match(pattern().at(0), truth);
            ++fitted;
        });
        REQUIRE_MESSAGE((result.scan_outcome && fitted == 2), "Both NeXus frames actually completed fits");
        check_fit(*result.scan_outcome, truth);
    }
}
