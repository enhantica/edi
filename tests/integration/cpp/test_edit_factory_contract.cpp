// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <numbers>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../../project_copy.hpp"
#include "crysta/background_estimate.hpp"
#include "crysta/magnetic_modes.hpp"
#include "crysta/magnetic_subgroups.hpp"
#include "crysta/model.hpp"
#include "crysta/scale_estimate.hpp"
#include "edi/calculation.hpp"
#include "edi/edit.hpp"
#include "edi/io.hpp"
#include "edi/magnetic_cell.hpp"

namespace {
namespace fs = std::filesystem;
using edi::Edit;
using edi::Project;
using edi::Section;
using SavedFiles = std::map<std::string, std::string>;

constexpr std::string_view project_file = "project.edi";
constexpr std::string_view analysis_file = "analysis/analysis.edi";
constexpr std::string_view structure_file = "structures/lbco.edi";
constexpr std::string_view experiment_file = "experiments/hrpt.edi";

fs::path editable_project() {
    return fs::path(__FILE__).parent_path().parent_path().parent_path() /
           "fixtures/e04_t1/editable-project";
}

std::string lines_without_save_times(std::string text) {
    std::string result;
    std::size_t begin = 0;
    while (begin < text.size()) {
        const auto newline = text.find('\n', begin);
        const auto length = newline == std::string::npos ? text.size() - begin : newline + 1 - begin;
        const std::string_view line(text.data() + begin, length);
        const auto tag = line.substr(0, line.find_first_of(" \t"));
        if (tag != "_metadata.created" && tag != "_metadata.last_modified" &&
            tag != "_metadata.timestamp") {
            result.append(line);
        }
        begin += length;
    }
    return result;
}

SavedFiles save_bytes(const Project& project, const fs::path& destination) {
    edi::save_project(project, destination.string());
    SavedFiles files;
    for (const auto& entry : fs::recursive_directory_iterator(destination)) {
        if (!entry.is_regular_file()) continue;
        const auto name = entry.path().lexically_relative(destination).generic_string();
        std::ifstream input(entry.path(), std::ios::binary);
        REQUIRE_MESSAGE(input.is_open(), "The saved project witness must be readable");
        std::string bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        files.emplace(name, entry.path().extension() == ".edi"
                                ? lines_without_save_times(std::move(bytes))
                                : std::move(bytes));
    }
    return files;
}

void expect_change(SavedFiles& expected, std::string_view file, std::string_view before,
                   std::string_view after) {
    auto& bytes = expected.at(std::string(file));
    const auto at = bytes.find(before);
    INFO("Expected text in " << file << ": " << before);
    REQUIRE_MESSAGE(at != std::string::npos,
                    "The authored original item must occur in the saved fixture");
    REQUIRE_MESSAGE(bytes.find(before, at + before.size()) == std::string::npos,
                    "The oracle changes exactly the intended item or row");
    bytes.replace(at, before.size(), after);
}

void expect_removed_item(SavedFiles& expected, std::string_view file, std::string_view tag) {
    auto& bytes = expected.at(std::string(file));
    const auto at = bytes.find("\n" + std::string(tag) + " ");
    REQUIRE_MESSAGE(at != std::string::npos, "The original saved bytes must contain the removed item");
    bytes.erase(at + 1, bytes.find('\n', at + 1) - at);
}

void expect_item(SavedFiles& expected, std::string_view file, std::string_view tag,
                 std::string_view before, std::string_view after) {
    auto& bytes = expected.at(std::string(file));
    const auto preceding = bytes.find("\n" + std::string(tag));
    const auto at = preceding == std::string::npos ? 0 : preceding + 1;
    INFO("Expected scalar " << tag << " in " << file);
    REQUIRE_MESSAGE(bytes.compare(at, tag.size(), tag) == 0,
                    "The authored fixture must declare the edited scalar");
    const auto end_tag = at + tag.size();
    REQUIRE_MESSAGE((bytes[end_tag] == ' ' || bytes[end_tag] == '\t'),
                    "The expected category item must match a whole scalar name");
    const auto value = bytes.find_first_not_of(" \t", end_tag);
    const auto end = bytes.find('\n', end_tag);
    INFO("Expected token " << before << " on line " << bytes.substr(at, end - at));
    REQUIRE_MESSAGE((value < end && bytes.compare(value, end - value, before) == 0),
                    "The saved fixture must hold the independently specified starting token");
    bytes.replace(value, end - value, after);
}

void check_bytes(const SavedFiles& actual, const SavedFiles& expected, const char* requirement) {
    REQUIRE_MESSAGE(actual.size() == expected.size(),
                    "The transition leaves exactly the independently expected file inventory");
    for (const auto& [path, bytes] : expected) {
        CAPTURE(path);
        REQUIRE_MESSAGE(actual.contains(path), "The expected project-relative file must exist");
        const auto& output = actual.at(path);
        const auto difference = std::mismatch(output.begin(), output.end(), bytes.begin(), bytes.end());
        const auto offset = static_cast<std::size_t>(difference.second - bytes.begin());
        INFO("First differing byte " << offset << ": " << output.substr(offset, 70)
                                      << " expected " << bytes.substr(offset, 70));
        CHECK_MESSAGE((output == bytes), "Saved bytes must match the independent witness", requirement);
    }
}

using SlotKey = std::pair<std::uint64_t, Section>;
std::set<SlotKey> slot_keys(const std::vector<edi::Slot>& slots) {
    std::set<SlotKey> keys;
    for (const auto& slot : slots) keys.emplace(slot.entity, slot.section);
    return keys;
}

void check_recorded_edit(Project& project, const fs::path& root, Edit edit,
                         const std::set<SlotKey>& expected_changes,
                         const std::function<void(SavedFiles&)>& write_expected) {
    const auto saved_before = save_bytes(project, root / "before");
    auto expected = saved_before;
    write_expected(expected);
    REQUIRE_MESSAGE(expected != saved_before,
                    "An ordinary factory witness must expect a material saved change");
    const auto full_before = edi::capture(project, edi::Footprint::loaded());
    const auto declared_before = edi::capture(project, edit.footprint());
    edit();
    const auto changes = edi::changed_slots(declared_before, edi::capture(project, edit.footprint()));
    const auto all_changes = edi::changed_slots(full_before, edi::capture(project, edi::Footprint::loaded()));
    CHECK_MESSAGE(slot_keys(all_changes) == expected_changes,
                  "Only the independently named entities and sections may change");
    CHECK_MESSAGE(slot_keys(changes) == slot_keys(all_changes),
                  "The declared footprint must retain every section changed by the operation");
    CHECK_MESSAGE((!edi::adds_data(changes) && !edi::takes_data_out(changes)),
                  "An ordinary non-load step must leave measured data ownership unchanged");
    check_bytes(save_bytes(project, root / "after"), expected,
                "The real forward edit must write the independently specified bytes");

    edi::History history;
    const auto opened = history.revision();
    edi::History::Step step;
    step.changes = changes;
    step.folder = edi::link_folder(project);
    const auto id = history.commit(std::move(step));
    REQUIRE_MESSAGE((id != 0 && history.undo_steps().size() == 1 && history.redo_steps().empty()),
                    "One successful recorded factory adds exactly one Undo step");
    const auto edited = history.revision();
    CHECK_MESSAGE((edited != opened && history.modified()),
                  "An applied edit advances the revision away from the saved one");
    auto transition = [&](edi::Side side, const fs::path& destination, const SavedFiles& bytes) {
        const auto* pending = side == edi::Side::Before ? history.next_undo() : history.next_redo();
        REQUIRE_MESSAGE((pending != nullptr && pending->id == id),
                        "Undo and Redo move the same factory step by its stable identity");
        REQUIRE_MESSAGE(edi::data_to_read(pending->changes, side).empty(),
                        "This ordinary edit must not acquire a measured-source replay step");
        Edit::restore_step(project, pending->changes, side, pending->folder)();
        if (side == edi::Side::Before) history.undone(id);
        else history.redone(id);
        check_bytes(save_bytes(project, destination), bytes,
                    "History restoration must reproduce the independently expected saved bytes");
    };
    transition(edi::Side::Before, root / "undo", saved_before);
    CHECK_MESSAGE((history.revision() == opened && !history.modified() && !history.next_undo()),
                  "Undo of the only step reaches the saved revision");
    transition(edi::Side::After, root / "redo", expected);
    CHECK_MESSAGE((history.revision() == edited && history.modified() && !history.next_redo()),
                  "Redo reaches the original edit revision without making a second step");
    transition(edi::Side::Before, root / "undo-again", saved_before);
}

Project load_witness_project(const fs::path& directory) {
    // All factory cases get the same editable source, with fewer measured rows to limit disk I/O.
    // Keep the first and last points so the independently specified axis endpoints still apply.
    const auto path = directory / experiment_file;
    std::ifstream source(path);
    REQUIRE_MESSAGE(source.is_open(), "The committed witness experiment must be copied before setup");
    const std::string text((std::istreambuf_iterator<char>(source)), std::istreambuf_iterator<char>());
    source.close();
    constexpr std::string_view end_of_header = "_data.intensity_meas_su\n";
    const auto header = text.find(end_of_header);
    REQUIRE_MESSAGE(header != std::string::npos, "The fixture must hold the committed measured powder loop");
    const auto start = header + end_of_header.size();
    std::istringstream rows(text.substr(start));
    std::ofstream compact(path, std::ios::trunc);
    compact << text.substr(0, start);
    std::size_t row_count = 0;
    std::string last;
    for (std::string row; std::getline(rows, row);) {
        if (row.empty()) continue;
        last = row;
        if (row_count++ % 8 == 0) compact << row << '\n';
    }
    REQUIRE_MESSAGE(row_count > 8, "The runtime control must preserve a nontrivial measured pattern");
    if ((row_count - 1) % 8 != 0) compact << last << '\n';
    compact.close();
    REQUIRE_MESSAGE(compact.good(), "The compact measured fixture must be fully written before loading");
    return edi::load_project(directory.string());
}

struct EditWitness {
    const test_support::ProjectCopy fixture{editable_project()};
    const test_support::ProjectCopy destination{editable_project()};
    Project project = load_witness_project(fixture.path());
    const fs::path outputs = destination.path() / "outputs";
    std::uint64_t structure;
    std::uint64_t experiment;

    EditWitness() {
        (void)edi::capture(project, edi::Footprint::loaded());
        structure = project.structures.front()->entity.value();
        experiment = project.experiments.front()->entity.value();
    }
};
#define EDIT_WITNESS(factory, witness) TEST_CASE_FIXTURE(EditWitness, "Edit factories " #factory "/" #witness)
#define EDIT_OVERLOAD(factory, witness, ...) \
    static constexpr auto factory##_##witness = static_cast<Edit (*)(__VA_ARGS__)>(&Edit::factory); \
    EDIT_WITNESS(factory, witness)
}  // namespace

EDIT_WITNESS(project_name, new_name) {
    check_recorded_edit(project, outputs, Edit::project_name(project, "history-witness"),
                        {{0, Section::Metadata}}, [&](SavedFiles& expected) {
        expect_item(expected, project_file, "_metadata.name", "lbco_hrpt_s2", "history-witness");
    });
}
EDIT_WITNESS(max_iterations, finite_bound) {
    check_recorded_edit(project, outputs, Edit::max_iterations(project, 67),
                        {{0, Section::Settings}}, [&](SavedFiles& expected) {
        expect_item(expected, analysis_file, "_minimizer.max_iterations", "1000", "67");
    });
}
EDIT_WITNESS(value, measured_wavelength) {
    check_recorded_edit(project, outputs,
                        Edit::value(*project.experiment().instrument.setup_wavelength, 1.5),
                        {{experiment, Section::Instrument}}, [&](SavedFiles& expected) {
        expect_item(expected, experiment_file, "_instrument.setup_wavelength", "1.494", "1.5");
    });
}
EDIT_WITNESS(then, settings_and_metadata) {
    check_recorded_edit(project, outputs,
                        Edit::then(Edit::max_iterations(project, 67),
                                   Edit::project_name(project, "paired-witness")),
                        {{0, Section::Metadata}, {0, Section::Settings}}, [&](SavedFiles& expected) {
        expect_item(expected, project_file, "_metadata.name", "lbco_hrpt_s2", "paired-witness");
        expect_item(expected, analysis_file, "_minimizer.max_iterations", "1000", "67");
    });
}
EDIT_WITNESS(instrument_description, independent_labels) {
    project.experiment().instrument.facility = "ANSTO";
    project.experiment().instrument.name = "ECHIDNA";
    check_recorded_edit(project, outputs,
                        Edit::instrument_description(project.experiment(), "ILL", "D20"),
                        {{experiment, Section::Instrument}}, [&](SavedFiles& expected) {
        expect_item(expected, experiment_file, "_instrument.name", "ECHIDNA", "D20");
        expect_item(expected, experiment_file, "_instrument.facility", "ANSTO", "ILL");
    });
}
EDIT_WITNESS(group_value, independent_lattice_parameter) {
    check_recorded_edit(project, outputs,
                        Edit::group_value(project, project.structure().cell.length_a, 4.125),
                        {{structure, Section::Cell}}, [&](SavedFiles& expected) {
        expect_item(expected, structure_file, "_cell.length_a", "3.88()", "4.125()");
        expect_item(expected, structure_file, "_cell.length_b", "3.88", "4.125");
        expect_item(expected, structure_file, "_cell.length_c", "3.88", "4.125");
    });
}

EDIT_WITNESS(chi_square_tolerance, smaller_tolerance) {
    project.minimizer_chi_square_tolerance = 0.125;
    check_recorded_edit(project, outputs, Edit::chi_square_tolerance(project, 0.0625),
                        {{0, Section::Settings}}, [&](SavedFiles& expected) {
        expect_item(expected, analysis_file, "_minimizer.chi_square_tolerance", "0.125", "0.0625");
    });
}

EDIT_WITNESS(shift_tolerance, smaller_shift) {
    project.minimizer_shift_tolerance = 0.125;
    check_recorded_edit(project, outputs, Edit::shift_tolerance(project, 0.0625),
                        {{0, Section::Settings}}, [&](SavedFiles& expected) {
        expect_item(expected, analysis_file, "_minimizer.shift_tolerance", "0.125", "0.0625");
    });
}

EDIT_WITNESS(stop_rules, choose_shift) {
    project.minimizer_stop_rules = "chi_square_change";
    check_recorded_edit(project, outputs, Edit::stop_rules(project, "shift_su"),
                        {{0, Section::Settings}}, [&](SavedFiles& expected) {
        expect_item(expected, analysis_file, "_minimizer.stop_rules", "chi_square_change", "shift_su");
    });
}

EDIT_WITNESS(moments_near_zero, try_zero) {
    project.minimizer_moments_near_zero = "keep_free";
    check_recorded_edit(project, outputs, Edit::moments_near_zero(project, "try_exact_zero"),
                        {{0, Section::Settings}}, [&](SavedFiles& expected) {
        expect_item(expected, analysis_file, "_minimizer.moments_near_zero", "keep_free", "try_exact_zero");
    });
}

EDIT_WITNESS(refine_ls_threshold_sigma, fitting_threshold) {
    project.refine_ls_threshold_sigma = 2.5;
    check_recorded_edit(project, outputs, Edit::refine_ls_threshold_sigma(project, 3.25),
                        {{0, Section::Settings}}, [&](SavedFiles& expected) {
        expect_item(expected, analysis_file, "_refine_ls.threshold_sigma", "2.5", "3.25");
    });
}

EDIT_WITNESS(background_estimate_method, arpls_instead_of_snip) {
    project.experiment().background_estimate_method = "snip";
    check_recorded_edit(project, outputs, Edit::background_estimate_method(project.experiment(), "arpls"),
                        {{experiment, Section::Background}}, [&](SavedFiles& expected) {
        expect_item(expected, experiment_file, "_background_estimate.method", "snip", "arpls");
    });
}

EDIT_WITNESS(background_estimate_width, decrease_filter_window) {
    project.experiment().background_estimate_width = 4.5;
    check_recorded_edit(project, outputs, Edit::background_estimate_width(project.experiment(), 3.25),
                        {{experiment, Section::Background}}, [&](SavedFiles& expected) {
        expect_item(expected, experiment_file, "_background_estimate.width", "4.5", "3.25");
    });
}

EDIT_WITNESS(background_estimate_smoothness, increase_smoothness) {
    project.experiment().background_estimate_smoothness = 8.5;
    check_recorded_edit(project, outputs, Edit::background_estimate_smoothness(project.experiment(), 12.25),
                        {{experiment, Section::Background}}, [&](SavedFiles& expected) {
        expect_item(expected, experiment_file, "_background_estimate.smoothness", "8.5", "12.25");
    });
}

EDIT_WITNESS(background_estimate_n_points, more_background_points) {
    project.experiment().background_estimate_n_points = 13;
    check_recorded_edit(project, outputs, Edit::background_estimate_n_points(project.experiment(), 23),
                        {{experiment, Section::Background}}, [&](SavedFiles& expected) {
        expect_item(expected, experiment_file, "_background_estimate.n_points", "13", "23");
    });
}

EDIT_WITNESS(background_estimate_tolerance, tighter_background_tolerance) {
    project.experiment().background_estimate_tolerance = 0.125;
    check_recorded_edit(project, outputs, Edit::background_estimate_tolerance(project.experiment(), 0.0625),
                        {{experiment, Section::Background}}, [&](SavedFiles& expected) {
        expect_item(expected, experiment_file, "_background_estimate.tolerance", "0.125", "0.0625");
    });
}

