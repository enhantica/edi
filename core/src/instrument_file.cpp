// SPDX-License-Identifier: BSD-3-Clause
#include "edi/instrument_file.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

#include "crysta/dictionary_items.hpp"
#include "edi/categories.hpp"
#include "edi/fullprof_irf.hpp"
#include "edi/gsas_instrument.hpp"
#include "edi/maud_instrument.hpp"
#include "edi/io.hpp"
#include "edi/selectors.hpp"
#include "edi/validation.hpp"
#include "instrument_text.hpp"

namespace edi {
namespace {

using instrument_text::cif_tokens;
using instrument_text::CifToken;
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

// The tags a block's text names, lower case, in order: every unquoted token starting with an underscore, as a CIF
// value never does unquoted (a line inside semicolon text is part of a value).
std::vector<std::string> tags_of(const std::string& text) {
    std::vector<std::string> tags;
    for (const CifToken& token : cif_tokens(text, "an instrument block")) {
        if (!token.quoted && token.text.starts_with('_')) tags.push_back(lower(token.text));
    }
    return tags;
}

// Each data block of a CIF text, its name and text (the text before the first block included, as a global part).
// A block starts at a `data_` token, never at a line inside a quoted or semicolon value.
std::vector<std::pair<std::string, std::string>> blocks_of(const std::string& text, const std::string& where) {
    std::vector<std::pair<std::string, std::size_t>> starts;
    for (const CifToken& token : cif_tokens(text, where)) {
        if (!token.quoted && lower(token.text).starts_with("data_")) starts.emplace_back(token.text.substr(5), token.offset);
    }
    std::vector<std::pair<std::string, std::string>> blocks;
    const std::string header = starts.empty() ? std::string() : text.substr(0, starts.front().second);
    for (std::size_t k = 0; k < starts.size(); ++k) {
        const std::size_t end = k + 1 < starts.size() ? starts[k + 1].second : text.size();
        blocks.emplace_back(starts[k].first, header + text.substr(starts[k].second, end - starts[k].second));
    }
    return blocks;
}

// A block as the CIF parser reads it: the items given a value (an unquoted `?` or `.` is none) and each loop's columns,
// a column counting only when every row gives it a value.
struct ParsedBlock {
    std::set<std::string> valued;
    std::vector<std::vector<std::string>> loops;  // the valued columns of each loop
    std::vector<std::vector<std::string>> loop_tags;  // every column of each loop
    struct Span {
        std::string tag;
        std::size_t begin, end;
    };
    std::vector<Span> unvalued;  // the items named with `?` or `.`, where they stand in the text
    std::vector<std::string> repeated;  // the items named more than once
};

ParsedBlock parse_block(const std::string& text) {
    ParsedBlock out;
    // Two spellings of one item (a DDLm name and its alias, `_instrument.calib_twotheta_offset` and
    // `_pd_calib.2theta_offset`) are one name, as the parser will read them.
    const auto canonical = [](const std::string& tag) { return lower(crysta::current_edi_name(tag, true)); };
    const std::vector<CifToken> tokens = cif_tokens(text, "an instrument block");
    const auto keyword = [](const CifToken& token) {
        if (token.quoted) return false;
        const std::string word = lower(token.text);
        return word.starts_with('_') || word == "loop_" || word.starts_with("data_") || word.starts_with("save_") ||
               word == "global_" || word == "stop_";
    };
    const auto has_value = [](const CifToken& token) { return token.quoted || (token.text != "?" && token.text != "."); };
    std::set<std::string> seen;
    for (std::size_t i = 0; i < tokens.size();) {
        const std::string word = tokens[i].quoted ? std::string() : lower(tokens[i].text);
        if (word == "loop_") {
            std::vector<std::string> columns;
            std::size_t k = i + 1;
            while (k < tokens.size() && !tokens[k].quoted && tokens[k].text.starts_with('_')) {
                columns.push_back(lower(tokens[k++].text));
                // A loop column declares its name as an item does: once in the block.
                if (!seen.insert(canonical(columns.back())).second) out.repeated.push_back(columns.back());
            }
            std::size_t end = k;
            while (end < tokens.size() && !keyword(tokens[end])) ++end;
            std::vector<std::string> valued;
            const std::size_t count = end - k;
            if (!columns.empty() && count > 0 && count % columns.size() == 0) {
                for (std::size_t c = 0; c < columns.size(); ++c) {
                    bool all = true;
                    for (std::size_t v = k + c; v < end; v += columns.size()) all = all && has_value(tokens[v]);
                    if (all) {
                        valued.push_back(columns[c]);
                        out.valued.insert(columns[c]);
                    }
                }
            }
            out.loops.push_back(std::move(valued));
            out.loop_tags.push_back(std::move(columns));
            i = end;
        } else if (word.starts_with('_')) {
            // A name given twice is the source's own error: refused here, before an unset occurrence is dropped.
            if (!seen.insert(canonical(word)).second) out.repeated.push_back(word);
            if (i + 1 < tokens.size() && !keyword(tokens[i + 1])) {
                if (has_value(tokens[i + 1])) {
                    out.valued.insert(word);
                } else {
                    out.unvalued.push_back({word, tokens[i].offset, tokens[i + 1].end});
                }
                i += 2;
            } else {
                ++i;
            }
        } else {
            ++i;
        }
    }
    return out;
}

// pdCIF's `_pd_calib_d_to_tof` loop (DDLm `.power`/`.coeff`, DDL1 `_power`/`_coeff`) as the calibration items: power
// -1, 0, 1 and 2 are the reciprocal, offset, linear and quadratic terms (S13). Every such loop of the block is mapped,
// its rows read as CIF reads them (across lines, past comments).
std::string map_d_to_tof_loop(std::string text, const std::string& where) {
    for (;;) {
        const std::vector<CifToken> tokens = cif_tokens(text, where);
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
            // Its columns are checked before the loop is mapped away: a name given twice is the source's error.
            for (std::size_t c = 0; c < columns.size(); ++c) {
                if (std::find(columns.begin() + c + 1, columns.end(), columns[c]) != columns.end()) {
                    throw IoError(where + ": the _pd_calib_d_to_tof loop names " + columns[c] + " twice");
                }
            }
            {
                // The two spellings of one column (DDLm and DDL1) are one name too.
                const auto both = [&](const char* dotted, const char* underscored) {
                    return std::find(columns.begin(), columns.end(), dotted) != columns.end() &&
                           std::find(columns.begin(), columns.end(), underscored) != columns.end();
                };
                if (both("_pd_calib_d_to_tof.power", "_pd_calib_d_to_tof_power") ||
                    both("_pd_calib_d_to_tof.coeff", "_pd_calib_d_to_tof_coeff")) {
                    throw IoError(where + ": the _pd_calib_d_to_tof loop names a column in both spellings");
                }
            }
            if (power < 0 || coeff < 0) throw IoError(where + ": _pd_calib_d_to_tof needs its power and coeff columns");
            std::vector<const CifToken*> values;
            std::size_t end = k;
            for (; end < tokens.size(); ++end) {
                const std::string word = lower(tokens[end].text);
                if (!tokens[end].quoted && (word.starts_with('_') || word == "loop_" || word.starts_with("data_") ||
                                            word.starts_with("save_") || word == "global_" || word == "stop_")) {
                    break;
                }
                values.push_back(&tokens[end]);
            }
            if (values.empty() || values.size() % columns.size() != 0) {
                throw IoError(where + ": the _pd_calib_d_to_tof loop's values do not fill its rows");
            }
            std::string items;
            for (std::size_t row = 0; row < values.size(); row += columns.size()) {
                // The power is a bare integer; the coefficient a number as every reader decodes one (an
                // uncertainty dropped), or `?`/`.`, which states the term as unknown.
                // pdCIF types the power Real: 1, 1.0, +1 and 2e0 are the same powers. It is compared exactly, never
                // rounded to a double first, so 1.00000000000000001 is a power edi does not draw.
                const CifToken& power_token = *values[row + std::size_t(power)];
                const auto power_value = instrument_text::decode(power_token);
                std::string exponent;
                if (power_value && power_value->known()) {
                    const std::string& written = power_token.text;
                    const auto read = instrument_text::scan_number(written.substr(0, written.find('(')),
                                                                   instrument_text::Grammar::cif);
                    exponent = read ? read->whole().value_or(std::string()) : std::string();
                }
                const CifToken& coeff_token = *values[row + std::size_t(coeff)];
                const auto decoded = instrument_text::decode(coeff_token);
                if (!decoded || decoded->kind == instrument_text::Decoded::Kind::absent) {
                    throw IoError(where + ": _pd_calib_d_to_tof coefficient " +
                                  (coeff_token.quoted ? "'" + coeff_token.text + "'" : coeff_token.text) +
                                  " is not a number");
                }
                const std::string value = decoded->known() ? instrument_text::number(decoded->number) : "?";
                static const std::map<std::string, std::string> by_power{
                    {"-1", "reciprocal"}, {"0", "offset"}, {"1", "linear"}, {"2", "quadratic"}};
                const auto name = by_power.find(exponent);
                if (name == by_power.end()) {
                    throw IoError(where + ": _pd_calib_d_to_tof power " + power_token.text + " is not one of -1, 0, 1, 2");
                }
                items += "_instrument.calib_d_to_tof_" + name->second + " " + value + "\n";
            }
            const std::size_t from = tokens[i].offset, to = tokens[end - 1].end;
            text = text.substr(0, from) + items + text.substr(to);
            mapped = true;
        }
        if (!mapped) return text;
    }
}

// The `.edi` tags of the instrument items a block names, by their own name or any CIF spelling the reader accepts.
// A value counts only when the block gives one: a `?` or `.` reads as a placeholder and is not supplied.
std::set<std::string> supplied_tags(BraggPdExperiment& experiment, const std::set<std::string>& named) {
    std::set<std::string> out;
    for (Parameter* parameter : instrument_parameters(experiment)) {
        if (parameter->placeholder) continue;
        bool found = false;
        for (const char* name : parameter->spec->edi_names) found = found || named.contains(lower(name));
        for (const char* name : parameter->spec->cif_names) found = found || named.contains(lower(name));
        if (found) out.insert(tag_of(*parameter));
    }
    return out;
}

// What a file does with each instrument field (edi ADR-0129 item 7), in one place:
// - Offset: the 2θ / d→TOF zero and the CW line shifts, the sample's position in the beam, are the experiment's own.
//   One the file states is taken and left free, never locked; one it does not stays as it was.
// - Setup: the X-ray polarization and monochromator angle. One the file states is taken and locked; one it does not
//   stays as it was (a FullProf .irf has no place for them; its .pcr does).
// - Resolution: everything else, replaced whole. A stated term is taken and locked. One the file does not state is
//   one its resolution does not use: it leaves the fit, the never-drawn epithermal reciprocal and, under the crossover
//   law, the polynomial quadratic and rates become 0, and a second wavelength goes when the file states one line.
enum class FieldRole { Offset, Setup, Resolution };

FieldRole field_role(const std::string& tag) {
    if (zero_offset(tag) || tag == "_instrument.calib_sample_displacement" ||
        tag == "_instrument.calib_sample_transparency") {
        return FieldRole::Offset;
    }
    if (tag == "_instrument.setup_polarization_coefficient" || tag == "_instrument.setup_monochromator_twotheta") {
        return FieldRole::Setup;
    }
    return FieldRole::Resolution;
}

// The polynomial law's terms the crossover law holds at 0.
bool polynomial_only(const std::string& tag) {
    static const std::set<std::string> terms{"_instrument.calib_d_to_tof_quadratic", "_peak.rise_alpha_0",
                                             "_peak.rise_alpha_1", "_peak.decay_beta_0", "_peak.decay_beta_1"};
    return terms.contains(tag);
}

// A CIF states the whole resolution, as every other instrument file does: what its
// profile, resolution kind and calibration law use, as the parameter table lists them (peak_category,
// instrument_category). The crossover law uses its own terms in place of the polynomial quadratic and rates; the table
// kind uses its table, with the columns its beam mode reads, in place of the peak width terms; a second wavelength
// and its ratio come together. The 2θ offset is optional (a lock never covers it; absent, the experiment keeps its
// own), and the epithermal reciprocal is never drawn. Returns the missing items, in .edi order.
std::vector<std::string> missing_terms(BraggPdExperiment& source, const ParsedBlock& parsed,
                                       const std::set<std::string>& supplied) {
    std::vector<std::string> missing;
    if (!parsed.valued.contains("_peak.type")) missing.push_back("_peak.type");
    const bool table = std::string(source.peak.resolution_kind) == "table";
    const bool tof = source.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT;
    const bool crossover = tof && std::string(source.instrument.calib_d_to_tof_law) == "crossover";
    std::vector<const Parameter*> used;
    const Category peak = peak_category(source), instrument = instrument_category(source);
    if (!table) {
        for (const auto* fields : {&peak.fields, &peak.asymmetry}) {
            for (const CategoryField& field : *fields) {
                if (field.used_by_profile) used.push_back(field.parameter);
            }
        }
    }
    for (const CategoryField& field : instrument.fields) {
        if (field.used_by_profile) used.push_back(field.parameter);
    }
    if (crossover) {
        for (const auto& slot : detail::peak_resolution_slots()) {
            if (slot.family == detail::ResolutionFamily::Crossover && source.peak.*slot.field) {
                used.push_back(&*(source.peak.*slot.field));
            }
        }
        for (const auto& slot : detail::instrument_resolution_slots()) {
            if (slot.family == detail::ResolutionFamily::Crossover && source.instrument.*slot.field) {
                used.push_back(&*(source.instrument.*slot.field));
            }
        }
    }
    for (const Parameter* parameter : used) {
        if (parameter == nullptr || parameter->spec == nullptr || !is_instrument_item(*parameter->spec)) continue;
        const std::string tag = tag_of(*parameter);
        if (field_role(tag) != FieldRole::Resolution || tag == "_instrument.calib_d_to_tof_reciprocal" ||
            supplied.contains(tag)) {
            continue;
        }
        // The second wavelength and its ratio come together, or not at all (a single line).
        const bool second = tag == "_instrument.setup_wavelength_2" || tag == "_instrument.setup_wavelength_2_to_1_ratio";
        if (second && !supplied.contains("_instrument.setup_wavelength_2") &&
            !supplied.contains("_instrument.setup_wavelength_2_to_1_ratio")) {
            continue;
        }
        if (crossover && polynomial_only(tag)) continue;
        if (std::find(missing.begin(), missing.end(), tag) == missing.end()) missing.push_back(tag);
    }
    if (table) {
        // One loop holds the table: its axis and every width column the beam mode reads, each with a value per row.
        const std::string axis = tof ? "_peak_table.d_spacing" : "_peak_table.two_theta";
        const std::vector<std::string> columns =
            tof ? std::vector<std::string>{"d_spacing", "broad_gauss_variance", "broad_lorentz_fwhm", "rise_alpha",
                                           "decay_beta"}
                : std::vector<std::string>{"two_theta", "broad_gauss_fwhm", "broad_lorentz_fwhm"};
        const std::vector<std::string>* loop = nullptr;
        for (std::size_t l = 0; l < parsed.loop_tags.size() && loop == nullptr; ++l) {
            const auto& tags = parsed.loop_tags[l];
            if (std::find(tags.begin(), tags.end(), axis) != tags.end()) loop = &parsed.loops[l];
        }
        if (loop == nullptr) {
            missing.push_back("_peak_table");
        } else {
            for (const std::string& column : columns) {
                if (std::find(loop->begin(), loop->end(), "_peak_table." + column) == loop->end())
                    missing.push_back("_peak_table." + column);
            }
        }
    }
    return missing;
}

// The text with its save frames blanked out (line ends kept, so every line number stands). A save frame's items are
// scoped to the frame (CIF 2.0 §3.4), so they are no declaration of the block's bank, and no reader of the bank, its
// format or its calibration loop sees them. A frame is still read for its own framing: it opens inside a data block,
// closes with `save_`, nests only in CIF2, and declares each name once and each frame code once in its container.
std::string without_save_frames(const std::string& text, const std::string& where) {
    const auto canonical = [](const std::string& tag) { return lower(crysta::current_edi_name(tag, true)); };
    const auto fail = [&](std::size_t offset, const std::string& what) {
        const auto line = 1 + std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(offset), '\n');
        throw IoError(where + ":" + std::to_string(line) + ": " + what);
    };
    const bool cif2 = cif_lexer::cif2_heading_end(text) != std::string::npos;
    // Each frame's own items and loops are framed as a block's are: an item has a value, a loop names its columns
    // and its values fill whole rows, and no value stands without a name.
    struct Frame {
        std::size_t begin;
        std::set<std::string> names, codes;
        std::optional<CifToken> pending;  // an item still waiting for its value
        bool in_loop = false;
        std::size_t loop_at = 0, columns = 0, values = 0;
    };
    const auto settle = [&](Frame& frame) {
        if (frame.pending) fail(frame.pending->offset, frame.pending->text + " has no value");
        if (frame.in_loop) {
            if (frame.columns == 0) fail(frame.loop_at, "a loop names no columns");
            if (frame.values == 0) fail(frame.loop_at, "a loop has no values");
            if (frame.values % frame.columns != 0) fail(frame.loop_at, "a loop's values do not fill its rows");
        }
        frame.in_loop = false;
    };
    std::vector<Frame> open;
    std::set<std::string> block_codes;
    bool in_block = false;
    std::string out = text;
    for (const CifToken& token : cif_tokens(text, where)) {
        const std::string word = token.quoted ? std::string() : lower(token.text);
        const bool keyword = !token.quoted && (word.starts_with('_') || word == "loop_" || word.starts_with("data_") ||
                                               word.starts_with("save_") || word == "global_" || word == "stop_");
        if (!open.empty() && !keyword) {
            Frame& frame = open.back();
            if (frame.in_loop) {
                if (frame.columns == 0) fail(token.offset, "a loop has values and no column names");
                ++frame.values;
            } else if (frame.pending) {
                frame.pending.reset();
            } else {
                fail(token.offset, "a value stands without a name in a save frame");
            }
            continue;
        }
        if (token.quoted) continue;
        if (word.starts_with("data_")) {
            if (!open.empty()) fail(open.back().begin, "a save frame does not close before the next data block");
            block_codes.clear();
            in_block = true;
        } else if (word == "save_") {
            if (open.empty()) fail(token.offset, "save_ closes no save frame");
            settle(open.back());
            if (open.size() == 1) {
                for (std::size_t at = open.back().begin; at < token.end; ++at) {
                    if (out[at] != '\n' && out[at] != '\r') out[at] = ' ';
                }
            }
            open.pop_back();
        } else if (word.starts_with("save_")) {
            if (!in_block) fail(token.offset, "a save frame outside a data block");
            if (!open.empty()) settle(open.back());
            if (!open.empty() && !cif2) fail(token.offset, "a save frame inside another (CIF 1.1 does not nest them)");
            auto& codes = open.empty() ? block_codes : open.back().codes;
            if (!codes.insert(word.substr(5)).second) fail(token.offset, "the save frame " + token.text + " is given twice");
            open.push_back({token.offset, {}, {}});
        } else if (!open.empty() && word == "loop_") {
            settle(open.back());
            open.back().in_loop = true;
            open.back().loop_at = token.offset;
            open.back().columns = open.back().values = 0;
        } else if (!open.empty() && word.starts_with('_')) {
            Frame& frame = open.back();
            if (!frame.names.insert(canonical(word)).second) fail(token.offset, token.text + " is given twice in its save frame");
            if (frame.in_loop && frame.values == 0) {
                ++frame.columns;
            } else {
                settle(frame);
                frame.pending = token;
            }
        } else if (!open.empty()) {
            fail(token.offset, token.text + " cannot stand in a save frame");
        }
    }
    if (!open.empty()) fail(open.back().begin, "a save frame does not close");
    return out;
}

