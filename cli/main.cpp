// SPDX-License-Identifier: BSD-3-Clause
#include <algorithm>
#include <chrono>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <io.h>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "windows_sdk.hpp"
#else
#include <unistd.h>
#include <sys/ioctl.h>
#endif

#include "edi/edit.hpp"
#include "edi/fit_notes.hpp"
#include "edi/fullprof.hpp"
#include "edi/instrument_file.hpp"
#include "edi/io.hpp"
#include "edi/linked_data.hpp"
#include "edi/model.hpp"
#include "edi/project_archive.hpp"
#include "edi/project_import.hpp"
#include "edi/report.hpp"
#include "edi/scan.hpp"
#include "edi/selectors.hpp"
#include "edi/threading.hpp"
#include "edi/version.hpp"
#include "downloads.hpp"
#include "transport.hpp"
#include "fit_policy.hpp"
#include "scan_progress.hpp"

namespace {

constexpr std::string_view usage =
    "Usage: edi fit PROJECT [--dry | --output DIRECTORY] [--overwrite] "
    "[--verbosity off|compact|full] [--report human|machine] [--log-level error|warning|info|debug] "
    "[--cores auto|N] [--threads auto|N] [--parallel-fits N]\n"
    "  --cores: cores for fitting, spent as the fitting mode needs them, as the app's Cores for fitting does\n"
    "    (auto: every core); given, it replaces --threads and --parallel-fits. It never changes the results.\n"
    "  --overwrite: save over what another program changed in the project during the fit; without it the fitted\n"
    "    project is then saved in a new folder beside the project.\n"
    "  --threads: threads per calculation (default: auto). It never changes the results.\n"
    "  --parallel-fits: scan files fitted together, when more than the project's parallel fits (default: those,\n"
    "    else 1). In a sequential scan it changes where each file starts, so it can change the results.\n"
    "    In a sequential scan, files in a group start from the preceding group's result.\n"
    "       edi export PROGRAM PROJECT DIRECTORY [--fixed]\n"
    "       edi export-fullprof PROJECT DIRECTORY [--fixed]\n"
    "       edi instrument load PROJECT EXPERIMENT FILE [--bank N]\n"
    "       edi instrument save PROJECT EXPERIMENT FILE\n"
    "       edi bonds list PROJECT STRUCTURE\n"
    "       edi bonds set PROJECT STRUCTURE ELEMENT ELEMENT MIN MAX [--off]\n"
    "       edi bonds reset PROJECT STRUCTURE ELEMENT ELEMENT\n"
    "       edi bonds margin PROJECT STRUCTURE MARGIN\n";

int positive_count(std::string_view value, std::string_view option) {
    int count = 0;
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), count);
    if (error != std::errc{} || end != value.data() + value.size() || count < 1) {
        throw std::invalid_argument(std::string(option) + " requires a positive integer");
    }
    return count;
}

bool stdout_is_terminal() {
#ifdef _WIN32
    return _isatty(_fileno(stdout)) != 0;
#else
    return isatty(STDOUT_FILENO) != 0;
#endif
}

std::size_t terminal_columns() {
#ifdef _WIN32
    CONSOLE_SCREEN_BUFFER_INFO info{};
    if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info)) {
        const int width = info.srWindow.Right - info.srWindow.Left + 1;
        return static_cast<std::size_t>(width);
    }
#else
    winsize size{};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0 && size.ws_col > 0) return size.ws_col;
#endif
    return 80;
}

// The scan's counts and reduced chi-square range, folded once per committed row: the resumed rows
// from the preamble, then each file this run fits. `prior` is where this run's rows begin, the
// basis of its timing.
struct ScanTally {
    int completed = 0;
    int ok = 0;
    int prior = 0;
    double chi2_min = std::numeric_limits<double>::quiet_NaN();
    double chi2_max = std::numeric_limits<double>::quiet_NaN();
    void add(const edi::ScanFileRecord& row) {
        if (!std::isnan(row.reduced_chi_square)) {
            chi2_min = std::isnan(chi2_min) ? row.reduced_chi_square
                                            : std::min(chi2_min, row.reduced_chi_square);
            chi2_max = std::isnan(chi2_max) ? row.reduced_chi_square
                                            : std::max(chi2_max, row.reduced_chi_square);
        }
        ++completed;
        ok += row.converged ? 1 : 0;
    }
};