EDIT_WITNESS(background_estimate_in_peaks, drop_inside_peaks) {
    project.experiment().background_estimate_in_peaks = "move";
    check_recorded_edit(project, outputs, Edit::background_estimate_in_peaks(project.experiment(), "drop"),
                        {{experiment, Section::Background}}, [&](SavedFiles& expected) {
        expect_item(expected, experiment_file, "_background_estimate.in_peaks", "move", "drop");
    });
}

EDIT_WITNESS(background_estimate_max_terms, more_background_terms) {
    project.experiment().background_estimate_max_terms = 4;
    check_recorded_edit(project, outputs, Edit::background_estimate_max_terms(project.experiment(), 8),
                        {{experiment, Section::Background}}, [&](SavedFiles& expected) {
        expect_item(expected, experiment_file, "_background_estimate.max_terms", "4", "8");
    });
}

EDIT_WITNESS(background_estimate_use_model, subtract_existing_background) {
    project.experiment().background_estimate_use_model = "ignore";
    check_recorded_edit(project, outputs, Edit::background_estimate_use_model(project.experiment(), "subtract"),
                        {{experiment, Section::Background}}, [&](SavedFiles& expected) {
        expect_item(expected, experiment_file, "_background_estimate.use_model", "ignore", "subtract");
    });
}

EDIT_WITNESS(reflns_threshold_sigma, observed_threshold) {
    const auto tests = editable_project().parent_path().parent_path().parent_path();
    project = edi::load_project((tests / "fixtures/fitting_correctness/single_crystal").string());
    (void)edi::capture(project, edi::Footprint::loaded());
    experiment = project.experiments.front()->entity.value();
    project.experiment().reflns_threshold_sigma = 2.5;
    check_recorded_edit(project, outputs, Edit::reflns_threshold_sigma(project.experiment(), 3.25),
                        {{experiment, Section::Reflections}}, [&](SavedFiles& expected) {
        expect_item(expected, "experiments/bank.edi", "_reflns.threshold_sigma", "2.5", "3.25");
    });
}

EDIT_OVERLOAD(assign, plain_number, double&, double) {
    project.minimizer_shift_tolerance = 0.125;
    check_recorded_edit(project, outputs, assign_plain_number(project.minimizer_shift_tolerance, 0.0625),
                        {{0, Section::Settings}}, [&](SavedFiles& expected) {
        expect_item(expected, analysis_file, "_minimizer.shift_tolerance", "0.125", "0.0625");
    });
}

EDIT_OVERLOAD(assign, plain_text, std::string&, std::string) {
    project.metadata.title = "Prior title";
    check_recorded_edit(project, outputs, assign_plain_text(project.metadata.title, "Later title"),
                        {{0, Section::Metadata}}, [&](SavedFiles& expected) {
        expect_item(expected, project_file, "_metadata.title", "\"Prior title\"", "\"Later title\"");
    });
}

EDIT_OVERLOAD(assign, optional_number, std::optional<double>&, std::optional<double>) {
    project.experiment().background_estimate_width = 4.5;
    check_recorded_edit(project, outputs, assign_optional_number(project.experiment().background_estimate_width, 3.25),
                        {{experiment, Section::Background}}, [&](SavedFiles& expected) {
        expect_item(expected, experiment_file, "_background_estimate.width", "4.5", "3.25");
    });
}

EDIT_OVERLOAD(assign, optional_integer, std::optional<int>&, std::optional<int>) {
    project.experiment().background_estimate_n_points = 13;
    check_recorded_edit(project, outputs, assign_optional_integer(project.experiment().background_estimate_n_points, 23),
                        {{experiment, Section::Background}}, [&](SavedFiles& expected) {
        expect_item(expected, experiment_file, "_background_estimate.n_points", "13", "23");
    });
}

EDIT_OVERLOAD(assign, optional_text, std::optional<std::string>&, std::optional<std::string>) {
    project.experiment().background_estimate_method = "snip";
    check_recorded_edit(project, outputs, assign_optional_text(project.experiment().background_estimate_method, "arpls"),
                        {{experiment, Section::Background}}, [&](SavedFiles& expected) {
        expect_item(expected, experiment_file, "_background_estimate.method", "snip", "arpls");
    });
}

EDIT_OVERLOAD(assign, recorded_flag, edi::detail::Written<bool>&, bool) {
    check_recorded_edit(project, outputs, assign_recorded_flag(project.structure().cell.length_a.free, false),
                        {{structure, Section::Cell}}, [&](SavedFiles& expected) {
        expect_item(expected, structure_file, "_cell.length_a", "3.88()", "3.88");
    });
}

EDIT_WITNESS(group_free, fix_lattice_length) {
    check_recorded_edit(project, outputs, Edit::group_free(project, project.structure().cell.length_a, false),
                        {{structure, Section::Cell}}, [&](SavedFiles& expected) {
        expect_item(expected, structure_file, "_cell.length_a", "3.88()", "3.88");
    });
}

EDIT_WITNESS(set_free, fix_named_lattice_length) {
    check_recorded_edit(project, outputs, Edit::set_free(project, {{"lbco.cell.length_a", false}}),
                        {{structure, Section::Cell}}, [&](SavedFiles& expected) {
        expect_item(expected, structure_file, "_cell.length_a", "3.88()", "3.88");
    });
}

EDIT_WITNESS(parameter_values, change_named_wavelength) {
    check_recorded_edit(project, outputs, Edit::parameter_values(project, {{"hrpt.instrument.setup_wavelength", 1.5}}),
                        {{experiment, Section::Instrument}}, [&](SavedFiles& expected) {
        expect_item(expected, experiment_file, "_instrument.setup_wavelength", "1.494", "1.5");
    });
}

EDIT_WITNESS(values, change_wavelength_by_pointer) {
    check_recorded_edit(project, outputs, Edit::values({{&*project.experiment().instrument.setup_wavelength, 1.5}}),
                        {{experiment, Section::Instrument}}, [&](SavedFiles& expected) {
        expect_item(expected, experiment_file, "_instrument.setup_wavelength", "1.494", "1.5");
    });
}

EDIT_WITNESS(unchanged, empty_operation) {
    const auto before = save_bytes(project, outputs / "before");
    const auto prior = edi::capture(project, edi::Footprint::loaded());
    auto edit = Edit::unchanged();
    edit();
    CHECK_MESSAGE(edit.footprint().empty(), "An unchanged edit names no history footprint");
    CHECK_MESSAGE(edi::changed_slots(prior, edi::capture(project, edi::Footprint::loaded())).empty(),
                  "An unchanged edit changes no project section");
    check_bytes(save_bytes(project, outputs / "after"), before,
                "The empty edit must write the same scientific and metadata bytes");
}

EDIT_WITNESS(timestamps, construction_dates) {
    const auto before = save_bytes(project, outputs / "before");
    auto edit = Edit::timestamps(project, "17 Oct 2028 16:00:00");
    edit();
    CHECK_MESSAGE(edit.footprint().empty(), "Construction timestamps add no Undo footprint");
    CHECK_MESSAGE(project.metadata.created == "17 Oct 2028 16:00:00",
                  "The timestamp operation writes the authored construction time");
    CHECK_MESSAGE(project.metadata.last_modified == "17 Oct 2028 16:00:00",
                  "The timestamp operation writes the authored modification time");
    check_bytes(save_bytes(project, outputs / "after"), before,
                "Changing the named dates preserves every non-timestamp byte");
}

EDIT_WITNESS(restore_step, prepared_parameter_step) {
    const auto before_bytes = save_bytes(project, outputs / "before");
    const auto before_model = edi::capture(project, edi::Footprint::loaded());
    project.structure().cell.length_a.value = 4.125;
    const auto changes = edi::changed_slots(before_model, edi::capture(project, edi::Footprint::loaded()));
    const auto after_bytes = [&] {
        auto expected = before_bytes;
        expect_item(expected, structure_file, "_cell.length_a", "3.88()", "4.125()");
        expect_item(expected, structure_file, "_cell.length_b", "3.88", "4.125");
        expect_item(expected, structure_file, "_cell.length_c", "3.88", "4.125");
        return expected;
    }();
    const auto apply = [&](edi::Side side, const fs::path& out, const SavedFiles& expected) {
        auto edit = Edit::restore_step(project, changes, side, edi::link_folder(project));
        CHECK_MESSAGE(edit.footprint().empty(),
                      "Applying an existing step creates no independent edit footprint");
        edit();
        check_bytes(save_bytes(project, out), expected, "The restore factory applies the requested side");
    };
    apply(edi::Side::Before, outputs / "undo", before_bytes);
    apply(edi::Side::After, outputs / "redo", after_bytes);
}

EDIT_WITNESS(load_data, first_measured_file) {
    // The donor is a committed authored experiment, independent of the forward edit and its history.
    const auto source = fixture.path() / "experiments/hrpt.edi";
    std::ifstream input(source, std::ios::binary);
    REQUIRE_MESSAGE(input.is_open(), "The independent linked experiment witness must exist");
    const std::string source_bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    input.close();
    const auto expected = save_bytes(project, outputs / "authored");
    auto measured = project.experiment();
    project.experiment() = edi::without_columns(project.experiment());
    project.experiment().calculation_only = true;
    project.experiment().data.emplace().two_theta = std::vector<double>{10.0, 10.5, 11.0};
    const auto original = save_bytes(project, outputs / "before");
    auto edit = Edit::load_data(project, project.experiment(), std::move(measured));
    const auto held = edi::capture(project, edit.footprint());
    const auto complete = edi::capture(project, edi::Footprint::loaded());
    edit();
    auto changes = edi::changed_slots(held, edi::capture(project, edit.footprint()));
    CHECK_MESSAGE(slot_keys(changes) ==
                      slot_keys(edi::changed_slots(complete, edi::capture(project, edi::Footprint::loaded()))),
                  "The Load data footprint includes every section replaced by the file");
    REQUIRE_MESSAGE((edi::adds_data(changes) && !edi::takes_data_out(changes)),
                    "Loading the first pattern is a rereadable addition");
    check_bytes(save_bytes(project, outputs / "forward"), expected,
                "Forward Load data installs the authored experiment bytes");
    int reads = 0;
    auto retained = std::make_shared<edi::DataSource>();
    retained->places.push_back(edi::data_place(
        source.string(), edi::measured_columns(project.experiment()), [&](const std::string& path) {
            ++reads;
            std::ifstream file(path, std::ios::binary);
            const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
            return edi::measured_columns(edi::experiment_from_edi_text(text, path));
        }));
    REQUIRE_MESSAGE(edi::seal_data(changes, [&](const edi::MeasuredColumns&) { return retained; }),
                    "A rereadable load can replace its retained measured columns by a Source");
    const auto after_reads = edi::data_to_read(changes, edi::Side::After);
    REQUIRE_MESSAGE((after_reads.size() == 1 && after_reads.front().source == retained),
                    "The step needs a fresh read of exactly the source that supplied the data");
    const auto data_slot = std::ranges::find(changes, Section::Data, &edi::Slot::section);
    REQUIRE_MESSAGE((data_slot != changes.end() && data_slot->after),
                    "The recorded load must contain a source-backed data section");
    CHECK_MESSAGE(data_slot->after->bytes() < source_bytes.size(),
                  "The load step retains a small source descriptor instead of the full measured file");
    CHECK_MESSAGE(edi::data_to_read(changes, edi::Side::Before).empty(),
                  "Undo of a first load needs no measured columns");
    CHECK_MESSAGE(reads == 0, "Recording a Source does not perform its Redo read");
    edi::History history;
    edi::History::Step step;
    step.changes = std::move(changes);
    step.folder = edi::link_folder(project);
    const auto id = history.commit(std::move(step));
    REQUIRE_MESSAGE(id != 0, "A rereadable first load has one stable history step");
    Edit::restore_step(project, history.next_undo()->changes, edi::Side::Before,
                       history.next_undo()->folder)();
    history.undone(id);
    check_bytes(save_bytes(project, outputs / "undo"), original,
                "Undo removes the measured columns and restores the calculation-only bytes");
    {
        std::ofstream file(source, std::ios::binary | std::ios::trunc);
        file << source_bytes.substr(0, source_bytes.size() - 1)
             << (source_bytes.back() == ' ' ? '\n' : ' ');
    }
    CHECK_THROWS_AS_MESSAGE(edi::read_again(*after_reads.front().source), std::invalid_argument,
                            "Redo must refuse a source after a byte changes at the same size");
    CHECK_MESSAGE((history.next_redo() && history.next_redo()->id == id && reads == 0),
                  "A refused Redo retains the same step and never invokes the data reader");
    check_bytes(save_bytes(project, outputs / "refused"), original,
                "Refused Redo leaves both the model and its saved bytes alone");
    {
        std::ofstream file(source, std::ios::binary | std::ios::trunc);
        file << source_bytes;
    }
    auto read = edi::read_again(*after_reads.front().source);
    auto requested = edi::with_data(history.next_redo()->changes, edi::Side::After,
                                    {{after_reads.front().entity, std::move(read)}});
    Edit::restore_step(project, std::move(requested), edi::Side::After, history.next_redo()->folder)();
    history.redone(id);
    CHECK_MESSAGE(reads == 1, "Successful Redo obtains the measured columns from a new read");
    check_bytes(save_bytes(project, outputs / "redo"), expected,
                "Rereading the original file restores the independently authored bytes");
}

EDIT_OVERLOAD(assign, recorded_text, edi::detail::WrittenText&, std::string) {
    auto& site = *project.structure().atom_sites[2];
    check_recorded_edit(project, outputs, assign_recorded_text(site.type_symbol, "Fe"),
                        {{structure, Section::Sites}}, [&](SavedFiles& expected) {
        expect_change(expected, structure_file, "\nCo Co 0.5 0.5 0.5 b 1 1. 0.5() Biso\n",
                      "\nCo Fe 0.5 0.5 0.5 b 1 1. 0.5() Biso\n");
    });
}

EDIT_OVERLOAD(assign, recorded_optional_number, edi::detail::Written<std::optional<double>>&, std::optional<double>) {
    auto& cutoff = project.structure().geom.min_bond_distance_cutoff;
    cutoff = 0.1;
    check_recorded_edit(project, outputs, assign_recorded_optional_number(cutoff, 0.2),
                        {{structure, Section::StructureSettings}}, [&](SavedFiles& expected) {
        expect_item(expected, structure_file, "_geom.min_bond_distance_cutoff", "0.1", "0.2");
    });
}

EDIT_WITNESS(background_position, interior_background_point) {
    check_recorded_edit(project, outputs,
                        Edit::background_position(*project.experiment().background[1], 29.5),
                        {{experiment, Section::Background}}, [&](SavedFiles& expected) {
        expect_change(expected, experiment_file, "\n2 30 164.1()\n", "\n2 29.5 164.1()\n");
    });
}

EDIT_OVERLOAD(background_id, line_segment, edi::LineSegment&, std::string) {
    check_recorded_edit(project, outputs, background_id_line_segment(*project.experiment().background[1], "rekeyed"),
                        {{experiment, Section::Background}}, [&](SavedFiles& expected) {
        expect_change(expected, experiment_file, "\n2 30 164.1()\n", "\nrekeyed 30 164.1()\n");
    });
}

EDIT_OVERLOAD(append, line_segment, edi::ItemVec<edi::LineSegment>&, const edi::LineSegment&) {
    edi::LineSegment point;
    point.id = "new-point";
    point.position = 170.5;
    point.intensity.value = 42.125;
    check_recorded_edit(project, outputs, append_line_segment(project.experiment().background, point),
                        {{experiment, Section::Background}}, [&](SavedFiles& expected) {
        expect_change(expected, experiment_file, "\n5 165 174.56()\n",
                      "\n5 165 174.56()\nnew-point 170.5 42.125\n");
    });
}

EDIT_OVERLOAD(erase, line_segment, edi::ItemVec<edi::LineSegment>&, std::size_t) {
    check_recorded_edit(project, outputs, erase_line_segment(project.experiment().background, 1),
                        {{experiment, Section::Background}}, [&](SavedFiles& expected) {
        expect_change(expected, experiment_file, "\n2 30 164.1()\n", "\n");
    });
}

EDIT_WITNESS(excluded_region_id, rename_exclusion) {
    check_recorded_edit(project, outputs, Edit::excluded_region_id(*project.experiment().excluded_regions[1], "high"),
                        {{experiment, Section::Exclusions}}, [&](SavedFiles& expected) {
        expect_change(expected, experiment_file, "\n2 165 180\n", "\nhigh 165 180\n");
    });
}

EDIT_WITNESS(erase_excluded_region, keep_other_region) {
    check_recorded_edit(project, outputs, Edit::erase_excluded_region(project.experiment(), 0),
                        {{experiment, Section::Exclusions}}, [&](SavedFiles& expected) {
        expect_change(expected, experiment_file, "\n1 0 5\n2 165 180\n", "\n2 165 180\n");
    });
}

EDIT_WITNESS(excluded_region_bound, change_upper_limit) {
    check_recorded_edit(project, outputs, Edit::excluded_region_bound(project.experiment(), 1, true, 179.5),
                        {{experiment, Section::Exclusions}}, [&](SavedFiles& expected) {
        expect_change(expected, experiment_file, "\n2 165 180\n", "\n2 165 179.5\n");
    });
}

