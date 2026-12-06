// SPDX-License-Identifier: BSD-3-Clause
#include "edi/instrument_file.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

#include "crysta/dictionary_items.hpp"
#include "edi/fullprof_irf.hpp"
#include "edi/gsas_instrument.hpp"
#include "edi/maud_instrument.hpp"
#include "edi/io.hpp"
#include "edi/selectors.hpp"
#include "edi/validation.hpp"
#include "instrument_text.hpp"

namespace edi {
namespace {

using instrument_text::lower;
using instrument_text::number;

std::string read_text(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw IoError("cannot read the instrument file " + path);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

// The file's base name without the suffix its format claims, as `_instrument_file.name` records it.
std::string base_name(const std::string& path) { return std::filesystem::path(path).filename().string(); }

std::string quoted(const std::string& text) {
    return text.find_first_of(" \t'\"") == std::string::npos && !text.empty() ? text : "'" + text + "'";
}

// Each data block of a CIF or `.edi` text, its name and text (with the schema line the reader expects when the file
// did not carry one).
std::vector<std::pair<std::string, std::string>> blocks_of(const std::string& text) {
    std::vector<std::pair<std::string, std::string>> blocks;
    std::string header;
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        std::string trimmed = line.substr(0, line.find_last_not_of(" \t\r") + 1);
        if (trimmed.rfind("data_", 0) == 0) {
            blocks.emplace_back(trimmed.substr(5), header);
        }
        (blocks.empty() ? header : blocks.back().second) += line + "\n";
    }
    return blocks;
}

// The parameters of an experiment's instrument part: every peak and instrument parameter whose dictionary item is an
// instrument term.
std::vector<Parameter*> instrument_parameters(ExperimentBase& experiment) {
    std::vector<Parameter*> out;
    for (Parameter* parameter : experiment.peak.parameters()) {
        if (parameter->spec != nullptr && is_instrument_item(*parameter->spec)) out.push_back(parameter);
    }
    for (Parameter* parameter : experiment.instrument.parameters()) {
        if (parameter->spec != nullptr && is_instrument_item(*parameter->spec)) out.push_back(parameter);
    }
    return out;
}

std::string tag_of(const Parameter& parameter) { return parameter.spec->edi_names[0]; }

bool zero_offset(const std::string& tag) { return is_zero_offset_tag(tag); }

// The tags a block's text names, lower case, in order.
std::vector<std::string> tags_of(const std::string& text) {
    std::vector<std::string> tags;
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        const auto start = line.find_first_not_of(" \t");
        if (start == std::string::npos || line[start] != '_') continue;
        const auto end = line.find_first_of(" \t\r", start);
        tags.push_back(lower(line.substr(start, end == std::string::npos ? std::string::npos : end - start)));
    }
    return tags;
}

// Whether a data block describes an instrument: a CIF may carry structure blocks beside it, which are not banks.
bool describes_instrument(const std::vector<std::string>& tags) {
    for (const std::string& tag : tags) {
        for (const char* prefix : {"_peak.", "_peak_table.", "_instrument.", "_experiment_type.", "_pd_calib",
                                   "_pd_instr", "_diffrn_radiation"}) {
            if (tag.starts_with(prefix)) return true;
        }
    }
    return false;
}

// pdCIF's `_pd_calib_d_to_tof` loop (power −1, 0, 1, 2) written as edi's reciprocal, offset, linear and quadratic
// d→TOF items, which the experiment reader takes (ADR-0129, S13). Any other power is refused.
std::string map_d_to_tof_loop(const std::string& text, const std::string& where) {
    std::istringstream in(text);
    std::vector<std::string> lines;
    for (std::string line; std::getline(in, line);) lines.push_back(line);
    const auto trimmed = [](const std::string& line) {
        const auto a = line.find_first_not_of(" \t\r");
        return a == std::string::npos ? std::string() : line.substr(a, line.find_last_not_of(" \t\r") - a + 1);
    };
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (lower(trimmed(lines[i])) != "loop_") continue;
        std::vector<std::string> columns;
        std::size_t k = i + 1;
        while (k < lines.size() && trimmed(lines[k]).starts_with('_')) columns.push_back(lower(trimmed(lines[k++])));
        const auto column = [&](const char* dotted, const char* underscored) {
            for (std::size_t c = 0; c < columns.size(); ++c) {
                if (columns[c] == dotted || columns[c] == underscored) return int(c);
            }
            return -1;
        };
        const int power = column("_pd_calib_d_to_tof.power", "_pd_calib_d_to_tof_power");
        const int coeff = column("_pd_calib_d_to_tof.coeff", "_pd_calib_d_to_tof_coeff");
        if (power < 0 && coeff < 0) continue;
        if (power < 0 || coeff < 0) throw IoError(where + ": _pd_calib_d_to_tof needs its power and coeff columns");
        std::string items;
        std::size_t end = k;
        for (; end < lines.size(); ++end) {
            const std::string row = trimmed(lines[end]);
            if (row.empty() || row.starts_with('_') || row.starts_with('#') || lower(row) == "loop_" ||
                lower(row).starts_with("data_")) {
                break;
            }
            std::istringstream cells(row);
            std::vector<std::string> values;
            for (std::string cell; cells >> cell;) values.push_back(cell);
            if (values.size() != columns.size()) throw IoError(where + ": a _pd_calib_d_to_tof row has the wrong number of values");
            const std::string& exponent = values[std::size_t(power)];
            std::string value = values[std::size_t(coeff)];
            value = value.substr(0, value.find('('));  // an uncertainty is not part of an instrument file's value
            static const std::map<std::string, std::string> by_power{
                {"-1", "reciprocal"}, {"0", "offset"}, {"1", "linear"}, {"2", "quadratic"}};
            const auto name = by_power.find(exponent);
            if (name == by_power.end()) {
                throw IoError(where + ": _pd_calib_d_to_tof power " + exponent + " is not one of -1, 0, 1, 2");
            }
            items += "_instrument.calib_d_to_tof_" + name->second + " " + value + "\n";
        }
        std::string out;
        for (std::size_t j = 0; j < lines.size(); ++j) {
            if (j < i || j >= end) out += lines[j] + "\n";
            if (j == end - 1) out += items;
        }
        return out;
    }
    return text;
}

