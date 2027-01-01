// SPDX-License-Identifier: BSD-3-Clause
#include "edi/instrument_file.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <locale>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>

#include "edi/categories.hpp"
#include "edi/file_families.hpp"
#include "edi/fullprof_irf.hpp"
#include "edi/gsas_instrument.hpp"
#include "edi/maud_instrument.hpp"
#include "edi/io.hpp"
#include "edi/selectors.hpp"
#include "edi/sharing.hpp"
#include "edi/validation.hpp"
#include "identity_bridge.hpp"
#include "instrument_text.hpp"
#include "unicode_text.hpp"
#include "whole_file.hpp"

namespace edi {
namespace {

using instrument_text::cif_tokens;
using instrument_text::CifToken;
using instrument_text::lower;
using instrument_text::number;

std::string read_text(const std::string& path) {
    std::optional<std::string> text = detail::whole_file(path);
    if (!text) throw IoError("cannot read the instrument file " + path);
    return std::move(*text);
}

// The file's base name without the suffix its format claims, as `_instrument_file.name` records it.
std::string base_name(const std::string& path) { return std::filesystem::path(path).filename().string(); }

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
        // `_peak.` is the released spelling of the profile's category.
        for (const char* prefix : {"_peak.", "_peak_profile.", "_instrument_profile.", "_instrument_profile_table.", "_instrument.", "_experiment_type.", "_pd_calib",
                                   "_pd_instr", "_diffrn_radiation"}) {
            if (tag.starts_with(prefix)) return true;
        }
    }
    return false;
}

// pdCIF's `_pd_calib_d_to_tof` loop (power −1, 0, 1, 2) written as edi's reciprocal, offset, linear and quadratic
// d→TOF items, which the experiment reader takes (ADR-0129, S13). Any other power is refused.
// The supplied-set key of a block's `_instrument_profile_table` loop.
constexpr const char* kTableTag = "_instrument_profile_table";

// The tags choosing a bank's profile, width laws, resolution kind and TOF law.
constexpr const char* kSelectorTags[] = {"_peak_profile.function", "_instrument_profile.broad_gauss_law", "_instrument_profile.broad_lorentz_law", "_instrument_profile.kind",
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

// A bank's block as the experiment reader will read it: the items given a value (an unquoted `?` or `.` is none) and
// each loop's columns, a column counting only when every row gives it a value.
struct ParsedBlock {
    std::set<std::string> valued;
    std::vector<std::vector<std::string>> loops;      // the valued columns of each loop
    std::vector<std::vector<std::string>> loop_tags;  // every column of each loop
};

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
    static const std::set<std::string> terms{"_instrument.calib_d_to_tof_quadratic", "_instrument_profile.rise_alpha_0",
                                             "_instrument_profile.rise_alpha_1", "_instrument_profile.decay_beta_0", "_instrument_profile.decay_beta_1"};
    return terms.contains(tag);
}

std::vector<const Parameter*> calibration_slots(BraggPdExperiment& source, bool include_widths) {
    const bool tof = source.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT;
    const bool crossover = tof && std::string(source.instrument.calib_d_to_tof_law) == "crossover";
    std::vector<const Parameter*> used;
    const Category mixing = peak_profile_category(source), peak = instrument_profile_category(source),
                   instrument = instrument_category(source);
    if (include_widths) {
        for (const auto* fields : {&peak.fields, &mixing.fields}) {
            for (const CategoryField& field : *fields) {
                if (field.used_by_profile) used.push_back(field.parameter);
            }
        }
    }
    for (const CategoryField& field : peak.asymmetry) {
        if (field.used_by_profile) used.push_back(field.parameter);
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
    return used;
}

// A CIF states the whole resolution, as every other instrument file does: what its
// profile, resolution kind and calibration law use, as the parameter table lists them (instrument_profile_category,
// peak_profile_category, instrument_category). The crossover law uses its own terms in place of the polynomial quadratic and rates; the table
// kind uses its table, with the columns its beam mode reads, in place of the peak width terms; a second wavelength
// and its ratio come together. The 2θ offset is optional (a lock never covers it; absent, the experiment keeps its
// own), and the epithermal reciprocal is never drawn. Returns the missing items, in .edi order.
std::vector<std::string> missing_terms(BraggPdExperiment& source, const ParsedBlock& parsed,
                                       const std::set<std::string>& supplied) {
    std::vector<std::string> missing;
    if (!parsed.valued.contains("_peak_profile.function")) missing.push_back("_peak_profile.function");
    const bool tof = source.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT;
    const bool table = source.peak.resolution_kind == "table";
    const bool crossover = tof && source.instrument.calib_d_to_tof_law == "crossover";
    const auto used = calibration_slots(source, !table);
    for (const Parameter* parameter : used) {
        if (parameter == nullptr || parameter->spec == nullptr || !is_instrument_item(*parameter->spec)) continue;
        const std::string tag = tag_of(*parameter);
        if (field_role(tag) != FieldRole::Resolution || tag == "_instrument.calib_d_to_tof_reciprocal" ||
            tag == "_instrument_profile.broad_lorentz_z" ||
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
        const std::string axis = tof ? "_instrument_profile_table.d_spacing" : "_instrument_profile_table.two_theta";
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
            missing.push_back("_instrument_profile_table");
        } else {
            for (const std::string& column : columns) {
                if (std::find(loop->begin(), loop->end(), "_instrument_profile_table." + column) == loop->end())
                    missing.push_back("_instrument_profile_table." + column);
            }
        }
    }
    return missing;
}

// ---- the CIF's typed record ---------------------------------------------------------------------------------------

// A data name as the typed record spells it: its canonical caseless form when that is ASCII, as every name edi and
// the dictionary know is, so `_peaK.broad_gauss_w` (a Kelvin sign) is `_instrument_profile.broad_gauss_w` to every reader of the
// block; any other name in lower case. Casefolding never lengthens a name it makes ASCII, so the spelling fits in
// the bytes of the original.
std::string spelling(const std::string& name) {
    const std::string folded = unicode_text::caseless(name);
    const bool ascii = std::all_of(folded.begin(), folded.end(), [](char c) { return static_cast<unsigned char>(c) < 0x80; });
    return ascii && folded.size() <= name.size() ? folded : lower(name);
}

// A data name's identity: its current `.edi` name (an alias and its item are one name), compared without case as CIF
// compares names and codes (canonical caseless matching, CIF 2.0 §3.4 and Table 1).
std::string name_key(const std::string& tag) {
    std::string folded = unicode_text::caseless(detail::current_edi_name(lower(tag), true));
    constexpr std::pair<std::string_view, std::string_view> aliases[] = {
        {"_audit_dataset_id", "_audit_dataset.id"},
        {"_pd_diffractogram_id", "_pd_diffractogram.id"},
        {"_pd_calib_d_to_tof_diffractogram_id", "_pd_calib_d_to_tof.diffractogram_id"},
        {"_pd_calib_d_to_tof_id", "_pd_calib_d_to_tof.id"},
        {"_pd_calib_d_to_tof_power", "_pd_calib_d_to_tof.power"},
        {"_pd_calib_d_to_tof_coeff", "_pd_calib_d_to_tof.coeff"},
        {"_pd_calib_d_to_tof_coeff_su", "_pd_calib_d_to_tof.coeff_su"},
    };
    for (const auto& [alias, canonical] : aliases) {
        if (folded == alias) return std::string(canonical);
    }
    return folded;
}

struct CifItem {
    CifToken name, value;
};
struct CifLoop {
    CifToken head;
    std::vector<CifToken> columns, values;
};
struct CifBlock {
    std::string code;  // as written
    CifToken head;
    std::vector<CifItem> items;
    std::vector<CifLoop> loops;
    std::vector<std::string> names;  // every name the block declares, lower case
    std::string error;               // the block's first framing error: a bank of it is refused with it
    std::size_t begin = 0, end = 0;  // its text, from its data_ to the next block
};
struct CifDocument {
    std::vector<CifItem> preamble;  // items before the first block (edi's own files state their schema there)
    std::vector<CifBlock> blocks;
    std::string framed;             // the text with its save frames blanked and its names spelled, line ends kept
    std::size_t heading = 0;        // the CIF 2.0 heading line or byte-order mark at the text's start
};

bool is_keyword(const CifToken& token) {
    if (token.quoted) return false;
    const std::string word = lower(token.text);
    return word.starts_with('_') || word == "loop_" || word.starts_with("data_") || word.starts_with("save_") ||
           word == "global_" || word == "stop_";
}

// A framing error as the reader tells it: the file, the line the offset is on, and what is wrong there.
std::string framing_error(const std::string& text, const std::string& where, std::size_t offset, const std::string& what) {
    const auto line = 1 + std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(offset), '\n');
    return where + ":" + std::to_string(line) + ": " + what;
}

// A save frame's own items and loops are framed as a block's are.
struct SaveFrame {
    std::size_t begin = 0;
    std::set<std::string> names;
    std::optional<CifToken> pending;
    bool in_loop = false;
    std::size_t loop_at = 0, columns = 0, values = 0;
};

// Refuses a frame whose last name has no value or whose last loop is incomplete, and leaves the loop.
void settle_frame(SaveFrame& frame, const std::string& text, const std::string& where) {
    const auto fail = [&](std::size_t offset, const std::string& what) {
        throw IoError(framing_error(text, where, offset, what));
    };
    if (frame.pending) fail(frame.pending->offset, frame.pending->text + " has no value");
    if (frame.in_loop) {
        if (frame.columns == 0) fail(frame.loop_at, "a loop names no columns");
        if (frame.values == 0) fail(frame.loop_at, "a loop has no values");
        if (frame.values % frame.columns != 0) fail(frame.loop_at, "a loop's values do not fill its rows");
    }
    frame.in_loop = false;
}

