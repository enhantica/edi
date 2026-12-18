// SPDX-License-Identifier: BSD-3-Clause
// ADR-0145: a pattern's numbers as CSV, for one shown dataset, for every dataset of a scan, and for each file a scan
// fit finishes.
#include "edi/pattern_export.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <random>
#include <stdexcept>

#include "crysta/project_output.hpp"
#include "edi/ascii_text.hpp"
#include "edi/hdf5_blocks.hpp"
#include "edi/io.hpp"
#include "edi/safe_names.hpp"
#include "edi/selectors.hpp"
#include "edi/symmetry.hpp"

namespace edi {

namespace fs = std::filesystem;

namespace {

void append_number(std::string& out, double value) {
    if (!std::isfinite(value)) return;  // not there: an empty cell
    std::array<char, 32> buffer{};
    const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    out.append(buffer.data(), result.ptr);
}

// A header cell, quoted when a structure's name would break the row.
std::string header_cell(const std::string& name) {
    if (name.find_first_of(",\"\r\n") == std::string::npos) return name;
    std::string out = "\"";
    for (const char c : name) {
        if (c == '"') out += '"';
        out += c;
    }
    return out + '"';
}

struct CsvColumn {
    std::string name;
    const std::vector<double>* values = nullptr;
};

std::string table_csv(const std::vector<CsvColumn>& columns, std::size_t rows) {
    std::string out;
    out.reserve((rows + 1) * columns.size() * 16);
    for (std::size_t c = 0; c < columns.size(); ++c) {
        if (c != 0) out += ',';
        out += header_cell(columns[c].name);
    }
    out += '\n';
    for (std::size_t row = 0; row < rows; ++row) {
        for (std::size_t c = 0; c < columns.size(); ++c) {
            if (c != 0) out += ',';
            append_number(out, (*columns[c].values)[row]);
        }
        out += '\n';
    }
    return out;
}

std::string axis_name(const ExperimentBase& experiment) {
    return experiment.effective_beam_mode() == BeamModeEnum::CONSTANT_WAVELENGTH ? "two_theta" : "time_of_flight";
}

std::string reflections_csv(const Project& project, std::size_t index, const std::vector<double>* frame = nullptr) {
    const ExperimentBase& experiment = *project.experiments[index];
    const ReflnDataBase& refln = *experiment.reflections;
    const bool measured = refln.size() > 0;
    const bool current = frame != nullptr || experiment.computed_current();
    const std::size_t rows = measured ? refln.size() : current ? refln.generated_index_h.size() : 0;
    if (rows == 0 || (measured && !refln.rectangular())) return {};
    const auto numbers = [rows](const auto& from) {
        std::vector<double> out(rows);
        for (std::size_t i = 0; i < rows; ++i) out[i] = static_cast<double>(from[i]);
        return out;
    };
    const std::array<std::vector<double>, 3> hkl =
        measured ? std::array{numbers(refln.index_h), numbers(refln.index_k), numbers(refln.index_l)}
                 : std::array{numbers(refln.generated_index_h), numbers(refln.generated_index_k),
                              numbers(refln.generated_index_l)};
    std::vector<CsvColumn> columns{{"index_h", &hkl[0]}, {"index_k", &hkl[1]}, {"index_l", &hkl[2]}};
    const std::vector<double>& s = refln.sin_theta_over_lambda.values();
    const std::vector<double>& calc = frame != nullptr ? *frame : refln.intensity_calc.values();
    if (current && s.size() == rows) columns.push_back({"sin_theta_over_lambda", &s});
    if (measured) {
        columns.push_back({"intensity_meas", &refln.intensity_meas.get()});
        columns.push_back({"intensity_meas_su", &refln.intensity_meas_su.get()});
    }
    std::vector<double> nuclear;
    std::vector<double> magnetic;
    if (current && calc.size() == rows) {
        columns.push_back({"intensity_calc", &calc});
        const std::vector<double> share =
            frame != nullptr ? std::vector<double>() : single_crystal_nuclear_share(project, index);
        if (share.size() == rows && !experiment.linked_structures.empty()) {
            nuclear.resize(rows);
            magnetic.resize(rows);
            for (std::size_t i = 0; i < rows; ++i) {
                nuclear[i] = calc[i] * share[i];
                magnetic[i] = calc[i] - nuclear[i];
            }
            const std::string structure = "[" + experiment.linked_structures[0]->structure_id.value() + "]";
            columns.push_back({"intensity_calc_nuclear" + structure, &nuclear});
            columns.push_back({"intensity_calc_magnetic" + structure, &magnetic});
        }
    }
    return table_csv(columns, rows);
}

// A dataset's name without its extension: the part after the last dot when it looks like one, a letter in it, so
// `run_4.2` keeps its temperature.
std::string without_extension(const std::string& name) {
    const std::size_t dot = name.rfind('.');
    if (dot == std::string::npos || dot == 0 || dot + 1 == name.size() || name.size() - dot > 9) return name;
    bool letter = false;
    for (const char c : name.substr(dot + 1)) {
        const char lower = ascii_lower(c);
        const bool alpha = lower >= 'a' && lower <= 'z';
        if (!alpha && (c < '0' || c > '9')) return name;
        letter = letter || alpha;
    }
    return letter ? name.substr(0, dot) : name;
}

std::string file_stem(const std::string& name) {
    std::string out;
    for (const char c : name) {
        const auto byte = static_cast<unsigned char>(c);
        out += byte < 0x20 || byte == 0x7f || std::string_view("/\\:*?\"<>|").find(c) != std::string_view::npos ? '_' : c;
    }
    while (!out.empty() && (out.back() == '.' || out.back() == ' ')) out.pop_back();
    // Room for the experiment, a suffix and the extension in the 255 bytes a name may take, cut between characters.
    if (out.size() > 200) {
        std::size_t end = 200;
        while (end > 0 && (static_cast<unsigned char>(out[end]) & 0xC0U) == 0x80U) --end;
        out.resize(end);
    }
    if (admitted_name(out, false, NameRule::project)) return out;
    // Bytes that are not UTF-8, which only some systems allow; then a name Windows keeps for a device.
    if (!admitted_name(out + '_', false, NameRule::project))
        std::replace_if(out.begin(), out.end(), [](char c) { return static_cast<unsigned char>(c) >= 0x80U; }, '_');
    return out + '_';
}

std::vector<std::string> experiment_names(const Project& project, const ScanDatasets& listing) {
    std::vector<std::string> names;
    if (listing.joint())
        for (const auto& experiment : project.experiments) names.push_back(experiment->name.value());
    return names;
}

}  // namespace

std::string pattern_csv(const PatternSource& source, std::string_view axis) {
    if (!source.x || source.x->empty()) return {};
    const std::size_t rows = source.x->size();
    std::vector<CsvColumn> columns;
    const auto add = [&](std::string name, const PatternSource::Column& values) {
        if (values && values->size() == rows) columns.push_back({std::move(name), values.get()});
    };
    add(std::string(axis), source.x);
    add("intensity_meas", source.meas);
    add("intensity_meas_su", source.su);
    add("intensity_calc", source.calc);
    add("intensity_bkg", source.bkg);
    // The same parts as the .edi lists: every structure's nuclear part, then the magnetic part of each that has one,
    // zeros included.
    const PatternSource::Contributions& parts = source.contributions;
    for (std::size_t k = 0; k < parts.structures.size(); ++k)
        add("intensity_calc_nuclear[" + parts.structures[k] + "]", parts.nuclear[k]);
    for (std::size_t k = 0; k < parts.structures.size(); ++k)
        add("intensity_calc_magnetic[" + parts.structures[k] + "]", parts.magnetic[k]);
    return table_csv(columns, rows);
}

std::string pattern_axis_name(const Project& project, std::size_t index) {
    return axis_name(*project.experiments[index]);
}

std::string experiment_csv(const Project& project, std::size_t index) {
    const ExperimentBase& experiment = *project.experiments[index];
    if (experiment.reflections.has_value()) return reflections_csv(project, index);
    return pattern_csv(capture_pattern(project, index), axis_name(experiment));
}

std::string shown_reflections_csv(const Project& project, std::size_t index, const std::vector<double>& frame) {
    const ExperimentBase& experiment = *project.experiments[index];
    if (!experiment.reflections.has_value() || frame.size() != experiment.reflections->size()) return {};
    return reflections_csv(project, index, &frame);
}

std::vector<std::vector<std::string>> pattern_file_names(const std::vector<std::string>& datasets,
                                                         const std::vector<std::string>& experiments) {
    std::vector<std::vector<std::string>> out;
    out.reserve(datasets.size());
    std::set<std::string> taken;
    for (const std::string& dataset : datasets) {
        const std::string base = without_extension(dataset);
        std::vector<std::string>& names = out.emplace_back();
        for (std::size_t e = 0; e < std::max<std::size_t>(experiments.size(), 1); ++e) {
            const std::string stem = file_stem(experiments.size() > 1 ? base + "_" + experiments[e] : base);
            std::string name = stem;
            for (std::size_t copy = 2; !taken.insert(ascii_lower(name)).second; ++copy)
                name = stem + "_" + std::to_string(copy);
            names.push_back(name + ".csv");
        }
    }
    return out;
}

PatternOutput estimate_scan_patterns(const Project& scan, std::size_t datasets) {
    // Digits a cell takes with its separator: a position or a count a few, a calculated number or an s.u. almost all a
    // double has.
    constexpr std::uint64_t kShort = 9;
    constexpr std::uint64_t kLong = 18;
    PatternOutput out;
    const std::size_t experiments = scan.sequential_fit.joint() ? scan.experiments.size() : std::min<std::size_t>(scan.experiments.size(), 1);
    for (std::size_t e = 0; e < experiments; ++e) {
        const ExperimentBase& experiment = *scan.experiments[e];
        out.files += datasets;
        if (!experiment.data || experiment.data->two_theta.has_value() == experiment.data->time_of_flight.has_value()) continue;
        std::uint64_t contributions = 0;
        for (const auto& link : experiment.linked_structures) {
            if (!link->enabled.get()) continue;
            ++contributions;
            for (const auto& structure : scan.structures)
                if (structure->name.value() == link->structure_id.value() && structure_magnetic(*structure) &&
                    structure->calc_method.empty())
                    ++contributions;
        }
        const std::uint64_t row = (2 * kShort) + kLong + (kLong * (2 + contributions));
        out.bytes += datasets * experiment.data->axis().size() * row;
    }
    return out;
}

PatternOutput estimate_fit_patterns(const Project& scan, bool fresh) {
    // The fit decides its pass only as it starts: any run that may take a new one is asked about as one.
    fresh = fresh || fit_kind(scan) == "parametric" || !scan.sequential_fit.starts.empty();
    const ScanDatasets listing = scan_datasets(scan);
    std::size_t datasets = listing.files.size();
    const std::string& root = scan.path.empty() ? scan.scan_data_root : scan.path;
    if (!fresh && !root.empty()) {
        // A resumed fit writes a file for every dataset it fits, whether one is there or not, and then one for each
        // dataset fitted before that misses any of its files.
        const ScanResultIndex index = index_scan_results(scan, listing);
        if (!index.error.empty()) return estimate_scan_patterns(scan, datasets);
        const auto names = pattern_file_names(listing.files, experiment_names(scan, listing));
        datasets = 0;
        for (std::size_t place = 0; place < names.size(); ++place) {
            const bool done = place < index.rows.size() && index.rows[place].offset >= 0;
            const bool fitted = done && std::isfinite(index.rows[place].reduced_chi_square);
            const bool missing = std::any_of(names[place].begin(), names[place].end(), [&](const std::string& name) {
                std::error_code ignored;
                return !fs::exists(fs::path(root) / kPatternsFolder / name, ignored);
            });
            if (!done || (fitted && missing)) ++datasets;
        }
    }
    return estimate_scan_patterns(scan, datasets);
}

std::vector<Edit::ScanValue> scan_dataset_values(const Project& scan, const ScanResultIndex& index,
                                                 const std::vector<std::string>& row,
                                                 const std::vector<std::string>& start_row, bool start_known) {
    // Every parameter at the template's state, then the results row's value and uncertainty over it. The row was
    // checked as it was read: a cell that does not convert now refuses, never falling back to the template's value.
    std::vector<Edit::ScanValue> values;
    std::set<std::string> free;  // the parameters the fit refined: a `nan` s.u. of one of them is undefined
    for (const NamedSlot& slot : named_slots(const_cast<Project&>(scan))) {
        values.push_back({slot.unique_name, slot.parameter->value.get(), slot.parameter->uncertainty.get(), std::nullopt});
        if (slot.parameter->free.get()) free.insert(slot.unique_name);
    }
    if (row.empty()) return values;
    std::map<std::string, const ScanParameterColumns*> columns;
    for (const ScanParameterColumns& parameter : index.parameters) columns.emplace(parameter.name, &parameter);
    std::map<std::string, std::size_t> inputs;
    for (const ScanFactorColumn& input : index.inputs) inputs.emplace(input.name, input.value);
    for (Edit::ScanValue& value : values) {
        const std::string column = scan_results_column(value.unique_name);
        const auto found = columns.find(column);
        if (found == columns.end()) {
            // A parameter the results do not record keeps the template's value; its s.u. belonged to an
            // earlier fit, not to the one this row records. A fixed input the fit used is that fit's
            // value, without an s.u.
            value.uncertainty.reset();
            if (const auto input = inputs.find(column);
                input != inputs.end() && input->second < row.size() && !row[input->second].empty()) {
                double number = 0.0;
                if (!parse_scan_number(row[input->second], number)) {
                    throw std::invalid_argument("analysis/results.csv: the row's 'input." + input->first +
                                                "' cell is not a number");
                }
                value.value = number;
            }
            continue;
        }
        double number = 0.0;
        double uncertainty = 0.0;
        const std::string& uncertainty_cell = row.at(found->second->uncertainty);
        if (!parse_scan_number(row.at(found->second->value), number) ||
            (uncertainty_cell != "nan" && !parse_scan_number(uncertainty_cell, uncertainty))) {
            throw std::invalid_argument("analysis/results.csv: the row's '" + found->second->name +
                                        "' cells are not numbers");
        }
        // Where the dataset's fit started: its predecessor's written cell in a sequential scan, else the template's
        // value. Start and Change read it (the owner, 2026-11-17).
        double started = value.value;
        if (!start_row.empty() && !parse_scan_number(start_row.at(found->second->value), started)) {
            throw std::invalid_argument("analysis/results.csv: the starting row's '" + found->second->name +
                                        "' cell is not a number");
        }
        if (start_known) value.start = started;
        value.value = number;
        // "nan": the fit gave this parameter no s.u.; a free one's is undefined (NaN, as a single fit leaves it, so
        // the table marks it), a fixed one has none.
        if (uncertainty_cell == "nan") {
            value.uncertainty = free.contains(value.unique_name)
                                    ? std::optional<double>(std::numeric_limits<double>::quiet_NaN())
                                    : std::nullopt;
        } else {
            value.uncertainty = uncertainty;
        }
    }
    return values;
}

ScanPatterns::ScanPatterns(const Project& scan) : ScanPatterns(scan, scan_datasets(scan)) {}

ScanPatterns::ScanPatterns(const Project& scan, ScanDatasets listing)
    : scan_(scan), listing_(std::move(listing)), index_(index_scan_results(scan_, listing_)) {
    if (!index_.error.empty()) throw std::invalid_argument(index_.error);
    if (listing_.joint()) rule_ = SeriesBankRule(scan_);
    names_ = pattern_file_names(listing_.files, experiment_names(scan_, listing_));
}

const ScanResultIndex::Row* ScanPatterns::row(std::size_t place) const {
    return place < index_.rows.size() && index_.rows[place].offset >= 0 ? &index_.rows[place] : nullptr;
}

bool ScanPatterns::fitted(std::size_t place) const {
    // A refused fit's row holds no values.
    return place < index_.rows.size() && index_.rows[place].offset >= 0 &&
           std::isfinite(index_.rows[place].reduced_chi_square);
}

std::vector<std::string> ScanPatterns::csv(std::size_t place) const {
    const std::string& file = listing_.files.at(place);
    const bool fitted = this->fitted(place);
    std::vector<std::string> row;
    if (fitted) {
        row = read_scan_row(scan_, index_.rows[place].offset);
        if (scan_row_digest(row) != index_.rows[place].digest)
            throw std::invalid_argument("analysis/results.csv changed while the patterns were saved");
    }
    Project shown(scan_);
    std::vector<Edit::ScanValue> values = scan_dataset_values(scan_, index_, row);
    Edit::ScanIntensities intensities = scan_point_intensities(scan_, fitted ? row.front() : std::string(), fitted);
    const nexus::ServingScope pin(scan_.linked_series_file, scan_.linked_series_serving);
    if (listing_.joint()) {
        if (fitted) {
            const auto own = series_point_values(scan_, file, series_point_check(rule_, listing_, index_, place));
            for (Edit::ScanValue& value : values) {
                if (const auto found = own.find(value.unique_name); found != own.end()) {
                    value.value = found->second.value;
                    value.uncertainty = found->second.uncertainty;
                }
            }
        }
        const std::vector<std::string>& files = listing_.point_files.at(place);
        if (files.size() != shown.experiments.size())
            throw std::invalid_argument("it has " + std::to_string(files.size()) + " files for " +
                                        std::to_string(shown.experiments.size()) + " experiments");
        std::vector<PdDataBase> data;
        data.reserve(files.size());
        for (std::size_t e = 0; e < files.size(); ++e)
            data.push_back(read_scan_dataset(listing_.directory, files[e], shown.experiments[e]->effective_beam_mode()));
        Edit::series_view(shown, std::move(values), std::move(data), std::move(intensities))();
    } else {
        ExperimentBase& experiment = shown.experiment();
        Edit::scan_view(shown, experiment, std::move(values),
                        read_scan_dataset(listing_.directory, file, experiment.effective_beam_mode(),
                                          experiment_calibration(shown.experiment())),
                        std::move(intensities))();
    }
    apply_relations(shown);
    shown.calculate();
    std::vector<std::string> out;
    for (std::size_t e = 0; e < names_.at(place).size(); ++e) out.push_back(experiment_csv(shown, e));
    return out;
}

PatternsWritten export_scan_patterns(const ScanPatterns& patterns,
                                     const std::function<void(const std::string&, const std::string&)>& write,
                                     const std::function<bool()>& cancelled,
                                     const std::function<void(std::size_t)>& progress) {
    PatternsWritten out;
    for (std::size_t place = 0; place < patterns.datasets(); ++place) {
        if (cancelled && cancelled()) {
            out.cancelled = true;
            return out;
        }
        std::vector<std::string> texts;
        try {
            texts = patterns.csv(place);
        } catch (const std::exception& refusal) {
            out.failed.emplace_back(patterns.dataset(place), refusal.what());
        }
        for (std::size_t e = 0; e < texts.size(); ++e) {
            write(patterns.names(place)[e], texts[e]);
            ++out.files;
        }
        if (progress) progress(place + 1);
    }
    return out;
}

void write_pattern_file(const std::string& root, const std::string& folder, const std::string& name,
                        const std::string& text) {
    // Project output (ADR-0039), written by the engine's writer, which makes the folder.
    try {
        crysta::output::replace_file(root, (fs::path(root) / folder / name).string(), text);
    } catch (const std::invalid_argument& refusal) {
        throw std::runtime_error(refusal.what());
    }
}

namespace {
// A name no other writer uses, for a staging folder or a file written before it takes its place.
std::string unique_token() {
    std::random_device device;
    const std::uint64_t token = (static_cast<std::uint64_t>(device()) << 32U) ^ device() ^
                                static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    return std::format("{:016x}", token);
}
}  // namespace

bool create_pattern_file(const std::string& root, const std::string& folder, const std::string& name,
                         const std::string& text) {
    const fs::path directory = folder.empty() ? fs::path(root) : fs::path(root) / folder;
    std::error_code error;
    fs::create_directories(directory, error);
    if (error) throw std::runtime_error("cannot make " + directory.string() + " (" + error.message() + ")");
    const fs::path path = directory / name;
    // Written whole under a name of its own, then linked to its own name, which fails when anything has it: the file
    // appears complete or not at all, and one another writer made meanwhile is kept.
    const fs::path part = directory / ("." + name + "." + unique_token() + ".part");
    if (!crysta::output::write_temporary_file(part, text)) throw std::runtime_error("cannot write " + path.string());
    fs::create_hard_link(part, path, error);
    std::error_code ignored;
    if (!error) {
        fs::remove(part, ignored);
        return true;
    }
    if (error == std::errc::file_exists) {
        fs::remove(part, ignored);
        return false;
    }
    // A file system without hard links (the browser's): created exclusively and written in place.
    fs::remove(part, ignored);
    if (error != std::errc::operation_not_supported && error != std::errc::function_not_supported &&
        error != std::errc::operation_not_permitted)
        throw std::runtime_error("cannot write " + path.string() + " (" + error.message() + ")");
    const int fd = crysta::output::open_new_file(path);
    if (fd < 0) {
        if (errno == EEXIST) return false;
        throw std::runtime_error("cannot write " + path.string());
    }
    if (!crysta::output::write_and_close(fd, text)) {
        fs::remove(path, ignored);
        throw std::runtime_error("cannot write " + path.string());
    }
    return true;
}

namespace {
// A staging folder no other writer uses, so a fit that is refused, or one that starts while another runs, cannot
// remove or promote the other's files.
std::string staging_folder() { return std::format("{}/.staging-{}", kPatternsFolder, unique_token()); }
}  // namespace

FittedPatternFiles::FittedPatternFiles(const Project& scan, std::string root, bool staged)
    : root_(std::move(root)), staging_(staged ? staging_folder() : std::string()), staged_(staged) {
    listing_ = scan_datasets(scan);
    datasets_ = listing_.files;
    names_ = pattern_file_names(listing_.files, experiment_names(scan, listing_));
    places_ = scan_places(listing_);
    for (const auto& experiment : scan.experiments) axes_.push_back(axis_name(*experiment));
    // The rows a later backfill may write files for: those there now. A row that changes during or after the fit
    // belongs to another result set, whose own fit writes its files.
    // Results that cannot be read now give no backfill; the fit itself reports why. A row is known by its fit, not
    // by its cells: the engine rewrites retained rows of an older results file in its newer form before it appends,
    // keeping their values.
    start_rows_.assign(listing_.files.size(), std::nullopt);
    try {
        const ScanResultIndex index = index_scan_results(scan, listing_);
        if (index.error.empty())
            for (std::size_t place = 0; place < index.rows.size() && place < start_rows_.size(); ++place)
                if (const ScanResultIndex::Row& row = index.rows[place]; row.offset >= 0)
                    start_rows_[place] = RowFit{row.reduced_chi_square, row.iterations, row.converged};
    } catch (const std::exception&) {
        start_rows_.assign(listing_.files.size(), std::nullopt);
    }
}

FittedPatternFiles::~FittedPatternFiles() {
    if (staged_) remove_staging();
}

void FittedPatternFiles::remove_staging() noexcept {
    std::error_code ignored;
    if (!staging_.empty()) fs::remove_all(fs::path(root_) / staging_, ignored);
}

void FittedPatternFiles::write(const std::string& name, const std::string& text) {
    if (!problem_.empty()) return;  // a full or read-only disk is reported once, not tried again for every file
    try {
        write_pattern_file(root_, staged_ ? staging_ : kPatternsFolder, name, text);
        if (staged_) staged_names_.push_back(name);
        else written_.insert(name);
    } catch (const std::exception& refusal) {
        problem_ = refusal.what();
    }
}

void FittedPatternFiles::commit() {
    if (!staged_) return;
    for (const std::string& name : staged_names_) {
        if (!problem_.empty()) break;
        try {
            const fs::path from = fs::path(root_) / staging_ / name;
            std::ifstream in(from, std::ios::binary);
            if (!in.is_open()) throw std::runtime_error("cannot read " + from.string());
            const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (in.bad()) throw std::runtime_error("cannot read " + from.string());
            write_pattern_file(root_, kPatternsFolder, name, text);
            written_.insert(name);
        } catch (const std::exception& refusal) {
            problem_ = refusal.what();
        }
    }
    staged_names_.clear();
    remove_staging();
    staged_ = false;  // what finish adds goes straight into place
}

void FittedPatternFiles::fitted(const std::string& dataset, const std::vector<PatternSource>& patterns) {
    const auto place = places_.find(dataset);
    if (place == places_.end()) return;
    const std::vector<std::string>& names = names_[place->second];
    for (std::size_t e = 0; e < names.size() && e < patterns.size() && e < axes_.size(); ++e)
        write(names[e], pattern_csv(patterns[e], axes_[e]));
}

void FittedPatternFiles::finish(const Project& scan, const std::function<bool()>& cancelled) {
    const auto missing = [this](std::size_t place) {
        std::error_code ignored;
        return std::any_of(names_[place].begin(), names_[place].end(), [&](const std::string& name) {
            return !written_.contains(name) && !fs::exists(fs::path(root_) / kPatternsFolder / name, ignored);
        });
    };
    std::optional<ScanPatterns> patterns;
    for (std::size_t place = 0; place < names_.size() && problem_.empty(); ++place) {
        if (cancelled && cancelled()) return;
        if (place >= start_rows_.size() || !start_rows_[place] || !missing(place)) continue;
        try {
            if (!patterns) patterns.emplace(scan, listing_);
            const ScanResultIndex::Row* row = patterns->row(place);
            if (!patterns->fitted(place) || row == nullptr ||
                RowFit{row->reduced_chi_square, row->iterations, row->converged} != *start_rows_[place])
                continue;
            // Only the missing files, each created only when no file has its name by then: a bank whose file is
            // there, or that another fit writes meanwhile, keeps it.
            const std::vector<std::string> texts = patterns->csv(place);
            for (std::size_t e = 0; e < texts.size(); ++e) {
                const std::string& name = patterns->names(place).at(e);
                if (written_.contains(name)) continue;
                if (create_pattern_file(root_, kPatternsFolder, name, texts[e])) written_.insert(name);
            }
        } catch (const std::exception& refusal) {
            problem_ = datasets_[place] + ": " + refusal.what();
        }
    }
}

}  // namespace edi