// The `.edi` tags of the instrument items a block names, by their own name or any CIF spelling the reader accepts.
std::set<std::string> supplied_tags(BraggPdExperiment& experiment, const std::vector<std::string>& tags) {
    const std::set<std::string> named(tags.begin(), tags.end());
    std::set<std::string> out;
    for (Parameter* parameter : instrument_parameters(experiment)) {
        bool found = false;
        for (const char* name : parameter->spec->edi_names) found = found || named.contains(lower(name));
        for (const char* name : parameter->spec->cif_names) found = found || named.contains(lower(name));
        if (found) out.insert(tag_of(*parameter));
    }
    return out;
}

// A CIF with an instrument block: each data block describing an instrument a bank, read as an experiment of which
// only the instrument part is taken, and only the items the block names.
InstrumentFile read_cif(const std::string& path) {
    // MAUD exports its instrument as CIF-like text of its own.
    if (is_maud_instrument(read_text(path))) return read_maud(path);
    InstrumentFile file;
    file.name = base_name(path);
    file.format = "cif";
    for (const auto& [name, text] : blocks_of(read_text(path))) {
        const std::string where = path + " (block " + name + ")";
        std::string block = map_d_to_tof_loop(text, where);
        const std::vector<std::string> tags = tags_of(block);
        if (!describes_instrument(tags)) continue;
        if (block.find("_edi.schema_version") == std::string::npos) block = "_edi.schema_version 3\n" + block;
        BraggPdExperiment experiment = instrument_bank_experiment(block, where);
        std::set<std::string> supplied = supplied_tags(experiment, tags);
        file.banks.push_back({name, std::move(experiment), std::move(supplied)});
    }
    if (file.banks.empty()) throw IoError(path + " holds no data block describing an instrument");
    return file;
}

}  // namespace