EDIT_WITNESS(excluded_region_row, change_id_and_both_limits) {
    edi::ExcludedRegion entered(160.5, 179.5);
    entered.id = std::string("high");
    check_recorded_edit(project, outputs, Edit::excluded_region_row(project.experiment(), 1, entered),
                        {{experiment, Section::Exclusions}}, [&](SavedFiles& expected) {
        expect_change(expected, experiment_file, "\n2 165 180\n", "\nhigh 160.5 179.5\n");
    });
}

EDIT_OVERLOAD(append_excluded_region, default_axis, edi::ExperimentBase&, double, double) {
    check_recorded_edit(project, outputs, append_excluded_region_default_axis(project.experiment(), 100.25, 100.75),
                        {{experiment, Section::Exclusions}}, [&](SavedFiles& expected) {
        expect_change(expected, experiment_file, "\n2 165 180\n",
                      "\n2 165 180\n3 100.25 100.75\n");
    });
}

EDIT_WITNESS(append_excluded_regions, two_distinct_regions) {
    check_recorded_edit(project, outputs,
                        Edit::append_excluded_regions(project.experiment(), {{99.25, 99.5}, {101.25, 101.5}}),
                        {{experiment, Section::Exclusions}}, [&](SavedFiles& expected) {
        expect_change(expected, experiment_file, "\n2 165 180\n",
                      "\n2 165 180\n3 99.25 99.5\n4 101.25 101.5\n");
    });
}

EDIT_WITNESS(scattering_length, change_existing_length) {
    check_recorded_edit(project, outputs, Edit::scattering_length(project.structure(), "La", 8.125),
                        {{structure, Section::StructureSettings}}, [&](SavedFiles& expected) {
        expect_change(expected, structure_file, "\nLa 8.24\n", "\nLa 8.125\n");
    });
}

EDIT_WITNESS(erase_scattering_length, remove_override) {
    check_recorded_edit(project, outputs, Edit::erase_scattering_length(project.structure(), "La"),
                        {{structure, Section::StructureSettings}}, [&](SavedFiles& expected) {
        expect_change(expected, structure_file,
                      "loop_\n_scattering_length.type_symbol\n_scattering_length.length_fm\nLa 8.24\n\n",
                      "");
    });
}

EDIT_OVERLOAD(replace_project, metadata_text, Project&, Project) {
    auto replacement = project;
    replacement.metadata.name = "replacement";
    check_recorded_edit(project, outputs, replace_project_metadata_text(project, std::move(replacement)),
                        {{0, Section::Metadata}}, [&](SavedFiles& expected) {
        expect_item(expected, project_file, "_metadata.name", "lbco_hrpt_s2", "replacement");
    });
}

EDIT_OVERLOAD(replace_project, produced_dataset, Project&, Project, const std::vector<std::size_t>&) {
    auto replacement = project;
    replacement.experiment().instrument.setup_wavelength->value = 1.5;
    check_recorded_edit(project, outputs, replace_project_produced_dataset(project, std::move(replacement), {0}),
                        {{experiment, Section::Instrument}}, [&](SavedFiles& expected) {
        expect_item(expected, experiment_file, "_instrument.setup_wavelength", "1.494", "1.5");
    });
}

TEST_CASE_FIXTURE(EditWitness, "Edit factories reject an invalid produced dataset without a write") {
    const auto before = save_bytes(project, outputs / "before");
    auto replacement = project;
    replacement.metadata.name = "must-stay-unpublished";
    const auto invalid = project.experiments.size();
    CHECK_THROWS_AS_MESSAGE(Edit::replace_project(project, std::move(replacement), {invalid})(),
                            std::out_of_range, "A produced dataset has to exist before replacement can commit");
    check_bytes(save_bytes(project, outputs / "after"), before,
                "A refused produced dataset must leave all previously saved bytes intact");
}

namespace {
void check_one_way_removal(Project& project, const fs::path& out, Edit edit) {
    const auto prior = save_bytes(project, out / "before");
    auto expected = prior;
    REQUIRE_MESSAGE(expected.erase(std::string(experiment_file)) == 1,
                    "The authored witness has the measured experiment file to remove");

    auto initial = edi::capture(project, edi::Footprint::project({Section::Metadata}));
    Edit::project_name(project, "retained-name")();
    edi::History history;
    edi::History::Step metadata;
    metadata.changes = edi::changed_slots(initial, edi::capture(project, edi::Footprint::project({Section::Metadata})));
    metadata.folder = edi::link_folder(project);
    const auto earlier = history.commit(std::move(metadata));
    REQUIRE_MESSAGE(earlier != 0, "The one-way control starts with a distinct earlier metadata step");
    auto removed = expected;
    expect_item(removed, project_file, "_metadata.name", "lbco_hrpt_s2", "retained-name");
    const auto all_before = edi::capture(project, edi::Footprint::loaded());
    const auto declared_before = edi::capture(project, edit.footprint());
    edit();
    const auto actual = edi::changed_slots(declared_before, edi::capture(project, edit.footprint()));
    const auto whole = edi::changed_slots(all_before, edi::capture(project, edi::Footprint::loaded()));
    REQUIRE_MESSAGE(edi::takes_data_out(actual), "Removing an experiment with measurements is one-way");
    CHECK_MESSAGE(slot_keys(actual) == slot_keys(whole),
                  "The removal footprint declares the departed entity and all of its changed sections");
    check_bytes(save_bytes(project, out / "removed"), removed,
                "The real removal publishes the independent one-experiment deletion");
    history.commit_one_way(edi::History::after_one_way(history.undo_steps(), project, actual));
    REQUIRE_MESSAGE((history.undo_steps().size() == 1 && history.next_undo()->id == earlier &&
                     history.redo_steps().empty()),
                    "Removing measured data retains only the unrelated earlier metadata step");
    Edit::restore_step(project, history.next_undo()->changes, edi::Side::Before,
                       history.next_undo()->folder)();
    history.undone(earlier);
    CHECK_MESSAGE(history.modified(), "Undo of an older edit cannot reach the saved pre-removal revision");
    check_bytes(save_bytes(project, out / "undo"), expected,
                "Undo takes back the metadata alone and cannot resurrect the removed measured block");
}
}  // namespace

EDIT_WITNESS(erase_experiment, measured_experiment_by_index) {
    check_one_way_removal(project, outputs, Edit::erase_experiment(project, 0));
}

EDIT_WITNESS(erase_experiments, measured_experiment_by_identity) {
    check_one_way_removal(project, outputs, Edit::erase_experiments(project, {&project.experiment()}));
}

EDIT_OVERLOAD(erase, measured_experiment_collection, edi::ItemVec<edi::BraggPdExperiment>&, std::size_t) {
    check_one_way_removal(project, outputs, erase_measured_experiment_collection(project.experiments, 0));
}

namespace {
Project scan_project() {
    return edi::load_project((editable_project().parent_path().parent_path() /
                              "correlations/scan-sequential").string());
}
}  // namespace

EDIT_WITNESS(fitting_mode, independent_scan) {
    auto scan = scan_project();
    check_recorded_edit(scan, outputs, Edit::fitting_mode(scan, "independent"),
                        {{0, Section::Settings}}, [&](SavedFiles& expected) {
        expect_item(expected, analysis_file, "_fitting_mode.type", "sequential", "independent");
    });
}

EDIT_WITNESS(parallel_fits, scan_workers) {
    auto scan = scan_project();
    scan.sequential_fit.parallel_fits = 2;
    check_recorded_edit(scan, outputs, Edit::parallel_fits(scan, 3),
                        {{0, Section::Scan}}, [&](SavedFiles& expected) {
        expect_item(expected, analysis_file, "_sequential_fit.parallel_fits", "2", "3");
    });
}

EDIT_WITNESS(save_patterns, turn_off_pattern_files) {
    auto scan = scan_project();
    scan.sequential_fit.save_patterns = true;
    check_recorded_edit(scan, outputs, Edit::save_patterns(scan, false),
                        {{0, Section::Scan}}, [&](SavedFiles& expected) {
        expect_change(expected, analysis_file, "_sequential_fit.save_patterns true\n", "");
    });
}

EDIT_OVERLOAD(assign, plain_flag, bool&, bool) {
    auto scan = scan_project();
    scan.sequential_fit.save_patterns = true;
    check_recorded_edit(scan, outputs, assign_plain_flag(scan.sequential_fit.save_patterns, false),
                        {{0, Section::Scan}}, [&](SavedFiles& expected) {
        expect_change(expected, analysis_file, "_sequential_fit.save_patterns true\n", "");
    });
}

EDIT_OVERLOAD(assign, optional_flag, std::optional<bool>&, std::optional<bool>) {
    project.evolution_error_bars = true;
    check_recorded_edit(project, outputs, assign_optional_flag(project.evolution_error_bars, false),
                        {{0, Section::Charts}}, [&](SavedFiles& expected) {
        expect_item(expected, analysis_file, "_evolution_chart.error_bars", "true", "false");
    });
}

EDIT_WITNESS(structure_view, atom_scale) {
    project.structure_view = {{"atom_scale", "0.9"}};
    check_recorded_edit(project, outputs, Edit::structure_view(project, {{"atom_scale", "1.2"}}),
                        {{0, Section::StructureView}}, [&](SavedFiles& expected) {
        expect_item(expected, project_file, "_structure_view.atom_scale", "0.9", "1.2");
    });
}

EDIT_WITNESS(report_settings, chart_and_report_controls) {
    project.report_html = true;
    project.evolution_error_bars = true;
    edi::ReportSettingsState next;
    next.html = false;
    next.evolution_error_bars = false;
    check_recorded_edit(project, outputs, Edit::report_settings(project, next),
                        {{0, Section::Report}, {0, Section::Charts}}, [&](SavedFiles& expected) {
        expect_item(expected, "reports/report.edi", "_report.html", "true", "false");
        expect_item(expected, analysis_file, "_evolution_chart.error_bars", "true", "false");
    });
}

EDIT_WITNESS(descent, registered_ladder) {
    project.descent = "fast_descent";
    check_recorded_edit(project, outputs, Edit::descent(project, "combined"),
                        {{0, Section::Settings}}, [&](SavedFiles& expected) {
        expect_item(expected, analysis_file, "_minimizer.descent", "fast_descent", "combined");
    });
}

namespace {
edi::ParameterAlias alias_row(std::string id, std::string parameter) {
    edi::ParameterAlias row;
    row.id = std::move(id);
    row.parameter_unique_name = std::move(parameter);
    return row;
}

void seed_aliases(Project& project) {
    project.aliases.push_back(alias_row("width", "lbco.cell.length_a"));
    project.aliases.push_back(alias_row("wave", "hrpt.instrument.setup_wavelength"));
}

edi::ParameterConstraint constraint_row(std::string id, std::string expression) {
    edi::ParameterConstraint row;
    row.id = std::move(id);
    row.expression = std::move(expression);
    row.enabled = false;
    return row;
}

void seed_constraints(Project& project) {
    seed_aliases(project);
    project.constraints.push_back(constraint_row("prior", "width = 4"));
    project.constraints.push_back(constraint_row("other", "wave = 1.5"));
}

edi::SequentialExtractRule extract_row(std::string name, std::string target, std::string pattern) {
    edi::SequentialExtractRule row;
    row.id = std::move(name);
    row.target = std::move(target);
    row.pattern = std::move(pattern);
    row.required = false;
    return row;
}

void seed_extract(Project& project) {
    project.sequential_fit.extract.push_back(
        extract_row("temp", "diffrn.ambient_temperature", "t=([0-9]+)"));
    project.sequential_fit.extract.push_back(
        extract_row("press", "diffrn.ambient_pressure", "p=([0-9]+)"));
}
}  // namespace

EDIT_WITNESS(rename_alias, declared_alias_id) {
    seed_aliases(project);
    check_recorded_edit(project, outputs, Edit::rename_alias(*project.aliases[0], "edge"),
                        {{0, Section::Relations}}, [&](SavedFiles& expected) {
        expect_change(expected, analysis_file, "\nwidth lbco.cell.length_a\n",
                      "\nedge lbco.cell.length_a\n");
    });
}

EDIT_WITNESS(alias_parameter, retarget_free_parameter) {
    seed_aliases(project);
    check_recorded_edit(project, outputs,
                        Edit::alias_parameter(project, *project.aliases[1], "hrpt.instrument.calib_twotheta_offset"),
                        {{0, Section::Relations}}, [&](SavedFiles& expected) {
        expect_change(expected, analysis_file, "\nwave hrpt.instrument.setup_wavelength\n",
                      "\nwave hrpt.instrument.calib_twotheta_offset\n");
    });
}

EDIT_WITNESS(append_alias, declared_third_alias) {
    seed_aliases(project);
    const auto offset = alias_row("offset", "hrpt.instrument.calib_twotheta_offset");
    check_recorded_edit(project, outputs, Edit::append_alias(project, offset),
                        {{0, Section::Relations}}, [&](SavedFiles& expected) {
        expect_change(expected, analysis_file, "\nwave hrpt.instrument.setup_wavelength\n",
                      "\nwave hrpt.instrument.setup_wavelength\noffset hrpt.instrument.calib_twotheta_offset\n");
    });
}

EDIT_OVERLOAD(append, alias_collection, edi::ItemVec<edi::ParameterAlias>&, const edi::ParameterAlias&) {
    seed_aliases(project);
    const auto offset = alias_row("offset", "hrpt.instrument.calib_twotheta_offset");
    check_recorded_edit(project, outputs, append_alias_collection(project.aliases, offset),
                        {{0, Section::Relations}}, [&](SavedFiles& expected) {
        expect_change(expected, analysis_file, "\nwave hrpt.instrument.setup_wavelength\n",
                      "\nwave hrpt.instrument.setup_wavelength\noffset hrpt.instrument.calib_twotheta_offset\n");
    });
}

EDIT_WITNESS(erase_alias, earlier_alias) {
    seed_aliases(project);
    check_recorded_edit(project, outputs, Edit::erase_alias(project, 0),
                        {{0, Section::Relations}}, [&](SavedFiles& expected) {
        expect_change(expected, analysis_file, "\nwidth lbco.cell.length_a\n", "\n");
    });
}

EDIT_OVERLOAD(erase, alias_collection, edi::ItemVec<edi::ParameterAlias>&, std::size_t) {
    seed_aliases(project);
    check_recorded_edit(project, outputs, erase_alias_collection(project.aliases, 0),
                        {{0, Section::Relations}}, [&](SavedFiles& expected) {
        expect_change(expected, analysis_file, "\nwidth lbco.cell.length_a\n", "\n");
    });
}

EDIT_WITNESS(rename_constraint, declared_inactive_rule_id) {
    seed_constraints(project);
    check_recorded_edit(project, outputs, Edit::rename_constraint(*project.constraints[0], "expanded"),
                        {{0, Section::Relations}}, [&](SavedFiles& expected) {
        expect_change(expected, analysis_file, "\nprior ", "\nexpanded ");
    });
}

EDIT_WITNESS(constraint_expression, inactive_rule_expression) {
    seed_constraints(project);
    check_recorded_edit(project, outputs, Edit::constraint_expression(project, *project.constraints[0], "width = 4.125"),
                        {{0, Section::Relations}}, [&](SavedFiles& expected) {
        expect_change(expected, analysis_file, "width = 4", "width = 4.125");
    });
}

EDIT_WITNESS(constraint_enabled, activate_one_declaration) {
    seed_constraints(project);
    check_recorded_edit(project, outputs, Edit::constraint_enabled(project, *project.constraints[0], true),
                        {{0, Section::Relations}}, [&](SavedFiles& expected) {
        expect_change(expected, analysis_file, "\nprior \"width = 4\" false\n",
                      "\nprior \"width = 4\" true\n");
        // Active constraints lose the free marker. Cubic followers take the evaluated a = 4.
        expect_item(expected, structure_file, "_cell.length_a", "3.88()", "4");
        expect_item(expected, structure_file, "_cell.length_b", "3.88", "4");
        expect_item(expected, structure_file, "_cell.length_c", "3.88", "4");
    });
}

EDIT_WITNESS(constraint_row, move_an_active_rule) {
    seed_constraints(project);
    Edit::constraint_enabled(project, *project.constraints[0], true)();
    edi::complete_relations(project);  // as a calculation does: a is 4 and no longer free
    check_recorded_edit(project, outputs,
                        Edit::constraint_row(project, *project.constraints[0], "moved", "wave = 1.625", {"lbco.cell.length_a"}),
                        {{0, Section::Relations}, {structure, Section::Cell}}, [&](SavedFiles& expected) {
        expect_change(expected, analysis_file, "\nprior \"width = 4\" true\n",
                      "\nmoved \"wave = 1.625\" true\n");
        // The new target takes its value. The old one keeps the value it had and is free again.
        expect_item(expected, experiment_file, "_instrument.setup_wavelength", "1.494", "1.625");
        expect_item(expected, structure_file, "_cell.length_a", "4", "4()");
    });
}

EDIT_OVERLOAD(erase_constraint, give_the_free_mark_back, Project&, std::size_t, std::vector<std::string>) {
    seed_constraints(project);
    Edit::constraint_enabled(project, *project.constraints[0], true)();
    edi::complete_relations(project);  // as a calculation does: a is 4 and no longer free
    check_recorded_edit(project, outputs, erase_constraint_give_the_free_mark_back(project, 0, {"lbco.cell.length_a"}),
                        {{0, Section::Relations}, {structure, Section::Cell}}, [&](SavedFiles& expected) {
        expect_change(expected, analysis_file, "\nprior \"width = 4\" true\n", "\n");
        expect_item(expected, structure_file, "_cell.length_a", "4", "4()");
    });
}