// Takes one token inside a save frame, its word in lower case. True when the token closes the frame, whose text is
// then blank.
bool frame_token(const CifToken& token, const std::string& word, SaveFrame& frame, std::string& framed,
                 const std::string& text, const std::string& where) {
    const auto fail = [&](std::size_t offset, const std::string& what) {
        throw IoError(framing_error(text, where, offset, what));
    };
    if (!is_keyword(token)) {
        if (frame.in_loop) {
            if (frame.columns == 0) fail(token.offset, "a loop has values and no column names");
            ++frame.values;
        } else if (frame.pending) {
            frame.pending.reset();
        } else {
            fail(token.offset, "a value stands without a name in a save frame");
        }
    } else if (word == "save_") {
        settle_frame(frame, text, where);
        for (std::size_t at = frame.begin; at < token.end; ++at) {
            if (framed[at] != '\n' && framed[at] != '\r') framed[at] = ' ';
        }
        return true;
    } else if (word.starts_with("save_")) {
        fail(token.offset, "a save frame inside another (CIF does not nest them)");
    } else if (word.starts_with("data_")) {
        fail(frame.begin, "a save frame does not close before the next data block");
    } else if (word == "loop_") {
        settle_frame(frame, text, where);
        frame.in_loop = true;
        frame.loop_at = token.offset;
        frame.columns = frame.values = 0;
    } else if (word.starts_with('_')) {
        if (!frame.names.insert(name_key(token.text)).second) fail(token.offset, token.text + " is given twice in its save frame");
        if (frame.in_loop && frame.values == 0) {
            ++frame.columns;
        } else {
            settle_frame(frame, text, where);
            frame.pending = token;
        }
    } else {
        fail(token.offset, token.text + " cannot stand in a save frame");
    }
    return false;
}

// Writes a name in its one spelling into the token and the framed text.
void spell_name(CifToken& token, std::string& framed) {
    // Every reader of the framed text, MAUD's detection and conversion included, sees the name as spelled.
    token.text = spelling(token.text);
    for (std::size_t at = token.offset; at < token.end; ++at) {
        const std::size_t k = at - token.offset;
        framed[at] = k < token.text.size() ? token.text[k] : ' ';
    }
}

// The file framed once, before anything reads it: each data block's items and loops, and its save frames checked
// and set aside. A save frame's items are scoped to the frame (CIF 2.0 §3.4), so they are no declaration of the
// bank; CIF nests no frame in another (CIF 2.0 §4(a), CIF 1.1). Codes and names compare without case. A framing
// error outside a block, or in a save frame, refuses the file; one inside a block refuses that block's bank.
// In edi's own file (`own`) a loop may have no rows, as a project's experiment without data has.
CifDocument frame_cif(const std::string& text, const std::string& where, bool own) {
    const auto fail = [&](std::size_t offset, const std::string& what) {
        throw IoError(framing_error(text, where, offset, what));
    };
    CifDocument doc;
    doc.framed = text;
    const std::size_t heading = cif_lexer::cif2_heading_end(text);
    doc.heading = heading != std::string::npos ? heading : cif_lexer::utf8_bom_size(text);

    std::optional<SaveFrame> frame;
    std::set<std::string> frame_codes;  // the current block's

    // The block (or the preamble) being framed.
    std::optional<CifToken> pending;
    bool in_loop = false;
    const auto block_fail = [&](std::size_t offset, const std::string& what) {
        if (doc.blocks.empty()) fail(offset, what);
        CifBlock& block = doc.blocks.back();
        if (block.error.empty()) block.error = framing_error(text, where, offset, what);
    };
    const auto settle = [&] {
        if (pending) block_fail(pending->offset, pending->text + " has no value");
        if (in_loop && !doc.blocks.empty()) {
            const CifLoop& loop = doc.blocks.back().loops.back();
            if (loop.columns.empty()) block_fail(loop.head.offset, "a loop names no columns");
            else if (loop.values.empty() && !own) block_fail(loop.head.offset, "a loop has no values");
            else if (loop.values.size() % loop.columns.size() != 0) block_fail(loop.head.offset, "a loop's values do not fill its rows");
        }
        pending.reset();
        in_loop = false;
    };
    for (CifToken token : cif_tokens(text, where)) {
        if (!token.quoted && token.text.starts_with('_')) {
            spell_name(token, doc.framed);
        }
        const std::string word = token.quoted ? std::string() : lower(token.text);
        if (frame) {
            if (frame_token(token, word, *frame, doc.framed, text, where)) frame.reset();
            continue;
        }
        if (word.starts_with("data_")) {
            settle();
            if (!doc.blocks.empty()) doc.blocks.back().end = token.offset;
            CifBlock block;
            block.code = token.text.substr(5);
            block.head = token;
            block.begin = token.offset;
            doc.blocks.push_back(std::move(block));
            frame_codes.clear();
            // CIF requires a code after data_ (CIF 1.1 §6, CIF 2.0 §3.3).
            if (doc.blocks.back().code.empty()) block_fail(token.offset, "a data block has no code (data_ alone)");
            continue;
        }
        if (word.starts_with("save_")) {
            if (doc.blocks.empty()) fail(token.offset, "a save frame outside a data block");
            if (word == "save_") fail(token.offset, "save_ closes no save frame");
            settle();
            if (!frame_codes.insert(unicode_text::caseless(token.text.substr(5))).second) {
                fail(token.offset, "the save frame " + token.text + " is given twice");
            }
            frame = SaveFrame{};
            frame->begin = token.offset;
            continue;
        }
        if (word == "global_" || word == "stop_") {
            block_fail(token.offset, token.text + " is not read in a data block");
            continue;
        }
        if (!doc.blocks.empty() && !doc.blocks.back().error.empty()) {
            // A broken block is not typed further; its names still tell what it describes.
            if (word.starts_with('_')) doc.blocks.back().names.push_back(word);
            continue;
        }
        if (word == "loop_") {
            settle();
            if (doc.blocks.empty()) fail(token.offset, "a loop outside a data block");
            doc.blocks.back().loops.push_back({token, {}, {}});
            in_loop = true;
            continue;
        }
        if (word.starts_with('_')) {
            if (!doc.blocks.empty()) doc.blocks.back().names.push_back(word);
            if (in_loop && doc.blocks.back().loops.back().values.empty()) {
                doc.blocks.back().loops.back().columns.push_back(token);
                continue;
            }
            settle();
            pending = token;
            continue;
        }
        // A value.
        if (in_loop) {
            CifLoop& loop = doc.blocks.back().loops.back();
            if (loop.columns.empty()) block_fail(token.offset, "a loop has values and no column names");
            else loop.values.push_back(token);
        } else if (pending) {
            (doc.blocks.empty() ? doc.preamble : doc.blocks.back().items).push_back({*pending, token});
            pending.reset();
        } else {
            block_fail(token.offset, "a value stands without a name");
        }
    }
    if (frame) fail(frame->begin, "a save frame does not close");
    settle();
    if (!doc.blocks.empty()) doc.blocks.back().end = text.size();
    return doc;
}

// A value of a numeric item: an unquoted CIF number (its uncertainty in brackets, or edi's own `()` mark of a refined
// value), or `?` or `.`. A quoted value is text in CIF (1.1 §§10 and 13), so `'0.01'` is no number. In edi's own file
// (`own`) the uncertainty is a number of its own, as a project keeps it: `0.231(0.0078)`.
std::optional<std::string> number_refusal(const CifToken& name, const CifToken& value, bool own = false) {
    if (value.quoted) return name.text + " '" + value.text + "' is quoted text, not a number";
    if (value.text == "?" || value.text == ".") return std::nullopt;
    std::string text = value.text;
    if (text.ends_with("()")) text.resize(text.size() - 2);
    if (const auto open = text.find('('); own && open != std::string::npos && open > 0 && text.ends_with(')')) {
        const auto uncertainty = instrument_text::scan_number(std::string_view(text).substr(open + 1, text.size() - open - 2),
                                                              instrument_text::Grammar::cif);
        if (uncertainty && !uncertainty->negative) text.resize(open);
    }
    if (!instrument_text::decode_field(text, false)) return name.text + " " + value.text + " is not a number";
    return std::nullopt;
}

// A bank's block typed: every name declared once (any spelling, any case), every numeric value a number, and pdCIF's
// `_pd_calib_d_to_tof` loop (DDLm `.power`/`.coeff`, DDL1 `_power`/`_coeff`) read as the calibration items: power
// -1, 0, 1 and 2 are the reciprocal, offset, linear and quadratic terms (S13).
struct TypedBlock {
    std::vector<CifItem> items;                               // the block's own items, as written
    std::vector<std::pair<std::string, std::string>> mapped;  // the calibration loop's items: name, value
    std::vector<const CifLoop*> loops;                        // every other loop
    std::set<std::size_t> uncertain;  // where a number with a standard uncertainty starts: the bank reads its value
};

std::optional<std::string> collect_names(const CifDocument& doc, const CifBlock& block, std::set<std::string>& seen) {
    for (const auto* items : {&doc.preamble, &block.items}) {
        for (const CifItem& item : *items) {
            if (!seen.insert(name_key(item.name.text)).second) return lower(item.name.text);
        }
    }
    for (const CifLoop& loop : block.loops) {
        for (const CifToken& column : loop.columns) {
            if (!seen.insert(name_key(column.text)).second) return lower(column.text);
        }
    }
    return std::nullopt;
}

bool stated_scalar(const CifToken& value) {
    return !value.compound && (value.quoted || (value.text != "?" && value.text != "."));
}

std::vector<const CifToken*> block_values(const CifBlock& block, std::string_view key) {
    const auto matches = [&](const CifToken& name) { return name_key(name.text) == key; };
    std::vector<const CifToken*> values;
    for (const CifItem& item : block.items) {
        if (matches(item.name)) values.push_back(&item.value);
    }
    for (const CifLoop& loop : block.loops) {
        for (std::size_t k = 0; k < loop.columns.size(); ++k) {
            if (!matches(loop.columns[k])) continue;
            for (std::size_t v = k; v < loop.values.size(); v += loop.columns.size()) values.push_back(&loop.values[v]);
        }
    }
    return values;
}

struct DatasetMembership {
    std::set<std::string> ids;
    std::string error;
};

DatasetMembership dataset_membership(const CifBlock& block) {
    DatasetMembership membership;
    for (const CifToken* value : block_values(block, "_audit_dataset.id")) {
        // DDLm Word compares as written and contains no ASCII whitespace.
        if (!stated_scalar(*value) || value->text.empty() || value->text.find_first_of(" \t\r\n") != std::string::npos) {
            membership.error = "dataset membership must be a stated Word (_audit_dataset.id)";
        } else if (!membership.ids.insert(value->text).second) {
            membership.error = "dataset membership " + value->text + " is given twice (_audit_dataset.id)";
        }
    }
    return membership;
}

bool is_diffractogram_id(const CifToken& name) {
    return name_key(name.text) == "_pd_diffractogram.id";
}

bool is_calibration_field(const CifToken& name) {
    const std::string key = name_key(name.text);
    return key.starts_with("_pd_calib_d_to_tof.") || key.starts_with("_pd_calib_d_to_tof_");
}