// Removes each folder this run made, innermost first, only while it is an empty folder: rmdir refuses anything else,
// so a folder another run has put something in, or a file another writer has put at the name, stays.
void remove_made(const std::vector<std::filesystem::path>& made) {
    for (const auto& folder : made) {
#ifdef _WIN32
        static_cast<void>(::RemoveDirectoryW(folder.c_str()));
#else
        static_cast<void>(::rmdir(folder.c_str()));
#endif
    }
}

// A new empty folder beside `output`, which the run saves into and works in; it becomes `output` in one rename at the
// end. Its parents are made when missing, one at a time, and `made` gets only the ones this run created, innermost
// first; a parent another run makes or removes meanwhile is walked again.
std::filesystem::path private_folder(const std::filesystem::path& output, std::vector<std::filesystem::path>& made) {
    std::random_device random;
    for (int attempt = 0; attempt < 100; ++attempt) {
        std::error_code error;
        std::vector<std::filesystem::path> missing;
        for (auto parent = output.parent_path(); !parent.empty() && !std::filesystem::exists(parent, error);
             parent = parent.parent_path()) {
            missing.push_back(parent);
            if (parent == parent.parent_path()) break;
        }
        bool walked = true;
        for (auto folder = missing.rbegin(); walked && folder != missing.rend(); ++folder) {
            if (std::filesystem::create_directory(*folder, error)) {
                made.insert(made.begin(), *folder);
            } else if (error) {
                walked = false;  // removed or replaced meanwhile: walk again
            }
        }
        if (!walked) continue;
        const auto stage = output.parent_path() / ("." + output.filename().string() + "." +
                                                   std::to_string(random()) + std::to_string(random()));
        if (std::filesystem::create_directory(stage, error)) return stage;
    }
    throw std::runtime_error("cannot make a private folder beside " + output.string());
}

// A temporary folder of the run, removed at its end; an empty path names none.
struct ScanScratch {
    std::string path;
    ~ScanScratch() {
        if (path.empty()) return;
        try {
            edi::remove_archive_directory(path);
        } catch (const std::exception& error) {
            std::cerr << "edi fit: temporary directory cleanup failed: " << error.what() << '\n';
        }
    }
};

// The folder --output names, refused when something has that name or when it overlaps the input project.
std::filesystem::path output_target(const std::string& output, const std::string& source) {
    auto target = std::filesystem::absolute(output).lexically_normal();
    if (!target.has_filename()) target = target.parent_path();
    if (std::filesystem::exists(std::filesystem::symlink_status(target))) {
        throw std::invalid_argument("--output must name a new project directory");
    }
    // A stopped save leaves its path empty with the earlier project beside it: not a free name (ADR-0137).
    if (edi::stopped_save_beside(target.string())) {
        throw std::invalid_argument("--output " + output + ": a save was stopped there; open that project to get "
                                    "it back, or give a new folder");
    }
    // Never inside the input project, nor around it: the run would write into the tree it reads.
    auto input = std::filesystem::absolute(source).lexically_normal();
    // project.edi stands for its folder, as when it is opened; an archive is compared itself.
    if (input.filename() == "project.edi" && !std::filesystem::is_directory(input)) input = input.parent_path();
    std::error_code ignored;
    const auto inside = [](const std::filesystem::path& inner, const std::filesystem::path& outer) {
        const auto relative = inner.lexically_relative(outer);
        return !relative.empty() && *relative.begin() != "..";
    };
    const auto found = std::filesystem::weakly_canonical(target, ignored);
    const auto read = std::filesystem::weakly_canonical(input, ignored);
    if (inside(found, read) || inside(read, found)) {
        throw std::invalid_argument("--output " + output +
                                    " is the input project or overlaps it: give a new folder");
    }
    return target;
}

// Saves the project into a private folder beside `target` and returns that folder; a refused save leaves nothing new.
std::filesystem::path save_beside(edi::Project& project, const std::filesystem::path& target,
                                  const std::string& own_folder) {
    std::vector<std::filesystem::path> made;
    auto stage = private_folder(target, made);
    try {
        edi::save_project_as(project, stage.string());
        edi::detail::set_new_folder_access(stage.string(), own_folder);
    } catch (...) {
        std::error_code cleanup;
        std::filesystem::remove_all(stage, cleanup);
        remove_made(made);
        throw;
    }
    return stage;
}