EDIT_OVERLOAD(erase_constraint, preserve_sibling_rule, Project&, std::size_t) {
    seed_constraints(project);
    check_recorded_edit(project, outputs, erase_constraint_preserve_sibling_rule(project, 0),
                        {{0, Section::Relations}}, [&](SavedFiles& expected) {
        expect_change(expected, analysis_file, "\nprior \"width = 4\" false\n", "\n");
    });
}

EDIT_OVERLOAD(erase, constraint_collection, edi::ItemVec<edi::ParameterConstraint>&, std::size_t) {
    seed_constraints(project);
    check_recorded_edit(project, outputs, erase_constraint_collection(project.constraints, 0),
                        {{0, Section::Relations}}, [&](SavedFiles& expected) {
        expect_change(expected, analysis_file, "\nprior \"width = 4\" false\n", "\n");
    });
}

EDIT_WITNESS(constraint_append, validated_inactive_row) {
    seed_constraints(project);
    const auto extra = constraint_row("extra", "wave = 1.625");
    check_recorded_edit(project, outputs, Edit::constraint_append(project, extra),
                        {{0, Section::Relations}}, [&](SavedFiles& expected) {
        expect_change(expected, analysis_file, "\nother \"wave = 1.5\" false\n",
                      "\nother \"wave = 1.5\" false\nextra \"wave = 1.625\" false\n");
    });
}

EDIT_OVERLOAD(append, constraint_collection, edi::ItemVec<edi::ParameterConstraint>&, const edi::ParameterConstraint&) {
    seed_constraints(project);
    const auto extra = constraint_row("extra", "wave = 1.625");
    check_recorded_edit(project, outputs, append_constraint_collection(project.constraints, extra),
                        {{0, Section::Relations}}, [&](SavedFiles& expected) {
        expect_change(expected, analysis_file, "\nother \"wave = 1.5\" false\n",
                      "\nother \"wave = 1.5\" false\nextra \"wave = 1.625\" false\n");
    });
}

EDIT_WITNESS(rename_extract_rule, rule_id) {
    auto scan = scan_project();
    seed_extract(scan);
    check_recorded_edit(scan, outputs, Edit::rename_extract_rule(*scan.sequential_fit.extract[0], "thermal"),
                        {{0, Section::Scan}}, [&](SavedFiles& expected) {
        expect_change(expected, analysis_file, "\ntemp diffrn.ambient_temperature ",
                      "\nthermal diffrn.ambient_temperature ");
    });
}

EDIT_WITNESS(extract_rule_target, third_field) {
    auto scan = scan_project();
    seed_extract(scan);
    check_recorded_edit(scan, outputs,
                        Edit::extract_rule_target(scan, *scan.sequential_fit.extract[0], "diffrn.ambient_magnetic_field"),
                        {{0, Section::Scan}}, [&](SavedFiles& expected) {
        expect_change(expected, analysis_file, "\ntemp diffrn.ambient_temperature ",
                      "\ntemp diffrn.ambient_magnetic_field ");
    });
}

EDIT_WITNESS(extract_rule_pattern, decimal_capture) {
    auto scan = scan_project();
    seed_extract(scan);
    check_recorded_edit(scan, outputs,
                        Edit::extract_rule_pattern(*scan.sequential_fit.extract[0], "T=([0-9.]+)"),
                        {{0, Section::Scan}}, [&](SavedFiles& expected) {
        expect_change(expected, analysis_file, "\"t=([0-9]+)\"", "\"T=([0-9.]+)\"");
    });
}

EDIT_WITNESS(append_extract_rule, optional_third_rule) {
    auto scan = scan_project();
    seed_extract(scan);
    const auto field = extract_row("field", "diffrn.ambient_magnetic_field", "h=([0-9]+)");
    check_recorded_edit(scan, outputs, Edit::append_extract_rule(scan, field),
                        {{0, Section::Scan}}, [&](SavedFiles& expected) {
        expect_change(expected, analysis_file, "\npress diffrn.ambient_pressure \"p=([0-9]+)\" false\n",
                      "\npress diffrn.ambient_pressure \"p=([0-9]+)\" false\n"
                      "field diffrn.ambient_magnetic_field \"h=([0-9]+)\" false\n");
    });
}

EDIT_WITNESS(erase_extract_rule, keep_pressure_rule) {
    auto scan = scan_project();
    seed_extract(scan);
    check_recorded_edit(scan, outputs, Edit::erase_extract_rule(scan, 0),
                        {{0, Section::Scan}}, [&](SavedFiles& expected) {
        expect_change(expected, analysis_file, "\ntemp diffrn.ambient_temperature \"t=([0-9]+)\" false\n", "\n");
    });
}

EDIT_WITNESS(standard_uncertainty_rule, alternate_iucr_rule) {
    check_recorded_edit(project, outputs, Edit::standard_uncertainty_rule(project, "iucr_19"),
                        {{0, Section::Settings}}, [&](SavedFiles& expected) {
        expect_item(expected, project_file, "_su_format.rule", "iucr_99", "iucr_19");
    });
}

EDIT_WITNESS(texture_axis_component, change_march_axis) {
    auto& texture = *project.experiment().preferred_orientation[0];
    check_recorded_edit(project, outputs, Edit::texture_axis_component(texture, &edi::PrefOrient::index_h, 1),
                        {{experiment, Section::Links}}, [&](SavedFiles& expected) {
        expect_change(expected, experiment_file, "\nlbco 0.8() 0 0 1 0.\n", "\nlbco 0.8() 1 0 1 0.\n");
    });
}

EDIT_WITNESS(rename_experiment, collected_block_name) {
    check_recorded_edit(project, outputs, Edit::rename_experiment(project, project.experiment(), "renamed-bank"),
                        {{experiment, Section::ExperimentName}}, [&](SavedFiles& expected) {
        expect_change(expected, experiment_file, "data_hrpt\n", "data_renamed-bank\n");
        auto moved = expected.extract(std::string(experiment_file));
        moved.key() = "experiments/renamed-bank.edi";
        expected.insert(std::move(moved));
    });
}

EDIT_WITNESS(rename_atom_site, change_label_without_changing_species) {
    check_recorded_edit(project, outputs,
                        Edit::rename_atom_site(project.structure(), *project.structure().atom_sites[2], "CoNew"),
                        {{structure, Section::Sites}}, [&](SavedFiles& expected) {
        expect_change(expected, structure_file, "\nCo Co 0.5 ", "\nCoNew Co 0.5 ");
    });
}

EDIT_WITNESS(site_type, replace_species) {
    check_recorded_edit(project, outputs,
                        Edit::site_type(project.structure(), *project.structure().atom_sites[2], "Ni"),
                        {{structure, Section::Sites}}, [&](SavedFiles& expected) {
        expect_change(expected, structure_file, "\nCo Co 0.5 ", "\nCo Ni 0.5 ");
    });
}

EDIT_WITNESS(duplicate_atom_site, duplicate_co_row) {
    check_recorded_edit(project, outputs,
                        Edit::duplicate_atom_site(project.structure(), *project.structure().atom_sites[2], "CoCopy"),
                        {{structure, Section::Sites}}, [&](SavedFiles& expected) {
        expect_change(expected, structure_file, "\nO O 0. 0.5 0.5 c 3 1. 0.5() Biso\n",
                      "\nO O 0. 0.5 0.5 c 3 1. 0.5() Biso\nCoCopy Co 0.5 0.5 0.5 b 1 1. 0.5() Biso\n");
    });
}

EDIT_OVERLOAD(append, site_collection, edi::ItemVec<edi::AtomSite>&, const edi::AtomSite&) {
    auto site = *project.structure().atom_sites[2];
    site.id = "CoCopy";
    check_recorded_edit(project, outputs, append_site_collection(project.structure().atom_sites, site),
                        {{structure, Section::Sites}}, [&](SavedFiles& expected) {
        expect_change(expected, structure_file, "\nO O 0. 0.5 0.5 c 3 1. 0.5() Biso\n",
                      "\nO O 0. 0.5 0.5 c 3 1. 0.5() Biso\nCoCopy Co 0.5 0.5 0.5 b 1 1. 0.5() Biso\n");
    });
}

EDIT_WITNESS(erase_atom_site, delete_middle_co_row) {
    check_recorded_edit(project, outputs, Edit::erase_atom_site(project.structure(), 2),
                        {{structure, Section::Sites}}, [&](SavedFiles& expected) {
        expect_change(expected, structure_file, "\nCo Co 0.5 0.5 0.5 b 1 1. 0.5() Biso\n", "\n");
    });
}

EDIT_OVERLOAD(erase, site_collection, edi::ItemVec<edi::AtomSite>&, std::size_t) {
    check_recorded_edit(project, outputs, erase_site_collection(project.structure().atom_sites, 2),
                        {{structure, Section::Sites}}, [&](SavedFiles& expected) {
        expect_change(expected, structure_file, "\nCo Co 0.5 0.5 0.5 b 1 1. 0.5() Biso\n", "\n");
    });
}

EDIT_WITNESS(rename_scattering_length, change_override_key) {
    check_recorded_edit(project, outputs, Edit::rename_scattering_length(project.structure(), "La", "Co"),
                        {{structure, Section::StructureSettings}}, [&](SavedFiles& expected) {
        expect_change(expected, structure_file, "\nLa 8.24\n", "\nCo 8.24\n");
    });
}

namespace {
Project another_fixture(std::string_view relative) {
    return edi::load_project((editable_project().parent_path().parent_path() / relative).string());
}

std::uint64_t identify_experiment(Project& project) {
    (void)edi::capture(project, edi::Footprint::loaded());
    return project.experiment().entity.value();
}
}  // namespace

EDIT_WITNESS(background_point_ids, ordered_line_labels) {
    check_recorded_edit(project, outputs, Edit::background_point_ids(project.experiment(), {"a", "b", "c", "d", "e"}),
                        {{experiment, Section::Background}}, [&](SavedFiles& expected) {
        expect_change(expected, experiment_file,
                      "\n1 10 169.0()\n2 30 164.1()\n3 50 166.91()\n4 110 175.27()\n5 165 174.56()\n",
                      "\na 10 169.0()\nb 30 164.1()\nc 50 166.91()\nd 110 175.27()\ne 165 174.56()\n");
    });
}

EDIT_OVERLOAD(background_id, polynomial_term, edi::PolynomialTerm&, std::string) {
    auto polynomial = another_fixture("fit_quality/uncertainty-single");
    auto& bank = polynomial.experiment();
    const auto entity = identify_experiment(polynomial);
    check_recorded_edit(polynomial, outputs, background_id_polynomial_term(*bank.background_terms[1], "slope"),
                        {{entity, Section::Background}, {0, Section::Relations}}, [&](SavedFiles& expected) {
        expect_change(expected, "experiments/bank.edi", "\n2 1 1()\n", "\nslope 1 1()\n");
        expect_change(expected, analysis_file, "bank.background.2.coef", "bank.background.slope.coef");
    });
}

EDIT_WITNESS(background_term_ids, polynomial_row_labels) {
    auto polynomial = another_fixture("fit_quality/uncertainty-single");
    const auto entity = identify_experiment(polynomial);
    check_recorded_edit(polynomial, outputs,
                        Edit::background_term_ids(polynomial.experiment(), {"constant", "slope", "curve"}),
                        {{entity, Section::Background}, {0, Section::Relations}}, [&](SavedFiles& expected) {
        expect_change(expected, "experiments/bank.edi", "\n1 0 4()\n2 1 1()\n3 2 3\n",
                      "\nconstant 0 4()\nslope 1 1()\ncurve 2 3\n");
        expect_change(expected, analysis_file, "bank.background.1.coef", "bank.background.constant.coef");
        expect_change(expected, analysis_file, "bank.background.2.coef", "bank.background.slope.coef");
        expect_change(expected, analysis_file, "bank.background.3.coef", "bank.background.curve.coef");
    });
}

EDIT_WITNESS(background_term_order, move_quadratic_to_fourth_order) {
    auto polynomial = another_fixture("fit_quality/uncertainty-single");
    auto& bank = polynomial.experiment();
    const auto entity = identify_experiment(polynomial);
    check_recorded_edit(polynomial, outputs, Edit::background_term_order(bank, *bank.background_terms[2], 4),
                        {{entity, Section::Background}}, [&](SavedFiles& expected) {
        expect_change(expected, "experiments/bank.edi", "\n3 2 3\n", "\n3 4 3\n");
    });
}

EDIT_WITNESS(append_background_term, next_polynomial_order) {
    auto polynomial = another_fixture("fit_quality/uncertainty-single");
    const auto entity = identify_experiment(polynomial);
    check_recorded_edit(polynomial, outputs, Edit::append_background_term(polynomial.experiment()),
                        {{entity, Section::Background}}, [&](SavedFiles& expected) {
        expect_change(expected, "experiments/bank.edi", "\n3 2 3\n", "\n3 2 3\n4 3 0\n");
    });
}

EDIT_OVERLOAD(erase, polynomial_term_collection, edi::ItemVec<edi::PolynomialTerm>&, std::size_t) {
    auto polynomial = another_fixture("fit_quality/uncertainty-single");
    polynomial.constraints.clear();
    polynomial.aliases.clear();
    const auto entity = identify_experiment(polynomial);
    check_recorded_edit(polynomial, outputs, erase_polynomial_term_collection(polynomial.experiment().background_terms, 1),
                        {{entity, Section::Background}}, [&](SavedFiles& expected) {
        expect_change(expected, "experiments/bank.edi", "\n2 1 1()\n", "\n");
    });
}

EDIT_WITNESS(background_origin, nonzero_polynomial_origin) {
    auto polynomial = another_fixture("fit_quality/uncertainty-single");
    const auto entity = identify_experiment(polynomial);
    check_recorded_edit(polynomial, outputs, Edit::background_origin(polynomial.experiment(), 40.625),
                        {{entity, Section::Background}}, [&](SavedFiles& expected) {
        expect_item(expected, "experiments/bank.edi", "_background.origin", "40", "40.625");
    });
}

EDIT_WITNESS(background_domain, chebyshev_upper_end) {
    auto chebyshev = another_fixture("loop_parameter_ids/chebyshev");
    const auto entity = identify_experiment(chebyshev);
    check_recorded_edit(chebyshev, outputs, Edit::background_domain(chebyshev.experiment(), true, 75.5),
                        {{entity, Section::Background}}, [&](SavedFiles& expected) {
        expect_item(expected, "experiments/bank.edi", "_background.x_max", "72", "75.5");
    });
}

EDIT_WITNESS(reflns_threshold_basis, explicit_amplitude_basis) {
    auto single = another_fixture("fitting_correctness/single_crystal");
    const auto entity = identify_experiment(single);
    single.experiment().reflns_threshold_basis = "intensity";
    check_recorded_edit(single, outputs, Edit::reflns_threshold_basis(single.experiment(), "amplitude"),
                        {{entity, Section::Reflections}}, [&](SavedFiles& expected) {
        expect_item(expected, "experiments/bank.edi", "_reflns.threshold_basis", "intensity", "amplitude");
    });
}

EDIT_WITNESS(reflns_absences, include_systematic_absences) {
    auto single = another_fixture("fitting_correctness/single_crystal");
    const auto entity = identify_experiment(single);
    single.experiment().reflns_absences = "exclude";
    check_recorded_edit(single, outputs, Edit::reflns_absences(single.experiment(), "include"),
                        {{entity, Section::Reflections}}, [&](SavedFiles& expected) {
        expect_item(expected, "experiments/bank.edi", "_reflns.absences", "exclude", "include");
    });
}

EDIT_WITNESS(data_range, change_simulation_grid) {
    auto& bank = project.experiment();
    bank.calculation_only = true;
    bank.data.emplace().two_theta = std::vector<double>{10.0, 11.0, 12.0};
    check_recorded_edit(project, outputs, Edit::data_range(bank, 20.0, 22.0, 1.0),
                        {{experiment, Section::Data}}, [&](SavedFiles& expected) {
        expect_item(expected, experiment_file, "_data_range.two_theta_min", "10", "20");
        expect_item(expected, experiment_file, "_data_range.two_theta_max", "12", "22");
    });
}

EDIT_WITNESS(background_estimate_mode, manual_clears_auto_record) {
    auto& bank = project.experiment();
    bank.background_estimate_mode = "auto";
    check_recorded_edit(project, outputs, Edit::background_estimate_mode(bank, "manual"),
                        {{experiment, Section::Background}}, [&](SavedFiles& expected) {
        expect_item(expected, experiment_file, "_background_estimate.mode", "auto", "manual");
        expect_removed_item(expected, experiment_file, "_background_estimate.points_digest");
    });
}

EDIT_WITNESS(mosaic_distribution, lorentzian_distribution) {
    auto single = another_fixture("fitting_correctness/single_crystal");
    const auto entity = identify_experiment(single);
    auto& bank = single.experiment();
    bank.extinction.type = "becker-coppens-type-1";
    bank.extinction.mosaic_distribution = "gaussian";
    check_recorded_edit(single, outputs, Edit::mosaic_distribution(bank, "lorentzian"),
                        {{entity, Section::Extinction}}, [&](SavedFiles& expected) {
        expect_item(expected, "experiments/bank.edi", "_extinction.mosaic_distribution", "gaussian", "lorentzian");
    });
}

EDIT_WITNESS(reflns_merge, retain_signed_indices) {
    auto single = another_fixture("fitting_correctness/admission_project");
    const auto entity = identify_experiment(single);
    check_recorded_edit(single, outputs, Edit::reflns_merge(single.experiment(), "none"),
                        {{entity, Section::Reflections}}, [&](SavedFiles& expected) {
        expect_item(expected, "experiments/bank.edi", "_reflns.merge", "laue_class", "none");
    });
}