const CifToken* diffractogram_key(const CifBlock& block, const std::string& where) {
    const auto fail = [&](const std::string& reason) {
        throw IoError(where + ": data block " + block.code + ": " + reason + " (_pd_diffractogram.id)");
    };
    for (const CifLoop& loop : block.loops) {
        if (std::ranges::any_of(loop.columns, is_diffractogram_id)) fail("the diffractogram id is a scalar item, not a loop column");
    }
    const CifToken* key = nullptr;
    for (const CifItem& item : block.items) {
        if (!is_diffractogram_id(item.name)) continue;
        if (key) fail("the diffractogram id is given twice");
        if (!stated_scalar(item.value)) fail("the diffractogram id must be a stated scalar Text key");
        key = &item.value;
    }
    return key;
}

bool resolves_diffractogram(const CifDocument& doc, const CifBlock& block, const std::set<std::string>& ids,
                           const CifToken* local_key, const std::map<std::string, int>& code_count,
                           const std::string& owner, const std::string& where) {
    if (ids.empty()) return local_key && local_key->text == owner;
    std::set<std::string> matched;
    for (const CifBlock& candidate : doc.blocks) {
        const bool selected = &candidate == &block;
        if (!selected && (!candidate.error.empty() || code_count.at(unicode_text::caseless(candidate.code)) > 1)) continue;
        const auto sibling = selected ? DatasetMembership{ids, {}} : dataset_membership(candidate);
        std::vector<std::string> scopes;
        for (const std::string& id : sibling.ids) {
            if (ids.contains(id)) scopes.push_back(id);
        }
        if (scopes.empty()) continue;
        if (!sibling.error.empty()) throw IoError(where + ": data block " + candidate.code + ": " + sibling.error);
        const CifToken* key = selected ? local_key : diffractogram_key(candidate, where);
        if (!key || key->text != owner) continue;
        std::set<std::string> names;
        if (!selected && collect_names(doc, candidate, names)) continue;
        for (const std::string& scope : scopes) {
            if (!matched.insert(scope).second) {
                throw IoError(std::string(where)
                                  .append(": diffractogram id ")
                                  .append(owner)
                                  .append(" is given twice in the lookup scope ")
                                  .append(scope)
                                  .append(" (data block ")
                                  .append(candidate.code)
                                  .append(", _pd_diffractogram.id)"));
            }
        }
    }
    return !matched.empty();
}

// The experiment schema a bank's names are in: the one the file states; else the released names' last, 3, when the
// block uses one of them; else the current one.
int block_schema_version(const CifDocument& doc, const CifBlock& block) {
    for (const auto* items : {&doc.preamble, &block.items}) {
        for (const CifItem& item : *items) {
            if (lower(item.name.text) == "_edi.schema_version") return detail::experiment_schema_version(item.value.text);
        }
    }
    const int current = detail::current_experiment_schema_version();
    const bool released = std::ranges::any_of(
        block.names, [&](const std::string& name) { return detail::project_item_spelling(name, current, true).retired; });
    return released ? 3 : current;
}

// The current `.edi` tag of a name a block of that schema gives.
std::string current_tag(const std::string& name, int schema_version) {
    return detail::project_item_spelling(lower(name), schema_version, true).name;
}

// The one loop of the block holding `_pd_calib_d_to_tof` fields, or none. Such a field stands nowhere else.
const CifLoop* calibration_loop(const CifDocument& doc, const CifBlock& block, const std::string& where) {
    const auto fail = [&](const std::string& what) { throw IoError(where + ": " + what); };
    for (const CifItem& item : doc.preamble) {
        if (is_diffractogram_id(item.name)) fail("the diffractogram id belongs in a data block (_pd_diffractogram.id)");
        if (is_calibration_field(item.name)) fail(item.name.text + " belongs in the _pd_calib_d_to_tof loop");
    }
    for (const CifItem& item : block.items) {
        if (is_calibration_field(item.name)) fail(item.name.text + " belongs in the _pd_calib_d_to_tof loop");
    }
    const CifLoop* calibration = nullptr;
    for (const CifLoop& loop : block.loops) {
        const auto field = std::ranges::find_if(loop.columns, is_calibration_field);
        if (field == loop.columns.end()) continue;
        if (calibration) {
            const auto first = std::ranges::find_if(calibration->columns, is_calibration_field);
            fail(first->text + " and " + field->text + " belong in the same _pd_calib_d_to_tof loop");
        }
        calibration = &loop;
    }
    return calibration;
}

// A calibration row's key, its term id or diffractogram id in column c, is one stated value.
void check_row_keys(const CifLoop& loop, std::size_t c, const std::string& name, const std::string& where) {
    const auto fail = [&](const std::string& what) { throw IoError(where + ": " + what); };
    for (std::size_t v = c; v < loop.values.size(); v += loop.columns.size()) {
        const CifToken& cell = loop.values[v];
        if (cell.compound) {
            fail(name + " " + cell.text + " is a list or table; a calibration row's key is one value");
        }
        if (!cell.quoted && (cell.text == "?" || cell.text == ".")) {
            fail(name + " is " + cell.text + " in a row: a calibration row's key must be stated");
        }
    }
}

// The calibration loop's rows, their diffractogram ids in column c, belong to one diffractogram the file declares.
void check_diffractogram_link(const CifDocument& doc, const CifBlock& block, const CifLoop& loop, std::size_t c,
                              const std::string& name, const std::set<std::string>& ids, const CifToken* local_key,
                              const std::map<std::string, int>& code_count, const std::string& where) {
    const auto fail = [&](const std::string& what) { throw IoError(where + ": " + what); };
    std::set<std::string> owners;
    for (std::size_t v = c; v < loop.values.size(); v += loop.columns.size()) owners.insert(loop.values[v].text);
    if (owners.size() > 1) {
        fail("_pd_calib_d_to_tof holds the calibrations of " + std::to_string(owners.size()) +
             " diffractograms; a bank reads one");
    }
    for (const std::string& owner : owners) {
        if (!resolves_diffractogram(doc, block, ids, local_key, code_count, owner, where)) {
            fail(std::string(name).append(" ").append(owner).append(
                " links to a diffractogram the file does not declare (_pd_diffractogram.id)"));
        }
    }
}

// The term's id is the rest of the row's key, typed Code (pdCIF; DDLm: a case-insensitive sequence with no
// ASCII white space, two equal under canonical caseless matching): under one diffractogram it names one
// term. The diffractogram's id is Text, compared as written (check_diffractogram_link).
void check_term_ids(const CifLoop& loop, std::size_t c, const std::string& where) {
    const auto fail = [&](const std::string& what) { throw IoError(where + ": " + what); };
    std::set<std::string> ids;
    for (std::size_t v = c; v < loop.values.size(); v += loop.columns.size()) {
        const CifToken& id = loop.values[v];
        if (id.text.empty() || id.text.find_first_of(" \t\n\r") != std::string::npos) {
            fail("_pd_calib_d_to_tof term '" + id.text + "' is no Code: a code is one word");
        }
        if (!ids.insert(unicode_text::caseless(id.text)).second) {
            fail("_pd_calib_d_to_tof term " + id.text + " is given twice (codes match without regard to case)");
        }
    }
}

// One row of the calibration loop as an instrument item: the name its power stands for, and its coefficient.
std::pair<std::string, std::string> calibration_term(const CifToken& power_token, const CifToken& coeff_token,
                                                     const std::string& where) {
    const auto fail = [&](const std::string& what) { throw IoError(where + ": " + what); };
    // pdCIF types the power Real: 1, 1.0, +1 and 2e0 are the same powers. It is compared exactly, never
    // rounded to a double first, so 1.00000000000000001 is a power edi does not draw.
    std::string exponent;
    if (!power_token.quoted) {
        const std::string& written = power_token.text;
        const auto read = instrument_text::scan_number(written.substr(0, written.find('(')),
                                                       instrument_text::Grammar::cif);
        if (read && instrument_text::decode_field(written, false)) exponent = read->whole().value_or(std::string());
    }
    const auto decoded = coeff_token.quoted ? std::nullopt : instrument_text::decode_field(coeff_token.text, false);
    if (!decoded || decoded->kind == instrument_text::Decoded::Kind::absent) {
        fail("_pd_calib_d_to_tof coefficient " +
             (coeff_token.quoted ? "'" + coeff_token.text + "'" : coeff_token.text) + " is not a number");
    }
    static const std::map<std::string, std::string> by_power{
        {"-1", "reciprocal"}, {"0", "offset"}, {"1", "linear"}, {"2", "quadratic"}};
    const auto name = by_power.find(exponent);
    if (name == by_power.end()) {
        fail("_pd_calib_d_to_tof power " + (power_token.quoted ? "'" + power_token.text + "'" : power_token.text) +
             " is not one of -1, 0, 1, 2");
    }
    // NOLINTNEXTLINE(bugprone-unchecked-optional-access): fail throws without it
    return {"_instrument.calib_d_to_tof_" + name->second, decoded->known() ? number(decoded->number) : "?"};
}