// The saved copy holds the project before the fit and whatever the fit saved since, a scan's finished files
// included: it becomes the output, or stays where it is, and is never removed after its first save. The fit's
// last save may have given it the usual permissions, so they are set once more.
void publish(const std::filesystem::path& stage, const std::filesystem::path& target, const std::string& output,
             const std::string& own_folder, const std::string& unsaved = {}) {
    try {
        edi::detail::set_new_folder_access(stage.string(), own_folder);
        // Held from the last look to the rename, so no save of a project there can start in between.
        const std::shared_ptr<void> held = edi::lock_project(target.string());
        if (edi::stopped_save_beside(target.string())) {
            throw std::runtime_error("a save was stopped there, its project kept beside that name");
        }
        edi::detail::rename_directory_no_replace(stage.string(), target.string());
    } catch (const std::exception& error) {
        std::error_code ignored;
        const std::string cause = std::filesystem::exists(std::filesystem::symlink_status(target, ignored))
                                      ? "--output " + output + " was made by another run meanwhile"
                                      : "--output " + output + " could not be made: " + error.what();
        throw std::runtime_error(cause + "; this run is kept in " + stage.string() +
                                 (unsaved.empty() ? "" : ". " + unsaved));
    }
}

// Runs the fit of the project's fitting mode; `kind` is its edi::fit_kind.
edi::FitResultBase run_fit(edi::Project& project, const std::string& kind, const edi::IterationCallback& on_iteration,
                           const edi::PreambleCallback& on_start, const edi::ScanStartCallback& on_scan_start,
                           const edi::FileCompleteCallback& on_file_complete) {
    if (project.fitting_mode == "sequential") {
        return project.fit_sequential(on_iteration, {}, on_scan_start, on_file_complete);
    }
    if (project.fitting_mode == "independent" && !project.sequential_fit.declared()) {
        return project.fit_independent(on_iteration, on_start);  // each experiment alone (ADR-0081)
    }
    if (kind == "parametric") {
        return project.fit_parametric(on_iteration, {}, on_scan_start, on_file_complete);
    }
    if (project.fitting_mode == "independent") {
        return project.fit_independent(on_iteration, {}, on_scan_start, on_file_complete);
    }
    if (kind == "joint") return project.fit_joint(on_iteration, on_start);
    return project.fit(on_iteration, on_start);
}

// The scan's skipped and refused files with their reasons, in the words of `python -m edi fit`; empty without any.
std::string skipped_lines(const edi::Project& project) {
    edi::ScanNotesReport report;
    try {
        report = edi::scan_notes_report(project);
    } catch (const std::exception& error) {
        return std::string("Scan notes: ") + error.what() + '\n';
    }
    std::string out;
    if (report.skipped > 0 || report.negative_points > 0)
        out += "Skipped: " + std::to_string(report.skipped) +
               " file(s) with no intensity above zero or whose fit could not start, " +
               std::to_string(report.negative_points) + " point(s) with a zero or negative intensity\n";
    const std::size_t empty = report.empty.size(), shown = std::min<std::size_t>(empty, 10);
    for (std::size_t at = 0; at < shown; ++at) out += "  " + report.empty[at] + ": no intensity above zero\n";
    if (empty > shown) out += "  ... and " + std::to_string(empty - shown) + " more\n";
    const std::size_t refused = report.refused.size(), named = std::min<std::size_t>(refused, 10);
    if (refused > 0)
        out += "Refused: " + std::to_string(refused) + " file(s), skipped or recorded as failed\n";
    for (std::size_t at = 0; at < named; ++at)
        out += "  " + report.refused[at].first + ": " + report.refused[at].second + '\n';
    if (refused > named) out += "  ... and " + std::to_string(refused - named) + " more\n";
    return out.empty() ? out : out + "(analysis/scan-notes.csv)\n";
}

// Prints what follows a scan's last row: the files it left out (`skipped`), and what became of the patterns.
void print_scan_end(const edi::FitResultBase& result, const std::string& skipped) {
    std::cout << edi::scan_outcome_line(result) << skipped;
    if (result.patterns_saved > 0)
        std::cout << "Patterns saved in analysis/patterns: " << result.patterns_saved << '\n';
    if (!result.patterns_problem.empty())
        std::cout << "The patterns were not all saved: " << result.patterns_problem << '\n';
}

// The project at `source`, what its loading says on lines that name the command.
edi::Project open_project(const std::string& source, std::string_view command) {
    return edi::load_project(source, [command](const std::string& warning) {
        std::cerr << "edi " << command << ": " << warning << '\n';
    });
}