EDIT_WITNESS(excluded_region_axis, select_reciprocal_axis) {
    auto single = another_fixture("fitting_correctness/admission_project");
    const auto entity = identify_experiment(single);
    check_recorded_edit(single, outputs, Edit::excluded_region_axis(single.experiment(), 0, "sin_theta_over_lambda"),
                        {{entity, Section::Exclusions}}, [&](SavedFiles& expected) {
        expect_change(expected, "experiments/bank.edi", "\n1 1.6 1.61 d_spacing\n",
                      "\n1 1.6 1.61 sin_theta_over_lambda\n");
    });
}

EDIT_OVERLOAD(append_excluded_region, reciprocal_axis_interval, edi::ExperimentBase&, double, double, const std::string&) {
    auto single = another_fixture("fitting_correctness/admission_project");
    const auto entity = identify_experiment(single);
    check_recorded_edit(single, outputs,
                        append_excluded_region_reciprocal_axis_interval(single.experiment(), 0.125, 0.25, "sin_theta_over_lambda"),
                        {{entity, Section::Exclusions}}, [&](SavedFiles& expected) {
        expect_change(expected, "experiments/bank.edi", "\n1 1.6 1.61 d_spacing\n",
                      "\n1 1.6 1.61 d_spacing\n2 0.125 0.25 sin_theta_over_lambda\n");
    });
}

namespace {
void expect_no_excluded_reflections(SavedFiles& expected) {
    expect_change(expected, "experiments/bank.edi",
                  "loop_\n_excluded_reflection.id\n_excluded_reflection.index_h\n"
                  "_excluded_reflection.index_k\n_excluded_reflection.index_l\n1 4 0 0\n\n", "");
}
}  // namespace

EDIT_WITNESS(toggle_excluded_reflection, remove_equivalent_opposite_index) {
    auto single = another_fixture("fitting_correctness/admission_project");
    const auto entity = identify_experiment(single);
    // Opposite indices are members of the same Laue class in the fixture's I 2 2 2 setting.
    check_recorded_edit(single, outputs, Edit::toggle_excluded_reflection(single, single.experiment(), -4, 0, 0),
                        {{entity, Section::Exclusions}}, expect_no_excluded_reflections);
}

EDIT_WITNESS(erase_excluded_reflection, remove_saved_index) {
    auto single = another_fixture("fitting_correctness/admission_project");
    const auto entity = identify_experiment(single);
    check_recorded_edit(single, outputs, Edit::erase_excluded_reflection(single.experiment(), 0),
                        {{entity, Section::Exclusions}}, expect_no_excluded_reflections);
}

EDIT_WITNESS(absorption, drop_cylinder_correction) {
    check_recorded_edit(project, outputs, Edit::absorption(project.experiment(), "none"),
                        {{experiment, Section::Absorption}}, [&](SavedFiles& expected) {
        expect_item(expected, experiment_file, "_absorption.type", "cylinder-hewat", "none");
        expect_change(expected, experiment_file, "_absorption.mu_r 0.\n", "");
    });
}

EDIT_WITNESS(surface_roughness, choose_suortti_and_redo_the_pattern) {
    // The correction is for a flat specimen, so the cylinder absorption of the fixture goes first.
    auto& bank = project.experiment();
    edi::select_absorption(bank, "none");
    // Neutron data take no roughness model, so the edit does nothing to the fixture as it is.
    const auto neutron = save_bytes(project, outputs / "neutron");
    CHECK_THROWS_WITH_MESSAGE(Edit::surface_roughness(bank, "suortti")(), doctest::Contains("X-ray"),
                              "A roughness model is refused for a neutron experiment");
    check_bytes(save_bytes(project, outputs / "refused"), neutron, "A refused model changes nothing in the project");
    // The same bank measured with X-rays takes it.
    bank.experiment_type.radiation_probe = edi::RadiationProbeEnum::XRAY;
    check_recorded_edit(project, outputs, Edit::surface_roughness(bank, "suortti"),
                        {{experiment, Section::SurfaceRoughness}}, [&](SavedFiles& expected) {
        expect_change(expected, experiment_file, "_absorption.type none\n",
                      "_absorption.type none\n\n_surface_roughness.type suortti\n"
                      "_surface_roughness.suortti_a 0\n_surface_roughness.suortti_b 0\n");
        // An older program would leave the correction out, so the file asks for a newer one.
        expect_item(expected, experiment_file, "_edi.schema_version", "6", "7");
    });
    // The pattern was calculated without the correction; the structure's geometry never reads it.
    edi::mark_calculation_current(project, {true}, {true});
    REQUIRE_MESSAGE((bank.computed_current() && project.structure().geometry_current()),
                    "The pattern and the geometry are current before the edit");
    const auto before = edi::capture(project, edi::Footprint::experiment(bank));
    Edit::surface_roughness(bank, "suortti")();
    CHECK_MESSAGE(!bank.computed_current(), "Choosing a roughness model makes the pattern out of date");
    CHECK_MESSAGE(project.structure().geometry_current(),
                  "Choosing a roughness model leaves the structure's geometry current");
    const auto changes = edi::changed_slots(before, edi::capture(project, edi::Footprint::experiment(bank)));
    const auto folder = edi::link_folder(project);
    for (const auto side : {edi::Side::Before, edi::Side::After}) {
        edi::mark_calculation_current(project, {true}, {true});
        Edit::restore_step(project, changes, side, folder)();
        CHECK_MESSAGE(!bank.computed_current(), "Undo and Redo of the model make the pattern out of date");
        CHECK_MESSAGE(project.structure().geometry_current(),
                      "Undo and Redo of the model leave the structure's geometry current");
    }
}

EDIT_WITNESS(extinction, drop_extinction_correction) {
    auto single = another_fixture("fitting_correctness/single_crystal");
    const auto entity = identify_experiment(single);
    auto& bank = single.experiment();
    bank.extinction.type = "larson-isotropic";
    check_recorded_edit(single, outputs, Edit::extinction(bank, "none"),
                        {{entity, Section::Extinction}}, [&](SavedFiles& expected) {
        expect_item(expected, "experiments/bank.edi", "_extinction.type", "larson-isotropic", "none");
        expect_removed_item(expected, "experiments/bank.edi", "_extinction.coefficient");
    });
}

namespace {
void check_unrecorded_change(Project& project, const fs::path& out, Edit operation,
                             const SavedFiles& expected, const std::set<SlotKey>& expected_changes) {
    const auto prior = save_bytes(project, out / "before-unrecorded");
    REQUIRE_MESSAGE(prior != expected, "The unrecorded operation must have an observable forward effect");
    const auto entire_before = edi::capture(project, edi::Footprint::loaded());
    CHECK_MESSAGE(operation.footprint().empty(), "The operation declares no additional recorded step");
    operation();
    const auto entire = edi::changed_slots(entire_before, edi::capture(project, edi::Footprint::loaded()));
    CHECK_MESSAGE(slot_keys(entire) == expected_changes, "The operation changes only the independently named sections");
    check_bytes(save_bytes(project, out / "after-unrecorded"), expected,
                "The operation must produce the independently authored bytes");
}
}  // namespace

EDIT_WITNESS(restore_extract_rules, restore_two_rules_after_external_removal) {
    auto scan = scan_project();
    seed_extract(scan);
    const auto expected = save_bytes(scan, outputs / "initial");
    auto temperature = extract_row("temp", "diffrn.ambient_temperature", "t=([0-9]+)");
    auto pressure = extract_row("press", "diffrn.ambient_pressure", "p=([0-9]+)");
    scan.sequential_fit.extract.clear();
    check_unrecorded_change(scan, outputs, Edit::restore_extract_rules(scan, {temperature, pressure}),
                  expected, {{0, Section::Scan}});
}

EDIT_WITNESS(restore_background, restore_polynomial_origin) {
    auto& bank = project.experiment();
    bank.background_origin = 70;
    bank.background_type = "polynomial";
    bank.background.clear();
    const auto expected = save_bytes(project, outputs / "initial");
    edi::BackgroundState initial;
    initial.type = "polynomial";
    initial.origin = 70;
    bank.background_origin = 85;
    check_unrecorded_change(project, outputs, Edit::restore_background(bank, std::move(initial)),
                  expected, {{experiment, Section::Background}});
}

EDIT_WITNESS(restore_relations, restore_inactive_alias_and_constraint_rows) {
    seed_constraints(project);
    const auto expected = save_bytes(project, outputs / "initial");
    edi::RelationsUndo initial;
    initial.aliases = {alias_row("width", "lbco.cell.length_a"),
                       alias_row("wave", "hrpt.instrument.setup_wavelength")};
    initial.constraints = {constraint_row("prior", "width = 4"), constraint_row("other", "wave = 1.5")};
    project.constraints.clear();
    project.aliases.clear();
    check_unrecorded_change(project, outputs, Edit::restore_relations(project, std::move(initial)),
                  expected, {{0, Section::Relations}});
}

EDIT_WITNESS(background_type, clear_line_rows_for_origin) {
    auto& bank = project.experiment();
    auto project_after = edi::load_project(fixture.path().string());
    auto& expected_bank = project_after.experiment();
    expected_bank.background.clear();
    expected_bank.background_type = "polynomial";
    // The committed measured endpoints are 10 and 164.85 degrees.
    expected_bank.background_origin = 87.425;
    const auto written = save_bytes(project_after, outputs / "independent");
    check_recorded_edit(project, outputs, Edit::background_type(bank, "polynomial"),
                        {{experiment, Section::Background}}, [&](SavedFiles& expected) { expected = written; });
}

namespace {
edi::Structure independent_second_phase(const Project& project) {
    auto phase = project.structure();
    phase.name = "second_phase";
    phase.entity.renew();
    return phase;
}
void link_second_phase(Project& project) {
    project.structures.push_back(independent_second_phase(project));
    auto link = *project.experiment().linked_structures.front();
    link.structure_id = "second_phase";
    project.experiment().linked_structures.push_back(link);
}
}  // namespace

EDIT_WITNESS(wyckoff_letter, declare_second_cubic_site_letter) {
    auto& site = *project.structure().atom_sites[0];
    check_recorded_edit(project, outputs, Edit::wyckoff_letter(project.structure(), site, "b"),
                        {{structure, Section::Sites}}, [&](SavedFiles& expected) {
        expect_change(expected, structure_file, "\nLa La 0. 0. 0. a 1 0.5 0.5() Biso\n",
                      "\nLa La 0. 0. 0. b 1 0.5 0.5() Biso\n");
    });
}

EDIT_WITNESS(restore_experiment_controls, restore_two_exclusion_rows) {
    auto& bank = project.experiment();
    const auto expected = save_bytes(project, outputs / "initial");
    edi::ExperimentControlsUndo initial;
    initial.experiment = &bank;
    initial.regions = std::vector<edi::ExcludedRegion>{*bank.excluded_regions[0], *bank.excluded_regions[1]};
    bank.excluded_regions.erase_at(0);
    check_unrecorded_change(project, outputs, Edit::restore_experiment_controls(project, std::move(initial)),
                  expected, {{experiment, Section::Exclusions}});
}

EDIT_WITNESS(restore_structures, restore_structure_and_phase_rows) {
    const auto expected = save_bytes(project, outputs / "initial");
    // Save the independent original rows before severing the associate structures.
    auto before = edi::capture_structures(project);
    project.experiment().linked_structures.clear();
    project.experiment().preferred_orientation.clear();
    // Alter a site as well as the phase rows.
    project.structure().atom_sites.erase_at(0);
    check_unrecorded_change(project, outputs, Edit::restore_structures(project, std::move(before)),
                  expected, {{structure, Section::Sites}, {experiment, Section::Links}});
}

EDIT_WITNESS(solo_link, disable_other_phase) {
    link_second_phase(project);
    auto& bank = project.experiment();
    auto oracle = edi::load_project(fixture.path().string());
    link_second_phase(oracle);
    oracle.experiment().linked_structures[1]->enabled = false;
    const auto bytes = save_bytes(oracle, outputs / "independent");
    check_recorded_edit(project, outputs, Edit::solo_link(bank, bank.linked_structures[0].get()),
                        {{experiment, Section::Links}}, [&](SavedFiles& expected) { expected = bytes; });
}

EDIT_OVERLOAD(append, texture_collection, edi::ItemVec<edi::PrefOrient>&, const edi::PrefOrient&) {
    link_second_phase(project);
    auto& bank = project.experiment();
    auto row = *bank.preferred_orientation.front();
    row.structure_id = "second_phase";
    check_recorded_edit(project, outputs, append_texture_collection(bank.preferred_orientation, row),
                        {{experiment, Section::Links}}, [&](SavedFiles& expected) {
        expect_change(expected, experiment_file, "\nlbco 0.8() 0 0 1 0.\n",
                      "\nlbco 0.8() 0 0 1 0.\nsecond_phase 0.8() 0 0 1 0.\n");
    });
}

EDIT_OVERLOAD(erase, texture_collection, edi::ItemVec<edi::PrefOrient>&, std::size_t) {
    link_second_phase(project);
    auto& bank = project.experiment();
    auto row = *bank.preferred_orientation.front();
    row.structure_id = "second_phase";
    bank.preferred_orientation.push_back(row);
    check_recorded_edit(project, outputs, erase_texture_collection(bank.preferred_orientation, 0),
                        {{experiment, Section::Links}}, [&](SavedFiles& expected) {
        expect_change(expected, experiment_file, "\nlbco 0.8() 0 0 1 0.\n", "\n");
    });
}

EDIT_WITNESS(texture_structure, retarget_preferred_orientation) {
    link_second_phase(project);
    auto& row = *project.experiment().preferred_orientation[0];
    check_recorded_edit(project, outputs, Edit::texture_structure(row, "second_phase"),
                        {{experiment, Section::Links}}, [&](SavedFiles& expected) {
        expect_change(expected, experiment_file, "\nlbco 0.8() 0 0 1 0.\n", "\nsecond_phase 0.8() 0 0 1 0.\n");
    });
}

EDIT_WITNESS(peak_profile, discard_fcj_slots_on_symmetric_profile) {
    // A three-point simulation carries the asymmetric slots through the saved file and history.
    auto& bank = project.experiment();
    bank.calculation_only = true;
    edi::PdDataBase window;
    window.two_theta = std::vector<double>{25, 25.25, 25.5};
    bank.data = std::move(window);
    bank.peak.type = "cwl_tch_pseudo_voigt_fcj";
    bank.peak.asym_fcj_1.emplace(0.08);
    bank.peak.asym_fcj_1->spec = &edi::spec::peak_asym_fcj_1;
    bank.peak.asym_fcj_2.emplace(0.12);
    bank.peak.asym_fcj_2->spec = &edi::spec::peak_asym_fcj_2;

    auto oracle = project;
    auto& peak = oracle.experiment().peak;
    peak.type = "cwl_tch_pseudo_voigt";
    peak.asym_fcj_1.reset();
    peak.asym_fcj_2.reset();
    peak.broad_lorentz_z.emplace(0.0);
    peak.broad_lorentz_z->spec = &edi::spec::peak_broad_lorentz_z;
    const auto bytes = save_bytes(oracle, outputs / "authored");
    check_recorded_edit(project, outputs, Edit::peak_profile(bank, "cwl_tch_pseudo_voigt"),
                        {{experiment, Section::Peak}}, [&](SavedFiles& expected) { expected = bytes; });
}

EDIT_WITNESS(assistant_result, adopt_isolated_parameters) {
    auto fitted = std::make_shared<Project>(project);
    fitted->experiment().instrument.setup_wavelength->value = 1.5;
    auto expected = save_bytes(project, outputs / "initial");
    expect_item(expected, experiment_file, "_instrument.setup_wavelength", "1.494", "1.5");
    check_unrecorded_change(project, outputs, Edit::assistant_result(project, fitted),
                            expected, {{experiment, Section::Instrument}});
}

EDIT_WITNESS(undo_fit, restore_saved_parameter_start) {
    const auto expected = save_bytes(project, outputs / "initial");
    auto& wavelength = *project.experiment().instrument.setup_wavelength;
    wavelength.value = 1.5;
    wavelength.start_value = 1.494;
    check_unrecorded_change(project, outputs, Edit::undo_fit(project),
                            expected, {{experiment, Section::Instrument}});
}

EDIT_WITNESS(undo_fit_to, restore_accepted_trial_values) {
    auto accepted = std::make_shared<Project>(project);
    auto& wavelength = *project.experiment().instrument.setup_wavelength;
    auto expected = save_bytes(project, outputs / "initial");
    wavelength.value = 1.5;
    wavelength.start_value = 1.51;
    check_unrecorded_change(project, outputs, Edit::undo_fit_to(project, nullptr, accepted),
                            expected, {{experiment, Section::Instrument}});
}

namespace {
SavedFiles expect_shown_wavelength(Project& project, const fs::path& out) {
    auto expected = save_bytes(project, out / "unshown");
    expect_item(expected, experiment_file, "_instrument.setup_wavelength", "1.494", "1.5");
    return expected;
}
}  // namespace

EDIT_WITNESS(scan_view, show_selected_dataset_parameters) {
    auto& bank = project.experiment();
    const auto expected = expect_shown_wavelength(project, outputs);
    check_unrecorded_change(project, outputs,
                            Edit::scan_view(project, bank, {.each = {{"hrpt.instrument.setup_wavelength", 1.5, {}, {}}}},
                                            *bank.data),
                            expected, {{experiment, Section::Instrument}});
}