TypedBlock typed_block(const CifDocument& doc, const CifBlock& block, const std::map<std::string, int>& code_count,
                       const std::string& where, int schema_version, bool own) {
    if (!block.error.empty()) throw IoError(block.error);
    const auto fail = [&](const std::string& what) { throw IoError(where + ": " + what); };
    std::set<std::string> seen;
    if (const auto duplicate = collect_names(doc, block, seen)) fail(*duplicate + " is given twice");
    const CifLoop* calibration = calibration_loop(doc, block, where);
    const CifToken* local_key = diffractogram_key(block, where);
    const auto membership = dataset_membership(block);
    if (!membership.error.empty()) fail(membership.error);
    TypedBlock out;
    // A standard uncertainty is no part of an instrument term (profile_of drops it), so the bank reads the number
    // alone; edi's own `()` mark is kept.
    const auto note = [&](const CifToken& value) {
        const auto open = value.text.find('(');
        if (open != std::string::npos && !value.text.ends_with("()")) out.uncertain.insert(value.offset);
    };
    for (const CifItem& item : block.items) {
        if (detail::is_numeric_dictionary_name(current_tag(item.name.text, schema_version))) {
            if (const auto refusal = number_refusal(item.name, item.value, own)) fail(*refusal);
            note(item.value);
        }
        out.items.push_back(item);
    }
    for (const CifLoop& loop : block.loops) {
        if (own && loop.values.empty()) continue;  // states nothing
        std::vector<std::string> columns;
        for (const CifToken& column : loop.columns) {
            if (detail::is_single_row_dictionary_name(current_tag(column.text, schema_version))) {
                fail(lower(column.text) + " holds one value, so it is no loop column");
            }
            columns.push_back(name_key(column.text));
        }
        const auto column = [&](std::string_view key) {
            for (std::size_t c = 0; c < columns.size(); ++c) {
                if (columns[c] == key) return int(c);
            }
            return -1;
        };
        const int power = column("_pd_calib_d_to_tof.power");
        const int coeff = column("_pd_calib_d_to_tof.coeff");
        if (&loop != calibration) {
            for (std::size_t v = 0; v < loop.values.size(); ++v) {
                const CifToken& name = loop.columns[v % loop.columns.size()];
                if (!detail::is_numeric_dictionary_name(current_tag(name.text, schema_version))) continue;
                if (const auto refusal = number_refusal(name, loop.values[v], own)) fail(*refusal);
                note(loop.values[v]);
            }
            out.loops.push_back(&loop);
            continue;
        }
        if (power < 0 || coeff < 0) fail("_pd_calib_d_to_tof needs its power and coeff columns");
        // See PD_CALIB_D_TOF for the types of its term id, diffractogram link and uncertainty.
        for (std::size_t c = 0; c < columns.size(); ++c) {
            if (int(c) == power || int(c) == coeff) continue;
            const std::string& name = columns[c];
            const bool su = name == "_pd_calib_d_to_tof.coeff_su";
            const bool term_id = name == "_pd_calib_d_to_tof.id";
            const bool diffractogram_id = name == "_pd_calib_d_to_tof.diffractogram_id";
            if (!su && !term_id && !diffractogram_id) fail(name + " is no column of the _pd_calib_d_to_tof loop");
            if (!su) check_row_keys(loop, c, name, where);
            if (diffractogram_id) {
                check_diffractogram_link(doc, block, loop, c, name, membership.ids, local_key, code_count, where);
            }
            if (term_id) check_term_ids(loop, c, where);
            if (!su) continue;
            for (std::size_t v = c; v < loop.values.size(); v += columns.size()) {
                if (const auto refusal = number_refusal(loop.columns[c], loop.values[v])) fail(*refusal);
            }
        }
        for (std::size_t row = 0; row < loop.values.size(); row += columns.size()) {
            const auto [tag, value] =
                calibration_term(loop.values[row + std::size_t(power)], loop.values[row + std::size_t(coeff)], where);
            if (!seen.insert(name_key(tag)).second) fail(tag + " is given twice");
            out.mapped.emplace_back(tag, value);
        }
    }
    return out;
}

// The block's text for the experiment reader, made from its typed record alone: every kept token at its own place,
// everything else blank (line ends kept, so a refusal names the source's line). The calibration loop's items and the
// schema marker go on the block's header line.
std::string bank_text(const CifDocument& doc, const std::string& source, const CifBlock& block, const TypedBlock& typed,
                      const std::set<std::size_t>& dropped, int schema_version) {
    std::string out(source.size(), ' ');
    for (std::size_t i = 0; i < source.size(); ++i) {
        if (source[i] == '\n' || source[i] == '\r') out[i] = source[i];
    }
    const auto keep = [&](const CifToken& token) {
        // A name is written as the typed record spells it, in its own bytes (the rest blank).
        if (!token.quoted && token.text.starts_with('_')) {
            std::copy(token.text.begin(), token.text.end(), out.begin() + static_cast<std::ptrdiff_t>(token.offset));
            return;
        }
        std::size_t end = token.end;
        if (typed.uncertain.contains(token.offset)) end = token.offset + token.text.find('(');
        std::copy(source.begin() + static_cast<std::ptrdiff_t>(token.offset),
                  source.begin() + static_cast<std::ptrdiff_t>(end),
                  out.begin() + static_cast<std::ptrdiff_t>(token.offset));
    };
    std::copy(source.begin(), source.begin() + static_cast<std::ptrdiff_t>(doc.heading), out.begin());
    bool schema = false;
    for (const CifItem& item : doc.preamble) {
        keep(item.name);
        keep(item.value);
        schema = schema || lower(item.name.text) == "_edi.schema_version";
    }
    keep(block.head);
    for (std::size_t k = 0; k < typed.items.size(); ++k) {
        if (dropped.contains(k)) continue;
        keep(typed.items[k].name);
        keep(typed.items[k].value);
        schema = schema || lower(typed.items[k].name.text) == "_edi.schema_version";
    }
    for (const CifLoop* loop : typed.loops) {
        keep(loop->head);
        for (const CifToken& column : loop->columns) keep(column);
        for (const CifToken& value : loop->values) keep(value);
    }
    std::string mapped;
    for (const auto& [tag, value] : typed.mapped) mapped.append(" ").append(tag).append(" ").append(value);
    out.insert(block.head.end, mapped);
    if (!schema) out.insert(block.head.offset, "_edi.schema_version " + std::to_string(schema_version) + " ");
    return out;
}

// A data block's framed text, after the items the file gives before its first block.
std::string block_text(const CifDocument& doc, const CifBlock& block) {
    const std::string preamble = doc.framed.substr(0, doc.blocks.front().begin);
    return preamble + doc.framed.substr(block.begin, block.end - block.begin);
}

// Which data blocks describe an instrument, and which of these are MAUD's.
struct BlockKinds {
    std::vector<bool> maud, instrument;
    std::size_t native = 0, instruments = 0;
};

BlockKinds block_kinds(const CifDocument& doc, bool own) {
    BlockKinds kinds;
    const auto single_crystal = [](const CifBlock& block) {
        return std::ranges::any_of(block.items, [](const CifItem& item) {
            return lower(item.name.text) == "_experiment_type.sample_form" && lower(item.value.text) == "single crystal";
        });
    };
    // Each block is told MAUD's or edi's by its own text: a MAUD block never hides a native one beside it.
    for (const CifBlock& block : doc.blocks) {
        kinds.maud.push_back(!own && is_maud_instrument(block_text(doc, block)));
        kinds.instrument.push_back(kinds.maud.back() || (describes_instrument(block.names) && !(own && single_crystal(block))));
    }
    for (std::size_t k = 0; k < doc.blocks.size(); ++k) {
        if (!kinds.maud[k] && kinds.instrument[k]) ++kinds.native;
        if (kinds.instrument[k]) ++kinds.instruments;
    }
    return kinds;
}

// Every block of a file of MAUD blocks frames and has a code of its own.
void check_maud_blocks(const CifDocument& doc, const std::map<std::string, int>& code_count, const std::string& path) {
    for (const CifBlock& block : doc.blocks) {
        if (!block.error.empty()) throw IoError(block.error);
        if (code_count.at(unicode_text::caseless(block.code)) > 1) {
            throw IoError(path + ": the data block code " + block.code + " is given twice (codes ignore case)");
        }
    }
}

// A bank that is listed and cannot be chosen, with the reason.
InstrumentBank refused_bank(const std::string& name, const std::string& refusal) {
    InstrumentBank refused;
    refused.name = name;
    refused.refusal = refusal;
    return refused;
}

// A MAUD block beside native ones: its instruments are banks named by the block (and their place in it). A block that
// does not read is a refused bank, or refuses the file when it is the file's only instrument.
void add_maud_banks(InstrumentFile& file, const CifDocument& doc, const CifBlock& block, const std::string& path, bool only) {
    InstrumentFile part;
    try {
        if (!block.error.empty()) throw IoError(block.error);
        part = read_maud_text(path, block_text(doc, block));
    } catch (const std::exception& error) {
        if (only) throw;
        file.banks.push_back(refused_bank(block.code, error.what()));
        return;
    }
    for (InstrumentBank& bank : part.banks) {
        bank.name = bank.name.empty() ? block.code : block.code + "/" + bank.name;
        file.banks.push_back(std::move(bank));
    }
}

// Whether a value is given: an unquoted `?` or `.` is none.
bool states_value(const CifToken& token) { return token.quoted || (token.text != "?" && token.text != "."); }

void add_loop_columns(ParsedBlock& parsed, const CifLoop& loop, int schema_version) {
    std::vector<std::string> tags, valued;
    for (std::size_t c = 0; c < loop.columns.size(); ++c) {
        tags.push_back(current_tag(loop.columns[c].text, schema_version));
        bool all = true;
        for (std::size_t v = c; v < loop.values.size(); v += loop.columns.size()) {
            all = all && states_value(loop.values[v]);
        }
        if (all) {
            valued.push_back(tags.back());
            parsed.valued.insert(tags.back());
        }
    }
    parsed.loops.push_back(std::move(valued));
    parsed.loop_tags.push_back(std::move(tags));
}

// An offset or setup item named without a value states nothing, so the experiment keeps its own; it is left out of
// what is read, as an item the file does not name: an item of the block by its place in `dropped`, one of the
// calibration loop by leaving the record.
ParsedBlock parsed_block(TypedBlock& typed, std::set<std::size_t>& dropped, int schema_version) {
    ParsedBlock parsed;
    for (std::size_t i = 0; i < typed.items.size(); ++i) {
        const std::string tag = current_tag(typed.items[i].name.text, schema_version);
        if (states_value(typed.items[i].value)) parsed.valued.insert(tag);
        else if (field_role(tag) != FieldRole::Resolution) dropped.insert(i);
    }
    std::erase_if(typed.mapped, [](const auto& item) {
        return item.second == "?" && field_role(item.first) != FieldRole::Resolution;
    });
    for (const auto& [tag, value] : typed.mapped) {
        if (value != "?") parsed.valued.insert(tag);
    }
    for (const CifLoop* loop : typed.loops) add_loop_columns(parsed, *loop, schema_version);
    return parsed;
}

// The instrument items the block gives a value, the choices of its profile and its table included.
std::set<std::string> supplied_items(BraggPdExperiment& experiment, const ParsedBlock& parsed) {
    std::set<std::string> supplied = supplied_tags(experiment, parsed.valued);
    for (const char* selector : kSelectorTags) {
        if (parsed.valued.contains(selector)) supplied.insert(selector);
    }
    if (std::any_of(parsed.loop_tags.begin(), parsed.loop_tags.end(), [](const auto& loop) {
            return std::any_of(loop.begin(), loop.end(), [](const std::string& tag) { return tag.starts_with("_instrument_profile_table."); });
        })) {
        supplied.insert(kTableTag);
    }
    return supplied;
}

