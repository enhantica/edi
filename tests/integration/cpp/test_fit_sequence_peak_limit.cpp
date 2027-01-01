// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "crysta/su_format.hpp"
#include "edi/fit_sequence.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/threading.hpp"
#include "fit_policy.hpp"

namespace {
namespace fs = std::filesystem;
using Project = edi::Project;

const auto repository = fs::path(__FILE__).parent_path() / "../../..";
const auto fixtures = repository / "tests/fixtures";
const auto examples = fixtures / "projects";
const std::string eta0 = "peak_profile.mixing_eta_0";
const std::string eta1 = "peak_profile.mixing_eta_1";
const std::string gauss_u = "instrument_profile.broad_gauss_u";
const std::string gauss_v = "instrument_profile.broad_gauss_v";
const std::string gauss_w = "instrument_profile.broad_gauss_w";
const std::array widths{gauss_u, gauss_v, gauss_w};
const std::string notice = "Fixed to keep the peak shape within its limit: ";
constexpr std::array result_names{"results.csv", "results_experiments.csv"};

struct Folder {
    fs::path path = fs::temp_directory_path() /
                    ("edi-peak-limit-" +
                     std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    ~Folder() {
        std::error_code error;
        fs::remove_all(path, error);
    }
};

std::string file_bytes(const fs::path& file) {
    std::ifstream input(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

auto result_bytes(const fs::path& folder) {
    return std::array{file_bytes(folder / "analysis" / result_names[0]),
                      file_bytes(folder / "analysis" / result_names[1])};
}

std::string bank_path(std::string_view bank, const std::string& field) {
    return "experiments[" + std::string(bank) + "]." + field;
}

edi::ParameterEntry entry_at(Project& project, const std::string& path) {
    const auto entries = edi::parameter_entries(project);
    const auto found = std::ranges::find(entries, path, &edi::ParameterEntry::path);
    REQUIRE_MESSAGE((found != entries.end() && found->parameter != nullptr),
                    "The intended measured-bank parameter exists: " << path);
    return *found;
}

edi::Parameter& parameter(Project& project, const std::string& path) {
    return *entry_at(project, path).parameter;
}

void unmark(Project& project) {
    for (const auto& entry : edi::parameter_entries(project))
        if (entry.parameter) entry.parameter->free = false;
}

Project lead_sulfate(const fs::path& target, bool prior_fit = false) {
    fs::copy(examples / "pd-neut-xray-cwl_pbso4-d1a-lab/project", target,
             fs::copy_options::recursive);
    // The test needs the former mixed lab profile. The shipped example now uses TCH–FCJ.
    const auto lab = target / "experiments/lab.edi";
    auto text = file_bytes(lab);
    const auto profile = text.find("_peak_profile.function ");
    const auto cutoff = text.find("_peak_profile.cutoff_widths ", profile);
    REQUIRE_MESSAGE((profile != std::string::npos && cutoff != std::string::npos),
                    "The private lab file has a complete profile declaration");
    text.replace(profile, cutoff - profile,
                 "_peak_profile.function cwl_pseudo_voigt_berar_baldinozzi\n"
                 "_instrument_profile.broad_gauss_u 0.02\n"
                 "_instrument_profile.broad_gauss_v -0.02\n"
                 "_instrument_profile.broad_gauss_w 0.008\n"
                 "_peak_profile.mixing_eta_0 0.5\n"
                 "_peak_profile.mixing_eta_1 0\n"
                 "_instrument_profile.asym_bb_a0 0\n"
                 "_instrument_profile.asym_bb_b0 0\n"
                 "_instrument_profile.asym_bb_a1 0\n"
                 "_instrument_profile.asym_bb_b1 0\n"
                 "_instrument_profile.asym_bb_limit 160\n");
    std::ofstream(lab) << text;
    // The example's FCJ ties do not belong to this independent peak-profile fixture.
    std::ofstream(target / "analysis/analysis.edi")
        << "_edi.schema_version 3\n_fitting_mode.type single\n";
    auto project = edi::load_project(target.string());
    unmark(project);
    if (prior_fit) {
        project.single_fit_experiment = "d1a";
        parameter(project, bank_path("d1a", "linked_structures[pbso4].scale")).free = true;
        REQUIRE_MESSAGE(!project.fit().values.empty(),
                        "A real earlier single fit occupies the result files for the other bank");
        unmark(project);
    }
    for (const auto& field : {eta0, eta1, gauss_w, std::string("linked_structures[pbso4].scale")})
        parameter(project, bank_path("lab", field)).free = true;
    return project;
}

Project lanthanum_hexaboride(const fs::path& target, const std::string& mode) {
    const auto source = fixtures / "peak_limit_records";
    fs::create_directories(target / "analysis");
    fs::create_directories(target / "experiments");
    fs::create_directories(target / "structures");
    std::ofstream(target / "project.edi") << "_edi.schema_version 3\n_metadata.name peak-limits\n";
    std::ofstream(target / "analysis/analysis.edi")
        << "_edi.schema_version 3\n_fitting_mode.type " << mode << '\n';
    fs::copy_file(examples / "pd-neut-cwl_lab6-echidna_fcj-asymmetry/project/structures/lab6.edi",
                  target / "structures/lab6.edi");
    if (mode == "single") {
        fs::copy_file(source / "mixed.edi", target / "experiments/mixed.edi");
        fs::copy_file(source / "lab6_other.edi", target / "structures/lab6_other.edi");
    } else {
        for (const auto* name : {"edge.edi", "centre.edi"})
            fs::copy_file(source / name, target / "experiments" / name);
    }
    if (mode == "independent") {
        // Each separate fit has a structure of its own. Its input, apart from the name, is identical.
        auto structure = file_bytes(target / "structures/lab6.edi");
        REQUIRE_MESSAGE(structure.starts_with("data_lab6\n"),
                        "The control structure's block can be renamed");
        structure.replace(0, std::string("data_lab6").size(), "data_lab6_centre");
        std::ofstream(target / "structures/lab6_centre.edi") << structure;
        auto measured = file_bytes(target / "experiments/centre.edi");
        const auto link = measured.find("\nlab6 ");
        REQUIRE_MESSAGE(link != std::string::npos, "The centre bank links the authored LaB6 phase");
        measured.replace(link + 1, std::string("lab6").size(), "lab6_centre");
        std::ofstream(target / "experiments/centre.edi") << measured;
    }
    auto project = edi::load_project(target.string());
    unmark(project);
    for (const auto& experiment : project.experiments) {
        const auto bank = experiment->name.value();
        for (const auto& width : widths) {
            const auto path = mode == "single" ? "experiment." + width : bank_path(bank, width);
            parameter(project, path).free = true;
        }
        if (mode == "independent") {
            experiment->linked_structures[0]->scale.free = true;
            for (const auto& point : experiment->background) point->intensity.free = true;
        }
    }
    if (mode == "single")
        parameter(project, "experiment.linked_structures[lab6_other].scale").free = true;
    return project;
}

struct PhysicalFit {
    std::optional<Project> before_hold;
    int fits = 0;
    int fits_at_limit = 0;
    int iterations = 0;
    int iterations_at_limit = 0;
    bool last_stage_at_limit = false;

    edi::FitSequenceCallbacks callbacks() {
        edi::FitSequenceCallbacks hooks;
        hooks.on_iteration = [this](const edi::IterationRecord&) { ++iterations; };
        hooks.on_counts = [this](const edi::FitSequenceCounts&) { ++fits; };
        hooks.on_stage = [this](const edi::FitSequenceStageOutcome& stage) {
            last_stage_at_limit = stage.name == "physical_values" &&
                                  (stage.status == "accepted" || stage.status == "reduced");
            if (last_stage_at_limit) {
                fits_at_limit = fits;
                iterations_at_limit = iterations;
            }
        };
        hooks.on_kept = [this](const Project& kept) {
            if (last_stage_at_limit) before_hold.emplace(kept);
        };
        return hooks;
    }
};

struct ParameterState {
    double value;
    edi::Uncertainty su;
    bool free;

    bool operator==(const ParameterState& other) const {
        return (value == other.value || (std::isnan(value) && std::isnan(other.value))) &&
               su.number() == other.su.number() && su.is_unknown() == other.su.is_unknown() &&
               free == other.free;
    }
};

auto parameters_of(Project& project) {
    std::map<std::string, ParameterState> state;
    for (const auto& entry : edi::parameter_entries(project))
        if (entry.parameter) {
            const auto& p = *entry.parameter;
            state.emplace(entry.path, ParameterState{p.value.get(), p.uncertainty.get(), p.free.get()});
        }
    return state;
}

using Pair = std::tuple<std::string, std::string, std::string, double>;

std::vector<Pair> pairs_of(const Project& project, const std::set<std::string>& omitted = {}) {
    std::vector<Pair> pairs;
    for (const auto& row : project.fit_result.correlations) {
        const auto& first = row->parameter_unique_name_i.value();
        const auto& second = row->parameter_unique_name_j.value();
        if (!omitted.contains(first) && !omitted.contains(second))
            pairs.emplace_back(row->id.value(), first, second, row->correlation.get());
    }
    return pairs;
}

void check_hold(Project& project, const edi::FitSequenceReport& report, PhysicalFit& control,
                const std::set<std::string>& newly_fixed) {
    REQUIRE_MESSAGE((report.status == "completed" && !report.project_restored && report.result),
                    "The boundary fixture completes and publishes the fit: " << report.reason);
    REQUIRE_MESSAGE(control.before_hold.has_value(),
                    "The measured fixture fits along the limit before final publication");
    CHECK_MESSAGE((control.fits_at_limit == control.fits &&
                   control.iterations_at_limit == control.iterations),
                  "Fixing parameters at the kept limit starts no additional optimizer run");
    auto& checkpoint = *control.before_hold;
    CHECK_MESSAGE(report.reduced_chi_square == checkpoint.fit_result.reduced_chi_square,
                  "The final agreement comes from the fit along the limit");
    CHECK_MESSAGE(static_cast<int>(report.n_free) == checkpoint.fit_result.n_free_parameters,
                  "The original fitted parameter count still normalizes the fit");
    auto expected = parameters_of(checkpoint);
    const auto actual = parameters_of(project);
    std::set<std::string> unique_names;
    for (const auto& path : newly_fixed) {
        const auto entry = entry_at(project, path);
        const auto key = edi::edi_name_of(entry);
        auto& term = expected.at(path);
        REQUIRE_MESSAGE((term.free && term.su.number().value_or(0.0) > 0),
                        "The reference fit estimates a positive uncertainty for the term: " << path);
        term.free = false;
        term.su = edi::Uncertainty::none();
        unique_names.insert(key);
        const auto& result = *report.result;
        const auto found = result.uncertainty.contains(path) ? path : key;
        auto label = result.engine_labels.find(found);
        const auto bank_prefix = bank_path(entry.block_name, {});
        if (label == result.engine_labels.end() && report.mode == "single" &&
            report.experiments.size() == 1 && report.experiments.front() == entry.block_name &&
            path.starts_with(bank_prefix)) {
            // The selected bank is the only experiment in the engine's Single fit.
            label = result.engine_labels.find("experiment." + path.substr(bank_prefix.size()));
        }
        REQUIRE_MESSAGE(label != result.engine_labels.end(),
                        "The varied term keeps its machine label: " << path);
        const auto engine_su = result.engine_uncertainty.at(label->second);
        CAPTURE(engine_su);
        CHECK_MESSAGE((std::isnan(result.uncertainty.at(found)) &&
                       std::isnan(engine_su)),
                      "The held term loses uncertainty in both report number maps: " << path);
        const auto reported = std::ranges::find(report.held, path, &edi::FitSequenceHeld::path);
        REQUIRE_MESSAGE(reported != report.held.end(),
                        "The report lists each final held direction: " << path);
        CHECK_MESSAGE(reported->value == term.value,
                      "The report gives the value fitted along the limit: " << path);
    }
    REQUIRE_MESSAGE(actual.size() == expected.size(),
                    "The final hold retains the original model parameter inventory");
    for (const auto& [path, term] : expected) {
        CHECK_MESSAGE(actual.at(path) == term,
                      "The final hold changes only named flags and uncertainties: " << path);
    }
    const auto retained = pairs_of(checkpoint, unique_names);
    CHECK_MESSAGE(pairs_of(project) == retained,
                  "Publication keeps the original numbers and values of all unrelated correlations");
    CHECK_MESSAGE(pairs_of(checkpoint).size() > retained.size(),
                  "The fixture supplied at least one pair involving a newly held direction");
    using Coefficient = std::tuple<std::string, std::string, double>;
    std::multiset<Coefficient> expected_coefficients, actual_coefficients;
    for (const auto& row : retained)
        expected_coefficients.emplace(std::get<1>(row), std::get<2>(row), std::get<3>(row));
    for (const auto& row : report.result->correlations)
        actual_coefficients.emplace(row.parameter_unique_name_i.value(),
                                    row.parameter_unique_name_j.value(), row.correlation.get());
    CHECK_MESSAGE(actual_coefficients == expected_coefficients,
                  "The returned fit keeps the same unaffected correlation pairs and coefficients");
    CHECK_MESSAGE((project.constraints.empty() && project.aliases.empty()),
                  "The temporary boundary relation does not become a user relation");
    const auto said = std::ranges::find_if(report.hints, [](const auto& hint) {
        return hint.starts_with(notice);
    });
    REQUIRE_MESSAGE(said != report.hints.end(), "The run explains the final hold");
    CHECK_MESSAGE(std::ranges::count_if(report.hints, [](const auto& hint) {
        return hint.starts_with(notice);
    }) == 1, "One explanation covers the final held terms");
    CHECK_MESSAGE(said->ends_with(". All other uncertainties come from the fit at this limit."),
                  "The explanation states where the unchanged uncertainties came from");
    for (const auto& path : newly_fixed)
        CHECK_MESSAGE(said->find(path.substr(path.rfind('.') + 1)) != std::string::npos,
                      "The user is told each direction that was fixed: " << path);
    const auto text = edi::fit_sequence_report_text(report);
    CHECK_MESSAGE(text.find(*said) != std::string::npos,
                  "The printed report includes the explanation of the final hold");
    CHECK_MESSAGE(text.find(" follows ") == std::string::npos,
                  "The printed report makes no claim that another term follows");
}

using CsvRow = std::map<std::string, std::string>;

std::vector<std::string> cells(const std::string& line) {
    std::istringstream input(line);
    std::vector<std::string> values;
    for (std::string cell; std::getline(input, cell, ',');) values.push_back(cell);
    if (line.ends_with(',')) values.emplace_back();
    return values;
}

std::vector<CsvRow> csv_rows(const fs::path& path) {
    std::ifstream input(path);
    std::string header;
    REQUIRE_MESSAGE(std::getline(input, header), "The fit publishes this CSV: " << path);
    const auto columns = cells(header);
    std::vector<CsvRow> rows;
    for (std::string line; std::getline(input, line);) {
        const auto values = cells(line);
        REQUIRE_MESSAGE(values.size() == columns.size(),
                        "Every result row retains all fields in its fitted header: " << path);
        CsvRow row;
        for (std::size_t n = 0; n < columns.size(); ++n) row.emplace(columns[n], values[n]);
        REQUIRE_MESSAGE(row.size() == columns.size(),
                        "Each fitted column appears once in its CSV header: " << path);
        rows.push_back(std::move(row));
    }
    REQUIRE_MESSAGE(!rows.empty(), "The recorded CSV contains a completed fit: " << path);
    return rows;
}

void write_fit_before_hold(Project& reference, const edi::FitSequenceOptions& options) {
    edi::detail::FitRecordLater pending;
    const auto report = edi::run_fit_sequence(reference, options);
    REQUIRE_MESSAGE((report.status == "completed" && report.result),
                    "The reference solve reaches the same physical limit");
    auto write = pending.take();
    REQUIRE_MESSAGE(write, "The fit captured its own CSV writer");
    // Keep the entire reference run's iteration count and the captured fit's
    // uncertainties so the test can check exactly which ones the live run removes.
    edi::FitResultBase reference_ending;
    reference_ending.iterations = report.result->iterations;
    CHECK_MESSAGE(write(reference_ending, nullptr).empty(),
                  "The unchanged fit snapshot publishes the reference tables");
}

// The number a cell holds, if the cell is nothing else. macOS before 26 has no std::from_chars
// for a double; std::strtod also takes leading blanks, a plus sign and hexadecimal digits, which
// are refused here.
std::optional<double> whole_number(const std::string& cell) {
    if (cell.empty() || cell.find_first_not_of("0123456789.eE+-") != std::string::npos ||
        cell.front() == '+')
        return std::nullopt;
    char* end = nullptr;
    const double number = std::strtod(cell.c_str(), &end);
    if (end != cell.c_str() + cell.size() || !std::isfinite(number)) return std::nullopt;
    return number;
}

// A value without an s.u. is written from its shortest decimal, rounded to six significant
// digits, half away from zero. Derive the expected number from the fit, not the CSV formatter.
double rounded_without_su(double value) {
    REQUIRE_MESSAGE(std::isfinite(value), "The fitted value used for the oracle is finite");
    std::array<char, 48> buffer{};
    const auto [end, error] = std::to_chars(buffer.data(), buffer.data() + buffer.size(),
                                            value, std::chars_format::scientific);
    REQUIRE_MESSAGE(error == std::errc{}, "The fitted value has a shortest decimal spelling");
    const std::string_view decimal(buffer.data(), end);
    const auto separator = decimal.find('e');
    REQUIRE_MESSAGE(separator != std::string_view::npos,
                    "The scientific spelling supplies the decimal exponent");
    std::string digits;
    for (const char digit : decimal.substr(0, separator))
        if (digit >= '0' && digit <= '9') digits += digit;
    digits.resize(7, '0');
    int units = std::stoi(digits.substr(0, 6));
    if (digits[6] >= '5') ++units;
    if (value < 0) units = -units;
    const int exponent = std::stoi(std::string(decimal.substr(separator + 1))) - 5;
    return std::stod(std::to_string(units) + "e" + std::to_string(exponent));
}

void check_csvs(const fs::path& actual, const fs::path& reference, Project& fitted,
                const std::map<std::string, std::set<std::string>>& stripped) {
    CHECK_MESSAGE(csv_rows(actual / "analysis/results.csv") ==
                      csv_rows(reference / "analysis/results.csv"),
                  "The summary CSV keeps the original fit statistics and shared terms");
    auto expected = csv_rows(reference / "analysis/results_experiments.csv");
    auto found = csv_rows(actual / "analysis/results_experiments.csv");
    REQUIRE_MESSAGE(found.size() == expected.size(),
                    "The results retain exactly the fitted banks");
    for (std::size_t n = 0; n < expected.size(); ++n) {
        auto& row = expected[n];
        auto& got = found[n];
        const auto bank = row.at("experiment");
        CAPTURE(bank);
        got.erase("file_modified");
        row.erase("file_modified");
        if (const auto fields = stripped.find(bank); fields != stripped.end())
            for (const auto& key : fields->second) {
                const auto su = key + ".uncertainty";
                REQUIRE_MESSAGE((row.contains(key) && row.contains(su)),
                                "The original fitted CSV has both cells for the term: " << key);
                const double original_su = std::stod(row.at(su));
                REQUIRE_MESSAGE((std::isfinite(original_su) && original_su > 0),
                                "The original fitted CSV supplies a positive uncertainty: " << key);
                REQUIRE_MESSAGE((got.contains(key) && got.contains(su)),
                                "The published fit retains both fitted columns: " << key);
                const auto path =
                    fitted.experiments.size() == 1 ? "experiment." + key : bank_path(bank, key);
                const auto& cell = got.at(key);
                const auto number = whole_number(cell);
                REQUIRE_MESSAGE(number.has_value(),
                                "The published value is a complete numeric cell: " << key);
                CHECK_MESSAGE(*number == rounded_without_su(parameter(fitted, path).value.get()),
                              "The held cell stores the fitted value at six significant digits: "
                                  << key);
                row.erase(key);
                got.erase(key);
                row.at(su) = "0";
            }
        CHECK_MESSAGE(got == row,
                      "The held uncertainties are zero and the remaining cells stay byte-identical");
    }
}

void check_gaussian_limit(Project& project, const std::string& bank) {
    const auto width = [&](const std::string& field) {
        const auto path = bank == "mixed" ? "experiment." + field : bank_path(bank, field);
        return parameter(project, path).value.get();
    };
    double least = 1.0;
    for (const int squared_index : {5, 9, 12, 16, 20, 25}) {
        const double t = std::tan(std::asin(1.623899 * std::sqrt(squared_index) / (2 * 4.156885)));
        least = std::min(least, width(gauss_u) * t * t + width(gauss_v) * t + width(gauss_w));
    }
    CHECK_MESSAGE((least > 0 && least < 0.01 * width(gauss_w)),
                  "The Gaussian variance is positive and close to zero at a measured reflection");
}

const edi::FitSequenceOptions lab_only{.experiments = {"lab"}};
}  // namespace

TEST_CASE("A PbSO4 single fit records the selected bank's mixed peak at its limit") {
    const edi::ScopedCores cores({.threads = 1, .scan_workers = 1});
    for (const bool prior : {false, true}) {
        CAPTURE(prior);
        const Folder live, oracle;
        auto project = lead_sulfate(live.path, prior);
        auto reference = lead_sulfate(oracle.path, prior);
        if (prior) {
            const auto previous = csv_rows(live.path / "analysis/results_experiments.csv");
            REQUIRE_MESSAGE((previous.size() == 1 && previous.front().at("experiment") == "d1a"),
                            "The earlier fit really put the other bank in the CSV");
        } else {
            CHECK_MESSAGE(!fs::exists(live.path / "analysis/results_experiments.csv"),
                          "The fresh project starts without fitted tables");
        }
        write_fit_before_hold(reference, lab_only);
        PhysicalFit control;
        const auto report = edi::run_fit_sequence(project, lab_only, control.callbacks());
        check_hold(project, report, control, {bank_path("lab", eta1)});
        auto& fitted = *control.before_hold;
        check_csvs(live.path, oracle.path, fitted, {{"lab", {eta0, eta1}}});
        const auto rows = csv_rows(live.path / "analysis/results_experiments.csv");
        REQUIRE_MESSAGE((rows.size() == 1 && rows.front().at("experiment") == "lab"),
                        "The current Single result belongs to the selected lab bank alone");

        const auto& slope = parameter(project, bank_path("lab", eta1));
        const auto& level = parameter(project, bank_path("lab", eta0));
        const auto bank = std::ranges::find_if(project.experiments, [](const auto& experiment) {
            return experiment->name.value() == "lab";
        });
        REQUIRE_MESSAGE(bank != project.experiments.end(),
                        "The selected laboratory bank remains in the project");
        const auto& lab = **bank;
        REQUIRE_MESSAGE(lab.data.has_value(), "The PbSO4 control has its measured angular range");
        const auto x = lab.data->axis();
        // The published lab input excludes angles through 15° and from 160° onward.
        const auto first = std::upper_bound(x.begin(), x.end(), 15.0);
        const auto past_last = std::lower_bound(x.begin(), x.end(), 160.0);
        REQUIRE_MESSAGE(first < past_last, "The PbSO4 witness contains unexcluded measurements");
        const double lower = level.value.get() + slope.value.get() * *first;
        const double upper = level.value.get() + slope.value.get() * *std::prev(past_last);
        CHECK_MESSAGE((slope.value.get() > 0 && lower > 0 && lower < 1 &&
                       upper == doctest::Approx(1.0).epsilon(1e-8)),
                      "The nonconstant mixing line reaches 1 only at the upper fitted angle");
        CHECK_MESSAGE((!level.free.get() && !level.uncertainty.get().number()),
                      "The level set by the temporary relation is fixed without uncertainty");

        // This branch has a separate Save-time CSV path. Reopen checks the model saved in
        // another directory; the immediate fit CSVs have already been checked above.
        const Folder saved;
        edi::save_project(project, saved.path.string());
        auto reopened = edi::load_project(saved.path.string());
        for (const auto& field : {eta0, eta1}) {
            const auto path = bank_path("lab", field);
            const auto& stored = parameter(reopened, path);
            CHECK_MESSAGE((!stored.free.get() && !stored.uncertainty.get().number()),
                          "Reopening keeps the mixing term fixed without uncertainty: " << field);
            CHECK_MESSAGE(stored.value.get() ==
                              rounded_without_su(parameter(fitted, path).value.get()),
                          "Reopening keeps the fitted mixing term at saved precision: " << field);
        }
    }
}

TEST_CASE("A joint Gaussian hold zeros only the affected bank's width uncertainties") {
    const edi::ScopedCores cores({.threads = 1, .scan_workers = 1});
    const Folder live, oracle;
    auto reference = lanthanum_hexaboride(oracle.path, "joint");
    write_fit_before_hold(reference, {});
    auto project = lanthanum_hexaboride(live.path, "joint");
    PhysicalFit control;
    const auto report = edi::run_fit_sequence(project, {}, control.callbacks());
    check_hold(project, report, control, {bank_path("edge", gauss_u), bank_path("edge", gauss_v)});
    check_gaussian_limit(project, "edge");
    CHECK_MESSAGE((!parameter(project, bank_path("edge", gauss_w)).free.get() &&
                   !parameter(project, bank_path("edge", gauss_w)).uncertainty.get().number()),
                  "The constant width term set by the temporary relation is fixed without uncertainty");
    const auto centre = csv_rows(oracle.path / "analysis/results_experiments.csv");
    const auto sibling = std::ranges::find_if(centre, [](const auto& row) {
        return row.at("experiment") == "centre";
    });
    REQUIRE_MESSAGE(sibling != centre.end(), "The other fitted bank has the same width columns");
    for (const auto& width : widths)
        REQUIRE_MESSAGE(std::stod(sibling->at(width + ".uncertainty")) > 0,
                        "The other bank has its own uncertainty to preserve: " << width);
    check_csvs(live.path, oracle.path, *control.before_hold, {{"edge", {widths.begin(), widths.end()}}});
}

TEST_CASE("A Gaussian hold keeps both phases' covariance-derived weight uncertainties") {
    const edi::ScopedCores cores({.threads = 1, .scan_workers = 1});
    const Folder live, oracle;
    auto reference = lanthanum_hexaboride(oracle.path, "single");
    write_fit_before_hold(reference, {});
    auto project = lanthanum_hexaboride(live.path, "single");
    PhysicalFit control;
    const auto report = edi::run_fit_sequence(project, {}, control.callbacks());
    check_hold(project, report, control, {"experiment." + gauss_u, "experiment." + gauss_v});
    check_gaussian_limit(project, "mixed");
    REQUIRE_MESSAGE((control.before_hold->fit_result.covariance_available &&
                     project.fit_result.covariance_available),
                    "Both the original fit and the published fit retain a usable covariance");
    const auto original = csv_rows(oracle.path / "analysis/results_experiments.csv");
    REQUIRE_MESSAGE(original.size() == 1, "The two phases contribute to one measured bank");
    double total = 0.0;
    for (const auto* phase : {"lab6", "lab6_other"}) {
        const auto key = std::string("linked_structure.") + phase + ".weight_fraction";
        const double fraction = std::stod(original.front().at(key));
        CHECK_MESSAGE((fraction > 0.0 && fraction < 1.0 &&
                       std::stod(original.front().at(key + ".uncertainty")) > 0.0),
                      "The fit gives each phase a fraction with positive uncertainty: " << phase);
        total += fraction;
    }
    CHECK_MESSAGE(total == doctest::Approx(1.0).epsilon(1e-3),
                  "The two phase fractions account for the whole measured specimen");
    check_csvs(live.path, oracle.path, *control.before_hold, {{"mixed", {widths.begin(), widths.end()}}});
}

TEST_CASE("Independent Gaussian fits retain unrelated pairs whose local numbers overlap") {
    const edi::ScopedCores cores({.threads = 1, .scan_workers = 1});
    const Folder live, first, second;
    auto centre = lanthanum_hexaboride(first.path, "independent");
    auto edge = lanthanum_hexaboride(second.path, "independent");
    centre.fitting_mode = edge.fitting_mode = "single";
    centre.single_fit_experiment = "centre";
    edge.single_fit_experiment = "edge";
    const auto left = centre.fit();
    const auto right = edge.fit();
    REQUIRE_MESSAGE((!left.correlations.empty() && !right.correlations.empty() &&
                     left.correlations.front().id.value() == right.correlations.front().id.value()),
                    "Two real individual fits each start numbering correlations at the same ID");

    auto project = lanthanum_hexaboride(live.path, "independent");
    PhysicalFit control;
    const auto report = edi::run_fit_sequence(project, {}, control.callbacks());
    CHECK_MESSAGE(report.mode == "independent",
                  "The accepted result fits the banks independently");
    check_hold(project, report, control, {bank_path("edge", gauss_u), bank_path("edge", gauss_v)});
    // The pre-hold project table is globally numbered. Count separately within its
    // two banks to recover the local IDs that would collide even after the hold.
    std::map<std::string, int> local_index;
    std::map<std::string, std::set<int>> retained_local;
    const auto u = edi::edi_name_of(entry_at(project, bank_path("edge", gauss_u)));
    const auto v = edi::edi_name_of(entry_at(project, bank_path("edge", gauss_v)));
    for (const auto& [id, one, two, coefficient] : pairs_of(*control.before_hold)) {
        const auto bank = one.substr(0, one.find('.'));
        const int ordinal = ++local_index[bank];
        if (one != u && one != v && two != u && two != v) retained_local[bank].insert(ordinal);
    }
    const auto& centre_ids = retained_local["centre"];
    const auto& edge_ids = retained_local["edge"];
    CHECK_MESSAGE(std::ranges::any_of(edge_ids, [&](int id) { return centre_ids.contains(id); }),
                  "The two banks' retained pairs still share local numbers before publication");
    std::map<std::string, std::set<std::string>> published_ids;
    for (const auto& row : report.result->correlations) {
        const auto& name = row.parameter_unique_name_i.value();
        published_ids[name.substr(0, name.find('.'))].insert(row.id.value());
    }
    CHECK_MESSAGE(std::ranges::any_of(published_ids["edge"], [&](const auto& id) {
        return published_ids["centre"].contains(id);
    }), "The returned fits keep unrelated pairs with the same local ID in both banks");

    const auto summary = csv_rows(live.path / "analysis/results.csv");
    REQUIRE_MESSAGE(summary.size() == 1, "Independent publishes one summary for the whole fit");
    CHECK_MESSAGE(summary.front().at("point") == "fit",
                  "The summary identifies the independent run as a fit");
    CHECK_MESSAGE(std::stoi(summary.front().at("fit_result.iterations")) == report.result->iterations,
                  "The independent summary records the entire run's iterations");
    const auto banks = csv_rows(live.path / "analysis/results_experiments.csv");
    REQUIRE_MESSAGE(banks.size() == 2, "Independent publishes one result row for each of its two banks");
    const auto edge_row = std::ranges::find_if(
        banks, [](const auto& row) { return row.at("experiment") == "edge"; });
    const auto centre_row = std::ranges::find_if(
        banks, [](const auto& row) { return row.at("experiment") == "centre"; });
    REQUIRE_MESSAGE((edge_row != banks.end() && centre_row != banks.end()),
                    "The bank rows identify the held edge and the unaffected centre");
    for (const auto& field : {gauss_u, gauss_v}) {
        const auto uncertainty = field + ".uncertainty";
        REQUIRE_MESSAGE((edge_row->contains(field) && edge_row->contains(uncertainty) &&
                         centre_row->contains(field) && centre_row->contains(uncertainty)),
                        "Both CSV rows carry the width and uncertainty columns: " << field);
        const auto& cell = edge_row->at(field);
        const auto value = whole_number(cell);
        REQUIRE_MESSAGE(value.has_value(),
                        "The held edge width has a numeric CSV value: " << field);
        CHECK_MESSAGE(
            *value == rounded_without_su(parameter(project, bank_path("edge", field)).value.get()),
            "The edge CSV gives the held width at saved precision: " << field);
        CHECK_MESSAGE(edge_row->at(uncertainty) == "0",
                      "The edge CSV marks the held width's uncertainty as absent: " << field);

        const auto& control_width = parameter(*control.before_hold, bank_path("centre", field));
        const auto control_su = control_width.uncertainty.get().number();
        REQUIRE_MESSAGE((control_su && *control_su > 0),
                        "The unaffected centre bank has an estimated uncertainty: " << field);
        const auto expected =
            crysta::round_value_su(control_width.value.get(), *control_su, crysta::SuRule::Iucr99);
        CHECK_MESSAGE((centre_row->at(field) == expected.value &&
                       centre_row->at(uncertainty) == expected.su),
                      "The centre CSV preserves its own width value and uncertainty: " << field);
    }
}

TEST_CASE("Plain Fit respects the mixing terms held by Auto fit") {
    const edi::ScopedCores cores({.threads = 1, .scan_workers = 1});
    const Folder live;
    auto project = lead_sulfate(live.path);
    project.single_fit_experiment = "lab";
    const auto slope = bank_path("lab", eta1);
    const auto level = bank_path("lab", eta0);
    parameter(project, slope).uncertainty = edi::Uncertainty::known(0.0007);
    parameter(project, level).uncertainty = edi::Uncertainty::known(0.013);
    const auto report = edi::run_fit_sequence(project, lab_only);
    REQUIRE_MESSAGE((report.status == "completed" && !parameter(project, slope).free.get()),
                    "Auto fit finishes with a fixed, nonconstant PbSO4 mixing");
    const auto held = parameters_of(project);

    const auto ordinary = project.fit();
    REQUIRE_MESSAGE(!ordinary.values.empty(),
                    "The following plain Fit varies the unaffected terms");
    const auto slope_after = parameters_of(project);
    CHECK_MESSAGE((slope_after.at(slope) == held.at(slope) && slope_after.at(level) == held.at(level)),
                  "Plain Fit retains the held mixing's values, fixed flags and blank uncertainties");
    CHECK_MESSAGE(!edi::undo_fit(project).was_no_op, "One Fit Undo takes back the following plain fit");
    CHECK_MESSAGE(parameters_of(project) == held,
                  "Undo of plain Fit restores exactly the completed Auto fit state");
}

TEST_CASE("Stop at the accepted peak limit and a declared scan keep their result file behavior") {
    const edi::ScopedCores cores({.threads = 1, .scan_workers = 1});
    const Folder live;
    auto project = lead_sulfate(live.path, true);
    parameter(project, bank_path("lab", eta1)).uncertainty = edi::Uncertainty::known(0.0007);
    const auto before = parameters_of(project);
    const auto accepted = result_bytes(live.path);
    REQUIRE_MESSAGE((!accepted[0].empty() && !accepted[1].empty()),
                    "Both result CSVs belong to the earlier finished fit");
    PhysicalFit control;
    auto hooks = control.callbacks();
    hooks.should_cancel = [&control] { return control.fits_at_limit != 0; };
    const auto stopped = edi::run_fit_sequence(project, lab_only, hooks);
    REQUIRE_MESSAGE(control.fits_at_limit > 0,
                    "A kept physical limit fit arms the Stop request");
    CHECK_MESSAGE((stopped.status == "cancelled" && stopped.project_restored &&
                   parameters_of(project) == before),
                  "Stop at the limit returns the original values, flags and uncertainties");
    CHECK_MESSAGE(result_bytes(live.path) == accepted,
                  "Stop leaves both earlier fit files byte for byte");

    const Folder scan;
    fs::copy(fixtures / "correlations/scan-sequential", scan.path, fs::copy_options::recursive);
    auto series = edi::load_project(scan.path.string());
    (void)series.fit_sequential();
    const auto earlier = result_bytes(scan.path);
    REQUIRE_MESSAGE((!earlier[0].empty() && earlier[1].empty() &&
                     csv_rows(scan.path / "analysis/results.csv").size() == 2),
                    "The ordinary sequential scan publishes two points in the summary table");
    const auto refused = edi::run_fit_sequence(series, {});
    CHECK_MESSAGE((refused.status == "refused" && refused.reason.starts_with("unsupported_fit_kind")),
                  "A declared scan retains its own entry point");
    CHECK_MESSAGE(result_bytes(scan.path) == earlier,
                  "An unavailable Auto fit leaves the ordinary scan results byte for byte");
}