// Returns why a scan fitted none of its files; empty after every other fit.
std::string fit(const std::string& source, const std::string& output, bool dry, bool overwrite,
                edi::VerbosityEnum verbosity, bool machine) {
    auto project = open_project(source, "fit");
    // Linked collection data is read from the shared cache, or downloaded once (ADR-0130). A series read in blocks
    // stays served while `prepared` lives, through the fit.
    const edi::online::PreparedData prepared = edi::online::fill_linked_data(
        project, edi::online::sources_for("", "EDI_COLLECTION", edi::online::default_collection_sources()),
        edi_cli::fetch, edi_cli::fetch_range, edi_cli::fetch_to_file);
    for (const std::string& warning : prepared.warnings) std::cerr << "edi fit: " << warning << '\n';
    const bool from_archive = project.path.empty();
    if (from_archive && output.empty() && !dry) {
        std::cerr << "edi fit: use --output DIRECTORY to save results from an archive.\n";
        dry = true;
    }

    ScanScratch scratch, unpacked{from_archive ? project.scan_data_root : std::string{}};
    // Independent without a declared scan fits each experiment alone, never a scan (ADR-0081).
    const bool scan = edi::fits_a_scan(project);
    // A dry run writes into a scratch folder whatever its fit writes.
    if (dry) {
        scratch.path = edi::fresh_archive_directory("cli-dry");
        if (!project.path.empty()) project.scan_data_root = project.path;
        project.path = scratch.path;
        project.metadata.path = project.path;
        project.archive.clear();
    }
    // With --output the run works in a private folder beside it and publishes that folder as the output once, after
    // the fit's last save, by a rename that never replaces what another run put there meanwhile.
    std::filesystem::path target;
    std::filesystem::path stage;
    // The output is no more open than the project it comes from, while the fit runs too (ADR-0137).
    const std::string own_folder = edi::detail::own_project_folder(project);
    if (!output.empty()) {
        target = output_target(output, source);
        stage = save_beside(project, target, own_folder);
        project.archive.clear();
    }

    const bool human = !machine && verbosity != edi::VerbosityEnum::OFF;
    const std::string variant = edi::metric_variant(project);
    // The project's directory name, as Python's Path(...).name gives it (a trailing slash
    // dropped).
    auto source_path = std::filesystem::path(source);
    if (!source_path.has_filename()) source_path = source_path.parent_path();
    const std::string name = source_path.filename().string();
    double previous = 0.0;
    // The same lines as `python -m edi fit`, all rendered by the core (edi/report.hpp): a single
    // fit streams its header, the starting row and one row per iteration; a scan one progress line
    // per file (in place on a terminal) and its summary, with the iteration rows only at full
    // verbosity.
    edi::IterationCallback on_iteration;
    edi::PreambleCallback on_start;
    edi::ScanStartCallback on_scan_start;
    edi::FileCompleteCallback on_file_complete;
    ScanTally tally;
    std::optional<int> total;
    const auto started = std::chrono::steady_clock::now();
    double elapsed = 0.0;
    const bool scan_rows = verbosity == edi::VerbosityEnum::FULL;
    const bool in_place = scan && !scan_rows && stdout_is_terminal();
    double last_chi2 = std::numeric_limits<double>::quiet_NaN();
    std::string last_file;
    // The scan's summary at the count it reached, every column filled and no time left. Its time is the one read at
    // the last completed file, so the count and the time describe the same moment.
    const auto print_last_row = [&] {
        std::cout << edi::detail::scan_progress_row(tally.completed, total, elapsed, tally.completed - tally.prior,
                                                    tally.ok, tally.completed - tally.ok, last_chi2, tally.chi2_min,
                                                    tally.chi2_max, last_file, in_place ? terminal_columns() : 0, true)
                  << '\n' << std::flush;
    };
    // A terminal shows the row in place, without a line end: its last form ends it once, whatever the throttle kept
    // back, before anything else is printed (a cancelled or refused scan included).
    bool row_open = false;
    const auto end_row = [&] {
        if (std::exchange(row_open, false)) print_last_row();
    };
    if (human && !scan) {
        on_start = [&](const edi::FitPreamble& preamble) {
            std::cout << edi::stream_header(preamble, name, variant) << std::flush;
            previous = preamble.pre_fit.reduced_chi_square;
        };
    }
    if (human && (!scan || scan_rows)) {
        on_iteration = [&](const edi::IterationRecord& record) {
            std::cout << edi::iteration_line(record, previous, variant) << '\n' << std::flush;
            previous = record.reduced_chi_square;
        };
    }
    if (human && scan) {
        on_scan_start = [&](const edi::ScanPreamble& preamble) {
            total = preamble.total_files;
            for (const auto& row : preamble.completed_rows) {
                tally.add(row);
                // A resumed run's rows start from the last completed one, so its final row is complete.
                last_chi2 = row.reduced_chi_square;
                last_file = row.file_name;
            }
            tally.prior = tally.completed;
            std::cout << edi::detail::scan_progress_heading(name, project.fitting_mode == "sequential",
                                                            total, tally.prior > 0, in_place ? terminal_columns() : 0)
                      << '\n' << std::flush;
        };
        on_file_complete = [&](const edi::ScanFileRecord& record) {
            tally.add(record);
            elapsed =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
            const std::size_t columns = in_place ? terminal_columns() : 0;
            last_chi2 = record.reduced_chi_square;
            last_file = record.file_name;
            const std::string line = edi::detail::scan_progress_row(
                tally.completed, total, elapsed, tally.completed - tally.prior, tally.ok,
                tally.completed - tally.ok, record.reduced_chi_square, tally.chi2_min, tally.chi2_max,
                record.file_name, columns);
            if (in_place) {
                // On a terminal the core returns the whole update (the row, or the heading and the row when a
                // column's width changed), or nothing when it throttles.
                std::cout << line;
                row_open = true;
            } else {
                std::cout << line << '\n';
            }
            std::cout << std::flush;
        };
    }

    const std::string kind = edi::fit_kind(project);
    edi::apply_cores_for_mode(kind);  // only when --cores was given
    std::string unsaved;  // what the save left out, said once the result is where the command says it is
    const auto result = [&] {
        try {
            // The fit's results files are written once the project is saved, so a refused save changes no file.
            edi::detail::FitRecordLater record_later;
            auto fitted = run_fit(project, kind, on_iteration, on_start, on_scan_start, on_file_complete);
            end_row();
            // Saved before it is reported: the values the files round can change how the fit ended.
            if (!dry) {
                const edi::UnsavedCorrelations left_out;
                edi::save_fitted_project(project, fitted, overwrite);
                unsaved = left_out.note();
            }
            if (const auto write_record = record_later.take()) fitted.results_problem = write_record(fitted, dry ? nullptr : &project);
            return fitted;
        } catch (...) {
            end_row();
            if (!stage.empty()) {
                try {
                    publish(stage, target, output, own_folder);
                } catch (const std::exception& error) {
                    std::cerr << "edi fit: " << error.what() << '\n';
                }
            }
            throw;
        }
    }();
    // Both are read while the folder the run wrote is there.
    const std::string unfitted = edi::scan_unfitted_reason(project);
    const std::string skipped = human && scan ? skipped_lines(project) : std::string{};
    // The result is reported once it is where the command says it is.
    if (!stage.empty()) publish(stage, target, output, own_folder, unsaved);

    if (machine) {
        std::cout << edi::machine_report(project, result, verbosity);
    } else if (human && scan) {
        // A run that fitted no new file prints the row once, from what the earlier runs left.
        if (tally.completed == tally.prior) print_last_row();
        print_scan_end(result, skipped);
    } else if (human) {
        std::cout << edi::summary_line(result, variant) << edi::sample_broadening_summary(project);
        if (verbosity == edi::VerbosityEnum::FULL) {
            std::cout << edi::parameter_table(result, &project);
        }
        if (result.status != edi::FitStatus::CANCELLED) std::cout << edi::fit_notes_text(edi::fit_notes(project));
        if (!result.results_problem.empty())
            std::cout << edi::results_problem_text(result.results_problem) << '\n';
    }
    std::cout << std::flush;
    // A value without a physical meaning is said beside the result, below its table or, where none is printed, on stderr;
    // the exit code stays. A cancelled fit kept no value.
    if ((!human || scan) && result.status != edi::FitStatus::CANCELLED)
        for (const auto& warning : result.warnings) std::cerr << "edi fit: warning: " << warning.message << '\n';
    if (!unsaved.empty()) std::cerr << "edi fit: warning: " << unsaved << '\n';
    return unfitted;
}

