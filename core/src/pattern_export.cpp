// SPDX-License-Identifier: BSD-3-Clause
// ADR-0145: a pattern's numbers as CSV, for one shown dataset, for every dataset of a scan, and for each file a scan
// fit finishes.
#include "edi/pattern_export.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>

#include "crysta/project_output.hpp"
#include "crysta/results_publication.hpp"
#include "edi/ascii_text.hpp"
#include "edi/hdf5_blocks.hpp"
#include "edi/history.hpp"
#include "edi/io.hpp"
#include "edi/project_archive.hpp"
#include "edi/safe_names.hpp"
#include "edi/selectors.hpp"
#include "edi/sharing.hpp"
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

std::size_t decimals_of(std::string_view number) {
    const std::size_t dot = number.find('.');
    return dot == std::string_view::npos ? 0 : number.size() - dot - 1;
}

// The digits that read back as `value`, without an exponent; empty when there is no value.
std::string plain_number(double value) {
    if (!std::isfinite(value)) return {};
    std::array<char, 1100> buffer{};
    const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value, std::chars_format::fixed);
    return {buffer.data(), result.ptr};
}

// A calculated value with `decimals` decimals, filled up with zeros where it has fewer.
void append_rounded(std::string& out, double value, std::size_t decimals) {
    std::string text = plain_number(value);
    if (text.empty()) return;
    if (decimals_of(text) > decimals) {
        std::array<char, 1100> buffer{};
        const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value, std::chars_format::fixed,
                                          static_cast<int>(decimals));
        text.assign(buffer.data(), result.ptr);
    }
    const std::size_t held = decimals_of(text);
    if (held == 0 && decimals > 0) text += '.';
    text.append(decimals - held, '0');
    if (text.front() == '-' && text.find_first_not_of("-0.") == std::string::npos) text.erase(0, 1);
    out += text;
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
    bool calculated = false;  // written with the measured intensities' decimals
};

// The decimals of the calculated columns: the most any measured intensity of the table has, at least two. Without
// measured intensities there is nothing to follow and every digit is kept.
std::optional<std::size_t> calculated_decimals(const std::vector<CsvColumn>& columns) {
    const auto measured = std::find_if(columns.begin(), columns.end(),
                                       [](const CsvColumn& column) { return column.name == "intensity_meas"; });
    if (measured == columns.end()) return std::nullopt;
    std::size_t decimals = 2;
    bool any = false;
    for (const double value : *measured->values) {
        if (!std::isfinite(value)) continue;
        any = true;
        decimals = std::max(decimals, decimals_of(plain_number(value)));
    }
    return any ? std::optional(decimals) : std::nullopt;
}

std::string table_csv(const std::vector<CsvColumn>& columns, std::size_t rows) {
    const std::optional<std::size_t> decimals = calculated_decimals(columns);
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
            const double value = (*columns[c].values)[row];
            if (columns[c].calculated && decimals) append_rounded(out, value, *decimals);
            else append_number(out, value);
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
    if (!experiment.reflections) return {};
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
        columns.push_back({"intensity_calc", &calc, true});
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
            columns.push_back({"intensity_calc_nuclear" + structure, &nuclear, true});
            columns.push_back({"intensity_calc_magnetic" + structure, &magnetic, true});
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

constexpr const char* kFitNotPhysical =
    "The calculated pattern is not physical: its fit has a negative surface roughness factor. "
    "Correct the surface roughness, fit again and save";

}  // namespace

std::string pattern_csv(const PatternSource& source, std::string_view axis) {
    if (!source.x || source.x->empty()) return {};
    // A file is read by programs that know no mark, so such a curve is refused, not marked.
    if (source.calc && source.calc.negative_roughness())
        throw NotPhysicalPattern(
            "The calculated pattern is not physical: a reflection has a negative surface roughness factor. "
            "Correct the surface roughness and save again");
    const std::size_t rows = source.x->size();
    std::vector<CsvColumn> columns;
    const auto add = [&](std::string name, const PatternSource::Column& values, bool calculated = false) {
        if (values && values->size() == rows) columns.push_back({std::move(name), values.get(), calculated});
    };
    add(std::string(axis), source.x);
    add("intensity_meas", source.meas);
    add("intensity_meas_su", source.su);
    add("intensity_calc", source.calc.samples(), true);
    add("intensity_bkg", source.bkg, true);
    // The same parts as the .edi lists: every structure's nuclear part, then the magnetic part of each that has one,
    // zeros included.
    const PatternSource::Contributions& parts = source.contributions;
    for (std::size_t k = 0; k < parts.structures.size(); ++k)
        add("intensity_calc_nuclear[" + parts.structures[k] + "]", parts.nuclear[k], true);
    for (std::size_t k = 0; k < parts.structures.size(); ++k)
        add("intensity_calc_magnetic[" + parts.structures[k] + "]", parts.magnetic[k], true);
    return table_csv(columns, rows);
}