// Whether edi's own instrument file may hold the item (lower case); a project's experiment always holds others.
bool instrument_file_item(const std::string& name) {
    return name == "_edi.schema_version" || name.starts_with("_experiment_type.") || name.starts_with("_peak_profile.") ||
           name.starts_with("_instrument");
}

BraggPdExperiment standalone_calibration(const ExperimentBase& experiment, bool named_terms);

// The bank of one of edi's own blocks, `own` when it is in edi's own file and not in a CIF. One that lacks a term or
// is complete and does not read is refused when chosen; a block that is no instrument text throws.
InstrumentBank native_bank(const CifDocument& doc, const std::string& source, const CifBlock& block,
                           const std::map<std::string, int>& code_count, const std::string& where,
                           const std::string& source_path, bool own) {
    InstrumentBank bank;
    bank.name = block.code;
    const int schema_version = block_schema_version(doc, block);
    TypedBlock typed = typed_block(doc, block, code_count, where, schema_version, own);
    std::set<std::size_t> dropped;
    const ParsedBlock parsed = parsed_block(typed, dropped, schema_version);
    const std::string text = bank_text(doc, source, block, typed, dropped, schema_version);
    std::vector<std::string> missing_columns;
    bank.experiment = instrument_bank_experiment(text, where, &missing_columns);
    std::set<std::string> supplied = supplied_items(bank.experiment, parsed);
    // Completeness is told first, then whether what is complete reads.
    std::vector<std::string> missing = missing_terms(bank.experiment, parsed, supplied);
    for (const std::string& column : missing_columns) {
        if (std::find(missing.begin(), missing.end(), column) == missing.end()) missing.push_back(column);
    }
    bank.supplied = std::move(supplied);
    if (!missing.empty()) {
        std::string list;
        for (const std::string& item : missing) list += (list.empty() ? "" : ", ") + item;
        bank.refusal = std::string(where)
                           .append(own ? " is an incomplete instrument: an instrument file states the whole resolution, "
                                         "and this one is missing "
                                       : " is an incomplete instrument: a CIF instrument block states the whole resolution, "
                                         "and this one is missing ")
                           .append(list);
    } else {
        // An experiment whose own instrument came from a file passes that file's note on.
        if (own) bank.note = bank.experiment.instrument_file_note;
        // Combined widths hold the sample's part too, and a load takes them as the instrument's (edi ADR-0143).
        if (own && !std::ranges::all_of(block.names, instrument_file_item) && width_model(bank.experiment) == "combined") {
            const std::string widths = "The widths in " + base_name(source_path) +
                                       " may include its sample's broadening, which makes the size and strain broadening "
                                       "fitted with this instrument too small.";
            // The file passed on can have the same name, and then its note is this very sentence.
            if (bank.note.find(widths) == std::string::npos) bank.note += (bank.note.empty() ? "" : " ") + widths;
        }
        try {
            // A project's experiment may keep corrections to its instrument's terms: the terms as it uses them are taken.
            if (own && std::ranges::any_of(instrument_corrections(bank.experiment), [](const auto* each) { return each->has_value(); })) {
                try {
                    bank.experiment = standalone_calibration(bank.experiment, true);
                } catch (const std::exception& error) {
                    throw IoError(where + " has a correction that cannot be added to its instrument: " + error.what());
                }
            }
            refuse_ikeda_carpenter_domain(bank.experiment, where);
            finish_instrument_bank(bank, where);
        } catch (const std::exception& error) {
            bank.refusal = error.what();
        }
    }
    return bank;
}

// Where the first data block's header token ends, as the one lexer reads it (any case, any line end).
std::optional<std::size_t> after_header(const std::string& text, const std::string& where) {
    for (const CifToken& token : cif_tokens(text, where)) {
        if (!token.quoted && lower(token.text).starts_with("data_")) return token.end;
    }
    return std::nullopt;
}

// A CIF with an instrument block: each data block describing an instrument a bank, read as an experiment of which
// only the instrument part is taken. A block that does not state the whole resolution, or does not read as one, is
// refused when chosen; one that does not parse refuses the file only when it is the file's only bank.
InstrumentFile read_blocks(const std::string& path, bool own) {
    const std::string source = read_text(path);
    const auto none = [&] {
        return IoError(own ? path + " has no instrument to load; choose an instrument file or a powder experiment's file"
                           : path + " holds no data block describing an instrument");
    };
    // A project's own settings stand before any data block, in loops too.
    if (own && !after_header(source, path)) throw none();
    // The file is framed once (frame_cif); discovery and every bank read its typed blocks only.
    const CifDocument doc = frame_cif(source, path, own);
    const BlockKinds kinds = block_kinds(doc, own);
    // Block codes are unique without regard to case (CIF 1.1, and CIF 2.0's canonical caseless matching):
    // `data_PEARL` and `data_pearl` are one code twice, and neither block is a bank, while the other banks stand.
    std::map<std::string, int> code_count;
    for (const CifBlock& block : doc.blocks) ++code_count[unicode_text::caseless(block.code)];
    // MAUD exports its instrument as CIF-like text of its own, its instruments counted over the whole file. It is
    // still a CIF, framed as any other: a block that does not frame, or a code given twice, refuses it.
    if (!own && kinds.native == 0 && is_maud_instrument(doc.framed)) {
        check_maud_blocks(doc, code_count, path);
        return read_maud_text(path, doc.framed);
    }
    InstrumentFile file;
    file.name = base_name(path);
    file.format = own ? "edi" : "cif";
    for (std::size_t k = 0; k < doc.blocks.size(); ++k) {
        const CifBlock& block = doc.blocks[k];
        const std::string& name = block.code;
        if (!kinds.instrument[k]) continue;
        if (code_count[unicode_text::caseless(name)] > 1) {
            file.banks.push_back(refused_bank(
                name, std::string(path).append(": the data block code ").append(name).append(" is given twice (codes ignore case)")));
            continue;
        }
        if (kinds.maud[k]) {
            add_maud_banks(file, doc, block, path, kinds.instruments == 1);
            continue;
        }
        const std::string where = std::string(path).append(" (block ").append(name).append(")");
        InstrumentBank bank;
        try {
            bank = native_bank(doc, source, block, code_count, where, path, own);
        } catch (const std::exception& error) {
            if (kinds.instruments == 1) throw;
            bank = refused_bank(name, error.what());
        }
        file.banks.push_back(std::move(bank));
    }
    if (file.banks.empty()) throw none();
    return file;
}

InstrumentFile read_cif(const std::string& path) { return read_blocks(path, false); }
// Edi's own instrument file, or the experiment file of a project, whose instrument it reads.
InstrumentFile read_edi(const std::string& path) { return read_blocks(path, true); }

}  // namespace

BraggPdExperiment instrument_bank_experiment(std::string text, const std::string& where,
                                             std::vector<std::string>* missing_columns) {
    detail::DeferInstrumentCheck deferred;  // the bank is checked as its profile (finish_instrument_bank)
    std::set<std::string> inserted;  // the tags given a value here so the block reads: the file supplies none of them
    for (int attempt = 0;; ++attempt) {
        try {
            deferred.missing_columns.clear();
            BraggPdExperiment experiment = experiment_from_edi_text(text, where);
            if (missing_columns == nullptr) refuse_ikeda_carpenter_domain(experiment, where);
            for (Parameter* parameter : instrument_parameters(experiment)) {
                if (inserted.contains(tag_of(*parameter))) parameter->placeholder = true;
            }
            // A table column the text lacks is told to the caller, or refused: never read as a column of zeros.
            if (missing_columns != nullptr) {
                *missing_columns = deferred.missing_columns;
            } else if (!deferred.missing_columns.empty()) {
                std::string list;
                for (const std::string& tag : deferred.missing_columns) list += (list.empty() ? "" : ", ") + tag;
                throw IoError(std::string(where).append(": the resolution table has no ").append(list).append(" column"));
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
                const std::string value = tag == "_peak_profile.cutoff_widths"              ? number(PeakBase{}.cutoff_fwhm)
                                          : tag == "_instrument.setup_wavelength" ? std::string("1.")
                                                                                  : std::string("0");
                missing.append(tag).append(" ").append(value).append("\n");
                inserted.insert(tag);
            }
            text.insert(*line_end, "\n" + missing);
        }
    }
}

bool is_instrument_file_text(const std::string& text) {
    try {
        bool block = false;
        for (const CifToken& token : cif_tokens(text, "an instrument file")) {
            const std::string word = token.quoted ? std::string() : lower(token.text);
            block = block || word.starts_with("data_");
            if (word.starts_with('_') && !instrument_file_item(word)) return false;
        }
        return block;
    } catch (const std::exception&) {
        return false;
    }
}

namespace {

// A project's own files end in `.edi` too, so an instrument is written over an earlier instrument file only.
void check_replaceable(const std::string& path) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error) || std::filesystem::file_size(path, error) == 0) return;
    if (!is_instrument_file_text(read_text(path))) throw IoError(path + " is not an instrument file, so it is not replaced; choose another name");
}