EDIT_WITNESS(fitted_view, show_fit_of_dataset_through_undo_and_redo) {
    const auto initial = save_bytes(project, outputs / "initial");
    auto given = *project.experiment().data;
    auto measured = *given.intensity_meas;
    auto uncertainty = *given.intensity_meas_su;
    measured.front() = 4321.0;
    uncertainty.front() = 9.5;
    given.intensity_meas = measured;
    given.intensity_meas_su = uncertainty;
    const auto fit_ended = [](Project& held) {
        held.experiment().instrument.setup_wavelength->value = 1.5;
        held.fit_result.result_kind = "deterministic";
        held.fit_result.success = true;
        held.fit_result.scope = "single";
        held.fit_result.exit_reason = "done";
        held.fit_result.message = "done (T005.xye)";
        held.fit_result.iterations = 7;
    };

    // The bytes to reach: the dataset's rows before and after its fit, and nothing else of the scan's template.
    auto oracle = project;
    oracle.experiment().data = given;
    const auto unfitted_bytes = save_bytes(oracle, outputs / "unfitted");
    auto rows = initial;
    expect_change(rows, experiment_file, "\n10 1 167 12.6\n", "\n10 1 4321 9.5\n");
    check_bytes(unfitted_bytes, rows, "The authored dataset differs from the template's in its first point only");
    fit_ended(oracle);
    const auto fitted_bytes = save_bytes(oracle, outputs / "fitted");

    // The template holds the fit over its own data, and a title the shown project does not have.
    auto scan_template = std::make_shared<Project>(project);
    fit_ended(*scan_template);
    scan_template->metadata.name = "scan-template";
    const auto template_before = edi::capture(*scan_template, edi::Footprint::loaded());

    // The fit is the step to undo and another setting the step to redo.
    edi::History history;
    const auto record = [&](const edi::Footprint& parts, const std::function<void()>& change) {
        const auto before = edi::capture(project, parts);
        change();
        edi::History::Step step;
        step.changes = edi::changed_slots(before, edi::capture(project, parts));
        step.folder = edi::link_folder(project);
        return history.commit(std::move(step));
    };
    const auto move = [&](edi::Side side) {
        const auto* step = side == edi::Side::Before ? history.next_undo() : history.next_redo();
        REQUIRE_MESSAGE(step != nullptr, "The history must hold the step to put back");
        const auto id = step->id;
        Edit::restore_step(project, step->changes, side, step->folder)();
        if (side == edi::Side::Before) history.undone(id);
        else history.redone(id);
        return id;
    };
    const auto fit = record(edi::Footprint::document(), [&] { fit_ended(project); });
    const auto setting = record(edi::Footprint::document(), [&] { Edit::max_iterations(project, 67)(); });
    REQUIRE_MESSAGE((fit != 0 && setting != 0 && move(edi::Side::Before) == setting),
                    "The fit and the setting are steps of their own");
    const auto revision = history.revision();

    // An earlier run's row is shown, of a fit that ended not physical.
    const auto show_earlier_row = [&] {
        project.experiment().instrument.setup_wavelength->value = 1.47;
        project.fit_result = {};
        project.experiment().data = *scan_template->experiment().data;
        project.fitted_dataset.clear();
        project.shown_dataset = true;
        project.shown_not_physical = true;
    };
    const auto check_shown = [&] {
        CHECK_MESSAGE(project.fitted_dataset == "T005.xye", "The shown fit is of the named dataset");
        CHECK_MESSAGE((!project.shown_dataset && !project.shown_not_physical),
                      "No word of the earlier run's row stays with the fit's values");
        CHECK_MESSAGE(!project.experiment().calculation_only, "The experiment shows measured data");
        CHECK_MESSAGE((*project.experiment().data->intensity_meas == measured &&
                       *project.experiment().data->intensity_meas_su == uncertainty),
                      "The experiment shows the given data and not the template's");
    };
    const auto view = [&] {  // no start is typed here, so the number says nothing
        return Edit::fitted_view(project, project.experiment(), scan_template, given, "T005.xye", 0);
    };

    show_earlier_row();
    check_unrecorded_change(project, outputs, view(), fitted_bytes,
                            {{experiment, Section::Instrument}, {experiment, Section::Data}, {0, Section::FitRecord}});
    check_shown();
    CHECK_MESSAGE(edi::changed_slots(template_before, edi::capture(*scan_template, edi::Footprint::loaded())).empty(),
                  "Showing the fit must leave the scan's template as it was");

    // ADR-0149: a step belongs to the template and holds nothing of the shown dataset, so the view is none.
    show_earlier_row();
    project.experiment().calculation_only = true;
    auto again = view();
    CHECK_MESSAGE(record(again.footprint(), [&] { again(); }) == 0, "Showing a dataset adds no step");
    check_shown();
    CHECK_MESSAGE((history.revision() == revision && history.undo_steps().size() == 1 &&
                   history.next_undo()->id == fit && history.redo_steps().size() == 1 &&
                   history.next_redo()->id == setting),
                  "Showing a dataset keeps the revision, the step to undo and the step to redo");

    REQUIRE_MESSAGE(move(edi::Side::Before) == fit, "Undo takes back the fit and not the view");
    check_bytes(save_bytes(project, outputs / "undo"), unfitted_bytes,
                "Undo of the fit puts back the values before it over the shown dataset");
    REQUIRE_MESSAGE(move(edi::Side::After) == fit, "Redo makes the fit again");
    show_earlier_row();
    view()();
    check_shown();
    check_bytes(save_bytes(project, outputs / "redo"), fitted_bytes,
                "After Redo the dataset is shown with its fit's result again");
    CHECK_MESSAGE((history.revision() == revision && history.next_redo() && history.next_redo()->id == setting),
                  "Undo and Redo of the fit reach the same revision and keep the later step");
}

// A second case of the same factory: the contract counts one EDIT_WITNESS for each declared overload.
TEST_CASE_FIXTURE(EditWitness, "Edit factories fitted_view/put_only_starts_typed_after_the_fit_over_it") {
    struct Case {
        const char* name;
        double fitted, uncertainty;
    };
    const Case wavelength{"hrpt.instrument.setup_wavelength", 1.5, 0.02};
    const Case offset{"hrpt.instrument.calib_twotheta_offset", 0.7, 0.03};
    const Case width{"hrpt.instrument_profile.broad_gauss_w", 0.25, 0.04};

    const auto parameter_of = [](Project& of, const Case& one) {
        for (const auto& slot : edi::named_slots(of))
            if (slot.unique_name == one.name) return slot.parameter;
        FAIL("The project must have the parameter " << std::string(one.name));
        return static_cast<edi::Parameter*>(nullptr);
    };
    auto scan_template = std::make_shared<Project>(project);
    for (const auto& one : {wavelength, offset, width}) {
        auto& parameter = *parameter_of(*scan_template, one);
        parameter.value = one.fitted;
        parameter.uncertainty = one.uncertainty;
    }

    const auto type = [&](const Case& one, const char* dataset, double value) {
        edi::ParametricFitStart start;
        start.point = dataset;
        start.parameter_unique_name = one.name;
        start.value = value;
        const auto number = start.serial;
        project.sequential_fit.starts.push_back(std::move(start));
        return number;
    };
    const auto before_the_fit = type(wavelength, "T005.xye", 1.46);
    const auto the_fit = edi::next_fit_start_serial();
    const auto after_the_fit = type(offset, "T005.xye", 0.9);
    const auto of_another = type(width, "T006.xye", 0.5);
    REQUIRE_MESSAGE((before_the_fit < the_fit && the_fit < after_the_fit && after_the_fit < of_another),
                    "The starts and the fit are numbered in the order they came");

    const auto show = [&](std::uint64_t last) {
        Edit::fitted_view(project, project.experiment(), scan_template, *scan_template->experiment().data, "T005.xye",
                          last)();
    };
    const auto shows = [&](const Case& one, double value, crysta::Uncertainty uncertainty) {
        const auto& parameter = *parameter_of(project, one);
        return parameter.value.get() == value && parameter.uncertainty == uncertainty;
    };
    const auto has_fit = [&](const Case& one) {
        return shows(one, one.fitted, crysta::Uncertainty::known(one.uncertainty));
    };
    const auto has_start = [&](const Case& one, double typed) {
        return shows(one, typed, crysta::Uncertainty::none());
    };

    show(the_fit);
    CHECK_MESSAGE(has_fit(wavelength), "A start typed before the fit leaves the fit's value and uncertainty");
    CHECK_MESSAGE(has_start(offset, 0.9), "A start typed after the fit is shown, without an uncertainty");
    CHECK_MESSAGE(has_fit(width), "A start typed for another dataset leaves the fit's value and uncertainty");
    CHECK_MESSAGE(project.sequential_fit.starts.size() == 3, "Showing the fit takes no start away");

    show(after_the_fit);
    CHECK_MESSAGE(has_fit(offset), "A start with the fit's own number is not later than the fit");
    show(0);
    CHECK_MESSAGE((has_start(wavelength, 1.46) && has_start(offset, 0.9) && has_fit(width)),
                  "Without an earlier number every start of the dataset is shown, and none of another");
}

EDIT_WITNESS(series_view, show_joint_dataset_parameters) {
    auto& bank = project.experiment();
    const auto expected = expect_shown_wavelength(project, outputs);
    check_unrecorded_change(project, outputs,
                            Edit::series_view(
                                project, {.each = {{"hrpt.instrument.setup_wavelength", 1.5, {}, {}}}}, {*bank.data}),
                            expected, {{experiment, Section::Instrument}});
}

EDIT_WITNESS(background_point, prepare_then_insert_one_anchor) {
    auto& bank = project.experiment();
    bank.background.back()->position = 164.5;
    const edi::BackgroundPointInput input{edi::BackgroundPointInput::Action::Add, "extra", 25, 155, false};
    const auto prepared = edi::prepare_background_point(project, bank, input, 10, 100, 4000, 10, true);
    check_recorded_edit(project, outputs, Edit::background_point(project, prepared),
                        {{experiment, Section::Background}}, [&](SavedFiles& expected) {
        expect_change(expected, experiment_file, "\n1 10 169.0()\n2 30 164.1()\n",
                      "\n1 10 169.0()\nextra 25 155\n2 30 164.1()\n");
    });
}

EDIT_WITNESS(background_estimate, apply_independently_specified_anchors) {
    auto& bank = project.experiment();
    edi::BackgroundEstimate estimate;
    auto first = *bank.background[0];
    auto last = *bank.background[4];
    first.intensity.value = 140.0;
    last.intensity.value = 150.0;
    estimate.points = {first, last};
    check_recorded_edit(project, outputs, Edit::background_estimate(bank, std::move(estimate), {}),
                        {{experiment, Section::Background}}, [&](SavedFiles& expected) {
        expect_change(expected, experiment_file,
                      "\n1 10 169.0()\n2 30 164.1()\n3 50 166.91()\n4 110 175.27()\n5 165 174.56()\n",
                      "\n1 10 140()\n5 165 150()\n");
    });
}

EDIT_WITNESS(scattering_source, choose_independent_neutron_table) {
    auto& bank = project.experiment();
    bank.neutron_scattering_length = "sears1992";
    check_recorded_edit(project, outputs,
                        Edit::scattering_source(bank, edi::ScatteringSourceItem::NEUTRON_SCATTERING_LENGTH,
                                                "rauch2003ext"),
                        {{experiment, Section::ExperimentSettings}}, [&](SavedFiles& expected) {
        expect_item(expected, experiment_file, "_scattering_source.neutron_scattering_length",
                    "sears1992", "rauch2003ext");
    });
}

EDIT_WITNESS(structure_name, rename_block_and_its_references) {
    check_recorded_edit(project, outputs, Edit::structure_name(project.structure(), "relabelled"),
                        {{structure, Section::StructureName}, {experiment, Section::Links}}, [&](SavedFiles& expected) {
        auto body = expected.extract(std::string(structure_file));
        REQUIRE_MESSAGE(!body.empty(), "The starting project contains the independently named structure block");
        body.key() = "structures/relabelled.edi";
        expected.insert(std::move(body));
        expect_change(expected, "structures/relabelled.edi", "data_lbco\n", "data_relabelled\n");
        expect_change(expected, experiment_file, "\nlbco 10.0()", "\nrelabelled 10.0()");
        expect_change(expected, experiment_file, "\nlbco 0.8()", "\nrelabelled 0.8()");
    });
}

namespace {
void insert_sections(std::set<SlotKey>& changes, std::uint64_t entity, edi::Sections sections) {
    for (unsigned index = 0; index < static_cast<unsigned>(Section::Count); ++index) {
        const auto section = static_cast<Section>(index);
        if (sections.has(section)) changes.emplace(entity, section);
    }
}

}  // namespace

EDIT_WITNESS(add_structure, insert_independently_named_phase) {
    const auto phase = independent_second_phase(project);
    std::set<SlotKey> sections{{0, Section::Order}};
    insert_sections(sections, phase.entity.value(), edi::kStructureSections);
    check_recorded_edit(project, outputs, Edit::add_structure(project, phase),
                        sections, [&](SavedFiles& expected) {
        expected.emplace("structures/second_phase.edi", expected.at(std::string(structure_file)));
        expect_change(expected, "structures/second_phase.edi", "data_lbco\n", "data_second_phase\n");
    });
}

EDIT_OVERLOAD(erase, unlinked_structure_collection, edi::ItemVec<edi::Structure>&, std::size_t) {
    auto phase = independent_second_phase(project);
    project.structures.push_back(phase);
    std::set<SlotKey> sections{{0, Section::Order}};
    insert_sections(sections, phase.entity.value(), edi::kStructureSections);
    check_recorded_edit(project, outputs, erase_unlinked_structure_collection(project.structures, 1),
                        sections, [&](SavedFiles& expected) {
        REQUIRE_MESSAGE(expected.erase("structures/second_phase.edi") == 1,
                        "The named unlinked phase has its own saved block");
    });
}

EDIT_WITNESS(remove_structure, remove_its_link_and_texture) {
    const auto expected = save_bytes(project, outputs / "initial");
    auto phase = independent_second_phase(project);
    project.structures.push_back(phase);
    auto& bank = project.experiment();
    auto link = *bank.linked_structures.front();
    link.structure_id = "second_phase";
    bank.linked_structures.push_back(link);
    auto texture = *bank.preferred_orientation.front();
    texture.structure_id = "second_phase";
    bank.preferred_orientation.push_back(texture);
    std::set<SlotKey> sections{{0, Section::Order}, {experiment, Section::Links}};
    insert_sections(sections, phase.entity.value(), edi::kStructureSections);
    check_recorded_edit(project, outputs, Edit::remove_structure(project, 1),
                        sections, [&](SavedFiles& bytes) { bytes = expected; });
}

namespace {
edi::BraggPdExperiment independent_simulation(const Project& project) {
    auto bank = *project.experiments.front();
    bank.name = "simulation";
    bank.entity.renew();
    bank.calculation_only = true;
    edi::PdDataBase data;
    data.two_theta = std::vector<double>{20, 20.25, 20.5, 20.75};
    bank.data = std::move(data);
    return bank;
}

SavedFiles expect_simulation(Project oracle, const edi::BraggPdExperiment& bank, const fs::path& out) {
    oracle.experiments.push_back(bank);
    return save_bytes(oracle, out);
}

std::set<SlotKey> addition_sections(const edi::BraggPdExperiment& bank) {
    std::set<SlotKey> sections{{0, Section::Order}};
    insert_sections(sections, bank.entity.value(), edi::kExperimentSections | edi::Sections{Section::Data});
    return sections;
}
}  // namespace

EDIT_WITNESS(create_experiment, insert_simulation_bank) {
    const auto bank = independent_simulation(project);
    const auto bytes = expect_simulation(project, bank, outputs / "authored");
    check_recorded_edit(project, outputs, Edit::create_experiment(project, bank),
                        addition_sections(bank), [&](SavedFiles& expected) { expected = bytes; });
}

EDIT_WITNESS(add_experiments, append_two_nonmeasured_banks) {
    const auto first = independent_simulation(project);
    auto second = independent_simulation(project);
    second.name = "next_simulation";
    auto oracle = edi::load_project(fixture.path().string());
    oracle.experiments.push_back(first);
    oracle.experiments.push_back(second);
    const auto bytes = save_bytes(oracle, outputs / "authored");
    auto changed = addition_sections(first);
    const auto second_changes = addition_sections(second);
    changed.insert(second_changes.begin(), second_changes.end());
    check_recorded_edit(project, outputs, Edit::add_experiments(project, {first, second}),
                        changed, [&](SavedFiles& expected) { expected = bytes; });
}