std::string pattern_axis_name(const Project& project, std::size_t index) {
    return axis_name(*project.experiments[index]);
}

std::string shown_pattern_csv(const Project& project, std::size_t index, const PatternSource& source) {
    const ExperimentBase& experiment = *project.experiments[index];
    if (source.calc && fit_not_physical(project, experiment))
        throw NotPhysicalPattern(kFitNotPhysical);
    return pattern_csv(source, axis_name(experiment));
}

std::string experiment_csv(const Project& project, std::size_t index) {
    const ExperimentBase& experiment = *project.experiments[index];
    if (experiment.reflections.has_value()) return reflections_csv(project, index);
    return shown_pattern_csv(project, index, capture_pattern(project, index));
}

std::string shown_reflections_csv(const Project& project, std::size_t index, const std::vector<double>& frame) {
    const ExperimentBase& experiment = *project.experiments[index];
    if (!experiment.reflections.has_value() || frame.size() != experiment.reflections->size()) return {};
    return reflections_csv(project, index, &frame);
}

std::string export_file_stem(const std::string& name) { return file_stem(name); }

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
    // Digits a cell takes with its separator: a position, a count or a calculated number beside measured ones a few,
    // an s.u. or a calculated number on its own almost all a double has.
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
        const std::uint64_t calculated = experiment.data->intensity_meas.get().empty() ? kLong : kShort;
        const std::uint64_t row = (2 * kShort) + kLong + (calculated * (2 + contributions));
        out.bytes += datasets * experiment.data->axis().size() * row;
    }
    return out;
}

PatternOutput estimate_fit_patterns(const Project& scan, std::size_t datasets, std::size_t processed, bool fresh) {
    // A parametric fit writes none (Save data saves its patterns after it). A sequential one decides its pass only as it
    // starts: any run that may take a new one is asked about as one. A resumed run writes a file for each dataset it
    // fits.
    if (fit_kind(scan) == "parametric") return estimate_scan_patterns(scan, 0);
    fresh = fresh || !scan.sequential_fit.starts.empty();
    return estimate_scan_patterns(scan, fresh ? datasets : datasets - std::min(processed, datasets));
}

namespace {
// The s.u. a results row gives a value, as the row's fit leaves it: the fit gave none, or exactly 0, for a parameter it
// varied where the data did not determine it, which is unknown; `nan` beside any other value is none. Only a fit that
// gave none could not tell the parameter apart.
void take_stored_uncertainty(Edit::ScanValue& value, const Uncertainty& su) {
    value.undetermined = value.fitted && !su.is_known();
    if (value.fitted && (!su.is_known() || *su == 0.0)) value.uncertainty = Uncertainty::unknown();
    else value.uncertainty = su.is_unknown() ? Uncertainty::none() : su;
}
}  // namespace