void write_instrument_edi(const ExperimentBase& experiment, const std::string& path) {
    check_replaceable(path);
    BraggPdExperiment bank(experiment);
    check_instrument_readable(bank, path);
    const bool tof = bank.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT;
    const bool xray = bank.experiment_type.effective_radiation_probe() == RadiationProbeEnum::XRAY;
    const bool table = bank.peak.resolution_kind == "table";
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << "data_instrument\n_edi.schema_version " << detail::current_experiment_schema_version()
         << "\n_experiment_type.sample_form powder\n_experiment_type.beam_mode "
         << (tof ? "time-of-flight" : "'constant wavelength'")
         << "\n_experiment_type.radiation_probe " << (xray ? "xray" : "neutron")
         << "\n_experiment_type.scattering_type bragg\n_peak_profile.function " << effective_peak_type(bank)
         << "\n_instrument_profile.kind " << (table ? "table" : "law") << '\n';
    if (tof) {
        text << "_instrument.calib_d_to_tof_law "
             << (bank.instrument.calib_d_to_tof_law.empty() ? "polynomial" : bank.instrument.calib_d_to_tof_law) << '\n';
    } else {
        text << "_instrument_profile.broad_gauss_law " << (bank.peak.gauss_law.empty() ? "tan_theta" : bank.peak.gauss_law)
             << "\n_instrument_profile.broad_lorentz_law " << (bank.peak.lorentz_law.empty() ? "tan_theta" : bank.peak.lorentz_law) << '\n';
    }
    std::set<std::string> written;
    for (const Parameter* parameter : calibration_slots(bank, !table)) {
        if (parameter == nullptr || parameter->spec == nullptr || !is_instrument_item(*parameter->spec) ||
            parameter->placeholder || !std::isfinite(parameter->value.get())) continue;
        const auto tag = tag_of(*parameter);
        // A fixed line shift of 0 is the default every experiment lists, left out as the project's writer leaves it out:
        // a stated 0 would replace the shift of the experiment that loads this file.
        if ((tag == "_instrument.calib_sample_displacement" || tag == "_instrument.calib_sample_transparency") &&
            parameter->value.get() == 0. && !parameter->free.get()) continue;
        if (written.insert(tag).second) {
            text << tag << ' ' << number(parameter->value.get()) << '\n';
        }
    }
    if (table) {
        text << "loop_\n";
        if (tof) {
            text << "_instrument_profile_table.d_spacing\n_instrument_profile_table.broad_gauss_variance\n"
                    "_instrument_profile_table.broad_lorentz_fwhm\n_instrument_profile_table.rise_alpha\n_instrument_profile_table.decay_beta\n";
        } else {
            text << "_instrument_profile_table.two_theta\n_instrument_profile_table.broad_gauss_fwhm\n_instrument_profile_table.broad_lorentz_fwhm\n";
        }
        text << "_instrument_profile_table.centre_shift\n";
        for (const auto& row : bank.peak_table) {
            if (tof) {
                text << number(row->d_spacing.get()) << ' ' << number(row->broad_gauss_variance.get()) << ' '
                     << number(row->broad_lorentz_fwhm.get()) << ' ' << number(row->rise_alpha.get()) << ' '
                     << number(row->decay_beta.get());
            } else {
                text << number(row->two_theta.get()) << ' ' << number(row->broad_gauss_fwhm.get()) << ' '
                     << number(row->broad_lorentz_fwhm.get());
            }
            text << ' ' << number(row->centre_shift.get()) << '\n';
        }
    }
    instrument_text::write_text(path, text.str());
}

// `named_terms`: the file names every term, as edi's own does.
BraggPdExperiment standalone_calibration(const ExperimentBase& experiment, bool named_terms) {
    BraggPdExperiment result(experiment);
    auto& p = result.peak;
    auto& i = result.instrument;
    const bool law = p.resolution_kind != "table";
    const bool tan_gauss = law && p.gauss_law != "two_theta";
    const bool tan_lorentz = law && p.lorentz_law != "two_theta";
    const auto fold = [](auto& value, const OptionalParameter& correction, bool compatible = true) {
        if (!correction || correction->value.get() == 0.) return;
        Parameter* base = nullptr;
        if constexpr (std::is_same_v<std::remove_cvref_t<decltype(value)>, OptionalParameter>) {
            if (value) base = &*value;
        } else {
            base = &value;
        }
        if (!compatible || base == nullptr) {
            throw IoError("Standalone instrument export cannot represent " + tag_of(*correction));
        }
        base->value = base->value.get() + correction->value.get();
        base->placeholder = false;
    };
    fold(p.broad_gauss_u, p.correction_broad_gauss_u, tan_gauss);
    fold(p.broad_gauss_v, p.correction_broad_gauss_v, tan_gauss);
    fold(p.broad_gauss_w, p.correction_broad_gauss_w, tan_gauss);
    fold(p.broad_lorentz_x, p.correction_broad_lorentz_x, tan_lorentz);
    fold(p.broad_lorentz_y, p.correction_broad_lorentz_y, tan_lorentz);
    fold(p.broad_gauss_sigma_0, p.correction_broad_gauss_sigma_0, law);
    fold(p.broad_gauss_sigma_1, p.correction_broad_gauss_sigma_1, law);
    fold(p.broad_gauss_sigma_2, p.correction_broad_gauss_sigma_2, law);
    fold(p.broad_lorentz_gamma_0, p.correction_broad_lorentz_gamma_0, law);
    fold(p.broad_lorentz_gamma_1, p.correction_broad_lorentz_gamma_1, law);
    fold(p.broad_lorentz_gamma_2, p.correction_broad_lorentz_gamma_2, law);
    fold(p.rise_alpha_0, p.correction_rise_alpha_0, law);
    fold(p.rise_alpha_1, p.correction_rise_alpha_1, law);
    fold(p.decay_beta_0, p.correction_decay_beta_0, law);
    fold(p.decay_beta_1, p.correction_decay_beta_1, law);
    fold(p.rise_time_epithermal_0, p.correction_rise_time_epithermal_0, law);
    fold(p.rise_time_epithermal_1, p.correction_rise_time_epithermal_1, law);
    fold(p.decay_time_epithermal_0, p.correction_decay_time_epithermal_0, law);
    fold(p.decay_time_epithermal_1, p.correction_decay_time_epithermal_1, law);
    fold(p.rise_time_thermal_0, p.correction_rise_time_thermal_0, law);
    fold(p.rise_time_thermal_1, p.correction_rise_time_thermal_1, law);
    fold(p.decay_time_thermal_0, p.correction_decay_time_thermal_0, law);
    fold(p.decay_time_thermal_1, p.correction_decay_time_thermal_1, law);
    fold(i.calib_d_to_tof_linear, i.correction_calib_d_to_tof_linear);
    fold(i.calib_d_to_tof_quadratic, i.correction_calib_d_to_tof_quadratic);
    fold(i.calib_d_to_tof_thermal_offset, i.correction_calib_d_to_tof_thermal_offset, named_terms);
    fold(i.calib_d_to_tof_thermal_linear, i.correction_calib_d_to_tof_thermal_linear);
    fold(i.calib_d_to_tof_thermal_reciprocal, i.correction_calib_d_to_tof_thermal_reciprocal);
    fold(i.calib_crossover_position, i.correction_calib_crossover_position);
    fold(i.calib_crossover_width, i.correction_calib_crossover_width);
    for (OptionalParameter* correction : instrument_corrections(result)) correction->reset();
    return result;
}

}  // namespace

bool is_instrument_item(const ParameterSpec& spec) {
    return detail::is_instrument_dictionary_tag(spec.edi_names[0]);
}

const std::vector<InstrumentFormat>& instrument_formats() {
    static const std::vector<InstrumentFormat> formats{
        {"fullprof-irf", "FullProf", {".irf"}, [](const std::string& path) { return read_irf(path); }, write_irf},
        {"gsas-ii-instprm", "GSAS-II", {".instprm"}, read_instprm, write_instprm},
        {"gsas-prm", "GSAS", {".prm", ".iparm"}, read_gsas_prm, nullptr},
        {"maud", "MAUD", {".par", ".mdb"}, read_maud, nullptr},
        {"edi", "Edi", {".edi"}, read_edi, write_instrument_edi},
        // Edi's own files of before 26.21 end in .cif, with the same contents.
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
        // The spec the tag came from (slot_tag).
        const ParameterSpec* spec = theirs && theirs->spec != nullptr ? theirs->spec : mine ? mine->spec : nullptr;
        if (tag.empty() || spec == nullptr || !is_instrument_item(*spec)) return;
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
        const Category mixing = peak_profile_category(experiment), peak = instrument_profile_category(experiment),
                       instrument = instrument_category(experiment);
        for (const auto* fields : {&mixing.fields, &peak.fields, &peak.asymmetry, &instrument.fields}) {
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
            parameter->given = found->second->given;
        } else {
            *parameter = *found->second;
        }
        parameter->placeholder = shown.contains(parameter) ? found->second->placeholder : placeholder;
    }
    if (experiment.effective_beam_mode() == BeamModeEnum::CONSTANT_WAVELENGTH &&
        experiment.experiment_type.effective_radiation_probe() == RadiationProbeEnum::XRAY) {
        // Match the native reader's zero pair for an X-ray bank with no second line.
        const auto single_line_default = [](OptionalParameter& wavelength_term, const ParameterSpec& spec) {
            if (wavelength_term) return;
            Parameter zero;
            zero.spec = &spec;
            zero.uncertainty = crysta::Uncertainty::none();
            wavelength_term = zero;
        };
        single_line_default(experiment.instrument.setup_wavelength_2, spec::instrument_wavelength_2);
        single_line_default(experiment.instrument.setup_wavelength_2_to_1_ratio, spec::instrument_wavelength_2_to_1_ratio);
    }
    std::vector<std::shared_ptr<PeakTableRow>> table;
    for (const auto& row : part.peak_table) table.push_back(std::make_shared<PeakTableRow>(*row));
    experiment.peak_table.assign(std::move(table));
}

// A setup item the bank states is taken and locked; one it does not state is kept.
void take_setup_item(InstrumentProfile& profile, Parameter& parameter, const std::string& tag, bool stated) {
    if (!stated) {
        profile.kept[tag] = InstrumentProfile::Keep::own;
        return;
    }
    parameter.free = false;
    parameter.uncertainty = crysta::Uncertainty::none();
    profile.stated.emplace_back(tag, parameter.value.get());
}

// A resolution term the bank states is taken and locked, one its resolution does not use is 0 and locked, and one it
// leaves unknown is kept, out of the fit.
void take_resolution_term(InstrumentProfile& profile, Parameter& parameter, const std::string& tag, bool stated, bool unused) {
    if (parameter.placeholder && !unused) {
        profile.kept[tag] = InstrumentProfile::Keep::own_fixed;
        return;
    }
    parameter.free = false;
    parameter.uncertainty = crysta::Uncertainty::none();
    if (unused) {
        parameter.value = 0.;
        parameter.placeholder = false;
    } else if (stated) {
        profile.stated.emplace_back(tag, parameter.value.get());
    }
}