// Runs export or export-fullprof and returns the exit code.
int run_export(int argc, char** argv) {
    const std::string command = argv[1];
    const bool named = command == "export";
    const std::string usage_line = named ? "Usage: edi export PROGRAM PROJECT DIRECTORY [--fixed]\n"
                                         : "Usage: edi export-fullprof PROJECT DIRECTORY [--fixed]\n";
    if (argc == 3 && std::string_view(argv[2]) == "--help") {
        std::cout << usage_line;
        return 0;
    }
    const int first = named ? 3 : 2;  // the PROJECT argument
    const bool fixed = argc == first + 3 && std::string_view(argv[first + 2]) == "--fixed";
    if (argc != first + 2 && !fixed) {
        std::cerr << usage_line;
        return 2;
    }
    const std::string program = named ? argv[2] : "FullProf";
    const char* source = argv[first];
    try {
        auto project = open_project(source, command);
        const std::string unpacked = project.scan_data_root;
        const auto clean = [&] {
            if (!unpacked.empty() && edi::is_project_archive(source)) edi::remove_archive_directory(unpacked);
        };
        try {
            // export-fullprof is FullProf through the same route as every other program.
            std::cout << edi::export_project(named ? program : "FullProf", project, argv[first + 1], fixed)
                      << '\n';
        } catch (...) {
            clean();
            throw;
        }
        clean();
    } catch (const std::exception& error) {
        std::cerr << "edi " << command << ": " << error.what() << '\n';
        return 1;
    }
    return 0;
}