Edit::ScanValues scan_dataset_values(const Project& scan, const ScanResultIndex& index,
                                     const std::vector<std::string>& row) {
    // Every parameter at the template's state, then the results row's value and uncertainty over it. The row was
    // checked as it was read: a cell that does not convert now refuses, never falling back to the template's value.
    Edit::ScanValues values;
    std::set<std::string> free;  // the parameters the fit refined, for a row without starts
    for (const NamedSlot& slot : named_slots(const_cast<Project&>(scan))) {
        // A template's unknown s.u. says something of the dataset its fit measured, and of no other.
        const Uncertainty& su = slot.parameter->uncertainty.get();
        values.push_back({slot.unique_name, slot.parameter->value.get(), su.is_unknown() ? Uncertainty::none() : su,
                          std::nullopt});
        if (slot.parameter->free.get()) free.insert(slot.unique_name);
    }
    if (row.empty()) return values;
    values.fitted = true;
    const std::uint64_t digest = scan_row_digest(row);
    values.not_physical = std::any_of(index.rows.begin(), index.rows.end(), [digest](const ScanResultIndex::Row& each) {
        return each.offset >= 0 && each.digest == digest && each.termination == "not_physical";
    });
    std::map<std::string, const ScanParameterColumns*> columns;
    for (const ScanParameterColumns& parameter : index.parameters) columns.emplace(parameter.name, &parameter);
    std::map<std::string, std::size_t> inputs;
    for (const ScanFactorColumn& input : index.inputs) inputs.emplace(input.name, input.value);
    std::map<std::string, std::size_t> starts;
    for (const ScanFactorColumn& start : index.starts) starts.emplace(start.name, start.value);
    // What the row's fit refined: the parameters it has a start for, whatever is free now. A row without starts, of an
    // older project, is read with the free flags of now.
    const bool recorded = std::ranges::any_of(
        starts, [&row](const auto& start) { return start.second < row.size() && !row[start.second].empty(); });
    for (Edit::ScanValue& value : values) {
        const std::string column = scan_results_column(value.unique_name);
        // What this dataset's fit started from, where crysta saved it with the row (a bank's own too); never inferred.
        if (const auto start = starts.find(column);
            start != starts.end() && start->second < row.size() && !row[start->second].empty()) {
            double number = 0.0;
            if (!parse_scan_number(row[start->second], number)) {
                throw std::invalid_argument("analysis/results.csv: the row's 'start." + start->first +
                                            "' cell is not a number");
            }
            value.start = number;
        }
        const auto found = columns.find(column);
        if (found == columns.end()) {
            // A parameter the results do not record keeps the template's value; its s.u. belonged to an
            // earlier fit, not to the one this row records. A fixed input the fit used is that fit's
            // value, without an s.u.
            value.uncertainty = Uncertainty::none();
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
        double uncertainty = std::numeric_limits<double>::quiet_NaN();
        const std::string& uncertainty_cell = row.at(found->second->uncertainty);
        if (!parse_scan_number(row.at(found->second->value), number) ||
            (uncertainty_cell != "nan" && !parse_scan_number(uncertainty_cell, uncertainty))) {
            throw std::invalid_argument("analysis/results.csv: the row's '" + found->second->name +
                                        "' cells are not numbers");
        }
        value.value = number;
        value.fitted = recorded ? value.start.has_value() : free.contains(value.unique_name);
        take_stored_uncertainty(value, uncertainty);
    }
    return values;
}

namespace {

// The marker an unfinished write of the project leaves, as crysta writes them, or empty: a project write's journal in
// the folder (`.crysta-write-*`), a whole-project save's folder beside it (`.<name>.crysta-save-*`), and a results
// publication's journal (`analysis/.publishing`). Read under the project's lock, so none of them is still being made.
std::string unfinished_write(fs::path root) {
    if (!root.has_filename()) root = root.parent_path();  // a trailing separator
    std::error_code error;
    const auto any = [&error](const fs::path& folder, const std::string& prefix) {
        if (!fs::is_directory(folder, error)) return false;
        for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
            if (it->path().filename().string().starts_with(prefix)) return true;
        return false;
    };
    if (any(root, ".crysta-write-")) return "a write";
    if (root.has_parent_path() && any(root.parent_path(), "." + root.filename().string() + ".crysta-save-"))
        return "a save";
    if (fs::symlink_status(root / "analysis" / ".publishing", error).type() != fs::file_type::not_found)
        return "a fit's publication of its results";
    if (error && error != std::errc::no_such_file_or_directory) return "a write it cannot check (" + error.message() + ")";
    return {};
}

// A private copy of the scan's results files, read under the publication lock so no published set is seen half
// swapped. results.csv is copied first: a sequential fit writes each row's records before the row, so every whole
// row copied finds its records in the files copied after it. Removed with the last
// ScanPatterns that reads it.
std::shared_ptr<const std::string> snapshot_results(const Project& scan) {
    const std::string& root = scan.path.empty() ? scan.scan_data_root : scan.path;
    const fs::path folder = fs::path(root) / "analysis";
    const std::string made = fresh_archive_directory("patterns");
    std::shared_ptr<const std::string> copy(new std::string(made), [](const std::string* path) {
        remove_archive_directory(*path);
        delete path;
    });
    const fs::path into = fs::path(made) / "analysis";
    fs::create_directory(into);
    // The project's lock, which every writer of the project and every publication of its results holds: taken, no
    // other program is writing; a write marker still there is one that program left unfinished.
    std::optional<crysta::output::ProjectLock> reading;
    try {
        reading.emplace(fs::path(root));
    } catch (const std::exception& failure) {
        throw std::invalid_argument(std::string("the scan's results cannot be read while they may be written: ") +
                                    failure.what());
    }
    if (const std::string why = unfinished_write(fs::path(root)); !why.empty())
        throw std::invalid_argument("the project holds " + why +
                                    " that another program left unfinished: open the project again, which completes or "
                                    "undoes it, then save");
    std::error_code error;
    if (!fs::exists(folder, error)) {
        if (error) throw std::invalid_argument("the scan's results cannot be read: " + error.message());
        return copy;
    }
    // Every results file is copied; a results file name that is there but not a file is refused, as a read of the
    // results refuses it, never copied as absent.
    std::vector<std::string> names;
    for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        const std::string name = it->path().filename().string();
        if (name.starts_with(".")) continue;
        std::error_code type;
        if (it->is_regular_file(type)) names.push_back(name);
        else if (type || name.ends_with(".csv"))
            throw std::invalid_argument("analysis/" + name + ": it is there but is not a regular file");
    }
    if (error) throw std::invalid_argument("the scan's results cannot be listed: " + error.message());
    std::stable_partition(names.begin(), names.end(), [](const std::string& name) { return name == "results.csv"; });
    for (const std::string& name : names) {
        std::ifstream in(folder / name, std::ios::binary | std::ios::ate);
        const std::streamoff size = in.is_open() ? static_cast<std::streamoff>(in.tellg()) : -1;
        std::string bytes(size > 0 ? static_cast<std::size_t>(size) : 0, '\0');
        if (size < 0 || !in.seekg(0) || !in.read(bytes.data(), static_cast<std::streamsize>(bytes.size())))
            throw std::invalid_argument("analysis/" + name + " cannot be read");
        // A row being appended as it was read. In the results and the notes the reader judges it, as in the project's own
        // files; the records beside them belong to a row that is not there yet.
        if (name.ends_with(".csv") && name != "results.csv" && name != "results_experiments.csv" && name != "scan-notes.csv")
            bytes.resize(bytes.rfind('\n') == std::string::npos ? 0 : bytes.rfind('\n') + 1);
        std::ofstream out(into / name, std::ios::binary);
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!out) throw std::runtime_error("the results could not be copied for the save");
    }
    return copy;
}