BraggPdExperiment instrument_bank_experiment(std::string text, const std::string& where) {
    for (int attempt = 0;; ++attempt) {
        try {
            return experiment_from_edi_text(text, where);
        } catch (const SchemaValidationError& error) {
            if (attempt > 64 || error.diagnostics().empty()) throw;
            // After the first data block's header line, so the items belong to the bank.
            const auto block = text.rfind("data_", 0) == 0 ? 0 : text.find("\ndata_");
            const auto line_end = block == std::string::npos ? std::string::npos : text.find('\n', block + 1);
            if (line_end == std::string::npos) throw;
            std::string missing;
            for (const auto& diagnostic : error.diagnostics()) {
                const std::string& code = diagnostic.code;
                const std::string prefix = code == "edi.schema.missing-required-tag" ? "missing required tag "
                                           : code == "edi.schema.missing-family-tag" ? " requires "
                                                                                     : "";
                const auto at = prefix.empty() ? std::string::npos : diagnostic.message.rfind(prefix);
                if (at == std::string::npos) throw;
                const std::string tag = diagnostic.message.substr(at + prefix.size());
                if (tag.empty() || tag[0] != '_' || tag.find_first_of(" \t") != std::string::npos) throw;
                // A tag the file does not supply takes a placeholder: only the supplied tags are applied and locked.
                // A wavelength takes 1 Å, which no check refuses; the peak cut-off its default; anything else 0.
                const std::string value = tag == "_peak.cutoff_fwhm"              ? number(PeakBase{}.cutoff_fwhm)
                                          : tag == "_instrument.setup_wavelength" ? std::string("1.")
                                                                                  : std::string("0");
                missing += tag + " " + value + "\n";
            }
            text.insert(line_end + 1, missing);
        }
    }
}

bool is_instrument_item(const ParameterSpec& spec) {
    const std::string uid = std::string(spec.edi_names[0]).substr(1);
    const crysta::DictionaryItem* item = crysta::find_dictionary_item(uid);
    return item != nullptr && item->role == "instrument";
}

const std::vector<InstrumentFormat>& instrument_formats() {
    static const std::vector<InstrumentFormat> formats{
        {"fullprof-irf", "FullProf", {".irf"}, [](const std::string& path) { return read_irf(path); }, write_irf},
        {"gsas-ii-instprm", "GSAS-II", {".instprm"}, read_instprm, write_instprm},
        {"gsas-prm", "GSAS", {".prm", ".iparm"}, read_gsas_prm, nullptr},
        {"maud", "MAUD", {".par", ".mdb"}, read_maud, nullptr},
        {"cif", "CIF", {".cif"}, read_cif, nullptr},
    };
    return formats;
}

std::optional<InstrumentFormat> instrument_format_for(const std::string& path) {
    const std::string name = lower(std::filesystem::path(path).filename().string());
    std::optional<InstrumentFormat> best;
    std::size_t longest = 0;
    for (const InstrumentFormat& format : instrument_formats()) {
        for (const std::string& suffix : format.suffixes) {
            if (suffix.size() > longest && name.size() > suffix.size() && name.ends_with(suffix)) {
                best = format;
                longest = suffix.size();
            }
        }
    }
    return best;
}

InstrumentFile read_instrument_file(const std::string& path) {
    const std::optional<InstrumentFormat> format = instrument_format_for(path);
    if (!format) throw IoError(path + " is not an instrument file edi reads");
    InstrumentFile file = format->read(path);
    // A reader that recognised another format inside the suffix (MAUD's CIF) keeps its own.
    if (file.format.empty()) file.format = format->key;
    return file;
}