// Runs a bonds command and returns the exit code.
int run_bonds(int argc, char** argv) {
    constexpr std::string_view bonds_usage =
        "Usage: edi bonds list PROJECT STRUCTURE\n"
        "       edi bonds set PROJECT STRUCTURE ELEMENT ELEMENT MIN MAX [--off]\n"
        "       edi bonds reset PROJECT STRUCTURE ELEMENT ELEMENT\n"
        "       edi bonds margin PROJECT STRUCTURE MARGIN\n"
        "  A pair's rule (set) replaces the automatic bond rule for that pair; reset returns the pair to the\n"
        "  automatic rule, which adds the margin to the two covalent radii. Distances are in angstrom.\n";
    if (argc == 3 && std::string_view(argv[2]) == "--help") {
        std::cout << bonds_usage;
        return 0;
    }
    const std::string_view action = argc >= 3 ? std::string_view(argv[2]) : std::string_view();
    const bool off = argc == 10 && std::string_view(argv[9]) == "--off";
    const bool valid = (action == "list" && argc == 5) || (action == "set" && (argc == 9 || off)) ||
                       (action == "reset" && argc == 7) || (action == "margin" && argc == 6);
    if (!valid) {
        std::cerr << bonds_usage;
        return 2;
    }
    try {
        // A change is saved in place, so it needs a project folder.
        if (action != "list" && edi::is_project_archive(argv[3])) {
            throw std::invalid_argument("bonds " + std::string(action) + " needs a project folder, not an archive");
        }
        auto project = open_project(argv[3], "bonds");
        edi::Structure* structure = nullptr;
        for (const auto& candidate : project.structures) {
            if (candidate->name.value() == argv[4]) structure = candidate.get();
        }
        if (structure == nullptr) {
            throw std::invalid_argument(std::string("the project has no structure '") + argv[4] + "'");
        }
        const auto number = [](std::string_view text, std::string_view what) {
            // Floating-point std::from_chars needs macOS 26, so this uses the loader's own number rule.
            try {
                return edi::parse_edi_double(std::string(text), std::string(what));
            } catch (const std::exception&) {
                throw std::invalid_argument(std::string(what) + " is not a number");
            }
        };
        if (action == "list") {
            std::cout << "pair\tmin\tmax\tbonded\trule\n";
            for (const edi::BondPairRow& row : edi::bond_pair_rows(*structure)) {
                std::cout << row.pair.first << '-' << row.pair.second << '\t' << row.rule.min_distance << '\t'
                          << row.rule.max_distance << '\t' << (row.rule.enabled ? "yes" : "no") << '\t'
                          << (row.overridden ? "set" : "automatic") << '\n';
            }
            return 0;
        }
        if (action == "set") {
            edi::Edit::bond_rule(*structure, edi::element_pair(argv[5], argv[6]),
                                 edi::BondRule{number(argv[7], "MIN"), number(argv[8], "MAX"), !off})();
        } else if (action == "reset") {
            edi::Edit::bond_rule(*structure, edi::element_pair(argv[5], argv[6]), std::nullopt)();
        } else {
            const double margin = number(argv[5], "MARGIN");
            if (!std::isfinite(margin) || margin < 0.0) throw std::invalid_argument("MARGIN must be finite and >= 0");
            structure->geom.bond_distance_inc = margin;
        }
        edi::save_project_in_place(project);
    } catch (const std::exception& error) {
        std::cerr << "edi bonds " << action << ": " << error.what() << '\n';
        return 1;
    }
    return 0;
}