// The scan as the export reads it: its results from the copy, its data folder still from the project's own place.
Project reading_snapshot(const Project& scan, const std::string& snapshot) {
    Project reads(scan);
    reads.path = snapshot;
    reads.scan_data_root = link_folder(scan);
    return reads;
}

}  // namespace


ScanPatterns::ScanPatterns(const Project& scan) : ScanPatterns(scan, scan_datasets(scan)) {}

ScanPatterns::ScanPatterns(const Project& scan, ScanDatasets listing)
    : snapshot_(snapshot_results(scan)),
      scan_(reading_snapshot(scan, *snapshot_)),
      listing_(std::move(listing)),
      index_(index_scan_results(scan_, listing_)) {
    if (!index_.error.empty()) throw std::invalid_argument(index_.error);
    if (index_.other_folder_unproven)
        throw std::invalid_argument("the results in analysis/ are of files in '" + index_.other_folder +
                                    "', a folder that cannot be followed, so it is not known whether they are the "
                                    "scan's: the patterns are not saved");
    if (listing_.joint()) rule_ = SeriesBankRule(scan_);
    names_ = pattern_file_names(listing_.files, experiment_names(scan_, listing_));
}

bool ScanPatterns::fitted(std::size_t place) const { return scan_row_fitted(index_, place); }