void apply_instrument_file(ExperimentBase& experiment, const InstrumentFile& file, const std::string& bank) {
    const InstrumentBank* chosen = nullptr;
    if (bank.empty()) {
        if (file.banks.size() != 1) {
            throw std::invalid_argument(file.name + " holds " + std::to_string(file.banks.size()) +
                                        " banks; choose one");
        }
        chosen = &file.banks.front();
    } else {
        for (const InstrumentBank& candidate : file.banks) {
            if (candidate.name == bank) chosen = &candidate;
        }
        if (chosen == nullptr) throw std::invalid_argument(file.name + " has no bank '" + bank + "'");
    }
    // Read only: the parameter walk is not const.
    auto& source = const_cast<BraggPdExperiment&>(chosen->experiment);
    if (source.effective_beam_mode() != experiment.effective_beam_mode()) {
        throw std::invalid_argument(file.name + " is a " +
                                    (source.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT
                                         ? "time-of-flight"
                                         : "constant-wavelength") +
                                    " instrument; this experiment's beam mode differs");
    }
    // A file that does not say its probe (an `.irf` without JOBT) fits either.
    if (source.experiment_type.radiation_probe &&
        source.experiment_type.effective_radiation_probe() != experiment.experiment_type.effective_radiation_probe()) {
        throw std::invalid_argument(file.name + " is an instrument for another radiation probe");
    }
    // The new source replaces the whole resolution state: the corrections a project kept to the previous file's terms
    // do not carry over to another file's (a caller with corrections of its own, the pcr, sets them again).
    for (OptionalParameter* correction : instrument_corrections(experiment)) correction->reset();
    // The file's profile and laws, then its instrument items over the slots that profile carries.
    const std::string type = effective_peak_type(source);
    experiment.peak.type = type;
    conform_peak_slots(experiment.peak, type);
    experiment.peak.gauss_law = source.peak.gauss_law;
    experiment.peak.lorentz_law = source.peak.lorentz_law;
    experiment.peak.resolution_kind = source.peak.resolution_kind;
    experiment.instrument.calib_d_to_tof_law = source.instrument.calib_d_to_tof_law;
    for (const auto& slot : detail::peak_resolution_slots()) {
        if (slot.family == detail::ResolutionFamily::LorentzZ || slot.family == detail::ResolutionFamily::Crossover) {
            experiment.peak.*slot.field = source.peak.*slot.field;
        }
    }
    for (const auto& slot : detail::instrument_resolution_slots()) {
        if (slot.family == detail::ResolutionFamily::Crossover) {
            experiment.instrument.*slot.field = source.instrument.*slot.field;
        }
    }
    // A slot the file supplies exists on the experiment before its value is copied (a profile selected by an importer
    // may not carry it yet).
    const auto offered = [&](const OptionalParameter& field) {
        return field && field->spec != nullptr &&
               (!chosen->supplied || chosen->supplied->contains(field->spec->edi_names[0]));
    };
    const auto create = [&](OptionalParameter& target, const OptionalParameter& field) {
        if (target || !offered(field)) return;
        Parameter slot;
        slot.spec = field->spec;
        slot.value = 0.;
        target = slot;
    };
    for (auto member : PeakBase::optional_parameter_members) create(experiment.peak.*member, source.peak.*member);
    for (auto member : {&InstrumentBase::setup_wavelength, &InstrumentBase::setup_wavelength_2,
                        &InstrumentBase::setup_wavelength_2_to_1_ratio, &InstrumentBase::setup_polarization_coefficient,
                        &InstrumentBase::setup_monochromator_twotheta}) {
        create(experiment.instrument.*member, source.instrument.*member);
    }
    std::map<std::string, const Parameter*> supplied;
    for (const Parameter* parameter : instrument_parameters(source)) {
        if (!chosen->supplied || chosen->supplied->contains(tag_of(*parameter))) {
            supplied.emplace(tag_of(*parameter), parameter);
        }
    }
    std::vector<std::shared_ptr<InstrumentFileItem>> items;
    for (Parameter* parameter : instrument_parameters(experiment)) {
        const auto found = supplied.find(tag_of(*parameter));
        if (found == supplied.end()) continue;
        parameter->value = found->second->value.get();
        // A zero offset the file states is taken and stays free: never locked, never listed (I7).
        if (zero_offset(found->first)) continue;
        parameter->free = false;
        parameter->uncertainty = std::nullopt;
        auto row = std::make_shared<InstrumentFileItem>();
        row->tag = found->first;
        row->value = number(found->second->value.get());
        items.push_back(std::move(row));
    }
    std::vector<std::shared_ptr<PeakTableRow>> table;
    for (const auto& row : source.peak_table) {
        auto copy = std::make_shared<PeakTableRow>();
        copy->id = row->id;
        for (auto member : {&PeakTableRow::two_theta, &PeakTableRow::d_spacing, &PeakTableRow::broad_gauss_fwhm,
                            &PeakTableRow::broad_gauss_variance, &PeakTableRow::broad_lorentz_fwhm,
                            &PeakTableRow::rise_alpha, &PeakTableRow::decay_beta, &PeakTableRow::centre_shift}) {
            (*copy).*member = ((*row).*member).get();
        }
        table.push_back(std::move(copy));
    }
    experiment.peak_table.assign(std::move(table));
    experiment.instrument_file_name = file.name;
    experiment.instrument_file_format = file.format;
    experiment.instrument_file_bank = file.banks.size() > 1 ? chosen->name : std::string();
    experiment.instrument_file_note = chosen->note;
    experiment.instrument_file_locked = "yes";
    experiment.instrument_file_items.assign(std::move(items));
}