// Runs an instrument command and returns the exit code.
int run_instrument(int argc, char** argv) {
    constexpr std::string_view instrument_usage =
        "Usage: edi instrument load PROJECT EXPERIMENT FILE [--bank N]\n"
        "       edi instrument save PROJECT EXPERIMENT FILE\n";
    if (argc == 3 && std::string_view(argv[2]) == "--help") {
        std::cout << instrument_usage;
        return 0;
    }
    const std::string_view action = argc >= 3 ? std::string_view(argv[2]) : std::string_view();
    const bool load = action == "load" && (argc == 6 || (argc == 8 && std::string_view(argv[6]) == "--bank"));
    const bool save = action == "save" && argc == 6;
    if (!load && !save) {
        std::cerr << instrument_usage;
        return 2;
    }
    try {
        // Loading changes the project, which is saved in place, so it must be a project folder.
        if (load && edi::is_project_archive(argv[3])) {
            throw std::invalid_argument("instrument " + std::string(action) + " needs a project folder, not an archive");
        }
        auto project = open_project(argv[3], "instrument");
        const std::string unpacked = project.scan_data_root;
        const auto cleanup = [&] {
            if (!unpacked.empty() && edi::is_project_archive(argv[3])) edi::remove_archive_directory(unpacked);
        };
        try {
            edi::ExperimentBase* experiment = nullptr;
            for (const auto& candidate : project.experiments) {
                if (candidate->name.value() == argv[4]) experiment = candidate.get();
            }
            if (experiment == nullptr) {
                throw std::invalid_argument(std::string("the project has no experiment '") + argv[4] + "'");
            }
            if (load) {
                edi::load_initial_instrument(*experiment, edi::read_instrument_file(argv[5]),
                                             argc == 8 ? std::string(argv[7]) : std::string());
                edi::save_project_in_place(project);
                if (!experiment->instrument_file_note.empty()) std::cerr << experiment->instrument_file_note << '\n';
            } else {
                const auto format = edi::instrument_format_for(argv[5]);
                if (!format) throw std::invalid_argument(std::string(argv[5]) + " is not an instrument file edi writes");
                edi::write_instrument_file(*experiment, argv[5], format->key);
            }
        } catch (...) {
            cleanup();
            throw;
        }
        cleanup();
    } catch (const std::exception& error) {
        std::cerr << "edi instrument " << action << ": " << error.what() << '\n';
        return 1;
    }
    return 0;
}

struct FitOptions {
    bool dry = false;
    bool overwrite = false;
    bool machine = false;
    std::string source;
    std::string output;
    edi::VerbosityEnum verbosity = edi::VerbosityEnum::COMPACT;
    int threads = 0;
    int parallel_fits = 1;
    std::optional<int> cores;
};

