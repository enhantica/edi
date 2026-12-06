// SPDX-License-Identifier: BSD-3-Clause
#include "edi/instrument_file.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

#include "crysta/dictionary_items.hpp"
#include "crysta/model.hpp"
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
// The supplied-set key of a block's `_peak_table` loop.
constexpr const char* kTableTag = "_peak_table";

// The tags choosing a bank's profile, width laws, resolution kind and TOF law.
constexpr const char* kSelectorTags[] = {"_peak.type", "_peak.gauss_law", "_peak.lorentz_law", "_peak.resolution_kind",
                                         "_instrument.calib_d_to_tof_law"};

// A CIF token and where it lies in the text. Comments are skipped; a quoted value is one token without its quotes.
struct CifToken {
    std::string text;
    std::size_t begin = 0, end = 0;
    bool quoted = false;
};

std::vector<CifToken> cif_tokens(const std::string& text) {
    std::vector<CifToken> out;
    std::size_t i = 0;
    const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (i < text.size()) {
        if (space(text[i])) {
            ++i;
        } else if (text[i] == '#') {
            while (i < text.size() && text[i] != '\n') ++i;
        } else if (text[i] == ';' && (i == 0 || text[i - 1] == '\n')) {
            const auto close = text.find("\n;", i + 1);
            const std::size_t stop = close == std::string::npos ? text.size() : close + 2;
            out.push_back({text.substr(i + 1, (close == std::string::npos ? text.size() : close) - i - 1), i, stop, true});
            i = stop;
        } else if (text[i] == '\'' || text[i] == '"') {
            const char quote = text[i];
            std::size_t j = i + 1;
            // A quote closes a value only before white space or the end.
            while (j < text.size() && !(text[j] == quote && (j + 1 == text.size() || space(text[j + 1])))) ++j;
            out.push_back({text.substr(i + 1, j - i - 1), i, std::min(j + 1, text.size()), true});
            i = std::min(j + 1, text.size());
        } else {
            std::size_t j = i;
            while (j < text.size() && !space(text[j])) ++j;
            out.push_back({text.substr(i, j - i), i, j, false});
            i = j;
        }
    }
    return out;
}

// pdCIF's `_pd_calib_d_to_tof` loop (DDLm `.power`/`.coeff`, DDL1 `_power`/`_coeff`) as the calibration items: power
// -1, 0, 1 and 2 are the reciprocal, offset, linear and quadratic terms (S13). Every such loop of the block is mapped,
// its rows read as CIF reads them (across lines, past comments).
std::string map_d_to_tof_loop(std::string text, const std::string& where) {
    for (;;) {
        const std::vector<CifToken> tokens = cif_tokens(text);
        bool mapped = false;
        for (std::size_t i = 0; i < tokens.size() && !mapped; ++i) {
            if (tokens[i].quoted || lower(tokens[i].text) != "loop_") continue;
            std::vector<std::string> columns;
            std::size_t k = i + 1;
            while (k < tokens.size() && !tokens[k].quoted && tokens[k].text.starts_with('_')) {
                columns.push_back(lower(tokens[k++].text));
            }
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
            std::vector<std::string> values;
            std::size_t end = k;
            for (; end < tokens.size(); ++end) {
                const std::string word = lower(tokens[end].text);
                if (!tokens[end].quoted && (word.starts_with('_') || word == "loop_" || word.starts_with("data_") ||
                                            word.starts_with("save_") || word == "global_" || word == "stop_")) {
                    break;
                }
                values.push_back(tokens[end].text);
            }
            if (values.empty() || values.size() % columns.size() != 0) {
                throw IoError(where + ": the _pd_calib_d_to_tof loop's values do not fill its rows");
            }
            std::string items;
            for (std::size_t row = 0; row < values.size(); row += columns.size()) {
                const std::string& exponent = values[row + std::size_t(power)];
                std::string value = values[row + std::size_t(coeff)];
                value = value.substr(0, value.find('('));  // an uncertainty is not part of an instrument file's value
                static const std::map<std::string, std::string> by_power{
                    {"-1", "reciprocal"}, {"0", "offset"}, {"1", "linear"}, {"2", "quadratic"}};
                const auto name = by_power.find(exponent);
                if (name == by_power.end()) {
                    throw IoError(where + ": _pd_calib_d_to_tof power " + exponent + " is not one of -1, 0, 1, 2");
                }
                items += "_instrument.calib_d_to_tof_" + name->second + " " + value + "\n";
            }
            const std::size_t from = tokens[i].begin, to = tokens[end - 1].end;
            text = text.substr(0, from) + items + text.substr(to);
            mapped = true;
        }
        if (!mapped) return text;
    }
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
        for (const char* selector : kSelectorTags) {
            if (std::find(tags.begin(), tags.end(), selector) != tags.end()) supplied.insert(selector);
        }
        // The resolution table counts as supplied when the block holds its loop.
        if (std::any_of(tags.begin(), tags.end(), [](const std::string& tag) { return tag.starts_with("_peak_table."); })) {
            supplied.insert(kTableTag);
        }
        InstrumentBank bank;
        bank.name = name;
        bank.experiment = std::move(experiment);
        bank.supplied = std::move(supplied);
        bank.sparse = true;
        file.banks.push_back(std::move(bank));
    }
    if (file.banks.empty()) throw IoError(path + " holds no data block describing an instrument");
    return file;
}