void write_instrument_file(const ExperimentBase& experiment, const std::string& path, const std::string& format) {
    for (const InstrumentFormat& candidate : instrument_formats()) {
        if (candidate.key != format) continue;
        if (!candidate.write) throw IoError(candidate.program + " instrument files are read, not written");
        candidate.write(experiment, path);
        return;
    }
    throw IoError("no instrument file format '" + format + "'");
}

std::vector<OptionalParameter*> instrument_corrections(ExperimentBase& experiment) {
    return {&experiment.peak.correction_rise_alpha_0, &experiment.peak.correction_rise_alpha_1, &experiment.peak.correction_decay_beta_0, &experiment.peak.correction_decay_beta_1, &experiment.peak.correction_broad_gauss_sigma_0, &experiment.peak.correction_broad_gauss_sigma_1, &experiment.peak.correction_broad_gauss_sigma_2, &experiment.peak.correction_broad_lorentz_gamma_0, &experiment.peak.correction_broad_lorentz_gamma_1, &experiment.peak.correction_broad_lorentz_gamma_2, &experiment.peak.correction_broad_gauss_u, &experiment.peak.correction_broad_gauss_v, &experiment.peak.correction_broad_gauss_w, &experiment.peak.correction_broad_lorentz_x, &experiment.peak.correction_broad_lorentz_y, &experiment.peak.correction_rise_epithermal_0, &experiment.peak.correction_decay_epithermal_0, &experiment.peak.correction_rise_epithermal_1, &experiment.peak.correction_decay_epithermal_1, &experiment.peak.correction_rise_thermal_0, &experiment.peak.correction_decay_thermal_0, &experiment.peak.correction_rise_thermal_1, &experiment.peak.correction_decay_thermal_1,
            &experiment.instrument.correction_calib_d_to_tof_linear, &experiment.instrument.correction_calib_d_to_tof_quadratic, &experiment.instrument.correction_calib_d_to_tof_thermal_offset, &experiment.instrument.correction_calib_d_to_tof_thermal_linear, &experiment.instrument.correction_calib_d_to_tof_thermal_reciprocal, &experiment.instrument.correction_calib_crossover_position, &experiment.instrument.correction_calib_crossover_width};
}

void lock_instrument(ExperimentBase& experiment) {
    std::set<std::string> listed;
    for (const auto& row : experiment.instrument_file_items) listed.insert(row->tag.value());
    // Without a file the lock lists the experiment's own instrument terms, refreshed at each lock.
    const bool own = experiment.instrument_file_name.empty();
    std::vector<std::shared_ptr<InstrumentFileItem>> items;
    for (Parameter* parameter : instrument_parameters(experiment)) {
        const std::string tag = tag_of(*parameter);
        if (zero_offset(tag) || (!own && !listed.contains(tag))) continue;
        parameter->free = false;
        if (own) {
            auto row = std::make_shared<InstrumentFileItem>();
            row->tag = tag;
            row->value = number(parameter->value.get());
            items.push_back(std::move(row));
        }
    }
    if (own) experiment.instrument_file_items.assign(std::move(items));
    experiment.instrument_file_locked = "yes";
}

}  // namespace edi