bool scan_row_fitted(const ScanResultIndex& index, std::size_t place) {
    return place < index.rows.size() && index.rows[place].offset >= 0 &&
           std::isfinite(index.rows[place].reduced_chi_square);
}

void overlay_series_point(Edit::ScanValues& values, const Project& scan, const ScanDatasets& listing,
                          int place, const SeriesPointCheck& own_check) {
    if (!listing.joint() || place < 0 || place >= static_cast<int>(listing.files.size())) return;
    const auto own = series_point_values(scan, listing.files[static_cast<std::size_t>(place)], own_check);
    // A bank's column also holds the values of the banks that held the parameter; the starts say which fitted it.
    const bool recorded =
        std::ranges::any_of(values, [](const Edit::ScanValue& value) { return value.start.has_value(); });
    for (Edit::ScanValue& value : values) {
        if (const auto found = own.find(value.unique_name); found != own.end()) {
            value.value = found->second.value;
            value.fitted = !recorded || value.start.has_value();
            take_stored_uncertainty(value, found->second.uncertainty);
        }
    }
}

namespace {
// The pending starts that hold at point `shown`, by the unique name of every parameter they set. As the fit uses them
// (crysta apply_point_starts): the point's own, by exact name, and in a Joint fit of the scan, where sharing is in
// effect, a shared name's start at every point. A shared name's start sets each parameter that shares it.
// With `last`, only those typed after the start of that number.
std::map<std::string, double> pending_starts_at(const Project& scan, const std::string& shown,
                                                std::optional<std::uint64_t> last = std::nullopt) {
    std::map<std::string, double> pending;
    const bool series_shared = fit_kind(scan) == "parametric";
    std::set<std::string> shared;
    for (const auto& row : scan.sequential_fit.shared) shared.insert(row->parameter_unique_name.value());
    for (const auto& start : scan.sequential_fit.starts) {
        const std::string& name = start->parameter_unique_name.value();
        if (last && start->serial <= *last) continue;
        if (!(series_shared && shared.contains(name)) && start->point.value() != shown) continue;
        pending[name] = start->value.get();
        if (!shared.contains(name)) continue;
        auto& project = const_cast<Project&>(scan);  // only read
        const std::vector<NamedSlot> slots = named_slots(project);
        const auto leader = std::ranges::find(slots, name, &NamedSlot::unique_name);
        if (leader == slots.end()) continue;
        const std::vector<Parameter*> group = shared_group(project, *leader->parameter);
        for (const NamedSlot& slot : slots)
            if (std::ranges::find(group, slot.parameter) != group.end()) pending[slot.unique_name] = start->value.get();
    }
    return pending;
}
}  // namespace

namespace {
// A value that is no stored fit's result: alone, without the s.u. or Start of the row it replaces.
void show_alone(Edit::ScanValue& shown, double value) {
    shown = {.unique_name = std::move(shown.unique_name), .value = value, .uncertainty = Uncertainty::none(), .start = {}};
}
}  // namespace

void overlay_live_values(Edit::ScanValues& values, const std::map<std::string, double>& live) {
    if (!live.empty()) values.not_physical = false;  // that is how the point's earlier fit ended, not these values
    for (Edit::ScanValue& each : values)
        if (const auto found = live.find(scan_results_column(each.unique_name)); found != live.end())
            show_alone(each, found->second);
}

void overlay_point_starts(Edit::ScanValues& values, const Project& scan,
                          const std::vector<std::string>& files, int place) {
    if (scan.sequential_fit.starts.empty() || place < 0 || place >= static_cast<int>(files.size())) return;
    const std::map<std::string, double> pending = pending_starts_at(scan, files[static_cast<std::size_t>(place)]);
    for (Edit::ScanValue& each : values)
        if (const auto found = pending.find(each.unique_name); found != pending.end()) show_alone(each, found->second);
}

void show_template_alone(Project& shown) {
    for (const NamedSlot& slot : named_slots(shown)) {
        slot.parameter->start_value = std::nullopt;
        if (slot.parameter->uncertainty.get().is_unknown()) slot.parameter->uncertainty = Uncertainty::none();
    }
    shown.fit_result.forget_fitted();
}