// A sparse bank applied to `experiment` with profile `type` (and, with `law`, the bank's TOF law): every term it supplies
// must have a slot there, and a crossover law it names must come with every crossover term. Checked before anything
// changes, so a refused file leaves the experiment as it was.
void check_sparse_bank(const ExperimentBase& experiment, const InstrumentBank& bank, const std::string& file,
                       const std::string& type, bool law) {
    auto& source = const_cast<BraggPdExperiment&>(bank.experiment);
    PeakBase peak = experiment.peak;
    InstrumentBase instrument = experiment.instrument;
    conform_peak_slots(peak, type);
    engage_tch_z(peak, type);
    const bool crossover = law && source.instrument.calib_d_to_tof_law == "crossover";
    std::set<std::string> held;
    std::vector<std::string> crossover_tags;
    for (const auto& slot : detail::peak_resolution_slots()) {
        if (slot.family != detail::ResolutionFamily::Crossover || !(source.peak.*slot.field)) continue;
        crossover_tags.push_back((source.peak.*slot.field)->spec->edi_names[0]);
        if (crossover) peak.*slot.field = source.peak.*slot.field;
    }
    for (const auto& slot : detail::instrument_resolution_slots()) {
        if (slot.family != detail::ResolutionFamily::Crossover || !(source.instrument.*slot.field)) continue;
        crossover_tags.push_back((source.instrument.*slot.field)->spec->edi_names[0]);
        if (crossover) instrument.*slot.field = source.instrument.*slot.field;
    }
    for (Parameter* parameter : peak.parameters()) {
        if (parameter->spec != nullptr) held.insert(parameter->spec->edi_names[0]);
    }
    for (Parameter* parameter : instrument.parameters()) {
        if (parameter->spec != nullptr) held.insert(parameter->spec->edi_names[0]);
    }
    // The CW instrument items a file may add to any experiment of its beam mode.
    for (auto member : {&InstrumentBase::setup_wavelength, &InstrumentBase::setup_wavelength_2,
                        &InstrumentBase::setup_wavelength_2_to_1_ratio, &InstrumentBase::setup_polarization_coefficient,
                        &InstrumentBase::setup_monochromator_twotheta}) {
        if (source.instrument.*member) held.insert((source.instrument.*member)->spec->edi_names[0]);
    }
    for (const std::string& tag : *bank.supplied) {
        if (tag == kTableTag ||
            std::find(std::begin(kSelectorTags), std::end(kSelectorTags), tag) != std::end(kSelectorTags)) {
            continue;
        }
        if (!held.contains(tag)) {
            throw std::invalid_argument(file + " supplies " + tag + ", which the '" + type +
                                        "' profile does not hold; the file must name a profile that does");
        }
    }
    // The kind, the table and the calibration law are one update, checked as the result will hold them: a table
    // kind needs knots, a law kind none (a file naming the law retires the target's table), and the crossover law
    // has no table form (crysta reads none of these combinations).
    const bool kind_named = bank.supplied->contains("_peak.resolution_kind");
    const std::string kind = kind_named ? source.peak.resolution_kind : experiment.peak.resolution_kind;
    const bool table_named = bank.supplied->contains(kTableTag);
    const std::size_t knots = table_named                    ? source.peak_table.size()
                              : kind_named && kind != "table" ? 0
                                                              : experiment.peak_table.size();
    if (kind == "table" && knots == 0) {
        throw std::invalid_argument(file + (kind_named ? " names" : " leaves") +
                                    " the table resolution kind with no table rows; it must supply the table");
    }
    if (kind != "table" && knots > 0) {
        throw std::invalid_argument(file + (table_named ? " supplies a resolution table" : " leaves the target's table") +
                                    " beside the law resolution kind; it must name the table kind");
    }
    const std::string target_law = experiment.instrument.calib_d_to_tof_law;
    const std::string tof_law = law ? std::string(source.instrument.calib_d_to_tof_law) : target_law;
    if (experiment.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT && tof_law == "crossover" && kind == "table") {
        throw std::invalid_argument(file + " would leave a resolution table under the crossover law, which has no table "
                                    "form (" + (law ? "the file names the law" : "the experiment holds the law") + ", " +
                                    (kind_named || table_named ? "the file the table" : "the experiment the table") + ")");
    }
    if (crossover) {
        for (const std::string& tag : crossover_tags) {
            if (!bank.supplied->contains(tag)) {
                throw std::invalid_argument(file + " names the crossover law without " + tag);
            }
        }
    }
}

}  // namespace