// A setup item or line shift the bank does not carry at all is not stated either.
void keep_absent_items(InstrumentProfile& profile, InstrumentBase& instrument) {
    for (OptionalParameter* slot : {&instrument.setup_polarization_coefficient, &instrument.setup_monochromator_twotheta,
                                    &instrument.calib_sample_displacement, &instrument.calib_sample_transparency}) {
        if (*slot) continue;
        const auto* spec = slot == &instrument.setup_polarization_coefficient ? &spec::instrument_polarization_coefficient
                           : slot == &instrument.setup_monochromator_twotheta ? &spec::instrument_monochromator_twotheta
                           : slot == &instrument.calib_sample_displacement    ? &spec::instrument_sample_displacement
                                                                              : &spec::instrument_sample_transparency;
        profile.kept[spec->edi_names[0]] = InstrumentProfile::Keep::own;
    }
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
                parameter->uncertainty = crysta::Uncertainty::none();
                break;
            case FieldRole::Setup:
                take_setup_item(profile, *parameter, tag, stated(*parameter));
                break;
            case FieldRole::Resolution: {
                // Terms the file's resolution does not use are 0, whatever a reader filled in for them.
                const bool unused = !stated(*parameter) &&
                                    ((tof && tag == "_instrument.calib_d_to_tof_reciprocal") ||
                                     (crossover && polynomial_only(tag)) ||
                                     (single_line && tag == "_instrument.setup_wavelength_2_to_1_ratio"));
                take_resolution_term(profile, *parameter, tag, stated(*parameter), unused);
                break;
            }
        }
    }
    keep_absent_items(profile, instrument);
    // A profile without a wavelength leaves the receiver's wavelength pair in place.
    if (!tof && !states(instrument.setup_wavelength)) {
        if (!states(instrument.setup_wavelength_2))
            profile.kept[spec::instrument_wavelength_2.edi_names[0]] = InstrumentProfile::Keep::own;
        if (!states(instrument.setup_wavelength_2_to_1_ratio))
            profile.kept[spec::instrument_wavelength_2_to_1_ratio.edi_names[0]] = InstrumentProfile::Keep::own;
    }
    for (OptionalParameter* correction : instrument_corrections(part)) correction->reset();
    return profile;
}

}  // namespace

void finish_instrument_bank(InstrumentBank& bank, const std::string& where, const std::set<std::string>& computed) {
    for (Parameter* parameter : instrument_parameters(bank.experiment)) {
        if (computed.contains(tag_of(*parameter))) parameter->given.clear();
    }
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
    for (const auto& [tag, value] : chosen->profile.stated) {
        auto row = std::make_shared<InstrumentFileItem>();
        row->tag = tag;
        row->value = number(value);
        items.push_back(std::move(row));
        if (tag == spec::instrument_twotheta_bank.edi_names[0] && !experiment.declared_angle)
            experiment.declared_angle = value;
        if (tag == spec::instrument_d_to_tof_linear.edi_names[0]) experiment.declared_difc = value;
    }
    experiment.instrument_file_name = file.name;
    experiment.instrument_file_format = file.format;
    // The bank the file declares, a lone one included: its provenance does not depend on its siblings.
    experiment.instrument_file_bank = chosen->name;
    experiment.instrument_file_note = chosen->note;
    experiment.instrument_file_items.assign(std::move(items));
    // A file's widths are the instrument's alone, so the sample's are kept apart (edi ADR-0143).
    experiment.peak.width_model = "separate";
}

bool can_load_instrument_file(const ExperimentBase& experiment) {
    return experiment.experiment_type.effective_sample_form() == SampleFormEnum::POWDER &&
           experiment.experiment_type.effective_scattering_type() == ScatteringTypeEnum::BRAGG;
}

namespace {

// Each copy of a Shared group in effect that its experiment's resolution does not use: a table takes the place of
// the law's widths, and the crossover law of the polynomial terms.
std::vector<std::string> unused_shared_terms(Project& project) {
    std::vector<std::string> problems;
    const std::vector<NamedSlot> slots = named_slots(project);
    for (const auto& row : project.sequential_fit.shared) {
        const std::string& name = row->parameter_unique_name.value();
        const auto listed = std::find_if(slots.begin(), slots.end(),
                                         [&](const NamedSlot& slot) { return slot.unique_name == name; });
        if (listed == slots.end()) continue;
        const std::vector<Parameter*> copies = shared_group(project, *listed->parameter);
        for (const auto& experiment : project.experiments) {
            const auto held = instrument_parameters(*experiment);
            const auto used = calibration_slots(*experiment, experiment->peak.resolution_kind != "table");
            for (Parameter* copy : copies) {
                if (std::find(held.begin(), held.end(), copy) == held.end()) continue;
                if (std::find(used.begin(), used.end(), copy) != used.end()) continue;
                problems.push_back("Shared '" + name + "': the instrument of experiment '" +
                                   experiment->name.value() + "' does not use it");
            }
        }
    }
    return problems;
}

// What a project's relations and Shared groups refuse, each problem once per occurrence: crysta's relation check
// (relation_problems) and the Shared checks (shared_group_problems, unused_shared_terms).
std::vector<std::string> relation_and_sharing_problems(Project& project) {
    std::vector<std::string> problems = relation_problems(project);
    for (std::string& problem : shared_group_problems(project)) problems.push_back(std::move(problem));
    for (std::string& problem : unused_shared_terms(project)) problems.push_back(std::move(problem));
    return problems;
}

// The project an experiment belongs to, or null for one on its own.
Project* host_of(const ExperimentBase& experiment) {
    const auto* membership = experiment.peak.row.record();
    return membership && membership->owner ? membership->owner->host() : nullptr;
}

// The isotropic terms each linked phase gives the experiment (0 for a phase without a row), checked to be one set:
// combined widths hold the size and strain of the whole experiment, never of one phase.
std::array<const Parameter*, 4> foldable_terms(const ExperimentBase& experiment) {
    for (const auto& row : experiment.sample_broadening) {
        if (!row_written(*row)) continue;
        for (const auto& [kind, model] : {std::pair{"size", row->size_model.value()}, {"strain", row->strain_model.value()}}) {
            if (model != "none" && model != "isotropic") {
                throw std::invalid_argument("phase '" + row->structure_id.value() + "' has the " + model + " " + kind +
                                            " model; combined widths hold only an isotropic size and strain");
            }
        }
    }
    static const Parameter zero{0.0};
    std::array<const Parameter*, 4> terms{&zero, &zero, &zero, &zero};
    std::string first;
    bool seen = false;
    for (const auto& link : experiment.linked_structures) {
        std::array<const Parameter*, 4> own{&zero, &zero, &zero, &zero};
        for (const auto& row : experiment.sample_broadening) {
            if (datablock_key(row->structure_id.value(), "structure") !=
                datablock_key(link->structure_id.value(), "structure")) {
                continue;
            }
            for (std::size_t i = 0; i < kIsotropicTerms.size(); ++i) own[i] = &((*row).*kIsotropicTerms[i]);
        }
        if (!seen) {
            terms = own;
            first = link->structure_id.value();
            seen = true;
            continue;
        }
        for (std::size_t i = 0; i < own.size(); ++i) {
            if (own[i]->value.get() != terms[i]->value.get() || own[i]->free.get() != terms[i]->free.get()) {
                throw std::invalid_argument("phases '" + first + "' and '" + link->structure_id.value() +
                                            "' have different size or strain; combined widths are one set for the "
                                            "experiment");
            }
        }
    }
    return terms;
}

// Adds `term` to the width `target` (`factor` times its value); the width is refined if the term was.
void fold_into(Parameter& target, const Parameter& term, double factor = 1.0) {
    if (!in_use(term)) return;
    target.value = target.value.get() + factor * term.value.get();
    target.uncertainty = crysta::Uncertainty::none();
    target.placeholder = false;
    target.epoch = detail::Epoch();
    if (term.free.get()) target.free = true;
}

// Separate to combined on `experiment` (see set_width_model): every check first, `check` on each width that
// changes included, then the change unless `apply` is false.
void fold_sample_widths(ExperimentBase& experiment, const std::function<void(const Parameter&)>& check = {},
                        bool apply = true) {
    const std::array<const Parameter*, 4> t = foldable_terms(experiment);
    const Parameter &size_g = *t[0], &strain_g = *t[1], &size_l = *t[2], &strain_l = *t[3];
    const bool gauss = in_use(size_g) || in_use(strain_g);
    const bool lorentz = in_use(size_l) || in_use(strain_l);
    PeakBase& peak = experiment.peak;
    if ((gauss || lorentz) && peak.resolution_kind == "table") {
        throw std::invalid_argument("a resolution table has no width terms to add the size and strain to");
    }
    const std::string profile = effective_peak_type(experiment);
    if (experiment.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT) {
        if (lorentz && profile == "tof_jorgensen") {
            throw std::invalid_argument("the Jorgensen profile has no Lorentzian widths to add the Lorentzian size and "
                                        "strain to");
        }
    } else {
        const CwlProfileSlots slots = cwl_profile_slots(profile);
        if ((gauss || lorentz) && slots.mixing_eta) {
            throw std::invalid_argument("a pseudo-Voigt with its own mixing combines its widths with the size and "
                                        "strain in a way one set of widths cannot give");
        }
        if (lorentz && (!slots.lorentz_xy || !peak.broad_lorentz_x || !peak.broad_lorentz_y)) {
            throw std::invalid_argument("this profile has no Lorentzian widths X and Y to add the Lorentzian size and "
                                        "strain to");
        }
        if ((gauss && peak.gauss_law != "tan_theta") || (lorentz && peak.lorentz_law != "tan_theta")) {
            throw std::invalid_argument("the 2θ width law has no terms in tan θ and 1/cos θ to add the size and "
                                        "strain to");
        }
        if (gauss && (!peak.broad_gauss_u || !peak.broad_gauss_w)) {
            throw std::invalid_argument("this profile has no Gaussian widths U and W to add the size and strain to");
        }
    }
    const std::array<Parameter, 4> terms{size_g, strain_g, size_l, strain_l};
    // Each width with the term it gains.
    std::vector<std::pair<Parameter*, const Parameter*>> steps;
    if (experiment.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT) {
        // sigma^2 gains size_g d^4 + strain_g d^2, the Lorentzian FWHM size_l d^2 + strain_l d.
        steps = {{&peak.broad_gauss_sigma_2, &terms[0]},
                 {&peak.broad_gauss_sigma_1, &terms[1]},
                 {&peak.broad_lorentz_gamma_2, &terms[2]},
                 {&peak.broad_lorentz_gamma_1, &terms[3]}};
    } else {
        // H_G^2 gains size_g / cos^2 + strain_g tan^2 = (size_g + strain_g) tan^2 + size_g, and H_L gains
        // size_l / cos + strain_l tan.
        if (gauss) {
            steps.insert(steps.end(), {{&*peak.broad_gauss_u, &terms[0]},
                                       {&*peak.broad_gauss_u, &terms[1]},
                                       {&*peak.broad_gauss_w, &terms[0]}});
        }
        if (lorentz) steps.insert(steps.end(), {{&*peak.broad_lorentz_y, &terms[2]}, {&*peak.broad_lorentz_x, &terms[3]}});
    }
    if (check) {
        for (const auto& [target, term] : steps) {
            if (in_use(*term)) check(*target);
        }
    }
    if (!apply) return;
    for (const auto& [target, term] : steps) fold_into(*target, *term);
    experiment.sample_broadening.assign({});
    experiment.microstructure_shape.assign({});
    experiment.size_coefficients.assign({});
    experiment.strain_coefficients.assign({});
}

}  // namespace