namespace {
void show_as_starts(Project& project, const std::map<std::string, double>& pending) {
    for (const NamedSlot& slot : named_slots(project)) {
        if (!pending.contains(slot.unique_name)) continue;
        slot.parameter->uncertainty = Uncertainty::none();
        slot.parameter->start_value = std::nullopt;
        std::erase(project.fit_result.shown_fitted_names, slot.unique_name);
    }
}
}  // namespace

void show_point_starts(Project& project, const std::string& point) {
    show_as_starts(project, pending_starts_at(project, point));
}

void put_later_starts(Project& project, const std::string& point, std::uint64_t last) {
    const std::map<std::string, double> typed = pending_starts_at(project, point, last);
    std::vector<std::pair<Parameter*, double>> values;
    for (const NamedSlot& slot : named_slots(project))
        if (const auto start = typed.find(slot.unique_name); start != typed.end())
            values.emplace_back(slot.parameter, start->second);
    if (values.empty()) return;
    write_values(project, values);
    show_as_starts(project, typed);
}

Edit::ScanValues scan_point_values(const Project& scan, const ScanDatasets& listing,
                                   const ScanResultIndex& index, int place,
                                   const std::vector<std::string>& row, const SeriesPointCheck& own,
                                   bool pending_starts) {
    Edit::ScanValues values = scan_dataset_values(scan, index, row);
    // A dataset without values of its own (unfitted, refused) reads no bank rows either.
    if (!row.empty()) overlay_series_point(values, scan, listing, place, own);
    if (pending_starts) overlay_point_starts(values, scan, listing.files, place);
    return values;
}

Project scan_point_model(const Project& scan, const ScanDatasets& listing, const ScanResultIndex& index,
                         const SeriesBankRule& rule, std::size_t place) {
    const std::string& file = listing.files.at(place);
    // Only a fit that produced values has a row to show; a refusal's holds none, and reads no bank rows either.
    std::vector<std::string> row;
    SeriesPointCheck check;
    if (scan_row_fitted(index, place)) {
        row = read_scan_row(scan, index.rows[place].offset);
        if (scan_row_digest(row) != index.rows[place].digest)
            throw std::invalid_argument("analysis/results.csv changed while it was read");
        if (listing.joint()) check = series_point_check(rule, listing, index, place);
    }
    Project shown(scan);
    const nexus::ServingScope pin(scan.linked_series_file, scan.linked_series_serving);
    Edit::ScanValues values =
        scan_point_values(scan, listing, index, row.empty() ? -1 : static_cast<int>(place), row, check, false);
    Edit::ScanIntensities intensities =
        scan_point_intensities(scan, row.empty() ? std::string() : row.front(), !row.empty());
    if (listing.joint()) {
        const std::vector<std::string>& files = listing.point_files.at(place);
        if (files.size() != shown.experiments.size())
            throw std::invalid_argument("it has " + std::to_string(files.size()) + " files for " +
                                        std::to_string(shown.experiments.size()) + " experiments");
        std::vector<PdDataBase> data;
        data.reserve(files.size());
        for (std::size_t e = 0; e < files.size(); ++e)
            data.push_back(read_scan_dataset(listing.directory, files[e], shown.experiments[e]->effective_beam_mode()));
        Edit::series_view(shown, std::move(values), std::move(data), std::move(intensities))();
    } else {
        ExperimentBase& experiment = shown.experiment();
        Edit::scan_view(shown, experiment, std::move(values),
                        read_scan_dataset(listing.directory, file, experiment.effective_beam_mode(),
                                          experiment_calibration(shown.experiment()), listing.series_digest),
                        std::move(intensities))();
    }
    apply_relations(shown);
    return shown;
}