// The options of the fit command; a bad argument throws std::invalid_argument.
FitOptions parse_fit_options(int argc, char** argv) {
    bool dry = false;
    bool overwrite = false;
    bool machine = false;
    std::string source;
    std::string output;
    auto verbosity = edi::VerbosityEnum::COMPACT;
    int threads = 0;
    int parallel_fits = 1;
    std::optional<int> cores;
    if (argc < 3 || std::string_view(argv[1]) != "fit") {
        throw std::invalid_argument("expected a fit or download command");
    }
    for (int i = 2; i < argc; ++i) {
        std::string_view argument = argv[i];
        std::optional<std::string_view> inline_value;
        if (argument.starts_with("--threads=") || argument.starts_with("--parallel-fits=") ||
            argument.starts_with("--cores=")) {
            const auto separator = argument.find('=');
            inline_value = argument.substr(separator + 1);
            argument = argument.substr(0, separator);
        }
        if (argument == "--dry") {
            dry = true;
        } else if (argument == "--overwrite") {
            overwrite = true;
        } else if (argument == "--output" || argument == "--verbosity" || argument == "--report" ||
                   argument == "--threads" || argument == "--parallel-fits" || argument == "--cores") {
            if (!inline_value) {
                ++i;
                if (i == argc || std::string_view(argv[i]).starts_with("--")) {
                    throw std::invalid_argument("missing value for " + std::string(argument));
                }
            }
            const std::string_view value = inline_value ? *inline_value : argv[i];
            if (argument == "--cores") {
                cores = value == "auto" ? 0 : positive_count(value, argument);
            } else if (argument == "--threads") {
                threads = value == "auto" ? 0 : positive_count(value, argument);
            } else if (argument == "--parallel-fits") {
                parallel_fits = positive_count(value, argument);
            } else if (argument == "--output") {
                // An empty name (an unset shell variable) must not pass for no --output: that saves into the input.
                if (value.empty()) throw std::invalid_argument("missing value for --output");
                output = value;
            } else if (argument == "--verbosity" && value == "off") {
                verbosity = edi::VerbosityEnum::OFF;
            } else if (argument == "--verbosity" && value == "compact") {
                verbosity = edi::VerbosityEnum::COMPACT;
            } else if (argument == "--verbosity" && value == "full") {
                verbosity = edi::VerbosityEnum::FULL;
            } else if (argument == "--report" && (value == "human" || value == "machine")) {
                machine = value == "machine";
            } else {
                throw std::invalid_argument("invalid value for " + std::string(argument));
            }
        } else if (source.empty() && !argument.starts_with('-')) {
            source = argument;
        } else {
            throw std::invalid_argument("unexpected argument " + std::string(argument));
        }
    }
    if (source.empty() || (dry && !output.empty())) {
        throw std::invalid_argument("give a project and choose either --dry or --output");
    }
    return FitOptions{dry, overwrite, machine, source, output, verbosity, threads, parallel_fits, cores};
}

}  // namespace

// NOLINTNEXTLINE(bugprone-exception-escape): only libc++'s container growth past max_size() raises length_error here
int main(int argc, char** argv) {
    // The one message level, on every command (owner record 2026-11-09): taken out of the arguments
    // here, warning when not given.
    std::vector<char*> kept{argv[0]};
    std::string level = "warning";
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument(argv[index]);
        if (argument == "--log-level" && index + 1 < argc) {
            level = argv[++index];
        } else if (constexpr std::string_view prefix = "--log-level="; argument.starts_with(prefix)) {
            level.assign(argument.begin() + static_cast<std::ptrdiff_t>(prefix.size()), argument.end());
        } else {
            kept.push_back(argv[index]);
        }
    }
    try {
        edi::set_log_level(level);
    } catch (const std::invalid_argument& error) {
        std::cerr << "edi: " << error.what() << '\n';
        return 2;
    }
    argc = static_cast<int>(kept.size());
    kept.push_back(nullptr);
    argv = kept.data();
    if (argc == 2 && std::string_view(argv[1]) == "--version") {
#ifdef EDI_CLI_VERSION
        std::cout << "edi " << EDI_CLI_VERSION << '\n';
#else
        std::cout << "easydiffraction (edi core " << edi::core_version() << ")\n";
#endif
        return 0;
    }
    if ((argc == 2 && std::string_view(argv[1]) == "--help") ||
        (argc == 3 && std::string_view(argv[1]) == "fit" && std::string_view(argv[2]) == "--help")) {
        std::cout << usage << edi_cli::download_usage();
        return 0;
    }
    if (const int code = edi_cli::run_downloads(argc, argv); code >= 0) return code;

    // export PROGRAM PROJECT DIRECTORY [--fixed], and export-fullprof, the same command for FullProf.
    if (argc >= 2 && (std::string_view(argv[1]) == "export" || std::string_view(argv[1]) == "export-fullprof")) {
        return run_export(argc, argv);
    }

    if (argc >= 2 && std::string_view(argv[1]) == "bonds") return run_bonds(argc, argv);

    if (argc >= 2 && std::string_view(argv[1]) == "instrument") return run_instrument(argc, argv);

    FitOptions options;
    try {
        options = parse_fit_options(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << "edi: " << error.what() << '\n' << usage << edi_cli::download_usage();
        return 2;
    }
    try {
        edi::set_engine_threads(options.threads);
        edi::set_scan_workers(options.parallel_fits);
        if (options.cores) edi::set_cores_for_fitting(*options.cores);
        const std::string unfitted =
            fit(options.source, options.output, options.dry, options.overwrite, options.verbosity, options.machine);
        if (!unfitted.empty()) {
            std::cerr << "edi fit: " << unfitted << '\n';
            return 1;
        }
    } catch (const std::exception& error) {
        std::cerr << "edi fit: " << error.what() << '\n';
        if (options.machine) std::cout << edi::error_report(options.verbosity);
        return 1;
    }
}