BraggPdExperiment instrument_bank_experiment(std::string text, const std::string& where) {
    for (int attempt = 0;; ++attempt) {
        try {
            return experiment_from_edi_text(text, where);
        } catch (const DomainValidationError& error) {
            // A doublet ratio the block states without the second wavelength: the experiment it updates may hold one.
            // The wavelength takes a placeholder, never applied; the merged values are checked when it is applied.
            const bool doublet = std::any_of(error.diagnostics().begin(), error.diagnostics().end(), [](const auto& d) {
                return d.code.ends_with("doublet-domain");
            });
            const auto tags = tags_of(text);
            if (attempt > 64 || !doublet ||
                std::find(tags.begin(), tags.end(), "_instrument.setup_wavelength_2") != tags.end()) {
                throw;
            }
            const auto block = text.rfind("data_", 0) == 0 ? 0 : text.find("\ndata_");
            const auto line_end = block == std::string::npos ? std::string::npos : text.find('\n', block + 1);
            if (line_end == std::string::npos) throw;
            text.insert(line_end + 1, "_instrument.setup_wavelength_2 1.\n");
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

namespace {

// Returns whether the bank was sparse (an update, not a whole instrument).
bool compose_instrument_file(ExperimentBase& experiment, const InstrumentFile& file, const std::string& bank) {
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
    if (!chosen->refusal.empty()) throw std::invalid_argument(chosen->refusal);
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
    // A sparse bank (a CIF) changes a selector only when it names it; another program's file states them all.
    const bool sparse = chosen->sparse && chosen->supplied;
    const auto names = [&](const char* tag) { return !sparse || chosen->supplied->contains(tag); };
    const std::string type = names("_peak.type") ? effective_peak_type(source) : effective_peak_type(experiment);
    const bool law = names("_instrument.calib_d_to_tof_law");
    if (sparse) check_sparse_bank(experiment, *chosen, file.name, type, law);
    // The engine never draws the epithermal reciprocal TOF term: the polynomial law takes the offset, linear and
    // quadratic terms and the crossover its own thermal reciprocal, so a file stating one would be read and not drawn.
    const OptionalParameter& reciprocal = source.instrument.calib_d_to_tof_reciprocal;
    if (reciprocal && reciprocal->value.get() != 0. &&
        (!chosen->supplied || chosen->supplied->contains("_instrument.calib_d_to_tof_reciprocal"))) {
        throw std::invalid_argument(file.name + " states a reciprocal d-to-TOF term (" + number(reciprocal->value.get()) +
                                    "), which edi does not draw (the crossover law has its own thermal reciprocal term)");
    }
    // The record names one source (ADR-0129 I6). A whole file replaces it, corrections included (a caller with
    // corrections of its own, the pcr, sets them again). A sparse bank becomes the source of exactly what it supplies,
    // so it is refused where the previous source would stay behind under its name: a locked row it does not supply,
    // or, under the same law, a correction to a term it does not supply (a correction belongs to the file whose term
    // it corrects).
    const auto supplies = [&](const std::string& tag) { return !sparse || chosen->supplied->contains(tag); };
    const std::string previous = experiment.instrument_file_name.empty() ? std::string("the experiment's own lock")
                                                                          : experiment.instrument_file_name;
    if (sparse && experiment.instrument_file_locked == "yes") {
        for (const auto& row : experiment.instrument_file_items) {
            if (!supplies(row->tag.value())) {
                throw std::invalid_argument(file.name + " does not supply " + row->tag.value() + ", which " +
                                            previous + " locks; unlock the instrument first, or load a file that "
                                            "states the whole instrument");
            }
        }
    }
    // A change of calibration law clears the corrections, which belong to the other law.
    const bool law_changes = law && std::string(source.instrument.calib_d_to_tof_law) !=
                                        std::string(experiment.instrument.calib_d_to_tof_law);
    for (OptionalParameter* correction : instrument_corrections(experiment)) {
        if (!*correction || !sparse || law_changes) continue;
        std::string term = (*correction)->spec != nullptr ? (*correction)->spec->edi_names[0] : std::string();
        // "_peak_correction.broad_gauss_w" corrects "_peak.broad_gauss_w".
        if (const auto at = term.find("_correction."); at != std::string::npos) term.erase(at, 11);
        const std::optional<double> su = (*correction)->uncertainty.get();
        const bool says = (*correction)->value.get() != 0. || (*correction)->free.get() || (su && *su != 0.);
        if (says && !supplies(term)) {
            throw std::invalid_argument(file.name + " does not supply " + term + ", which keeps a correction to " +
                                        previous + "'s value; load a file that states it");
        }
    }
    for (OptionalParameter* correction : instrument_corrections(experiment)) correction->reset();
    // The profile and laws, then the instrument items over the slots that profile carries.
    experiment.peak.type = type;
    conform_peak_slots(experiment.peak, type);
    if (names("_peak.gauss_law")) experiment.peak.gauss_law = source.peak.gauss_law;
    if (names("_peak.lorentz_law")) experiment.peak.lorentz_law = source.peak.lorentz_law;
    if (names("_peak.resolution_kind")) experiment.peak.resolution_kind = source.peak.resolution_kind;
    if (law) experiment.instrument.calib_d_to_tof_law = source.instrument.calib_d_to_tof_law;
    // A whole-profile file sets Z and the crossover blocks as it has them (absent included); a sparse bank sets only the
    // values it supplies, below, and the crossover block with the law it names.
    for (const auto& slot : detail::peak_resolution_slots()) {
        const bool crossover = slot.family == detail::ResolutionFamily::Crossover;
        if ((!sparse && (crossover || slot.family == detail::ResolutionFamily::LorentzZ)) || (sparse && crossover && law)) {
            experiment.peak.*slot.field = source.peak.*slot.field;
        }
    }
    for (const auto& slot : detail::instrument_resolution_slots()) {
        if (slot.family == detail::ResolutionFamily::Crossover && (!sparse || law)) {
            experiment.instrument.*slot.field = source.instrument.*slot.field;
        }
    }
    if (sparse) engage_tch_z(experiment.peak, type);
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
    // A sparse bank keeps the target's table unless it supplies one, or names the law kind, which has none.
    if (!sparse || chosen->supplied->contains(kTableTag)) {
        experiment.peak_table.assign(std::move(table));
    } else if (chosen->supplied->contains("_peak.resolution_kind") && experiment.peak.resolution_kind != "table") {
        experiment.peak_table.assign({});
    }
    experiment.instrument_file_name = file.name;
    experiment.instrument_file_format = file.format;
    experiment.instrument_file_bank = file.banks.size() > 1 ? chosen->name : std::string();
    experiment.instrument_file_note = chosen->note;
    experiment.instrument_file_locked = "yes";
    experiment.instrument_file_items.assign(std::move(items));
    return sparse;
}

// The instrument and peak values a save and reopen of the experiment would not bring back, as "tag value": what
// the experiment's own rules do not hold (a term the calibration law holds at 0 and fixed, a doublet ratio without its
// second wavelength, ...). A save the reader refuses throws.
std::map<std::string, std::string> unsaved_values(const ExperimentBase& experiment, const std::string& file) {
    BraggPdExperiment held(experiment);
    held.linked_structures.assign({});  // the links name the project's structures, which this check leaves out
    Project project = empty_project("instrument_check", "");
    const std::string name = held.name;
    add_loaded_experiment(project, held);
    const std::string text = block_edi_text(project, BlockKind::EXPERIMENT, name);
    crysta::experiment_from_edi_text(text);  // crysta's reader holds rules of its own (the crossover law's zeros)
    BraggPdExperiment back = experiment_from_edi_text(text, file, [](const std::string&) {});
    std::vector<Parameter*> mine = held.peak.parameters(), theirs = back.peak.parameters();
    for (Parameter* parameter : held.instrument.parameters()) mine.push_back(parameter);
    for (Parameter* parameter : back.instrument.parameters()) theirs.push_back(parameter);
    std::map<std::string, std::string> out;
    std::map<std::string, const Parameter*> reopened;
    for (const Parameter* parameter : theirs) reopened.emplace(tag_of(*parameter), parameter);
    for (const Parameter* parameter : mine) {
        const auto found = reopened.find(tag_of(*parameter));
        const double value = parameter->value;
        // Within the writer's rounding: a save keeps about six significant digits.
        const bool same = found != reopened.end() && found->second->free == parameter->free &&
                          std::abs(found->second->value - value) <= 1e-5 * std::abs(value) + 1e-12;
        if (!same) out.emplace(tag_of(*parameter), number(value) + (parameter->free ? " (free)" : ""));
    }
    return out;
}

// An update (a sparse bank) is admitted on what it leaves, the merged values, not on what the file supplied: the
// result must save and reopen as it stands, apart from what the experiment already could not (that is not this file's
// doing). A whole file replaces the instrument state and merges nothing.
void check_composed(const ExperimentBase& before, const ExperimentBase& composed, const std::string& file) {
    std::map<std::string, std::string> lost;
    try {
        lost = unsaved_values(composed, file);
    } catch (const std::exception& refusal) {
        throw std::invalid_argument(file + " would leave an instrument that does not read back: " + refusal.what());
    }
    std::map<std::string, std::string> already;
    try {
        already = unsaved_values(before, file);
    } catch (const std::exception&) {
        // The experiment before the update did not save either; every value the update leaves is checked.
    }
    for (const auto& [tag, value] : lost) {
        if (const auto held = already.find(tag); held != already.end() && held->second == value) continue;
        throw std::invalid_argument(file + " would leave " + tag + " at " + value + ", which the instrument's rules "
                                    "do not hold (a save would not keep it); load a file that states it, or set it first");
    }
}

}  // namespace

// The update is composed on a copy and admitted only if that copy reads back, so a refusal changes nothing.
void apply_instrument_file(ExperimentBase& experiment, const InstrumentFile& file, const std::string& bank) {
    BraggPdExperiment composed(experiment);
    if (compose_instrument_file(composed, file, bank)) check_composed(experiment, composed, file.name);
    compose_instrument_file(experiment, file, bank);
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

std::vector<InstrumentTerm> instrument_terms(ExperimentBase& experiment) {
    std::vector<InstrumentTerm> out;
    for (Parameter* parameter : instrument_parameters(experiment)) {
        out.push_back({tag_of(*parameter), parameter->value.get(), !lock_refusal(experiment, *parameter).empty()});
    }
    return out;
}

}  // namespace edi