std::vector<std::string> ScanPatterns::csv(std::size_t place) const {
    Project shown = scan_point_model(scan_, listing_, index_, rule_, place);
    shown.calculate();
    std::vector<std::string> out;
    out.reserve(names_.at(place).size());
    for (std::size_t e = 0; e < names_.at(place).size(); ++e) {
        try {
            out.push_back(experiment_csv(shown, e));
        } catch (const NotPhysicalPattern& refusal) {
            if (shown.experiments.size() < 2) throw;
            throw NotPhysicalPattern("Experiment '" + shown.experiments[e]->name.value() + "': " + refusal.what());
        }
    }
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

FittedPatternFiles::FittedPatternFiles(const Project& scan, std::string root, bool saves)
    : root_(std::move(root)), saves_(saves) {
    const ScanDatasets listing = scan_datasets(scan);
    experiment_names_ = experiment_names(scan, listing);
    names_ = pattern_file_names(listing.files, experiment_names_);
    places_ = scan_places(listing);
    for (const auto& experiment : scan.experiments) {
        axes_.push_back(axis_name(*experiment));
        experiments_.push_back(experiment->name.value());
    }
}

void FittedPatternFiles::write(const std::string& name, const std::string& text) {
    if (!problem_.empty()) return;  // a full or read-only disk is reported once, not tried again for every file
    try {
        write_pattern_file(root_, kPatternsFolder, name, text);
        written_.insert(name);
    } catch (const std::exception& refusal) {
        problem_ = refusal.what();
    }
}

void FittedPatternFiles::fitted(std::vector<PatternSource> patterns) { patterns_ = std::move(patterns); }

void FittedPatternFiles::ended(const std::string& dataset, bool not_physical) {
    const std::vector<PatternSource> patterns = std::exchange(patterns_, {});
    const auto place = places_.find(dataset);
    // A dataset the scan no longer lists, one of its files gone: an earlier fit may have saved it.
    const std::vector<std::string> names =
        place != places_.end() ? names_[place->second] : names_of_unlisted(dataset);
    if (!saves_) {
        if (not_physical) {
            for (const std::string& name : names) remove(name);
        }
        return;
    }
    std::vector<std::string> texts;
    bool refused = patterns.empty();  // the dataset could not be fitted: an earlier fit's files are not this one's
    for (std::size_t e = 0; e < names.size() && e < patterns.size() && e < axes_.size(); ++e) {
        try {
            if (not_physical && patterns[e].calc) throw NotPhysicalPattern(kFitNotPhysical);
            texts.push_back(pattern_csv(patterns[e], axes_[e]));
        } catch (const std::exception& refusal) {
            refused = true;
            refused_ += (refused_.empty() ? "" : "; ") + dataset +
                        (axes_.size() > 1 ? ", experiment '" + experiments_[e] + "'" : "") + ": " + refusal.what();
        }
    }
    // The dataset's files go together: beside a refused one, the others would look like the whole dataset.
    if (refused) {
        for (const std::string& name : names) remove(name);
        return;
    }
    for (std::size_t e = 0; e < texts.size(); ++e) write(names[e], texts[e]);
}

std::vector<std::string> FittedPatternFiles::names_of_unlisted(const std::string& dataset) const {
    std::vector<std::string> names = pattern_file_names({dataset}, experiment_names_).front();
    std::erase_if(names, [this](const std::string& name) {  // a listed dataset's file is not this one's
        return std::any_of(names_.begin(), names_.end(), [&name](const std::vector<std::string>& listed) {
            return std::find(listed.begin(), listed.end(), name) != listed.end();
        });
    });
    return names;
}

void FittedPatternFiles::remove(const std::string& name) {
    // What an earlier fit saved under the name, by the same writer; the new file would have replaced it.
    const fs::path file = fs::path(root_) / kPatternsFolder / name;
    std::error_code error;
    const fs::file_status there = fs::symlink_status(file, error);
    try {
        // No status at all is not a missing file: a folder that cannot be read may still hold it.
        if (there.type() == fs::file_type::none) throw std::invalid_argument(error.message());
        if (fs::is_directory(there)) throw std::invalid_argument("it is a folder");
        if (fs::exists(there)) crysta::output::remove_file(root_, file.string());
    } catch (const std::exception& refusal) {
        if (problem_.empty()) problem_ = name + " of an earlier fit could not be removed: " + refusal.what();
    }
    written_.erase(name);
}

std::string FittedPatternFiles::problem() const {
    return problem_.empty() || refused_.empty() ? problem_ + refused_ : problem_ + "; " + refused_;
}

}  // namespace edi