// A CIF with an instrument block: each data block describing an instrument a bank, read as an experiment of which
// only the instrument part is taken. A block that does not state the whole resolution, or does not read as one, is
// refused when chosen; one that does not parse refuses the file only when it is the file's only bank.
InstrumentFile read_cif(const std::string& path) {
    const std::string text = without_save_frames(read_text(path), path);
    // One lexer frames the file (refusing what it refuses), and each block is told MAUD's or edi's by its own tags: a
    // MAUD block never hides a native one beside it.
    const auto blocks = blocks_of(text, path);
    const auto maud = [](const std::string& block) { return is_maud_instrument(block); };
    const std::size_t native = std::count_if(blocks.begin(), blocks.end(), [&](const auto& block) {
        return !maud(block.second) && describes_instrument(tags_of(block.second));
    });
    // MAUD exports its instrument as CIF-like text of its own, its instruments counted over the whole file.
    if (native == 0 && is_maud_instrument(text)) return read_maud_text(path, text);
    // Block codes are unique regardless of case (CIF 1.1 and 2.0): `data_PEARL` and `data_pearl` are one code twice,
    // and neither block is a bank, found here, while the other banks stand. A file of MAUD's own text, which repeats
    // a phase's block, is MAUD's reader's to frame.
    std::map<std::string, int> code_count;
    for (const auto& block : blocks) ++code_count[lower(block.first)];
    InstrumentFile file;
    file.name = base_name(path);
    file.format = "cif";
    const std::size_t instruments = std::count_if(blocks.begin(), blocks.end(), [&](const auto& block) {
        return maud(block.second) || describes_instrument(tags_of(block.second));
    });
    for (const auto& [name, raw] : blocks) {
        if (code_count[lower(name)] > 1 && (maud(raw) || describes_instrument(tags_of(raw)))) {
            InstrumentBank refused;
            refused.name = name;
            refused.refusal = path + ": the data block code " + name + " is given twice (codes ignore case)";
            file.banks.push_back(std::move(refused));
            continue;
        }
        if (maud(raw)) {
            // A MAUD block beside native ones: its instruments are banks named by the block (and their place in it).
            InstrumentFile part;
            try {
                part = read_maud_text(path, raw);
            } catch (const std::exception& error) {
                if (instruments == 1) throw;
                InstrumentBank refused;
                refused.name = name;
                refused.refusal = error.what();
                file.banks.push_back(std::move(refused));
                continue;
            }
            for (InstrumentBank& bank : part.banks) {
                bank.name = bank.name.empty() ? name : name + "/" + bank.name;
                file.banks.push_back(std::move(bank));
            }
            continue;
        }
        if (!describes_instrument(tags_of(raw))) continue;
        const std::string where = path + " (block " + name + ")";
        InstrumentBank bank;
        bank.name = name;
        try {
            // Every name is declared once, as an item or a loop column, checked on the source's own text before any
            // loop is mapped away.
            if (const ParsedBlock source = parse_block(raw); !source.repeated.empty()) {
                throw IoError(where + ": " + source.repeated.front() + " is given twice");
            }
            std::string block = map_d_to_tof_loop(raw, where);
            const std::vector<std::string> tags = tags_of(block);
            // The marker goes after a CIF 2.0 heading, which must stay the text's first line for its lists to read,
            // and after a byte-order mark, found as the lexer finds them.
            if (std::find(tags.begin(), tags.end(), "_edi.schema_version") == tags.end()) {
                const std::size_t heading = cif_lexer::cif2_heading_end(block);
                const std::size_t at = heading != std::string::npos ? heading : block.starts_with("\xEF\xBB\xBF") ? 3 : 0;
                const bool line_ended = at == 0 || block[at - 1] == '\n' || block[at - 1] == '\r';
                block.insert(at, std::string(line_ended ? "" : "\n") + "_edi.schema_version 3\n");
            }
            const ParsedBlock parsed = parse_block(block);
            if (!parsed.repeated.empty()) throw IoError(where + ": " + parsed.repeated.front() + " is given twice");
            // An offset or setup item named without a value states nothing, so the experiment keeps its own; it is
            // left out of what is read, as an item the file does not name.
            for (auto span = parsed.unvalued.rbegin(); span != parsed.unvalued.rend(); ++span) {
                if (field_role(span->tag) != FieldRole::Resolution) block.erase(span->begin, span->end - span->begin);
            }
            std::vector<std::string> missing_columns;
            bank.experiment = instrument_bank_experiment(block, where, &missing_columns);
            std::set<std::string> supplied = supplied_tags(bank.experiment, parsed.valued);
            for (const char* selector : kSelectorTags) {
                if (parsed.valued.contains(selector)) supplied.insert(selector);
            }
            if (std::any_of(parsed.loop_tags.begin(), parsed.loop_tags.end(), [](const auto& loop) {
                    return std::any_of(loop.begin(), loop.end(), [](const std::string& tag) { return tag.starts_with("_peak_table."); });
                })) {
                supplied.insert(kTableTag);
            }
            // Completeness is told first, then whether what is complete reads.
            std::vector<std::string> missing = missing_terms(bank.experiment, parsed, supplied);
            for (const std::string& column : missing_columns) {
                if (std::find(missing.begin(), missing.end(), column) == missing.end()) missing.push_back(column);
            }
            bank.supplied = std::move(supplied);
            if (!missing.empty()) {
                std::string list;
                for (const std::string& item : missing) list += (list.empty() ? "" : ", ") + item;
                bank.refusal = where + " is an incomplete instrument: a CIF instrument block states the whole resolution, "
                               "and this one is missing " + list;
            } else {
                try {
                    finish_instrument_bank(bank, where);
                } catch (const std::exception& error) {
                    bank.refusal = error.what();
                }
            }
        } catch (const std::exception& error) {
            if (instruments == 1) throw;
            bank = InstrumentBank{};
            bank.name = name;
            bank.refusal = error.what();
        }
        file.banks.push_back(std::move(bank));
    }
    if (file.banks.empty()) throw IoError(path + " holds no data block describing an instrument");
    return file;
}

}  // namespace