std::string width_model(const ExperimentBase& experiment) {
    const bool row =
        std::ranges::any_of(experiment.sample_broadening, [](const auto& phase) { return row_written(*phase); });
    return std::string(
        crysta::microstructure::width_model(row, experiment.peak.width_model, !experiment.instrument_file_name.empty()));
}

void set_width_model(ExperimentBase& experiment, const std::string& model) {
    if (model != "combined" && model != "separate") {
        throw std::invalid_argument("width model '" + model + "' is not combined or separate");
    }
    if (model == "combined" && width_model(experiment) == "separate") {
        // In a project the change is first made on a copy: a size or strain term a constraint or a Shared group
        // uses would leave the project unable to calculate or fit.
        if (Project* project = host_of(experiment); project != nullptr) {
            // A relation sets the value of a width it names, or carries it to others: the size and strain added to
            // it would be lost, or would change another experiment.
            const ActiveView view(*project);
            const auto unrelated = [&](const Parameter& width) {
                for (const auto& alias : project->aliases) {
                    if (view.resolve(alias->parameter_unique_name.value()) != &width) continue;
                    throw std::invalid_argument(
                        "the width " + (width.spec != nullptr ? width.spec->name : std::string("parameter")) +
                        " is named by the alias '" + alias->id.value() +
                        "' of a constraint or a Shared group, which would not keep the size and strain added to it");
                }
                if (parametric_shared(*project, width)) {
                    throw std::invalid_argument(
                        "the width " + (width.spec != nullptr ? width.spec->name : std::string("parameter")) +
                        " is in a Shared group, which would not keep the size and strain added to it");
                }
                if (width.dependence != Dependence::Independent) {
                    throw std::invalid_argument(
                        "the width " + (width.spec != nullptr ? width.spec->name : std::string("parameter")) +
                        " is set by a relation, so the size and strain added to it would not be kept");
                }
            };
            fold_sample_widths(experiment, unrelated, false);
            Project candidate = *project;
            for (const auto& row : candidate.experiments) {
                if (row->name.value() == experiment.name.value()) fold_sample_widths(*row);
            }
            const std::vector<std::string> added =
                added_problems(relation_and_sharing_problems(*project), relation_and_sharing_problems(candidate));
            if (!added.empty()) {
                std::string message = "the size and strain cannot be added to the widths";
                for (const std::string& problem : added) message += "; " + problem;
                throw std::invalid_argument(message);
            }
        } else {
            BraggPdExperiment copy(experiment);
            fold_sample_widths(copy);
        }
        fold_sample_widths(experiment);
    }
    experiment.peak.width_model = model;
}

void load_instrument_banks(const std::vector<InstrumentBankLoad>& loads, const InstrumentFile& file) {
    for (const InstrumentBankLoad& load : loads) {
        if (!can_load_instrument_file(*load.experiment)) {
            throw std::invalid_argument("experiment '" + load.experiment->name +
                                        "' has no instrument resolution to load a file into");
        }
    }
    // In a project the file is first loaded into a copy: a term it removes that a constraint or a Shared
    // group still uses would leave the project unable to calculate or fit, so the load is refused and nothing changes.
    Project* project = loads.empty() ? nullptr : host_of(*loads.front().experiment);
    if (project == nullptr) {
        for (const InstrumentBankLoad& load : loads) {
            BraggPdExperiment copy(*load.experiment);
            apply_instrument_file(copy, file, load.bank);
        }
    } else {
        Project candidate = *project;
        for (const InstrumentBankLoad& load : loads) {
            const auto found =
                std::find_if(candidate.experiments.begin(), candidate.experiments.end(), [&](const auto& row) {
                    return row->name.value() == load.experiment->name.value();
                });
            if (found != candidate.experiments.end()) apply_instrument_file(**found, file, load.bank);
        }
        const std::vector<std::string> added =
            added_problems(relation_and_sharing_problems(*project), relation_and_sharing_problems(candidate));
        if (!added.empty()) {
            std::string message = "loading " + file.name + " would remove a term the project's relations use";
            for (const std::string& problem : added) message += "; " + problem;
            throw std::invalid_argument(message + "; nothing was loaded");
        }
    }
    for (const InstrumentBankLoad& load : loads) apply_instrument_file(*load.experiment, file, load.bank);
}

void load_initial_instrument(ExperimentBase& experiment, const InstrumentFile& file, const std::string& bank) {
    load_instrument_banks({{&experiment, bank}}, file);
}

std::optional<double> detector_angle(const ExperimentBase& experiment) {
    if (experiment.effective_beam_mode() != BeamModeEnum::TIME_OF_FLIGHT) return std::nullopt;
    return experiment.instrument.setup_twotheta_bank.value.get();
}

std::optional<double> detector_angle(const InstrumentBank& bank) {
    const Parameter& angle = bank.experiment.instrument.setup_twotheta_bank;
    if (!bank.refusal.empty() || angle.placeholder ||
        (bank.supplied && !bank.supplied->contains("_instrument.setup_twotheta_bank"))) {
        return std::nullopt;
    }
    return detector_angle(bank.experiment);
}

std::vector<BankMatch> match_detector_banks(const std::vector<std::optional<double>>& banks,
                                            const std::vector<std::optional<double>>& sources) {
    const auto near = [](std::optional<double> a, std::optional<double> b) {
        // A little more than the tolerance, so angles exactly that far apart match whatever their last bits.
        return a && b && std::abs(*a - *b) <= detector_angle_tolerance + 1e-9;
    };
    std::vector<BankMatch> out;
    for (const auto& bank : banks) {
        BankMatch match;
        std::size_t close = 0;
        for (std::size_t k = 0; k < sources.size(); ++k) {
            if (!near(bank, sources[k])) continue;
            ++close;
            match.source = k;
        }
        const auto rivals = match.source ? std::count_if(banks.begin(), banks.end(), [&](const auto& other) {
            return near(other, sources[*match.source]);
        }) : 0;
        if (close > 1 || rivals > 1) match = {std::nullopt, true};
        out.push_back(match);
    }
    return out;
}

std::optional<std::size_t> closest_detector_bank(std::optional<double> bank,
                                                 const std::vector<std::optional<double>>& sources) {
    std::optional<std::size_t> closest;
    if (!bank) return closest;
    double best = std::numeric_limits<double>::infinity();
    for (std::size_t k = 0; k < sources.size(); ++k) {
        const std::optional<double>& source = sources[k];
        if (!source) continue;
        const double distance = std::abs(*source - *bank);
        if (distance < best) {
            best = distance;
            closest = k;
        } else if (distance == best) {
            closest.reset();
        }
    }
    return closest;
}

std::optional<SharedZero> shared_zero(const InstrumentFile& file) {
    std::map<double, SharedZero> zeros;
    for (const InstrumentBank& bank : file.banks) {
        if (!bank.refusal.empty()) continue;
        const InstrumentBase& instrument = bank.experiment.instrument;
        const bool tof = bank.experiment.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT;
        if (!tof && !instrument.calib_twotheta_offset) continue;
        const Parameter& zero = tof ? instrument.calib_d_to_tof_offset : *instrument.calib_twotheta_offset;
        const double value = zero.value.get();
        if (value == 0. || zero.placeholder) continue;
        SharedZero& shared = zeros[value];
        shared.value = value;
        shared.banks.push_back(bank.name);
        shared.taken = shared.taken || !bank.profile.kept.contains(zero.spec->edi_names[0]);
    }
    std::optional<SharedZero> most;
    for (auto& [value, shared] : zeros) {
        if (shared.banks.size() > 1 && (!most || shared.banks.size() > most->banks.size())) most = std::move(shared);
    }
    return most;
}

void write_instrument_file(const ExperimentBase& experiment, const std::string& path, const std::string& format) {
    for (const InstrumentFormat& candidate : instrument_formats()) {
        if (candidate.key != format) continue;
        if (!candidate.write) throw IoError(candidate.program + " instrument files are read, not written; save as .irf, .instprm or .edi");
        check_instrument_readable(experiment, path);
        candidate.write(standalone_calibration(experiment, candidate.key == "edi"), path);
        return;
    }
    throw IoError("no instrument file format '" + format + "'");
}

std::vector<OptionalParameter*> instrument_corrections(ExperimentBase& experiment) {
    return {&experiment.peak.correction_rise_alpha_0, &experiment.peak.correction_rise_alpha_1, &experiment.peak.correction_decay_beta_0, &experiment.peak.correction_decay_beta_1, &experiment.peak.correction_broad_gauss_sigma_0, &experiment.peak.correction_broad_gauss_sigma_1, &experiment.peak.correction_broad_gauss_sigma_2, &experiment.peak.correction_broad_lorentz_gamma_0, &experiment.peak.correction_broad_lorentz_gamma_1, &experiment.peak.correction_broad_lorentz_gamma_2, &experiment.peak.correction_broad_gauss_u, &experiment.peak.correction_broad_gauss_v, &experiment.peak.correction_broad_gauss_w, &experiment.peak.correction_broad_lorentz_x, &experiment.peak.correction_broad_lorentz_y, &experiment.peak.correction_rise_time_epithermal_0, &experiment.peak.correction_decay_time_epithermal_0, &experiment.peak.correction_rise_time_epithermal_1, &experiment.peak.correction_decay_time_epithermal_1, &experiment.peak.correction_rise_time_thermal_0, &experiment.peak.correction_decay_time_thermal_0, &experiment.peak.correction_rise_time_thermal_1, &experiment.peak.correction_decay_time_thermal_1,
            &experiment.instrument.correction_calib_d_to_tof_linear, &experiment.instrument.correction_calib_d_to_tof_quadratic, &experiment.instrument.correction_calib_d_to_tof_thermal_offset, &experiment.instrument.correction_calib_d_to_tof_thermal_linear, &experiment.instrument.correction_calib_d_to_tof_thermal_reciprocal, &experiment.instrument.correction_calib_crossover_position, &experiment.instrument.correction_calib_crossover_width};
}

std::vector<InstrumentTerm> instrument_terms(ExperimentBase& experiment) {
    std::vector<InstrumentTerm> out;
    for (Parameter* parameter : instrument_parameters(experiment)) {
        out.push_back({tag_of(*parameter), parameter->value.get()});
    }
    return out;
}

}  // namespace edi