EDIT_WITNESS(width_model, declare_separate_instrument_and_sample_widths) {
    project.experiment().peak.width_model = "combined";
    auto oracle = project;
    oracle.experiment().peak.width_model = "separate";
    const auto expected = save_bytes(oracle, outputs / "authored");
    check_recorded_edit(project, outputs, Edit::width_model(project.experiment(), "separate"),
                        {{experiment, Section::Peak}}, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_WITNESS(link_structure, replace_link_target_only) {
    link_second_phase(project);
    auto& bank = project.experiment();
    bank.linked_structures.erase_at(1);
    bank.preferred_orientation.clear();
    check_recorded_edit(project, outputs, Edit::link_structure(*bank.linked_structures[0], "second_phase"),
                        {{experiment, Section::Links}}, [&](SavedFiles& expected) {
        expect_change(expected, experiment_file, "\nlbco 10.0()", "\nsecond_phase 10.0()");
    });
}

EDIT_OVERLOAD(append, link_collection, edi::ItemVec<edi::LinkedStructure>&, const edi::LinkedStructure&) {
    link_second_phase(project);
    auto& bank = project.experiment();
    const auto expected = save_bytes(project, outputs / "initial");
    auto row = *bank.linked_structures[1];
    bank.linked_structures.erase_at(1);
    check_recorded_edit(project, outputs, append_link_collection(bank.linked_structures, row),
                        {{experiment, Section::Links}}, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_OVERLOAD(erase, link_collection, edi::ItemVec<edi::LinkedStructure>&, std::size_t) {
    link_second_phase(project);
    auto oracle = project;
    oracle.experiment().linked_structures.erase_at(1);
    const auto expected = save_bytes(oracle, outputs / "authored");
    auto& bank = project.experiment();
    check_recorded_edit(project, outputs, erase_link_collection(bank.linked_structures, 1),
                        {{experiment, Section::Links}}, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_WITNESS(append_phase, add_second_valid_phase) {
    const auto expected = [&] {
        auto oracle = edi::load_project(fixture.path().string());
        link_second_phase(oracle);
        return save_bytes(oracle, outputs / "authored");
    }();
    link_second_phase(project);
    auto& bank = project.experiment();
    const auto new_link = *bank.linked_structures[1];
    bank.linked_structures.erase_at(1);
    check_recorded_edit(project, outputs, Edit::append_phase(project, bank, new_link),
                        {{experiment, Section::Links}}, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_WITNESS(retarget_phase, move_link_and_texture_to_other_phase) {
    auto oracle = edi::load_project(fixture.path().string());
    link_second_phase(oracle);
    auto& expected_bank = oracle.experiment();
    expected_bank.linked_structures.erase_at(1);
    expected_bank.linked_structures[0]->structure_id = "second_phase";
    expected_bank.preferred_orientation[0]->structure_id = "second_phase";
    const auto expected = save_bytes(oracle, outputs / "authored");
    link_second_phase(project);
    auto& bank = project.experiment();
    bank.linked_structures.erase_at(1);
    check_recorded_edit(project, outputs, Edit::retarget_phase(project, bank, *bank.linked_structures[0], "second_phase"),
                        {{experiment, Section::Links}}, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_WITNESS(remove_phase, remove_only_selected_link_and_texture) {
    link_second_phase(project);
    auto& bank = project.experiment();
    bank.preferred_orientation[0]->structure_id = "second_phase";
    auto oracle = edi::load_project(fixture.path().string());
    link_second_phase(oracle);
    oracle.experiment().preferred_orientation.clear();
    oracle.experiment().linked_structures.erase_at(1);
    const auto expected = save_bytes(oracle, outputs / "authored");
    check_recorded_edit(project, outputs, Edit::remove_phase(project, bank, 1),
                        {{experiment, Section::Links}}, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_WITNESS(bond_rule, encode_la_oxygen_range) {
    const edi::ElementPair pair{"La", "O"};
    const edi::BondRule rule{1.25, 2.75, true};
    auto oracle = edi::load_project(fixture.path().string());
    oracle.structure().geom.bond_rules = std::map<edi::ElementPair, edi::BondRule>{{pair, rule}};
    const auto expected = save_bytes(oracle, outputs / "authored");
    check_recorded_edit(project, outputs, Edit::bond_rule(project.structure(), pair, rule),
                        {{structure, Section::StructureSettings}}, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_WITNESS(point_start, unshared_scan_point_changes_its_pending_start) {
    auto scan = scan_project();
    const auto entity = identify_experiment(scan);
    auto& parameter = *scan.experiment().instrument.setup_wavelength;
    check_recorded_edit(scan, outputs,
                        Edit::point_start(scan, parameter, "later.xy", "bank.instrument.setup_wavelength", 1.625, false),
                        {{entity, Section::Instrument}, {0, Section::Relations}}, [&](SavedFiles& expected) {
        expect_item(expected, "experiments/bank.edi", "_instrument.setup_wavelength", "1.54", "1.625");
    });
    CHECK_MESSAGE(scan.sequential_fit.starts.empty(),
                  "Undo must clear the pending point start as well as restoring the value");
}

EDIT_WITNESS(parameters_shared, persist_one_shared_parameter) {
    auto scan = scan_project();
    scan.fitting_mode = "joint";
    auto oracle = scan;
    edi::ParametricSharedParameter row;
    row.parameter_unique_name = "bank.instrument.setup_wavelength";
    oracle.sequential_fit.shared.push_back(row);
    const auto expected = save_bytes(oracle, outputs / "authored");
    check_recorded_edit(scan, outputs, Edit::parameters_shared(scan, {row.parameter_unique_name.value()}, true),
                        {{0, Section::Relations}}, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_WITNESS(size_model, choose_isotropic_for_one_phase) {
    auto oracle = edi::load_project(fixture.path().string());
    edi::SampleBroadening row;
    row.structure_id = "lbco";
    row.size_model = "isotropic";
    oracle.experiment().sample_broadening.push_back(row);
    const auto expected = save_bytes(oracle, outputs / "authored");
    check_recorded_edit(project, outputs, Edit::size_model(project.experiment(), project.structure(), "isotropic"),
                        {{experiment, Section::Links}}, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_WITNESS(strain_model, choose_isotropic_for_one_phase) {
    auto oracle = edi::load_project(fixture.path().string());
    edi::SampleBroadening row;
    row.structure_id = "lbco";
    row.strain_model = "isotropic";
    oracle.experiment().sample_broadening.push_back(row);
    const auto expected = save_bytes(oracle, outputs / "authored");
    check_recorded_edit(project, outputs, Edit::strain_model(project.experiment(), project.structure(), "isotropic"),
                        {{experiment, Section::Links}}, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_WITNESS(sample_broadening, rotate_uniaxial_size_axis) {
    project.structure().space_group.name_h_m = "P 1";
    project.structure().space_group.coord_system_code = "";
    for (const auto& site : project.structure().atom_sites) site->wyckoff_letter = "a";
    edi::SampleBroadening row;
    row.structure_id = "lbco";
    row.size_model = "uniaxial";
    project.experiment().sample_broadening.push_back(row);
    auto oracle = project;
    auto& expected_row = *oracle.experiment().sample_broadening[0];
    expected_row.axis_h = 1;
    expected_row.axis_k = -1;
    expected_row.axis_l = 0;
    const auto expected = save_bytes(oracle, outputs / "authored");
    check_recorded_edit(project, outputs,
                        Edit::sample_broadening(project.experiment(), project.structure(), "axis", "[1 -1 0]"),
                        {{experiment, Section::Links}}, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_OVERLOAD(append, sample_broadening_collection, edi::ItemVec<edi::SampleBroadening>&, const edi::SampleBroadening&) {
    edi::SampleBroadening row;
    row.structure_id = "lbco";
    row.size_model = "isotropic";
    auto oracle = edi::load_project(fixture.path().string());
    oracle.experiment().sample_broadening.push_back(row);
    const auto expected = save_bytes(oracle, outputs / "authored");
    check_recorded_edit(project, outputs, append_sample_broadening_collection(project.experiment().sample_broadening, row),
                        {{experiment, Section::Links}}, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_OVERLOAD(erase, sample_broadening_collection, edi::ItemVec<edi::SampleBroadening>&, std::size_t) {
    const auto expected = save_bytes(project, outputs / "initial");
    edi::SampleBroadening row;
    row.structure_id = "lbco";
    row.strain_model = "isotropic";
    project.experiment().sample_broadening.push_back(row);
    check_recorded_edit(project, outputs, erase_sample_broadening_collection(project.experiment().sample_broadening, 0),
                        {{experiment, Section::Links}}, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_WITNESS(moment_site, mark_cobalt_moment) {
    auto oracle = edi::load_project(fixture.path().string());
    edi::AtomSiteMoment row;
    row.id = "Co";
    oracle.structure().atom_site_moment.push_back(row);
    const auto expected = save_bytes(oracle, outputs / "authored");
    check_recorded_edit(project, outputs, Edit::moment_site(project.structure(), *project.structure().atom_sites[2], true),
                        {{structure, Section::Sites}}, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_WITNESS(magnetic_ion, declare_trivalent_cobalt) {
    auto oracle = edi::load_project(fixture.path().string());
    edi::MagneticFormFactor row;
    row.id = "Co";
    row.ion = "Co3+";
    oracle.structure().magnetic_form_factors.push_back(row);
    const auto expected = save_bytes(oracle, outputs / "authored");
    check_recorded_edit(project, outputs, Edit::magnetic_ion(project.structure(), "Co", "Co3+"),
                        {{structure, Section::Magnetic}}, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_WITNESS(magnetic_approximation, move_cobalt_from_j0_to_dipole) {
    auto oracle = edi::load_project(fixture.path().string());
    edi::MagneticFormFactor row;
    row.id = "Co";
    row.ion = "Co3+";
    row.approximation = "dipole";
    oracle.structure().magnetic_form_factors.push_back(row);
    const auto expected = save_bytes(oracle, outputs / "authored");
    row.approximation = "j0";
    project.structure().magnetic_form_factors.push_back(row);
    check_recorded_edit(project, outputs, Edit::magnetic_approximation(project.structure(), "Co", "dipole"),
                        {{structure, Section::Magnetic}}, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_WITNESS(propagation_vectors, declare_nonzero_propagation) {
    auto oracle = edi::load_project(fixture.path().string());
    oracle.structure().magnetic.modify([](edi::MagneticDescription& magnetic) {
        magnetic.propagation_vectors = {{"k1", "1/2,0,0"}};
    });
    const auto expected = save_bytes(oracle, outputs / "authored");
    check_recorded_edit(project, outputs, Edit::propagation_vectors(project.structure(), {{"k1", "1/2,0,0"}}),
                        {{structure, Section::Magnetic}}, [&](SavedFiles& bytes) { bytes = expected; });
}

namespace {
Project triclinic_structure() {
    auto triclinic = another_fixture("fitting_correctness/single_crystal");
    // Make the group change independent of choosing a different Wyckoff site.
    triclinic.structure().atom_sites.clear();
    return triclinic;
}

std::uint64_t identify_structure(Project& project) {
    (void)edi::capture(project, edi::Footprint::loaded());
    return project.structure().entity.value();
}
}  // namespace

EDIT_WITNESS(space_group_setting, explicit_inversion_group_number) {
    auto triclinic = triclinic_structure();
    const auto entity = identify_structure(triclinic);
    auto oracle = triclinic;
    oracle.structure().space_group.name_h_m = "P -1";
    oracle.structure().space_group.it_number = 2;
    const auto expected = save_bytes(oracle, outputs / "authored");
    check_recorded_edit(triclinic, outputs,
                        Edit::space_group_setting(triclinic.structure().space_group, {2, "P -1", "", 0}, true),
                        {{entity, Section::StructureSettings}}, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_WITNESS(space_group_name, choose_triclinic_inversion) {
    auto triclinic = triclinic_structure();
    const auto entity = identify_structure(triclinic);
    check_recorded_edit(triclinic, outputs, Edit::space_group_name(triclinic.structure().space_group, "P -1"),
                        {{entity, Section::StructureSettings}}, [&](SavedFiles& expected) {
        expect_item(expected, "structures/phase.edi", "_space_group.name_h_m", "\"P 1\"", "\"P -1\"");
        expect_item(expected, "structures/phase.edi", "_space_group.it_number", "1", "2");
    });
}

EDIT_WITNESS(space_group_code, change_diamond_origin) {
    auto diamond = another_fixture("project_schema_history/v5");
    const auto entity = identify_structure(diamond);
    diamond.structure().atom_sites.clear();
    check_recorded_edit(diamond, outputs, Edit::space_group_code(diamond.structure().space_group, "2"),
                        {{entity, Section::StructureSettings}}, [&](SavedFiles& expected) {
        expect_item(expected, "structures/diamond.edi", "_space_group.coord_system_code", "1", "2");
    });
}

EDIT_WITNESS(space_group_number, clear_explicit_number) {
    auto triclinic = triclinic_structure();
    const auto entity = identify_structure(triclinic);
    auto& group = triclinic.structure().space_group;
    group.it_number = 1;
    const auto expected = save_bytes(triclinic, outputs / "initial");
    auto edit = Edit::space_group_number(group, std::nullopt);
    const auto declared = edi::capture(triclinic, edit.footprint());
    const auto full = edi::capture(triclinic, edi::Footprint::loaded());
    edit();
    const auto forward = edi::changed_slots(declared, edi::capture(triclinic, edit.footprint()));
    const auto all = edi::changed_slots(full, edi::capture(triclinic, edi::Footprint::loaded()));
    const std::set<SlotKey> settings{{entity, Section::StructureSettings}};
    CHECK_MESSAGE((slot_keys(forward) == settings && slot_keys(all) == settings),
                  "Clearing the override changes only the structure's declared settings");
    CHECK_MESSAGE(!group.it_number.has_value(), "The raw IT number is absent after clearing it");
    check_bytes(save_bytes(triclinic, outputs / "forward"), expected,
                "The saved group still carries the number implied by its Hermann Mauguin name");
    const auto folder = edi::link_folder(triclinic);
    Edit::restore_step(triclinic, forward, edi::Side::Before, folder)();
    REQUIRE_MESSAGE(group.it_number == 1, "The original declared number returns on Undo");
    check_bytes(save_bytes(triclinic, outputs / "undo"), expected,
                "Restoring the explicit number preserves the scientific file");
    Edit::restore_step(triclinic, forward, edi::Side::After, folder)();
    CHECK_MESSAGE(!group.it_number.has_value(), "Redo clears the same explicit IT number");
    check_bytes(save_bytes(triclinic, outputs / "redo"), expected,
                "Redo retains the same canonical saved space group");
}

EDIT_WITNESS(replace_experiment, replace_one_calculation_grid) {
    auto bank = independent_simulation(project);
    project.experiments.clear();
    project.experiments.push_back(bank);
    const auto entity = identify_experiment(project);
    edi::PdDataBase replacement_grid;
    replacement_grid.two_theta = std::vector<double>{40, 40.5, 41};
    bank.data = std::move(replacement_grid);
    auto oracle = project;
    oracle.experiment().data = bank.data;
    const auto expected = save_bytes(oracle, outputs / "authored");
    check_recorded_edit(project, outputs, Edit::replace_experiment(project, project.experiment(), bank),
                        {{entity, Section::Data}}, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_WITNESS(populate_empty_project, add_prepared_calculation_graph) {
    auto donor = edi::load_project(fixture.path().string());
    auto bank = independent_simulation(donor);
    donor.experiments.clear();
    donor.experiments.push_back(bank);
    const auto expected = save_bytes(donor, outputs / "authored");
    auto sections = addition_sections(bank);
    insert_sections(sections, donor.structure().entity.value(), edi::kStructureSections);
    project.structures.clear();
    project.experiments.clear();
    check_recorded_edit(project, outputs,
                        Edit::populate_empty_project(project, edi::EmptyProjectPopulation::prepare(std::move(donor))),
                        sections, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_WITNESS(undo_empty_population, remove_prepared_calculation_graph) {
    auto donor = edi::load_project(fixture.path().string());
    auto bank = independent_simulation(donor);
    donor.experiments.clear();
    donor.experiments.push_back(bank);
    auto sections = addition_sections(bank);
    insert_sections(sections, donor.structure().entity.value(), edi::kStructureSections);
    project.structures.clear();
    project.experiments.clear();
    const auto expected = save_bytes(project, outputs / "initial");
    const auto prepared = edi::EmptyProjectPopulation::prepare(std::move(donor));
    Edit::populate_empty_project(project, prepared)();
    check_unrecorded_change(project, outputs, Edit::undo_empty_population(project, prepared), expected, sections);
}

EDIT_WITNESS(calc_method, use_le_bail_on_unlinked_phase) {
    auto& phase = project.structure();
    project.experiment().linked_structures.clear();
    project.experiment().preferred_orientation.clear();
    auto oracle = project;
    oracle.structure().calc_method = "le_bail";
    const auto expected = save_bytes(oracle, outputs / "authored");
    check_recorded_edit(project, outputs, Edit::calc_method(project, phase, "le_bail"),
                        {{structure, Section::StructureSettings}}, [&](SavedFiles& bytes) { bytes = expected; });
}

namespace {
void mark_coefficient_models(Project& project) {
    edi::SampleBroadening row;
    row.structure_id = "lbco";
    row.size_model = "ellipsoid";
    row.strain_model = "stephens";
    project.experiment().sample_broadening.push_back(row);
}
}  // namespace

EDIT_OVERLOAD(append, size_coefficient_collection, edi::ItemVec<edi::SizeCoefficient>&, const edi::SizeCoefficient&) {
    mark_coefficient_models(project);
    edi::SizeCoefficient coefficient("lbco", "S11", 0.125);
    auto oracle = project;
    oracle.experiment().size_coefficients.push_back(coefficient);
    const auto expected = save_bytes(oracle, outputs / "authored");
    check_recorded_edit(project, outputs, append_size_coefficient_collection(project.experiment().size_coefficients, coefficient),
                        {{experiment, Section::Links}}, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_OVERLOAD(erase, size_coefficient_collection, edi::ItemVec<edi::SizeCoefficient>&, std::size_t) {
    mark_coefficient_models(project);
    const auto expected = save_bytes(project, outputs / "initial");
    project.experiment().size_coefficients.push_back(edi::SizeCoefficient("lbco", "S11", 0.125));
    check_recorded_edit(project, outputs, erase_size_coefficient_collection(project.experiment().size_coefficients, 0),
                        {{experiment, Section::Links}}, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_OVERLOAD(append, strain_coefficient_collection, edi::ItemVec<edi::StrainCoefficient>&, const edi::StrainCoefficient&) {
    mark_coefficient_models(project);
    edi::StrainCoefficient coefficient("lbco", "S400", 0.125);
    auto oracle = project;
    oracle.experiment().strain_coefficients.push_back(coefficient);
    const auto expected = save_bytes(oracle, outputs / "authored");
    check_recorded_edit(project, outputs, append_strain_coefficient_collection(project.experiment().strain_coefficients, coefficient),
                        {{experiment, Section::Links}}, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_OVERLOAD(erase, strain_coefficient_collection, edi::ItemVec<edi::StrainCoefficient>&, std::size_t) {
    mark_coefficient_models(project);
    const auto expected = save_bytes(project, outputs / "initial");
    project.experiment().strain_coefficients.push_back(edi::StrainCoefficient("lbco", "S400", 0.125));
    check_recorded_edit(project, outputs, erase_strain_coefficient_collection(project.experiment().strain_coefficients, 0),
                        {{experiment, Section::Links}}, [&](SavedFiles& bytes) { bytes = expected; });
}

namespace {
void apply_wavelength_reference(edi::ExperimentBase& bank, std::string source_bank, double wavelength) {
    bank.instrument.setup_wavelength->value = wavelength;
    bank.peak.width_model = "separate";
    bank.instrument_file_name = "witness.instprm";
    bank.instrument_file_format = "gsas2";
    bank.instrument_file_bank = source_bank;
    edi::InstrumentFileItem item;
    item.tag = "_instrument.setup_wavelength";
    item.value = wavelength == 1.5 ? "1.5" : "1.625";
    bank.instrument_file_items.push_back(item);
}

edi::InstrumentBank wavelength_bank(const edi::BraggPdExperiment& baseline, std::string name, double value) {
    edi::InstrumentBank bank;
    bank.name = std::move(name);
    bank.profile.part = baseline;
    bank.profile.part.instrument.setup_wavelength->value = value;
    bank.profile.stated = {{"_instrument.setup_wavelength", value}};
    return bank;
}
}  // namespace

EDIT_WITNESS(instrument_file, load_named_wavelength_bank) {
    auto file = std::make_shared<edi::InstrumentFile>();
    file->name = "witness.instprm";
    file->format = "gsas2";
    file->banks = {wavelength_bank(*project.experiments.front(), "calibrated", 1.5)};
    auto oracle = project;
    apply_wavelength_reference(oracle.experiment(), "calibrated", 1.5);
    const auto expected = save_bytes(oracle, outputs / "authored");
    check_recorded_edit(project, outputs, Edit::instrument_file(project.experiment(), file, "calibrated"),
                        {{experiment, Section::Instrument}, {experiment, Section::Peak}},
                        [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_WITNESS(instrument_banks, place_two_distinct_wavelengths) {
    project.experiments.push_back(independent_simulation(project));
    const auto second = project.experiments.back()->entity.value();
    auto file = std::make_shared<edi::InstrumentFile>();
    file->name = "witness.instprm";
    file->format = "gsas2";
    file->banks = {wavelength_bank(*project.experiments[0], "one", 1.5),
                   wavelength_bank(*project.experiments[1], "two", 1.625)};
    auto oracle = project;
    apply_wavelength_reference(*oracle.experiments[0], "one", 1.5);
    apply_wavelength_reference(*oracle.experiments[1], "two", 1.625);
    const auto expected = save_bytes(oracle, outputs / "authored");
    check_recorded_edit(project, outputs,
                        Edit::instrument_banks({{project.experiments[0].get(), "one"},
                                                {project.experiments[1].get(), "two"}}, file),
                        {{experiment, Section::Instrument}, {experiment, Section::Peak},
                         {second, Section::Instrument}, {second, Section::Peak}},
                        [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_WITNESS(crystallite_shape, choose_cubic_prism) {
    auto& bank = project.experiment();
    edi::SampleBroadening row;
    row.structure_id = "lbco";
    row.size_model = "shape";
    bank.sample_broadening.push_back(row);
    edi::MicrostructureShape shape;
    shape.structure_id = "lbco";
    bank.microstructure_shape.push_back(shape);
    auto oracle = project;
    oracle.experiment().microstructure_shape[0]->shape = "prism";
    const auto expected = save_bytes(oracle, outputs / "authored");
    check_recorded_edit(project, outputs, Edit::crystallite_shape(bank, project.structure(), "prism"),
                        {{experiment, Section::Links}}, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_WITNESS(refresh_background_estimates, match_crysta_on_the_saved_input) {
    auto& bank = project.experiment();
    bank.background_estimate_mode = "auto";
    bank.background_estimate_method = "snip";
    bank.background_estimate_use_model = "ignore";
    (void)save_bytes(project, outputs / "reference-input");
    auto reference = crysta::load_project((outputs / "reference-input").string());
    REQUIRE_MESSAGE(crysta::refresh_background_estimates(reference),
                    "The independent SDK must estimate the automatic background on the fixture");
    auto oracle = project;
    auto& wanted = oracle.experiment();
    const auto& calculated = reference.experiments.at(0);
    wanted.background.clear();
    for (const auto& point : calculated.background) {
        edi::LineSegment expected;
        expected.id = point.id.value();
        expected.position = point.position.get();
        expected.intensity.value = point.intensity.value();
        expected.intensity.free = point.intensity.free();
        wanted.background.push_back(expected);
    }
    wanted.background_estimate_inputs = calculated.background_estimate_inputs.get();
    wanted.background_estimate_points = calculated.background_estimate_points.get();
    const auto expected = save_bytes(oracle, outputs / "authored");
    check_recorded_edit(project, outputs, Edit::refresh_background_estimates(project),
                        {{experiment, Section::Background}}, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_WITNESS(adp_type, convert_isotropic_b_to_u) {
    auto& phase = project.structure();
    auto oracle = project;
    auto& expected_site = *oracle.structure().atom_sites[0];
    expected_site.adp_type = "Uiso";
    // B = 8 pi squared U for an isotropic displacement.
    expected_site.adp_iso.value = 0.5 / (8 * std::numbers::pi * std::numbers::pi);
    const auto expected = save_bytes(oracle, outputs / "authored");
    check_recorded_edit(project, outputs, Edit::adp_type(phase, *phase.atom_sites[0], "Uiso"),
                        {{structure, Section::Sites}}, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_WITNESS(rescaled, change_setting_and_apply_reference_scale) {
    project.structure().scattering_lengths_fm = edi::Edit::Lengths{};
    project.experiment().neutron_scattering_length = "sears1992";
    (void)save_bytes(project, outputs / "reference-input");
    auto reference = crysta::load_project((outputs / "reference-input").string());
    const auto factor = crysta::common_scale_factor(reference, 0);
    REQUIRE_MESSAGE((factor && *factor > 0 && *factor != 1),
                    "The independent reference must compute a material positive scale change");
    auto oracle = project;
    oracle.metadata.name = "scaled-project";
    oracle.experiment().linked_structures[0]->scale.value = 10 * *factor;
    const auto expected = save_bytes(oracle, outputs / "authored");
    const auto result = std::make_shared<edi::CommonScaleOutcome>();
    check_recorded_edit(project, outputs,
                        Edit::rescaled(project, project.experiment(), Edit::project_name(project, "scaled-project"), result),
                        {{0, Section::Metadata}, {experiment, Section::Links}},
                        [&](SavedFiles& bytes) { bytes = expected; });
    CHECK_MESSAGE(result->applied, "The compound edit reports that its scale really changed");
}

EDIT_WITNESS(same_for_all_experiments, remove_wavelength_sharing_relation) {
    project.experiments.push_back(independent_simulation(project));
    const auto expected = save_bytes(project, outputs / "initial");
    project.aliases.push_back(alias_row("same_first", "hrpt.instrument.setup_wavelength"));
    project.aliases.push_back(alias_row("same_second", "simulation.instrument.setup_wavelength"));
    auto equation = constraint_row("wavelengths", "same_second = same_first");
    equation.enabled = true;
    project.constraints.push_back(equation);
    check_recorded_edit(project, outputs, Edit::same_for_all_experiments(project, "hrpt", "instrument.setup_wavelength", false),
                        {{0, Section::Relations}}, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_WITNESS(phase_ratios_shared, release_two_phase_ratios) {
    link_second_phase(project);
    project.experiments.push_back(independent_simulation(project));
    const auto expected = save_bytes(project, outputs / "initial");
    project.aliases.push_back(alias_row("same_a", "hrpt.linked_structure.lbco.scale"));
    project.aliases.push_back(alias_row("same_b", "hrpt.linked_structure.second_phase.scale"));
    project.aliases.push_back(alias_row("same_c", "simulation.linked_structure.lbco.scale"));
    project.aliases.push_back(alias_row("same_d", "simulation.linked_structure.second_phase.scale"));
    auto equation = constraint_row("ratios", "same_d = same_c * same_b / same_a");
    equation.enabled = true;
    project.constraints.push_back(equation);
    check_recorded_edit(project, outputs, Edit::phase_ratios_shared(project, "hrpt", false),
                        {{0, Section::Relations}}, [&](SavedFiles& bytes) { bytes = expected; });
}

namespace {
Project mode_control() {
    auto single = another_fixture("fitting_correctness/single_crystal");
    // A non-boundary occupancy allows either sign of small motion in the native mode.
    single.structure().atom_sites[0]->occupancy.value = 0.75;
    return single;
}

Project mode_reference(const Project& start, const fs::path& out, bool change_amplitude) {
    (void)save_bytes(start, out / "mode-basis-input");
    auto reference = crysta::load_project((out / "mode-basis-input").string());
    auto& phase = reference.structures.at(0);
    crysta::decompose_authored_distortion(phase, crysta::ModeType::Occupational);
    if (change_amplitude) {
        REQUIRE_MESSAGE(phase.distortion_amplitudes.size() == 1,
                        "The reference phase must supply exactly one occupancy amplitude");
        phase.distortion_amplitudes[0].value.set_value(0.0625);
        crysta::apply_distortion_modes(phase);
    }
    crysta::save_project(reference, (out / "mode-basis-reference").string());
    return edi::load_project((out / "mode-basis-reference").string());
}
}  // namespace

EDIT_WITNESS(mode_families, enable_single_occupancy_family) {
    auto single = mode_control();
    const auto entity = identify_structure(single);
    auto oracle = mode_reference(single, outputs, false);
    oracle.structure().mode_families = {"occ"};
    const auto expected = save_bytes(oracle, outputs / "authored");
    check_recorded_edit(single, outputs, Edit::mode_families(single.structure(), {"occ"}),
                        {{entity, Section::Magnetic}, {entity, Section::StructureSettings}},
                        [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_WITNESS(mode_amplitude, change_occupancy_by_reference_matrix) {
    auto single = mode_control();
    auto oracle = mode_reference(single, outputs / "expected", true);
    auto ready = mode_reference(single, outputs / "setup", false);
    oracle.structure().mode_families = {"occ"};
    ready.structure().mode_families = {"occ"};
    const auto entity = identify_structure(ready);
    REQUIRE_MESSAGE(ready.structure().mode_amplitudes.size() == 1,
                    "The delivered SDK fixture has one active occupancy amplitude");
    const auto expected = save_bytes(oracle, outputs / "authored");
    check_recorded_edit(ready, outputs, Edit::mode_amplitude(ready.structure(), *ready.structure().mode_amplitudes[0], 0.0625),
                        {{entity, Section::Magnetic}, {entity, Section::Sites}},
                        [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_WITNESS(magnetic_setting, shift_type_iv_origin) {
    auto magnetic = another_fixture("magnetic_type_iv/gui/type-iv");
    const auto entity = identify_structure(magnetic);
    (void)save_bytes(magnetic, outputs / "sdk-input");
    auto reference = crysta::load_project((outputs / "sdk-input").string());
    constexpr std::string_view transform = "a,b,c;1/4,0,0";
    const auto carried = crysta::admit_magnetic_setting_edit(reference.structures.at(0), std::string(transform));
    reference.structures.assign(std::vector<crysta::Structure>{carried});
    crysta::save_project(reference, (outputs / "sdk-reference").string());
    auto oracle = edi::load_project((outputs / "sdk-reference").string());
    const auto expected = save_bytes(oracle, outputs / "authored");
    check_recorded_edit(magnetic, outputs, Edit::magnetic_setting(magnetic.structure(), std::string(transform)),
                        {{entity, Section::Magnetic}, {entity, Section::Sites}},
                        [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_WITNESS(structure_magnetic, return_to_crystal_without_moments) {
    auto nuclear = triclinic_structure();
    const auto expected = save_bytes(nuclear, outputs / "initial");
    auto& phase = nuclear.structure();
    const auto entity = identify_structure(nuclear);
    phase.magnetic.modify([](edi::MagneticDescription& magnetic) {
        magnetic.operations = {{"1", "x,y,z,+1"}, {"2", "x,y,z,-1"}};
        magnetic.centerings = {{"1", "x,y,z,+1"}};
        magnetic.group.number_bns = "1.2";
    });
    check_recorded_edit(nuclear, outputs, Edit::structure_magnetic(phase, false),
                        {{entity, Section::Magnetic}}, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_WITNESS(magnetic_space_group, select_triclinic_grey_group) {
    auto nuclear = triclinic_structure();
    const auto entity = identify_structure(nuclear);
    // P 1 1' has the identity with both signs and no anti-translation.
    // The setting transform orders the signed operator strings with -1 before +1.
    const std::string authored_group =
        "\n_space_group_magn.number_BNS 1.2\n"
        "_parent_space_group.name_H-M_alt \"P 1\"\n_parent_space_group.IT_number 1\n"
        "loop_\n_space_group_symop_magn_operation.id\n_space_group_symop_magn_operation.xyz\n"
        "1 'x,y,z,-1'\n2 'x,y,z,+1'\n"
        "loop_\n_space_group_symop_magn_centering.id\n_space_group_symop_magn_centering.xyz\n"
        "1 'x,y,z,+1'\n";
    auto initial = save_bytes(nuclear, outputs / "initial");
    expect_change(initial, "structures/phase.edi", "\nloop_\n_atom_site.id",
                  authored_group + "\nloop_\n_atom_site.id");
    auto oracle = nuclear;
    oracle.structures.replace_at(0, std::make_shared<edi::Structure>(
        edi::structure_from_edi_text(initial.at("structures/phase.edi"))));
    const auto expected = save_bytes(oracle, outputs / "authored");
    check_recorded_edit(nuclear, outputs, Edit::magnetic_space_group(nuclear.structure(), "1.2"),
                        {{entity, Section::Magnetic}}, [&](SavedFiles& bytes) { bytes = expected; });
}

EDIT_WITNESS(add_magnetic_candidates, publish_candidate_with_parent_disabled) {
    auto magnetic = another_fixture("magnetic_type_iv/gui/popup");
    for (const auto& bank : magnetic.experiments) bank->preferred_orientation.clear();
    const auto parent = std::find_if(magnetic.structures.begin(), magnetic.structures.end(),
                                    [](const auto& phase) { return phase->name == "parent"; });
    REQUIRE_MESSAGE(parent != magnetic.structures.end(),
                    "The independent candidate project must hold its named parent phase");
    for (const auto& phase : magnetic.structures)
        for (const auto& site : phase->atom_sites)
            site->wyckoff_letter = phase->name == "parent" ? "c" : "a";
    const auto capture = editable_project().parent_path().parent_path() / "magnetic_type_iv/pnma-d.edi";
    std::ifstream input(capture);
    REQUIRE_MESSAGE(input.good(), "The independently authored magnetic child fixture must be readable");
    auto child = edi::structure_from_edi_text({std::istreambuf_iterator<char>(input), {}});
    child.name = "candidate";
    auto prepared = std::make_shared<edi::PreparedMagneticCandidates>();
    prepared->parent = "parent";
    prepared->parent_key = edi::magnetic_parent_key(**parent);
    prepared->add(child);
    auto oracle = magnetic;
    oracle.structures.push_back(child);
    std::set<SlotKey> sections{{0, Section::Order}};
    insert_sections(sections, child.entity.value(), edi::kStructureSections);
    // The independently authored child doubles c: parent 3.6 and 8.4 give 0.9 and 2.1.
    const std::vector<double> scales{0.9, 2.1};
    REQUIRE_MESSAGE(magnetic.experiments.size() == scales.size(),
                    "The reference lists the measured banks and each expected child scale");
    for (std::size_t index = 0; index < scales.size(); ++index) {
        const auto& bank = magnetic.experiments[index];
        prepared->banks.push_back({index, bank->name.value(), edi::magnetic_fit_inputs_hash(magnetic, index)});
        prepared->links.push_back({index, "candidate", scales[index], true});
        sections.emplace(bank->entity.value(), Section::Links);
        auto& expected_bank = *oracle.experiments[index];
        for (const auto& existing : expected_bank.linked_structures) {
            if (existing->structure_id == "parent") {
                existing->enabled = false;
                existing->scale.free = false;
            }
        }
        edi::LinkedStructure link;
        link.structure_id = "candidate";
        link.scale.value = scales[index];
        link.enabled = true;
        expected_bank.linked_structures.push_back(link);
    }
    const auto expected = save_bytes(oracle, outputs / "authored");
    check_recorded_edit(magnetic, outputs, Edit::add_magnetic_candidates(magnetic, prepared),
                        sections, [&](SavedFiles& bytes) { bytes = expected; });
}