namespace {
// Where the first data block's header token ends, as the one lexer reads it (any case, any line end).
std::optional<std::size_t> after_header(const std::string& text, const std::string& where) {
    for (const CifToken& token : cif_tokens(text, where)) {
        if (!token.quoted && lower(token.text).starts_with("data_")) return token.end;
    }
    return std::nullopt;
}
}  // namespace

BraggPdExperiment instrument_bank_experiment(std::string text, const std::string& where,
                                             std::vector<std::string>* missing_columns) {
    detail::DeferInstrumentCheck deferred;  // the bank is checked as its profile (finish_instrument_bank)
    std::set<std::string> inserted;  // the tags given a value here so the block reads: the file supplies none of them
    for (int attempt = 0;; ++attempt) {
        try {
            deferred.missing_columns.clear();
            BraggPdExperiment experiment = experiment_from_edi_text(text, where);
            for (Parameter* parameter : instrument_parameters(experiment)) {
                if (inserted.contains(tag_of(*parameter))) parameter->placeholder = true;
            }
            // A table column the text lacks is told to the caller, or refused: never read as a column of zeros.
            if (missing_columns != nullptr) {
                *missing_columns = deferred.missing_columns;
            } else if (!deferred.missing_columns.empty()) {
                std::string list;
                for (const std::string& tag : deferred.missing_columns) list += (list.empty() ? "" : ", ") + tag;
                throw IoError(where + ": the resolution table has no " + list + " column");
            }
            return experiment;
        } catch (const DomainValidationError& error) {
            // A doublet ratio without its second wavelength: the wavelength takes a placeholder so the block reads, and
            // the completeness check names it as missing.
            const bool doublet = std::any_of(error.diagnostics().begin(), error.diagnostics().end(),
                                             [](const auto& d) { return d.code.ends_with("doublet-domain"); });
            const auto tags = tags_of(text);
            if (attempt > 64 || !doublet ||
                std::find(tags.begin(), tags.end(), "_instrument.setup_wavelength_2") != tags.end()) {
                throw;
            }
            const auto line_end = after_header(text, where);
            if (!line_end) throw;
            text.insert(*line_end, "\n_instrument.setup_wavelength_2 1.\n");
            inserted.insert("_instrument.setup_wavelength_2");
        } catch (const SchemaValidationError& error) {
            if (attempt > 64 || error.diagnostics().empty()) throw;
            // After the first data block's header line, so the items belong to the bank.
            const auto line_end = after_header(text, where);
            if (!line_end) throw;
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
                inserted.insert(tag);
            }
            text.insert(*line_end, "\n" + missing);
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
    // A bank is chosen by its own name, so banks sharing one are listed once, as one bank refused for it.
    std::vector<InstrumentBank> banks;
    for (InstrumentBank& bank : file.banks) {
        const auto same = std::find_if(banks.begin(), banks.end(), [&](const auto& kept) { return kept.name == bank.name; });
        if (same == banks.end()) {
            banks.push_back(std::move(bank));
        } else {
            same->refusal = "the bank '" + bank.name + "' of " + file.name + " is ambiguous: banks have the same name";
        }
    }
    file.banks = std::move(banks);
    return file;
}

namespace {

// The optional instrument slots a profile carries or not, beside the peak type's own (conform_peak_slots).
constexpr OptionalParameter InstrumentBase::* kInstrumentSlots[] = {
    &InstrumentBase::setup_wavelength,           &InstrumentBase::setup_wavelength_2,
    &InstrumentBase::setup_wavelength_2_to_1_ratio, &InstrumentBase::setup_polarization_coefficient,
    &InstrumentBase::setup_monochromator_twotheta, &InstrumentBase::calib_sample_displacement,
    &InstrumentBase::calib_sample_transparency};

bool is_correction(const OptionalParameter& slot) {
    if (!slot || slot->spec == nullptr) return false;
    const std::string tag = slot->spec->edi_names[0];
    return tag.starts_with("_peak_correction.") || tag.starts_with("_instrument_correction.");
}

// A slot's tag, from whichever side holds it; empty when neither does.
std::string slot_tag(const OptionalParameter& a, const OptionalParameter& b) {
    if (a && a->spec != nullptr) return a->spec->edi_names[0];
    if (b && b->spec != nullptr) return b->spec->edi_names[0];
    return {};
}

// The one place a profile meets an experiment: its instrument part becomes the profile's, item for item, but for
// the kept items, which stay the experiment's own. Nothing else of the experiment changes.
void swap_in(ExperimentBase& experiment, const InstrumentProfile& profile) {
    const BraggPdExperiment& part = profile.part;
    for (OptionalParameter* correction : instrument_corrections(experiment)) correction->reset();
    const std::string type = effective_peak_type(part);
    experiment.peak.type = type;
    conform_peak_slots(experiment.peak, type);
    experiment.peak.gauss_law = part.peak.gauss_law;
    experiment.peak.lorentz_law = part.peak.lorentz_law;
    experiment.peak.resolution_kind = part.peak.resolution_kind;
    experiment.instrument.calib_d_to_tof_law = part.instrument.calib_d_to_tof_law;
    // Slots first: the profile's, a kept one staying the experiment's (or the profile's when the experiment has none).
    const auto slot = [&](OptionalParameter& mine, const OptionalParameter& theirs) {
        if (is_correction(mine) || is_correction(theirs)) return;
        const std::string tag = slot_tag(theirs, mine);
        if (tag.empty() || !is_instrument_item(*(theirs ? theirs->spec : mine->spec))) return;
        // Where both hold the slot, the item step below takes the value, by its role.
        if (mine && (theirs || profile.kept.contains(tag))) return;
        mine = theirs;
    };
    for (auto member : PeakBase::optional_parameter_members) slot(experiment.peak.*member, part.peak.*member);
    for (auto member : kInstrumentSlots) slot(experiment.instrument.*member, part.instrument.*member);
    for (const auto& resolution : detail::instrument_resolution_slots()) {
        slot(experiment.instrument.*resolution.field, part.instrument.*resolution.field);
    }
    // Then every item, by tag.
    std::map<std::string, const Parameter*> theirs;
    for (const Parameter* parameter : instrument_parameters(const_cast<BraggPdExperiment&>(part))) {
        theirs.emplace(tag_of(*parameter), parameter);
    }
    // A value the file gives is known from now on, on the fields this experiment's profile shows (a CW experiment's
    // time-of-flight members are never written, whatever they hold).
    std::set<const Parameter*> shown;
    {
        const Category peak = peak_category(experiment), instrument = instrument_category(experiment);
        for (const auto* fields : {&peak.fields, &peak.asymmetry, &instrument.fields}) {
            for (const CategoryField& field : *fields) shown.insert(field.parameter);
        }
    }
    for (Parameter* parameter : instrument_parameters(experiment)) {
        const std::string tag = tag_of(*parameter);
        const auto keep = profile.kept.find(tag);
        const auto found = theirs.find(tag);
        if (keep != profile.kept.end()) {
            if (keep->second == InstrumentProfile::Keep::own_fixed) parameter->free = false;
            continue;
        }
        if (found == theirs.end()) continue;
        const bool placeholder = parameter->placeholder;
        if (field_role(tag) == FieldRole::Offset) {
            parameter->value = found->second->value.get();  // taken, its free state the experiment's (I7)
        } else {
            *parameter = *found->second;
        }
        parameter->placeholder = shown.contains(parameter) ? found->second->placeholder : placeholder;
    }
    std::vector<std::shared_ptr<PeakTableRow>> table;
    for (const auto& row : part.peak_table) table.push_back(std::make_shared<PeakTableRow>(*row));
    experiment.peak_table.assign(std::move(table));
}

// The profile a bank states (edi ADR-0129 item 7). Each field has one role (field_role): an offset the file states
// is taken, one it does not is kept; a setup item likewise, taken locked; a resolution term the file states is taken
// and locked, one it leaves unknown (a placeholder) is kept out of the fit, and any other is the file's own value
// out of the fit: 0 for the never-drawn epithermal reciprocal, the crossover law's polynomial terms and the ratio of a
// single line.
InstrumentProfile profile_of(const InstrumentBank& bank) {
    InstrumentProfile profile;
    profile.part = bank.experiment;
    BraggPdExperiment& part = profile.part;
    const auto stated = [&](const Parameter& parameter) {
        return !parameter.placeholder && (!bank.supplied || bank.supplied->contains(tag_of(parameter)));
    };
    const auto states = [&](const OptionalParameter& slot) { return slot && stated(*slot); };
    InstrumentBase& instrument = part.instrument;
    const bool tof = part.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT;
    const bool crossover = tof && std::string(instrument.calib_d_to_tof_law) == "crossover";
    const bool single_line = states(instrument.setup_wavelength) && !states(instrument.setup_wavelength_2);
    for (Parameter* parameter : instrument_parameters(part)) {
        const std::string tag = tag_of(*parameter);
        switch (field_role(tag)) {
            case FieldRole::Offset:
                if (!stated(*parameter)) profile.kept[tag] = InstrumentProfile::Keep::own;
                parameter->uncertainty = std::nullopt;
                break;
            case FieldRole::Setup:
                if (!stated(*parameter)) {
                    profile.kept[tag] = InstrumentProfile::Keep::own;
                    break;
                }
                parameter->free = false;
                parameter->uncertainty = std::nullopt;
                profile.locked.emplace_back(tag, parameter->value.get());
                break;
            case FieldRole::Resolution: {
                // Terms the file's resolution does not use are 0, whatever a reader filled in for them.
                const bool unused = !stated(*parameter) &&
                                    ((tof && tag == "_instrument.calib_d_to_tof_reciprocal") ||
                                     (crossover && polynomial_only(tag)) ||
                                     (single_line && tag == "_instrument.setup_wavelength_2_to_1_ratio"));
                if (parameter->placeholder && !unused) {
                    profile.kept[tag] = InstrumentProfile::Keep::own_fixed;
                    break;
                }
                parameter->free = false;
                parameter->uncertainty = std::nullopt;
                if (unused) {
                    parameter->value = 0.;
                    parameter->placeholder = false;
                } else if (stated(*parameter)) {
                    profile.locked.emplace_back(tag, parameter->value.get());
                }
                break;
            }
        }
    }
    // A setup item or line shift the bank does not carry at all is not stated either.
    for (OptionalParameter* slot : {&instrument.setup_polarization_coefficient, &instrument.setup_monochromator_twotheta,
                                    &instrument.calib_sample_displacement, &instrument.calib_sample_transparency}) {
        if (*slot) continue;
        const auto* spec = slot == &instrument.setup_polarization_coefficient ? &spec::instrument_polarization_coefficient
                           : slot == &instrument.setup_monochromator_twotheta ? &spec::instrument_monochromator_twotheta
                           : slot == &instrument.calib_sample_displacement    ? &spec::instrument_sample_displacement
                                                                              : &spec::instrument_sample_transparency;
        profile.kept[spec->edi_names[0]] = InstrumentProfile::Keep::own;
    }
    for (OptionalParameter* correction : instrument_corrections(part)) correction->reset();
    return profile;
}

}  // namespace

void finish_instrument_bank(InstrumentBank& bank, const std::string& where) {
    // The epithermal reciprocal is never drawn: the polynomial law takes the offset, linear and quadratic terms and
    // the crossover its own thermal reciprocal, so a file stating one would be read and not drawn.
    const OptionalParameter& reciprocal = bank.experiment.instrument.calib_d_to_tof_reciprocal;
    if (reciprocal && reciprocal->value.get() != 0. && !reciprocal->placeholder &&
        (!bank.supplied || bank.supplied->contains("_instrument.calib_d_to_tof_reciprocal"))) {
        throw IoError(where + " states a reciprocal d-to-TOF term (" + number(reciprocal->value.get()) +
                      "), which edi does not draw (the crossover law has its own thermal reciprocal term)");
    }
    bank.profile = profile_of(bank);
    check_instrument_readable(bank.profile.part, where);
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
        // A bank is chosen by its own name, which must name one bank only.
        std::size_t named = 0;
        for (const InstrumentBank& candidate : file.banks) {
            if (candidate.name != bank) continue;
            chosen = &candidate;
            ++named;
        }
        if (chosen == nullptr) throw std::invalid_argument(file.name + " has no bank '" + bank + "'");
        if (named > 1) {
            throw std::invalid_argument("the bank '" + bank + "' of " + file.name + " is ambiguous: " +
                                        std::to_string(named) + " banks have the same name");
        }
    }
    if (!chosen->refusal.empty()) throw std::invalid_argument(chosen->refusal);
    const BraggPdExperiment& source = chosen->profile.part;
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
    // What the experiment becomes is checked whole, on a copy, before the experiment changes (the profile's kept
    // items are the experiment's own, so only the result can show, say, two line shifts whose sum overflows).
    {
        BraggPdExperiment result(experiment);
        swap_in(result, chosen->profile);
        try {
            check_instrument_readable(result, file.name);
        } catch (const std::exception& error) {
            throw std::invalid_argument(error.what());
        }
    }
    swap_in(experiment, chosen->profile);
    std::vector<std::shared_ptr<InstrumentFileItem>> items;
    for (const auto& [tag, value] : chosen->profile.locked) {
        auto row = std::make_shared<InstrumentFileItem>();
        row->tag = tag;
        row->value = number(value);
        items.push_back(std::move(row));
    }
    experiment.instrument_file_name = file.name;
    experiment.instrument_file_format = file.format;
    // The bank the file declares, a lone one included: its provenance does not depend on its siblings.
    experiment.instrument_file_bank = chosen->name;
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

std::vector<InstrumentTerm> instrument_terms(ExperimentBase& experiment) {
    std::vector<InstrumentTerm> out;
    for (Parameter* parameter : instrument_parameters(experiment)) {
        out.push_back({tag_of(*parameter), parameter->value.get(), !lock_refusal(experiment, *parameter).empty()});
    }
    return out;
}

}  // namespace edi
