// SPDX-License-Identifier: BSD-3-Clause
// edi project I/O. A small STAR/CIF reader + `.edi` writer shaped after diffraction-lib's io module:
// `_category.item` scalar tags, `loop_` tables, line-segment background, joint-fit analysis.
// Self-contained (no gemmi/engine dependency) so parity with crysta's loader is proven by compared
// values, never shared code. Every failure is an `edi::IoError` and no partial model is returned.
// (ADR-0016) is the one exception: the identity-column table, the representable-id domain and the
// entity-path rule are crysta's, reached through the adapter — one decision for both products rather
// than a parity to prove.

#include "edi/ascii_text.hpp"
#include "edi/io.hpp"
#include "edi/structure_scene.hpp"
#include "edi/calculation.hpp"
#include "edi/data_load.hpp"
#include "edi/instrument_file.hpp"

#include "edi/project_import.hpp"
#include "fit_policy.hpp"
#include "utc_time.hpp"
#include <type_traits>
#include "edi/project_archive.hpp"
#include "edi/history.hpp"
#include "edi/project_files.hpp"
#include "edi/background_estimate.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/categories.hpp"
#include "edi/sharing.hpp"
#include "edi/display.hpp"
#include "edi/fit_sequence.hpp"
#include "edi/fittability.hpp"
#include "edi/validation.hpp"

#include "edi/parameter_spec.hpp"
#include "edi/edits.hpp"
#include "edi/scan.hpp"
#include "edi/online_link.hpp"
#include "edi/selectors.hpp"
#include "edi/su_text.hpp"
#include "edi/symmetry.hpp"
#include "edi/worker.hpp"
#include "assistant_project_io.hpp"
#include "identity_bridge.hpp"  // Crysta's identity rules, via the adapter
#include "import_symmetry.hpp"
#include "joined_text.hpp"
#include "number_token.hpp"
#include "whole_file.hpp"

#include <algorithm>
#include <stdexcept>
#include <array>
#include <cctype>
#include <string_view>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <format>
#include <functional>
#include <fstream>
#include <iterator>
#include <iostream>
#include <limits>
#include <locale>
#include <map>
#include <optional>
#include <random>
#include <regex>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>
#include <iomanip>
#if defined(_WIN32)
#include <direct.h>
#else
#include <unistd.h>
#endif

#include "cif_lexer.hpp"

namespace fs = std::filesystem;

namespace edi {

namespace {

// The innermost open DeferInstrumentCheck on this thread.
thread_local detail::DeferInstrumentCheck* instrument_check_deferred = nullptr;

// While experiments are read, the terms a file left out and the instrument file record filled in and the uncertainties
// that were changed, one message each, for the reader to report.
thread_local std::vector<std::string>* listed_term_messages = nullptr;
// Collects those messages for one read and puts the previous collector back however the read ends.
class ListedTermMessages {
   public:
    explicit ListedTermMessages(std::vector<std::string>& into) : previous_(listed_term_messages) {
        listed_term_messages = &into;
    }
    ListedTermMessages(const ListedTermMessages&) = delete;
    ListedTermMessages& operator=(const ListedTermMessages&) = delete;
    ~ListedTermMessages() { listed_term_messages = previous_; }

   private:
    std::vector<std::string>* previous_;
};

// "'a', 'b' or 'c'", for a refusal naming the tokens a field admits.
std::string spelled_tokens(const std::vector<std::string>& tokens) {
    std::string spelled;
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        spelled += i == 0 ? "" : (i + 1 == tokens.size() ? " or " : ", ");
        spelled += "'" + tokens[i] + "'";
    }
    return spelled;
}

// ---- STAR/CIF parsing -----------------------------------------------------------------------------

// What an item or a cell is given as. Only an unquoted `?` or `.` is a mark; a quoted one is text (ADR-0016).
enum class Mark : std::uint8_t { None, Unknown, NotApplicable };

// The mark a text would be if it stood without quotes.
Mark mark_in(const std::string& text) {
    if (text.size() != 1) return Mark::None;
    return text[0] == '?' ? Mark::Unknown : text[0] == '.' ? Mark::NotApplicable : Mark::None;
}

// A quoted mark is a text, so it refuses where a number, a named value or an operation belongs.
void refuse_quoted_mark(const std::string& text, Mark mark, const std::string& tag, const std::string& where) {
    if (mark != Mark::None || mark_in(text) == Mark::None) return;
    fail_schema(where, "quoted-mark",
                tag + " is given as the text '" + text + "' in quotes, which is no value of it; without the quotes it means " +
                    (mark_in(text) == Mark::Unknown ? "that the value is unknown" : "that there is no value"));
}

// Whether an item that takes a number, a named value or an operation is given one, and not a mark.
bool gives_value(const std::string& text, Mark mark, const std::string& tag, const std::string& where) {
    refuse_quoted_mark(text, mark, tag, where);
    return mark == Mark::None;
}

// ADR-0016: the constructor is the one way a loop exists — parsed, translated from CIF or
// synthesised — and it checks every identity column the loop carries against crysta's one table
// (identity_bridge.hpp): each cell, decoded ONCE by the tokenizer, must be representable, and no
// two may be equal. `tags` and `rows` are immutable afterwards.
struct Loop {
    const std::vector<std::string> tags;
    const std::vector<std::vector<std::string>> rows;
    // The (row, column) cells given as a bare `?` or `.`, which a decoded cell cannot tell from a quoted one.
    std::set<std::pair<std::size_t, std::size_t>> bare_markers;
    // The cells given as a quoted empty text, with their quote: supplied, unlike an absent cell, as crysta keeps them.
    std::map<std::pair<std::size_t, std::size_t>, char> quoted_empty;
    Loop(std::vector<std::string> tags_in, std::vector<std::vector<std::string>> rows_in,
         const std::string& where)
        : tags(std::move(tags_in)), rows(std::move(rows_in)) {
        for (std::size_t column = 0; column < tags.size(); ++column) {
            const char* category = detail::identity_category(tags[column]);
            if (category == nullptr) {
                continue;
            }
            const std::string context = "the " + tags[column] + " column";
            std::vector<std::string> ids;
            ids.reserve(rows.size());
            for (const std::vector<std::string>& row : rows) {
                if (column >= row.size()) {
                    continue;  // a ragged row is the parser's refusal
                }
                try {
                    detail::require_representable_id(row[column], category, context);
                } catch (const std::invalid_argument& error) {
                    fail_syntax(where, "unrepresentable-id", error.what());
                }
                ids.push_back(row[column]);
            }
            try {
                require_unique_ids(ids, category, context);
            } catch (const std::invalid_argument& error) {
                fail_domain(where, "duplicate-id", error.what());
            }
        }
    }
    // Column index of `tag`, or -1 if the loop does not declare it.
    int column(const std::string& tag) const {
        for (std::size_t index = 0; index < tags.size(); ++index) {
            if (tags[index] == tag) {
                return static_cast<int>(index);
            }
        }
        return -1;
    }
    // The mark a cell of one of `rows` is given as; none where the loop has no such column. A copy of a row refuses: its
    // marks are not known.
    Mark mark(const std::vector<std::string>& row, int column) const {
        if (column < 0) return Mark::None;
        const auto at = static_cast<std::size_t>(column);
        const bool own = !std::less<>{}(&row, rows.data()) && std::less<>{}(&row, rows.data() + rows.size());
        if (!own) throw std::logic_error("a mark was asked of a row that is not the loop's own");
        return bare_markers.contains({static_cast<std::size_t>(&row - rows.data()), at}) ? mark_in(row[at]) : Mark::None;
    }
};

struct Block {
    std::string name;
    std::string text;  // the text the block was read from when it names `_iso_*`: its tokens as written
    std::vector<std::pair<std::string, std::string>> items;  // ordered `_tag value`
    std::vector<Loop> loops;
    std::set<std::string> bare_markers;  // the items given as a bare `?` or `.`
    std::map<std::string, char> quoted_empty;  // the items given as a quoted empty text, with their quote
    bool from_cif = false;  // converted from a CIF being imported, not read from saved edi text

    const std::string* find(const std::string& tag) const {
        for (const auto& item : items) {
            if (item.first == tag) {
                return &item.second;
            }
        }
        return nullptr;
    }
    // The mark an item is given as.
    Mark mark(const std::string& tag) const {
        const std::string* value = find(tag);
        return value != nullptr && bare_markers.contains(tag) ? mark_in(*value) : Mark::None;
    }
    const std::string& require(const std::string& tag, const std::string& where) const {
        const std::string* value = find(tag);
        if (value == nullptr) {
            fail_schema(where, "missing-required-tag", "missing required tag " + tag);
        }
        return *value;
    }
    // The first loop declaring `tag`, or nullptr.
    const Loop* loop_with(const std::string& tag) const {
        for (const auto& loop : loops) {
            if (loop.column(tag) >= 0) {
                return &loop;
            }
        }
        return nullptr;
    }
    // The rows of a category, by the column its reader finds them by (`_constraint.expression`): its loop or, as CIF
    // allows, the one row its plain items give; null without either. Items that are not one whole row refuse, so none
    // is left unread: beside a loop of their category, without that column, or one item with two values. A loop of the
    // category without that column refuses too, but in a `record`, which a calculation, a fit or a report writes: an
    // older layout of one is passed over.
    std::shared_ptr<const Loop> rows_with(const std::string& tag, const std::string& where, bool record = false) const {
        const std::string category = category_of(tag);
        if (!record) refuse_loop_without(tag, where);
        std::vector<std::string> tags;
        std::vector<std::string> row;
        for (const auto& [item, value] : items) {
            if (!item.starts_with(category)) continue;
            const auto given = std::ranges::find(tags, item);
            if (given == tags.end()) {
                tags.push_back(item);
                row.push_back(value);
            } else if (row[static_cast<std::size_t>(given - tags.begin())] != value) {
                fail_syntax(where, "row-given-twice", item + " is given twice; more than one row needs a loop");
            }
        }
        if (tags.empty()) return {std::shared_ptr<const Loop>(), loop_with(tag)};
        if (std::ranges::any_of(loops, [&category](const Loop& loop) {
                return std::ranges::any_of(loop.tags, [&category](const std::string& column) { return column.starts_with(category); });
            })) {
            fail_syntax(where, "items-beside-loop", tags.front() + " is an item beside a loop of its category");
        }
        if (std::ranges::find(tags, tag) == tags.end()) {
            fail_schema(where, "missing-required-tag", tags.front() + " is given without " + tag);
        }
        auto loop = std::make_shared<Loop>(tags, std::vector<std::vector<std::string>>{row}, where);
        for (std::size_t column = 0; column < tags.size(); ++column) {
            if (bare_markers.contains(tags[column])) loop->bare_markers.emplace(0, column);
            if (const auto quote = quoted_empty.find(tags[column]); quote != quoted_empty.end()) {
                loop->quoted_empty.emplace(std::pair{std::size_t{0}, column}, quote->second);
            }
        }
        return loop;
    }
    // Refuses a loop of `tag`'s category without the column `tag`, by which its reader finds the rows.
    void refuse_loop_without(const std::string& tag, const std::string& where) const {
        const std::string category = category_of(tag);
        for (const Loop& loop : loops) {
            const auto given = std::ranges::find_if(
                loop.tags, [&category](const std::string& column) { return column.starts_with(category); });
            if (given != loop.tags.end() && loop.column(tag) < 0) {
                fail_schema(where, "missing-required-tag",
                            "gives a loop with " + *given + " but without " + tag + ", which each of its rows needs");
            }
        }
    }
    // Refuses the items of a category that is read from its loop alone, by one of its names.
    void refuse_items(const std::string& tag, const std::string& where) const {
        const std::string category = category_of(tag);
        for (const auto& item : items) {
            if (item.first.starts_with(category)) {
                fail_schema(where, "scalar-item-of-loop", item.first + " is a loop column, not a scalar item");
            }
        }
    }
    // How the names of a category begin: `_constraint.`, and `_irrep_` for a name without a dot.
    static std::string category_of(const std::string& tag) {
        const std::size_t dot = tag.find('.');
        return tag.substr(0, (dot == std::string::npos ? tag.rfind('_') : dot) + 1);
    }
    // A tensor loop, found by any of its columns (`is_tensor`), without its id column, or a second one, refuses rather
    // than being left unread.
    template <typename IsTensor>
    void check_tensor_loop(const IsTensor& is_tensor, const std::string& id_tag, const std::string& where) const {
        bool found = false;
        for (const auto& loop : loops) {
            if (!std::any_of(loop.tags.begin(), loop.tags.end(), is_tensor)) {
                continue;
            }
            if (found) {
                fail_schema(where, "duplicate-loop", "a second _atom_site_aniso loop; the tensors are one loop");
            }
            if (loop.column(id_tag) < 0) {
                fail_schema(where, "missing-required-tag", "the _atom_site_aniso loop has no " + id_tag + " column");
            }
            found = true;
        }
    }
};

// What a non-regular-file entry at the record's name IS, for the refusal message — a
// directory, a symlink that does not resolve, a FIFO, a socket and a device are one class
// (present in the namespace, not a readable regular file), and each names itself.
std::string describe_non_regular_entry(const fs::file_status& followed,
                                       const fs::file_status& link) {
    switch (followed.type()) {
        case fs::file_type::directory:
            return "a directory";
        case fs::file_type::fifo:
            return "a FIFO";
        case fs::file_type::socket:
            return "a socket";
        case fs::file_type::block:
            return "a block device";
        case fs::file_type::character:
            return "a character device";
        case fs::file_type::not_found:
            return fs::is_symlink(link) ? "a symlink that does not resolve"
                                        : "an entry that vanished mid-examination";
        default:
            return "not a regular file";
    }
}

// RFC 3629 UTF-8 validation, exactly as strict as CPython's decoder (truncated sequences,
// bare continuation bytes, overlongs, surrogates and values past U+10FFFF all refuse) — a
// weaker check would let a crafted byte sequence through to leak the same far-from-cause
// RuntimeError this boundary exists to stop. Returns the offset of the first invalid byte,
// or nullopt for valid text.
std::optional<std::size_t> first_invalid_utf8_offset(const std::string& text) {
    const auto* bytes = reinterpret_cast<const unsigned char*>(text.data());
    const std::size_t size = text.size();
    std::size_t index = 0;
    while (index < size) {
        const unsigned char lead = bytes[index];
        std::size_t continuations = 0;
        unsigned char first_low = 0x80;
        unsigned char first_high = 0xBF;
        if (lead < 0x80) {
            ++index;
            continue;
        } else if (lead >= 0xC2 && lead <= 0xDF) {
            continuations = 1;
        } else if (lead == 0xE0) {
            continuations = 2;
            first_low = 0xA0;
        } else if ((lead >= 0xE1 && lead <= 0xEC) || (lead >= 0xEE && lead <= 0xEF)) {
            continuations = 2;
        } else if (lead == 0xED) {
            continuations = 2;
            first_high = 0x9F;  // no surrogates
        } else if (lead == 0xF0) {
            continuations = 3;
            first_low = 0x90;
        } else if (lead >= 0xF1 && lead <= 0xF3) {
            continuations = 3;
        } else if (lead == 0xF4) {
            continuations = 3;
            first_high = 0x8F;  // no values past U+10FFFF
        } else {
            return index;  // 0x80..0xC1 (bare continuation / overlong lead), 0xF5..0xFF
        }
        for (std::size_t k = 1; k <= continuations; ++k) {
            if (index + k >= size) {
                return index;  // truncated sequence
            }
            const unsigned char byte = bytes[index + k];
            const unsigned char low = (k == 1) ? first_low : 0x80;
            const unsigned char high = (k == 1) ? first_high : 0xBF;
            if (byte < low || byte > high) {
                return index;
            }
        }
        index += continuations + 1;
    }
    return std::nullopt;
}

std::string read_file(const std::string& path) {
    std::optional<std::string> bytes = detail::whole_file(path);
    if (!bytes) throw IoError("cannot open " + path);
    return std::move(*bytes);
}

bool is_space(char character) {
    return character == ' ' || character == '\t' || character == '\n' || character == '\r';
}

constexpr std::string_view kCif2Heading = "#\\#CIF_2.0";

// "CIF line N: " for the line holding text[index], so a refusal says where the file went wrong.
std::string cif_line_prefix(const std::string& text, std::size_t index) {
    const auto end = text.begin() + static_cast<std::ptrdiff_t>(std::min(index, text.size()));
    return "CIF line " + std::to_string(1 + std::count(text.begin(), end, '\n')) + ": ";
}

}  // namespace

namespace cif_lexer {
namespace {

// Whether a bare word is one of CIF's reserved words (any case), which is never a value.
bool reserved_word(std::string_view word) {
    std::string lowered;
    for (char c : word) lowered += ascii_lower(c);
    return lowered.starts_with("data_") || lowered.starts_with("save_") || lowered == "loop_" || lowered == "global_" ||
           lowered == "stop_";
}

// A CIF2 compound value, a list `[a b [c d]]` or a table `{"k":v "l":[1 2]}`, read by the CIF2 grammar from its
// opening bracket to its matching close as one token. Inside, values are separated by white space (line ends and
// comments included) and each is a bare value, a quoted or triple-quoted string, a text field, or a nested compound;
// a table's entry is a quoted key, a colon and a value. A bare value cannot start with a quote and may hold one
// after its first character (`O'Brien`). Each bracket closes with its partner, and anything else (a missing colon,
// key or value, values run together) is refused, as is a compound in a CIF 1.1 file, where `[` cannot open a value.
// The token keeps the compound's text; edi reads the categories that carry compounds as unmodelled.
class Compound {
public:
    Compound(const std::string& text, std::size_t& index, const std::string& where, bool strict)
        : text_(text), index_(index), where_(where), strict_(strict) {}

    void value() {
        const char character = text_[index_];
        if (character == '[') return compound(']');
        if (character == '{') return compound('}');
        if (character == ';' && line_start()) return text_field();
        if (character == '\'' || character == '"') return quoted();
        if (character == ']' || character == '}') fail("mismatched-bracket", "'" + std::string(1, character) + "' closes nothing");
        const std::size_t begin = index_;
        while (index_ < text_.size() && !is_space(text_[index_]) && !is_bracket(text_[index_])) ++index_;
        if (index_ == begin) fail("unterminated-list", "a compound value does not close");
        // A bare value is no name, frame reference or reserved word (CIF 2.0, Table 1).
        const std::string_view word(text_.data() + begin, index_ - begin);
        if (strict_ && (word.front() == '_' || word.front() == '$' || reserved_word(word))) {
            fail("bare-value", "'" + std::string(word) + "' is not a value: a bare value cannot be a name or a reserved word");
        }
    }

private:
    static bool is_bracket(char character) {
        return character == '[' || character == ']' || character == '{' || character == '}';
    }
    bool line_start() const { return text_[index_ - 1] == '\n' || text_[index_ - 1] == '\r'; }
    [[noreturn]] void fail(const char* code, const std::string& what) const {
        fail_syntax(where_, code, cif_line_prefix(text_, index_) + what);
    }
    // White space and comments between values; whether there was any.
    bool space() {
        bool any = false;
        while (index_ < text_.size()) {
            const char character = text_[index_];
            if (is_space(character)) {
                ++index_;
                any = true;
            } else if (character == '#' && (any || text_[index_ - 1] == '[' || text_[index_ - 1] == '{')) {
                while (index_ < text_.size() && text_[index_] != '\n' && text_[index_] != '\r') ++index_;
                any = true;
            } else {
                break;
            }
        }
        return any;
    }
    void compound(char close) {
        const bool table = close == '}';
        ++index_;
        for (bool first = true;; first = false) {
            const bool spaced = space();
            if (index_ >= text_.size()) fail("unterminated-list", std::string("a ") + (table ? "table" : "list") + " does not close");
            const char character = text_[index_];
            if (character == close) {
                ++index_;
                return;
            }
            if (character == ']' || character == '}') {
                fail("mismatched-bracket", "'" + std::string(1, character) + "' closes a " + (table ? "table" : "list") +
                                               " it does not match");
            }
            if (!first && !spaced) fail("values-run-together", "two values of a compound run together");
            if (table) {
                if (character != '\'' && character != '"') fail("table-key", "a table entry needs a quoted key");
                quoted();
                if (index_ >= text_.size() || text_[index_] != ':') fail("table-key", "a table key needs a colon after it");
                ++index_;
                space();
                if (index_ >= text_.size() || text_[index_] == '}' || text_[index_] == ']') {
                    fail("table-value", "a table entry has no value");
                }
            }
            value();
        }
    }
    // A CIF2 quoted string ends at its own delimiter on the same line; a triple-quoted one at its own three.
    void quoted() {
        const char quote = text_[index_];
        const std::string triple(3, quote);
        if (text_.compare(index_, 3, triple) == 0) {
            const std::size_t close = text_.find(triple, index_ + 3);
            if (close == std::string::npos) fail("unterminated-string", "unterminated quoted string");
            index_ = close + 3;
            return;
        }
        std::size_t close = index_ + 1;
        while (close < text_.size() && text_[close] != quote && text_[close] != '\n' && text_[close] != '\r') ++close;
        if (close >= text_.size() || text_[close] != quote) fail("unterminated-string", "unterminated quoted string");
        index_ = close + 1;
    }
    void text_field() {
        std::size_t close = index_ + 1;
        while (close < text_.size() &&
               !((text_[close] == '\n' || text_[close] == '\r') && close + 1 < text_.size() && text_[close + 1] == ';')) {
            ++close;
        }
        if (close >= text_.size()) fail("unterminated-text-field", "unterminated ; text field");
        index_ = close + 2;
    }

    const std::string& text_;
    std::size_t& index_;
    const std::string& where_;
    const bool strict_;
};

Token list_token(const std::string& text, std::size_t& index, bool cif2, const std::string& where, bool strict) {
    if (!cif2) {
        fail_syntax(where, "list-without-cif2-heading",
                    "a value opening with [ is a CIF2 list, which needs the CIF 2.0 heading #\\#CIF_2.0 on the "
                    "file's first line");
    }
    const std::size_t begin = index;
    Compound(text, index, where, strict).value();
    if (index < text.size() && !is_space(text[index])) {
        fail_syntax(where, "list-runs-into-value",
                    "a list value runs into '" + text.substr(index, 20) + "' after its closing bracket");
    }
    return {text.substr(begin, index - begin), false, begin, index, true};
}
}  // namespace

std::size_t utf8_bom_size(std::string_view text) noexcept {
    constexpr char bom[] = {'\xEF', '\xBB', '\xBF'};
    return text.starts_with(std::string_view(bom, sizeof bom)) ? sizeof bom : 0;
}

std::size_t cif2_heading_end(const std::string& text) {
    // An optional UTF-8 byte-order mark may come before the heading (the CIF2 grammar).
    const std::size_t at = utf8_bom_size(text);
    if (text.compare(at, 10, "#\\#CIF_2.0") != 0) return std::string::npos;
    std::size_t end = at + 10;
    if (end < text.size() && !is_space(text[end])) return std::string::npos;
    while (end < text.size() && text[end] != '\n' && text[end] != '\r') ++end;
    if (end < text.size() && text[end] == '\r' && end + 1 < text.size() && text[end + 1] == '\n') ++end;
    return end < text.size() ? end + 1 : end;
}

std::vector<Token> tokenize(const std::string& text, const std::string& where, bool strict) {
    std::vector<Token> tokens;
    // A UTF-8 byte-order mark is no token.
    const std::size_t bom_size = utf8_bom_size(text);
    std::size_t index = bom_size;
    const std::size_t size = text.size();
    const bool cif2 = cif2_heading_end(text) != std::string::npos;
    while (index < size) {
        const char character = text[index];
        // A `;` in the first column of a line opens a CIF multi-line text field; its value runs to
        // the next line that begins with `;`. Consumed as a single token so published-CIF prose
        // (author lists, section titles with `~2~`/`^-^` markup) never leaks as stray tokens.
        // A line ends in LF, CRLF or a lone CR (old Mac files, as MAUD's database writes them), as CIF 1.1 allows.
        if (character == ';' && (index == bom_size || text[index - 1] == '\n' || text[index - 1] == '\r')) {
            const std::size_t opened = index;
            ++index;  // opening ';'
            std::string token;
            bool closed = false;
            while (index < size) {
                // CRLF is one physical line ending inside a CIF text field.
                if (text[index] == '\r' && index + 1 < size && text[index + 1] == '\n') {
                    ++index;
                }
                if ((text[index] == '\n' || text[index] == '\r') && index + 1 < size && text[index + 1] == ';') {
                    index += 2;  // closing newline + ';'
                    closed = true;
                    break;
                }
                token += text[index++];
            }
            if (!closed) {
                fail_syntax(where, "unterminated-text-field",
                            cif_line_prefix(text, opened) + "unterminated ; text field");
            }
            // White space separates the closing `;` from what follows (CIF 1.1 and 2.0).
            if (strict && index < size && !is_space(text[index])) {
                fail_syntax(where, "values-run-together",
                            cif_line_prefix(text, index) + "a value runs into the end of its text field");
            }
            tokens.push_back({token, true, opened, index});
            continue;
        }
        if (is_space(character)) {
            ++index;
            continue;
        }
        if (character == '#') {  // comment to end of line
            while (index < size && text[index] != '\n' && text[index] != '\r') {
                ++index;
            }
            continue;
        }
        // A CIF2 triple-quoted string runs to the same three quotes, line ends and lone quotes included.
        if (cif2 && (character == '\'' || character == '"') && text.compare(index, 3, std::string(3, character)) == 0) {
            const std::string triple(3, character);
            const std::size_t opened = index;
            const std::size_t close = text.find(triple, index + 3);
            if (close == std::string::npos) {
                fail_syntax(where, "unterminated-string", cif_line_prefix(text, opened) + "unterminated quoted string");
            }
            index = close + 3;
            if (strict && index < size && !is_space(text[index])) {
                fail_syntax(where, "values-run-together", cif_line_prefix(text, index) + "a value runs into its quoted string");
            }
            tokens.push_back({text.substr(opened + 3, close - opened - 3), true, opened, index});
            continue;
        }
        // A CIF2 quoted string ends at its own delimiter on its line, and white space follows it (CIF 2.0, §3.5).
        if (strict && cif2 && (character == '\'' || character == '"')) {
            const std::size_t opened = index;
            std::size_t close = index + 1;
            while (close < size && text[close] != character && text[close] != '\n' && text[close] != '\r') ++close;
            if (close >= size || text[close] != character) {
                fail_syntax(where, "unterminated-string", cif_line_prefix(text, opened) + "unterminated quoted string");
            }
            index = close + 1;
            if (index < size && !is_space(text[index])) {
                fail_syntax(where, "values-run-together", cif_line_prefix(text, index) + "a value runs into its quoted string");
            }
            tokens.push_back({text.substr(opened + 1, close - opened - 1), true, opened, index});
            continue;
        }
        if (character == '\'' || character == '"') {  // quoted string
            const char quote = character;
            const std::size_t opened = index;
            ++index;
            std::string token;
            bool closed = false;
            while (index < size) {
                if (text[index] == quote &&
                    (index + 1 >= size || is_space(text[index + 1]))) {
                    ++index;
                    closed = true;
                    break;
                }
                token += text[index++];
            }
            if (!closed) {
                fail_syntax(where, "unterminated-string", cif_line_prefix(text, opened) + "unterminated quoted string");
            }
            tokens.push_back({token, true, opened, index});
            continue;
        }
        if (character == '[' || (cif2 && character == '{')) {
            tokens.push_back(list_token(text, index, cif2, where, strict));
            continue;
        }
        std::string token;  // bare token
        const std::size_t opened = index;
        while (index < size && !is_space(text[index])) {
            token += text[index++];
        }
        // In CIF2 a bare value holds no bracket and is no frame reference (CIF 2.0, Table 1); a name or a block or
        // frame code may hold brackets.
        if (strict && cif2 && token.front() != '_' && !reserved_word(token) &&
            (token.front() == '$' || token.find_first_of("[]{}") != std::string::npos)) {
            fail_syntax(where, "bare-value",
                        cif_line_prefix(text, opened) + "'" + token + "' is not a value: a CIF2 bare value holds no bracket and is no frame reference");
        }
        tokens.push_back({token, false, opened, index});
    }
    return tokens;
}

}  // namespace cif_lexer

namespace {
using cif_lexer::Token;
using cif_lexer::tokenize;

// CIF's reserved words are case-insensitive: `DATA_x` and `LOOP_` are `data_x` and `loop_`.
bool starts_with_word(const std::string& text, std::string_view word) {
    if (text.size() < word.size()) return false;
    for (std::size_t i = 0; i < word.size(); ++i) {
        if (ascii_lower(text[i]) != word[i]) return false;
    }
    return true;
}

bool is_loop_word(const Token& token) { return !token.quoted && token.text.size() == 5 && starts_with_word(token.text, "loop_"); }
bool is_data_word(const Token& token) { return !token.quoted && starts_with_word(token.text, "data_"); }

bool is_control(const Token& token) {
    if (token.quoted) {
        return false;  // A delimited token is always a value
    }
    const std::string& text = token.text;
    return is_loop_word(token) || (!text.empty() && text[0] == '_') || is_data_word(token);
}

// An unquoted `?` (unknown) or `.` (inapplicable): no value, unlike the quoted literal character. The kind comes
// from crysta's one token decoder, so both products tell a marker from a literal the same way.
bool is_bare_marker(const Token& token) {
    if (token.quoted || token.text.size() != 1) {
        return false;
    }
    try {
        return detail::is_kept_marker(token.text);
    } catch (const std::invalid_argument&) {
        return false;  // a lone character that is no token on its own, such as `_`
    }
}

bool is_tag(const Token& token) {
    return !token.quoted && !token.text.empty() && token.text[0] == '_';
}

bool keeps_structure_declaration(const std::string& tag) {
    std::string prefix = tag.substr(0, 5);
    prefix = ascii_lower(std::move(prefix));
    return prefix == "_iso_" || tag == detail::kModeReferenceKey;
}

// Parse a file's single `data_` block. A second `data_` header ends the parse (these files are one
// block each). Any dangling tag/row (truncation) fails closed. `require_data` is relaxed for the
// analysis section, which is a headerless STAR body (no `data_` line). An older spelling of a name
// is read as the current one, and with `every_name` (a structure or experiment block) any name crysta's
// dictionary lists, `.edi` or CIF, in either notation, as crysta reads it. Two spellings of one item are
// refused, naming both; with `every_name` so is one name repeated with another value, or a repeated
// loop column. Other files keep their own precedence for a repeated line, and a repeated schema line
// reads as before.
Block parse_block(const std::string& text, const std::string& where, bool require_data = true,
                  bool every_name = false) {
    const std::vector<Token> tokens = tokenize(text, where);
    Block block;
    int version = 0;
    for (std::size_t n = 0; n + 1 < tokens.size(); ++n) {
        if (is_tag(tokens[n]) && tokens[n].text == "_edi.schema_version" && !is_control(tokens[n + 1])) {
            version = detail::experiment_schema_version(tokens[n + 1].text);
            break;
        }
    }
    // The spelling each item was first given in, and a single item's value, by its lowercase current name.
    std::map<std::string, std::pair<std::string, std::optional<std::string>>> given;
    const auto current = [&where, &given, every_name, version](const std::string& tag, const std::optional<std::string>& value) {
        auto [name, retired] = detail::project_item_spelling(tag, version, every_name);
        if (retired) {
            fail_schema(where, "legacy-item-outside-version",
                        tag + " is not a name in experiment schema " + std::to_string(version));
        }
        std::string key = name;
        key = ascii_lower(std::move(key));
        const auto [first, added] = given.emplace(std::move(key), std::pair{tag, value});
        const bool other_value = !value.has_value() || first->second.second != value;
        if (!added && first->first != "_edi.schema_version" && (first->second.first != tag || (every_name && other_value))) {
            fail_syntax(where, "both-spellings", "a block carries both " + first->second.first + " and " + tag + ", one item");
        }
        return name;
    };
    const auto current_value = [version](const std::string& tag, const std::string& value) {
        return detail::project_item_value(tag, value, version);
    };
    bool have_data = false;
    std::size_t index = 0;
    const std::size_t size = tokens.size();
    while (index < size) {
        const Token& token = tokens[index];
        if (is_data_word(token)) {
            // A structure/experiment file is exactly one data_ block; the analysis body has none. A
            // second (or, for the headerless analysis, any) data_ header is unexpected — fail closed
            // rather than silently dropping the trailing block.
            if (have_data || !require_data) {
                fail_syntax(where, "unexpected-data-block",
                            "unexpected data_ block '" + token.text + "'");
            }
            block.name = token.text.substr(5);
            have_data = true;
            ++index;
        } else if (is_loop_word(token)) {
            ++index;
            std::vector<std::string> tags;
            std::vector<std::vector<std::string>> rows;
            while (index < size && is_tag(tokens[index])) {
                tags.push_back(current(tokens[index].text, std::nullopt));
                ++index;
            }
            if (tags.empty()) {
                fail_syntax(where, "loop-without-tags", "loop_ with no header tags");
            }
            const std::size_t columns = tags.size();
            std::set<std::pair<std::size_t, std::size_t>> bare;
            std::map<std::pair<std::size_t, std::size_t>, char> quoted_empty;
            while (index < size && !is_control(tokens[index])) {
                std::vector<std::string> row;
                for (std::size_t column = 0; column < columns; ++column) {
                    if (index >= size || is_control(tokens[index])) {
                        const std::size_t at = index < size ? tokens[index].offset : text.size();
                        fail_syntax(where, "truncated-loop-row",
                                    cif_line_prefix(text, at) + "truncated loop row for " + tags[0]);
                    }
                    if (is_bare_marker(tokens[index])) {
                        bare.emplace(rows.size(), column);
                    } else if (tokens[index].quoted && tokens[index].text.empty() &&
                               (text[tokens[index].offset] == '\'' || text[tokens[index].offset] == '"')) {
                        quoted_empty.emplace(std::pair{rows.size(), column}, text[tokens[index].offset]);
                    }
                    row.push_back(tokens[index].text);
                    ++index;
                }
                rows.push_back(std::move(row));
            }
            for (std::size_t column = 0; column < tags.size(); ++column) {
                if (tags[column] == "_microstructure.size_ellipsoid_form") {
                    for (auto& row : rows) {
                        row[column] = current_value(tags[column], row[column]);
                    }
                }
            }
            block.loops.emplace_back(std::move(tags), std::move(rows), where);
            block.loops.back().bare_markers = std::move(bare);
            block.loops.back().quoted_empty = std::move(quoted_empty);
        } else if (is_tag(token)) {
            if (index + 1 >= size || is_control(tokens[index + 1])) {
                fail_syntax(where, "tag-without-value",
                            cif_line_prefix(text, token.offset) + "tag " + token.text + " has no value (truncated)");
            }
            const std::string tag = current(token.text, tokens[index + 1].text);
            const Token& value = tokens[index + 1];
            if (is_bare_marker(value)) {
                block.bare_markers.insert(tag);
            } else if (value.quoted && value.text.empty() && (text[value.offset] == '\'' || text[value.offset] == '"')) {
                block.quoted_empty.emplace(tag, text[value.offset]);
            }
            block.items.emplace_back(tag, current_value(tag, tokens[index + 1].text));
            index += 2;
        } else {
            fail_syntax(where, "unexpected-token",
                        cif_line_prefix(text, token.offset) + "unexpected token '" + token.text + "'");
        }
    }
    if (require_data && !have_data) {
        fail_syntax(where, "missing-data-block", "missing data_ block");
    }
    if (std::ranges::any_of(block.items, [](const auto& item) { return keeps_structure_declaration(item.first); }) ||
        std::ranges::any_of(block.loops, [](const auto& loop) { return std::ranges::any_of(loop.tags, keeps_structure_declaration); })) {
        block.text = text;
    }
    return block;
}

// ---- numeric + parameter parsing ------------------------------------------------------------------

int fractional_digits(const std::string& mantissa) {
    const std::size_t dot = mantissa.find('.');
    if (dot == std::string::npos) {
        return 0;
    }
    int digits = 0;
    for (std::size_t index = dot + 1; index < mantissa.size(); ++index) {
        if (std::isdigit(static_cast<unsigned char>(mantissa[index])) != 0) {
            ++digits;
        } else {
            break;
        }
    }
    return digits;
}

// Parse a complete numeric token into a double, the same value on every platform and in every locale
// (number_token.hpp, the engine loader's rule): the whole token is read, so trailing characters
// (including a `(su)` suffix, which is a model-parameter grammar and never valid in a data column) fail
// rather than silently truncating. A subnormal value reads as itself; a nonzero value below the
// smallest double is refused, as is one beyond the largest.
double to_double(const std::string& text, const std::string& where) {
    double value = 0.0;
    const detail::NumberToken read = detail::read_number(text, value);
    if (read == detail::NumberToken::underflow) {
        fail_domain(where, "number-underflow", "the value of '" + text + "' is below the smallest double");
    }
    if (read != detail::NumberToken::ok) {
        fail_schema(where, "invalid-number", "invalid number '" + text + "'");
    }
    return value;
}

// Parse a value token, optionally carrying a `(uncertainty)` standard-uncertainty suffix. Mirrors
// crysta's reference loader (`src/core/edi.cpp::decode_su`) bit-for-bit, using the identical regex so
// the accepted grammar is the same by construction, not merely by argument: the MANTISSA
// `[+-]?(?:\d+\.?\d*|\.\d+)` accepts leading-dot (`.5(3)`) and trailing-dot (`18.(1)`) spellings — the
// FULL reference mantissa — and an exponent before the bracket, as CIF 1.1 defines a number:
// `6.52e-9(84)`. The BRACKET carries three forms:
//   * all-digit su -> esd in units of the mantissa's last decimal, read as the one decimal number
//     `<digits>e<exponent - decimals>` (scaled_uncertainty): `3.89(2)` -> 0.02; `18.(1)` -> 1.0;
//     `6.52e-9(84)` -> 8.4e-10;
//   * a su containing a '.' -> ABSOLUTE standard uncertainty (`383.2(1.2)` -> 1.2), refused behind an exponent;
//   * empty bracket `value()` -> refinable (free) with no prior esd (std::nullopt), distinct from a
//     fixed value (esd 0.0, not free) and a zero-esd refined `value(0)`.
// A bare token (no bracket) is fixed: present esd 0.0, not free — preserving the public esd==0.0
// save->load fixed point. `to_double` rejects non-finite at the boundary.
// An integer s.u. in units of the last digit's place, 10^`place`, read as the decimal number
// `<digits>e<place>`, which the token reader rounds correctly on every platform, subnormals
// included. Dividing by pow(10, decimals) gave zero past 308 decimals; digits that underflow even a
// subnormal are refused naming the token.
double scaled_uncertainty(const std::string& digits, int place, const std::string& token,
                          const std::string& where) {
    double value = 0.0;
    switch (detail::read_number(digits + "e" + std::to_string(place), value)) {
        case detail::NumberToken::ok:
            return value;
        case detail::NumberToken::underflow:
            fail_domain(where, "uncertainty-underflow",
                        "the uncertainty of '" + token + "' is below the smallest double");
        case detail::NumberToken::malformed:
        case detail::NumberToken::overflow:
            break;
    }
    fail_schema(where, "invalid-number", "invalid number '" + token + "'");
}

// An uncertainty in a cell of its own: a number, `?` for unknown, `.` for none.
Uncertainty read_uncertainty_cell(const std::string& token, Mark mark, const std::string& tag, const std::string& where) {
    refuse_quoted_mark(token, mark, tag, where);
    if (mark == Mark::Unknown) return Uncertainty::unknown();
    if (mark == Mark::NotApplicable) return Uncertainty::none();
    return Uncertainty::known(to_double(token, where));
}

// The shortest text that reads as this number.
std::string shortest_text(double value) {
    std::array<char, 32> buffer{};
    const auto end = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value).ptr;
    return {buffer.data(), end};
}

// An older file's uncertainty in the present unit, its state kept (ADR-0129).
Uncertainty in_present_unit(const Uncertainty& state, const detail::NumberChange& change) {
    const std::optional<double> number = state.number();
    return number ? Uncertainty::known(change(*number)) : state;
}

Parameter parse_parameter(const std::string& token, const std::string& where) {
    static const std::regex pattern(
        R"(^([+-]?(?:\d+\.?\d*|\.\d+))([eE][+-]?\d{1,4})?\((\d+|\d*\.\d+|\d+\.)?\)$)");
    std::smatch match;
    if (std::regex_match(token, match, pattern)) {
        const std::string mantissa = match[1].str();
        const std::string exponent = match[2].str();
        const std::string uncertainty = match[3].str();
        const double value = to_double(mantissa + exponent, where);
        if (uncertainty.empty()) {
            Parameter unfitted(value, Uncertainty::none(), true);  // refinable, no prior esd
            unfitted.given = mantissa + exponent;
            return unfitted;
        }
        const bool absolute = uncertainty.find('.') != std::string::npos;
        if (absolute && !exponent.empty()) {
            fail_schema(where, "invalid-number",
                        "invalid number '" + token +
                            "': behind a power of ten the bracket holds whole digits only, as in 6.52e-9(84)");
        }
        const int power = exponent.empty() ? 0 : std::stoi(exponent.substr(1));
        const double esd = absolute ? to_double(uncertainty, where)
                                    : scaled_uncertainty(uncertainty, power - fractional_digits(mantissa), token, where);
        Parameter fitted(value, esd, true);
        fitted.given = mantissa + exponent;  // a save asks the s.u. first
        return fitted;
    }
    // No (well-formed) bracket: a bare fixed value; a malformed bracket also lands here and to_double
    // rejects it as an invalid number.
    Parameter fixed(to_double(token, where));
    fixed.given = token;
    return fixed;
}

// , review-9 F13: a cell the engine's metric refuses is a physical domain it refuses at every
// calculation, fit and save, never an editing range a fit may leave, so both readers refuse it at
// load by crysta's own check (CellMetric, through the adapter), in its words.
void require_realizable_cell(const Cell& cell, const std::string& where) {
    const std::string detail =
        detail::cell_domain_message(cell.length_a.value, cell.length_b.value, cell.length_c.value,
                                    cell.angle_alpha.value, cell.angle_beta.value, cell.angle_gamma.value);
    if (!detail.empty()) {
        fail_domain(where, "cell-geometry", "cell is not geometrically realizable (" + detail + ")");
    }
}

std::string cell_value(const Block& block, const std::string& tag, const std::string& where) {
    return block.require(tag, where);
}

// A parsed value outside its spec's admissible range LOADS. A fit keeps such a value and every save
// writes it, so refusing it would make a fitted project unopenable. A malformed or non-finite number
// is still refused (to_double, parse_edi_double); load_project names each value outside its range in
// one warning, and the app marks it red. The admissible range keeps binding a value a user types
// (assign_value, the Python setter): it describes the input, not what a fit may return.

// The single write path from a parsed token onto a spec-carrying model field. Preserves the field's
// spec (a parsed Parameter is bare). A value outside the spec's range is admitted (above).
void read_into(Parameter& field, const Parameter& parsed, const std::string& where) {
    (void)where;
    const ParameterSpec* spec = field.spec;
    field = parsed;
    field.spec = spec;
}

void read_fixed_target_uncertainty(Parameter& parameter, const std::string& value,
                                   const std::string& tag, const std::string& where) {
    const double su = to_double(value, where + ": " + tag);
    if (parameter.free.get() || su < 0.0) {
        fail_schema(where, "invalid-fixed-target-uncertainty", tag + " needs a fixed value and a nonnegative uncertainty");
    }
    parameter.uncertainty = su;
}

// Spec-driven in-place read for the `.edi` reader: the field's own attached spec names the tag,
// so the spec table is the single source of the serialized spelling. A spec-less field fails
// closed: its tag would be underivable, and plan I6 makes a Project-reachable spec-less
// Parameter a defect anyway.
std::optional<double> placeholder_start(const ParameterSpec& spec);

void read_spec_into(const Block& block, Parameter& field, const std::string& where) {
    if (field.spec == nullptr) {
        throw IoError(where + ": internal: field carries no ParameterSpec to derive its tag from");
    }
    const std::string& token = block.require(field.spec->edi_names[0], where);
    const Mark mark = block.mark(field.spec->edi_names[0]);
    refuse_quoted_mark(token, mark, field.spec->edi_names[0], where);
    if (mark == Mark::Unknown) {
        if (const std::optional<double> start = placeholder_start(*field.spec)) {
            // A start value nobody set (edi ADR-0126): read back as the start, still unsupplied.
            Parameter parameter(*start);
            parameter.spec = field.spec;
            read_into(field, parameter, where);
            field.placeholder = true;
            return;
        }
    }
    read_into(field, parse_parameter(token, where), where);
}

// The two spec-driven reads for presence-CREATED parameters (the CW scalars and the optional
// absorption pair), which have no pre-attached field to read into. Tag from the spec's canonical
// first edi name; parsed value range-checked exactly as read_into does.
// A start value nobody set (edi ADR-0126) is written as CIF's unknown `?` and read back as the start value, still
// unsupplied; only the two items a new experiment is built with carry one.
std::optional<double> placeholder_start(const ParameterSpec& spec) {
    if (&spec == &spec::instrument_wavelength) return kStartWavelength;
    if (&spec == &spec::instrument_d_to_tof_linear) return kStartDtofLinear;
    return std::nullopt;
}

Parameter require_spec_parameter(const Block& block, const ParameterSpec& spec,
                                 const std::string& where) {
    const std::string& token = block.require(spec.edi_names[0], where);
    const Mark mark = block.mark(spec.edi_names[0]);
    refuse_quoted_mark(token, mark, spec.edi_names[0], where);
    if (mark == Mark::Unknown) {
        if (const std::optional<double> start = placeholder_start(spec)) {
            Parameter parameter(*start);
            parameter.spec = &spec;
            parameter.placeholder = true;
            return parameter;
        }
    }
    Parameter parameter = parse_parameter(token, where);
    parameter.spec = &spec;
    return parameter;
}

std::optional<Parameter> find_spec_parameter(const Block& block, const ParameterSpec& spec,
                                             const std::string& where) {
    const std::string* token = block.find(spec.edi_names[0]);
    if (token == nullptr) {
        return std::nullopt;
    }
    refuse_quoted_mark(*token, block.mark(spec.edi_names[0]), spec.edi_names[0], where);
    Parameter parameter = parse_parameter(*token, where);
    parameter.spec = &spec;
    return parameter;
}

// ---- .edi schema helpers --------------------------------------------------------------------------

// An experiment's or the analysis file of a newer version may hold its numbers in units this one does not know.
void refuse_newer_schema(const std::string& version, const std::string& where) {
    if (detail::experiment_schema_is_newer(version)) {
        fail_schema(where, "unsupported-schema-version",
                    "the file is from a newer version of edi (_edi.schema_version " + version +
                        "), and this one reads up to " +
                        std::to_string(detail::newest_experiment_schema_version()) +
                        ": open it with the newer version");
    }
}

void require_edi_schema(const Block& block, const std::string& where) {
    const std::string& version = block.require("_edi.schema_version", where);
    if (detail::experiment_schema_version(version) == 0) {
        refuse_newer_schema(version, where);
        fail_schema(where, "unsupported-schema-version",
                    "unsupported _edi.schema_version '" + version +
                        "' (this build reads experiment schemas 1 to " +
                        std::to_string(detail::newest_experiment_schema_version()) + ")");
    }
}

const std::string& loop_cell(const Loop& loop, const std::vector<std::string>& row,
                             const std::string& tag, const std::string& where) {
    const int column = loop.column(tag);
    if (column < 0) {
        fail_schema(where, "missing-loop-column", "a row or loop is missing required column " + tag);
    }
    return row[static_cast<std::size_t>(column)];
}

// An excluded region's cells as written; axis and id are absent when the region does not give them.
struct ExcludedRegionText {
    std::string start;
    std::string end;
    std::optional<std::string> axis;
    std::optional<std::string> id;
};

// The block's excluded regions.
std::vector<ExcludedRegionText> excluded_region_rows(const Block& block, const std::string& where) {
    std::vector<ExcludedRegionText> rows;
    if (const auto excluded = block.rows_with("_excluded_region.start", where)) {
        const auto optional = [&](const std::vector<std::string>& row, const char* tag) {
            return excluded->column(tag) >= 0 ? std::optional(loop_cell(*excluded, row, tag, where)) : std::nullopt;
        };
        for (const auto& row : excluded->rows) {
            rows.push_back({loop_cell(*excluded, row, "_excluded_region.start", where),
                            loop_cell(*excluded, row, "_excluded_region.end", where),
                            optional(row, "_excluded_region.axis"), optional(row, "_excluded_region.id")});
        }
    }
    return rows;
}

// ---- unknown-tag policy -------------------------------------------------------------------

// The reference's unknown-tag rule is TWO-SIDED, and edi mirrors both halves:
//   * a tag in a dictionary-covered category that is not a known tag  -> ERROR (a typo like
//     `_instrument_profile.not_a_real_tag` must not load silently, which is what edi did);
//   * a tag in an unmodelled category (`_data`, `_diffrn`, `_experiment_type`, `_geom`,
//     `_space_group`, `_edi`, `_joint_fit`, `_fitting_mode`, `_excluded_region`) -> IGNORED.
// Rejecting the second group would make edi stricter than the reference and refuse projects it
// fits — a divergent dialect, which is exactly what the parity claim forbids.
//
// The allowlist is the reference dictionary's own tags plus its tolerated non-parameter tags,
// transcribed from `crysta/data/dictionary/parameters.tsv` at the pinned commit. It was verified to
// reject nothing across every `.edi` in the acceptance vehicle and in edi's fixtures.
const std::set<std::string>& covered_categories() {
    static const std::set<std::string> categories{"absorption", "surface_roughness", "atom_site", "atom_site_aniso",
                                                  "atom_site_moment", "background",
                                                  "extinction",
                                                  "cell", "edi_cell", "edi_atom_site", "data_range", "experiment_type",
                                                  "instrument",  "linked_structure",
                                                  "fit_parameter", "peak_profile", "instrument_profile", "preferred_orientation",
                                                  "microstructure", "microstructure_shape", "microstructure_size_coefficient",
                                                  "microstructure_strain_coefficient",
                                                  "scattering_length", "scattering_source", "structure",
                                                  "extracted_intensity", "instrument_profile_table", "instrument_file",
                                                  "instrument_file_item", "peak_correction",
                                                  "instrument_correction"};
    return categories;
}

constexpr std::array kCellTargetUncertainties{
    "_edi_cell.length_a_uncertainty", "_edi_cell.length_b_uncertainty", "_edi_cell.length_c_uncertainty",
    "_edi_cell.angle_alpha_uncertainty", "_edi_cell.angle_beta_uncertainty", "_edi_cell.angle_gamma_uncertainty"};
constexpr std::array kSiteTargetUncertainties{
    "_edi_atom_site.fract_x_uncertainty", "_edi_atom_site.fract_y_uncertainty", "_edi_atom_site.fract_z_uncertainty",
    "_edi_atom_site.occupancy_uncertainty"};

const std::set<std::string>& known_covered_tags() {
    static const std::set<std::string> tags{
        // ADR-0143: combined or separate widths
        "_peak_profile.width_model",
        // ADR-0129: the instrument resolution's laws, table and file record
        "_instrument_profile.broad_gauss_law", "_instrument_profile.broad_lorentz_law", "_instrument_profile.kind", "_instrument.calib_d_to_tof_law",
        "_instrument_profile_table.id", "_instrument_profile_table.two_theta", "_instrument_profile_table.d_spacing", "_instrument_profile_table.broad_gauss_fwhm",
        "_instrument_profile_table.broad_gauss_variance", "_instrument_profile_table.broad_lorentz_fwhm", "_instrument_profile_table.rise_alpha",
        "_instrument_profile_table.decay_beta", "_instrument_profile_table.centre_shift", "_instrument_file.name", "_instrument_file.format",
        "_instrument_file.bank", "_instrument_file.note", "_instrument_file.locked", "_instrument_file_item.id", "_instrument_file_item.tag",
        "_instrument_file_item.value",
        // ADR-0129: the crossover items and the corrections
        "_instrument_profile.rise_time_epithermal_0", "_instrument_profile.decay_time_epithermal_0", "_instrument_profile.rise_time_epithermal_1",
        "_instrument_profile.decay_time_epithermal_1", "_instrument_profile.rise_time_thermal_0", "_instrument_profile.decay_time_thermal_0", "_instrument_profile.rise_time_thermal_1",
        "_instrument_profile.decay_time_thermal_1", "_instrument.calib_d_to_tof_thermal_offset", "_instrument.calib_d_to_tof_thermal_linear",
        "_instrument.calib_d_to_tof_thermal_reciprocal", "_instrument.calib_crossover_position",
        "_instrument.calib_crossover_width", "_peak_correction.rise_alpha_0", "_peak_correction.rise_alpha_1",
        "_peak_correction.decay_beta_0", "_peak_correction.decay_beta_1", "_peak_correction.broad_gauss_sigma_0",
        "_peak_correction.broad_gauss_sigma_1", "_peak_correction.broad_gauss_sigma_2",
        "_peak_correction.broad_lorentz_gamma_0", "_peak_correction.broad_lorentz_gamma_1",
        "_peak_correction.broad_lorentz_gamma_2", "_peak_correction.broad_gauss_u", "_peak_correction.broad_gauss_v",
        "_peak_correction.broad_gauss_w", "_peak_correction.broad_lorentz_x", "_peak_correction.broad_lorentz_y",
        "_peak_correction.rise_time_epithermal_0", "_peak_correction.decay_time_epithermal_0",
        "_peak_correction.rise_time_epithermal_1", "_peak_correction.decay_time_epithermal_1", "_peak_correction.rise_time_thermal_0",
        "_peak_correction.decay_time_thermal_0", "_peak_correction.rise_time_thermal_1", "_peak_correction.decay_time_thermal_1",
        "_instrument_correction.calib_d_to_tof_linear", "_instrument_correction.calib_d_to_tof_quadratic",
        "_instrument_correction.calib_d_to_tof_thermal_offset", "_instrument_correction.calib_d_to_tof_thermal_linear",
        "_instrument_correction.calib_d_to_tof_thermal_reciprocal", "_instrument_correction.calib_crossover_position",
        "_instrument_correction.calib_crossover_width",
        // _absorption; abscor2 is an older file's tag, read only to warn that it is ignored
        "_absorption.abscor1", "_absorption.abscor2", "_absorption.mu_r", "_absorption.type",
        "_surface_roughness.type", "_surface_roughness.suortti_a", "_surface_roughness.suortti_b",
        "_surface_roughness.pitschke_a", "_surface_roughness.pitschke_b",
        // _extinction (a single crystal's)
        "_extinction.type", "_extinction.mosaic_distribution", "_extinction.domain_radius",
        "_extinction.mosaic_spread", "_extinction.crystal_radius", "_extinction.coefficient",
        "_extinction.coefficient_11", "_extinction.coefficient_22", "_extinction.coefficient_33", "_extinction.coefficient_12", "_extinction.coefficient_13", "_extinction.coefficient_23",
        // _atom_site
        "_atom_site.adp_iso", "_atom_site.adp_type", "_atom_site.fract_x", "_atom_site.fract_y",
        "_atom_site.fract_z", "_atom_site.id", "_atom_site.multiplicity", "_atom_site.occupancy",
        "_atom_site.type_symbol", "_atom_site.wyckoff_letter", "_atom_site.signed_site_symmetry",
        // _atom_site_aniso
        "_atom_site_aniso.adp_11", "_atom_site_aniso.adp_12", "_atom_site_aniso.adp_13",
        "_atom_site_aniso.adp_22", "_atom_site_aniso.adp_23", "_atom_site_aniso.adp_33",
        "_atom_site_aniso.id",
        // _atom_site_moment (the magnetic sites' moments)
        "_atom_site_moment.label", "_atom_site_moment.crystalaxis_x",
        "_atom_site_moment.crystalaxis_y", "_atom_site_moment.crystalaxis_z",
        "_atom_site_moment.crystalaxis_x_uncertainty", "_atom_site_moment.crystalaxis_y_uncertainty",
        "_atom_site_moment.crystalaxis_z_uncertainty",
        "_atom_site_moment.symmform",
        // The spherical form crysta's writer adds: derived beside numeric components, the parameters beside `.` ones.
        "_atom_site_moment.spherical_modulus", "_atom_site_moment.spherical_polar",
        "_atom_site_moment.spherical_azimuthal",
        // _background
        "_background.coef", "_background.id", "_background.intensity", "_background.order",
        "_background.origin", "_background.position", "_background.type", "_background.x_max",
        "_background.x_min",
        // _cell
        "_cell.angle_alpha", "_cell.angle_beta", "_cell.angle_gamma", "_cell.length_a",
        "_cell.length_b", "_cell.length_c",
        // _data_range (the declared calculation grid, crysta's
        // `_min/_max/_step` spelling — now a modelled category, so a typo fails closed)
        "_data_range.time_of_flight_max", "_data_range.time_of_flight_min",
        "_data_range.time_of_flight_step", "_data_range.two_theta_max",
        "_data_range.two_theta_min", "_data_range.two_theta_step",
        // a data-free single crystal's resolution limit
        "_data_range.sin_theta_over_lambda_max",
        // _experiment_type (the four typed axes and the description, ADR-0054)
        "_experiment_type.beam_mode", "_experiment_type.radiation_probe",
        "_experiment_type.sample_form", "_experiment_type.scattering_type",
        "_experiment_type.dimensionality", "_experiment_type.polarisation",
        // _instrument
        "_instrument.calib_d_to_tof_linear", "_instrument.calib_d_to_tof_offset",
        "_instrument.calib_d_to_tof_quadratic", "_instrument.calib_d_to_tof_reciprocal",
        "_instrument.calib_sample_displacement", "_instrument.calib_sample_transparency",
        "_instrument.calib_twotheta_offset", "_instrument.setup_monochromator_twotheta",
        "_instrument.setup_polarization_coefficient", "_instrument.setup_twotheta_bank",
        "_instrument.setup_wavelength", "_instrument.setup_wavelength_2",
        "_instrument.setup_wavelength_2_to_1_ratio", "_instrument.name", "_instrument.facility",
        // _data_source (the plain-data file the measured data was read from)
        "_data_source.file_name", "_data_source.path", "_data_source.collection_id", "_data_source.digest",
        "_data_source.url", "_data_source.bytes", "_data_source.blocks_digest", "_data_source.member",
        "_data_source.file_count",
        // _background_estimate (the automatic background estimate's settings, ADR-0040)
        "_background_estimate.in_peaks", "_background_estimate.inputs_digest", "_background_estimate.max_terms",
        "_background_estimate.method", "_background_estimate.mode", "_background_estimate.n_points",
        "_background_estimate.points_digest",
        "_background_estimate.smoothness", "_background_estimate.tolerance", "_background_estimate.use_model",
        "_background_estimate.width",
        // _linked_structure
        "_linked_structure.enabled", "_linked_structure.extinction", "_linked_structure.fixed_peak_profile",
        "_linked_structure.magnetic_d_min", "_linked_structure.magnetic_d_min_mode", "_linked_structure.scale",
        "_linked_structure.structure_id",
        // The derived Hill-Howard weight fraction crysta's writer adds: never read back.
        "_linked_structure.weight_fraction",
        // _preferred_orientation (diffraction-lib's category, CW only)
        "_preferred_orientation.index_h", "_preferred_orientation.index_k",
        "_preferred_orientation.index_l", "_preferred_orientation.march_r",
        "_preferred_orientation.march_random_fract", "_preferred_orientation.structure_id",
        // _microstructure, _microstructure_shape and the coefficient loops (ADR-0129); the
        // crystallite columns are derived values crysta writes and are never read back.
        "_microstructure.structure_id", "_microstructure_shape.structure_id", "_microstructure.size_model", "_microstructure_shape.shape",
        "_microstructure_shape.shape_axis", "_microstructure.size_ellipsoid_form",
        "_microstructure.size_axial_form", "_microstructure.size_index_h", "_microstructure.size_index_k",
        "_microstructure.size_index_l", "_microstructure_shape.length_1", "_microstructure_shape.length_2",
        "_microstructure_shape.length_3", "_microstructure_shape.angle_1", "_microstructure_shape.angle_2",
        "_microstructure_shape.angle_3", "_microstructure_shape.size_tau", "_microstructure.size_mixing",
        "_microstructure.strain_model", "_microstructure.strain_mixing",
        "_microstructure.size_gauss", "_microstructure.strain_gauss",
        "_microstructure.size_lorentz", "_microstructure.strain_lorentz",
        "_microstructure_shape.crystallite_volume", "_microstructure_shape.crystallite_diameter",
        "_microstructure_shape.crystallite_lvol_1", "_microstructure_shape.crystallite_larea_1",
        "_microstructure_shape.crystallite_lvol_2", "_microstructure_shape.crystallite_larea_2",
        "_microstructure_shape.crystallite_lvol_3", "_microstructure_shape.crystallite_larea_3",
        "_microstructure_size_coefficient.structure_id", "_microstructure_size_coefficient.basis_label", "_microstructure_size_coefficient.value",
        "_microstructure_strain_coefficient.structure_id", "_microstructure_strain_coefficient.basis_label", "_microstructure_strain_coefficient.value",
        // _scattering_source (the X-ray source selectors;,
        // crysta: the neutron one)
        "_scattering_source.neutron_scattering_length",
        "_scattering_source.xray_dispersion", "_scattering_source.xray_form_factor",
        // _fit_parameter (the persisted pre-fit snapshot undo restores from)
        "_fit_parameter.id", "_fit_parameter.start_value", "_fit_parameter.start_uncertainty",
        "_fit_parameter.start_tied",
        // written by a development build only, and not read: `_fit_result_parameter` says what a fit varied
        "_fit_parameter.fitted",
        // _scattering_length (the structure's declared per-element coherent scattering
        // lengths, fm — the model home of `Structure.scattering_lengths_fm`; absent = the
        // built-in table applies by element lookup)
        "_scattering_length.length_fm", "_scattering_length.type_symbol",
        // _structure (how the structure's intensities are calculated, edi ADR-0114)
        "_structure.calc_method", "_edi_crystal_identity.preserve",
        // _extracted_intensity (the intensities a Le Bail or Pawley fit holds)
        "_extracted_intensity.structure_id", "_extracted_intensity.index_h", "_extracted_intensity.index_k",
        "_extracted_intensity.index_l", "_extracted_intensity.f_squared",
        // _special_reflection
        "_special_reflection.structure_id", "_special_reflection.index_h", "_special_reflection.index_k",
        "_special_reflection.index_l", "_special_reflection.broad_gauss_sigma_0",
        "_special_reflection.broad_lorentz_gamma_0", "_special_reflection.calib_d_to_tof_offset",
        // _peak
        "_instrument_profile.broad_gauss_sigma_0", "_instrument_profile.broad_gauss_sigma_1", "_instrument_profile.broad_gauss_sigma_2",
        "_microstructure.size_gauss", "_microstructure.strain_gauss", "_instrument_profile.broad_gauss_u",
        "_instrument_profile.broad_gauss_v", "_instrument_profile.broad_gauss_w", "_instrument_profile.broad_lorentz_gamma_0",
        "_instrument_profile.broad_lorentz_gamma_1", "_instrument_profile.broad_lorentz_gamma_2", "_microstructure.size_lorentz",
        "_microstructure.strain_lorentz", "_instrument_profile.broad_lorentz_x", "_instrument_profile.broad_lorentz_y",
        "_instrument_profile.broad_lorentz_z", "_peak_profile.mixing_eta_0", "_peak_profile.mixing_eta_1", "_peak_profile.cutoff_widths", "_instrument_profile.decay_beta_0", "_instrument_profile.decay_beta_1", "_instrument_profile.rise_alpha_0",
        "_instrument_profile.rise_alpha_1", "_peak_profile.function",
        // The CW asymmetry coefficients (read only on the rung that carries them).
        "_instrument_profile.asym_bb_a0", "_instrument_profile.asym_bb_a1", "_instrument_profile.asym_bb_b0", "_instrument_profile.asym_bb_b1",
        "_instrument_profile.asym_bb_limit",
        "_instrument_profile.asym_fcj_sl", "_instrument_profile.asym_fcj_dl",
        "_instrument_profile.storage_kappa",
    };
    return tags;
}

constexpr const char* kFormFactorType = "_magnetic_form_factor.type_symbol";

void refuse_empty_form_factor_values(const Loop& loop, const std::string& where) {
    constexpr std::array<std::string_view, 5> typed{
        "_magnetic_form_factor.ion", "_magnetic_form_factor.approximation", "_magnetic_form_factor.j2_coefficient",
        "_magnetic_form_factor.j4_coefficient", "_magnetic_form_factor.j6_coefficient"};
    for (std::size_t column = 0; column < loop.tags.size(); ++column) {
        const std::string& tag = loop.tags[column];
        if (std::ranges::find(typed, detail::current_edi_name(tag, true)) != typed.end() &&
            std::ranges::any_of(loop.rows, [column](const auto& row) { return row[column].empty(); })) {
            fail_domain(where, "empty-form-factor-value", tag + " '': empty text is not a valid value");
        }
    }
}

// An imported CIF's type symbols in element case: a CIF in capitals (`CO`, `SI`) names Co and Si, which every
// scattering table spells that way. Built once from the atom sites, the map renames every row keyed by type symbol
// alike: the sites, the magnetic radial coefficients and the form-factor overrides. Saved edi text keeps its spelling,
// which its fit starts and aliases name. A symbol the block declares its own scattering length for, or whose element
// spelling the block also uses, keeps its spelling too.
using TypeCase = std::map<std::string, std::string>;
TypeCase type_case_of(const Block& block, const std::string& where) {
    TypeCase renamed;
    const Loop* sites = block.loop_with("_atom_site.id");
    if (!block.from_cif || sites == nullptr || sites->column("_atom_site.type_symbol") < 0) return renamed;
    std::set<std::string> declared;
    if (const auto lengths = block.rows_with("_scattering_length.type_symbol", where)) {
        for (const auto& row : lengths->rows) declared.insert(loop_cell(*lengths, row, "_scattering_length.type_symbol", where));
    }
    std::set<std::string> used;
    for (const auto& row : sites->rows) used.insert(loop_cell(*sites, row, "_atom_site.type_symbol", where));
    for (const std::string& symbol : used) {
        if (const std::string fixed = element_case(symbol);
            fixed != symbol && !declared.contains(symbol) && !used.contains(fixed))
            renamed.emplace(symbol, fixed);
    }
    return renamed;
}
std::string in_case(const TypeCase& type_case, const std::string& symbol) {
    const auto found = type_case.find(symbol);
    return found == type_case.end() ? symbol : found->second;
}

// The magnetic description of a structure block, each category as written; crysta checks it
// when the structure reaches it (edi ADR-0078).
void read_magnetic(const Block& block, Structure& structure, const std::string& where, const TypeCase& type_case) {
    // A bare `?` or `.` gives no text; a quoted one is the literal character, which the writer keeps quoted. Text
    // no single-line spelling can carry could not be saved as read, so it refuses, naming its item.
    const auto representable = [&where](const std::string& value, const std::string& tag) {
        try {
            detail::require_representable_id(value, tag, "reading");
        } catch (const std::invalid_argument& error) {
            fail_domain(where, "unrepresentable-text", error.what());
        }
        return value;
    };
    const auto text = [&block, &representable](const char* tag) {
        const std::string* value = block.find(tag);
        if (value == nullptr || block.bare_markers.contains(tag) || value->empty()) {
            return std::string();
        }
        return representable(*value, tag);
    };
    // A magnetic loop cell: empty when its column is absent or the cell is a bare marker, else its text, which its
    // type then checks (a quoted '?' ion or coefficient reaches that check as the literal).
    const auto given = [&where](const Loop& loop, const std::vector<std::string>& row, const char* tag) {
        const int column = loop.column(tag);
        if (column < 0 || loop.mark(row, column) != Mark::None) {
            return std::string();
        }
        return loop_cell(loop, row, tag, where);
    };
    // A key cell (an id, a moment's label, a form-factor type): a bare marker gives no key, which every row needs, so it
    // refuses naming the tag, as crysta's reader does.
    const auto key = [&where](const Loop& loop, const std::vector<std::string>& row, const char* tag) {
        const int column = loop.column(tag);
        if (loop.mark(row, column) != Mark::None) {
            fail_domain(where, "absent-key",
                        std::string(tag) + " '" + row[static_cast<std::size_t>(column)] + "' gives no key, which every row needs");
        }
        return loop_cell(loop, row, tag, where);
    };
    MagneticDescription magnetic;
    magnetic.group = {text("_space_group_magn.number_BNS"), text("_space_group_magn.name_BNS"),
                      text("_space_group_magn.name_UNI"), text("_space_group_magn.number_OG"),
                      text("_space_group_magn.name_OG"),
                      text("_space_group_magn.point_group_name_UNI"),
                      text("_space_group_magn.point_group_number_Litvin")};
    magnetic.parent = {text("_parent_space_group.name_H-M_alt"),
                       text("_parent_space_group.IT_number"),
                       text("_parent_space_group.transform_Pp_abc"),
                       text("_parent_space_group.child_transform_Pp_abc"),
                       text("_parent_space_group.reference_setting"),
                       {}};
    // Read whole, as the CIF readers read it: anything but true or false refuses, a quoted empty value included (only a
    // bare ? or . gives no flag).
    const std::string* derived = block.find("_parent_space_group.derived");
    const bool has_derived = derived != nullptr && !block.bare_markers.contains("_parent_space_group.derived");
    if (has_derived && *derived != "true" && *derived != "false") {
        fail_domain(where, "malformed-parent-derived", "_parent_space_group.derived '" + *derived + "' is neither true nor false");
    }
    const auto id_text = [&](const char* id_tag, const char* text_tag) {
        std::vector<std::pair<std::string, std::string>> rows;
        if (const auto loop = block.rows_with(id_tag, where)) {
            for (const auto& row : loop->rows) {
                rows.emplace_back(key(*loop, row, id_tag), loop_cell(*loop, row, text_tag, where));
            }
        }
        return rows;
    };
    magnetic.operations = id_text("_space_group_symop_magn_operation.id",
                                  "_space_group_symop_magn_operation.xyz");
    magnetic.centerings = id_text("_space_group_symop_magn_centering.id",
                                  "_space_group_symop_magn_centering.xyz");
    static constexpr const char* parent_record = "_edi_parent_identity.record";
    if (block.loop_with(parent_record)) {
        fail_domain(where, "invalid-parent-record",
                    "_edi_parent_identity.record must be a scalar text field");
    }
    if (const auto* record = block.find(parent_record)) {
        const auto count = std::ranges::count_if(
            block.items, [](const auto& item) { return item.first == parent_record; });
        if (count != 1 || magnetic.operations.empty()) {
            fail_domain(where, "invalid-parent-record",
                        "_edi_parent_identity.record requires one record and signed operations");
        }
        // A semicolon on its own line contributes a leading newline in this reader.
        magnetic.parent.reference_structure =
            record->starts_with('\n') ? record->substr(1) : *record;
        constexpr const char* setting_tag = "_parent_space_group.transform_Pp_abc";
        if (const auto* setting = block.find(setting_tag);
            setting != nullptr && setting->empty() && !block.bare_markers.contains(setting_tag)) {
            magnetic.parent.transform_pp_abc = "a,b,c;0,0,0";
        }
        if (has_derived) magnetic.parent.derived = *derived;
        try {
            detail::check_magnetic_parent_record(magnetic.parent);
        } catch (const std::invalid_argument& error) {
            fail_domain(where, "invalid-parent-record", error.what());
        }
    }
    magnetic.parent.derived = has_derived && *derived == "true" ? "true" : "";
    magnetic.propagation_vectors =
        id_text("_parent_propagation_vector.id", "_parent_propagation_vector.kxkykz");
    // The order parameter Add chose and its restriction, each cell as written, as crysta reads them.
    magnetic.k_selection = {text("_edi_k_selection.admits")};
    if (const auto loop = block.rows_with("_irrep_id", where)) {
        for (const auto& row : loop->rows) {
            const auto cell = [&](const char* tag) {
                const std::string value = given(*loop, row, tag);
                return value.empty() ? value : representable(value, tag);
            };
            magnetic.irrep_rows.push_back({key(*loop, row, "_irrep_id"),
                                           {cell("_irrep_dimension"), cell("_irrep_small_dimension"),
                                            cell("_irrep_direction_type"), cell("_irrep_action"),
                                            cell("_irrep_modes_number"), cell("_irrep_presence"),
                                            cell("_irrep_direction")}});
        }
    }
    if (const auto loop = block.rows_with("_space_group_magn_transforms.id", where)) {
        for (const auto& row : loop->rows) {
            const auto cell = [&](const char* tag) {
                const std::string value = given(*loop, row, tag);
                return value.empty() ? value : representable(value, tag);
            };
            magnetic.transforms.push_back({key(*loop, row, "_space_group_magn_transforms.id"),
                                           {cell("_space_group_magn_transforms.Pp_abc"),
                                            cell("_space_group_magn_transforms.source")}});
        }
        if (std::count_if(magnetic.transforms.begin(), magnetic.transforms.end(),
                          [](const auto& row) { return row.second.source == "BNS"; }) > 1) {
            fail_domain(where, "duplicate-bns-transform", "_space_group_magn_transforms gives more than one BNS row");
        }
    }
    // The <jn> coefficients a file gives per atom type, held as written; crysta checks that each is a number.
    bool radial_loop = false;
    for (const Loop& candidate : block.loops) {
        if (std::none_of(candidate.tags.begin(), candidate.tags.end(),
                         [](const std::string& tag) { return tag.starts_with("_atom_type_scat."); })) continue;
        if (radial_loop)
            fail_domain(where, "duplicate-coefficient-loop", "_atom_type_scat: coefficients must be in one loop");
        if (candidate.column("_atom_type_scat.symbol") < 0)
            fail_domain(where, "absent-key", "_atom_type_scat.symbol: every coefficient row needs an atom-type key");
        radial_loop = true;
    }
    if (const auto loop = block.rows_with("_atom_type_scat.symbol", where)) {
        for (const auto& row : loop->rows) {
            MagneticRadialCoefficients coefficients;
            for (std::size_t index = 0; index < coefficients.values.size(); ++index) {
                const std::string tag = "_atom_type_scat.neutron_magnetic_j" + std::to_string(2 * (index / 8)) + "_" +
                                        kMagneticRadialItems[index % 8];
                const std::string value = given(*loop, row, tag.c_str());
                coefficients.values[index] = value.empty() ? value : representable(value, tag.c_str());
            }
            const char* const source_tag = "_atom_type_scat.neutron_magnetic_source";
            const std::string source = given(*loop, row, source_tag);
            coefficients.source = source.empty() ? source : representable(source, source_tag);
            // A quoted empty source is supplied text: held as its quoted token, as crysta holds and writes it.
            if (const int column = loop->column(source_tag); column >= 0) {
                const auto quoted = loop->quoted_empty.find(
                    {static_cast<std::size_t>(&row - loop->rows.data()), static_cast<std::size_t>(column)});
                if (quoted != loop->quoted_empty.end()) coefficients.source = std::string(2, quoted->second);
            }
            magnetic.radial_coefficients.emplace_back(in_case(type_case, key(*loop, row, "_atom_type_scat.symbol")),
                                                      std::move(coefficients));
        }
    }
    // The dictionary's scalar spelling of the transform to the BNS standard: kept as the loop's BNS row, which is how
    // the structure is written, unless the loop already gives one.
    if (const std::string scalar = text("_space_group_magn.transform_BNS_Pp_abc"); !scalar.empty()) {
        if (const std::string differ = detail::bns_declarations_differ(magnetic, scalar); !differ.empty())
            fail_domain(where, "conflicting-bns-transform", differ);
        const bool listed = std::any_of(magnetic.transforms.begin(), magnetic.transforms.end(),
                                        [](const auto& row) { return row.second.source == "BNS"; });
        if (!listed) {
            std::string id = "1";
            for (int next = 2; std::any_of(magnetic.transforms.begin(), magnetic.transforms.end(),
                                           [&id](const auto& row) { return row.first == id; });
                 ++next)
                id = std::to_string(next);
            magnetic.transforms.push_back({id, {scalar, "BNS"}});
        }
    }
    // Keep the original token kinds in the ISO declarations and dormant reference.
    if (!block.text.empty()) {
        try {
            magnetic.kept_iso = detail::kept_iso_declarations_of(block.text);
        } catch (const std::invalid_argument& error) {
            fail_schema(where, "kept-mode-declaration", error.what());
        }
    }
    // An absent ion is the type's own, an absent coefficient 0, and an absent approximation `dipole`
    // when the row gives C2 and `j0` otherwise (crysta's reading).
    if (const auto loop = block.rows_with(kFormFactorType, where)) {
        refuse_empty_form_factor_values(*loop, where);
        const ParameterSpec* const specs[3] = {&spec::magnetic_form_factor_j2_coefficient,
                                               &spec::magnetic_form_factor_j4_coefficient,
                                               &spec::magnetic_form_factor_j6_coefficient};
        for (const auto& row : loop->rows) {
            const auto cell = [&](const char* tag) { return given(*loop, row, tag); };
            MagneticFormFactor form_factor;
            form_factor.id = in_case(type_case, key(*loop, row, kFormFactorType));
            form_factor.ion = cell("_magnetic_form_factor.ion");
            const std::vector<Parameter*> coefficients = form_factor.parameters();
            for (std::size_t n = 0; n < 3; ++n) {
                const std::string tag = specs[n]->edi_names[0];
                const std::string value = cell(tag.c_str());
                if (!value.empty()) {
                    // A refusal names the atom type and the coefficient, as for a moment component.
                    std::string at = where;
                    at.append(": type '").append(form_factor.id.value()).append("' ").append(tag);
                    read_into(*coefficients[n], parse_parameter(value, at), at);
                }
            }
            const std::string approximation = cell("_magnetic_form_factor.approximation");
            form_factor.approximation =
                !approximation.empty() ? approximation
                                       : (cell("_magnetic_form_factor.j2_coefficient").empty() ? "j0" : "dipole");
            structure.magnetic_form_factors.push_back(form_factor);
        }
    }
    if (!magnetic.empty()) {
        structure.magnetic = std::move(magnetic);
        check_magnetic_operations(structure, where);
    }
    if (const auto loop = block.rows_with("_atom_site_moment.label", where)) {
        const ParameterSpec* const specs[3] = {&spec::atom_site_moment_crystalaxis_x,
                                               &spec::atom_site_moment_crystalaxis_y,
                                               &spec::atom_site_moment_crystalaxis_z};
        const auto& reported_su = detail::kMomentTargetUncertainties;
        bool optional_moment_uncertainties = !structure.magnetic->kept_iso.empty() ||
            (block.find(detail::kModeFamiliesKey) &&
             !block.bare_markers.contains(detail::kModeFamiliesKey));
        for (const char* tag : reported_su) {
            if (loop->column(tag) >= 0) {
                structure.fixed_target_uncertainty_companions.emplace(tag);
                optional_moment_uncertainties = true;
            }
        }
        for (const auto& row : loop->rows) {
            AtomSiteMoment moment;
            moment.id = key(*loop, row, "_atom_site_moment.label");
            const std::vector<Parameter*> components = moment.parameters();
            // A moment crysta fitted in spherical form: its components are `.` and its modulus and angles are the
            // parameters, read as crysta reads them. The components follow once the structure is read.
            const ParameterSpec* const spherical_specs[3] = {&spec::atom_site_moment_spherical_modulus,
                                                             &spec::atom_site_moment_spherical_polar,
                                                             &spec::atom_site_moment_spherical_azimuthal};
            const auto marker = [&](const std::string& tag) { return loop->mark(row, loop->column(tag)) != Mark::None; };
            const auto reports_su = [&](std::size_t k) {
                return loop->column(reported_su[k]) >= 0 && !marker(reported_su[k]);
            };
            for (const ParameterSpec* const spec : spherical_specs) {
                if (const int column = loop->column(spec->edi_names[0]); column >= 0)
                    refuse_quoted_mark(row[static_cast<std::size_t>(column)], loop->mark(row, column), spec->edi_names[0], where);
            }
            const bool spherical =
                std::all_of(std::begin(specs), std::end(specs), [&](const ParameterSpec* s) { return marker(s->edi_names[0]); }) &&
                std::all_of(std::begin(spherical_specs), std::end(spherical_specs),
                            [&](const ParameterSpec* s) { return loop->column(s->edi_names[0]) >= 0 && !marker(s->edi_names[0]); });
            for (std::size_t k = 0; k < 3; ++k) {
                const auto* tag = specs[k]->edi_names[0];
                if ((spherical || loop->column(tag) < 0 || marker(tag)) && reports_su(k)) {
                    fail_schema(where + ": site '" + moment.id.value() + "' " + reported_su[k],
                                "invalid-fixed-moment-uncertainty", "reported s.u. requires a crystal-axis component");
                }
            }
            if (spherical) {
                moment.spherical_form = true;
                const std::vector<Parameter*> values = moment.spherical_parameters();
                for (std::size_t k = 0; k < 3; ++k) {
                    const std::string tag = spherical_specs[k]->edi_names[0];
                    std::string at = where;
                    at.append(": site '").append(moment.id.value()).append("' ").append(tag);
                    read_into(*values[k], parse_parameter(loop_cell(*loop, row, tag, where), at), at);
                }
            }
            for (std::size_t k = 0; !spherical && k < 3; ++k) {
                // A refusal names the site and the component, as crysta's reader does.
                const std::string tag = specs[k]->edi_names[0];
                std::string at = where;
                at.append(": site '").append(moment.id.value()).append("' ").append(tag);
                read_into(*components[k], parse_parameter(loop_cell(*loop, row, tag, where), at), at);
                if (reports_su(k)) {
                    const double su = parse_edi_double(loop_cell(*loop, row, reported_su[k], where),
                                                       where + ": " + reported_su[k]);
                    if (su < 0.0 || components[k]->free.get()) {
                        fail_schema(at, "invalid-fixed-moment-uncertainty", "reported s.u. requires a fixed moment and a nonnegative value");
                    }
                    components[k]->uncertainty = su;
                } else if (optional_moment_uncertainties && !components[k]->free.get()) {
                    components[k]->uncertainty = Uncertainty::none();
                }
            }
            moment.symmform = given(*loop, row, "_atom_site_moment.symmform");
            const bool named =
                std::any_of(structure.atom_sites.begin(), structure.atom_sites.end(),
                            [&moment](const auto& site) { return site->id.value() == moment.id.value(); });
            if (!named) {
                fail_domain(where, "orphan-moment-row",
                            "_atom_site_moment.label '" + moment.id.value() + "': _atom_site_moment row '" +
                                moment.id.value() + "' names no atom site");
            }
            structure.atom_site_moment.push_back(moment);
        }
        (void)follow_spherical_moments(structure);
    }
}

std::string tag_category(const std::string& tag) {
    const std::size_t dot = tag.find('.');
    if (tag.empty() || tag[0] != '_' || dot == std::string::npos) {
        return "";
    }
    return tag.substr(1, dot - 1);
}

void check_known_tag(const std::string& tag, const std::string& where) {
    const std::string category = tag_category(tag);
    if (!covered_categories().contains(category)) {
        return;  // unmodelled category — not edi's schema to enforce, mirroring the reference.
    }
    if (!known_covered_tags().contains(tag) &&
        std::ranges::find(kCellTargetUncertainties, tag) == kCellTargetUncertainties.end() &&
        std::ranges::find(kSiteTargetUncertainties, tag) == kSiteTargetUncertainties.end()) {
        fail_schema(where, "unknown-tag", "unknown tag '" + tag + "' in category '" + category + "'");
    }
}

// Every scalar item and every loop column of a block, checked against the policy above.
void validate_known_tags(const Block& block, const std::string& where) {
    for (const auto& item : block.items) {
        check_known_tag(item.first, where);
    }
    for (const Loop& loop : block.loops) {
        for (const std::string& tag : loop.tags) {
            check_known_tag(tag, where);
        }
    }
}

// ---- structure / experiment / analysis loaders ----------------------------------------------------

// A superspace name belongs to an incommensurate structure, which neither edi nor crysta reads: refused by name, by
// crysta's reader's rule (the name parts below, in any spelling; an `_iso_*` name is kept, never read).
void refuse_superspace(const Block& block, const std::string& where) {
    static constexpr std::array<std::string_view, 4> kParts{"wave_vector", "modulation_dimension", "ssg", "fourier"};
    const auto check = [&where](const std::string& tag) {
        std::string lowered = tag;
        lowered = ascii_lower(std::move(lowered));
        if (lowered.starts_with("_iso_")) {
            return;
        }
        for (const std::string_view part : kParts) {
            if (lowered.find(part) != std::string::npos) {
                fail_domain(where, "incommensurate-structure",
                            tag + " describes an incommensurate (superspace) structure; edi reads commensurate "
                                  "magnetic structures only");
            }
        }
    };
    for (const auto& item : block.items) {
        check(item.first);
    }
    for (const Loop& loop : block.loops) {
        for (const std::string& tag : loop.tags) {
            check(tag);
        }
    }
}

bool keep_text_parameter(Parameter& edited, const Parameter& live, const Parameter& shown) {
    // A number typed again is the edit's own, also in other digits that are equal; its uncertainty is asked by itself.
    const bool retyped = holds_given(shown) && edited.given != shown.given;
    const bool keep_value = !retyped && edited.value.get() == shown.value.get() && edited.value.get() != live.value.get();
    const bool keep_su = edited.uncertainty.get() == shown.uncertainty.get() &&
                         edited.uncertainty.get() != live.uncertainty.get();
    if (keep_value) {
        edited.value = live.value.get();
        edited.given = live.given;
    }
    if (keep_su) edited.uncertainty = live.uncertainty.get();
    return keep_value || keep_su;
}

// Restore untouched geometry before building a mode reference from the rounded Text view (ADR-0078).
void keep_text_targets(Structure& edited, const Structure& live, const Structure& shown) {
    for (auto member : {&Cell::length_a, &Cell::length_b, &Cell::length_c,
                        &Cell::angle_alpha, &Cell::angle_beta, &Cell::angle_gamma}) {
        keep_text_parameter(edited.cell.*member, live.cell.*member, shown.cell.*member);
    }
    for (const auto& site : edited.atom_sites) {
        const auto same_id = [&site](const auto& item) { return item->id.value() == site->id.value(); };
        const auto original = std::ranges::find_if(live.atom_sites, same_id);
        const auto printed = std::ranges::find_if(shown.atom_sites, same_id);
        if (original == live.atom_sites.end() || printed == shown.atom_sites.end()) continue;
        for (auto member : {&AtomSite::fract_x, &AtomSite::fract_y, &AtomSite::fract_z, &AtomSite::occupancy}) {
            keep_text_parameter((*site).*member, (**original).*member, (**printed).*member);
        }
    }
}

bool keep_text_moments(Structure& edited, const Structure& live, const Structure& shown) {
    bool restored = false;
    for (const auto& row : edited.atom_site_moment) {
        if (row->spherical_form.get()) continue;
        const auto matches = [&row](const auto& item) {
            return item->id.value() == row->id.value() && !item->spherical_form.get();
        };
        const auto original = std::ranges::find_if(live.atom_site_moment, matches);
        const auto printed = std::ranges::find_if(shown.atom_site_moment, matches);
        if (original == live.atom_site_moment.end() || printed == shown.atom_site_moment.end()) continue;
        for (auto member : {&AtomSiteMoment::crystalaxis_x, &AtomSiteMoment::crystalaxis_y,
                            &AtomSiteMoment::crystalaxis_z}) {
            auto& field = (*row).*member;
            const double parsed = field.value.get();
            keep_text_parameter(field, (**original).*member, (**printed).*member);
            restored |= field.value.get() != parsed;
        }
    }
    return restored;
}

struct StructureTextEdit {
    const Structure& live;
    const Structure& saved;
    ModeFamilyTextResult* mode_families;
};

// Optional IUCr IT number: a positive integer, presence-tracked. `_space_group` is an
// unmodelled category for the tag policy, so the tag needs no registry entry.
void read_it_number(const Block& block, Structure& structure, const std::string& where) {
    if (const std::string* number = block.find("_space_group.it_number")) {
        std::size_t consumed = 0;
        int value = 0;
        try {
            value = std::stoi(*number, &consumed);
        } catch (const std::exception&) {
            consumed = 0;
        }
        if (consumed != number->size() || value < 1 || value > 230) {
            fail_schema(where, "invalid-it-number",
                        "_space_group.it_number '" + *number + "' is not an IT number (1..230)");
        }
        structure.space_group.it_number = value;
    }
}

void read_geom(const Block& block, Structure& structure, const std::string& where) {
    // The bond-generation cutoffs, presence-tracked — an absent tag stays unset and takes crysta's
    // default. `_geom` is an unmodelled category for the tag policy, so the two tags need no
    // registry entry; a declared value is finite and >= 0.
    for (const auto& [tag, field] :
         {std::pair<const char*, detail::Written<std::optional<double>> Geom::*>{
              "_geom.min_bond_distance_cutoff", &Geom::min_bond_distance_cutoff},
          {"_geom.bond_distance_inc", &Geom::bond_distance_inc}}) {
        if (const std::string* text = block.find(tag)) {
            const double value = to_double(*text, where);
            if (value < 0.0) {
                fail_domain(where, "out-of-range",
                            std::string(tag) + " '" + *text + "' must be finite and >= 0");
            }
            structure.geom.*field = value;
        }
    }
    // The per-pair bond rules, each pair once.
    if (const auto rules = block.rows_with("_geom_bond_rule.element_1", where)) {
        std::map<ElementPair, BondRule> declared;
        for (const auto& row : rules->rows) {
            const auto cell = [&](const char* item) {
                return loop_cell(*rules, row, std::string("_geom_bond_rule.") + item, where);
            };
            const std::string enabled = cell("enabled");
            if (enabled != "true" && enabled != "false") {
                fail_schema(where, "bad-bond-rule", "_geom_bond_rule.enabled is '" + enabled + "', expected true or false");
            }
            ElementPair pair = element_pair(cell("element_1"), cell("element_2"));
            const BondRule rule{to_double(cell("min_distance"), where), to_double(cell("max_distance"), where),
                                enabled == "true"};
            if (const std::string why = bond_rule_refusal(pair, rule); !why.empty()) {
                fail_domain(where, "out-of-range", "_geom_bond_rule: " + why);
            }
            if (!declared.emplace(pair, rule).second) {
                fail_schema(where, "duplicate-bond-rule",
                            "_geom_bond_rule declares the pair " + pair.first + "-" + pair.second + " more than once");
            }
        }
        structure.geom.bond_rules = std::move(declared);
    }
}

void read_calc_method(const Block& block, Structure& structure, const std::string& where) {
    // How the structure's intensities are calculated (edi ADR-0114), absent for Rietveld. Its CIF name is read
    // too; crysta decides which tokens there are.
    const std::string* method = block.find("_structure.calc_method");
    if (method == nullptr) {
        method = block.find("_edi_structure.calc_method");
    }
    if (method != nullptr) {
        structure.calc_method = *method == "rietveld" ? std::string() : *method;
        try {
            (void)calc_method_token(structure);
        } catch (const std::exception& error) {
            fail_domain(where, "unknown-calc-method", "_structure.calc_method '" + *method + "': " + error.what());
        }
    }
}

void read_scattering_lengths(const Block& block, Structure& structure, const std::string& where) {
    // The optional declared scattering-length map (`Structure.scattering_lengths_fm`). Absent
    // means "not set" — the built-in table applies by element lookup; there is no other route
    // for the value to arrive. A duplicate element declaration fails closed rather than
    // silently letting the last row win.
    if (const auto lengths = block.rows_with("_scattering_length.type_symbol", where)) {
        std::map<std::string, double> declared;
        for (const auto& row : lengths->rows) {
            const std::string symbol =
                loop_cell(*lengths, row, "_scattering_length.type_symbol", where);
            const double length_fm =
                to_double(loop_cell(*lengths, row, "_scattering_length.length_fm", where), where);
            if (!declared.emplace(symbol, length_fm).second) {
                fail_schema(where, "duplicate-scattering-length",
                            "_scattering_length loop declares '" + symbol + "' more than once");
            }
        }
        check_deuterium_lengths(declared, where + ": the _scattering_length loop");
        structure.scattering_lengths_fm = std::move(declared);
    }
}

void read_structure_view(const Block& block, Structure& structure, const std::string& where) {
    // How the Structure view shows it, as saved: each value one its dictionary entry admits, as crysta reads it.
    std::map<std::string, std::string> view;
    for (const auto& [tag, value] : block.items) {
        if (tag.starts_with("_structure_view.")) {
            const std::string item = tag.substr(std::string_view("_structure_view.").size());
            if (const std::string why = detail::structure_view_refusal(item, value); !why.empty()) {
                fail_schema(where, "invalid-structure-view", why);
            }
            view[item] = value;
        }
    }
    structure.view = std::move(view);
}

void read_aniso_rows(const Block& block, Structure& structure, const std::string& where) {
    // The anisotropic sites' tensors, one row per anisotropic site.
    // The category's columns share the id tag's category prefix.
    const std::string aniso_id = "_atom_site_aniso.id";
    const std::string aniso_category = aniso_id.substr(0, aniso_id.rfind('.') + 1);
    block.check_tensor_loop([&aniso_category](const std::string& tag) { return tag.starts_with(aniso_category); }, aniso_id,
                            where);
    if (const auto aniso = block.rows_with(aniso_id, where)) {
        const ParameterSpec* const specs[6] = {
            &spec::atom_site_aniso_adp_11, &spec::atom_site_aniso_adp_22,
            &spec::atom_site_aniso_adp_33, &spec::atom_site_aniso_adp_12,
            &spec::atom_site_aniso_adp_13, &spec::atom_site_aniso_adp_23};
        for (const auto& row : aniso->rows) {
            AtomSiteAniso tensor;
            tensor.id = loop_cell(*aniso, row, "_atom_site_aniso.id", where);
            const std::vector<Parameter*> components = tensor.parameters();
            for (std::size_t k = 0; k < 6; ++k) {
                read_into(*components[k],
                          parse_parameter(loop_cell(*aniso, row, specs[k]->edi_names[0], where),
                                          where),
                          where);
            }
            structure.atom_site_aniso.push_back(tensor);
        }
    }
    for (const auto& tensor : structure.atom_site_aniso) {
        const AtomSite* site = nullptr;
        for (const auto& candidate : structure.atom_sites) {
            if (candidate->id.value() == tensor->id.value()) {
                site = candidate.get();
            }
        }
        if (site == nullptr) {
            fail_domain(where, "orphan-aniso-row",
                        "_atom_site_aniso row '" + tensor->id.value() + "' names no atom site");
        }
        if (!is_anisotropic_adp_type(site->adp_type.value())) {
            fail_domain(where, "aniso-row-of-isotropic-site",
                        "site '" + site->id.value() + "' has an _atom_site_aniso row but the "
                        "isotropic type '" + site->adp_type.value() + "'");
        }
    }
}

void read_mode_families(const Block& block, Structure& structure, const std::string& where,
                        const WarningSink& on_warning, const StructureTextEdit* edit, const Loop* loop) {
    // A displacive, occupancy or strain family in the `_iso_` text gives the structure its amplitude rows.
    try {
        const auto* selection = block.find(detail::kModeFamiliesKey);
        if (selection || block.find(detail::kModeReferenceKey)) {
            std::vector<std::string> listed;
            if (!selection) {
                listed = detail::infer_mode_families(structure);
            } else if (block.mark(detail::kModeFamiliesKey) != Mark::NotApplicable) {
                std::istringstream input(*selection);
                for (std::string token; input >> token;) listed.push_back(std::move(token));
            }
            if (edit) detail::suspend_text_mode_families(structure, edit->live, edit->saved, listed);
            auto result = detail::restore_mode_families(structure, listed);
            if (edit) {
                if (edit->mode_families) {
                    auto& report = *edit->mode_families;
                    report.consumed_reference = result.consumed_reference;
                    report.rebased = std::move(result.rebased);
                    // A conversion can write these uncertainties on the amplitudes instead.
                    const auto activated = [&result](std::string_view family) {
                        return std::ranges::find(result.activated, family) != result.activated.end();
                    };
                    if (activated("strain")) {
                        for (const char* tag : kCellTargetUncertainties) {
                            if (block.find(tag)) report.consumed_uncertainties.emplace_back(tag);
                        }
                    }
                    if (loop) {
                        for (const char* tag : kSiteTargetUncertainties) {
                            const bool occupancy = tag == std::string_view(kSiteTargetUncertainties.back());
                            if (activated(occupancy ? "occ" : "displ") && loop->column(tag) >= 0) {
                                report.consumed_uncertainties.emplace_back(tag);
                            }
                        }
                    }
                }
            } else {
                for (const auto& family : result.rebased) {
                    const std::string message = "The structure changed while " + family +
                        " modes were off. The edited structure is now their reference.";
                    if (on_warning) on_warning(message);
                    else std::cerr << "Warning: " << message << '\n';
                }
            }
        } else {
            if (structure_magnetic(structure)) (void)check_mode_family(structure);
            sync_mode_amplitudes(structure);
            if (edit) detail::suspend_text_mode_families(structure, edit->live, edit->saved, structure.mode_families);
        }
    } catch (const std::invalid_argument& error) {
        fail_schema(where, "mode-family-refused", std::string(detail::kModeFamiliesKey) + ": " + error.what());
    }
}

// One row of the atom site loop as a site, with the type its file declares (ADR-0027).
AtomSite site_from_row(const Loop* loop, const std::vector<std::string>& row,
                       const TypeCase& type_case, int wyckoff, int adp_type_column,
                       bool optional_target_uncertainties, const std::string& where) {
    AtomSite site;
    site.id = loop_cell(*loop, row, "_atom_site.id", where);
    site.type_symbol = in_case(type_case, loop_cell(*loop, row, "_atom_site.type_symbol", where));
    if (wyckoff >= 0) {
        site.wyckoff_letter = row[static_cast<std::size_t>(wyckoff)];
    }
    // A type IV site's saved symmetry, restored as written.
    constexpr const char* symmetry_tag = "_atom_site.signed_site_symmetry";
    if (const int symmetry = loop->column(symmetry_tag); symmetry >= 0) {
        const std::string& stated = row[static_cast<std::size_t>(symmetry)];
        if (gives_value(stated, loop->mark(row, symmetry), symmetry_tag, where)) site.signed_site_symmetry = stated;
    }
    read_into(site.fract_x,
              parse_parameter(
                  loop_cell(*loop, row, spec::atom_site_fract_x.edi_names[0], where), where),
              where);
    read_into(site.fract_y,
              parse_parameter(
                  loop_cell(*loop, row, spec::atom_site_fract_y.edi_names[0], where), where),
              where);
    read_into(site.fract_z,
              parse_parameter(
                  loop_cell(*loop, row, spec::atom_site_fract_z.edi_names[0], where), where),
              where);
    read_into(site.occupancy,
              parse_parameter(
                  loop_cell(*loop, row, spec::atom_site_occupancy.edi_names[0], where), where),
              where);
    const std::array targets{&site.fract_x, &site.fract_y, &site.fract_z, &site.occupancy};
    for (std::size_t k = 0; k < targets.size(); ++k) {
        const char* tag = kSiteTargetUncertainties[k];
        const int column = loop->column(tag);
        if (column >= 0 && loop->mark(row, column) == Mark::None) {
            read_fixed_target_uncertainty(*targets[k], row[static_cast<std::size_t>(column)], tag, where);
        } else if (optional_target_uncertainties && !targets[k]->free.get()) {
            targets[k]->uncertainty = Uncertainty::none();
        }
    }
    Parameter adp = parse_parameter(
        loop_cell(*loop, row, spec::atom_site_adp_iso.edi_names[0], where), where);
    if (adp_type_column >= 0) {
        const std::string& adp_type = row[static_cast<std::size_t>(adp_type_column)];
        if (loop->mark(row, adp_type_column) != Mark::NotApplicable && !adp_type.empty()) {
            if (!is_adp_type(adp_type)) {
                fail_domain(where, "unreadable-adp-type",
                            "_atom_site.adp_type '" + adp_type +
                                "' is not one of Biso, Uiso, Bani, Uani, beta");
            }
            site.adp_type = adp_type;
        }
    }
    read_into(site.adp_iso, adp, where);
    return site;
}

// A readable parent that does not hold the magnetic operations and has no flag is kept, flagged and reported: versions up
// to 26.20 opened and saved such a file without the flag (edi ADR-0078). Any other fault of the parent is refused by the
// acceptance rule, and `derived false` states that the parent is declared.
void keep_unfitting_parent(const Block& block, Structure& structure, const WarningSink& on_warning) {
    constexpr const char* flag = "_parent_space_group.derived";
    const auto& magnetic = structure.magnetic.get();
    if ((block.find(flag) != nullptr && !block.bare_markers.contains(flag)) || magnetic.operations.empty() ||
        !detail::declares_magnetic_parent(magnetic.parent)) {
        return;
    }
    try {
        detail::require_magnetic_parent_group(magnetic.parent);
        if (magnetic_parent_holds(structure)) return;
    } catch (const std::invalid_argument&) {
        return;
    }
    if (on_warning) {
        const auto& parent = magnetic.parent;
        on_warning(structure.name.value() + ": the parent space group " +
                   (parent.name_h_m_alt.empty() ? "No. " + parent.it_number : parent.name_h_m_alt) +
                   " does not hold the magnetic operations. It is kept and marked as derived.");
    }
    structure.magnetic.modify([](MagneticDescription& description) { description.parent.derived = "true"; });
}

Structure structure_from_block(const Block& block, const std::string& where,
                               const WarningSink& on_warning = {}, const StructureTextEdit* edit = nullptr) {
    require_edi_schema(block, where);
    refuse_superspace(block, where);
    validate_known_tags(block, where);
    // The cell, the space group and the bond search are one row each: such an item written as a loop column would be
    // dropped on read.
    for (const Loop& loop : block.loops) {
        for (const std::string& tag : loop.tags) {
            const std::string category = detail::one_row_category(tag);
            if (tag == detail::kModeFamiliesKey || tag == detail::kModeReferenceKey || category == "_cell" || category == "_space_group" ||
                category == "_geom" || category == "_structure" || tag.starts_with("_edi_cell.")) {
                fail_schema(where, "scalar-item-in-loop", tag + " is a scalar item, not a loop column");
            }
        }
    }
    Structure structure;
    structure.name = block.name;
    // A magnetic operation or centring as an item never makes a block magnetic, so it refuses (crysta's rule).
    block.refuse_items("_space_group_symop_magn_operation.xyz", where);
    block.refuse_items("_space_group_symop_magn_centering.xyz", where);
    // A magnetic block may leave `_space_group` out: its symmetry then comes from its operators,
    // held under P 1, and a save writes none (crysta's decision; edi ADR-0078).
    const bool group_omitted = block.find("_space_group.name_h_m") == nullptr &&
                               block.loop_with("_space_group_symop_magn_operation.xyz") != nullptr;
    structure.space_group.name_h_m =
        group_omitted ? std::string("P 1") : block.require("_space_group.name_h_m", where);
    // Optional ITA coordinate-system code: carried as the raw token. Absent => empty => name-only
    // resolution.
    if (const std::string* code = block.find("_space_group.coord_system_code")) {
        structure.space_group.coord_system_code = *code;
    }
    read_it_number(block, structure, where);
    read_into(structure.cell.length_a,
              parse_parameter(cell_value(block, spec::cell_length_a.edi_names[0], where), where),
              where);
    read_into(structure.cell.length_b,
              parse_parameter(cell_value(block, spec::cell_length_b.edi_names[0], where), where),
              where);
    read_into(structure.cell.length_c,
              parse_parameter(cell_value(block, spec::cell_length_c.edi_names[0], where), where),
              where);
    read_into(structure.cell.angle_alpha,
              parse_parameter(cell_value(block, spec::cell_angle_alpha.edi_names[0], where), where),
              where);
    read_into(structure.cell.angle_beta,
              parse_parameter(cell_value(block, spec::cell_angle_beta.edi_names[0], where), where),
              where);
    read_into(structure.cell.angle_gamma,
              parse_parameter(cell_value(block, spec::cell_angle_gamma.edi_names[0], where), where),
              where);
    const auto* families = block.find(detail::kModeFamiliesKey);
    for (const char* tag : kCellTargetUncertainties) {
        if (block.find(tag)) structure.fixed_target_uncertainty_companions.emplace(tag);
    }
    for (const char* tag : kSiteTargetUncertainties) {
        if (block.loop_with(tag)) structure.fixed_target_uncertainty_companions.emplace(tag);
    }
    const bool optional_target_uncertainties =
        block.find(detail::kModeReferenceKey) ||
        (families && !block.bare_markers.contains(detail::kModeFamiliesKey)) ||
        !structure.fixed_target_uncertainty_companions.empty();
    const auto axes = structure.cell.parameters();
    for (std::size_t k = 0; k < axes.size(); ++k) {
        const char* tag = kCellTargetUncertainties[k];
        if (const auto* value = block.find(tag); value && !block.bare_markers.contains(tag)) {
            read_fixed_target_uncertainty(*axes[k], *value, tag, where);
        } else if (optional_target_uncertainties && !axes[k]->free.get()) {
            axes[k]->uncertainty = Uncertainty::none();
        }
    }
    require_realizable_cell(structure.cell, where);

    read_geom(block, structure, where);

    read_calc_method(block, structure, where);

    if (const std::string* identity = block.find("_edi_crystal_identity.preserve")) {
        if (*identity != "yes") {
            fail_domain(where, "invalid-crystal-identity", "_edi_crystal_identity.preserve must be yes");
        }
        structure.preserve_crystal_identity = true;
    }

    // A Le Bail or Pawley structure needs no atoms (edi ADR-0114); a Rietveld one does.
        const auto loop = block.rows_with("_atom_site.id", where);
    const TypeCase type_case = type_case_of(block, where);
    if (loop == nullptr && !extracts_intensities(structure)) {
        fail_schema(where, "missing-atom-site-loop", "missing _atom_site loop");
    }
    // The uncertainty of a fixed coordinate or occupancy is a column of the sites' loop, under a category of its own.
    block.refuse_items(kSiteTargetUncertainties.front(), where);
    // A site keeps the type its file declares (ADR-0027): `adp_iso` is read in that type,
    // and a file that declares none is Biso. An unknown type refuses.
    const int adp_type_column = loop != nullptr ? loop->column("_atom_site.adp_type") : -1;
    const int wyckoff = loop != nullptr ? loop->column("_atom_site.wyckoff_letter") : -1;
    std::vector<std::size_t> sites_without_letter;
    const std::vector<std::vector<std::string>> no_sites;
    const auto& site_rows = loop != nullptr ? loop->rows : no_sites;
    for (std::size_t row_index = 0; row_index < site_rows.size(); ++row_index) {
        const auto& row = site_rows[row_index];
        const std::size_t index = structure.atom_sites.size();
        if (wyckoff < 0 || loop->bare_markers.contains({index, static_cast<std::size_t>(wyckoff)})) {
            sites_without_letter.push_back(index);
        }
        AtomSite site = site_from_row(loop.get(), row, type_case, wyckoff, adp_type_column,
                                      optional_target_uncertainties, where);
        structure.atom_sites.push_back(site);
    }

    read_aniso_rows(block, structure, where);
    read_magnetic(block, structure, where, type_case);
    if (!structure.magnetic->operations.empty()) structure.magnetic.modify(state_older_settings);
    // A Magnetic structure is written without `_space_group` (edi ADR-0078): its family table setting is found again
    // from its operators, else its symmetry comes from them alone. Older files also declare `_space_group`: when a
    // BNS number is given, resolve the family the same way, before applying any displacement or coordinate ties.
    if (group_omitted) {
        structure.magnetic.modify([](MagneticDescription& magnetic) { magnetic.space_group_declared = false; });
    } else {
        identify_declared_magnetic_family(structure);
    }
    if (group_omitted || !structure.magnetic->group.number_bns.empty()) {
        adopt_magnetic_family_setting(structure);
    }
    // The flag matters only for a parent that does not hold the child, which is not tested then (edi ADR-0078).
    if (structure.magnetic->parent.derived == "true" &&
        (structure.magnetic->operations.empty() || magnetic_parent_holds(structure))) {
        structure.magnetic.modify([](MagneticDescription& magnetic) { magnetic.parent.derived.clear(); });
    } else {
        keep_unfitting_parent(block, structure, on_warning);
    }
    // A BNS transform that parses names the setting: it must map the BNS standard onto the operations.
    if (!bns_transform_consistent(structure.magnetic)) {
        fail_domain(where, "inconsistent-bns-transform",
                    "the BNS transform does not map the BNS standard setting onto the magnetic operations");
    }
    if (structure.magnetic->operations.empty()) {
        for (const std::size_t index : sites_without_letter) {
            AtomSite& site = *structure.atom_sites[index];
            site.wyckoff_letter = detail::inferred_wyckoff_letter(structure, site);
        }
    }
    // An anisotropic site without a tensor row gets the tensor of its isotropic value, and every tensor loads as
    // its resolved site symmetry ties it, with adp_iso its equivalent (ADR 0027).
    add_missing_aniso_rows(structure);
    detail::assign_letters(structure);
    complete_atom_site_aniso(structure);
    // crysta's one acceptance rule for a magnetic structure, as its own load applies it.
    if (!structure.magnetic->operations.empty() || !structure.magnetic->radial_coefficients.empty()) {
        try {
            check_magnetic_acceptance(structure);
            // Tied components as crysta's load sets them; a type IV site with a saved letter is restored
            // from it.
            complete_atom_site_moments(structure, true);
        } catch (const std::invalid_argument& error) {
            fail_schema(where, "magnetic-refused", error.what());
        }
    } else {
        // A structure that holds only its propagation vectors (k chosen before its operators): each read as crysta
        // admits it, the same exact value and refusal as a typed or edited k, though no geometry is checked yet.
        for (const auto& [id, text] : structure.magnetic->propagation_vectors) {
            try {
                detail::check_propagation_vector(text, id);
            } catch (const std::invalid_argument& error) {
                fail_schema(where, "magnetic-refused", error.what());
            }
        }
    }
    if (edit && (!edit->live.mode_amplitudes.empty() || !structure.magnetic->kept_iso.empty())) {
        keep_text_targets(structure, edit->live, edit->saved);
        require_realizable_cell(structure.cell, where);
    }
    read_mode_families(block, structure, where, on_warning, edit, loop.get());

    read_scattering_lengths(block, structure, where);
    read_structure_view(block, structure, where);
    return structure;
}

// True if `tag` is present in the block as a scalar item or as a loop column. Mirrors the
// diffraction-lib shape source's `_has_tag` so the selector/body consistency check sees body fields
// whether they were written as scalars or loop columns.
bool block_has_tag(const Block& block, const std::string& tag) {
    return block.find(tag) != nullptr || block.loop_with(tag) != nullptr;
}

// The three Jorgensen-von-Dreele Lorentzian coefficients, required on a
// `tof_jorgensen_von_dreele` experiment (a truncated JvD block must fail closed rather than
// silently refine a zeroed Lorentzian). Order matches the write order and crysta's peak[7..9].
// Tag spellings sourced from the spec table: changing a spec's canonical edi name moves the
// serialized contract with it, here as everywhere.
const std::array<const char*, 3> kLorentzTags{{spec::peak_broad_lorentz_gamma_0.edi_names[0],
                                               spec::peak_broad_lorentz_gamma_1.edi_names[0],
                                               spec::peak_broad_lorentz_gamma_2.edi_names[0]}};
// An older file's experiment-level size and strain terms (ADR-0129), read into every
// linked phase's sample-broadening row.
const std::array<const char*, 4> kLegacyIsotropicTags{
    {"_microstructure.size_gauss", "_microstructure.strain_gauss", "_microstructure.size_lorentz", "_microstructure.strain_lorentz"}};

// The TCH X and Y reading `block` moved into the phases: set in the file, and 0 and fixed after reading. Only a
// file that states separate widths moves them (edi ADR-0143).
std::vector<std::pair<std::string, std::string>> moved_tch_terms(const Block& block, const ExperimentBase& experiment,
                                                                 const std::string& where) {
    std::vector<std::pair<std::string, std::string>> out;
    const auto terms = detail::legacy_tch_terms();
    const std::array<std::tuple<std::string, const OptionalParameter*, std::string>, 2> kinds{{
        {terms[0].first, &experiment.peak.broad_lorentz_x, terms[0].second},
        {terms[1].first, &experiment.peak.broad_lorentz_y, terms[1].second},
    }};
    if (experiment.effective_beam_mode() != BeamModeEnum::CONSTANT_WAVELENGTH ||
        !detail::moves_legacy_tch_widths(experiment.peak.width_model) ||
        experiment.sample_broadening.empty() ||
        !detail::has_legacy_experiment_widths(block.require("_edi.schema_version", where)) ||
        block.loop_with(detail::microstructure_structure_id_tag()) != nullptr) {
        return out;
    }
    for (const auto& [old_name, now, new_name] : kinds) {
        const std::string* token = block.find(std::string("_instrument_profile.") + old_name);
        if (token == nullptr || !*now || in_use(**now)) continue;
        out.emplace_back(old_name, new_name);
    }
    return out;
}

constexpr const char* kPeakJorgensen = "tof_jorgensen";
constexpr const char* kPeakJvd = "tof_jorgensen_von_dreele";

// ---- experiment families -----------------------------------------------------------------
//
// The closed `_peak_profile.function` token table, mirroring crysta's shipped grammar — the
// token→(kind, implemented) rows. The default CW
// profile is the TCH pseudo-Voigt. `implemented: false` means recognised-but-refused BY NAME: the
// token is a known file, not a typo, and loading it is refused naming the token.
constexpr const char* kPeakCwlDefault = "cwl_tch_pseudo_voigt";
constexpr const char* kPeakTofPseudoVoigt = "tof_pseudo_voigt";
constexpr const char* kPeakTofIkedaCarpenter = "tof_ikeda_carpenter";
constexpr const char* kBeamModeTof = "time-of-flight";
constexpr const char* kBeamModeCwl = "constant wavelength";  // WITH a space — quoted on write

struct PeakTypeRow {
    BeamModeEnum mode;
    bool implemented;
};

// Registration-live (seam 20 / I15): seeded with the shipped grammar, extended at runtime by
// edi::register_peak_type (the Python registration seam), so the loader accepts a registered
// token without a rebuild — crysta's known_peak_types() pattern, mirrored.
std::map<std::string, PeakTypeRow>& peak_type_rows() {
    static std::map<std::string, PeakTypeRow> rows{
        {kPeakJorgensen, {BeamModeEnum::TIME_OF_FLIGHT, true}},
        {kPeakJvd, {BeamModeEnum::TIME_OF_FLIGHT, true}},
        {"cwl_gaussian", {BeamModeEnum::CONSTANT_WAVELENGTH, true}},
        {"cwl_lorentzian", {BeamModeEnum::CONSTANT_WAVELENGTH, true}},
        {"cwl_pseudo_voigt", {BeamModeEnum::CONSTANT_WAVELENGTH, true}},
        {"cwl_pseudo_voigt_berar_baldinozzi", {BeamModeEnum::CONSTANT_WAVELENGTH, true}},
        {"cwl_pseudo_voigt_fcj", {BeamModeEnum::CONSTANT_WAVELENGTH, true}},
        {"cwl_tch_pseudo_voigt", {BeamModeEnum::CONSTANT_WAVELENGTH, true}},
        {"cwl_tch_pseudo_voigt_fcj", {BeamModeEnum::CONSTANT_WAVELENGTH, true}},
        {kPeakTofPseudoVoigt, {BeamModeEnum::TIME_OF_FLIGHT, true}},
        {kPeakTofIkedaCarpenter, {BeamModeEnum::TIME_OF_FLIGHT, true}},
    };
    return rows;
}

// The per-family tag registry: every CW profile requires U, V, W and the two instrument scalars, and
// the TCH pair also X, Y (crysta's required family-`cwl` rows, by profile); the forbidden set on each family is the FULL other family — a
// tag on a type that does not consume it is a hard error naming both tags (the
// `tof_jorgensen`-forbids-Lorentzian idiom, generalised; verified against crysta's loader, which
// refuses e.g. `_microstructure.size_gauss` on a CW block as family-crossing). `_peak_profile.cutoff_widths`
// is family-NEUTRAL (not a dictionary parameter row; both context builders consume it) and appears
// in neither set.
constexpr std::array<const char*, 3> kCwlPeakTags{{"_instrument_profile.broad_gauss_u", "_instrument_profile.broad_gauss_v",
                                                   "_instrument_profile.broad_gauss_w"}};
constexpr std::array<const char*, 2> kCwlLorentzTags{{"_instrument_profile.broad_lorentz_x",
                                                      "_instrument_profile.broad_lorentz_y"}};
constexpr std::array<const char*, 2> kCwlInstrumentTags{{"_instrument.setup_wavelength",
                                                         "_instrument.calib_twotheta_offset"}};
constexpr std::array<const char*, 16> kTofFamilyTags{{
    "_instrument_profile.storage_kappa",
    "_instrument_profile.rise_alpha_0", "_instrument_profile.rise_alpha_1", "_instrument_profile.decay_beta_0", "_instrument_profile.decay_beta_1",
    "_instrument_profile.broad_gauss_sigma_0", "_instrument_profile.broad_gauss_sigma_1", "_instrument_profile.broad_gauss_sigma_2",
    "_instrument_profile.broad_lorentz_gamma_0",
    "_instrument_profile.broad_lorentz_gamma_1", "_instrument_profile.broad_lorentz_gamma_2",
    "_instrument.setup_twotheta_bank",
    "_instrument.calib_d_to_tof_offset", "_instrument.calib_d_to_tof_linear",
    "_instrument.calib_d_to_tof_quadratic", "_instrument.calib_d_to_tof_reciprocal",
}};
constexpr std::array<const char*, 16> kCwlFamilyTags{{
    "_instrument_profile.broad_gauss_u", "_instrument_profile.broad_gauss_v", "_instrument_profile.broad_gauss_w", "_instrument_profile.broad_lorentz_x",
    "_instrument_profile.broad_lorentz_y", "_instrument_profile.broad_lorentz_z", "_peak_profile.mixing_eta_0", "_peak_profile.mixing_eta_1",
    "_instrument.setup_wavelength", "_instrument.calib_twotheta_offset",
    "_instrument.calib_sample_displacement", "_instrument.calib_sample_transparency",
    "_instrument.setup_polarization_coefficient", "_instrument.setup_monochromator_twotheta",
    "_instrument.setup_wavelength_2", "_instrument.setup_wavelength_2_to_1_ratio",
}};

const char* family_name(BeamModeEnum mode) {
    return mode == BeamModeEnum::CONSTANT_WAVELENGTH ? "constant-wavelength" : "time-of-flight";
}

// Resolve the experiment kind from the `_peak_profile.function` family, cross-validated against
// `_experiment_type.beam_mode` per the shipped four-case matrix: both matching
// pairs accepted; either valid beam token against the other family rejected naming BOTH tags; any
// other beam token a bad enum. An absent `beam_mode` is NOT an error (the kind comes from the
// `_peak_profile.function` family alone — how every pre-CW file loads), and an absent `_peak_profile.function` keeps the
// historical `tof_jorgensen` default.
struct ResolvedExperimentKind {
    std::string peak_type;                // the verbatim token (for error text and family checks)
    std::optional<std::string> declared;  // the token iff the block carried `_peak_profile.function`
    BeamModeEnum mode = BeamModeEnum::CONSTANT_WAVELENGTH;
    bool beam_declared = false;  // whether the block carried `_experiment_type.beam_mode`
};

ResolvedExperimentKind resolve_experiment_kind(const Block& block, const std::string& where) {
    const std::string* type_item = block.find("_peak_profile.function");
    const std::string peak_type = type_item != nullptr ? *type_item : kPeakJorgensen;
    const auto& rows = peak_type_rows();
    const auto found_row = rows.find(peak_type);
    if (found_row == rows.end()) {
        fail_schema(where, "unsupported-peak-type",
                    "unsupported _peak_profile.function '" + peak_type +
                      "' (not a shipped or registered profile token)");
    }
    const PeakTypeRow* row = &found_row->second;
    if (!row->implemented) {
        // Recognised-but-refused, by name (Fork 3 (a)): a reserved rung is a known token this build
        // cannot compute — never silently painted as the symmetric rung 0.
        fail_domain(where, "reserved-peak-type",
                    "_peak_profile.function '" + peak_type +
                        "' is a reserved profile type this build cannot compute yet");
    }
    const std::string* beam = block.find("_experiment_type.beam_mode");
    if (beam != nullptr) {
        if (*beam != kBeamModeTof && *beam != kBeamModeCwl) {
            fail_schema(where, "unknown-beam-mode",
                        "_experiment_type.beam_mode '" + *beam +
                            "' is not a known beam mode for _peak_profile.function '" + peak_type +
                          "' (expected 'time-of-flight' or 'constant wavelength')");
        }
        const BeamModeEnum beam_mode =
            *beam == kBeamModeCwl ? BeamModeEnum::CONSTANT_WAVELENGTH : BeamModeEnum::TIME_OF_FLIGHT;
        if (beam_mode != row->mode) {
            fail_domain(where, "beam-mode-contradicts-peak-type",
                        "_experiment_type.beam_mode '" + *beam +
                            "' contradicts _peak_profile.function '" + peak_type + "', which is a " +
                          std::string(family_name(row->mode)) + " profile");
        }
    }
    return {peak_type, type_item != nullptr ? std::optional<std::string>(peak_type) : std::nullopt,
            row->mode, beam != nullptr};
}

void refuse_one_row_items_in_loops(const Block& block, const std::string& where) {
    // An item of a one-row category (a peak coefficient, an instrument value) is one value. Written as a loop column it
    // would be dropped on read, and a declaration would vanish before the rules below see it.
    for (const Loop& loop : block.loops) {
        for (const std::string& tag : loop.tags) {
            const std::string category = detail::one_row_category(tag);
            if (!category.empty()) {
                fail_schema(where, (category == "_peak_profile" || category == "_instrument_profile") ? "peak-item-in-loop" : "scalar-item-in-loop",
                            tag + " is a scalar item, not a loop column");
            }
        }
    }
}

// Family crossings, both directions: a tag of the OTHER family on this block is a hard error
// naming both the tag and the selector it contradicts (verified to mirror crysta's b9aee906
// loader, whose forbidden set is the full other family — size_g/strain_g included).
void refuse_other_family_tag(const Block& block, const char* tag, const char* other_family,
                             const std::string& peak_type, const std::string& where) {
    if (block_has_tag(block, tag)) {
        fail_domain(where, "tag-of-other-family",
                    std::string("tag ") + tag + " belongs to the " + other_family +
                        " family and cannot appear with _peak_profile.function '" + peak_type + "'");
    }
}

void check_cwl_tags(const Block& block, const std::string& peak_type, const std::string& where) {
    for (const char* tag : kTofFamilyTags) {
        refuse_other_family_tag(block, tag, "time-of-flight", peak_type, where);
    }
    // Every CW profile requires U, V, W and the two `_instrument` CW scalars, the TCH pair X
    // and Y too — the same requires-idiom as the JvD Lorentzian block below. A `_peak`
    // parameter of another CW profile is refused by name with the type: each profile carries
    // only its own parameters.
    const CwlProfileSlots slots = cwl_profile_slots(peak_type);
    for (const char* tag : kCwlPeakTags) {
        if (!block_has_tag(block, tag)) {
            fail_schema(where, "missing-family-tag",
                        "_peak_profile.function '" + peak_type + "' requires " + tag);
        }
    }
    for (const char* tag : kCwlLorentzTags) {
        if (slots.lorentz_xy && !block_has_tag(block, tag)) {
            fail_schema(where, "missing-family-tag",
                        "_peak_profile.function '" + peak_type + "' requires " + tag);
        }
    }
    const auto forbid_profile = [&](const char* tag, bool carried) {
        if (!carried && block_has_tag(block, tag)) {
            fail_domain(where, "tag-of-other-profile",
                        std::string("tag ") + tag + " is not a parameter of _peak_profile.function '" +
                            peak_type + "': each profile carries only its own parameters");
        }
    };
    for (const char* tag : kCwlLorentzTags) {
        forbid_profile(tag, slots.lorentz_xy);
    }
    forbid_profile("_instrument_profile.broad_lorentz_z", slots.lorentz_xy);
    for (const char* tag : {"_peak_profile.mixing_eta_0", "_peak_profile.mixing_eta_1"}) {
        forbid_profile(tag, slots.mixing_eta);
    }
    for (const char* tag : {"_instrument_profile.asym_fcj_sl", "_instrument_profile.asym_fcj_dl"}) {
        forbid_profile(tag, slots.fcj);
    }
    for (const char* tag : {"_instrument_profile.asym_bb_a0", "_instrument_profile.asym_bb_b0", "_instrument_profile.asym_bb_a1",
                            "_instrument_profile.asym_bb_b1", "_instrument_profile.asym_bb_limit"}) {
        forbid_profile(tag, slots.beba);
    }
    for (const char* tag : kCwlInstrumentTags) {
        if (!block_has_tag(block, tag)) {
            fail_schema(where, "missing-family-tag",
                        "_peak_profile.function '" + peak_type + "' requires " + tag);
        }
    }
}

void check_tof_tags(const Block& block, const std::string& peak_type, const std::string& where) {
    for (const char* tag : kCwlFamilyTags) {
        refuse_other_family_tag(block, tag, "constant-wavelength", peak_type, where);
    }
    // Selector/body consistency for the Lorentzian block: the JvD and Ikeda-Carpenter selectors
    // require every coefficient. A plain-jorgensen block may CARRY the Lorentz tags — the canonical
    // writer emits the TOF instrument block for either profile — and the engine simply
    // does not evaluate the channel on a jorgensen profile (a bracketed Lorentz coefficient
    // on a jorgensen fit is still refused by crysta's own free-set builder, which is the
    // guard that matters).
    for (const char* tag : kLorentzTags) {
        if ((peak_type == kPeakJvd || peak_type == kPeakTofIkedaCarpenter) &&
            !block_has_tag(block, tag)) {
            fail_schema(where, "missing-family-tag",
                        "_peak_profile.function '" + peak_type + "' requires " + tag);
        }
    }
    // Ikeda-Carpenter carries kappa where the back-to-back types carry beta_1: each is refused by name on the other's types, as crysta's loader does.
    const bool ikeda_carpenter = peak_type == kPeakTofIkedaCarpenter;
    const char* const foreign = ikeda_carpenter ? "_instrument_profile.decay_beta_1" : "_instrument_profile.storage_kappa";
    if (block_has_tag(block, foreign)) {
        fail_domain(where, "tag-of-other-profile",
                    std::string("tag ") + foreign + " is not a parameter of _peak_profile.function '" +
                        peak_type + "': each profile carries only its own parameters");
    }
    if (ikeda_carpenter && !block_has_tag(block, "_instrument_profile.storage_kappa")) {
        fail_schema(where, "missing-family-tag",
                    "_peak_profile.function '" + peak_type + "' requires _instrument_profile.storage_kappa");
    }
}

// Every occurrence, not the first a lookup returns. Each scalar of the background
// declaration appears at most once and never as a loop column; a row loop names a column at
// most once; there is at most one point loop and one term loop.
void check_background_declared_once(const Block& block, const std::string& where) {
    const char* const scalars[] = {"_background.type", "_background.origin", "_background.x_min",
                                   "_background.x_max"};
    for (const char* scalar : scalars) {
        const auto count = std::count_if(block.items.begin(), block.items.end(),
                                         [scalar](const auto& item) { return item.first == scalar; });
        if (count > 1) {
            fail_schema(where, "background-declared-twice",
                        std::string(scalar) + " is declared " + std::to_string(count) + " times");
        }
    }
    int point_loops = 0;
    int term_loops = 0;
    for (const Loop& loop : block.loops) {
        for (const char* scalar : scalars) {
            if (loop.column(scalar) >= 0) {
                fail_schema(where, "background-scalar-in-loop",
                            std::string(scalar) + " is a scalar item, not a loop column");
            }
        }
        for (const char* column : {"_background.id", "_background.position", "_background.intensity",
                                   "_background.order", "_background.coef"}) {
            if (std::count(loop.tags.begin(), loop.tags.end(), column) > 1) {
                fail_schema(where, "background-column-twice",
                            std::string("a background loop names ") + column + " twice");
            }
        }
        point_loops += loop.column("_background.position") >= 0 ||
                               loop.column("_background.intensity") >= 0
                           ? 1
                           : 0;
        term_loops +=
            loop.column("_background.order") >= 0 || loop.column("_background.coef") >= 0 ? 1 : 0;
    }
    if (point_loops > 1 || term_loops > 1) {
        fail_schema(where, "background-loop-twice",
                    std::string("the background ") + (point_loops > 1 ? "points" : "terms") +
                        " are declared in more than one loop");
    }
}

// `has_other_fields`: the block holds an item of the polynomial or Chebyshev background.
void check_line_segment_background(const Block& block, bool has_other_fields,
                                   const std::string& where) {
    if (has_other_fields) {
        fail_domain(where, "background-fields-of-other-type",
                    "line-segment background cannot contain polynomial or Chebyshev fields");
    }
    // A supported line-segment body is exactly one loop declaring BOTH required columns. The
    // decoder reads the background from `loop_with("_background.position")` and pairs each row
    // with `_background.intensity` in that same loop, so a one-sided, scalar, or split-loop
    // body would otherwise be silently decoded as an empty background — a partial plausible
    // model. Reject those here so a malformed line-segment body fails closed.
    if (block.find("_background.position") != nullptr ||
        block.find("_background.intensity") != nullptr) {
        fail_schema(where, "background-not-a-loop",
                    "line-segment background must be a loop, not scalar "
                    "_background.position/_background.intensity items");
    }
    const Loop* position_loop = block.loop_with("_background.position");
    const Loop* intensity_loop = block.loop_with("_background.intensity");
    // No point loop at all is an empty background, as crysta writes and reads one.
    if (position_loop == nullptr && intensity_loop == nullptr) {
        return;
    }
    if (position_loop == nullptr || intensity_loop == nullptr) {
        fail_schema(where, "background-loop-incomplete",
                    "line-segment background requires a loop declaring both "
                    "_background.position and _background.intensity");
    }
    if (position_loop != intensity_loop) {
        fail_schema(where, "background-columns-split",
                    "line-segment background _background.position and "
                    "_background.intensity must share one loop");
    }
}

void check_background_terms(const Block& block, const std::string& background_type,
                            bool has_line_segment_fields, bool has_origin, bool has_domain,
                            const std::string& where) {
    // A term loop declaring both columns, and only this type's constants — the polynomial its
    // origin, the Chebyshev series its domain.
    const bool polynomial = background_type == "polynomial";
    if (has_line_segment_fields) {
        fail_domain(where, "background-fields-of-other-type",
                    background_type + " background cannot contain line-segment fields");
    }
    if (block.find("_background.order") != nullptr || block.find("_background.coef") != nullptr) {
        fail_schema(where, "background-not-a-loop",
                    background_type + " background must be a loop, not scalar "
                                      "_background.order/_background.coef items");
    }
    const Loop* order_loop = block.loop_with("_background.order");
    const Loop* coef_loop = block.loop_with("_background.coef");
    if (order_loop == nullptr || coef_loop == nullptr) {
        fail_schema(where, "background-loop-incomplete",
                    background_type + " background requires a loop declaring both "
                                      "_background.order and _background.coef");
    }
    if (order_loop != coef_loop) {
        fail_schema(where, "background-columns-split",
                    background_type + " background _background.order and _background.coef "
                                      "must share one loop");
    }
    if (polynomial ? has_domain : has_origin) {
        fail_domain(where, "background-fields-of-other-type",
                    polynomial ? "polynomial background cannot declare the Chebyshev domain "
                                 "_background.x_min/_background.x_max"
                               : "chebyshev background cannot declare the polynomial "
                                 "_background.origin");
    }
    // An automatic estimate derives an absent origin or domain end from the data on its first
    // calculation (ADR-0040), so only a manual background must declare them.
    const std::string* estimate_mode = block.find("_background_estimate.mode");
    const bool derived = estimate_mode != nullptr && *estimate_mode == "auto";
    const char* const required[] = {"_background.origin", "_background.x_min", "_background.x_max"};
    for (const char* tag : polynomial ? std::span(required, 1) : std::span(required + 1, 2)) {
        if (!derived && block.find(tag) == nullptr) {
            fail_schema(where, "missing-background-constant",
                        background_type + " background requires " + tag);
        }
    }
}

// Enforce the .edi implementation selectors before decoding an experiment body — the per-family
// tag registry, generalising the hard-coded JvD/Lorentz check: required / forbidden tag sets are
// per experiment family, a family crossing is a hard error naming both tags, and one background
// implementation (line-segment) is shared by both families. An unknown or reserved
// `_peak_profile.function` was already refused by resolve_experiment_kind; a selector/body mismatch here fails
// closed rather than returning a plausible model — the packet's fail-closed format-detection
// contract and diffraction-lib's edi/serialize.py `_validate_selector_body_consistency` shape,
// restricted to the implementations edi-core reads.
void validate_experiment_selectors(const Block& block, const std::string& peak_type,
                                   BeamModeEnum mode, const std::string& where) {
    refuse_one_row_items_in_loops(block, where);
    if (mode == BeamModeEnum::CONSTANT_WAVELENGTH) {
        check_cwl_tags(block, peak_type, where);
    } else {
        check_tof_tags(block, peak_type, where);
    }

    check_background_declared_once(block, where);
    const std::string* background_type = block.find("_background.type");
    const bool has_line_segment_fields =
        block_has_tag(block, "_background.position") || block_has_tag(block, "_background.intensity");
    const bool has_chebyshev_fields =
        block_has_tag(block, "_background.order") || block_has_tag(block, "_background.coef");
    // The polynomial's origin and the Chebyshev domain.
    const bool has_origin = block_has_tag(block, "_background.origin");
    const bool has_domain = block_has_tag(block, "_background.x_min") || block_has_tag(block, "_background.x_max");
    if (background_type == nullptr) {
        if (has_line_segment_fields || has_chebyshev_fields || has_origin || has_domain) {
            fail_schema(where, "missing-background-selector",
                        "background fields require an explicit _background.type selector");
        }
        return;
    }
    if (*background_type == "line-segment") {
        check_line_segment_background(block, has_chebyshev_fields || has_origin || has_domain, where);
    } else if (*background_type == "chebyshev" || *background_type == "polynomial") {
        check_background_terms(block, *background_type, has_line_segment_fields, has_origin, has_domain,
                               where);
    } else {
        fail_schema(where, "unknown-background-type",
                    "unknown _background.type selector '" + *background_type + "'");
    }
}

// ---- embedded measured data ---------------------------------------------------------------

constexpr const char* kDataCategory = "_data.";
constexpr const char* kDataTof = "_data.time_of_flight";
constexpr const char* kDataTwoTheta = "_data.two_theta";
constexpr const char* kDataIntensity = "_data.intensity_meas";
constexpr const char* kDataSigma = "_data.intensity_meas_su";

// The measured-data axis column is per family: degrees 2theta for a
// `cwl-*` experiment, microseconds TOF for a `tof-*` one.
const char* data_axis_tag(BeamModeEnum mode) {
    return mode == BeamModeEnum::CONSTANT_WAVELENGTH ? kDataTwoTheta : kDataTof;
}

// Discover the embedded measured loop by the `_data.*` CATEGORY, never by one required member.
//
// Discovering through `_data.time_of_flight` alone made that one tag a silent sentinel: a loop
// declaring `_data.intensity_meas`/`_data.intensity_meas_su` but omitting or misspelling the TOF
// column was not recognized as a `_data` loop at all, so a malformed pattern was reported as "no
// embedded data" — silently accepted as data-less and misdiagnosed by the completeness check.
// Category discovery makes every required column checkable in both modes.
//
// Columns split across two `_data` loops are rejected rather than half-read, on the same reasoning
// as the line-segment background above: the decoder pairs cells within ONE loop, so a split body
// would otherwise decode into a plausible-but-wrong pattern.
const Loop* find_data_loop(const Block& block, const std::string& where) {
    const Loop* found = nullptr;
    for (const Loop& loop : block.loops) {
        const bool declares_data =
            std::any_of(loop.tags.begin(), loop.tags.end(), [](const std::string& tag) {
                return tag.rfind(kDataCategory, 0) == 0;  // prefix test
            });
        if (!declares_data) {
            continue;
        }
        if (found != nullptr) {
            fail_schema(where, "data-columns-split",
                        "_data columns are split across multiple loops; the measured "
                        "pattern must be declared in one loop");
        }
        found = &loop;
    }
    return found;
}

// Parse the embedded `_data.*` measured loop, or return nullopt if the block declares none.
//
// Column mapping is TAG-DRIVEN, never positional: the acceptance vehicle's header order is
// (time_of_flight, id, intensity_meas, intensity_meas_su), so the physical columns sit at indices
// 0/2/3 and a positional reader would silently take `_data.id` as the intensity. `_data.id` is read
// past and ignored, exactly as the reference loader does — it is a row ordinal, not a measurement.
//
// Extra `_data.*` columns are TOLERATED (the reference treats `_data` as an unmodelled category, so
// rejecting them would refuse projects it happily fits). The one place this is deliberately STRICTER
// than the reference is an empty loop: a header with zero rows parses there and yields a zero-point
// fit that looks successful, which is the single most dangerous failure this task exists to remove.
std::optional<PdDataBase> parse_measured_data(const Block& block, BeamModeEnum mode,
                                                   const std::string& where) {
    const Loop* loop = find_data_loop(block, where);
    if (loop == nullptr) {
        return std::nullopt;  // genuinely no `_data` loop — the only data-less case
    }
    const char* axis = data_axis_tag(mode);
    // I13 at the file boundary: a block carrying BOTH axis tags (in any form — column or
    // scalar) is ambiguous about which axis the data means, and refuses rather than letting
    // the beam mode silently pick one.
    const char* other_axis = mode == BeamModeEnum::CONSTANT_WAVELENGTH ? kDataTof : kDataTwoTheta;
    if (block_has_tag(block, other_axis)) {
        fail_domain(where, "ambiguous-measured-axis",
                    "ambiguous measured axis — the block carries both " +
                      std::string(kDataTwoTheta) + " and " + kDataTof +
                      "; exactly one axis must be declared");
    }
    // A CIF whose intensities were not read, which the report says, leaves its positions alone: no measured pattern.
    if (block.from_cif && loop->column(kDataIntensity) < 0 && loop->column(kDataSigma) < 0) return std::nullopt;
    for (const char* tag : {axis, kDataIntensity, kDataSigma}) {
        if (loop->column(tag) < 0) {
            fail_schema(where, "missing-data-column",
                        std::string("_data loop is missing required column ") + tag);
        }
    }
    if (loop->rows.empty()) {
        fail_schema(where, "empty-data-loop", "_data loop declares columns but has no rows");
    }
    // The columns are built here and assigned once (a column takes whole writes).
    std::vector<double> axis_values;
    std::vector<std::string> axis_text;
    std::vector<double> intensity_meas;
    std::vector<double> intensity_meas_su;
    axis_values.reserve(loop->rows.size());
    axis_text.reserve(loop->rows.size());
    intensity_meas.reserve(loop->rows.size());
    intensity_meas_su.reserve(loop->rows.size());
    // An excluded row has no calculated or background value and writes `.` there, with its real
    // d-spacing (ADR-0044); an older file's `0.` would read as a real zero.
    const int status_column = loop->column("_data.calc_status");
    std::size_t row_number = 0;
    for (const std::vector<std::string>& row : loop->rows) {
        ++row_number;
        if (status_column >= 0 && row[static_cast<std::size_t>(status_column)] == "excl") {
            for (const char* tag : {"_data.intensity_calc", "_data.intensity_bkg"}) {
                const int column = loop->column(tag);
                if (column < 0) continue;
                refuse_quoted_mark(row[static_cast<std::size_t>(column)], loop->mark(row, column), tag, where);
                if (loop->mark(row, column) != Mark::NotApplicable) {
                    fail_schema(where, "excluded-row-value",
                                "_data row " + std::to_string(row_number) + " is excluded but has " + tag +
                                    " '" + row[static_cast<std::size_t>(column)] +
                                    "'; an excluded row writes '.' there");
                }
            }
            const int d_column = loop->column("_data.d_spacing");
            if (d_column >= 0) {
                const std::string& d = row[static_cast<std::size_t>(d_column)];
                refuse_quoted_mark(d, loop->mark(row, d_column), "_data.d_spacing", where);
                if (loop->mark(row, d_column) != Mark::NotApplicable && !(to_double(d, where) > 0.0)) {
                    fail_schema(where, "excluded-row-value",
                                "_data row " + std::to_string(row_number) + " is excluded but has _data.d_spacing '" +
                                    d + "'; an excluded row writes its d-spacing there");
                }
            }
        }
        const double sigma = to_double(loop_cell(*loop, row, kDataSigma, where), where);
        axis_text.push_back(loop_cell(*loop, row, axis, where));
        axis_values.push_back(to_double(axis_text.back(), where));
        intensity_meas.push_back(to_double(loop_cell(*loop, row, kDataIntensity, where), where));
        intensity_meas_su.push_back(sigma);
    }
    // ADR-0126: a tiny uncertainty marks a point that was not measured, as a zero does, and a
    // negative one or a column of nothing usable gives way to the square root of the intensity.
    if (const std::string note =
            detail::judge_written_uncertainties(intensity_meas, intensity_meas_su);
        !note.empty() && listed_term_messages != nullptr) {
        listed_term_messages->push_back("experiment '" + block.name + "': " + note);
    }
    PdDataBase data;
    // The mode-named axis: engage exactly the axis this experiment's beam mode names.
    (mode == BeamModeEnum::CONSTANT_WAVELENGTH ? data.two_theta : data.time_of_flight) =
        std::move(axis_values);
    data.axis_text = std::make_shared<const std::vector<std::string>>(std::move(axis_text));
    data.intensity_meas = std::move(intensity_meas);
    data.intensity_meas_su = std::move(intensity_meas_su);
    return data;
}

// ADR-0040: the `_background_estimate` settings. A blank (absent, `.` or `?`) item is the default; any other
// value is checked as the Python setters check it.
// ADR-0054: an experiment's description, each item as declared: `1d` the only
// dimensionality, `unpolarised` the polarisation of a neutron experiment and `.` that of an X-ray
// one, the instrument and facility any text (`?` an unknown one).
// ADR-0129: a token item checked against crysta's dictionary options; false when the block does not declare it.
bool read_token(const Block& block, const char* uid, const char* tag, std::string& into, const std::string& where) {
    const std::string* value = block.find(tag);
    if (value == nullptr) return false;
    std::string known;
    for (const DisplayOption& option : options(uid)) {
        if (option.token == *value) {
            into = *value;
            return true;
        }
        known += (known.empty() ? "" : ", ") + option.token;
    }
    fail_schema(where, "unknown-token", std::string(tag) + " '" + *value + "' is not one of " + known);
    return false;
}

// ADR-0129: the TCH Z, the crossover law's items and the corrections, each family engaged whole (absent items 0).
// A family the experiment does not carry is refused by its first declared item; crysta checks the rest (a correction
// needs a file, the crossover's zero quadratic and rates) when it builds.
template <class Owner, std::size_t N>
void engage_families(const Block& block, Owner& owner, const std::array<detail::ResolutionSlot<Owner>, N>& slots,
                     const std::set<detail::ResolutionFamily>& carried, const std::string& where) {
    std::set<detail::ResolutionFamily> engaged;
    for (const auto& slot : slots) {
        if (!block_has_tag(block, slot.tag)) continue;
        if (!carried.contains(slot.family)) {
            fail_schema(where, "not-carried", std::string(slot.tag) + " is not an item of this experiment's peak "
                                                                    "type, beam mode or calibration law");
        }
        engaged.insert(slot.family);
    }
    // A correction category is engaged whole: declaring one TOF correction engages the crossover ones too.
    if (engaged.contains(detail::ResolutionFamily::CorrectionTof) && carried.contains(detail::ResolutionFamily::CorrectionCrossover)) {
        engaged.insert(detail::ResolutionFamily::CorrectionCrossover);
    }
    if (engaged.contains(detail::ResolutionFamily::CorrectionCrossover)) engaged.insert(detail::ResolutionFamily::CorrectionTof);
    if (carried.contains(detail::ResolutionFamily::Crossover)) engaged.insert(detail::ResolutionFamily::Crossover);
    for (const auto& slot : slots) {
        if (!engaged.contains(slot.family)) continue;
        std::optional<Parameter> found = find_spec_parameter(block, *slot.spec, where);
        if (!found) {
            found = Parameter{};
            found->value = 0.0;
            found->spec = slot.spec;
        }
        owner.*slot.field = std::move(found);
    }
}

void read_resolution_items(const Block& block, ExperimentBase& experiment, bool tof, const std::string& where) {
    std::set<detail::ResolutionFamily> carried;
    if (tof) {
        carried.insert(detail::ResolutionFamily::CorrectionTof);
        if (experiment.instrument.calib_d_to_tof_law == "crossover") {
            carried.insert(detail::ResolutionFamily::Crossover);
            carried.insert(detail::ResolutionFamily::CorrectionCrossover);
        }
    } else {
        carried.insert(detail::ResolutionFamily::CorrectionCwl);
    }
    engage_families(block, experiment.peak, detail::peak_resolution_slots(), carried, where);
    engage_families(block, experiment.instrument, detail::instrument_resolution_slots(), carried, where);
}

// ADR-0129: the instrument resolution's laws, its table and the instrument file it came from. crysta checks the
// table's columns and order and the file's items against the experiment when it builds.
void read_instrument_resolution(const Block& block, ExperimentBase& experiment, bool tof, const std::string& where) {
    if (read_token(block, "instrument_profile.broad_gauss_law", "_instrument_profile.broad_gauss_law", experiment.peak.gauss_law, where) && tof) {
        fail_schema(where, "cw-item-on-tof", "_instrument_profile.broad_gauss_law belongs to a constant-wavelength experiment");
    }
    if (read_token(block, "instrument_profile.broad_lorentz_law", "_instrument_profile.broad_lorentz_law", experiment.peak.lorentz_law, where) && tof) {
        fail_schema(where, "cw-item-on-tof", "_instrument_profile.broad_lorentz_law belongs to a constant-wavelength experiment");
    }
    if (read_token(block, "instrument.calib_d_to_tof_law", "_instrument.calib_d_to_tof_law",
                   experiment.instrument.calib_d_to_tof_law, where) &&
        !tof) {
        fail_schema(where, "tof-item-on-cw", "_instrument.calib_d_to_tof_law belongs to a time-of-flight experiment");
    }
    read_token(block, "instrument_profile.kind", "_instrument_profile.kind", experiment.peak.resolution_kind, where);
    for (const auto& item : block.items) {
        if (item.first.starts_with("_instrument_profile_table."))
            fail_schema(where, "table-not-a-loop", "_instrument_profile_table is a loop of knots");
    }
    // The ids are ordinal by default and then not written, so the loop is found by any of its columns. A block holds
    // one table loop, whose columns are the beam mode's (crysta's read_peak_table), so what is read is what is checked.
    const Loop* table = nullptr;
    for (const Loop& loop : block.loops) {
        if (!std::any_of(loop.tags.begin(), loop.tags.end(), [](const std::string& tag) { return tag.starts_with("_instrument_profile_table."); }))
            continue;
        if (table != nullptr) fail_schema(where, "table-loops", "a block holds one _instrument_profile_table loop");
        table = &loop;
    }
    if (table != nullptr) {
        const std::vector<std::string> required =
            tof ? std::vector<std::string>{"d_spacing", "broad_gauss_variance", "broad_lorentz_fwhm", "rise_alpha", "decay_beta"}
                : std::vector<std::string>{"two_theta", "broad_gauss_fwhm", "broad_lorentz_fwhm"};
        for (const std::string& tag : table->tags) {
            constexpr std::string_view prefix = "_instrument_profile_table.";
            const auto name = std::string_view(tag).substr(tag.starts_with(prefix) ? prefix.size() : 0);
            if (!tag.starts_with(prefix) ||
                (name != "id" && name != "centre_shift" && std::find(required.begin(), required.end(), name) == required.end()))
                fail_schema(where, "table-column", tag + " is not a column of a " +
                                                       (tof ? "time-of-flight" : "constant-wavelength") + " resolution table");
        }
        // Every column the beam mode reads is required (crysta's read_peak_table): a missing one is never a column
        // of zeros.
        std::string missing;
        for (const std::string& name : required) {
            if (table->column("_instrument_profile_table." + name) >= 0) continue;
            if (auto* deferred = detail::DeferInstrumentCheck::current()) {
                deferred->missing_columns.push_back("_instrument_profile_table." + name);
            } else {
                missing += (missing.empty() ? "" : ", ") + std::string("_instrument_profile_table.") + name;
            }
        }
        if (!missing.empty()) fail_schema(where, "table-column", "the _instrument_profile_table loop has no " + missing + " column");

        std::vector<std::shared_ptr<PeakTableRow>> rows;
        for (const auto& cells : table->rows) {
            auto row = std::make_shared<PeakTableRow>();
            if (table->column("_instrument_profile_table.id") >= 0) row->id = loop_cell(*table, cells, "_instrument_profile_table.id", where);
            const auto cell = [&](detail::Written<double>& into, const char* tag) {
                if (table->column(tag) >= 0) into = to_double(loop_cell(*table, cells, tag, where), where);
            };
            cell(row->two_theta, "_instrument_profile_table.two_theta");
            cell(row->d_spacing, "_instrument_profile_table.d_spacing");
            cell(row->broad_gauss_fwhm, "_instrument_profile_table.broad_gauss_fwhm");
            cell(row->broad_gauss_variance, "_instrument_profile_table.broad_gauss_variance");
            cell(row->broad_lorentz_fwhm, "_instrument_profile_table.broad_lorentz_fwhm");
            cell(row->rise_alpha, "_instrument_profile_table.rise_alpha");
            cell(row->decay_beta, "_instrument_profile_table.decay_beta");
            cell(row->centre_shift, "_instrument_profile_table.centre_shift");
            rows.push_back(std::move(row));
        }
        try {
            experiment.peak_table.assign(std::move(rows));
        } catch (const std::invalid_argument& error) {
            fail_domain(where, "duplicate-id", error.what());
        }
    }
    if (const std::string* name = block.find("_instrument_file.name")) experiment.instrument_file_name = *name;
    if (const std::string* format = block.find("_instrument_file.format")) experiment.instrument_file_format = *format;
    if (const std::string* bank = block.find("_instrument_file.bank")) experiment.instrument_file_bank = *bank;
    if (const std::string* note = block.find("_instrument_file.note")) experiment.instrument_file_note = *note;
    if (const Loop* supplied = block.loop_with("_instrument_file_item.tag"); supplied != nullptr) {
        std::vector<std::shared_ptr<InstrumentFileItem>> rows;
        for (const auto& cells : supplied->rows) {
            auto row = std::make_shared<InstrumentFileItem>();
            if (supplied->column("_instrument_file_item.id") >= 0) {
                row->id = loop_cell(*supplied, cells, "_instrument_file_item.id", where);
            }
            row->tag = loop_cell(*supplied, cells, "_instrument_file_item.tag", where);
            // An instrument file supplies instrument terms only, and never a zero offset (ADR-0129, I7).
            const std::string& tag = row->tag.value();
            if (!detail::is_instrument_dictionary_tag(tag)) {
                fail_domain(where, "instrument-file-item", "_instrument_file_item.tag '" + tag + "' is not an instrument item");
            }
            if (is_zero_offset_tag(tag)) {
                fail_domain(where, "instrument-file-item",
                            "_instrument_file_item.tag '" + tag + "' is a zero offset, which an instrument file never supplies");
            }
            if (supplied->column("_instrument_file_item.value") >= 0) {
                row->value = loop_cell(*supplied, cells, "_instrument_file_item.value", where);
            }
            rows.push_back(std::move(row));
        }
        try {
            experiment.instrument_file_items.assign(std::move(rows));
        } catch (const std::invalid_argument& error) {
            fail_domain(where, "duplicate-id", error.what());
        }
    } else if (block_has_tag(block, "_instrument_file_item.tag")) {
        fail_schema(where, "file-items-not-a-loop", "_instrument_file_item is a loop of the file's items");
    }
    block.refuse_items("_instrument_file_item.tag", where);
    // An older project locked an experiment's own instrument terms as items without a file name.
    if (experiment.instrument_file_name.empty()) {
        if (!experiment.instrument_file_items.empty() && block.find("_instrument_file.locked") == nullptr) {
            fail_schema(where, "missing-required-tag", "_instrument_file_item needs _instrument_file.name");
        }
        experiment.instrument_file_items.assign({});
    }
    if (experiment.instrument_file_name.empty() &&
        (!experiment.instrument_file_format.empty() || !experiment.instrument_file_bank.empty() ||
         !experiment.instrument_file_note.empty())) {
        fail_schema(where, "missing-required-tag", "_instrument_file.format, .bank and .note need _instrument_file.name");
    }
    read_resolution_items(block, experiment, tof, where);
}

// Where an experiment's data comes from (crysta's linked-data ADR, ADR-0130). The two counts are whole numbers so a
// save writes back what was read; what the tags mean together is checked by ambiguous_data_source.
void read_data_source(const Block& block, ExperimentBase& experiment, const std::string& where) {
    const auto text = [&block](const char* tag) {
        const std::string* value = block.find(tag);
        return value == nullptr ? std::string() : *value;
    };
    const auto count = [&](const char* tag) -> std::optional<std::uint64_t> {
        const std::string* value = block.find(tag);
        if (value == nullptr) return std::nullopt;
        std::uint64_t number = 0;
        const auto [end, error] = std::from_chars(value->data(), value->data() + value->size(), number);
        if (error != std::errc() || end != value->data() + value->size())
            throw IoError(where + ": " + tag + " is '" + *value + "', not a whole number");
        return number;
    };
    experiment.data_file = text("_data_source.file_name");
    experiment.data_path = text("_data_source.path");
    experiment.collection_id = text("_data_source.collection_id");
    // A SHA-256 is hexadecimal in any case on file and kept, and so written again, in lowercase.
    const auto digest = [&](const char* tag) {
        std::string value = text(tag);
        return ascii_lower(std::move(value));
    };
    experiment.data_digest = digest("_data_source.digest");
    experiment.data_url = text("_data_source.url");
    experiment.data_bytes = count("_data_source.bytes");
    experiment.data_blocks_digest = digest("_data_source.blocks_digest");
    experiment.data_blocks = text("_data_source.blocks");
    experiment.data_member = text("_data_source.member");
    experiment.data_file_count = count("_data_source.file_count");
}

void read_description(const Block& block, ExperimentBase& experiment, const std::string& where) {
    if (const std::string* dimensionality = block.find("_experiment_type.dimensionality")) {
        if (*dimensionality != "1d") {
            fail_schema(where, "unknown-dimensionality",
                        "_experiment_type.dimensionality '" + *dimensionality + "' is not a known token (expected '1d')");
        }
        experiment.experiment_type.dimensionality = *dimensionality;
    }
    if (const std::string* polarisation = block.find("_experiment_type.polarisation")) {
        const bool xray = experiment.experiment_type.effective_radiation_probe() == RadiationProbeEnum::XRAY;
        const Mark mark = block.mark("_experiment_type.polarisation");
        refuse_quoted_mark(*polarisation, mark, "_experiment_type.polarisation", where);
        if (xray ? mark != Mark::NotApplicable : *polarisation != "unpolarised") {
            fail_schema(where, "unknown-polarisation",
                        "_experiment_type.polarisation '" + *polarisation + "' does not fit " +
                            (xray ? "an X-ray experiment (expected '.')" : "a neutron experiment (expected 'unpolarised')"));
        }
        experiment.experiment_type.polarisation = *polarisation;
    }
    if (const std::string* name = block.find("_instrument.name")) {
        experiment.instrument.name = *name;
    }
    if (const std::string* facility = block.find("_instrument.facility")) {
        experiment.instrument.facility = *facility;
    }
}

// The experiment's weight in a joint fit, given in its own file, as crysta reads it. The analysis's weights are read
// later and win.
void read_dataset_weight(const Block& block, ExperimentBase& experiment, const std::string& where) {
    if (block.loop_with("_joint_fit.weight") != nullptr) {
        fail_schema(where, "scalar-item-in-loop", "_joint_fit.weight is a scalar item, not a loop column");
    }
    const std::string* weight = block.find("_joint_fit.weight");
    if (weight == nullptr) return;
    if (const std::string* id = block.find("_joint_fit.experiment_id"); id != nullptr && *id != block.name) {
        fail_schema(where, "weight-of-another-experiment",
                    "_joint_fit.weight is given for the experiment '" + *id + "', not for '" + block.name + "'");
    }
    experiment.dataset_weight = parse_parameter(*weight, where).value.get();
}

void read_background_estimate(const Block& block, ExperimentBase& experiment, const std::string& where) {
    const auto item = [&block, &where](const char* tag) -> std::optional<std::string> {
        const std::string* value = block.find(tag);
        if (value == nullptr || !gives_value(*value, block.mark(tag), tag, where)) {
            return std::nullopt;
        }
        return *value;
    };
    const auto refuse = [&where](const char* tag, const std::string& value, const char* need) {
        throw IoError(std::string(tag) + " is '" + value + "' (need " + need + "): " + where);
    };
    const auto positive = [&](const char* tag) -> std::optional<double> {
        const std::optional<std::string> value = item(tag);
        if (!value) {
            return std::nullopt;
        }
        double number = 0.0;
        if (detail::read_number(*value, number) != detail::NumberToken::ok || !(number > 0.0)) {
            refuse(tag, *value, "a positive number");
        }
        return number;
    };
    if (const std::optional<std::string> mode = item("_background_estimate.mode")) {
        if (*mode != "manual" && *mode != "auto") {
            refuse("_background_estimate.mode", *mode, "manual or auto");
        }
        experiment.background_estimate_mode = *mode;
    }
    if (const std::optional<std::string> method = item("_background_estimate.method")) {
        const std::vector<std::string> methods = background_estimator_methods();
        if (std::find(methods.begin(), methods.end(), *method) == methods.end()) {
            refuse("_background_estimate.method", *method, "auto, snip, arpls or fabc");
        }
        experiment.background_estimate_method = *method;
    }
    // Then the setters' checks: finite, and a width every window computed from it can hold.
    const auto setting = [&](const char* tag, const auto& set) {
        try {
            set();
        } catch (const std::invalid_argument& error) {
            throw IoError(std::string(tag) + ": " + error.what() + ": " + where);
        }
    };
    const std::optional<double> width = positive("_background_estimate.width");
    setting("_background_estimate.width", [&] { set_background_estimate_width(experiment, width); });
    const std::optional<double> smoothness = positive("_background_estimate.smoothness");
    setting("_background_estimate.smoothness",
            [&] { set_background_estimate_smoothness(experiment, smoothness); });
    const std::optional<double> tolerance = positive("_background_estimate.tolerance");
    setting("_background_estimate.tolerance", [&] { set_background_estimate_tolerance(experiment, tolerance); });
    if (const std::optional<std::string> in_peaks = item("_background_estimate.in_peaks")) {
        if (*in_peaks != "move" && *in_peaks != "drop") {
            refuse("_background_estimate.in_peaks", *in_peaks, "move or drop");
        }
        experiment.background_estimate_in_peaks = *in_peaks;
    }
    if (const std::optional<std::string> n_points = item("_background_estimate.n_points")) {
        char* end = nullptr;
        const long long count = std::strtoll(n_points->c_str(), &end, 10);
        if (end == n_points->c_str() || *end != '\0' || count < 2 || count > std::numeric_limits<int>::max()) {
            refuse("_background_estimate.n_points", *n_points, "an integer of at least 2");
        }
        experiment.background_estimate_n_points = static_cast<int>(count);
    }
    if (const std::optional<std::string> max_terms = item("_background_estimate.max_terms")) {
        char* end = nullptr;
        const long long count = std::strtoll(max_terms->c_str(), &end, 10);
        if (end == max_terms->c_str() || *end != '\0' || count < 1 || count > 30) {
            refuse("_background_estimate.max_terms", *max_terms, "an integer from 1 to 30");
        }
        experiment.background_estimate_max_terms = static_cast<int>(count);
    }
    // auto, subtract or ignore; a file saved when the item was a boolean reads true as subtract and false as ignore.
    if (const std::optional<std::string> use_model = item("_background_estimate.use_model")) {
        const std::string choice = *use_model == "true" ? "subtract" : *use_model == "false" ? "ignore" : *use_model;
        if (choice != "auto" && choice != "subtract" && choice != "ignore") {
            refuse("_background_estimate.use_model", *use_model, "auto, subtract or ignore");
        }
        experiment.background_estimate_use_model = choice;
    }
    // What the points came from and were; settle_loaded_background_estimate reads them once the points are loaded.
    const auto digest = [&](const char* tag) -> std::uint64_t {
        const std::optional<std::string> value = item(tag);
        if (!value) {
            return 0;
        }
        try {
            return parse_background_digest(*value);
        } catch (const std::invalid_argument&) {
            refuse(tag, *value, "16 lowercase hex digits");
        }
        return 0;
    };
    experiment.background_estimate_inputs = digest("_background_estimate.inputs_digest");
    experiment.background_estimate_points = digest("_background_estimate.points_digest");
}

// The `_linked_structure` rows of a powder or a single crystal: every row a linked structure with its scale and an
// optional enabled flag (absent = taking part).
// A name its saved file can carry (persistable_name): subscript and superscript digits become digits (Fe₂P₂O becomes
// Fe2P2O; the code points are written as numbers, as none of them is shown) and every other character outside ASCII letters, digits, `_` and `-` becomes `_`. A name that still cannot
// be saved, such as a reserved device name, is returned as it was, for the save to refuse by name.
std::string savable_name(const std::string& name) {
    if (persistable_name(name)) {
        return name;
    }
    std::string result;
    for (std::size_t index = 0; index < name.size();) {
        const auto lead = static_cast<unsigned char>(name[index]);
        const std::size_t length = lead < 0x80 ? 1 : lead >= 0xf0 ? 4 : lead >= 0xe0 ? 3 : lead >= 0xc0 ? 2 : 1;
        char32_t code = length == 1 ? lead : lead & (0x7f >> length);
        for (std::size_t next = 1; next < length && index + next < name.size(); ++next) {
            code = (code << 6) | (static_cast<unsigned char>(name[index + next]) & 0x3f);
        }
        index += length;
        if (code >= char32_t{0x2080} && code <= char32_t{0x2089}) {
            result += static_cast<char>('0' + (code - char32_t{0x2080}));
        } else if (code == char32_t{0x2070} || (code >= char32_t{0x2074} && code <= char32_t{0x2079})) {
            result += static_cast<char>('0' + (code - char32_t{0x2070}));
        } else if (code == char32_t{0x00b9} || code == char32_t{0x00b2} || code == char32_t{0x00b3}) {
            result += code == char32_t{0x00b9} ? '1' : code == char32_t{0x00b2} ? '2' : '3';
        } else if ((code >= 'a' && code <= 'z') || (code >= 'A' && code <= 'Z') || (code >= '0' && code <= '9') ||
                   code == '_' || code == '-') {
            result += static_cast<char>(code);
        } else {
            result += '_';
        }
    }
    return persistable_name(result) ? result : name;
}

// A structure the app reads from a file can always be saved under its name (savable_name); the rename is reported.
std::vector<std::shared_ptr<LinkedStructure>> read_linked_structures(const Block& block, const std::string& where) {
    const auto linked = block.rows_with("_linked_structure.structure_id", where);
    std::vector<std::shared_ptr<LinkedStructure>> links;
    if (linked == nullptr) return links;
    for (const std::vector<std::string>& row : linked->rows) {
        auto link = std::make_shared<LinkedStructure>();
        link->structure_id = loop_cell(*linked, row, "_linked_structure.structure_id", where);
        read_into(link->scale,
                  parse_parameter(loop_cell(*linked, row, spec::linked_structure_scale.edi_names[0], where),
                                  where),
                  where);
        if (linked->column("_linked_structure.enabled") >= 0) {
            const std::string token = loop_cell(*linked, row, "_linked_structure.enabled", where);
            if (token != "true" && token != "false") {
                fail_schema(where, "invalid-linked-structure-enabled",
                            "_linked_structure.enabled is '" + token + "', expected true or false");
            }
            link->enabled = token == "true";
        }
        const std::string profile_tag = "_linked_structure.fixed_peak_profile";
        if (linked->column(profile_tag) >= 0) {
            try {
                link->fixed_peak_profile =
                    detail::format_fixed_peak_profile(
                        detail::parse_fixed_peak_profile(loop_cell(*linked, row, profile_tag, where)));
            } catch (const std::invalid_argument& error) {
                fail_schema(where, "invalid-fixed-peak-profile", error.what());
            }
        }
        // The magnetic d limit: automatic unless the row says manual, with its d in Å, or full, with no limit.
        const auto linked_value = [&](const char* tag) -> std::optional<std::string> {
            const int column = linked->column(tag);
            if (column < 0) return std::nullopt;
            const std::string& value = row[static_cast<std::size_t>(column)];
            return gives_value(value, linked->mark(row, column), tag, where) ? std::optional(value) : std::nullopt;
        };
        if (linked->column("_linked_structure.magnetic_d_min_mode") >= 0) {
            const std::string mode = linked_value("_linked_structure.magnetic_d_min_mode").value_or("auto");
            if (mode != "auto" && mode != "manual" && mode != "full") {
                fail_schema(where, "invalid-magnetic-d-min-mode",
                            "_linked_structure.magnetic_d_min_mode is '" + mode + "', expected auto, manual or full");
            }
            link->magnetic_d_min_mode = mode;
        }
        if (const auto token = linked_value("_linked_structure.magnetic_d_min")) {
            const double d = parse_parameter(*token, where).value;
            if (!std::isfinite(d) || d <= 0.0) {
                fail_schema(where, "invalid-magnetic-d-min",
                            "_linked_structure.magnetic_d_min is '" + *token + "', expected a positive d in Å");
            }
            link->magnetic_d_min = d;
        }
        if (link->magnetic_d_min_mode.value() == "manual" && !link->magnetic_d_min.get()) {
            fail_schema(where, "invalid-magnetic-d-min",
                        "a manual _linked_structure.magnetic_d_min_mode needs _linked_structure.magnetic_d_min");
        }
        // A time-of-flight phase's Sabine extinction; `.` or `?` declares none.
        if (const auto token = linked_value(spec::linked_structure_extinction.edi_names[0])) {
            read_into(link->extinction, parse_parameter(*token, where), where);
        }
        links.push_back(std::move(link));
    }
    return links;
}

// The surface roughness of a powder experiment, once its type axes and absorption are read. A model carries its own two
// items only, as crysta reads them.
void read_surface_roughness(const Block& block, ExperimentBase& experiment, const std::string& where) {
    const std::string* declared = block.find("_surface_roughness.type");
    const std::string type = declared != nullptr ? *declared : "none";
    const std::vector<std::string> known = surface_roughness_tokens();
    if (std::find(known.begin(), known.end(), type) == known.end()) {
        fail_schema(where, "unknown-surface-roughness-type",
                    "_surface_roughness.type '" + type + "' is not a known type (expected " + spelled_tokens(known) + ")");
    }
    if (type != "none") {
        if (const std::string why = surface_roughness_refusal(experiment); !why.empty()) {
            fail_domain(where, "surface-roughness-refused", "_surface_roughness.type '" + type + "': " + why);
        }
    }
    for (const auto& [model, field, specification] :
         {std::tuple{"suortti", &experiment.surface_roughness.suortti_a, &spec::surface_roughness_suortti_a},
          std::tuple{"suortti", &experiment.surface_roughness.suortti_b, &spec::surface_roughness_suortti_b},
          std::tuple{"pitschke", &experiment.surface_roughness.pitschke_a, &spec::surface_roughness_pitschke_a},
          std::tuple{"pitschke", &experiment.surface_roughness.pitschke_b, &spec::surface_roughness_pitschke_b}}) {
        if (!block_has_tag(block, specification->edi_names[0])) continue;
        if (type != model) {
            fail_schema(where, "surface-roughness-item-of-another-type",
                        std::string(specification->edi_names[0]) + " is not an item of _surface_roughness.type '" + type + "'");
        }
        *field = find_spec_parameter(block, *specification, where);
    }
    apply_surface_roughness_type(experiment.surface_roughness, type);
}

// A single crystal's block: its type axes, the wavelength (constant wavelength), the extinction,
// the linked structure and the measured `_refln` rows. It has no profile, background or pattern.
BraggPdExperiment single_crystal_from_block(const Block& block, const std::string& where) {
    BraggPdExperiment experiment;
    experiment.name = block.name;
    experiment.experiment_type.sample_form = SampleFormEnum::SINGLE_CRYSTAL;
    const std::string* beam = block.find("_experiment_type.beam_mode");
    if (beam == nullptr || (*beam != kBeamModeTof && *beam != kBeamModeCwl)) {
        fail_schema(where, "unknown-beam-mode",
                    "a single crystal declares _experiment_type.beam_mode 'constant wavelength' or "
                    "'time-of-flight'");
    }
    const bool cw = *beam == kBeamModeCwl;
    experiment.experiment_type.beam_mode =
        cw ? BeamModeEnum::CONSTANT_WAVELENGTH : BeamModeEnum::TIME_OF_FLIGHT;
    // A category only a powder pattern has is refused by name before anything is read, as crysta refuses it; it would
    // otherwise be dropped silently and lost on save.
    const auto refuse_pattern_category = [&where](const std::string& tag) {
        if (const std::string found = single_crystal_forbidden_tag(tag); !found.empty()) {
            fail_schema(where, "pattern-category-on-single-crystal",
                        found + " on a single crystal, which has no powder pattern");
        }
    };
    for (const auto& item : block.items) {
        refuse_pattern_category(item.first);
    }
    for (const Loop& loop : block.loops) {
        for (const std::string& tag : loop.tags) {
            refuse_pattern_category(tag);
        }
    }
    // Le Bail and Pawley take intensities from a powder pattern only (edi ADR-0114).
    if (block_has_tag(block, "_extracted_intensity.f_squared") || block_has_tag(block, "_extracted_intensity.structure_id")) {
        fail_schema(where, "pattern-category-on-single-crystal",
                    "_extracted_intensity on a single crystal, which has no powder pattern");
    }
    if (block_has_tag(block, "_special_reflection.structure_id")) {
        fail_schema(where, "pattern-category-on-single-crystal",
                    "_special_reflection on a single crystal, which has no powder pattern");
    }
    if (const std::string* probe = block.find("_experiment_type.radiation_probe")) {
        if (*probe != "neutron") {
            fail_schema(where, "unknown-radiation-probe",
                        "a single crystal is a neutron experiment; _experiment_type.radiation_probe is '" +
                            *probe + "'");
        }
        experiment.experiment_type.radiation_probe = RadiationProbeEnum::NEUTRON;
    }
    if (const std::string* scattering = block.find("_experiment_type.scattering_type")) {
        if (*scattering != "bragg") {
            fail_schema(where, "unknown-scattering-type",
                        "a single crystal is a Bragg experiment; _experiment_type.scattering_type is '" +
                            *scattering + "'");
        }
        experiment.experiment_type.scattering_type = ScatteringTypeEnum::BRAGG;
    }
    if (const std::string* source = block.find("_scattering_source.neutron_scattering_length")) {
        experiment.neutron_scattering_length = *source;
    }
    read_description(block, experiment, where);
    read_dataset_weight(block, experiment, where);
    // A single crystal's reflection file, linked as a powder pattern's file is (crysta's linked-data ADR).
    read_data_source(block, experiment, where);
    if (cw) {
        experiment.instrument.setup_wavelength =
            require_spec_parameter(block, spec::instrument_wavelength, where);
        if (const std::string domain =
                detail::wavelength_domain_message(experiment.instrument.setup_wavelength->value);
            !domain.empty()) {
            fail_domain(where, "wavelength-domain", domain);
        }
    }
    // The type, none without one, then the items of that type alone (edi ADR-0049).
    const std::string* type = block.find("_extinction.type");
    const std::string extinction_type = type != nullptr ? *type : "none";
    const std::vector<std::string> types = extinction_type_tokens();
    if (std::find(types.begin(), types.end(), extinction_type) == types.end()) {
        fail_schema(where, "unknown-extinction-type",
                    "_extinction.type '" + extinction_type + "' is not a known type (expected " +
                        spelled_tokens(types) + ")");
    }
    apply_extinction_type(experiment.extinction, extinction_type);
    // The observed-reflection threshold (edi ADR-0050), each item absent until declared.
    try {
        if (const std::string* sigma = block.find("_reflns.threshold_sigma")) {
            experiment.reflns_threshold_sigma = detail::read_threshold_sigma(*sigma, "_reflns.threshold_sigma");
        }
        if (const std::string* basis = block.find("_reflns.threshold_basis")) {
            experiment.reflns_threshold_basis = detail::read_threshold_basis(*basis);
        }
    } catch (const std::invalid_argument& error) {
        fail_domain(where, "reflns-threshold", error.what());
    }
    // Which reflections a fit uses: the merge mode, the absences and the exclusions (crysta's admission), each
    // absent until declared. A time-of-flight single crystal merges nothing.
    try {
        if (const std::string* merge = block.find("_reflns.merge")) {
            experiment.reflns_merge = detail::read_reflns_merge(
                *merge, experiment.effective_beam_mode() != BeamModeEnum::CONSTANT_WAVELENGTH);
        }
        if (const std::string* absences = block.find("_reflns.absences")) {
            experiment.reflns_absences = detail::read_reflns_absences(*absences);
        }
    } catch (const std::invalid_argument& error) {
        fail_domain(where, "reflns-admission", error.what());
    }
    // One region may be written as items rather than a loop; either way each names its axis.
    if (const std::vector<ExcludedRegionText> rows = excluded_region_rows(block, where); !rows.empty()) {
        std::vector<std::shared_ptr<ExcludedRegion>> regions;
        for (const ExcludedRegionText& row : rows) {
            if (!row.axis) {
                fail_schema(where, "missing-loop-column",
                            "a single crystal's _excluded_region names its axis (_excluded_region.axis d_spacing or "
                            "sin_theta_over_lambda) on every row");
            }
            ExcludedRegion region(to_double(row.start, where), to_double(row.end, where));
            try {
                region.axis = detail::read_region_axis(*row.axis);
            } catch (const std::invalid_argument& error) {
                fail_domain(where, "excluded-region-axis", error.what());
            }
            if (row.id) region.id = *row.id;
            regions.push_back(std::make_shared<ExcludedRegion>(region));
        }
        try {
            experiment.excluded_regions.assign(std::move(regions));
        } catch (const std::invalid_argument& error) {
            fail_domain(where, "duplicate-id", error.what());
        }
    }
    if (const auto omitted = block.rows_with("_excluded_reflection.index_h", where)) {
        const auto miller = [&](const std::vector<std::string>& row, const char* tag) {
            const std::string text = loop_cell(*omitted, row, tag, where);
            const double value = to_double(text, where);
            if (value != std::floor(value) || std::abs(value) > 1.0e6) {
                fail_schema(where, "invalid-miller-index", std::string(tag) + " '" + text + "' is not a Miller index");
            }
            return static_cast<int>(value);
        };
        std::vector<std::shared_ptr<ExcludedReflection>> rows;
        for (const auto& row : omitted->rows) {
            auto item = std::make_shared<ExcludedReflection>(miller(row, "_excluded_reflection.index_h"),
                                                             miller(row, "_excluded_reflection.index_k"),
                                                             miller(row, "_excluded_reflection.index_l"));
            if (omitted->column("_excluded_reflection.id") >= 0)
                item->id = loop_cell(*omitted, row, "_excluded_reflection.id", where);
            rows.push_back(std::move(item));
        }
        try {
            experiment.excluded_reflections.assign(std::move(rows));
        } catch (const std::invalid_argument& error) {
            fail_domain(where, "duplicate-id", error.what());
        }
    }
    if (const std::string* distribution = block.find("_extinction.mosaic_distribution")) {
        const std::vector<std::string> distributions = mosaic_distribution_tokens();
        if (std::find(distributions.begin(), distributions.end(), *distribution) == distributions.end()) {
            fail_schema(where, "unknown-mosaic-distribution",
                        "_extinction.mosaic_distribution '" + *distribution + "' is not known (expected " +
                            spelled_tokens(distributions) + ")");
        }
        if (!experiment.extinction.mosaic_distribution) {
            fail_schema(where, "extinction-item-of-another-type",
                        "_extinction.mosaic_distribution is not an item of _extinction.type '" + extinction_type + "'");
        }
        experiment.extinction.mosaic_distribution = *distribution;
    }
    for (const auto& [field, specification] :
         {std::pair{&experiment.extinction.domain_radius, &spec::extinction_domain_radius},
          std::pair{&experiment.extinction.mosaic_spread, &spec::extinction_mosaic_spread},
          std::pair{&experiment.extinction.crystal_radius, &spec::extinction_crystal_radius},
          std::pair{&experiment.extinction.coefficient, &spec::extinction_coefficient},
          std::pair{&experiment.extinction.coefficient_11, &spec::extinction_coefficient_11},
          std::pair{&experiment.extinction.coefficient_22, &spec::extinction_coefficient_22},
          std::pair{&experiment.extinction.coefficient_33, &spec::extinction_coefficient_33},
          std::pair{&experiment.extinction.coefficient_12, &spec::extinction_coefficient_12},
          std::pair{&experiment.extinction.coefficient_13, &spec::extinction_coefficient_13},
          std::pair{&experiment.extinction.coefficient_23, &spec::extinction_coefficient_23}}) {
        std::optional<Parameter> found = find_spec_parameter(block, *specification, where);
        if (!found) {
            continue;
        }
        if (!field->has_value()) {
            fail_schema(where, "extinction-item-of-another-type",
                        std::string(specification->edi_names[0]) + " is not an item of _extinction.type '" +
                            extinction_type + "'");
        }
        // The tensor's cross terms x12, x13 and x23 multiply hk, hl and kl and may be negative.
        const bool signed_term = field == &experiment.extinction.coefficient_12 ||
                                 field == &experiment.extinction.coefficient_13 ||
                                 field == &experiment.extinction.coefficient_23;
        const double value = found->value.get();
        if (!std::isfinite(value) || (!signed_term && !(value >= 0.0))) {
            fail_domain(where, "extinction-domain",
                        std::string(specification->edi_names[0]) +
                            (signed_term ? " must be finite" : " must be finite and not negative"));
        }
        *field = *found;
    }
    try {
        experiment.linked_structures.assign(read_linked_structures(block, where));
    } catch (const std::invalid_argument& error) {
        fail_domain(where, "duplicate-id", error.what());
    }
    // The magnetic d limit is a powder pattern's: a single crystal lists its measured reflections.
    for (const auto& link : experiment.linked_structures) {
        if (link->magnetic_d_min_mode.value() != "auto") {
            fail_schema(where, "invalid-magnetic-d-min-mode",
                        "_linked_structure.magnetic_d_min_mode applies to powder patterns, not to a single crystal");
        }
    }
    // A single crystal without reflection rows (no `_refln` loop, or one without rows) is data-free, as a powder
    // one that declares no measured column is; loading its reflections makes it measured. A data-free
    // constant-wavelength single crystal may declare its resolution limit; it then calculates the reflections
    // its space group allows up to it. Measured reflections are what it calculates otherwise, so beside them, or
    // on a time-of-flight one, the limit is refused.
    const auto refln = block.rows_with("_refln.index_h", where);
    if (const std::string* limit = block.find(detail::single_crystal_resolution_key())) {
        if (!cw) {
            fail_domain(where, "resolution-limit",
                        std::string(detail::single_crystal_resolution_key()) +
                            " on a time-of-flight single crystal, which has no one wavelength to generate reflections for");
        }
        if (refln != nullptr && !refln->rows.empty()) {
            fail_domain(where, "resolution-limit",
                        std::string(detail::single_crystal_resolution_key()) +
                            " beside measured reflections, which are what it calculates; remove the limit");
        }
        try {
            experiment.sin_theta_over_lambda_max = detail::read_single_crystal_resolution(*limit);
        } catch (const std::invalid_argument& error) {
            fail_domain(where, "resolution-limit", error.what());
        }
    }
    ReflnDataBase rows;
    if (refln == nullptr || refln->rows.empty()) {
        experiment.reflections = std::move(rows);
        experiment.calculation_only = true;
        return experiment;
    }
    const auto index = [&](const std::vector<std::string>& row, const char* tag) {
        const std::string text = loop_cell(*refln, row, tag, where);
        const double value = to_double(text, where);
        if (value != std::floor(value) || std::abs(value) > 1.0e6) {
            fail_schema(where, "invalid-miller-index", std::string(tag) + " '" + text + "' is not a Miller index");
        }
        return static_cast<std::int32_t>(value);
    };
    std::vector<std::int32_t> h;
    std::vector<std::int32_t> k;
    std::vector<std::int32_t> l;
    std::vector<double> meas;
    std::vector<double> su;
    std::vector<double> wavelength;
    for (const std::vector<std::string>& row : refln->rows) {
        h.push_back(index(row, "_refln.index_h"));
        k.push_back(index(row, "_refln.index_k"));
        l.push_back(index(row, "_refln.index_l"));
        meas.push_back(to_double(loop_cell(*refln, row, "_refln.intensity_meas", where), where));
        su.push_back(to_double(loop_cell(*refln, row, "_refln.intensity_meas_su", where), where));
        if (!cw) {
            wavelength.push_back(to_double(loop_cell(*refln, row, "_refln.wavelength", where), where));
        }
    }
    rows.index_h = std::move(h);
    rows.index_k = std::move(k);
    rows.index_l = std::move(l);
    rows.intensity_meas = std::move(meas);
    rows.intensity_meas_su = std::move(su);
    rows.wavelength = std::move(wavelength);
    experiment.reflections = std::move(rows);
    return experiment;
}

// Why a serialized experiment declares its data ambiguously, read before anything is hydrated: its own data beside a
// linked file or a collection entry, or both of those (crysta's linked-data ADR). Empty when it names one source.
std::string ambiguous_data_source(const BraggPdExperiment& experiment) {
    const bool own = holds_measured_data(experiment);
    const bool path = !experiment.data_path.empty();
    const bool collection = !experiment.collection_id.empty();
    const bool url = !experiment.data_url.empty();
    if (path && collection)
        return "names both a linked data file (_data_source.path) and a collection entry (_data_source.collection_id); "
               "keep one";
    if (url && (path || collection))
        return std::string("names both a web address (_data_source.url) and ") +
               (path ? "a linked data file (_data_source.path)" : "a collection entry (_data_source.collection_id)") +
               "; keep one";
    if (own && (path || collection || url))
        return "declares both its own data and a linked data source (_data_source.path, collection_id or url); keep "
               "one";
    // ADR-0130's meaning table: the tags alone say what a link is, so a combination no row admits is refused here.
    if (const std::string problem = online::link_problem(online::data_link(experiment)); !problem.empty())
        return problem;
    if (experiment.data_file_count && *experiment.data_file_count > 1 && !experiment.data_member.empty())
        return "declares both several files (_data_source.file_count) and an HDF5 dataset (_data_source.member); "
               "keep one";
    if (!experiment.data_member.empty() && !path && !collection && !url)
        return "names an HDF5 dataset (_data_source.member) without the file holding it (_data_source.path, "
               "collection_id or url)";
    return {};
}

// The instrument terms an experiment file may leave out, read then as 0: the line shifts and the X-ray terms.
static const std::array<const ParameterSpec*, 6>& zero_default_terms() {
    static const std::array<const ParameterSpec*, 6> terms{
        &spec::instrument_sample_displacement,   &spec::instrument_sample_transparency,
        &spec::instrument_polarization_coefficient, &spec::instrument_monochromator_twotheta,
        &spec::instrument_wavelength_2,          &spec::instrument_wavelength_2_to_1_ratio};
    return terms;
}

// The value the block's instrument file record lists for `tag`, as written there, when it lists one.
static std::optional<std::string> listed_instrument_value(const Block& block, const std::string& tag) {
    const Loop* items = block.loop_with("_instrument_file_item.tag");
    if (items == nullptr) return std::nullopt;
    const int tag_column = items->column("_instrument_file_item.tag");
    const int value_column = items->column("_instrument_file_item.value");
    if (tag_column < 0 || value_column < 0) return std::nullopt;
    for (const auto& cells : items->rows) {
        const auto t = static_cast<std::size_t>(tag_column);
        const auto v = static_cast<std::size_t>(value_column);
        if (t < cells.size() && v < cells.size() && cells[t] == tag) return cells[v];
    }
    return std::nullopt;
}

// Whether reading the instrument file worked out the number its record lists for `term`, rather than copying the
// file's own (Bank::computed). The record does not say so itself. An edi file or a CIF gives its own numbers. A MAUD
// file gives the monochromator angle itself, and its line ratio is worked out only from some files: both stay as listed.
static bool record_works_out(const Block& block, const ParameterSpec& term) {
    const std::string* format = block.find("_instrument_file.format");
    if (format == nullptr || *format == "edi" || *format == "cif") return false;
    if (&term == &spec::instrument_monochromator_twotheta) return *format == "fullprof-irf";
    return &term == &spec::instrument_polarization_coefficient || &term == &spec::instrument_sample_transparency;
}

// The zero-default terms the block's record lists and the block leaves out.
static std::set<std::string> unstated_listed_terms(const Block& block) {
    std::set<std::string> unstated;
    for (const ParameterSpec* term : zero_default_terms()) {
        const std::string tag = term->edi_names[0];
        if (block.find(tag) == nullptr && listed_instrument_value(block, tag)) unstated.insert(tag);
    }
    return unstated;
}

// The profile and instrument items of a constant-wavelength experiment, checked as they are read.
void read_cwl_items(const Block& block, BraggPdExperiment& experiment, const std::string& peak_type,
                    const std::string& where) {
    // The required family-`cwl` scalars — presence already proven by the registry, so the
    // require inside can only fail on a value-level defect (malformed number, out-of-range
    // value).
    const CwlProfileSlots slots = cwl_profile_slots(peak_type);
    experiment.peak.broad_gauss_u =
        require_spec_parameter(block, spec::peak_broad_gauss_u, where);
    experiment.peak.broad_gauss_v =
        require_spec_parameter(block, spec::peak_broad_gauss_v, where);
    experiment.peak.broad_gauss_w =
        require_spec_parameter(block, spec::peak_broad_gauss_w, where);
    if (slots.lorentz_xy) {
        experiment.peak.broad_lorentz_x =
            require_spec_parameter(block, spec::peak_broad_lorentz_x, where);
        experiment.peak.broad_lorentz_y =
            require_spec_parameter(block, spec::peak_broad_lorentz_y, where);
    }
    // The mixing and asymmetry coefficients the declared profile carries, optional with
    // default 0 — engaged exactly on that profile (another profile's is refused above).
    const auto optional_zero = [&](const ParameterSpec& spec, double fallback = 0.0) {
        std::optional<Parameter> found = find_spec_parameter(block, spec, where);
        if (!found) {
            found = Parameter{};
            found->value = fallback;
            found->spec = &spec;
        }
        return found;
    };
    if (slots.lorentz_xy) {
        // Z, the TCH Lorentzian constant, 0 when the file has none.
        experiment.peak.broad_lorentz_z = optional_zero(spec::peak_broad_lorentz_z);
    }
    if (slots.mixing_eta) {
        experiment.peak.mixing_eta_0 = optional_zero(spec::peak_mixing_eta_0);
        experiment.peak.mixing_eta_1 = optional_zero(spec::peak_mixing_eta_1);
    }
    if (slots.fcj) {
        experiment.peak.asym_fcj_1 = optional_zero(spec::peak_asym_fcj_1);
        experiment.peak.asym_fcj_2 = optional_zero(spec::peak_asym_fcj_2);
    } else if (slots.beba) {
        experiment.peak.asym_beba_a0 = optional_zero(spec::peak_asym_beba_a0);
        experiment.peak.asym_beba_b0 = optional_zero(spec::peak_asym_beba_b0);
        experiment.peak.asym_beba_a1 = optional_zero(spec::peak_asym_beba_a1);
        experiment.peak.asym_beba_b1 = optional_zero(spec::peak_asym_beba_b1);
        // The owner's default: corrected at every angle.
        experiment.peak.asym_beba_limit = optional_zero(spec::peak_asym_beba_limit, 180.0);
    }
    experiment.instrument.setup_wavelength =
        require_spec_parameter(block, spec::instrument_wavelength, where);
    // The wavelength's domain (finite and positive, the reflection limit), crysta's own check,
    // refused at load as the calculation refuses it.
    if (const std::string domain =
            detail::wavelength_domain_message(experiment.instrument.setup_wavelength->value);
        !domain.empty()) {
        fail_domain(where, "wavelength-domain", domain);
    }
    experiment.instrument.calib_twotheta_offset =
        require_spec_parameter(block, spec::instrument_twotheta_offset, where);
    // The line shifts belong to every constant-wavelength instrument, so they are always listed: a file
    // without them holds crysta's default 0, fixed, which its writer leaves out again. An instrument file states
    // only the shifts it names: one read as 0 would replace the experiment's own (ADR-0129).
    // A term the file leaves out but the instrument file record lists takes the listed value, with a message: a
    // missing line never sets a calibrated term to 0 (ADR-0149).
    const auto from_record = [&](const ParameterSpec& term) -> std::optional<Parameter> {
        const std::string tag = term.edi_names[0];
        const std::optional<std::string> listed = listed_instrument_value(block, tag);
        if (!listed) return std::nullopt;
        Parameter parameter = parse_parameter(*listed, where);
        parameter.spec = &term;
        if (record_works_out(block, term)) {
            // Six significant digits, as a save gives a computed value (ADR-0152): 26.57, not 26.569999999999997.
            parameter.value = plain_value(parameter.value);
            parameter.given.clear();
        }
        if (listed_term_messages != nullptr) {
            const std::string shown = display_text(uid_of(term), static_cast<double>(parameter.value));
            const std::string* file = block.find("_instrument_file.name");
            listed_term_messages->push_back(
                fs::path(where).filename().string() + " has no " + tag + "; it takes " + shown +
                ", the value the instrument file " + (file != nullptr ? *file : std::string("record")) +
                " lists. Check the value and save the project to keep it.");
        }
        return parameter;
    };
    const auto line_shift = [&](const ParameterSpec& spec) {
        std::optional<Parameter> found = find_spec_parameter(block, spec, where);
        if (!found && instrument_check_deferred == nullptr) found = from_record(spec);
        if (!found && instrument_check_deferred == nullptr) {
            found = Parameter{};
            found->uncertainty = Uncertainty::none();  // the writer keeps a zero with an uncertainty
            found->spec = &spec;
        }
        return found;
    };
    experiment.instrument.calib_sample_displacement = line_shift(spec::instrument_sample_displacement);
    experiment.instrument.calib_sample_transparency = line_shift(spec::instrument_sample_transparency);
    // The pair's sum is checked with the rest of the resolution (check_instrument_readable).
    // The monochromator polarization is the X-ray CW instrument's, optional with upstream's
    // default 0 and engaged on every X-ray CW load, as crysta's loader holds it. The default
    // carries NO uncertainty, so crysta's writer omits it and a file that never declared the
    // pair saves unchanged. A neutron block declaring one is refused by name, as crysta's
    // loader refuses it.
    const bool xray =
        experiment.experiment_type.effective_radiation_probe() == RadiationProbeEnum::XRAY;
    // The K-alpha doublet's pair follows the same rule.
    for (const auto& [slot, polarization_spec] :
         {std::pair{&experiment.instrument.setup_polarization_coefficient,
                    &spec::instrument_polarization_coefficient},
          std::pair{&experiment.instrument.setup_monochromator_twotheta,
                    &spec::instrument_monochromator_twotheta},
          std::pair{&experiment.instrument.setup_wavelength_2, &spec::instrument_wavelength_2},
          std::pair{&experiment.instrument.setup_wavelength_2_to_1_ratio,
                    &spec::instrument_wavelength_2_to_1_ratio}}) {
        std::optional<Parameter> found = find_spec_parameter(block, *polarization_spec, where);
        if (!xray) {
            if (found) {
                const bool doublet = polarization_spec == &spec::instrument_wavelength_2 ||
                                     polarization_spec == &spec::instrument_wavelength_2_to_1_ratio;
                fail_schema(where, "xray-instrument-on-non-xray",
                            std::string(polarization_spec->edi_names[0]) +
                                " is declared on a non-X-ray experiment — the " +
                                (doublet ? "K-alpha doublet" : "monochromator polarization") +
                                " is X-ray only");
            }
            continue;
        }
        if (!found) found = from_record(*polarization_spec);
        if (!found) {
            found = Parameter{};
            found->value = 0.0;
            found->uncertainty = Uncertainty::none();
            found->spec = polarization_spec;
        }
        *slot = found;
    }
    // The pair's domain (K in [0, 1], 2theta_m in [0, 180] degrees) is a physical one the engine
    // enforces at calculate, fit and save, refused at load as crysta's loader refuses it, in its
    // words.
    if (xray) {
        const auto shown = [](double value) { return std::format("{:g}", value); };
        const double coefficient = experiment.instrument.setup_polarization_coefficient->value;
        const double monochromator = experiment.instrument.setup_monochromator_twotheta->value;
        if (!(coefficient >= 0.0 && coefficient <= 1.0)) {
            fail_domain(where, "polarization-domain",
                        "_instrument.setup_polarization_coefficient is " + shown(coefficient) +
                            ", outside its domain [0, 1]");
        }
        if (!(monochromator >= 0.0 && monochromator <= 180.0)) {
            fail_domain(where, "polarization-domain",
                        "_instrument.setup_monochromator_twotheta is " + shown(monochromator) +
                            ", outside its domain [0, 180] degrees");
        }
        // The doublet's domain, in crysta's words: the ratio in [0, 1], the second wavelength
        // finite and not negative, and positive whenever the ratio is not 0.
        const double wavelength_2 = experiment.instrument.setup_wavelength_2->value;
        const double ratio = experiment.instrument.setup_wavelength_2_to_1_ratio->value;
        if (!(ratio >= 0.0 && ratio <= 1.0)) {
            fail_domain(where, "doublet-domain",
                        "_instrument.setup_wavelength_2_to_1_ratio is " + shown(ratio) +
                            ", outside its domain [0, 1]");
        }
        if (!(wavelength_2 >= 0.0) || !std::isfinite(wavelength_2)) {
            fail_domain(where, "doublet-domain",
                        "_instrument.setup_wavelength_2 is " + shown(wavelength_2) +
                            ", outside its domain [0, inf) angstroms");
        }
        if (!doublet_refusal(wavelength_2, ratio).empty()) {  // the writers' rule (edi ADR-0126)
            fail_domain(where, "doublet-domain",
                        "_instrument.setup_wavelength_2_to_1_ratio is " + shown(ratio) +
                            " but _instrument.setup_wavelength_2 is 0: a second component needs "
                            "a wavelength");
        }
    }
}

// The ruled selector/body contract applies at THIS boundary too, so both loaders accept
// the same inputs and build the same model. The selector always exists (absent in the
// file means "none") and an unknown one refuses; a typed family's parameters exist IFF
// the type says so — under TOF "cylinder" ABSCOR1 is required and a missing key
// takes the owner's general default ("0" ⇒ A ≡ 1); under TOF "none" a declared abscor key
// refuses as contradictory. CW cylinder absorption is its own term, so a CW block never
// carries ABSCOR1 — mirroring crysta, which reads nothing and refuses nothing there. The
// canonical state then crosses the delegated save unchanged — no new serializer. A
// malformed value still fails closed through parse_parameter/to_double.
void read_absorption(const Block& block, BraggPdExperiment& experiment, BeamModeEnum mode,
                     const std::string& where) {
    experiment.absorption.type =
        (block.find("_absorption.type") != nullptr) ? *block.find("_absorption.type")
                                                    : std::string("none");
    // The selector vocabulary is beam-scoped — a CW block spells
    // none/cylinder-hewat/cylinder-lobanov (the mu_r body), a TOF block none/cylinder
    // (ABSCOR1) — and a typed family's parameters exist IFF the type says so, each family
    // reading only its OWN key list (crysta model.cpp's family_absorption_keys split).
    {
        const bool loader_is_cw = mode == BeamModeEnum::CONSTANT_WAVELENGTH;
        const std::string& absorption_type = *experiment.absorption.type;
        const bool absorption_type_known =
            loader_is_cw ? (absorption_type == "none" || absorption_type == "cylinder-hewat" ||
                            absorption_type == "cylinder-lobanov")
                         : (absorption_type == "none" || absorption_type == "cylinder");
        if (!absorption_type_known) {
            fail_domain(where, "unknown-absorption-type",
                        "unknown _absorption.type '" + absorption_type +
                            (loader_is_cw ? "' (the registry spells none, cylinder-hewat or "
                                            "cylinder-lobanov)"
                                          : "' (the registry spells none or cylinder)"));
        }
        if (absorption_type == "cylinder") {
            // Declared keys read first; apply_absorption_family (the ONE spelling of the
            // family contract) then supplies any missing coefficient's default.
            experiment.absorption.abscor1 =
                find_spec_parameter(block, spec::absorption_abscor1, where);
            apply_absorption_family(experiment.absorption, "cylinder");
        } else if (absorption_type == "cylinder-hewat" || absorption_type == "cylinder-lobanov") {
            experiment.absorption.mu_r = find_spec_parameter(block, spec::absorption_mu_r, where);
            apply_absorption_family(experiment.absorption, absorption_type);
        } else {
            std::vector<const ParameterSpec*> family_keys;
            if (loader_is_cw) {
                family_keys = {&spec::absorption_mu_r};
            } else {
                family_keys = {&spec::absorption_abscor1};
            }
            for (const ParameterSpec* spec : family_keys) {
                if (block_has_tag(block, spec->edi_names[0])) {
                    fail_domain(where, "absorption-key-beside-none",
                                std::string("block declares ") + spec->edi_names[0] +
                                    " beside _absorption.type none — a typed family's "
                                    "parameters exist only when the type says so");
                }
            }
        }
    }
}

// ADR-0068: the optional `_preferred_orientation` loop, one row per textured linked
// structure, keyed by it, constant wavelength only — the same refusals crysta's loader makes,
// so both loaders accept the same inputs.
void read_preferred_orientation(const Block& block, BraggPdExperiment& experiment, BeamModeEnum mode,
                                const std::string& where) {
    static const std::vector<std::string> po_tags{
        "_preferred_orientation.structure_id", "_preferred_orientation.march_r",
        "_preferred_orientation.index_h",      "_preferred_orientation.index_k",
        "_preferred_orientation.index_l",      "_preferred_orientation.march_random_fract"};
    const Loop* po = nullptr;
    for (const std::string& tag : po_tags) {
        if (block.find(tag) != nullptr) {
            fail_schema(where, "preferred-orientation-not-a-loop",
                        "_preferred_orientation must be a loop, not scalar items");
        }
        if (po == nullptr) {
            po = block.loop_with(tag);
        }
    }
    if (po != nullptr) {
        if (mode != BeamModeEnum::CONSTANT_WAVELENGTH) {
            fail_domain(where, "preferred-orientation-not-cw",
                        "preferred orientation is constant-wavelength only");
        }
        const auto has = [&](const std::string& tag) { return po->column(tag) >= 0; };
        for (const std::vector<std::string>& row : po->rows) {
        auto item = std::make_shared<PrefOrient>();
        item->structure_id =
            has(po_tags[0]) ? loop_cell(*po, row, po_tags[0], where) : std::string();
        const bool linked_id = std::any_of(
            experiment.linked_structures.begin(), experiment.linked_structures.end(),
            [&](const std::shared_ptr<LinkedStructure>& link) {
                return link->structure_id.value() == item->structure_id.value();
            });
        if (!linked_id) {
            fail_domain(where, "preferred-orientation-structure",
                        "_preferred_orientation.structure_id '" + item->structure_id.value() +
                            "' does not name the linked structure '" +
                            (experiment.linked_structures.size() == 1
                                 ? experiment.linked_structure().structure_id.value()
                                 : std::string()) +
                            "'");
        }
        if (has(po_tags[1])) {
            read_into(item->march_r, parse_parameter(loop_cell(*po, row, po_tags[1], where), where),
                      where);
        }
        if (has(po_tags[5])) {
            read_into(item->march_random_fract,
                      parse_parameter(loop_cell(*po, row, po_tags[5], where), where), where);
        }
        if (!(item->march_r.value > 0.0)) {
            fail_domain(where, "preferred-orientation-march-r", "march_r must be > 0");
        }
        // The fraction's [0, 1] is a physical domain the engine enforces at calculate, fit and save,
        // never an editing range a fitted value may leave (crysta's loader refuses it too).
        if (!(item->march_random_fract.value >= 0.0 && item->march_random_fract.value <= 1.0)) {
            fail_domain(where, "preferred-orientation-march-random-fract",
                        "march_random_fract must lie in [0, 1]");
        }
        detail::Written<int>* const axis[3] = {&item->index_h, &item->index_k, &item->index_l};
        for (std::size_t i = 0; i < 3; ++i) {
            if (has(po_tags[2 + i])) {
                const double value = to_double(loop_cell(*po, row, po_tags[2 + i], where), where);
                if (value != std::round(value) ||
                    std::abs(value) > static_cast<double>(kPreferredOrientationAxisBound)) {
                    fail_domain(where, "preferred-orientation-index",
                                po_tags[2 + i] + " is not an integer Miller index");
                }
                *axis[i] = static_cast<int>(value);
            }
        }
        if (item->index_h == 0 && item->index_k == 0 && item->index_l == 0) {
            fail_domain(where, "preferred-orientation-axis",
                        "the texture axis [0 0 0] has no direction");
        }
        try {
            experiment.preferred_orientation.push_back(std::move(item));
        } catch (const std::invalid_argument& error) {
            fail_domain(where, "duplicate-id", error.what());
        }
        }
    }
}

// ADR-0129: each linked structure's size and strain model, and the models' coefficients.
// The tokens are checked here; the basis labels against the structure's Laue class are checked
// by crysta when the experiment is calculated.
void read_microstructure(const Block& block, BraggPdExperiment& experiment,
                         const std::array<std::optional<Parameter>, 4>& legacy_isotropic,
                         const std::string& where) {
    const std::string sb = detail::microstructure_loop() + ".";
    const std::string shape_prefix = detail::microstructure_shape_loop() + ".";
    const auto linked = [&](const std::string& id) {
        return std::any_of(experiment.linked_structures.begin(), experiment.linked_structures.end(),
                           [&](const std::shared_ptr<LinkedStructure>& link) {
                               return datablock_key(link->structure_id.value(), "structure") ==
                                      datablock_key(id, "structure");
                           });
    };
    // A cell a row does not use is `.` (or `?`) and keeps the default.
    const auto cell = [&](const Loop& loop, const std::vector<std::string>& row, const std::string& tag)
        -> std::optional<std::string> {
        if (loop.column(tag) < 0) return std::nullopt;
        const std::string& value = loop_cell(loop, row, tag, where);
        if (!gives_value(value, loop.mark(row, loop.column(tag)), tag, where)) return std::nullopt;
        return value;
    };
    const auto token = [&](const Loop& loop, const std::vector<std::string>& row, const std::string& prefix,
                           detail::WrittenText& field, const std::string& name) {
        const std::optional<std::string> value = cell(loop, row, prefix + name);
        if (!value) return;
        if (!sample_broadening_tokens(name)->contains(*value)) {
            fail_domain(where, "sample-broadening-token", prefix + name + " '" + *value + "' is not one of its tokens");
        }
        field = *value;
    };
    const auto number = [&](const Loop& loop, const std::vector<std::string>& row, const std::string& tag,
                            Parameter& parameter) {
        if (const std::optional<std::string> value = cell(loop, row, tag)) {
            read_into(parameter, parse_parameter(*value, where), where);
        }
    };
    const auto structure_of = [&](const Loop& loop, const std::vector<std::string>& row, const std::string& prefix) {
        const std::string id = loop_cell(loop, row, prefix + "structure_id", where);
        if (!linked(id)) {
            fail_domain(where, "sample-broadening-structure",
                        prefix + "structure_id '" + id + "' is not a structure the experiment links");
        }
        return id;
    };
    // The four categories are loops; only an older file gives a phase's isotropic terms as items.
    const bool older = detail::has_legacy_experiment_widths(block.require("_edi.schema_version", where));
    for (const auto& item : block.items) {
        if (item.first.starts_with(detail::microstructure_loop()) &&
            !(older && std::ranges::find(kLegacyIsotropicTags, item.first) != kLegacyIsotropicTags.end())) {
            fail_schema(where, "scalar-microstructure-item", item.first + " must be in a phase loop");
        }
    }
    for (const std::string& category : {detail::microstructure_loop(), detail::microstructure_shape_loop(),
                                        detail::size_coefficient_loop(), detail::strain_coefficient_loop()}) {
        block.refuse_loop_without(category + ".structure_id", where);
    }
    if (const Loop* loop = block.loop_with(sb + "structure_id")) {
        for (const std::vector<std::string>& row : loop->rows) {
            auto item = std::make_shared<SampleBroadening>();
            item->structure_id = structure_of(*loop, row, sb);
            token(*loop, row, sb, item->size_model, "size_model");
            token(*loop, row, sb, item->ellipsoid_basis, "size_ellipsoid_form");
            token(*loop, row, sb, item->axial_form, "size_axial_form");
            token(*loop, row, sb, item->strain_model, "strain_model");
            detail::Written<int>* const axis[3] = {&item->axis_h, &item->axis_k, &item->axis_l};
            static const char* const kAxisItems[3] = {"size_index_h", "size_index_k", "size_index_l"};
            std::array<double, 3> read{0., 0., 1.};
            bool written[3] = {false, false, false};
            for (std::size_t i = 0; i < 3; ++i) {
                const std::optional<std::string> text = cell(*loop, row, sb + kAxisItems[i]);
                if (!text) continue;
                read[i] = to_double(*text, where);
                written[i] = true;
            }
            // The axis admission every entry point shares.
            std::array<int, 3> admitted{};
            try {
                admitted = admit_axis(read);
            } catch (const std::invalid_argument& error) {
                fail_domain(where, "sample-broadening-axis", sb + "axis_h: " + error.what());
            }
            for (std::size_t i = 0; i < 3; ++i) {
                if (written[i]) *axis[i] = admitted[i];
            }
            static const char* const kParameterItems[6] = {"size_mixing",        "strain_mixing",
                                                           "size_gauss",   "strain_gauss",
                                                           "size_lorentz", "strain_lorentz"};
            const std::vector<Parameter*> parameters = item->parameters();
            for (std::size_t i = 0; i < 6; ++i) {
                number(*loop, row, sb + kParameterItems[i], *parameters[i]);
            }
            try {
                experiment.sample_broadening.push_back(std::move(item));
            } catch (const std::invalid_argument& error) {
                fail_domain(where, "duplicate-id", error.what());
            }
        }
    }
    if (const Loop* loop = block.loop_with(shape_prefix + "structure_id")) {
        for (const std::vector<std::string>& row : loop->rows) {
            auto item = std::make_shared<MicrostructureShape>();
            item->structure_id = structure_of(*loop, row, shape_prefix);
            const bool shaped = std::any_of(
                experiment.sample_broadening.begin(), experiment.sample_broadening.end(),
                [&](const std::shared_ptr<SampleBroadening>& model) {
                    return datablock_key(model->structure_id.value(), "structure") ==
                               datablock_key(item->structure_id.value(), "structure") &&
                           model->size_model.value() == "shape";
                });
            if (!shaped) {
                fail_domain(where, "sample-broadening-structure",
                            std::string(shape_prefix)
                                .append("structure_id '")
                                .append(item->structure_id.value())
                                .append("' has no ")
                                .append(sb)
                                .append("size_model shape"));
            }
            token(*loop, row, shape_prefix, item->shape, "shape");
            token(*loop, row, shape_prefix, item->shape_axis, "shape_axis");
            static const char* const kParameterItems[7] = {"length_1", "length_2", "length_3", "angle_1",
                                                           "angle_2",  "angle_3",  "size_tau"};
            const std::vector<Parameter*> parameters = item->parameters();
            for (std::size_t i = 0; i < 7; ++i) {
                number(*loop, row, shape_prefix + kParameterItems[i], *parameters[i]);
            }
            try {
                experiment.microstructure_shape.push_back(std::move(item));
            } catch (const std::invalid_argument& error) {
                fail_domain(where, "duplicate-id", error.what());
            }
        }
    }
    // An older file's experiment-level terms become every linked phase's copies; a phase
    // without a row gets one.
    if (std::any_of(legacy_isotropic.begin(), legacy_isotropic.end(),
                    [](const std::optional<Parameter>& term) { return term.has_value(); })) {
        const Loop* loop = block.loop_with(sb + "structure_id");
        if (const auto conflict = detail::legacy_isotropic_conflict(
                [loop](const std::string& tag) { return loop != nullptr && loop->column(tag) >= 0; })) {
            fail_domain(where, "sample-broadening-legacy", *conflict);
        }
        for (const auto& link : experiment.linked_structures) {
            std::shared_ptr<SampleBroadening> row =
                phase_row(experiment.sample_broadening, link->structure_id.value());
            if (row == nullptr) {
                auto created = std::make_shared<SampleBroadening>();
                created->structure_id = link->structure_id.value();
                experiment.sample_broadening.push_back(created);
                row = created;
            }
            const auto& members = kIsotropicTerms;
            for (std::size_t i = 0; i < members.size(); ++i) {
                if (const auto& term = legacy_isotropic[i]) {
                    read_into((*row).*members[i], *term, where);
                }
            }
        }
    }
    const bool older_units = detail::holds_older_units(block.require("_edi.schema_version", where));
    const auto read_coefficients = [&](auto& rows, const std::string& category) {
        using Row = typename std::remove_reference_t<decltype(rows)>::Ptr::element_type;
        const Loop* loop = block.loop_with(category + ".structure_id");
        if (loop == nullptr) return;
        std::set<std::pair<std::string, std::string>> seen;
        for (const std::vector<std::string>& row : loop->rows) {
            auto item = std::make_shared<Row>();
            item->structure_id = loop_cell(*loop, row, category + ".structure_id", where);
            item->label = loop_cell(*loop, row, category + ".basis_label", where);
            const bool modelled = std::any_of(
                experiment.sample_broadening.begin(), experiment.sample_broadening.end(),
                [&](const std::shared_ptr<SampleBroadening>& model) {
                    return datablock_key(model->structure_id.value(), "structure") ==
                           datablock_key(item->structure_id.value(), "structure");
                });
            if (!modelled) {
                fail_domain(where, "broadening-coefficient-structure",
                            category + ".structure_id '" + item->structure_id.value() +
                                "' has no " + detail::microstructure_loop() + " row");
            }
            if (!seen.insert({datablock_key(item->structure_id.value(), "structure"), item->label.value()})
                     .second) {
                fail_domain(where, "duplicate-id",
                            category + " '" + item->label.value() + "' is given twice for structure '" +
                                item->structure_id.value() + "'");
            }
            Parameter value = parse_parameter(loop_cell(*loop, row, category + ".value", where), where);
            if (older_units) {
                const auto change = detail::coefficient_unit_change(category, item->label.value());
                value.value = change(value.value);
                value.uncertainty = in_present_unit(value.uncertainty, change);
                if (value.value != 0.0) {
                    // The exact product counts as given, so a save writes all its digits (edi ADR-0152 point 7).
                    value.given = detail::coefficient_text_in_present_unit(category, item->label.value(), value.given);
                    value.value = to_double(value.given, where);
                }
            }
            read_into(item->value, value, where);
            rows.push_back(std::move(item));
        }
    };
    read_coefficients(experiment.size_coefficients, detail::size_coefficient_loop());
    read_coefficients(experiment.strain_coefficients, detail::strain_coefficient_loop());
    // An older file (below schema 5, with no _microstructure loop) had its TCH X and Y fitted to the sample. They
    // stay its combined widths (edi ADR-0143), and move to the phases' isotropic Lorentzian terms only when the
    // file says its widths are separate (crysta's rule, which its reader shares). A schema-5 file's X and Y are instrument terms and stay, whether or not a
    // phase has a model. An instrument file's are the instrument's, whatever its schema.
    if (detail::DeferInstrumentCheck::current() == nullptr &&
        detail::moves_legacy_tch_widths(experiment.peak.width_model) &&
        detail::has_legacy_experiment_widths(block.require("_edi.schema_version", where)) &&
        block.loop_with(sb + "structure_id") == nullptr) {
        move_tch_lorentz(experiment, nullptr, [](const std::string&) {}, true);
    }
    try {
        settle_isotropic_models(experiment);
    } catch (const std::invalid_argument& error) {
        fail_domain(where, "sample-broadening-isotropic", error.what());
    }
    if (experiment.peak.width_model == "combined" &&
        std::ranges::any_of(experiment.sample_broadening, [](const auto& row) { return row_written(*row); })) {
        fail_domain(where, "width-model-combined",
                    "_peak_profile.width_model is combined, but a phase has a _microstructure row; combined widths "
                    "have no microstructure");
    }
}

// The intensities a Le Bail or Pawley fit holds (edi ADR-0114), read as crysta reads them: one loop, never items,
// and no (0 0 0) row. The project's load maps each row to its orbit and checks its structure
// (settle_extracted_intensities).
void read_extracted_intensities(const Block& block, BraggPdExperiment& experiment,
                                const std::string& where) {
    static const std::string prefix = "_extracted_intensity.";
    for (const auto& item : block.items) {
        if (item.first.rfind(prefix, 0) == 0) {
            fail_schema(where, "extracted-intensity-not-a-loop",
                        item.first + " is a scalar item; the extracted intensities are one loop");
        }
    }
    const Loop* extracted = nullptr;
    for (const Loop& loop : block.loops) {
        if (std::none_of(loop.tags.begin(), loop.tags.end(),
                         [](const std::string& tag) { return tag.rfind(prefix, 0) == 0; })) {
            continue;
        }
        if (extracted != nullptr) {
            fail_schema(where, "duplicate-loop", "a second _extracted_intensity loop; the intensities are one loop");
        }
        extracted = &loop;
    }
    if (extracted != nullptr) {
        const auto miller = [&](const std::vector<std::string>& row, const char* tag) {
            const std::string text = loop_cell(*extracted, row, tag, where);
            const double value = to_double(text, where);
            if (value != std::floor(value) || std::abs(value) > 1.0e6) {
                fail_schema(where, "invalid-miller-index", std::string(tag) + " '" + text + "' is not a Miller index");
            }
            return static_cast<int>(value);
        };
        std::vector<std::shared_ptr<ExtractedIntensity>> rows;
        for (const auto& row : extracted->rows) {
            auto item = std::make_shared<ExtractedIntensity>();
            item->structure_id = loop_cell(*extracted, row, "_extracted_intensity.structure_id", where);
            item->index_h = miller(row, "_extracted_intensity.index_h");
            item->index_k = miller(row, "_extracted_intensity.index_k");
            item->index_l = miller(row, "_extracted_intensity.index_l");
            if (item->index_h.get() == 0 && item->index_k.get() == 0 && item->index_l.get() == 0) {
                fail_domain(where, "extracted-intensity-origin",
                            "_extracted_intensity row (0 0 0) of structure '" + item->structure_id.value() +
                                "' is no reflection");
            }
            read_into(item->f_squared,
                      parse_parameter(loop_cell(*extracted, row, spec::extracted_intensity_f_squared.edi_names[0],
                                                where),
                                      where),
                      where);
            rows.push_back(std::move(item));
        }
        experiment.extracted_intensities.assign(std::move(rows));
    }
}

// FullProf's special reflections: one loop of a time-of-flight powder, its three terms each optional, as 0.
// crysta keys each row by its orbit and checks its structure when the project is calculated.
void read_special_reflections(const Block& block, BraggPdExperiment& experiment,
                              const std::string& where) {
    static const std::string prefix = "_special_reflection.";
    block.refuse_items(prefix, where);
    const Loop* special = nullptr;
    for (const Loop& loop : block.loops) {
        if (std::none_of(loop.tags.begin(), loop.tags.end(),
                         [](const std::string& tag) { return tag.rfind(prefix, 0) == 0; })) {
            continue;
        }
        if (special != nullptr) {
            fail_schema(where, "duplicate-loop", "a second _special_reflection loop; the special reflections are one loop");
        }
        special = &loop;
    }
    if (special != nullptr) {
        const auto miller = [&](const std::vector<std::string>& row, const char* tag) {
            const std::string text = loop_cell(*special, row, tag, where);
            const double value = to_double(text, where);
            if (value != std::floor(value) || std::abs(value) > 1.0e6) {
                fail_schema(where, "invalid-miller-index", std::string(tag) + " '" + text + "' is not a Miller index");
            }
            return static_cast<int>(value);
        };
        std::vector<std::shared_ptr<SpecialReflection>> rows;
        for (const auto& row : special->rows) {
            auto item = std::make_shared<SpecialReflection>();
            item->structure_id = loop_cell(*special, row, "_special_reflection.structure_id", where);
            item->index_h = miller(row, "_special_reflection.index_h");
            item->index_k = miller(row, "_special_reflection.index_k");
            item->index_l = miller(row, "_special_reflection.index_l");
            for (Parameter* term : item->parameters()) {
                const std::string tag = term->spec->edi_names[0];
                if (special->column(tag) >= 0) {
                    read_into(*term, parse_parameter(loop_cell(*special, row, tag, where), where), where);
                }
            }
            rows.push_back(std::move(item));
        }
        experiment.special_reflections.assign(std::move(rows));
    }
}

// The declared model, its constants and its term rows (the selector body was proven
// consistent by validate_experiment_selectors).
void read_background(const Block& block, BraggPdExperiment& experiment, const std::string& where) {
    if (const std::string* background_type = block.find("_background.type")) {
        experiment.background_type = *background_type;
    }
    const auto background_constant = [&](const char* tag) -> std::optional<double> {
        const std::string* text = block.find(tag);
        return text == nullptr ? std::nullopt : std::optional<double>(to_double(*text, where));
    };
    experiment.background_origin = background_constant("_background.origin");
    experiment.background_x_min = background_constant("_background.x_min");
    experiment.background_x_max = background_constant("_background.x_max");
    if (experiment.background_origin && *experiment.background_origin == 0.0) {
        fail_domain(where, "background-origin-zero", "_background.origin must be non-zero");
    }
    if (experiment.background_x_min && experiment.background_x_max &&
        !(*experiment.background_x_min < *experiment.background_x_max)) {
        fail_domain(where, "background-domain-empty",
                    "_background.x_min must be below _background.x_max");
    }
    if (const Loop* terms = block.loop_with("_background.coef"); terms != nullptr) {
        // Every term row carries its id, as every loop row does; the id names the coefficient.
        if (terms->column("_background.id") < 0) {
            fail_domain(where, "background-term-id-missing",
                        "the background term loop declares no _background.id: an id is required on every term row");
        }
        std::set<int> orders;
        for (const auto& row : terms->rows) {
            PolynomialTerm term;
            const std::string order_text = loop_cell(*terms, row, "_background.order", where);
            const double order = to_double(order_text, where);
            // Review 1 F2: each model's terms — the Chebyshev series' 0..23 (FullProf's 24), the
            // polynomial's 0..5 (its six); a term may be left out, never added.
            const double highest = experiment.background_type == "chebyshev" ? 23.0 : 5.0;
            if (!(order >= 0.0) || order != std::floor(order) || order > highest) {
                fail_domain(where, "background-order-invalid",
                            "_background.order '" + order_text + "' of a " +
                                experiment.background_type + " background is not an integer in 0.." +
                                std::to_string(static_cast<int>(highest)));
            }
            term.order = static_cast<int>(order);
            if (!orders.insert(term.order).second) {
                fail_domain(where, "background-order-duplicate",
                            "two background terms declare order " + std::to_string(term.order.get()));
            }
            read_into(term.coef,
                      parse_parameter(loop_cell(*terms, row, spec::background_coef.edi_names[0], where), where),
                      where);
            term.id = loop_cell(*terms, row, "_background.id", where);
            experiment.background_terms.push_back(term);
        }
    }

    const Loop* background = block.loop_with("_background.position");
    if (background != nullptr) {
        std::vector<std::shared_ptr<LineSegment>> points;
        for (const auto& row : background->rows) {
            LineSegment point;
            if (background->column("_background.id") >= 0)
                point.id = loop_cell(*background, row, "_background.id", where);
            point.position = to_double(loop_cell(*background, row, "_background.position", where), where);
            read_into(point.intensity,
                      parse_parameter(loop_cell(*background, row,
                                                spec::background_intensity.edi_names[0], where),
                                      where),
                      where);
            points.push_back(std::make_shared<LineSegment>(std::move(point)));
        }
        experiment.background.assign(std::move(points));
    }
}

// The calculation grid of an experiment without measured data, start, end and step: 2θ in degrees, TOF in µs.
struct StartRange {
    std::string min, max, step;
};
const StartRange& start_range(BeamModeEnum mode) {
    static const StartRange two_theta{"10.", "150.", "0.05"};
    static const StartRange time_of_flight{"2000.", "20000.", "10."};
    return mode == BeamModeEnum::CONSTANT_WAVELENGTH ? two_theta : time_of_flight;
}

// The one-loader ruling ("one loader, project contents select calculate vs fit"): a block may
// declare its measured `_data` loop (fit-ready) or its `_data_range.<axis>_min/_max/_step`
// calculation grid, never both. The generated axis carries EMPTY intensity vectors and marks
// the experiment calculation-only, so a grid can never be read back as an observation.
void read_data_range(const Block& block, BraggPdExperiment& experiment, BeamModeEnum mode,
                     const std::string& where) {
    const std::string axis_leaf = mode == BeamModeEnum::CONSTANT_WAVELENGTH
                                      ? "two_theta"
                                      : "time_of_flight";
    const std::string prefix = "_data_range." + axis_leaf;
    const std::string* min_text = block.find(prefix + "_min");
    const std::string* max_text = block.find(prefix + "_max");
    const std::string* step_text = block.find(prefix + "_step");
    // A CIF without a measured pattern crysta can read is a simulation, as an experiment made without data is.
    if (block.from_cif && !experiment.data.has_value() && experiment.data_path.empty() && min_text == nullptr &&
        max_text == nullptr && step_text == nullptr) {
        const StartRange& range = start_range(mode);
        min_text = &range.min;
        max_text = &range.max;
        step_text = &range.step;
    }
    if (min_text != nullptr || max_text != nullptr || step_text != nullptr) {
        if (experiment.data.has_value()) {
            fail_domain(where, "data-and-range-declared",
                        "declares both an embedded _data loop and a " + prefix +
                            " grid - a project selects calculate or fit by declaring exactly "
                            "one of them");
        }
        if (min_text == nullptr || max_text == nullptr || step_text == nullptr) {
            fail_schema(where, "partial-data-range",
                        prefix +
                            "_min/_max/_step must be declared together - a partial range "
                            "cannot generate a grid");
        }
        const double min_value = to_double(*min_text, where);
        const double max_value = to_double(*max_text, where);
        const double step_value = to_double(*step_text, where);
        if (!(step_value > 0.0) || !(max_value > min_value)) {
            fail_domain(where, "unusable-data-range",
                        prefix + " needs step > 0 and max > min");
        }
        PdDataBase generated;
        std::vector<double> axis_values;
        const auto count =
            static_cast<std::size_t>(std::floor((max_value - min_value) / step_value)) + 1;
        axis_values.reserve(count);
        for (std::size_t index = 0; index < count; ++index) {
            // Multiply, then add, in two statements so no compiler fuses them: crysta builds
            // this grid unfused on every platform, and a save checks they agree bit for bit.
            const double offset = static_cast<double>(index) * step_value;
            axis_values.push_back(min_value + offset);
        }
        (mode == BeamModeEnum::CONSTANT_WAVELENGTH ? generated.two_theta
                                                   : generated.time_of_flight) =
            std::move(axis_values);
        experiment.data = std::move(generated);
        experiment.calculation_only = true;
    }
}

BraggPdExperiment parse_experiment_block(const Block& block, const std::string& where, bool embedded_only);

BraggPdExperiment parse_experiment_block(const Block& block, const std::string& where, bool embedded_only) {
    require_edi_schema(block, where);
    validate_known_tags(block, where);
    if (block_has_tag(block, detail::kModeReferenceKey)) {
        fail_schema(where, "structure-metadata-in-experiment", std::string(detail::kModeReferenceKey) + " belongs to a structure");
    }
    if (const std::string* form = block.find("_experiment_type.sample_form");
        form != nullptr && *form == "single crystal") {
        return single_crystal_from_block(block, where);
    }
    BraggPdExperiment experiment;
    experiment.name = block.name;
    // Resolve the experiment kind from the `_peak_profile.function` family cross-validated against
    // `_experiment_type.beam_mode` (the shipped four-case matrix), then validate the per-family
    // registry before decoding any body field.
    const ResolvedExperimentKind resolved = resolve_experiment_kind(block, where);
    // The typed profile is always engaged after a load (mirroring the historical always-set
    // token); the typed beam-mode axis is engaged iff the block declared the tag, so the writer
    // can reproduce a tag-absent file byte-for-byte (ExperimentBase::effective_beam_mode carries the
    // dispatch for the absent case).
    experiment.peak.type =
        resolved.declared.value_or(resolved.mode == BeamModeEnum::CONSTANT_WAVELENGTH
                                       ? std::string(kPeakCwlDefault)
                                       : std::string(kPeakJorgensen));
    if (resolved.beam_declared) {
        experiment.experiment_type.beam_mode = resolved.mode;
    }
    // The other three typed axes — presence-tracked reads with fail-closed token decoding; an
    // absent tag leaves the declared edi default in force.
    if (const std::string* form = block.find("_experiment_type.sample_form")) {
        if (*form == "powder") {
            experiment.experiment_type.sample_form = SampleFormEnum::POWDER;
        } else if (*form == "single crystal") {
            experiment.experiment_type.sample_form = SampleFormEnum::SINGLE_CRYSTAL;
        } else {
            fail_schema(where, "unknown-sample-form",
                        "_experiment_type.sample_form '" + *form +
                          "' is not a known token (expected 'powder' or 'single crystal')");
        }
    }
    if (const std::string* probe = block.find("_experiment_type.radiation_probe")) {
        if (*probe == "neutron") {
            experiment.experiment_type.radiation_probe = RadiationProbeEnum::NEUTRON;
        } else if (*probe == "xray") {
            experiment.experiment_type.radiation_probe = RadiationProbeEnum::XRAY;
        } else {
            fail_schema(where, "unknown-radiation-probe",
                        "_experiment_type.radiation_probe '" + *probe +
                          "' is not a known token (expected 'neutron' or 'xray')");
        }
    }
    if (const std::string* scattering = block.find("_experiment_type.scattering_type")) {
        if (*scattering == "bragg") {
            experiment.experiment_type.scattering_type = ScatteringTypeEnum::BRAGG;
        } else if (*scattering == "total") {
            experiment.experiment_type.scattering_type = ScatteringTypeEnum::TOTAL;
        } else {
            fail_schema(where, "unknown-scattering-type",
                        "_experiment_type.scattering_type '" + *scattering +
                          "' is not a known token (expected 'bragg' or 'total')");
        }
    }
    // ADR-0067 §1, ADR-0014: the scattering-source selectors — each only on an experiment of its
    // probe, known values only, kept exactly as written. The rule is edi/selectors.hpp's
    // scattering_source_refusal, shared with the app's selector so the two cannot differ; the
    // order, codes and messages are unchanged.
    for (const ScatteringSourceItem item :
         {ScatteringSourceItem::XRAY_FORM_FACTOR, ScatteringSourceItem::XRAY_DISPERSION,
          ScatteringSourceItem::NEUTRON_SCATTERING_LENGTH}) {
        const std::string* value = block.find(scattering_source_tag(item));
        if (value == nullptr) {
            continue;
        }
        if (const auto refusal = scattering_source_refusal(
                experiment.experiment_type.effective_radiation_probe(), item, *value)) {
            fail_schema(where, refusal->code, refusal->message);
        }
        (item == ScatteringSourceItem::XRAY_FORM_FACTOR  ? experiment.xray_form_factor
         : item == ScatteringSourceItem::XRAY_DISPERSION ? experiment.xray_dispersion
                                                         : experiment.neutron_scattering_length) = *value;
    }
    read_description(block, experiment, where);
    read_dataset_weight(block, experiment, where);
    read_data_source(block, experiment, where);  // a path is read by the project's loader
    read_background_estimate(block, experiment, where);
    validate_experiment_selectors(block, resolved.peak_type, resolved.mode, where);
    experiment.peak.cutoff_fwhm = to_double(block.require("_peak_profile.cutoff_widths", where), where);
    read_token(block, "peak_profile.width_model", "_peak_profile.width_model", experiment.peak.width_model, where);

    // The size and strain terms an older TOF file declares for the whole experiment, moved to
    // each linked phase below.
    std::array<std::optional<Parameter>, 4> legacy_isotropic;
    if (resolved.mode == BeamModeEnum::CONSTANT_WAVELENGTH) {
        read_cwl_items(block, experiment, resolved.peak_type, where);
    } else {
        read_spec_into(block, experiment.instrument.setup_twotheta_bank, where);

        // Tof-pseudo-voigt requires only its three Gaussian variance coefficients — no back-to-back
        // exponentials (never read by its kernel) and size/strain at diffraction-lib's default 0 —
        // exactly crysta's loader rule; every other TOF type requires them all.
        const bool pseudo_voigt = resolved.peak_type == kPeakTofPseudoVoigt;
        const auto read_tof = [&](Parameter& field) {
            if (pseudo_voigt && !block_has_tag(block, field.spec->edi_names[0])) {
                return;  // stays at its {0, 0, false} default
            }
            read_spec_into(block, field, where);
        };
        read_tof(experiment.peak.rise_alpha_0);
        read_tof(experiment.peak.rise_alpha_1);
        read_tof(experiment.peak.decay_beta_0);
        if (resolved.peak_type == kPeakTofIkedaCarpenter) {
            experiment.peak.storage_kappa =
                require_spec_parameter(block, spec::peak_storage_kappa, where);
        } else {
            read_tof(experiment.peak.decay_beta_1);
        }
        read_spec_into(block, experiment.peak.broad_gauss_sigma_0, where);
        read_spec_into(block, experiment.peak.broad_gauss_sigma_1, where);
        read_spec_into(block, experiment.peak.broad_gauss_sigma_2, where);
        for (std::size_t i = 0; i < kLegacyIsotropicTags.size(); ++i) {
            if (const std::string* token = block.find(kLegacyIsotropicTags[i])) {
                if (!detail::has_legacy_experiment_widths(block.require("_edi.schema_version", where))) {
                    fail_schema(where, "scalar-microstructure-item",
                                std::string(kLegacyIsotropicTags[i]) + " must be in a phase loop");
                }
                legacy_isotropic[i] = parse_parameter(*token, where);
            }
        }
        // The JvD Lorentzian block. `validate_experiment_selectors` has already proven the five
        // tags are all present exactly when the selector is 'tof_jorgensen_von_dreele', so a pure
        // Jorgensen experiment leaves them at their {0, 0, false} defaults (no profile
        // contribution).
        if (pseudo_voigt) {
            // The pseudo-Voigt's Lorentzian block is optional tag by tag (default 0).
            read_tof(experiment.peak.broad_lorentz_gamma_0);
            read_tof(experiment.peak.broad_lorentz_gamma_1);
            read_tof(experiment.peak.broad_lorentz_gamma_2);
        } else if (block_has_tag(block, kLorentzTags[0])) {
            read_spec_into(block, experiment.peak.broad_lorentz_gamma_0, where);
            read_spec_into(block, experiment.peak.broad_lorentz_gamma_1, where);
            read_spec_into(block, experiment.peak.broad_lorentz_gamma_2, where);
        }

        read_spec_into(block, experiment.instrument.calib_d_to_tof_offset, where);
        read_spec_into(block, experiment.instrument.calib_d_to_tof_linear, where);
        read_spec_into(block, experiment.instrument.calib_d_to_tof_quadratic, where);
        // The reciprocal term is OPTIONAL on read — every project edi wrote before this change
        // lacks the tag (the writer dropped it, deviation D15) — and defaults to the fixed 0
        // crysta's own loader produces; the writer below always emits it, as crysta's does, so a
        // value set through the model survives a rewrite.
        if (block_has_tag(block, spec::instrument_d_to_tof_reciprocal.edi_names[0])) {
            read_spec_into(block, experiment.instrument.calib_d_to_tof_reciprocal, where);
        }
    }

    read_absorption(block, experiment, resolved.mode, where);

    read_surface_roughness(block, experiment, where);

    // No loop: the experiment links no structure (one made before any structure existed, or whose structures were
    // removed); it calculates as background alone and cannot be fitted.
    try {
        experiment.linked_structures.assign(read_linked_structures(block, where));
    } catch (const std::invalid_argument& error) {
        fail_domain(where, "duplicate-id", error.what());
    }

    read_preferred_orientation(block, experiment, resolved.mode, where);

    read_microstructure(block, experiment, legacy_isotropic, where);

    // A powder's regions are on its pattern's axis, and it leaves out no reflection by its indices.
    if (block_has_tag(block, "_excluded_reflection.id") || block.rows_with("_excluded_reflection.index_h", where)) {
        fail_schema(where, "single-crystal-category-on-powder",
                    "_excluded_reflection on a powder: only a single crystal leaves out reflections by their indices");
    }
    read_instrument_resolution(block, experiment, resolved.mode != BeamModeEnum::CONSTANT_WAVELENGTH, where);
    if (instrument_check_deferred == nullptr) check_instrument_readable(experiment, where);

    // One region may be written as items rather than a loop, on the pattern's own axis.
    if (const std::vector<ExcludedRegionText> rows = excluded_region_rows(block, where); !rows.empty()) {
        std::vector<std::shared_ptr<ExcludedRegion>> regions;
        for (const ExcludedRegionText& row : rows) {
            if (row.axis) {
                fail_schema(where, "single-crystal-item-on-powder",
                            "_excluded_region.axis on a powder, whose excluded regions are on its pattern's axis");
            }
            ExcludedRegion region(to_double(row.start, where), to_double(row.end, where));
            if (row.id) region.id = *row.id;
            regions.push_back(std::make_shared<ExcludedRegion>(region));
        }
        experiment.excluded_regions.assign(std::move(regions));
    }

    read_extracted_intensities(block, experiment, where);

    read_special_reflections(block, experiment, where);

    experiment.carried_calculation =
        block_has_tag(block, "_data.intensity_calc") || block_has_tag(block, "_refln.intensity_calc");

    // The file's reflections, kept as read (model.hpp ExperimentBase::carried_reflections). One reflection given as
    // items is a whole row or refuses, as on a single crystal.
    const auto reflections = block.rows_with("_refln.index_h", where, true);
    const bool numbered = reflections != nullptr && reflections->column("_refln.id") >= 0;
    if (const Loop* refln = numbered ? reflections.get() : block.loop_with("_refln.id"); refln != nullptr) {
        CarriedLoop carried;
        std::vector<std::string> columns;
        columns.reserve(refln->tags.size());
        for (const std::string& tag : refln->tags) {
            columns.push_back(tag.rfind("_refln.", 0) == 0 ? tag.substr(7) : tag);
        }
        carried.columns = std::move(columns);
        std::vector<std::vector<std::string>> rows = refln->rows;
        const int strain = refln->column("_refln.strain");
        if (strain >= 0) {
            const bool older = detail::holds_older_units(block.require("_edi.schema_version", where));
            const auto change = detail::reflection_strain_unit_change();
            for (std::size_t row = 0; row < rows.size(); ++row) {
                std::string& cell = rows[row][static_cast<std::size_t>(strain)];
                if (gives_value(cell, refln->mark(refln->rows[row], strain), "_refln.strain", where) && older)
                    cell = shortest_text(change(to_double(cell, where)));
            }
        }
        carried.rows = std::move(rows);
        experiment.carried_reflections = std::move(carried);
    }

    read_background(block, experiment, where);
    if (block.find(detail::single_crystal_resolution_key()) != nullptr) {  // the resolution limit
        fail_domain(where, "resolution-limit",
                    std::string(detail::single_crystal_resolution_key()) +
                        ", a single crystal's limit, on a powder; a powder declares its range by its axis' _min, "
                        "_max and _step");
    }
    experiment.data = parse_measured_data(block, resolved.mode, where);
    if (embedded_only && !experiment.data.has_value()) {
        throw IoError("assistant result requires embedded measured data; generated grids are unsupported: " + where);
    }

    read_data_range(block, experiment, resolved.mode, where);
    if (experiment.data && !experiment.calculation_only && !only_zero_counts(experiment.data->intensity_meas.get())) {
        const std::vector<double>& su = experiment.data->intensity_meas_su.get();
        const std::vector<PointExclusion> rows = point_exclusions(experiment);
        for (std::size_t i = 0; i < su.size(); ++i) {
            // A zero beside positive ones marks a point no fit takes (ADR-0126). Zeros alone stay
            // only where no intensity is positive, and are no uncertainties.
            if (su[i] == 0.0 && !rows[i].out()) {
                fail_domain(where, "non-positive-sigma", "non-positive " + std::string(kDataSigma) + " '0'");
            }
        }
    }
    settle_loaded_background_estimate(experiment);  // ADR-0040: once the points and data are loaded
    return experiment;
}

// By crysta's rules: every time-of-flight calibration must grow with d, for the bank and each special
// reflection row, with both ends of the measured points on that branch; and the Ikeda-Carpenter domain: the rate times,
// the widths and slow time over the fast time and the storage, over the experiment's own grid when it
// has one, else beta_0 alone (and alpha_0 when alpha_1 is 0). Run where an experiment is read and
// again once its linked data file is, and on every imported project.
// The reason, or empty.
std::string tof_domain_text(const BraggPdExperiment& experiment, bool grid_known, double tof_min, double tof_max) {
    const auto& peak = experiment.peak;
    const auto& instrument = experiment.instrument;
    // Each special reflection is calculated with its own phase's coefficients plus its own
    // additions; a phase holding fixed coefficients (a later FullProf phase) uses them.
    const auto own_profile = [&experiment](const std::string& structure_id) {
        return std::any_of(experiment.linked_structures.begin(),
                           experiment.linked_structures.end(), [&structure_id](const auto& link) {
                               return !link->fixed_peak_profile.get().empty() &&
                                      link->structure_id.value() == structure_id;
                           });
    };
    // `phase` keeps one structure's rows; empty keeps the rows calculated with the shared profile,
    // and `all` every row (the calibration does not depend on the profile).
    const auto specials_of = [&](const std::string& phase, bool all = false) {
        std::vector<detail::TofSpecialTerms> specials;
        for (const auto& row : experiment.special_reflections) {
            const std::string& id = row->structure_id.value();
            if (!all && (phase.empty() ? own_profile(id) : id != phase)) continue;
            specials.push_back({row->broad_gauss_sigma_0.value, row->broad_lorentz_gamma_0.value,
                                row->calib_d_to_tof_offset.value, "[" + row->id.value() + "]"});
        }
        return specials;
    };
    if (const std::string calibration = detail::tof_calibration_load_message(
            instrument.calib_d_to_tof_offset.value, instrument.calib_d_to_tof_linear.value,
            instrument.calib_d_to_tof_quadratic.value, grid_known, tof_min, tof_max,
            specials_of({}, true));
        !calibration.empty())
        return calibration;
    if (peak.type.value_or("") != kPeakTofIkedaCarpenter) return {};
    // crysta's 14 profile slots, kappa in the fourth (0 when unset, as crysta reads it). A phase
    // with its own fixed coefficients (a later FullProf phase) is calculated with them, so it is
    // checked with them too.
    const auto check = [&](const detail::FixedPeakProfile& fixed, const std::string& phase) {
        const auto value = [&fixed](const Parameter& parameter) {
            if (parameter.spec != nullptr)
                if (const auto found = fixed.find(parameter.spec->name); found != fixed.end())
                    return found->second;
            return parameter.value.get();
        };
        double kappa = peak.storage_kappa.has_value() ? value(*peak.storage_kappa) : 0.0;
        if (!peak.storage_kappa.has_value())
            if (const auto found = fixed.find("storage_kappa"); found != fixed.end())
                kappa = found->second;
        const std::array<double, 14> slots{
            value(peak.rise_alpha_0),          value(peak.rise_alpha_1),
            value(peak.decay_beta_0),          kappa,
            value(peak.broad_gauss_sigma_0),   value(peak.broad_gauss_sigma_1),
            value(peak.broad_gauss_sigma_2),   0.0,
            0.0,                             value(peak.broad_lorentz_gamma_0),
            value(peak.broad_lorentz_gamma_1), value(peak.broad_lorentz_gamma_2),
            0.0, 0.0};
        return detail::ikeda_carpenter_load_message(
            slots, instrument.setup_twotheta_bank.value, instrument.calib_d_to_tof_offset.value,
            instrument.calib_d_to_tof_linear.value, instrument.calib_d_to_tof_quadratic.value,
            grid_known, tof_min, tof_max, specials_of(phase));
    };
    if (std::string domain = check({}, {}); !domain.empty()) return domain;
    for (const auto& link : experiment.linked_structures) {
        if (!link->enabled.get() || link->fixed_peak_profile.get().empty()) continue;
        const auto fixed = detail::parse_fixed_peak_profile(link->fixed_peak_profile.get());
        if (const std::string domain = check(fixed, link->structure_id.value()); !domain.empty())
            return "phase '" + link->structure_id.value() + "': " + domain;
    }
    return {};
}

static void refuse_ikeda_carpenter_rate_times(const BraggPdExperiment& experiment, const std::string& where) {
    // A single crystal has no powder calibration to check.
    if (experiment.effective_beam_mode() != BeamModeEnum::TIME_OF_FLIGHT ||
        experiment.experiment_type.sample_form == SampleFormEnum::SINGLE_CRYSTAL)
        return;
    // Known once the grid is embedded, generated or read from the linked file; a supplied grid whose
    // ends have no d under the calibration is refused, never taken as not known.
    const bool grid_known = experiment.data.has_value() && experiment.data->time_of_flight.has_value() &&
                            !experiment.data->time_of_flight->empty();
    double tof_min = std::numeric_limits<double>::quiet_NaN();
    double tof_max = tof_min;
    if (grid_known) {
        // A point that was not measured needs no d-spacing: a file can be padded from before the offset (ADR-0126).
        std::tie(tof_min, tof_max) =
            measured_axis_ends(*experiment.data->time_of_flight, experiment.data->intensity_meas_su.get());
    }
    if (const std::string problem = tof_domain_text(experiment, grid_known, tof_min, tof_max); !problem.empty())
        throw IoError(where + ": experiment '" + experiment.name + "': " + problem);
}

// Every serialized experiment is admitted here, before anything hydrates it: text, a file on its
// own, a project's files and the Python factories all parse through this one boundary, so an
// experiment naming more than one source for its data is refused whichever way it arrives
// (crysta's linked-data ADR).
BraggPdExperiment experiment_from_block(const Block& block, const std::string& where, bool embedded_only = false) {
    if (block.find(detail::kModeFamiliesKey) || block.loop_with(detail::kModeFamiliesKey)) {
        fail_schema(where, "structure-metadata-in-experiment", std::string(detail::kModeFamiliesKey) + " belongs to a structure");
    }
    BraggPdExperiment experiment = parse_experiment_block(block, where, embedded_only);
    if (const std::string ambiguous = ambiguous_data_source(experiment); !ambiguous.empty())
        throw IoError(where + ": experiment '" + experiment.name + "' " + ambiguous);
    if (detail::DeferInstrumentCheck::current() == nullptr) refuse_ikeda_carpenter_rate_times(experiment, where);
    return experiment;
}

// ---- .edi writing ---------------------------------------------------------------------------------

[[maybe_unused]] std::string format_double(double value) {
    char buffer[64];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    return std::string(buffer, result.ptr);
}

std::string format_fixed(double value, int ndec) {
    return std::format("{:.{}f}", value, ndec);
}

// Parse a fixed-point string back to a double as the loader reads it (the round-trip probe below), so a
// subnormal value round-trips at the same decimals on every platform.
double parse_fixed(const std::string& text) {
    double out = 0.0;
    return detail::read_number(text, out) == detail::NumberToken::ok ? out : std::numeric_limits<double>::quiet_NaN();
}

// Minimal number of decimals for which `format_fixed(value, ndec)` round-trips `value` exactly —
// i.e. the shortest FIXED-POINT (no exponent) rendering. `format_double` uses exponent notation for
// extreme magnitudes (`1e-07`), which the mantissa grammar rejects inside a bracket, so a bracketed
// value must go through this instead.
[[maybe_unused]] int fixed_round_trip_ndec(double value) {
    for (int ndec = 0; ndec <= 340; ++ndec) {
        if (parse_fixed(format_fixed(value, ndec)) == value) {
            return ndec;
        }
    }
    return 340;
}

// The parameter slot walk: per refinable scalar, its `_fit_parameter.id` slot, its diffraction-lib
// unique name (`<datablock>.<category>[.<entry>].<name>`, the `_alias.parameter_unique_name`
// spelling) and the parameter, in crysta's storage/dictionary order, mirroring crysta's
// core/fit_state.hpp byte-for-byte (the slot grammar is the shared `.edi` `_fit_parameter.id`
// schema; the two writers must emit identical rows for one project). One walk serves writer and
// loader, and both spellings, so they cannot drift.
template <typename ParameterPtr>
struct ParameterSlot {
    std::string id;
    std::string unique_name;
    ParameterPtr parameter{};
    const ExperimentBase* experiment = nullptr;  // the one that owns it; null for a structure's
};

// A structure or an experiment the walk spells by a new name, as it will be once the rename is written: the
// structure by its canonical key (its links and texture rows follow it), the experiment by its own name.
struct KeyRename {
    std::string structure;
    const ExperimentBase* experiment = nullptr;
    std::string to;
};

template <typename ProjectT>
auto parameter_slots(ProjectT& project, const KeyRename* rename = nullptr, const Parameter* selected = nullptr, std::size_t maximum_name_bytes = 0, std::size_t* scratch_bytes = nullptr, std::size_t scratch_limit = 0) {
    using ParameterPtr = decltype(&project.structures.front()->cell.length_a);
    std::vector<ParameterSlot<ParameterPtr>> slots;
    const auto source = [selected,maximum_name_bytes,scratch_bytes,scratch_limit](const std::string& value) -> const std::string& {
        if(selected && value.size()>maximum_name_bytes)throw std::length_error("Parameter spelling source exceeds capacity");
        if(scratch_bytes && value.size()>(scratch_limit-*scratch_bytes)/16)
            throw std::length_error("Relation spelling scratch exceeds capacity");
        return value;  // NOLINT(bugprone-return-const-ref-from-parameter): called only on the project's own names
    };
    if(selected)slots.reserve(1);
    const ExperimentBase* walked = nullptr;  // the experiment whose slots are being added
    const auto add = [&slots,&walked,selected,scratch_bytes,scratch_limit](ParameterPtr parameter,const auto& names) {
        if(selected && parameter!=selected)return; // No unrelated member formatting/allocation.
        if(selected && !slots.empty())throw std::invalid_argument("Parameter spelling member is ambiguous");
        if(scratch_bytes && scratch_limit-*scratch_bytes<8*sizeof(std::string)+std::size_t{8}*64)throw std::length_error("Relation spelling scratch exceeds capacity");
        auto pair=names();
        if(scratch_bytes) {
            // Original slot vector, returned named vector and lookup map overlap.
            const auto add_bytes=[&](std::size_t bytes){if(bytes>scratch_limit-*scratch_bytes)throw std::length_error("Relation spelling scratch exceeds capacity");*scratch_bytes+=bytes;};
            add_bytes(2*sizeof(ParameterSlot<ParameterPtr>)+2*sizeof(NamedParameter)+sizeof(std::pair<const std::string,const Parameter*>)+5*sizeof(void*));
            for(unsigned copy=0;copy<4;++copy){add_bytes(pair.first.size()+1);add_bytes(pair.second.size()+1);}
            return;
        }
        slots.push_back({std::move(pair.first),std::move(pair.second),parameter,walked});
    };
    const auto structure_name = [rename,&source](const std::string& name) -> const std::string& {
        const bool renamed =
            rename != nullptr && !rename->structure.empty() && datablock_key(name, "structure") == rename->structure;
        return source(renamed ? rename->to : name);
    };
    const auto experiment_name = [rename,&source](const ExperimentBase& experiment) -> const std::string& {
        return source(rename != nullptr && rename->experiment == &experiment ? rename->to : experiment.name.value());
    };
    // Several structures name each one's slots by its datablock key, as crysta's fit_state.hpp; one
    // structure keeps `structure.`.
    const bool several_structures = project.structures.size() > 1;
    for (auto& structure_item : project.structures) {
        auto& structure = *structure_item;
        const auto block = [&] {return datablock_key(source(structure_name(structure.name.value())), "structure");};
        const auto base = [&] {return several_structures ? "structure." + block() + "." : std::string("structure.");};
        const auto cell = [&](const char* name, ParameterPtr parameter) {
            add(parameter,[&] {return std::pair<std::string,std::string>{base() + "cell." + name,block() + ".cell." + name};});
        };
        cell("length_a", &structure.cell.length_a);
        cell("length_b", &structure.cell.length_b);
        cell("length_c", &structure.cell.length_c);
        cell("angle_alpha", &structure.cell.angle_alpha);
        cell("angle_beta", &structure.cell.angle_beta);
        cell("angle_gamma", &structure.cell.angle_gamma);
        for (auto& site_item : structure.atom_sites) {
            auto& site = *site_item;
            const auto prefix = [&] {return base() + source(site.id.value()) + ".";};
            const auto unique = [&] {return block() + ".atom_site." + source(site.id.value()) + ".";};
            add(&site.fract_x,[&] {return std::pair<std::string,std::string>{prefix() + "fract_x",unique() + "fract_x"};});
            add(&site.fract_y,[&] {return std::pair<std::string,std::string>{prefix() + "fract_y",unique() + "fract_y"};});
            add(&site.fract_z,[&] {return std::pair<std::string,std::string>{prefix() + "fract_z",unique() + "fract_z"};});
            add(&site.occupancy,[&] {return std::pair<std::string,std::string>{prefix() + "occupancy",unique() + "occupancy"};});
            add(&site.adp_iso,[&] {return std::pair<std::string,std::string>{prefix() + "adp_iso",unique() + "adp_iso"};});
        }
        // The anisotropic sites' tensors, after every site (crysta's fit_state.hpp order).
        for (auto& tensor_item : structure.atom_site_aniso) {
            auto& tensor = *tensor_item;
            const auto prefix = [&] {return base() + source(tensor.id.value()) + ".";};
            const auto unique = [&] {return block() + ".atom_site_aniso." + source(tensor.id.value()) + ".";};
            add(&tensor.adp_11,[&] {return std::pair<std::string,std::string>{prefix() + "adp_11",unique() + "adp_11"};});
            add(&tensor.adp_22,[&] {return std::pair<std::string,std::string>{prefix() + "adp_22",unique() + "adp_22"};});
            add(&tensor.adp_33,[&] {return std::pair<std::string,std::string>{prefix() + "adp_33",unique() + "adp_33"};});
            add(&tensor.adp_12,[&] {return std::pair<std::string,std::string>{prefix() + "adp_12",unique() + "adp_12"};});
            add(&tensor.adp_13,[&] {return std::pair<std::string,std::string>{prefix() + "adp_13",unique() + "adp_13"};});
            add(&tensor.adp_23,[&] {return std::pair<std::string,std::string>{prefix() + "adp_23",unique() + "adp_23"};});
        }
        // The magnetic sites' moments, after every tensor (crysta's fit_state.hpp order; edi ADR-0078).
        for (auto& moment_item : structure.atom_site_moment) {
            auto& moment = *moment_item;
            const auto prefix = [&] {return base() + source(moment.id.value()) + ".";};
            const auto unique = [&] {return block() + ".atom_site_moment." + source(moment.id.value()) + ".";};
            add(&moment.crystalaxis_x,[&] {return std::pair<std::string,std::string>{prefix() + "crystalaxis_x",unique() + "crystalaxis_x"};});
            add(&moment.crystalaxis_y,[&] {return std::pair<std::string,std::string>{prefix() + "crystalaxis_y",unique() + "crystalaxis_y"};});
            add(&moment.crystalaxis_z,[&] {return std::pair<std::string,std::string>{prefix() + "crystalaxis_z",unique() + "crystalaxis_z"};});
            // A moment in spherical form: its three values after its components, as crysta lists them.
            if (moment.spherical_form.get()) {
                add(&moment.spherical_modulus,[&] {return std::pair<std::string,std::string>{prefix() + "spherical_modulus",unique() + "spherical_modulus"};});
                add(&moment.spherical_polar,[&] {return std::pair<std::string,std::string>{prefix() + "spherical_polar",unique() + "spherical_polar"};});
                add(&moment.spherical_azimuthal,[&] {return std::pair<std::string,std::string>{prefix() + "spherical_azimuthal",unique() + "spherical_azimuthal"};});
            }
        }
        // The magnetic atom types' form-factor coefficients, after every moment (crysta's order).
        for (auto& row_item : structure.magnetic_form_factors) {
            auto& row = *row_item;
            const auto prefix = [&] {return base() + source(row.id.value()) + ".";};
            const auto unique = [&] {return block() + ".magnetic_form_factor." + source(row.id.value()) + ".";};
            add(&row.j2_coefficient,[&] {return std::pair<std::string,std::string>{prefix() + "j2_coefficient",unique() + "j2_coefficient"};});
            add(&row.j4_coefficient,[&] {return std::pair<std::string,std::string>{prefix() + "j4_coefficient",unique() + "j4_coefficient"};});
            add(&row.j6_coefficient,[&] {return std::pair<std::string,std::string>{prefix() + "j6_coefficient",unique() + "j6_coefficient"};});
        }
        // A Mode-based structure's amplitudes, `iso_<type>mode.<number>.value`, after every form factor (crysta's order).
        for (auto& row_item : structure.mode_amplitudes) {
            auto& row = *row_item;
            const std::string name = "iso_" + row.type() + "mode." + row.number() + ".value";
            add(&row.value,[&, name] {return std::pair<std::string,std::string>{base() + name,block() + "." + name};});
        }
    }
    for (auto& experiment_item : project.experiments) {
        auto& experiment = *experiment_item;
        walked = &experiment;
        // ADR-0016: the canonical datablock key, as crysta's writer composes it.
        const auto prefix = [&] {return datablock_key(source(experiment_name(experiment)), "experiment") + ".";};
        // A link with no structure id names its scale by the project's structure, as crysta's walk
        // does (structure_link_id). Every link prefixes its own slots by its structure, whatever their
        // number, as every loop row is named by its id (the owner, 2026-10-11).
        const auto entry_of = [&](const std::string& linked) {
            return datablock_key(
                source(structure_name(linked.empty() && !project.structures.empty() ? project.structures.front()->name.value()
                                                                             : linked)),
                "structure");
        };
        const auto phase_prefix = [&](const std::string& structure_id) { return prefix() + entry_of(structure_id) + "."; };
        const auto peak = [&](const std::string& name, ParameterPtr parameter) {
            const char* category = name.starts_with("mixing_eta_") ? "peak_profile." : "instrument_profile.";
            add(parameter,[&] {return std::pair<std::string,std::string>{prefix() + name,prefix() + category + name};});
        };
        const auto instrument = [&](const std::string& name, ParameterPtr parameter) {
            add(parameter,[&] {return std::pair<std::string,std::string>{prefix() + name,prefix() + "instrument." + name};});
        };
        const auto absorption = [&](const std::string& name, ParameterPtr parameter) {
            add(parameter,[&] {return std::pair<std::string,std::string>{prefix() + name,prefix() + "absorption." + name};});
        };
        if (experiment.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT) {
            peak("rise_alpha_0", &experiment.peak.rise_alpha_0);
            peak("rise_alpha_1", &experiment.peak.rise_alpha_1);
            peak("decay_beta_0", &experiment.peak.decay_beta_0);
            if (ikeda_carpenter_slot(experiment)) {
                peak("storage_kappa", &*experiment.peak.storage_kappa);
            } else {
                peak("decay_beta_1", &experiment.peak.decay_beta_1);
            }
            peak("broad_gauss_sigma_0", &experiment.peak.broad_gauss_sigma_0);
            peak("broad_gauss_sigma_1", &experiment.peak.broad_gauss_sigma_1);
            peak("broad_gauss_sigma_2", &experiment.peak.broad_gauss_sigma_2);
            peak("broad_lorentz_gamma_0", &experiment.peak.broad_lorentz_gamma_0);
            peak("broad_lorentz_gamma_1", &experiment.peak.broad_lorentz_gamma_1);
            peak("broad_lorentz_gamma_2", &experiment.peak.broad_lorentz_gamma_2);
            instrument("calib_d_to_tof_offset", &experiment.instrument.calib_d_to_tof_offset);
            instrument("calib_d_to_tof_linear", &experiment.instrument.calib_d_to_tof_linear);
            instrument("calib_d_to_tof_quadratic", &experiment.instrument.calib_d_to_tof_quadratic);
            instrument("calib_d_to_tof_reciprocal", &experiment.instrument.calib_d_to_tof_reciprocal);
        } else {
            if (experiment.peak.broad_gauss_u) {
                peak("broad_gauss_u", &*experiment.peak.broad_gauss_u);
            }
            if (experiment.peak.broad_gauss_v) {
                peak("broad_gauss_v", &*experiment.peak.broad_gauss_v);
            }
            if (experiment.peak.broad_gauss_w) {
                peak("broad_gauss_w", &*experiment.peak.broad_gauss_w);
            }
            if (experiment.peak.broad_lorentz_x) {
                peak("broad_lorentz_x", &*experiment.peak.broad_lorentz_x);
            }
            if (experiment.peak.broad_lorentz_y) {
                peak("broad_lorentz_y", &*experiment.peak.broad_lorentz_y);
            }
            if (experiment.peak.broad_lorentz_z) {
                peak("broad_lorentz_z", &*experiment.peak.broad_lorentz_z);
            }
            if (experiment.peak.mixing_eta_0) {
                peak("mixing_eta_0", &*experiment.peak.mixing_eta_0);
            }
            if (experiment.peak.mixing_eta_1) {
                peak("mixing_eta_1", &*experiment.peak.mixing_eta_1);
            }
            // The asymmetry coefficients the declared rung carries. Each slot is named by its
            // storage member, never by the parameter's descriptor, which a native caller may leave
            // null.
            using Named = std::pair<const char*, OptionalParameter*>;
            for (const auto& [name, asym] :
                 {Named{"asym_fcj_sl", &experiment.peak.asym_fcj_1},
                  Named{"asym_fcj_dl", &experiment.peak.asym_fcj_2},
                  Named{"asym_bb_a0", &experiment.peak.asym_beba_a0},
                  Named{"asym_bb_b0", &experiment.peak.asym_beba_b0},
                  Named{"asym_bb_a1", &experiment.peak.asym_beba_a1},
                  Named{"asym_bb_b1", &experiment.peak.asym_beba_b1},
                  Named{"asym_bb_limit", &experiment.peak.asym_beba_limit}}) {
                if (*asym) {
                    peak(name, &**asym);
                }
            }
            if (experiment.instrument.calib_twotheta_offset) {
                instrument("calib_twotheta_offset", &*experiment.instrument.calib_twotheta_offset);
            }
            if (experiment.instrument.setup_wavelength) {
                instrument("setup_wavelength", &*experiment.instrument.setup_wavelength);
            }
            // Crysta's instrument[2]/[3], after the pair (its storage order);: then the X-ray
            // polarization pair, its instrument[4]/[5], and the K-alpha doublet, [6]/[7].
            for (const auto& [name, shift] :
                 {Named{"calib_sample_displacement", &experiment.instrument.calib_sample_displacement},
                  Named{"calib_sample_transparency", &experiment.instrument.calib_sample_transparency},
                  Named{"setup_polarization_coefficient",
                        &experiment.instrument.setup_polarization_coefficient},
                  Named{"setup_monochromator_twotheta",
                        &experiment.instrument.setup_monochromator_twotheta},
                  Named{"setup_wavelength_2", &experiment.instrument.setup_wavelength_2},
                  Named{"setup_wavelength_2_to_1_ratio",
                        &experiment.instrument.setup_wavelength_2_to_1_ratio}}) {
                if (*shift) {
                    instrument(name, &**shift);
                }
            }
        }
        // ADR-0129: the crossover items after the instrument block, the instrument's first (crysta's order), each
        // named by its own category.
        for (const auto& slot : detail::instrument_resolution_slots()) {
            if (slot.family == detail::ResolutionFamily::Crossover && experiment.instrument.*slot.field) {
                instrument(slot.spec->name, &*(experiment.instrument.*slot.field));
            }
        }
        for (const auto& slot : detail::peak_resolution_slots()) {
            if (slot.family == detail::ResolutionFamily::Crossover && experiment.peak.*slot.field) {
                peak(slot.spec->name, &*(experiment.peak.*slot.field));
            }
        }
        // One scale per linked structure; several links name theirs by structure.
        for (auto& link : experiment.linked_structures) {
            add(&link->scale,[&] {return std::pair<std::string,std::string>{phase_prefix(link->structure_id) + "scale",prefix() + "linked_structure." + entry_of(link->structure_id.value()) + ".scale"};});
            if (link->has_extinction()) {
                add(&link->extinction,[&] {return std::pair<std::string,std::string>{phase_prefix(link->structure_id) + "extinction",prefix() + "linked_structure." + entry_of(link->structure_id.value()) + ".extinction"};});
            }
        }
        // FullProf's special reflections, each named by its structure and row.
        for (auto& row : experiment.special_reflections) {
            for (const char* term : {"broad_gauss_sigma_0", "broad_lorentz_gamma_0", "calib_d_to_tof_offset"}) {
                Parameter* slot = std::string(term) == "broad_gauss_sigma_0"     ? &row->broad_gauss_sigma_0
                                  : std::string(term) == "broad_lorentz_gamma_0" ? &row->broad_lorentz_gamma_0
                                                                                  : &row->calib_d_to_tof_offset;
                add(slot, [&] {
                    return std::pair<std::string, std::string>{
                        phase_prefix(row->structure_id) + "special_reflection[" + row->id.value() + "]." + term,
                        prefix() + "special_reflection." + row->id.value() + "." + term};
                });
            }
        }
        if (experiment.absorption.abscor1) {
            absorption("abscor1", &*experiment.absorption.abscor1);
        }
        if (experiment.absorption.mu_r) {
            absorption("mu_r", &*experiment.absorption.mu_r);
        }
        for (Parameter* parameter : experiment.surface_roughness.parameters()) {
            const std::string name = parameter->spec->name;
            add(parameter,[&] {return std::pair<std::string,std::string>{prefix() + name,prefix() + "surface_roughness." + name};});
        }
        // ADR-0129: the corrections after absorption, each named by its own category so it never takes the name of
        // the item it corrects.
        const auto corrections = [&](const auto& resolution_slots, auto& owner) {
            for (const auto& slot : resolution_slots) {
                const bool correction = slot.family == detail::ResolutionFamily::CorrectionTof ||
                                        slot.family == detail::ResolutionFamily::CorrectionCwl ||
                                        slot.family == detail::ResolutionFamily::CorrectionCrossover;
                if (!correction || !(owner.*slot.field)) continue;
                const std::string name = std::string(slot.spec->category) + "." + slot.spec->name;
                add(&*(owner.*slot.field), [&] {return std::pair<std::string,std::string>{prefix() + name, prefix() + name};});
            }
        };
        corrections(detail::peak_resolution_slots(), experiment.peak);
        corrections(detail::instrument_resolution_slots(), experiment.instrument);
        // A single crystal's extinction, after absorption (crysta fit_state.hpp's order).
        if (experiment.extinction.domain_radius) {
            add(&*experiment.extinction.domain_radius,[&] {return std::pair<std::string,std::string>{prefix() + "domain_radius",prefix() + "extinction.domain_radius"};});
        }
        if (experiment.extinction.mosaic_spread) {
            add(&*experiment.extinction.mosaic_spread,[&] {return std::pair<std::string,std::string>{prefix() + "mosaic_spread",prefix() + "extinction.mosaic_spread"};});
        }
        if (experiment.extinction.crystal_radius) {
            add(&*experiment.extinction.crystal_radius,[&] {return std::pair<std::string,std::string>{prefix() + "crystal_radius",prefix() + "extinction.crystal_radius"};});
        }
        if (experiment.extinction.coefficient) {
            add(&*experiment.extinction.coefficient,[&] {return std::pair<std::string,std::string>{prefix() + "coefficient",prefix() + "extinction.coefficient"};});
        }
        for (const auto& [name, term] :
             {std::pair{"coefficient_11", &experiment.extinction.coefficient_11},
              std::pair{"coefficient_22", &experiment.extinction.coefficient_22},
              std::pair{"coefficient_33", &experiment.extinction.coefficient_33},
              std::pair{"coefficient_12", &experiment.extinction.coefficient_12},
              std::pair{"coefficient_13", &experiment.extinction.coefficient_13},
              std::pair{"coefficient_23", &experiment.extinction.coefficient_23}}) {
            if (*term) {
                add(&**term,[&] {return std::pair<std::string,std::string>{prefix() + name,prefix() + "extinction." + name};});
            }
        }
        // The preferred-orientation pair, crysta fit_state.hpp's order (after absorption).
        for (auto& row : experiment.preferred_orientation) {
            const auto texture = [&] {return prefix() + "preferred_orientation." + structure_name(row->structure_id.value()) + ".";};
            add(&row->march_r,[&] {return std::pair<std::string,std::string>{phase_prefix(row->structure_id) + "march_r",texture() + "march_r"};});
            add(&row->march_random_fract,[&] {return std::pair<std::string,std::string>{phase_prefix(row->structure_id) + "march_random_fract",texture() + "march_random_fract"};});
        }
        // ADR-0129: each phase's crystallite shape, its microstructure row, then each coefficient by its label
        // (fit_state.hpp's order).
        const auto microstructure = [&](const std::string& id) {
            return [&, id](ParameterPtr parameter, const char* name) {
                add(parameter, [&] {
                    return std::pair<std::string, std::string>{
                        phase_prefix(id) + name, prefix() + detail::microstructure_category_of(name) +
                                                     "." + entry_of(id) + "." + name};
                });
            };
        };
        for (auto& row : experiment.microstructure_shape) {
            const auto broadening = microstructure(row->structure_id.value());
            broadening(&row->length_1, "length_1");
            broadening(&row->angle_1, "angle_1");
            broadening(&row->length_2, "length_2");
            broadening(&row->angle_2, "angle_2");
            broadening(&row->length_3, "length_3");
            broadening(&row->angle_3, "angle_3");
            broadening(&row->size_tau, "size_tau");
        }
        for (auto& row : experiment.sample_broadening) {
            const auto broadening = microstructure(row->structure_id.value());
            broadening(&row->size_mixing, "size_mixing");
            broadening(&row->strain_mixing, "strain_mixing");
            broadening(&row->broad_gauss_size, "size_gauss");  // TOF and CW
            broadening(&row->broad_gauss_strain, "strain_gauss");
            broadening(&row->broad_lorentz_size, "size_lorentz");
            broadening(&row->broad_lorentz_strain, "strain_lorentz");
        }
        const auto coefficients = [&](auto& rows, const std::string& category) {
            for (auto& row : rows) {
                const std::string id = row->structure_id.value();
                const std::string label = row->label.value();
                add(&row->value,[&] {return std::pair<std::string,std::string>{phase_prefix(id) + category + "." + source(label),prefix() + category + "." + entry_of(id) + "." + source(label) + ".value"};});
            }
        };
        coefficients(experiment.size_coefficients, detail::size_coefficient_category());
        coefficients(experiment.strain_coefficients, detail::strain_coefficient_category());
        // The declared model's parameters by row (crysta fit_state.hpp) — the line-segment
        // intensities, or a polynomial or Chebyshev model's coefficients.
        // Each row by its id, never its position (the owner, 2026-10-11), as `<experiment>.background.<id>`. An older
        // file's position name is refused on load (refuse_older_parameter_name).
        if (experiment.background_type == "line-segment") {
            for (const auto& point : experiment.background) {
                add(&point->intensity,[&] {return std::pair<std::string,std::string>{prefix() + "background." + source(point->id.value()),prefix() + "background." + source(point->id.value()) + ".intensity"};});
            }
        } else {
            for (const auto& term : experiment.background_terms) {
                add(&term->coef,[&] {return std::pair<std::string,std::string>{prefix() + "background." + source(term->id.value()),prefix() + "background." + source(term->id.value()) + ".coef"};});
            }
        }
    }
    return slots;
}

// The `_fit_parameter` slot spelling of the walk above: (id, parameter) per refinable scalar.
template <typename ProjectT>
auto fit_state_slots(ProjectT& project) {
    using ParameterPtr = decltype(&project.structures.front()->cell.length_a);
    std::vector<std::pair<std::string, ParameterPtr>> slots;
    for (auto& slot : parameter_slots(project)) {
        slots.emplace_back(std::move(slot.id), slot.parameter);
    }
    return slots;
}

void refuse_older(const std::string& name, const std::regex& older) {
    if (std::regex_match(name, older)) {
        throw IoError("the project was saved by an older version: '" + name +
                      "' is an older parameter name, which this version no longer reads");
    }
}

// Only the newest format is read (the owner, 2026-10-12). A name that does not resolve and names a loop row by its
// position (`<experiment>.background[<index>]` and its fields, `<experiment>.background.<ordinal>.coef` or `.intensity`,
// `<experiment>.linked_structure.<index>.<field>` or `.preferred_orientation.<index>.<field>`, a one-link
// experiment's `<experiment>.scale`, `.march_r`, `.march_random_fract`) is refused, naming it: the project was saved
// by an older version. Any other name is left to the caller's own resolution. The loader checks every alias and
// `_fit_parameter.id`, and each correlation endpoint with refuse_older_correlation_name.
void refuse_older_parameter_name(Project& project, const std::string& name) {
    for (auto& slot : parameter_slots(project)) {
        if (slot.id == name || slot.unique_name == name) {
            return;
        }
    }
    static const std::regex older(
        R"(^[^.]+\.(background\[[0-9]+\](\.[a-z_]+)?|background\.[0-9]+\.(coef|intensity))"
        R"(|(linked_structure|preferred_orientation)\.[0-9]+\.[a-z_]+|scale|march_r|march_random_fract)$)");
    refuse_older(name, older);
}

// The fit's own list of what it varied, crysta's read mirrored. One row of three `.` is a fit that varied no named
// parameter; a result without the loop is an older file's, whose fit's parameters are not known. Returned are the names of
// the rows whose parameter is gone: each is checked as any other and left out.
// The size and strain coefficients whose numbers an analysis file holds in the units of before: by its own version,
// whatever that of the experiments beside it. None for a file in present units.
std::map<const Parameter*, detail::CoefficientName> older_coefficients(const Block& analysis, const Project& project) {
    std::map<const Parameter*, detail::CoefficientName> older;
    const std::string* version = analysis.find("_edi.schema_version");
    if (!detail::holds_older_units(version != nullptr ? *version : std::string())) return older;
    for (const auto& experiment : project.experiments) {
        for (const auto& row : experiment->size_coefficients) {
            older.emplace(&row->value,
                          detail::CoefficientName{detail::size_coefficient_category(), row->label.value()});
        }
        for (const auto& row : experiment->strain_coefficients) {
            older.emplace(&row->value,
                          detail::CoefficientName{detail::strain_coefficient_category(), row->label.value()});
        }
    }
    return older;
}

std::map<const Parameter*, detail::NumberChange> older_unit_changes(const Block& analysis, const Project& project) {
    std::map<const Parameter*, detail::NumberChange> changes;
    for (const auto& [parameter, name] : older_coefficients(analysis, project)) {
        changes.emplace(parameter, detail::coefficient_unit_change(name.category, name.label));
    }
    return changes;
}

// A constraint's text before and after the units of size and strain changed.
struct RewrittenConstraint {
    std::string before;
    std::string now;
};

// Rewrites the constraints of an analysis file in the units of before; returns each that changed. Throws, before
// changing any, when one names no parameter: the units of its numbers are then unknown.
std::vector<RewrittenConstraint> convert_older_constraints(const Block& analysis, const std::string& where,
                                                           Project& project) {
    std::vector<RewrittenConstraint> rewritten;
    const auto older = older_coefficients(analysis, project);
    if (older.empty() || project.constraints.empty()) return rewritten;
    std::map<std::string, const Parameter*> parameters;
    for (const NamedSlot& slot : named_slots(project)) parameters.emplace(slot.unique_name, slot.parameter);
    std::map<std::string, std::string> aliases;
    for (const auto& alias : project.aliases) aliases.emplace(alias->id.value(), alias->parameter_unique_name.value());
    std::vector<std::optional<std::string>> present;
    for (const auto& constraint : project.constraints) {
        const std::string& text = constraint->expression.value();
        present.push_back(detail::constraint_in_present_units(
            text, [&](const std::string& name) -> std::optional<detail::CoefficientName> {
                const auto alias = aliases.find(name);
                const auto parameter = parameters.find(alias == aliases.end() ? name : alias->second);
                if (parameter == parameters.end()) {
                    const std::string advice = "', which is no parameter of the project; correct or remove it, then "
                                               "open the project again";
                    throw IoError(detail::joined({where, ": the constraint '", text, "' names '", name, advice}));
                }
                const auto found = older.find(parameter->second);
                return found == older.end() ? std::nullopt : std::optional(found->second);
            }));
    }
    std::size_t place = 0;
    for (const auto& constraint : project.constraints) {
        const std::optional<std::string>& text = present[place++];
        if (!text) continue;
        rewritten.push_back({constraint->expression.value(), *text});
        constraint->expression = *text;
    }
    return rewritten;
}

// The last part of a path, also of `.` and of a folder with a trailing slash.
std::string last_name(const std::string& path) {
    std::error_code error;
    fs::path whole = fs::absolute(path, error).lexically_normal();
    if (!whole.has_filename()) whole = whole.parent_path();
    return whole.filename().string();
}

std::vector<std::string> read_fitted_parameters(const Block& block, Project& project,
                                                const std::map<std::string, std::string>& legacy,
                                                const std::map<std::string, int>& versions, const std::string& where) {
    FitResultRecord& result = project.fit_result;
    std::vector<std::string> gone;
    const Loop* loop = block.loop_with("_fit_result_parameter.id");
    if (loop == nullptr) {
        // A scan's record has none: its results files say what each point's fit gave.
        result.members_recorded = fits_a_scan(project) ||
                                  (!result.held() && std::ranges::none_of(result.correlations, [](const auto& row) {
                                      return row->file_path.value().empty();
                                  }));
        return gone;
    }
    const auto cell = [&](const auto& cells, const char* item) { return loop_cell(*loop, cells, item, where); };
    std::map<std::string, const Parameter*> parameters;
    for (const NamedSlot& slot : named_slots(project)) parameters.emplace(slot.unique_name, slot.parameter);
    const auto changes = older_unit_changes(block, project);
    std::vector<FittedParameter> rows;
    std::set<std::string> named;
    for (const auto& cells : loop->rows) {
        const std::string id = cell(cells, "_fit_result_parameter.id");
        const std::string value = cell(cells, "_fit_result_parameter.value");
        const std::string su = cell(cells, "_fit_result_parameter.uncertainty");
        const auto mark = [&](const char* item) { return loop->mark(cells, loop->column(item)); };
        if (loop->rows.size() == 1 && mark("_fit_result_parameter.id") == Mark::NotApplicable &&
            mark("_fit_result_parameter.value") == Mark::NotApplicable &&
            mark("_fit_result_parameter.uncertainty") == Mark::NotApplicable)
            return gone;
        FittedParameter& row = rows.emplace_back();
        row.unique_name = detail::current_parameter_reference(legacy, versions, id);
        row.value = to_double(value, where);
        constexpr const char* su_tag = "_fit_result_parameter.uncertainty";
        row.uncertainty = read_uncertainty_cell(su, mark(su_tag), su_tag, where);
        const std::string& name = row.unique_name.value();
        const auto refuse = [&](const char* what) {
            std::string message = "_fit_result_parameter row '";
            message += name;
            message += "' ";
            message += what;
            message += ": ";
            message += where;
            return IoError(message);
        };
        const Uncertainty& given = row.uncertainty.get();
        if (!std::isfinite(row.value.get()) || given.is_none() || given.number().value_or(0.0) < 0.0)
            throw refuse("needs a finite value and an uncertainty that is `?` or not negative");
        if (!named.insert(name).second) throw refuse("is declared more than once");
        const auto parameter = parameters.find(name);
        if (parameter == parameters.end()) {
            gone.push_back(name);
            rows.pop_back();
        } else if (const auto change = changes.find(parameter->second); change != changes.end()) {
            row.uncertainty = in_present_unit(given, change->second);
            row.value = change->second(row.value.get());
        }
    }
    result.set_members(rows);
    // Which of them the data could not tell apart. An exact fit scales every uncertainty to zero, so its unknown ones say
    // nothing about that.
    result.rank_undetermined.clear();
    result.rank_without_data.clear();
    result.rank_deficiency.reset();
    if (!result.covariance_available || result.reduced_chi_square.value_or(0.0) <= 0.0) return gone;
    for (const FittedParameter& row : rows)
        if (row.uncertainty.get().is_unknown()) result.rank_undetermined.push_back(row.unique_name.value());
    return gone;
}

// An uncertainty before a fit, in the rows an older program reads too: `.` is unknown, but in a row `_fit_start_state`
// names, where the value had none.
Uncertainty start_state(const std::string& token, Mark mark, bool none, const std::string& where) {
    refuse_quoted_mark(token, mark, "_fit_parameter.start_uncertainty", where);
    if (mark != Mark::NotApplicable) return Uncertainty::known(to_double(token, where));
    return none ? Uncertainty::none() : Uncertainty::unknown();
}

// A fit correlation's endpoint may name a parameter the project no longer has: the coefficient is history. Only the
// spellings no current version writes are refused, as a numeric row or structure id is current.
void refuse_older_correlation_name(const std::string& name) {
    static const std::regex older(R"(^[^.]+\.(background\[[0-9]+\](\.[a-z_]+)?|scale|march_r|march_random_fract)$)");
    refuse_older(name, older);
}

}  // namespace

std::string detail::tof_domain_problem(const BraggPdExperiment& experiment, bool grid_known, double tof_min,
                                       double tof_max) {
    return tof_domain_text(experiment, grid_known, tof_min, tof_max);
}

void refuse_ikeda_carpenter_domain(const BraggPdExperiment& experiment, const std::string& where) {
    refuse_ikeda_carpenter_rate_times(experiment, where);
}

void refuse_ikeda_carpenter_grid(const BraggPdExperiment& experiment, const PdDataBase& data,
                                 const std::string& where) {
    if (experiment.instrument.calib_d_to_tof_linear.value == 0.0 &&
        experiment.instrument.calib_d_to_tof_quadratic.value == 0.0)
        return;
    BraggPdExperiment checked(experiment);
    checked.data = data;
    refuse_ikeda_carpenter_rate_times(checked, where);
}

detail::ParameterRenames detail::parameter_renames(const Project& project, const char* kind, const ItemKey& key,
                                                   const std::string& to) {
    KeyRename rename;
    rename.to = to;
    ParameterRenames names;
    names.structure = std::string(kind) == "structure";
    names.from = datablock_key(key.value(), kind);
    names.to = datablock_key(to, kind);
    if (names.structure) {
        rename.structure = names.from;
    } else {
        for (const auto& experiment : project.experiments) {
            if (&experiment->name == &key) {
                rename.experiment = experiment.get();
            }
        }
        if (rename.experiment == nullptr) {
            return {};
        }
    }
    if (names.from == names.to) {
        return {};
    }
    // The walk names the same parameters in the same order either way. Each role has its own map, so a
    // public name and a `_fit_parameter.id` spelled alike never cancel each other.
    const auto before = parameter_slots(project);
    const auto after = parameter_slots(project, &rename);
    const auto note = [](std::map<std::string, std::string>& map, std::set<std::string>& shared,
                         const std::string& from, const std::string& next) {
        if (shared.contains(from)) {
            return;
        }
        const auto [at, added] = map.emplace(from, next);
        if (!added && at->second != next) {
            map.erase(at);
            shared.insert(from);
        }
    };
    std::set<std::string> shared_unique;
    std::set<std::string> shared_compact;
    for (std::size_t index = 0; index < before.size() && index < after.size(); ++index) {
        note(names.compact, shared_compact, before[index].id, after[index].id);
        note(names.unique, shared_unique, before[index].unique_name, after[index].unique_name);
        names.current_unique.insert(before[index].unique_name);
        names.current_compact.insert(before[index].id);
    }
    const auto unchanged = [](const auto& entry) { return entry.first == entry.second; };
    std::erase_if(names.unique, unchanged);
    std::erase_if(names.compact, unchanged);
    return names;
}

// ---- public entry points --------------------------------------------------------------------------

namespace {
// The months as a project's date writes them: the English names in every session, so strftime is not used.
constexpr const char* kMonths[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                     "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

// STAR-format UTC timestamp ('%d %b %Y %H:%M:%S' — upstream _PROJECT_TIMESTAMP_FORMAT).
std::string star_timestamp_format(std::time_t t) {
    const auto utc = detail::utc_calendar(t);
    return std::format("{:02} {} {} {:02}:{:02}:{:02}", utc.tm_mday, kMonths[utc.tm_mon], utc.tm_year + 1900,
                       utc.tm_hour, utc.tm_min, utc.tm_sec);
}

std::string star_timestamp_now() { return star_timestamp_format(std::time(nullptr)); }

// The stamp's epoch seconds, or nullopt when it does not parse as STAR format.
std::optional<std::time_t> star_timestamp_seconds(const std::string& stamp) {
    std::tm parsed{};
    std::istringstream in(stamp);
    in.imbue(std::locale::classic());
    in >> std::get_time(&parsed, "%d %b %Y %H:%M:%S");
    if (in.fail()) {
        return std::nullopt;
    }
    return detail::utc_seconds(parsed);
}
}  // namespace

ProjectMetadata::ProjectMetadata() : created(star_timestamp_now()), last_modified(created) {}

// Strictly advancing: a save landing in the same STAR-format clock tick as the stored stamp
// (1 s resolution) still advances `last_modified`, stepping one second past the stored value
// instead of repeating a wall clock that has not ticked yet.
void ProjectMetadata::update_last_modified() {
    const std::time_t now = std::time(nullptr);
    const std::optional<std::time_t> stored = star_timestamp_seconds(last_modified);
    last_modified =
        star_timestamp_format(stored.has_value() && now <= *stored ? *stored + 1 : now);
}

// ---- One way in for structure and experiment files ------------------------------------------
//
// Every structure text and every experiment text edi reads goes through edi_text_block, and
// nothing else parses one. Before any name is read as another, crysta decides from the names edi's
// reader reads, as written, whether the text is a CIF: a CIF is read by crysta, which writes the
// `.edi` text a save would write for what it builds, and edi's reader reads that text; any other
// text goes to edi's reader as it is. No file suffix decides anything.

// An ADP column spelled by a name of some site types only (`_atom_site_U_iso_or_equiv` holds a U value) must match
// the type of every site it gives a value for, declared or the default Biso, or the value would be read in the wrong
// representation; such a column is refused. Checked on the names as written.
static void refuse_adp_spellings(const Block& written, const std::string& where) {
    std::vector<Loop> loops = written.loops;
    // One site and one tensor may be given as items.
    for (const char* category : {"_atom_site.", "_atom_site_aniso."}) {
        std::vector<std::string> names;
        std::vector<std::string> values;
        for (const auto& [name, value] : written.items) {
            if (!detail::current_edi_name(name, true).starts_with(category)) continue;
            names.push_back(name);
            values.push_back(value);
        }
        if (names.empty()) continue;
        Loop& loop = loops.emplace_back(names, std::vector<std::vector<std::string>>{values}, where);
        for (std::size_t column = 0; column < names.size(); ++column) {
            if (written.bare_markers.contains(names[column])) loop.bare_markers.emplace(0, column);
        }
    }
    const auto column_of = [](const Loop& loop, const std::string& name) {
        for (std::size_t index = 0; index < loop.tags.size(); ++index) {
            if (detail::current_edi_name(loop.tags[index], true) == name) {
                return static_cast<int>(index);
            }
        }
        return -1;
    };
    const auto lower = [](std::string text) {
        return ascii_lower(std::move(text));
    };
    // Each site's type as the site reader reads it: Biso when the file declares none or gives `.`, a
    // type it does not read left to its own refusal. Site ids are exact.
    std::map<std::string, std::optional<std::string>> site_types;
    for (const Loop& loop : loops) {
        const int id = column_of(loop, "_atom_site.id");
        const int type = column_of(loop, "_atom_site.adp_type");
        if (id < 0) continue;
        for (const auto& row : loop.rows) {
            std::optional<std::string> read = std::string("Biso");
            if (type >= 0) {
                const std::string& token = row[static_cast<std::size_t>(type)];
                if (loop.mark(row, type) != Mark::NotApplicable && !token.empty()) {
                    read = is_adp_type(token) ? std::optional<std::string>(token) : std::nullopt;
                }
            }
            site_types[row[static_cast<std::size_t>(id)]] = read;
        }
    }
    for (const Loop& loop : loops) {
        int id = column_of(loop, "_atom_site.id");
        if (id < 0) {
            id = column_of(loop, "_atom_site_aniso.id");
        }
        for (std::size_t column = 0; id >= 0 && column < loop.tags.size(); ++column) {
            const std::vector<std::string> variants = detail::name_variants(loop.tags[column]);
            // An anisotropic site's isotropic value is its tensor's equivalent, derived from the
            // tensor, so its column is never read.
            const bool isotropic_value = detail::current_edi_name(loop.tags[column], true) == "_atom_site.adp_iso";
            for (const auto& row : variants.empty() ? std::vector<std::vector<std::string>>{} : loop.rows) {
                const std::string& site = row[static_cast<std::size_t>(id)];
                const auto found = site_types.find(site);
                if (found != site_types.end() && !found->second.has_value()) {
                    continue;
                }
                const std::string type =
                    found != site_types.end() && found->second.has_value() ? *found->second : std::string("Biso");
                const std::string form = lower(type);
                if (isotropic_value && (form == "uani" || form == "bani" || form == "beta")) {
                    continue;
                }
                if (std::none_of(variants.begin(), variants.end(),
                                 [&](const std::string& token) { return lower(token) == lower(type); })) {
                    std::string allowed = variants.front();
                    for (std::size_t index = 1; index < variants.size(); ++index) {
                        allowed.append(" or ").append(variants[index]);
                    }
                    std::string message = "site '";
                    message.append(site).append("' is ").append(type).append(", but its column ");
                    message.append(loop.tags[column]).append(" holds a value for ").append(allowed);
                    message.append(": the type and the name disagree");
                    fail_schema(where, "adp-name-disagrees-with-type", message);
                }
            }
        }
    }
}

// crysta's code for what a CIF import leaves unread or does not keep, which leads each report as it
// leads crysta's own warnings, so a caller tells them from the loader's notes.
constexpr const char* kCifReport = "crysta.schema.cif_items_not_read: ";

// What crysta reports about a CIF it read: to `on_warning`, else to stderr as the loader's other
// warnings go.
static void report_notes(const std::vector<std::string>& notes, const WarningSink& on_warning) {
    for (const std::string& note : notes) {
        if (on_warning) {
            on_warning(kCifReport + note);
        } else {
            std::cerr << "Warning: " << kCifReport << note << "\n";
        }
    }
}

// ADR-0134: where each data_ header of a file's text starts, outside a text field: the one partition the reader, the
// Text editor and the block helpers share.
static std::vector<std::size_t> data_block_starts(const std::string& text) {
    std::vector<std::size_t> starts;
    bool in_text_field = false;
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t end = std::min(text.find('\n', at), text.size());
        if (text[at] == ';') {
            in_text_field = !in_text_field;
        } else if (!in_text_field) {
            std::size_t first = at;
            while (first < end && (text[first] == ' ' || text[first] == '\t')) ++first;
            if (end - first >= 5 && std::equal(text.begin() + static_cast<std::ptrdiff_t>(first),
                                               text.begin() + static_cast<std::ptrdiff_t>(first) + 5, "data_",
                                               [](char a, char b) { return ascii_lower(a) == b; })) {
                starts.push_back(at);
            }
        }
        at = end + 1;
    }
    return starts;
}

// The block name a data_ header at `start` gives, as written.
static std::string data_header_name(const std::string& text, std::size_t start) {
    std::size_t end = text.find('\n', start);
    if (end == std::string::npos) end = text.size();
    const std::size_t first = text.find_first_not_of(" \t", start);
    const std::size_t last = text.find_last_not_of(" \t\r", end - 1);
    return first + 5 <= last ? text.substr(first + 5, last + 1 - first - 5) : std::string();
}

// ADR-0134: an experiment file's text cut at each data_ header outside a text field, one text per block; a text of
// one block (or none, which the reader then refuses) comes back whole.
bool has_cif2_heading(const std::string& text) { return cif_lexer::cif2_heading_end(text) != std::string::npos; }

std::string without_cif2_heading(const std::string& text) {
    const std::size_t end = cif_lexer::cif2_heading_end(text);
    return end == std::string::npos ? text : text.substr(end);
}

std::string with_cif2_heading_line(const std::string& text) {
    return has_cif2_heading(text) ? text : std::string(kCif2Heading) + '\n' + text;
}

// The file's CIF version applies to every block read on its own.
static std::string with_cif2_heading(const std::string& file, const std::string& block) {
    return has_cif2_heading(file) ? with_cif2_heading_line(block) : block;
}

static std::vector<std::string> data_block_texts(const std::string& text, bool preserve_cif2 = false) {
    const std::vector<std::size_t> starts = data_block_starts(text);
    if (starts.size() <= 1) return {text};
    std::vector<std::string> blocks;
    for (std::size_t i = 0; i < starts.size(); ++i) {
        // Whatever comes before the first header (comments) stays with the first block.
        const std::size_t from = i == 0 ? 0 : starts[i];
        const std::size_t to = i + 1 < starts.size() ? starts[i + 1] : text.size();
        const std::string block = text.substr(from, to - from);
        blocks.push_back(preserve_cif2 ? with_cif2_heading(text, block) : block);
    }
    return blocks;
}

// The blocks of an experiment file to read, one per dataset. A CIF stays whole: crysta reads its one experiment block
// and passes over the others, a publication's for example.
static std::vector<std::string> dataset_texts(const std::string& text, const std::string& where) {
    std::vector<std::string> blocks = data_block_texts(text, true);
    if (blocks.size() > 1) {
        std::vector<std::string> tags;
        for (const Token& token : tokenize(text, where)) {
            if (is_tag(token)) tags.push_back(token.text);
        }
        if (detail::is_cif_names(tags)) return {text};
    }
    return blocks;
}

// A structure or experiment text as a block for edi's reader: a CIF through crysta, any other
// text as it is.
static Block edi_text_block(const std::string& text, const std::string& where, bool experiment,
                            const WarningSink& on_warning) {
    std::vector<std::string> tags;
    bool has_empty_text = false;
    for (const Token& token : tokenize(text, where)) {
        if (is_tag(token)) {
            tags.push_back(token.text);
        }
        has_empty_text |= token.quoted && token.text.empty();
    }
    if (detail::is_cif_names(tags)) {
        // Check before CIF conversion can turn supplied empty text into a form-factor default.
        if (!experiment && has_empty_text && std::ranges::any_of(tags, [](const std::string& tag) {
                return detail::current_edi_name(tag, true) == kFormFactorType;
            })) {
            const Block original = parse_block(text, where, true, false);
            for (const Loop& loop : original.loops) {
                if (std::ranges::any_of(loop.tags, [](const std::string& tag) {
                        return detail::current_edi_name(tag, true) == kFormFactorType;
                    })) {
                    refuse_empty_form_factor_values(loop, where);
                }
            }
        }
        std::vector<std::string> notes;
        std::string written;
        try {
            written = detail::cif_to_edi(text, experiment, where, notes);
        } catch (const std::exception& error) {
            throw IoError(error.what());
        }
        report_notes(notes, on_warning);
        Block block = parse_block(written, where, true, true);
        block.from_cif = true;
        return block;
    }
    if (std::any_of(tags.begin(), tags.end(), [](const std::string& tag) { return !detail::name_variants(tag).empty(); })) {
        refuse_adp_spellings(parse_block(text, where, true, false), where);
    }
    return parse_block(text, where, true, true);
}

static Structure named_for_saving(Structure structure, const WarningSink& on_warning);

// The sites `block` gives without a letter go where their digits say (detail::place_typed_sites); each move is reported.
static void place_typed_sites(Structure& structure, const Block& block, const WarningSink& on_warning) {
    const auto loop = block.rows_with("_atom_site.id", block.name);
    if (loop == nullptr) return;
    const auto id = static_cast<std::size_t>(loop->column("_atom_site.id"));
    const int letter = loop->column("_atom_site.wyckoff_letter");
    const std::array fract{loop->column("_atom_site.fract_x"), loop->column("_atom_site.fract_y"),
                           loop->column("_atom_site.fract_z")};
    std::vector<detail::TypedSite> typed;
    for (std::size_t row = 0; row < loop->rows.size(); ++row) {
        if (letter >= 0 && !loop->bare_markers.contains({row, static_cast<std::size_t>(letter)})) continue;
        const std::vector<std::string>& cells = loop->rows[row];
        detail::TypedSite site{cells[id], {}};
        for (std::size_t axis = 0; axis < 3; ++axis) {
            // The number alone: its s.u. or free mark is read into the site.
            const std::string& cell = cells[static_cast<std::size_t>(fract[axis])];
            site.fract[axis] = cell.substr(0, cell.find('('));
        }
        typed.push_back(std::move(site));
    }
    for (const std::string& sentence : detail::place_typed_sites(structure, typed)) {
        if (on_warning) on_warning(sentence);
    }
}

Structure structure_from_edi_text(const std::string& text, const std::string& where,
                                  const WarningSink& on_warning) {
    const Block block = edi_text_block(text, where, false, on_warning);
    Structure structure = structure_from_block(block, where, on_warning);
    place_typed_sites(structure, block, on_warning);
    detail::place_sites(structure);
    return named_for_saving(structure, on_warning);
}

// The experiment of `block`, with what its reader changed or filled in told to `on_warning`, as when a project opens.
static BraggPdExperiment reported_experiment(const Block& block, const std::string& where,
                                             const WarningSink& on_warning) {
    if (!on_warning) return experiment_from_block(block, where);
    std::vector<std::string> messages;
    BraggPdExperiment experiment = [&] {
        const ListedTermMessages collect(messages);
        return experiment_from_block(block, where);
    }();
    for (const std::string& message : messages) on_warning(message);
    return experiment;
}

BraggPdExperiment experiment_from_edi_text(const std::string& text, const std::string& where,
                                           const WarningSink& on_warning) {
    return reported_experiment(edi_text_block(text, where, true, on_warning), where, on_warning);
}

namespace {
// A starting value spelt for the text a new experiment is built from: whole numbers keep a trailing point.
std::string start_value(double value) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out.precision(17);
    out << value;
    std::string text = out.str();
    if (text.find_first_of(".e") == std::string::npos) text += '.';
    return text;
}
}  // namespace

BraggPdExperiment simulation_experiment(const std::string& name, const ExperimentTypeTokens& type,
                                        const std::string& structure_id) {
    return simulation_experiment(name, type,
                                 structure_id.empty() ? std::vector<std::string>{} : std::vector<std::string>{structure_id});
}

BraggPdExperiment simulation_experiment(const std::string& name, const ExperimentTypeTokens& type,
                                        const std::vector<std::string>& structure_ids) {
    const bool constant_wavelength = type.beam_mode == "constant wavelength";
    if (type.sample_form == "single crystal") {
        // A single crystal: its wavelength and resolution limit (constant wavelength), no extinction and no measured
        // reflections until its data are loaded.
        if (type.radiation_probe != "neutron") {
            throw std::invalid_argument("a single crystal is a neutron experiment; choose neutron first");
        }
        std::string text = "data_" + name + "\n\n_edi.schema_version 6\n\n";
        text += "_experiment_type.sample_form \"single crystal\"\n";
        text += "_experiment_type.beam_mode \"" + type.beam_mode + "\"\n";
        text += "_experiment_type.radiation_probe \"neutron\"\n";
        text += "_experiment_type.scattering_type \"bragg\"\n\n";
        if (constant_wavelength) {
            text += "_instrument.setup_wavelength " + start_value(kStartWavelength) + "\n\n";
            // A resolution limit, so the reflections are calculated before any are measured (edi ADR-0049 point 6):
            // d down to 1 Å, which wavelengths up to 2 Å still reach.
            text += std::string(detail::single_crystal_resolution_key()) + " 0.5\n\n";
        }
        text += "_extinction.type none\n";
        // A new single crystal states its admission (the owner's defaults): equivalents merged over the Laue class
        // and systematic absences left out. Time of flight merges nothing: its equivalents are measured at their own
        // wavelengths. A file without these items still reads as none and include.
        text += std::string("_reflns.merge ") + (constant_wavelength ? "laue_class" : "none") + "\n";
        text += "_reflns.absences exclude\n";
        if (!structure_ids.empty()) {
            text += "\nloop_\n_linked_structure.structure_id\n_linked_structure.scale\n";
            for (const std::string& structure_id : structure_ids) {
                text += "\"" + structure_id + "\" 1.\n";  // quoted: a name may start with `_` or `data_`
            }
        }
        BraggPdExperiment built = experiment_from_edi_text(text);
        if (constant_wavelength && built.instrument.setup_wavelength) built.instrument.setup_wavelength->placeholder = true;
        return built;
    }
    std::string text = "data_" + name + "\n\n_edi.schema_version 6\n\n";
    text += "_experiment_type.sample_form \"" + type.sample_form + "\"\n";
    text += "_experiment_type.beam_mode \"" + type.beam_mode + "\"\n";
    text += "_experiment_type.radiation_probe \"" + type.radiation_probe + "\"\n";
    text += "_experiment_type.scattering_type \"" + type.scattering_type + "\"\n\n";
    // Starting values that give a readable pattern: a Thompson-Cox-Hastings pseudo-Voigt at about a
    // diffractometer's resolution for constant wavelength, Jorgensen's profile on a 90° bank for
    // time-of-flight. The wavelength starts at 1 Å, a value no instrument supplies: every experiment has
    // its own and the user sets it, so an instrument's value is not carried over as a default.
    const StartRange& range =
        start_range(constant_wavelength ? BeamModeEnum::CONSTANT_WAVELENGTH : BeamModeEnum::TIME_OF_FLIGHT);
    if (constant_wavelength) {
        text += "_instrument.setup_wavelength " + start_value(kStartWavelength) + "\n";
        // The sample's displacement and transparency start at 0, declared so the instrument group lists them to
        // fit, as it lists the zero offset.
        text += "_instrument.calib_twotheta_offset 0.\n"
                "_instrument.calib_sample_displacement 0.\n_instrument.calib_sample_transparency 0.\n\n"
                "_peak_profile.function cwl_tch_pseudo_voigt\n"
                "_instrument_profile.broad_gauss_u 0.1\n_instrument_profile.broad_gauss_v -0.1\n_instrument_profile.broad_gauss_w 0.1\n"
                "_instrument_profile.broad_lorentz_x 0.\n_instrument_profile.broad_lorentz_y 0.\n_peak_profile.cutoff_widths 8.\n\n"
                "_data_range.two_theta_min " + range.min + "\n_data_range.two_theta_max " + range.max + "\n"
                "_data_range.two_theta_step " + range.step + "\n";
    } else {
        text += "_instrument.setup_twotheta_bank " + start_value(kStartTwothetaBank) + "\n"
                "_instrument.calib_d_to_tof_offset 0.\n_instrument.calib_d_to_tof_linear " + start_value(kStartDtofLinear) + "\n"
                "_instrument.calib_d_to_tof_quadratic 0.\n\n"
                "_peak_profile.function tof_jorgensen\n"
                "_instrument_profile.rise_alpha_0 0.\n_instrument_profile.rise_alpha_1 0.25\n"
                "_instrument_profile.decay_beta_0 0.025\n_instrument_profile.decay_beta_1 0.03\n"
                "_instrument_profile.broad_gauss_sigma_0 0.\n_instrument_profile.broad_gauss_sigma_1 80.\n_instrument_profile.broad_gauss_sigma_2 3.\n"
                "_peak_profile.cutoff_widths 8.\n\n"
                "_data_range.time_of_flight_min " + range.min + "\n_data_range.time_of_flight_max " + range.max + "\n"
                "_data_range.time_of_flight_step " + range.step + "\n";
    }
    if (!structure_ids.empty()) {
        text += "\nloop_\n_linked_structure.structure_id\n_linked_structure.scale\n";
        for (const std::string& structure_id : structure_ids) {
            text += "\"" + structure_id + "\" 1.\n";
        }
    }
    // The wavelength or the d-to-TOF conversion is a placeholder until somebody sets it (edi ADR-0126).
    BraggPdExperiment built = experiment_from_edi_text(text);
    if (constant_wavelength) {
        if (built.instrument.setup_wavelength) built.instrument.setup_wavelength->placeholder = true;
    } else {
        built.instrument.calib_d_to_tof_linear.placeholder = true;
    }
    return built;
}

// ----: structures and experiments from `.edi` block files ------------

namespace {

// ADR-0016: compared by canonical key — the comparison the collection itself makes when it admits
// the experiment — so this friendlier early refusal can never disagree with it.
bool holds_experiment(const Project& project, const std::string& name) {
    const std::string wanted = KeyTraits<BraggPdExperiment>::canonical(name);
    for (const auto& item : project.experiments) {
        if (KeyTraits<BraggPdExperiment>::canonical(item->name) == wanted) {
            return true;
        }
    }
    return false;
}

}  // namespace

static Structure named_for_saving(Structure structure, const WarningSink& on_warning) {
    if (const std::string name = savable_name(structure.name.value()); name != structure.name.value()) {
        if (on_warning) {
            on_warning("the structure '" + structure.name.value() + "' is named '" + name +
                       "' so it can be saved: a saved name is ASCII letters, digits, '_' and '-'");
        }
        structure.name = name;
    }
    return structure;
}

// An experiment imported on its own names its structures as their files do; an imported structure takes its savable
// name (named_for_saving), so the experiment's links and texture rows take the same one.
static void link_savable_names(BraggPdExperiment& experiment) {
    for (const auto& link : experiment.linked_structures) {
        link->structure_id = savable_name(link->structure_id.value());
    }
    for (const auto& row : experiment.preferred_orientation) {
        row->structure_id = savable_name(row->structure_id.value());
    }
    for (const auto& row : experiment.sample_broadening) {
        row->structure_id = savable_name(row->structure_id.value());
    }
    for (const auto& row : experiment.microstructure_shape) {
        row->structure_id = savable_name(row->structure_id.value());
    }
    for (const auto& row : experiment.size_coefficients) {
        row->structure_id = savable_name(row->structure_id.value());
    }
    for (const auto& row : experiment.strain_coefficients) {
        row->structure_id = savable_name(row->structure_id.value());
    }
}

// Each structure of a loaded project whose name a save cannot write takes its savable name through the model's own
// rename, so its links, texture rows, phase results, aliases, correlations and fit parameter names follow it. Two
// structures that would share a name are refused, naming both.
static void rename_for_saving(Project& project, const WarningSink& on_warning) {
    for (const auto& structure : project.structures) {
        const std::string from = structure->name.value();
        const std::string to = savable_name(from);
        if (to == from) {
            continue;
        }
        for (const auto& other : project.structures) {
            if (other != structure &&
                KeyTraits<Structure>::canonical(other->name.value()) == KeyTraits<Structure>::canonical(to)) {
                std::string message = "the structure '" + from;
                message.append("' would be saved as '").append(to).append("', which another structure of the project is already named");
                throw IoError(message);
            }
        }
        structure->name = to;
        if (on_warning) {
            std::string message = "the structure '" + from;
            message.append("' is named '").append(to).append("' so it can be saved: a saved name is ASCII letters, digits, '_' and '-'");
            on_warning(message);
        }
    }
}

// The structure as its file names it; a project folder renames it after loading, so every reference follows.
// `typed`: a file somebody chose to read, not one of a project opened again.
static Structure load_structure_as_named(const std::string& path, const WarningSink& on_warning, bool typed = false) {
    return reading_file(path, [&] {
        const Block block = edi_text_block(read_file(path), path, false, on_warning);
        require_edi_schema(block, path);
        Structure structure = structure_from_block(block, path, on_warning);
        if (typed) place_typed_sites(structure, block, on_warning);
        return structure;
    });
}

Structure load_structure_file(const std::string& path, const WarningSink& on_warning) {
    Structure structure = load_structure_as_named(path, on_warning, true);
    detail::place_sites(structure);
    return named_for_saving(structure, on_warning);
}

Structure load_structure_edi_file(const std::string& path) { return load_structure_file(path); }

Structure load_structure_cif_file(const std::string& path) { return load_structure_file(path); }

BraggPdExperiment load_experiment_edi_file(const std::string& path) { return load_experiment_file(path); }

bool can_load_initial_measurements(const ExperimentBase& experiment) {
    return experiment.data_path.empty() && experiment.collection_id.empty() &&
           (!experiment.data || experiment.data->intensity_meas.get().empty()) &&
           (!experiment.reflections || experiment.reflections->size() == 0);
}

static BraggPdExperiment load_experiment_file_unrecorded(const std::string& path, const WarningSink& on_warning);

static constexpr const char* kDatasetId = "_edi.dataset_id";

static std::string shared_dataset_id(const Block& block, const std::string& where) {
    if (block.loop_with(kDatasetId) != nullptr) {
        throw IoError(where + ": _edi.dataset_id must be a scalar");
    }
    const std::string* id = block.find(kDatasetId);
    if (id == nullptr) return {};
    if (id->empty() || mark_in(*id) != Mark::None) {  // no name in quotes either, as crysta has it
        throw IoError(where + ": _edi.dataset_id requires a dataset name");
    }
    return *id;
}


BraggPdExperiment load_experiment_file(const std::string& path, const WarningSink& on_warning) {
    return reading_file(path, [&] { return load_experiment_file_unrecorded(path, on_warning); });
}

static BraggPdExperiment load_experiment_text(const std::string& path, const std::string& text,
                                              const WarningSink& on_warning, std::string* shared_dataset = nullptr);

static BraggPdExperiment load_experiment_file_unrecorded(const std::string& path, const WarningSink& on_warning) {
    return load_experiment_text(path, read_file(path), on_warning);
}

static BraggPdExperiment load_experiment_text(const std::string& path, const std::string& text,
                                              const WarningSink& on_warning, std::string* shared_dataset) {
    const Block block = edi_text_block(text, path, true, on_warning);
    if (shared_dataset != nullptr) *shared_dataset = shared_dataset_id(block, path);
    require_edi_schema(block, path);
    // An edi file must say what it is: all four type axes, read from the block itself, because the
    // builder would supply an absent one (beam mode from `_peak_profile.function`, the others by default). A CIF
    // from outside edi rarely names them; it takes the builder's defaults, its beam mode read from its axis.
    std::vector<std::string> tags;
    for (const Token& token : tokenize(text, path)) {
        if (is_tag(token)) {
            tags.push_back(token.text);
        }
    }
    const bool cif = detail::is_cif_names(tags);
    std::string missing;
    for (const char* tag : {"_experiment_type.sample_form", "_experiment_type.beam_mode",
                            "_experiment_type.radiation_probe", "_experiment_type.scattering_type"}) {
        if (block.find(tag) == nullptr) {
            missing += (missing.empty() ? "" : ", ") + std::string(tag);
        }
    }
    if (!missing.empty() && !cif) {
        throw IoError(path + ": an experiment file must declare its experiment type; missing " +
                      missing);
    }
    // A declared type edi's experiment class does not implement is refused by axis (an unknown
    // token is left to the builder's own message).
    if (const std::string* scattering = block.find("_experiment_type.scattering_type");
        scattering != nullptr && *scattering == "total") {
        throw IoError(path + ": _experiment_type.scattering_type 'total' is not implemented - edi "
                             "experiments are powder + bragg");
    }
    BraggPdExperiment experiment = reported_experiment(block, path, on_warning);
    // load_project's rule for every experiment of a project: measured data, a calculation grid, or a linked data
    // file the project reads.
    if (!experiment.data.has_value() && !experiment.reflections.has_value() && experiment.data_path.empty() &&
        experiment.collection_id.empty() && experiment.data_url.empty()) {
        throw IoError(path + ": experiment '" + experiment.name +
                      "' declares neither an embedded _data loop nor a _data_range grid - an "
                      "experiment must say what it computes over");
    }
    // A file on its own carries a linked data file relative to its own project (the folder holding `experiments/`,
    // else its own folder): read from there, and kept as that file's absolute place, which the next save re-expresses
    // for the project taking it. A link that leads nowhere is refused, never read against another project.
    if (!experiment.data_path.empty()) {
        const std::filesystem::path folder = std::filesystem::absolute(std::filesystem::path(path)).parent_path();
        const std::filesystem::path base = folder.filename() == "experiments" ? folder.parent_path() : folder;
        const std::string linked = linked_data_file(base.string(), experiment.data_path);
        if (!std::filesystem::is_regular_file(linked)) {
            throw IoError(path + ": experiment '" + experiment.name + "' reads its data from " + linked +
                          ", which is not there");
        }
        // The declared experiment, its instrument and facility included, with the file's data: reading what it
        // declares is not choosing new data.
        std::string uncertainties;
        read_linked_file(experiment, linked, path, &uncertainties);
        if (on_warning && !uncertainties.empty()) {
            on_warning("experiment '" + experiment.name + "': " + linked + ": " + uncertainties);
        }
        experiment.data_path = linked;
    }
    // The bank's place as its block states it, unless the file it links states it.
    const InstrumentBase& instrument = experiment.instrument;
    if (!experiment.declared_angle &&
        block.find(spec::instrument_twotheta_bank.edi_names[0]) != nullptr)
        experiment.declared_angle = instrument.setup_twotheta_bank.value;
    if (const Parameter& difc = instrument.calib_d_to_tof_linear;
        block.find(difc.spec->edi_names[0]) != nullptr && !difc.placeholder)
        experiment.declared_difc = difc.value;
    return experiment;
}

static void settle_extracted_intensities(const Project& project, ExperimentBase& experiment, const std::string& where,
                                         const std::function<void(const std::string&)>& warn, const Structure* edited = nullptr);

bool experiment_edi_is_grouped(const std::string& path) {
    return reading_file(path, [&] {
        const auto blocks = dataset_texts(read_file(path), path);
        return blocks.size() > 1 || !shared_dataset_id(edi_text_block(blocks.front(), path, true, {}), path).empty();
    });
}

std::vector<BraggPdExperiment> load_experiment_edi_files(const Project& project,
                                                         const std::vector<std::string>& paths,
                                                         const WarningSink& on_warning,
                                                         std::vector<ExperimentDataset>* members,
                                                         const std::function<bool()>& going) {
    std::vector<BraggPdExperiment> loaded;
    std::set<std::string> names;
    for (const auto& item : project.experiments) {
        names.insert(KeyTraits<BraggPdExperiment>::canonical(item->name));
    }
    for (const auto& member : project.experiment_datasets) {
        names.insert(KeyTraits<BraggPdExperiment>::canonical(member->experiment_id.value()));
    }
    const auto taken = [&](const std::string& path, const std::string& name) {
        if (!names.insert(KeyTraits<BraggPdExperiment>::canonical(name)).second) {
            const bool held = holds_experiment(project, name) ||
                              std::ranges::any_of(project.experiment_datasets, [&name](const auto& member) {
                                  return KeyTraits<BraggPdExperiment>::canonical(member->experiment_id.value()) ==
                                         KeyTraits<BraggPdExperiment>::canonical(name);
                              });
            throw IoError(path + ": an experiment named '" + detail::printable_id(name) + "' is already " +
                          (held ? "in the project" : "in this load"));
        }
    };
    std::vector<std::string> measurements;  // of each: its file and dataset, or its own name
    for (const std::string& path : paths) {
        if (going && !going()) return loaded;
        const std::vector<std::string> texts =
            reading_file(path, [&] { return dataset_texts(read_file(path), path); });
        if (texts.size() > 1 && members == nullptr) {
            throw IoError(path + ": an experiment of several datasets cannot be added here");
        }
        const std::string group = std::filesystem::path(path).stem().string();
        // A group's name may be one of its own blocks' (an append keeps the first experiment's name for both), so it
        // is checked against everything else first and reserved after its blocks.
        if (texts.size() > 1 && names.contains(KeyTraits<BraggPdExperiment>::canonical(group))) taken(path, group);
        bool grouped = texts.size() > 1;
        for (const std::string& text : texts) {
            std::string shared_dataset;
            BraggPdExperiment experiment =
                reading_file(path, [&] { return load_experiment_text(path, text, on_warning, &shared_dataset); });
            if (!grouped && !shared_dataset.empty()) {
                if (members == nullptr) throw IoError(path + ": a grouped experiment cannot be added here");
                if (names.contains(KeyTraits<BraggPdExperiment>::canonical(group))) taken(path, group);
                grouped = true;
            }
            link_savable_names(experiment);
            require_held_links(project, experiment, path + ": ");
            settle_extracted_intensities(project, experiment, path + ": ", on_warning);
            taken(path, experiment.name);
            measurements.push_back(
                path + '\n' +
                (shared_dataset.empty() ? experiment.name.value() : '\n' + shared_dataset));
            if (grouped) {
                ExperimentDataset member;
                member.dataset_id = experiment.name.value();
                member.experiment_id = group;
                member.shared_dataset = std::move(shared_dataset);
                members->push_back(member);
            }
            loaded.push_back(std::move(experiment));
        }
        if (grouped) names.insert(KeyTraits<BraggPdExperiment>::canonical(group));
    }
    // Files of one experiment each are one measurement.
    if (loaded.size() == paths.size()) measurements.assign(loaded.size(), {});
    std::vector<const BraggPdExperiment*> banks(loaded.size());
    std::ranges::transform(loaded, banks.begin(), [](const auto& bank) { return &bank; });
    std::vector<BraggPdExperiment> ordered;
    ordered.reserve(loaded.size());
    for (const std::size_t at : loaded_bank_order(banks, measurements))
        ordered.push_back(*banks[at]);
    return ordered;
}

void add_loaded_structure(Project& project, Structure structure) {
    if (std::any_of(project.structures.begin(), project.structures.end(),
                    [&](const std::shared_ptr<Structure>& held) {
                        return datablock_key(held->name, "structure") ==
                               datablock_key(structure.name, "structure");
                    })) {
        throw IoError("a structure named '" + detail::printable_id(structure.name) +
                      "' is already in the project");
    }
    if ((!structure.magnetic->mode_family_refused && !structure.magnetic->kept_iso.empty()) ||
        detail::has_magnetic_mode_families(project)) {
        Project candidate = project;
        candidate.structures.push_back(structure);
        (void)apply_relations(candidate);
        detail::check_mode_amplitude_edit(project, candidate);
    }
    project.structures.push_back(structure);
}

namespace {

bool same_structure(const Structure& one, const Structure& other, bool with_state) {
    Project first;
    Project second;
    first.structures.clear();  // a new project holds one named "structure"
    second.structures.clear();
    first.structures.push_back(one);
    second.structures.push_back(other);
    (void)apply_relations(first);
    (void)apply_relations(second);
    Structure& a = *first.structures.back();
    Structure& b = *second.structures.back();
    // An anisotropic site's isotropic value only follows its tensor.
    for (Structure* structure : {&a, &b})
        for (const auto& site : structure->atom_sites)
            if (is_anisotropic_adp_type(site->adp_type.value())) site->adp_iso.value = 0.0;
    // Completing a structure twice can move a tied value in its last digit; nothing larger is let through.
    const auto near = [](double x, double y) {
        return x == y || (std::isnan(x) && std::isnan(y)) ||
               std::abs(x - y) <= 1e-15 + 1e-12 * std::max(std::abs(x), std::abs(y));
    };
    const auto same_state = [](const Parameter& p, const Parameter& q) {
        return p.free.get() == q.free.get() && p.uncertainty.get() == q.uncertainty.get() &&
               p.start_value.get() == q.start_value.get() &&
               p.start_uncertainty.get() == q.start_uncertainty.get();
    };
    const auto same_numbers = [&near, &same_state, with_state](auto& x, auto& y) {
        const std::vector<Parameter*> left = x.parameters();
        const std::vector<Parameter*> right = y.parameters();
        return std::ranges::equal(left, right, [&](const Parameter* p, const Parameter* q) {
            return near(p->value.get(), q->value.get()) && (!with_state || same_state(*p, *q));
        });
    };
    // Rows in the same order, with the same ids, numbers and the given texts.
    const auto same_rows = [&same_numbers](auto& x, auto& y, auto... text) {
        return std::ranges::equal(x, y, [&](const auto& p, const auto& q) {
            return p->id.value() == q->id.value() && (((*p).*text == (*q).*text) && ...) && same_numbers(*p, *q);
        });
    };
    // The mode basis' matrix and cell are worked out from the rest.
    const auto magnetic = [](const Structure& structure) {
        MagneticDescription description = structure.magnetic.get();
        description.mode_family_refused = false;
        description.mode_family_matrix.clear();
        description.mode_family_cell.clear();
        return description;
    };
    return a.space_group.name_h_m == b.space_group.name_h_m &&
           a.space_group.coord_system_code == b.space_group.coord_system_code &&
           a.space_group.it_number == b.space_group.it_number && a.calc_method == b.calc_method &&
           a.mode_families == b.mode_families && magnetic(a) == magnetic(b) &&
           std::ranges::equal(a.scattering_lengths_fm.get(), b.scattering_lengths_fm.get(),
                              [&near](const auto& p, const auto& q) {
                                  return p.first == q.first && near(p.second, q.second);
                              }) &&
           same_numbers(a.cell, b.cell) &&
           same_rows(a.atom_sites, b.atom_sites, &AtomSite::type_symbol, &AtomSite::wyckoff_letter,
                     &AtomSite::signed_site_symmetry, &AtomSite::adp_type) &&
           same_rows(a.atom_site_aniso, b.atom_site_aniso) &&
           same_rows(a.atom_site_moment, b.atom_site_moment, &AtomSiteMoment::symmform) &&
           std::ranges::equal(a.atom_site_moment, b.atom_site_moment,
                              [&](const auto& p, const auto& q) {
                                  // The form decides which numbers are fitted. A spherical one has
                                  // its own; the components follow them.
                                  if (p->spherical_form.get() != q->spherical_form.get())
                                      return false;
                                  if (!p->spherical_form.get()) return true;
                                  const auto same = [&](const Parameter& x, const Parameter& y) {
                                      return near(x.value.get(), y.value.get()) &&
                                             (!with_state || same_state(x, y));
                                  };
                                  return same(p->spherical_modulus, q->spherical_modulus) &&
                                         same(p->spherical_polar, q->spherical_polar) &&
                                         same(p->spherical_azimuthal, q->spherical_azimuthal);
                              }) &&
           same_rows(a.magnetic_form_factors, b.magnetic_form_factors, &MagneticFormFactor::ion,
                     &MagneticFormFactor::approximation) &&
           same_rows(a.mode_amplitudes, b.mode_amplitudes) &&
           (!with_state ||
            (a.fixed_target_uncertainty_companions == b.fixed_target_uncertainty_companions &&
             a.preserve_crystal_identity == b.preserve_crystal_identity &&
             a.view.get() == b.view.get() &&
             a.geom.min_bond_distance_cutoff.get() == b.geom.min_bond_distance_cutoff.get() &&
             a.geom.bond_distance_inc.get() == b.geom.bond_distance_inc.get() &&
             a.geom.bond_rules.get() == b.geom.bond_rules.get()));
}

}  // namespace

bool same_structure_content(const Structure& one, const Structure& other) {
    return same_structure(one, other, false);
}

bool same_structure_state(const Structure& one, const Structure& other) {
    return same_structure(one, other, true);
}

void require_held_links(const Project& project, const BraggPdExperiment& experiment, const std::string& where,
                        const std::string& source) {
    // An empty id spells `structure`, as crysta's loader reads it.
    const auto spelled = [](const std::string& id) { return id.empty() ? std::string("structure") : id; };
    for (const auto& link : experiment.linked_structures) {
        const std::string wanted = spelled(link->structure_id.value());
        const bool held = std::any_of(project.structures.begin(), project.structures.end(),
                                      [&](const auto& structure) { return spelled(structure->name.value()) == wanted; });
        if (!held) {
            throw IoError(where + "experiment '" + experiment.name + "'" + (source.empty() ? "" : " (" + source + ")") +
                          " links the structure '" + detail::printable_id(wanted) +
                          "' (_linked_structure.structure_id), which the project does not hold");
        }
    }
}

// A Uniaxial axis against the Laue class of the structure its row names, the check an import or an edit makes, so a
// folder cannot open with an axis the calculation refuses. A disabled link's phase is checked too.
static void require_structure_axes(const Project& project, const BraggPdExperiment& experiment,
                                   const std::string& where) {
    for (const auto& row : experiment.sample_broadening) {
        if (row->size_model.value() != "uniaxial") continue;
        const std::string key = datablock_key(row->structure_id.value(), "structure");
        for (const auto& structure : project.structures) {
            if (datablock_key(structure->name, "structure") != key) continue;
            try {
                admit_structure_axis(*structure, {static_cast<double>(row->axis_h.get()),
                                                  static_cast<double>(row->axis_k.get()),
                                                  static_cast<double>(row->axis_l.get())});
            } catch (const std::invalid_argument& error) {
                fail_domain(where, "sample-broadening-axis",
                            "_microstructure.size_index_h of structure '" + detail::printable_id(structure->name.value()) +
                                "': " + error.what());
            }
            break;
        }
    }
}

// A loaded experiment's extracted rows against the project's structures (edi ADR-0114): each row names a
// structure the project holds and is moved to its orbit's key, one row per orbit. A Rietveld structure's rows are not
// read, with one warning.
static void settle_extracted_intensities(const Project& project, ExperimentBase& experiment, const std::string& where,
                                         const std::function<void(const std::string&)>& warn, const Structure* edited) {
    if (experiment.extracted_intensities.empty()) {
        return;
    }
    const std::string named = where + "experiment '" + detail::printable_id(experiment.name.value()) + "': ";
    const auto structure_of = [&project](const std::string& id) -> const Structure* {
        const std::string key = datablock_key(id, "structure");
        for (const auto& held : project.structures) {
            if (datablock_key(held->name, "structure") == key) {
                return held.get();
            }
        }
        return nullptr;
    };
    std::vector<std::array<int, 3>> orbit(experiment.extracted_intensities.size());
    // The rows of each structure, so its symmetry is resolved once.
    std::map<const Structure*, std::vector<std::size_t>> rows_of;
    std::set<std::string> dropped;
    for (std::size_t index = 0; index < experiment.extracted_intensities.size(); ++index) {
        const ExtractedIntensity& row = *experiment.extracted_intensities[index];
        const Structure* structure = structure_of(row.structure_id.value());
        if (structure == nullptr) {
            throw IoError(named + "_extracted_intensity names the structure '" +
                          detail::printable_id(row.structure_id.value()) + "', which the project does not hold");
        }
        if (!extracts_intensities(*structure)) {
            dropped.insert(structure->name.value());
            continue;
        }
        // The rows stand for the symmetry before the edit, which joins them (project_with_file_text).
        if (edited != nullptr && datablock_key(edited->name, "structure") == datablock_key(structure->name, "structure")) {
            orbit[index] = {row.index_h.get(), row.index_k.get(), row.index_l.get()};
            continue;
        }
        rows_of[structure].push_back(index);
    }
    for (const auto& [structure, indices] : rows_of) {
        std::vector<std::array<int, 3>> written;
        written.reserve(indices.size());
        for (const std::size_t index : indices) {
            const ExtractedIntensity& row = *experiment.extracted_intensities[index];
            written.push_back({row.index_h.get(), row.index_k.get(), row.index_l.get()});
        }
        std::vector<std::array<int, 3>> keys;
        try {
            keys = extracted_intensity_keys(*structure, written);
        } catch (const std::exception& error) {
            throw IoError(named + "_extracted_intensity of the structure '" +
                          detail::printable_id(structure->name.value()) + "': " + error.what());
        }
        const auto spelled = [](const std::array<int, 3>& hkl) {
            return std::to_string(hkl[0]) + " " + std::to_string(hkl[1]) + " " + std::to_string(hkl[2]);
        };
        std::map<std::array<int, 3>, std::size_t> seen;
        for (std::size_t at = 0; at < indices.size(); ++at) {
            if (const auto [first, fresh] = seen.emplace(keys.at(at), at); !fresh) {
                throw IoError(named + "_extracted_intensity gives two rows of the reflection " +
                              spelled(keys[at]) + " of the structure '" +
                              detail::printable_id(structure->name.value()) + "': " +
                              spelled(written[first->second]) + " and " + spelled(written[at]));
            }
            orbit[indices[at]] = keys[at];
        }
    }
    // Fresh rows in file order, each at its orbit's key.
    std::vector<std::shared_ptr<ExtractedIntensity>> kept;
    for (std::size_t index = 0; index < experiment.extracted_intensities.size(); ++index) {
        const ExtractedIntensity& row = *experiment.extracted_intensities[index];
        const Structure* structure = structure_of(row.structure_id.value());
        if (structure == nullptr || !extracts_intensities(*structure)) {
            continue;
        }
        auto settled = std::make_shared<ExtractedIntensity>();
        settled->structure_id = row.structure_id.value();
        settled->index_h = orbit[index][0];
        settled->index_k = orbit[index][1];
        settled->index_l = orbit[index][2];
        settled->f_squared = row.f_squared;
        kept.push_back(std::move(settled));
    }
    for (const std::string& name : dropped) {
        if (warn) {
            warn(named + "the extracted intensities of the Rietveld structure '" + detail::printable_id(name) +
                 "' are not read");
        }
    }
    experiment.extracted_intensities.assign(std::move(kept));
}

void add_loaded_experiment(Project& project, BraggPdExperiment experiment) {
    if (holds_experiment(project, experiment.name)) {
        throw IoError("an experiment named '" + detail::printable_id(experiment.name) +
                      "' is already in the project");
    }
    for (const auto& member : project.experiment_datasets) {
        if (KeyTraits<BraggPdExperiment>::canonical(member->experiment_id.value()) ==
            KeyTraits<BraggPdExperiment>::canonical(experiment.name)) {
            throw IoError("an experiment named '" + detail::printable_id(experiment.name) +
                          "' is already in the project");
        }
    }
    require_held_links(project, experiment);
    project.experiments.push_back(std::move(experiment));
}

std::vector<ExperimentGroup> experiment_groups(const Project& project) {
    std::map<std::string, const ExperimentDataset*> owner;
    for (const auto& member : project.experiment_datasets) {
        owner[KeyTraits<BraggPdExperiment>::canonical(member->dataset_id.value())] = member.get();
    }
    std::vector<ExperimentGroup> groups;
    std::map<std::string, std::size_t> at;  // experiment name -> index into groups
    std::map<std::pair<std::size_t, std::string>, std::size_t> shared;
    std::size_t index = 0;
    for (const auto& experiment : project.experiments) {
        const auto found = owner.find(KeyTraits<BraggPdExperiment>::canonical(experiment->name));
        const ExperimentDataset* member = found == owner.end() ? nullptr : found->second;
        const std::string name = member == nullptr ? experiment->name.value() : member->experiment_id.value();
        // A lone block never joins an experiment of the same name: it keeps an entry of its own.
        const std::string key = (found == owner.end() ? "block:" : "experiment:") +
                                KeyTraits<BraggPdExperiment>::canonical(name);
        const auto [place, fresh] = at.try_emplace(key, groups.size());
        if (fresh) {
            groups.push_back({name, {}, {}});
        }
        ExperimentGroup& group = groups[place->second];
        group.blocks.push_back(index);
        if (member == nullptr || member->shared_dataset.empty()) {
            group.datasets.push_back({experiment->name.value(), {index}, false});
        } else {
            const auto [dataset, first] =
                shared.try_emplace({place->second, member->shared_dataset}, group.datasets.size());
            if (first) group.datasets.push_back({member->shared_dataset, {}, true});
            group.datasets[dataset->second].blocks.push_back(index);
        }
        ++index;
    }
    return groups;
}

std::string experiment_file(const Project& project, const std::string& block) {
    const std::string key = KeyTraits<BraggPdExperiment>::canonical(block);
    for (const auto& member : project.experiment_datasets) {
        if (KeyTraits<BraggPdExperiment>::canonical(member->dataset_id.value()) == key) {
            return fs::path(entity_path("", "experiment", member->experiment_id.value())).generic_string();
        }
    }
    return fs::path(entity_path("", "experiment", block)).generic_string();
}

// Where the block `block` starts and ends in `text` (from its data_ line to the next, data_ lines inside a text field
// not counted); npos when it holds none.
static std::pair<std::size_t, std::size_t> block_span(const std::string& text, const std::string& block) {
    const std::vector<std::size_t> starts = data_block_starts(text);
    const std::string wanted = KeyTraits<BraggPdExperiment>::canonical(block);
    for (std::size_t i = 0; i < starts.size(); ++i) {
        if (KeyTraits<BraggPdExperiment>::canonical(data_header_name(text, starts[i])) == wanted) {
            return {starts[i], i + 1 < starts.size() ? starts[i + 1] : text.size()};
        }
    }
    return {std::string::npos, text.size()};
}

std::string block_section(const std::string& text, const std::string& block) {
    const auto [start, end] = block_span(text, block);
    if (start != std::string::npos) return text.substr(start, end - start);
    // A one-block text is that block whatever its header says; a file of several blocks has nothing for a missing one.
    return data_block_starts(text).size() < 2 ? text : std::string();
}

std::string with_block_section(const std::string& text, const std::string& block, const std::string& section) {
    const auto [start, end] = block_span(text, block);
    if (start == std::string::npos) {
        if (data_block_starts(text).size() < 2) return section;
        // A missing block is added after the others, which stay as they are.
        std::string joined = text;
        if (!joined.empty() && joined.back() != '\n') joined += '\n';
        return joined + section;
    }
    std::string joined = text.substr(0, start) + section;
    // The next block's data_ line stays on a line of its own.
    if (end < text.size() && !joined.empty() && joined.back() != '\n') joined += '\n';
    return joined + text.substr(end);
}

std::vector<std::string> data_block_names(const std::string& text) {
    std::vector<std::string> names;
    for (const std::size_t start : data_block_starts(text)) names.push_back(data_header_name(text, start));
    return names;
}

std::vector<std::string> data_block_sections(const std::string& text) { return data_block_texts(text); }

std::string text_block_refusal(const std::string& text, const std::string& where, bool experiment) {
    try {
        edi_text_block(text, where, experiment, {});
        return {};
    } catch (const std::exception& refusal) {
        return refusal.what();
    }
}

void settle_experiment_datasets(Project& project) {
    std::set<std::string> blocks;
    for (const auto& experiment : project.experiments) {
        blocks.insert(KeyTraits<BraggPdExperiment>::canonical(experiment->name));
    }
    std::map<std::string, int> members;
    std::vector<ItemVec<ExperimentDataset>::Ptr> kept;
    for (const auto& member : project.experiment_datasets) {
        if (blocks.contains(KeyTraits<BraggPdExperiment>::canonical(member->dataset_id.value()))) {
            kept.push_back(member);
            ++members[KeyTraits<BraggPdExperiment>::canonical(member->experiment_id.value())];
        }
    }
    std::erase_if(kept, [&members](const auto& member) {
        return member->shared_dataset.empty() &&
               members[KeyTraits<BraggPdExperiment>::canonical(member->experiment_id.value())] < 2;
    });
    if (kept.size() != project.experiment_datasets.size()) {
        project.experiment_datasets.assign(kept);
    }
}

void require_distinct_experiment_files(const Project& project) {
    std::set<std::string> grouped;
    std::set<std::string> experiments;
    for (const auto& member : project.experiment_datasets) {
        grouped.insert(KeyTraits<BraggPdExperiment>::canonical(member->dataset_id.value()));
        experiments.insert(KeyTraits<BraggPdExperiment>::canonical(member->experiment_id.value()));
    }
    for (const auto& experiment : project.experiments) {
        const std::string key = KeyTraits<BraggPdExperiment>::canonical(experiment->name);
        if (!grouped.contains(key) && experiments.contains(key)) {
            throw IoError("the dataset '" + detail::printable_id(experiment->name) +
                          "' has the name of a grouped experiment: rename one of them");
        }
    }
}

int experiment_group_of(const std::vector<ExperimentGroup>& groups, std::size_t dataset) {
    for (std::size_t group = 0; group < groups.size(); ++group) {
        if (std::ranges::find(groups[group].blocks, dataset) != groups[group].blocks.end()) {
            return static_cast<int>(group);
        }
    }
    return -1;
}

void set_experiment_datasets(Project& project, const std::string& name, const std::vector<std::string>& datasets) {
    std::set<std::string> keys;
    for (const std::string& dataset : datasets) {
        keys.insert(KeyTraits<BraggPdExperiment>::canonical(dataset));
    }
    std::vector<ItemVec<ExperimentDataset>::Ptr> kept;
    for (const auto& member : project.experiment_datasets) {
        if (!keys.contains(KeyTraits<BraggPdExperiment>::canonical(member->dataset_id.value()))) {
            kept.push_back(member);
        }
    }
    project.experiment_datasets.assign(kept);
    if (datasets.size() == 1 && KeyTraits<BraggPdExperiment>::canonical(datasets.front()) ==
                                    KeyTraits<BraggPdExperiment>::canonical(name)) {
        return;
    }
    for (const std::string& dataset : datasets) {
        ExperimentDataset member;
        member.dataset_id = dataset;
        member.experiment_id = name;
        project.experiment_datasets.push_back(member);
    }
}

void rename_experiment(Project& project, ExperimentBase& experiment, const std::string& name) {
    if (name == experiment.name) {
        return;
    }
    // The scan the collection's own rename admission makes — canonical keys, EXCLUDING the
    // experiment being renamed, so its own default spelling ('' <-> experiment) is not mistaken for
    // a second experiment.
    const std::string wanted = KeyTraits<BraggPdExperiment>::canonical(name);
    for (const auto& item : project.experiments) {
        if (static_cast<const ExperimentBase*>(item.get()) != &experiment &&
            KeyTraits<BraggPdExperiment>::canonical(item->name) == wanted) {
            throw IoError("an experiment named '" + detail::printable_id(name) +
                          "' is already in the project");
        }
    }
    // Nor an experiment of several datasets' name, which a lone dataset would share a file with (ADR-0134); one of
    // its own datasets may take it, as the file stays that experiment's.
    bool grouped = false;
    bool member_of = false;
    for (const auto& member : project.experiment_datasets) {
        if (KeyTraits<BraggPdExperiment>::canonical(member->experiment_id.value()) != wanted) continue;
        grouped = true;
        member_of = member_of || KeyTraits<BraggPdExperiment>::canonical(member->dataset_id.value()) ==
                                     KeyTraits<BraggPdExperiment>::canonical(experiment.name);
    }
    if (grouped && !member_of) {
        throw IoError("an experiment named '" + detail::printable_id(name) + "' is already in the project");
    }
    // The rows and parameter names that hold the old name follow it (ItemVec::rename_references).
    experiment.name = name;
}

namespace {

// The first `<name>_copy`, `<name>_copy2`, … that `held` (lower case) does not contain.
std::string copy_name(const std::string& name, const std::set<std::string>& held) {
    const auto lower = [](std::string text) {
        return ascii_lower(std::move(text));
    };
    for (int n = 1;; ++n) {
        std::string candidate = name + '_' + "copy" + (n == 1 ? std::string() : std::to_string(n));
        if (!held.contains(lower(candidate))) {
            return candidate;
        }
    }
}

std::set<std::string> lower_names(const std::vector<std::string>& names) {
    std::set<std::string> out;
    for (std::string name : names) {
        name = ascii_lower(std::move(name));
        out.insert(std::move(name));
    }
    return out;
}

}  // namespace

BraggPdExperiment experiment_copy(const Project& project, const BraggPdExperiment& experiment) {
    std::vector<std::string> names;
    for (const auto& held : project.experiments) {
        names.push_back(KeyTraits<BraggPdExperiment>::canonical(held->name));
    }
    BraggPdExperiment copy(experiment);
    copy.name = copy_name(KeyTraits<BraggPdExperiment>::canonical(experiment.name), lower_names(names));
    drop_fit_results(copy, experiment, &project);
    return copy;
}

std::vector<BraggPdExperiment> experiment_copies(const Project& project, const std::vector<std::size_t>& datasets,
                                                 std::vector<ExperimentDataset>& members) {
    std::vector<std::string> names;
    for (const auto& held : project.experiments) {
        names.push_back(KeyTraits<BraggPdExperiment>::canonical(held->name));
    }
    for (const auto& member : project.experiment_datasets) {
        names.push_back(KeyTraits<BraggPdExperiment>::canonical(member->experiment_id.value()));
    }
    std::vector<BraggPdExperiment> copies;
    for (const std::size_t index : datasets) {
        if (index >= project.experiments.size()) throw std::out_of_range("the project has no experiment " + std::to_string(index));
        BraggPdExperiment copy(*project.experiments[index]);
        copy.name = copy_name(KeyTraits<BraggPdExperiment>::canonical(copy.name), lower_names(names));
        names.push_back(KeyTraits<BraggPdExperiment>::canonical(copy.name));
        drop_fit_results(copy, *project.experiments[index], &project);
        copies.push_back(std::move(copy));
    }
    if (!datasets.empty()) {
        const std::vector<ExperimentGroup> groups = experiment_groups(project);
        const int group = experiment_group_of(groups, datasets.front());
        const auto* original = group < 0 ? nullptr : &groups[static_cast<std::size_t>(group)];
        if (datasets.size() == 1 && (original == nullptr || !original->datasets.front().banked)) return copies;
        const std::string from = original == nullptr ? copies.front().name.value() : original->name;
        const std::string name = copy_name(KeyTraits<BraggPdExperiment>::canonical(from), lower_names(names));
        for (std::size_t i = 0; i < copies.size(); ++i) {
            ExperimentDataset member;
            member.dataset_id = copies[i].name.value();
            member.experiment_id = name;
            const auto source = std::ranges::find_if(project.experiment_datasets, [&](const auto& row) {
                return row->dataset_id.value() == project.experiments[datasets[i]]->name.value();
            });
            if (source != project.experiment_datasets.end()) member.shared_dataset = (*source)->shared_dataset;
            members.push_back(member);
        }
    }
    return copies;
}

Structure structure_copy(const Project& project, const Structure& structure) {
    std::vector<std::string> names;
    for (const auto& held : project.structures) {
        names.push_back(KeyTraits<Structure>::canonical(held->name));
    }
    Structure copy(structure);
    copy.name = copy_name(KeyTraits<Structure>::canonical(structure.name), lower_names(names));
    drop_fit_results(copy, structure, &project);
    return copy;
}

Project empty_project(const std::string& name, const std::string& description) {
    Project project;
    project.structures.clear();
    project.experiments.clear();
    project.metadata.name = validated_project_name(name);
    project.metadata.description = description;
    // A new project declares no stop rules and takes crysta's default set, the one every project shares.
    return project;
}

std::optional<std::pair<double, double>> parameter_text_value(const std::string& text) {
    try {
        const Parameter read = parse_parameter(text, "text");
        const Uncertainty& su = read.uncertainty.get();
        return std::pair{read.value.get(), su.is_known() ? *su : 0.0};
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

void register_peak_type(const std::string& token, BeamModeEnum mode) {
    // ADR-0020 §3: this table and crysta's registry are not locked, and a calculation on the
    // worker thread reads them. So a type is registered before the first worker is built, never
    // while one exists.
    if (work::Worker::any_alive()) {
        throw std::logic_error(
            "edi register_peak_type: a calculation worker exists in this process; a peak type is "
            "registered before the first worker is built");
    }
    peak_type_rows().emplace(token, PeakTypeRow{mode, true});  // idempotent; shipped rows win
    // ADR-0017: the crossing into crysta reads crysta's registry.
    register_engine_peak_type(token, mode);
}

bool peak_type_known(const std::string& token) { return peak_type_rows().count(token) != 0; }

std::optional<BeamModeEnum> peak_type_beam_mode(const std::string& token) {
    const auto& rows = peak_type_rows();
    const auto found = rows.find(token);
    if (found == rows.end() || !found->second.implemented) {
        return std::nullopt;
    }
    return found->second.mode;
}

void visit_registered_peak_types(const std::function<void(const std::string&, std::optional<BeamModeEnum>)>& visitor) {
    for (const auto& [token, row] : peak_type_rows())
        visitor(token, row.implemented ? std::optional<BeamModeEnum>(row.mode) : std::nullopt);
}

std::vector<std::string> registered_peak_types() {
    std::vector<std::string> tokens;
    visit_registered_peak_types([&](const std::string& token,std::optional<BeamModeEnum>){tokens.push_back(token);});
    return tokens;
}

// Completeness and reference integrity are separate FIRST loader obligations.
// Only save value-readback retains its prior relaxed reference role; ordinary
// construction-state GUI restoration always validates links to held structures.
enum class ProjectLoadPolicy { Complete, Construction, SavedValues };
std::string text_field_paragraphs(const std::vector<std::string>& lines,
                                  bool keep_returns);  // defined below

namespace {
// While a file's text is applied (project_with_file_text with a sourced sink), each of the loader's warnings is given
// with the project file it comes from, relative to the project (`experiments/d20.edi`); empty when no one file is it.
thread_local const SourcedWarningSink* sourced_warnings = nullptr;
// Sets the sourced sink for one read and puts the previous one back however the read ends.
class SourcedWarningsScope {
   public:
    explicit SourcedWarningsScope(const SourcedWarningSink* sink) : previous_(sourced_warnings) { sourced_warnings = sink; }
    SourcedWarningsScope(const SourcedWarningsScope&) = delete;
    SourcedWarningsScope& operator=(const SourcedWarningsScope&) = delete;
    ~SourcedWarningsScope() { sourced_warnings = previous_; }

   private:
    const SourcedWarningSink* previous_;
};
}  // namespace

// `data_root`, when given, is where a scan's data files are, for a project read from a scratch save of one.
static void link_savable_names(BraggPdExperiment& experiment);
static void rename_for_saving(Project& project, const WarningSink& on_warning);
// The archive or folder an open project came from, by its last name; empty for one saved nowhere yet.
static std::string opened_name(const Project& project) {
    const std::string& place = project.archive.empty() ? project.path : project.archive;
    return place.empty() ? std::string() : last_name(place);
}

struct PreparedTextEdit {
    const Project& live;
    // cppcheck-suppress uninitMemberVarNoCtor ; a reference, bound wherever the edit is built
    const std::string& relative;
    const Structure* edited;
};

// A flag of the analysis file: `true` or `false`, any other token is refused.
static bool strict_bool(const std::string& token, const char* tag, const std::string& where) {
    if (token == "true") {
        return true;
    }
    if (token == "false") {
        return false;
    }
    throw IoError(std::string("malformed ") + tag + " '" + token + "' (need true or false): " + where);
}

// One value of the project record as written: a word, or what stands between quotes of either kind. A comment can follow
// it, as in the other files.
struct RecordValue {
    std::string text;
    bool quoted = false;
    bool comment = false;
};

static RecordValue record_value(const ProjectRecordItem& item, const std::string& record_where) {
    const auto refuse = [&item, &record_where](const char* why) {
        return IoError(detail::joined({"project.edi ", item.tag, why, " in line ", std::to_string(item.line), ": ", record_where}));
    };
    const std::string& raw = item.value;
    const std::size_t start = raw.find_first_not_of(" \t\r");
    if (start == std::string::npos || raw[start] == '#') throw refuse(" has no value");
    RecordValue value;
    const char quote = raw[start];
    value.quoted = quote == '"' || quote == '\'';
    std::size_t end = raw.find_first_of(" \t\r", start);
    if (value.quoted) {
        // The quote that white space or the line's end follows closes the value. The save writes no quote of the same
        // kind inside a double-quoted one, so there any other is refused.
        end = raw.find(quote, start + 1);
        while (quote == '\'' && end != std::string::npos && end + 1 < raw.size() &&
               std::string_view(" \t\r").find(raw[end + 1]) == std::string_view::npos)
            end = raw.find(quote, end + 1);
        if (end == std::string::npos) throw refuse(" has a malformed quoted value");
        value.text = raw.substr(start + 1, end - start - 1);
        ++end;
        if (end < raw.size() && std::string_view(" \t\r").find(raw[end]) == std::string_view::npos)
            throw refuse(" has a malformed quoted value");
    } else {
        value.text = raw.substr(start, end == std::string::npos ? end : end - start);
    }
    const std::size_t rest = raw.find_first_not_of(" \t\r", end);
    value.comment = rest != std::string::npos && raw[rest] == '#';
    if (rest != std::string::npos && !value.comment)
        throw refuse(value.quoted ? " has a malformed quoted value" : " has an unquoted value carrying whitespace");
    return value;
}

// The same where only the text counts: a bare `?` (unknown) is empty, a quoted one is a question mark.
static std::string record_text_value(const ProjectRecordItem& item, const std::string& record_where) {
    RecordValue value = record_value(item, record_where);
    if (!value.quoted && value.text == "?") value.text.clear();
    return std::move(value.text);
}

// The text of a metadata item: a bare `.` (not applicable) is no text, as a bare `?` (unknown) is, for every one of
// them, the name and the times included. The save keeps the mark the file has.
static std::string metadata_text(const ProjectRecordItem& item, const std::string& record_where) {
    RecordValue value = record_value(item, record_where);
    if (!value.quoted && (value.text == "." || value.text == "?")) value.text.clear();
    return std::move(value.text);
}

// The accepted domain is the one the public boundary can MATERIALIZE, not merely
// the lexical shape — `31 Feb 2024 12:34:56` matches the shape, parses through
// std::get_time (which validates no calendar), and then blows up in the binding's
// datetime construction at first attribute access, far from the record. So after
// the shape, the fields are checked as a real calendar datetime: year >= 1 (Python
// datetime's floor), day within the month (leap Februaries included), clock fields
// in range.
static void require_star_timestamp(const char* tag, const std::string& value, const std::string& record_where) {
    static const std::regex star_timestamp(
        R"((\d{1,2}) (Jan|Feb|Mar|Apr|May|Jun|Jul|Aug|Sep|Oct|Nov|Dec) (\d{4}) (\d{2}):(\d{2}):(\d{2}))");
    if (value.empty()) {
        return;
    }
    std::smatch parts;
    if (!std::regex_match(value, parts, star_timestamp)) {
        throw IoError(std::string("project.edi ") + tag + " '" + value +
                      "' is not a STAR timestamp ('%d %b %Y %H:%M:%S'): " +
                      record_where);
    }
    const int day = std::stoi(parts[1]);
    int month = 0;
    while (parts[2] != kMonths[month]) {
        ++month;
    }
    const int year = std::stoi(parts[3]);
    const int hour = std::stoi(parts[4]);
    const int minute = std::stoi(parts[5]);
    const int second = std::stoi(parts[6]);
    const bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    static const int kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const int days_in_month = kDays[month] + (month == 1 && leap ? 1 : 0);
    if (year < 1 || day < 1 || day > days_in_month || hour > 23 || minute > 59 ||
        second > 59) {
        throw IoError(std::string("project.edi ") + tag + " '" + value +
                      "' is not a materializable calendar datetime: " + record_where);
    }
}

// The project record:
//   - a restorable record restores silently — the round trip is identity on every field the
//     writer emits (bare `?` is the record's spelling for an empty value; a quoted value is
//     a literal);
//   - a malformed, unreadable, or not-provably-understood record REFUSES (IoError naming
//     the file and the offending item) — the record exists, so defaulting would silently
//     discard what it holds;
//   - a present-but-incomplete record (every partial record written before records were complete, the committed
//     corpus ones included) restores what it carries and keeps constructed defaults for the
//     rest, silently — nothing saved is substituted, and a diagnostic here fired on all
//     prior output forever, breaking the shipped stderr-silence contracts;
//   - an absent record defaults with the named diagnostic below.
// Returns whether the record gives the project a name.
static bool read_project_record(Project& project, const fs::path& root, const std::string& directory,
                                const WarningSink& warn) {
    const fs::path record_file = root / "project.edi";
    // Presence is decided IN THE NAMESPACE (symlink_status — the only query that does not
    // follow), never by is_regular_file alone: a directory, a symlink that does not resolve, a
    // FIFO, a socket, a device or an entry stat cannot examine all used to read as "absent" and
    // silently default — the silent-default class reached through the filesystem instead of
    // through content. Present in the namespace, the record is restored only from a readable
    // regular file (following links); every other shape REFUSES naming what it is.
    std::error_code record_link_error;
    const fs::file_status record_link = fs::symlink_status(record_file, record_link_error);
    if (record_link_error && record_link.type() != fs::file_type::not_found) {
        throw IoError("project.edi at '" + record_file.string() + "' cannot be examined (" +
                      record_link_error.message() + ")");
    }
    if (fs::exists(record_link)) {
        const std::string record_where = record_file.string();
        const ReadingScope reading(record_where);  // its reading and every check of its values
        std::error_code record_status_error;
        const fs::file_status record_status = fs::status(record_file, record_status_error);
        if (record_status_error && record_status.type() != fs::file_type::not_found) {
            throw IoError("project.edi at '" + record_where + "' cannot be examined (" +
                          record_status_error.message() + ")");
        }
        if (!fs::is_regular_file(record_status)) {
            throw IoError("project.edi at '" + record_where +
                          "' is present but is not a readable regular file (" +
                          describe_non_regular_entry(record_status, record_link) + ")");
        }
        const std::string record_text = read_file(record_where);
        // Content-level readability, same tier: the record must be text this process can hand
        // to Python faithfully, so invalid UTF-8 refuses HERE, naming the file and offset —
        // restored into metadata it would leak a RuntimeError at first attribute access, far
        // from its cause (and the offending bytes are deliberately not echoed into the message).
        if (const std::optional<std::size_t> bad = first_invalid_utf8_offset(record_text)) {
            throw IoError("project.edi at '" + record_where +
                          "' is not valid UTF-8 (first invalid byte at offset " +
                          std::to_string(*bad) + ")");
        }
        // Structural well-formedness of the WHOLE document stays parse_block's job — an
        // unterminated quote or truncated loop anywhere in the record refuses exactly as
        // before; the parsed block is deliberately NOT consumed for the owned fields.
        const Block record_block = parse_block(record_text, record_where, false);
        // The six owned fields and the version declaration are extracted LEXICALLY, line by
        // line, in the writer's own grammar — parse_block's token stream erases the
        // quoted-vs-bare distinction, so a quoted literal "?" silently collapsed into the
        // bare `?` missing-value sentinel and a save-load changed a reachable user value. The
        // grammar: a bare `?` is empty; a value in double or single quotes is what stands
        // between them; any other word is itself; a comment can follow. Anything else refuses.
        // A tag compared whole, in any case, as crysta's reader compares it.
        const auto tag_is = [](const ProjectRecordItem& item, const std::string& tag) {
            return item.tag.size() == tag.size() &&
                   std::equal(tag.begin(), tag.end(), item.tag.begin(), [](char a, char b) {
                       return ascii_lower(a) == ascii_lower(b);
                   });
        };
        static const char* const kMetadataFields[7] = {
            "name", "title", "description", "authors", "created", "last_modified", "timestamp"};
        std::optional<std::string> declared_version;
        // ADR-0017 §14: the plot renderer diffraction-lib declares in the record - an engine
        // choice, beside the calculator and the minimizer, that edi does not make.
        std::optional<std::string> declared_plot_renderer;
        // How the project writes values with a standard uncertainty.
        std::optional<std::string> declared_su_rule;
        std::map<std::string, std::string> restored;
        std::vector<std::pair<std::string, std::string>> retired;
        {
            // Whole items as crysta's one tokenizer reads them (project_record_items): a tag with its complete value,
            // so a line inside another item's text value is never read as a field.
            const std::string version_tag = "_edi.schema_version";
            const std::string renderer_tag = "_rendering_plot.type";
            const std::string su_rule_tag = "_su_format.rule";
            const std::vector<ProjectRecordItem> items = project_record_items(record_text);
            // A byte-order mark before the first item belongs to its tag for every reader of the record, a save's too.
            if (const std::size_t mark = cif_lexer::utf8_bom_size(record_text); mark > 0) {
                const std::vector<ProjectRecordItem> bare = project_record_items(record_text.substr(mark));
                const std::size_t first = record_text.find_first_of("\r\n", mark);
                const std::string line = record_text.substr(mark, first == std::string::npos ? first : first - mark);
                if (line.find_first_not_of(" \t") != std::string::npos && line[line.find_first_not_of(" \t")] != '#')
                    throw IoError(detail::joined({"project.edi has an invisible byte-order mark before ",
                                                  bare.empty() || bare.front().tag.empty() ? "its first item" : bare.front().tag,
                                                  " in line 1; save the file as UTF-8 without it: ", record_where}));
            }
            for (const ProjectRecordItem& item : items) {
                if (item.tag.empty()) continue;
                if (tag_is(item, version_tag) && !declared_version.has_value()) {
                    declared_version = record_text_value(item, record_where);
                    continue;
                }
                if (tag_is(item, renderer_tag) && !declared_plot_renderer.has_value()) {
                    declared_plot_renderer = record_text_value(item, record_where);
                    continue;
                }
                // The project's Structure view settings, each checked as a structure's; another program's item
                // (diffraction-lib's `show_labels`, in projects it wrote) is left in the record, as crysta reads it.
                if (item.tag.starts_with("_structure_view.") &&
                    detail::is_structure_view_item(item.tag.substr(std::string_view("_structure_view.").size()))) {
                    const std::string name = item.tag.substr(std::string_view("_structure_view.").size());
                    const std::string value = record_text_value(item, record_where);
                    if (const std::string why = detail::structure_view_refusal(name, value); !why.empty()) {
                        std::string message = "project.edi: ";
                        message.append(why).append(": ").append(record_where);
                        throw IoError(message);
                    }
                    std::map<std::string, std::string> view = project.structure_view.get();
                    view[name] = value;
                    project.structure_view = std::move(view);
                    continue;
                }
                if (tag_is(item, su_rule_tag)) {
                    if (declared_su_rule.has_value()) {
                        throw IoError(std::string("project.edi declares ").append(su_rule_tag).append(" more than once: ").append(record_where));
                    }
                    declared_su_rule = record_text_value(item, record_where);
                    continue;
                }
                // A retired description tag (ADR-0054) converts below, once, and is never
                // written back.
                if (detail::is_retired_metadata_tag(item.tag)) {
                    retired.emplace_back(item.tag, metadata_text(item, record_where));
                    continue;
                }
                for (const char* field : kMetadataFields) {
                    const std::string tag = std::string("_metadata.") + field;
                    if (!tag_is(item, tag)) continue;
                    // A duplicated field is ambiguous about what the record holds — refuse,
                    // the `_fit_parameter` duplicate rule's shape.
                    if (restored.count(tag) != 0) {
                        throw IoError(std::string("project.edi declares ").append(tag).append(" more than once: ").append(record_where));
                    }
                    // A long description is a semicolon text field after its tag, as crysta writes it (crysta's
                    // ADR on display metadata, item 12): a line break inside a paragraph is a space, and an empty
                    // line a paragraph break.
                    if (item.text_field) {
                        if (!item.text_closed)
                            throw IoError(std::string("project.edi ").append(tag).append(" has an unterminated text field: ").append(record_where));
                        restored.emplace(
                            tag, text_field_paragraphs(item.text,
                                                       std::string_view(field) == "description"));
                        break;
                    }
                    restored.emplace(tag, metadata_text(item, record_where));
                    break;
                }
            }
        }
        // A save writes these items new, without what stands behind the value. It keeps every other line of the record.
        for (const ProjectRecordItem& item : project_record_items(record_text)) {
            const bool rewritten = tag_is(item, "_edi.schema_version") || tag_is(item, "_su_format.rule") ||
                                   detail::is_retired_metadata_tag(item.tag) || item.tag.starts_with("_structure_view.") ||
                                   std::ranges::any_of(kMetadataFields, [&](const char* field) {
                                       return tag_is(item, std::string("_metadata.") + field);
                                   });
            if (rewritten && !item.text_field && item.value.find('#') != std::string::npos &&
                record_value(item, record_where).comment)
                warn(detail::joined({"project.edi holds a comment behind ", item.tag, " in line ", std::to_string(item.line),
                                     ", which a save does not keep"}));
        }
        // The format declaration is required, integer, and no newer than the version the
        // delegated writer emits (3): a record from a NEWER writer refuses rather than being
        // misread. The 3 here and crysta's writer constant cannot drift silently — a crysta
        // version bump reds the round-trip gate at crysta's own edi-verification step.
        if (!declared_version.has_value()) {
            throw IoError("project.edi declares no _edi.schema_version: " + record_where);
        }
        {
            std::size_t consumed = 0;
            int version = 0;
            try {
                version = std::stoi(*declared_version, &consumed);
            } catch (const std::exception&) {
                consumed = 0;
            }
            if (consumed != declared_version->size() || version < 1 || version > 3) {
                throw IoError("project.edi declares unsupported _edi.schema_version '" +
                              *declared_version + "' (this loader reads 1..3): " + record_where);
            }
        }
        // `auto` is the one plot renderer: each host draws with its own. Any other declared
        // `_rendering_plot.type` warns naming it, as the calculator and the minimizer do, and the
        // project loads; a missing value (`?`) declares no choice.
        if (declared_plot_renderer.has_value() && !declared_plot_renderer->empty() &&
            *declared_plot_renderer != "auto") {
            warn("unsupported _rendering_plot.type \"" + *declared_plot_renderer +
                 "\" - using auto");
        }
        // / paired-verify ruling: a field the record does not carry keeps its constructed
        // default SILENTLY. Every record committed before then is partial, so an
        // incomplete-record stderr diagnostic fired on every load of the tool's own prior
        // output, forever, and broke the shipped stderr-silence contracts (c09_t9's silent
        // library fit, the machine channel, c11_t35's CLI runs). Nothing saved is being
        // substituted here — what the record carries restores exactly — so silence is not the
        // defect this task removes; the ABSENT-record diagnostic below is unchanged.
        const auto restore = [&restored](const char* field, std::string& into) {
            const auto found = restored.find(std::string("_metadata.") + field);
            if (found != restored.end()) {
                into = found->second;
            }
        };
        if (!retired.empty()) {
            std::vector<std::string> notices;
            try {
                notices = detail::apply_legacy_metadata(retired, project);
            } catch (const std::invalid_argument& refusal) {
                throw IoError(std::string("project.edi: ") + refusal.what() + ": " + record_where);
            }
            for (const std::string& notice : notices) {
                warn(notice);
            }
        }
        restore("name", project.metadata.name);
        restore("title", project.metadata.title);
        restore("description", project.metadata.description);
        restore("authors", project.metadata.authors);
        if (declared_su_rule.has_value()) {
            if (*declared_su_rule != "iucr_19" && *declared_su_rule != "iucr_99") {
                throw IoError("project.edi _su_format.rule is '" + *declared_su_rule +
                              "', expected iucr_19 or iucr_99: " + record_where);
            }
            project.su_rule = *declared_su_rule;
        }
        // A project saved before the view was the project's: its first structure's settings, once.
        if (project.structure_view.get().empty() && !project.structures.empty()) {
            project.structure_view = project.structures.front()->view.get();
        }
        restore("created", project.metadata.created);
        restore("last_modified", project.metadata.last_modified);
        restore("timestamp", project.metadata.timestamp);
        // Semantic validity of what was restored: a name carrying a path separator reaches
        // datablock paths on the next save (the binding setter and crysta's writer both refuse
        // it), and a created/last_modified this grammar cannot read would break every later
        // access far from its cause (the binding parses BOTH via star_datetime) — refuse here,
        // at the boundary, instead. `_metadata.timestamp` is deliberately NOT validated: the
        // binding exposes it as an opaque string, and upstream's own written records carry it
        // as ISO-8601 (the committed cosio-d20-scan-3f corpus record) — STAR-validating it
        // refused real saved data.
        if (project_name_has_separator(project.metadata.name)) {
            throw IoError("project.edi _metadata.name '" + project.metadata.name +
                          "' contains a path separator: " + record_where);
        }
        require_star_timestamp("_metadata.created", project.metadata.created, record_where);
        require_star_timestamp("_metadata.last_modified", project.metadata.last_modified, record_where);
        // ADR-0150: the record's `_project_experiment.id` loop is the experiments' order. The datasets of one file
        // stay together at the place of the first the loop names; files the loop does not name follow in file order.
        if (const Loop* order = record_block.loop_with("_project_experiment.id")) {
            const auto canonical = [](const std::string& name) { return KeyTraits<BraggPdExperiment>::canonical(name); };
            std::map<std::string, std::string> file_of;
            for (const auto& member : project.experiment_datasets) {
                file_of[canonical(member->dataset_id.value())] = "file:" + canonical(member->experiment_id.value());
            }
            const auto group_of = [&](const std::string& name) {
                const auto found = file_of.find(canonical(name));
                return found == file_of.end() ? "block:" + canonical(name) : found->second;
            };
            std::map<std::string, std::size_t> place;
            for (std::size_t at = 0; at < order->rows.size(); ++at) {
                const std::string id = loop_cell(*order, order->rows[at], "_project_experiment.id", record_where);
                if (!holds_experiment(project, id)) {
                    warn("project.edi names the experiment '" + id + "', which the project does not hold");
                    continue;
                }
                place.try_emplace(group_of(id), at);
            }
            std::vector<std::shared_ptr<BraggPdExperiment>> ordered(project.experiments.begin(),
                                                                    project.experiments.end());
            const auto key = [&](const std::shared_ptr<BraggPdExperiment>& experiment) {
                const auto found = place.find(group_of(experiment->name.value()));
                return found == place.end() ? order->rows.size() : found->second;
            };
            std::stable_sort(ordered.begin(), ordered.end(),
                             [&key](const auto& a, const auto& b) { return key(a) < key(b); });
            project.experiments.assign(std::move(ordered));
        }
        const auto name = restored.find("_metadata.name");
        return name != restored.end() && !name->second.empty();
    } else {
        // , the packet-committed decision (2026-09-20): a record-less directory is VALID —
        // every directory saved before the record writer landed is in this state, and refusing
        // would make edi's own prior output unopenable. The substitution is no longer silent:
        // exactly one diagnostic line, on stderr, because stdout stays the machine channel's
        // versioned record (`--report machine`).
        warn("no project.edi in '" + directory +
             "' - loading with default metadata (name 'untitled_project')");
    }
    return false;
}

// The `_minimizer` items of the analysis file `where`.
static void read_minimizer_settings(const Block& block, const std::string& where, Project& project,
                                    const WarningSink& warn) {
    // The declared iteration bound. The tag has ridden in analysis files since the
    // diffraction-lib ports; honoring it makes the project data the ONE place a bounded fit
    // is declared (edi's CLI deliberately has no iteration flag). Malformed values fail
    // closed — a bound that silently parsed as unbounded would run a fit the project said
    // not to run.
    const std::string* declared_bound = block.find("_minimizer.max_iterations");
    if (declared_bound != nullptr) {
        std::size_t consumed = 0;
        int bound = 0;
        try {
            bound = std::stoi(*declared_bound, &consumed);
        } catch (const std::exception&) {
            consumed = 0;
        }
        if (consumed != declared_bound->size() || bound < 1) {
            throw IoError("malformed _minimizer.max_iterations '" + *declared_bound +
                          "' (need a positive integer): " + where);
        }
        project.minimizer_max_iterations = bound;
    }
    // `crysta` is the supported minimizer and the default. Any other value warns naming it
    // and the fit runs with crysta; the value is kept as written, so a save returns it and
    // a later edi that supports it still sees it.
    if (const std::string* type = block.find("_minimizer.type")) {
        if (*type != "crysta") {
            warn("unsupported _minimizer.type \"" + *type + "\" - using crysta");
        }
        project.minimizer_type = *type;
    }
    // The declared descent and chi-square tolerance, under the bound's fail-closed rule. The
    // descent must be a registered id verbatim (resolved from the linked crysta registry,
    // never a transcribed list) — an unknown or lookalike token refuses naming the registry
    // rather than running the default.
    if (const std::string* descent = block.find("_minimizer.descent")) {
        // An older file may name a descent crysta has since retired: it loads as fast descent,
        // says so once, and a save writes fast_descent.
        if (detail::is_retired_descent(*descent)) {
            warn("_minimizer.descent " + *descent + " is retired; the fit runs fast_descent instead");
            project.descent = "fast_descent";
        } else {
            // The default's former id loads under its current one, so a save writes that.
            const std::string id = current_descent_id(*descent);
            const std::vector<std::string> ids = descent_ids();
            if (std::find(ids.begin(), ids.end(), id) == ids.end()) {
                std::string registered;
                for (const std::string& known : ids) {
                    registered += (registered.empty() ? "" : ", ") + known;
                }
                throw IoError("unknown _minimizer.descent '" + *descent +
                              "' (registered descents: " + registered +
                              "): " + where);
            }
            project.descent = id;
        }
    }
    if (const std::string* tolerance = block.find("_minimizer.chi_square_tolerance")) {
        double value = 0.0;
        try {
            value = to_double(*tolerance, where);
        } catch (const std::exception&) {
            value = 0.0;
        }
        if (!(value > 0.0)) {
            throw IoError("malformed _minimizer.chi_square_tolerance '" + *tolerance +
                          "' (need a positive number): " + where);
        }
        project.minimizer_chi_square_tolerance = value;
    }
    // The stop rules, their Shift/s.u. value and the moment-zero option, as crysta reads them. An older file's
    // single `_minimizer.stop_rule` reads as the set it meant: `shift_su` also stopped on the chi-square change.
    const std::string* rules = block.find("_minimizer.stop_rules");
    const std::string* old_rule = block.find("_minimizer.stop_rule");
    if (rules != nullptr && old_rule != nullptr) {
        throw IoError("_minimizer.stop_rules and the older _minimizer.stop_rule are both declared; keep "
                      "_minimizer.stop_rules: " + where);
    }
    if (rules != nullptr) {
        std::string text = *rules;
        if (text.size() >= 2 && (text.front() == '"' || text.front() == '\'') && text.back() == text.front()) {
            text = text.substr(1, text.size() - 2);
        }
        try {
            set_minimizer_stop_rules(project, text);
        } catch (const std::invalid_argument& error) {
            throw IoError(std::string(error.what()) + ": " + where);
        }
    } else if (old_rule != nullptr) {
        if (*old_rule != "chi_square_change" && *old_rule != "shift_su") {
            throw IoError("unknown _minimizer.stop_rule '" + *old_rule + "' (chi_square_change or shift_su): " +
                          where);
        }
        project.minimizer_stop_rules = *old_rule == "shift_su" ? "chi_square_change shift_su" : "chi_square_change";
    }
    if (const std::string* shift = block.find("_minimizer.shift_tolerance")) {
        double value = 0.0;
        try {
            value = to_double(*shift, where);
        } catch (const std::exception&) {
            value = 0.0;
        }
        if (!(value > 0.0)) {
            throw IoError("malformed _minimizer.shift_tolerance '" + *shift +
                          "' (need a positive number): " + where);
        }
        project.minimizer_shift_tolerance = value;
    }
    if (const std::string* zero = block.find("_minimizer.moments_near_zero")) {
        if (*zero != "try_exact_zero" && *zero != "keep_free") {
            throw IoError("unknown _minimizer.moments_near_zero '" + *zero + "' (try_exact_zero or keep_free): " +
                          where);
        }
        project.minimizer_moments_near_zero = *zero;
    }
}

// The scan the analysis file `where` declares, the parameters its files share and the experiment sets.
static void read_scan_declaration(const Block& block, const std::string& where, Project& project,
                                  const std::map<std::string, std::string>& legacy_names,
                                  const std::map<std::string, int>& experiment_versions) {
    // The `_sequential_fit.*` declaration and its extract loop (crysta's parse,
    // mirrored). Boolean tokens are strict ("true"/"false" only) — a token that silently
    // parsed as false would run the scan in the wrong order, the iteration bound's own
    // fail-closed rule.
    if (const std::string* data_dir = block.find("_sequential_fit.data_dir")) {
        // Review-1 F5: refuse an escaping spelling before it can cross into the engine.
        try {
            validate_sequential_data_dir(*data_dir, ": " + where);
        } catch (const std::invalid_argument& error) {
            throw IoError(error.what());
        }
        project.sequential_fit.data_dir = *data_dir;
    }
    if (const std::string* pattern = block.find("_sequential_fit.file_pattern")) {
        project.sequential_fit.file_pattern = *pattern;
    }
    if (const std::string* reverse = block.find("_sequential_fit.reverse")) {
        project.sequential_fit.reverse = strict_bool(*reverse, "_sequential_fit.reverse", where);
    }
    if (const std::string* parallel = block.find("_sequential_fit.parallel_fits")) {
        std::size_t used = 0;
        long count = 0;
        try {
            count = std::stol(*parallel, &used);
        } catch (const std::exception&) {
            used = 0;
        }
        if (used != parallel->size() || count < 1 || count > 1024) {
            throw IoError("_sequential_fit.parallel_fits is '" + *parallel +
                          "' (need a whole number from 1 to 1024): " + where);
        }
        project.sequential_fit.parallel_fits = static_cast<int>(count);
    }
    if (const std::string* save = block.find("_sequential_fit.save_patterns")) {
        project.sequential_fit.save_patterns =
            strict_bool(*save, "_sequential_fit.save_patterns", where);
    }
    if (const std::string* file = block.find("_sequential_fit.template_file")) {
        project.sequential_fit.template_file = *file;
    }
    if (const auto extract = block.rows_with("_sequential_fit_extract.id", where)) {
        for (const auto& row : extract->rows) {
            SequentialExtractRule rule;
            rule.id = loop_cell(*extract, row, "_sequential_fit_extract.id",
                                where);
            rule.target = loop_cell(*extract, row, "_sequential_fit_extract.target",
                                    where);
            rule.pattern = loop_cell(*extract, row, "_sequential_fit_extract.pattern",
                                     where);
            rule.required = strict_bool(loop_cell(*extract, row,
                                                  "_sequential_fit_extract.required",
                                                  where),
                                        "_sequential_fit_extract.required", where);
            project.sequential_fit.extract.push_back(rule);
        }
    }
    // A series of joint fits: one file pattern per experiment, and then no `file_pattern`.
    if (const auto members = block.rows_with("_sequential_fit_experiment.experiment_id", where)) {
        if (block.find("_sequential_fit.file_pattern") != nullptr) {
            throw IoError(
                "_sequential_fit.file_pattern and a _sequential_fit_experiment loop are both declared (a series "
                "of joint fits takes one pattern per experiment): " +
                where);
        }
        for (const auto& row : members->rows) {
            SequentialFitExperiment member;
            member.experiment_id = loop_cell(*members, row, "_sequential_fit_experiment.experiment_id",
                                             where);
            member.file_pattern = loop_cell(*members, row, "_sequential_fit_experiment.file_pattern",
                                            where);
            project.sequential_fit.experiments.push_back(member);
        }
    }
    if (const auto shared = block.rows_with("_parametric_fit_shared.parameter_unique_name", where)) {
        for (const auto& row : shared->rows) {
            ParametricSharedParameter parameter;
            parameter.parameter_unique_name = detail::current_parameter_reference(
                legacy_names, experiment_versions,
                loop_cell(*shared, row, "_parametric_fit_shared.parameter_unique_name", where));
            project.sequential_fit.shared.push_back(parameter);
        }
    }
    if (const auto sets = block.rows_with("_experiment_set.id", where)) {
        for (const auto& row : sets->rows) {
            ExperimentSet set;
            set.id = loop_cell(*sets, row, "_experiment_set.id", where);
            set.template_experiment_id =
                loop_cell(*sets, row, "_experiment_set.template_experiment_id", where);
            project.experiment_sets.push_back(set);
        }
    }
    if (const auto members = block.rows_with("_experiment_set_member.experiment_id", where)) {
        for (const auto& row : members->rows) {
            ExperimentSetMember member;
            member.experiment_id =
                loop_cell(*members, row, "_experiment_set_member.experiment_id", where);
            member.set_id = loop_cell(*members, row, "_experiment_set_member.set_id", where);
            project.experiment_set_members.push_back(member);
        }
    }
}

// The aliases and constraints of the analysis file `where`.
static void read_relation_rows(const Block& block, const std::string& where, Project& project,
                               const std::map<std::string, std::string>& legacy_names,
                               const std::map<std::string, int>& experiment_versions) {
    if (const auto aliases = block.rows_with("_alias.id", where)) {
        for (const auto& row : aliases->rows) {
            ParameterAlias alias;
            alias.id = loop_cell(*aliases, row, "_alias.id", where);
            const std::string name = detail::current_parameter_reference(
                legacy_names, experiment_versions,
                loop_cell(*aliases, row, "_alias.parameter_unique_name", where));
            // An older file's position name is refused, never guessed.
            // The names of an experiment that is gone cannot be told from older ones; what is missing is said with its remedy.
            if (holds_experiment(project, name.substr(0, name.find('.')))) refuse_older_parameter_name(project, name);
            alias.parameter_unique_name = name;
            project.aliases.push_back(alias);
        }
    }
    if (const auto constraints = block.rows_with("_constraint.expression", where)) {
        const bool has_id = constraints->column("_constraint.id") >= 0;
        for (const auto& row : constraints->rows) {
            ParameterConstraint constraint;
            constraint.expression = detail::project_constraint_expression(
                loop_cell(*constraints, row, "_constraint.expression", where),
                [&](const std::string& name) {
                    return detail::current_parameter_reference(legacy_names, experiment_versions, name);
                });
            // An omitted id is the text left of the '=', as diffraction-lib and crysta read it;
            // crysta then checks the whole constraint (refresh_relations below).
            std::string id;
            if (has_id) {
                id = loop_cell(*constraints, row, "_constraint.id", where);
            } else {
                const std::string& text = constraint.expression.value();
                const std::size_t equals = text.find('=');
                id = equals == std::string::npos ? std::string() : text.substr(0, equals);
                id.erase(0, id.find_first_not_of(" \t"));
                id.erase(id.find_last_not_of(" \t") + 1);
                // crysta's reader refuses the same two rows with the same codes.
                const auto refuse = [&where](const char* code, std::string message) {
                    throw DomainValidationError({Diagnostic{code, Severity::Error,
                                                            where,
                                                            std::move(message), {}, "crysta"}});
                };
                if (id.empty()) {
                    refuse("crysta.domain.constraint_syntax",
                           "constraint '" + std::to_string(project.constraints.size() + 1) +
                               "': a constraint is '<alias> = <expression>', and '" + text +
                               "' names no alias left of an '='");
                }
                for (const auto& other : project.constraints) {
                    if (other->id.value() == id) {
                        std::string message = "parameter '";
                        message.append(id).append("' is set by two constraints, '");
                        message.append(other->expression.value()).append("' and '").append(text).append("'");
                        refuse("crysta.domain.constraint_target", message);
                    }
                }
            }
            constraint.id = id;
            if (constraints->column("_constraint.enabled") >= 0) {  // absent: every constraint applies
                constraint.enabled = strict_bool(
                    loop_cell(*constraints, row, "_constraint.enabled", where),
                    "_constraint.enabled", where);
            }
            project.constraints.push_back(constraint);
        }
    }
}

// The last fit's result in the analysis file `where`, with each bank's and each phase's share.
static void read_fit_result(const Block& block, const std::string& where, Project& project) {
    // The last fit's result (`_fit_result`, diffraction-lib's names) and each bank's share
    // (`_fit_result_bank`), read iff `_fit_result.result_kind` is present — crysta's read,
    // mirrored. A malformed value fails closed: a result read wrong would describe a fit that never
    // ran. The category stays outside the covered set, so the fields diffraction-lib writes and edi
    // does not carry yet (its other R factors) load as they always did.
    if (const std::string* kind = block.find("_fit_result.result_kind")) {
        const auto text = [&block](const char* tag) {
            const std::string* value = block.find(tag);
            return value != nullptr ? *value : std::string();
        };
        const auto number = [&block, &where](const char* tag) {
            const std::string* value = block.find(tag);
            return value != nullptr ? to_double(*value, where) : 0.0;
        };
        const auto count = [&number, &block, &where](const char* tag) {
            const double value = number(tag);
            if (!(value >= 0.0) || value > 2.0e9 || value != std::floor(value)) {
                const std::string* raw = block.find(tag);
                throw IoError(std::string("malformed ") + tag + " '" + (raw != nullptr ? *raw : "") +
                              "' (need a whole number): " + where);
            }
            return static_cast<int>(value);
        };
        const auto flag = [&block, &where](const char* tag) {
            const std::string* value = block.find(tag);
            return value != nullptr && strict_bool(*value, tag, where);
        };
        FitResultRecord& result = project.fit_result;
        result.result_kind = *kind;
        result.success = flag("_fit_result.success");
        result.message = text("_fit_result.message");
        result.iterations = count("_fit_result.iterations");
        result.fitting_time = number("_fit_result.fitting_time");
        // An agreement factor is absent when it was not a number, or in a result written before it.
        const auto factor = [&block, &number](const char* tag) {
            return block.find(tag) != nullptr ? std::optional<double>(number(tag)) : std::nullopt;
        };
        result.reduced_chi_square = factor("_fit_result.reduced_chi_square");
        result.objective_name = text("_fit_result.objective_name");
        result.objective_value = factor("_fit_result.objective_value");
        result.n_data_points = count("_fit_result.n_data_points");
        result.n_parameters = count("_fit_result.n_parameters");
        result.n_free_parameters = count("_fit_result.n_free_parameters");
        result.degrees_of_freedom = count("_fit_result.degrees_of_freedom");
        result.covariance_available = flag("_fit_result.covariance_available");
        result.exit_reason = text("_fit_result.exit_reason");
        result.prof_wr_factor = factor("_fit_result.prof_wr_factor");
        result.prof_r_factor = factor("_fit_result.prof_r_factor");
        result.prof_wr_expected = factor("_fit_result.prof_wr_expected");
        result.prof_cr_factor = factor("_fit_result.prof_cr_factor");
        result.prof_cwr_factor = factor("_fit_result.prof_cwr_factor");
        result.profile_function = detail::saved_result_profile(text("_fit_result.profile_function"));
        result.background_function = text("_fit_result.background_function");
        result.descent = current_descent_id(text("_fit_result.descent"));
        result.stopping_rule = text("_fit_result.stopping_rule");
        result.stopping_value = factor("_fit_result.stopping_value");
        result.last_shift_su = factor("_fit_result.last_shift_su");
        result.scope = text("_fit_result.scope");
        const bool scoped = !result.scope.empty();
        const std::string message = result.message;
        const bool each_fitted_alone = message.empty() ? project.fitting_mode == "independent"
                                                       : message.find(", reduced chi-square ") != std::string::npos;
        if (!scoped) {
            // A record written before the item, as crysta reads it: beside a scan nothing says whether the scan or
            // its template was fitted. The next save writes the answer, so no reader asks again. Only the
            // message of independent fits gives each one's own chi-square, whatever the mode and the names are now.
            result.scope = project.sequential_fit.declared() ? "unknown"
                           : project.experiments.size() < 2 ? "single"
                           : each_fitted_alone              ? "independent"
                                                            : "joint";
        } else if (result.scope != "single" && result.scope != "joint" && result.scope != "independent" &&
                   result.scope != "scan" && result.scope != "series" && result.scope != "unknown") {
            throw IoError("malformed _fit_result.scope '" + result.scope +
                          "' (need single, joint, independent, scan, series or unknown): " + where);
        }
        // A result cell: '.' or a column written before it existed is not recorded.
        const auto cell = [&where](const Loop& loop, const std::vector<std::string>& row,
                                   const std::string& tag) -> std::optional<double> {
            const int column = loop.column(tag);
            if (column < 0 || loop.mark(row, column) == Mark::NotApplicable) {
                return std::nullopt;
            }
            refuse_quoted_mark(row[static_cast<std::size_t>(column)], loop.mark(row, column), tag, where);
            return to_double(row[static_cast<std::size_t>(column)], where);
        };
        if (const auto banks = block.rows_with("_fit_result_bank.experiment_id", where, true)) {
            std::set<const ExperimentBase*> seen;
            std::map<std::string, BraggPdExperiment> gone_banks;  // each read and checked as any other, and left out
            for (const auto& row : banks->rows) {
                const std::string id = loop_cell(*banks, row, "_fit_result_bank.experiment_id", where);
                ExperimentBase* bank = nullptr;
                for (auto& experiment_item : project.experiments) {
                    bank = experiment_item->name == id ? experiment_item.get() : bank;
                }
                if (bank == nullptr) {
                    result.lost_part = true;
                    bank = &gone_banks[id];
                }
                if (!seen.insert(bank).second) {
                    throw IoError(std::string("_fit_result_bank has two rows for experiment '").append(id).append("': ").append(where));
                }
                const std::string points = loop_cell(*banks, row, "_fit_result_bank.n_data_points", where);
                const Mark no_points = banks->mark(row, banks->column("_fit_result_bank.n_data_points"));
                refuse_quoted_mark(points, no_points, "_fit_result_bank.n_data_points", where);
                if (no_points != Mark::NotApplicable) {
                    const double value = to_double(points, where);
                    if (!(value >= 0.0) || value > 2.0e9 || value != std::floor(value)) {
                        throw IoError(std::string("malformed _fit_result_bank.n_data_points '").append(points).append("': ").append(where));
                    }
                    bank->fit_n_data_points = static_cast<int>(value);
                }
                loop_cell(*banks, row, "_fit_result_bank.prof_wr_factor", where);
                bank->fit_prof_wr_factor = cell(*banks, row, "_fit_result_bank.prof_wr_factor");
                bank->fit_chi_square = cell(*banks, row, "_fit_result_bank.chi_square");
                bank->fit_prof_r_factor = cell(*banks, row, "_fit_result_bank.prof_r_factor");
                bank->fit_prof_wr_expected = cell(*banks, row, "_fit_result_bank.prof_wr_expected");
                bank->fit_prof_cr_factor = cell(*banks, row, "_fit_result_bank.prof_cr_factor");
                bank->fit_prof_cwr_factor = cell(*banks, row, "_fit_result_bank.prof_cwr_factor");
                if (const int ended = banks->column("_fit_result_bank.exit_reason"); ended >= 0) {
                    const std::string& reason = row[static_cast<std::size_t>(ended)];
                    bank->fit_exit_reason = banks->mark(row, ended) == Mark::NotApplicable ? std::string() : reason;
                }
                if (const int digest = banks->column("_fit_result_bank.points_digest"); digest >= 0) {
                    const std::string& points_of = row[static_cast<std::size_t>(digest)];
                    if (points_of != "." && points_of != "?") {
                        try {
                            bank->fit_points = parse_background_digest(points_of);
                        } catch (const std::invalid_argument&) {
                            std::string refusal = "malformed _fit_result_bank.points_digest '";
                            refusal.append(points_of).append("' (need 16 lowercase hex digits): ").append(where);
                            throw IoError(refusal);
                        }
                    }
                }
                bank->fit_weight = cell(*banks, row, "_fit_result_bank.dataset_weight");
            }
            // Before the item, a fit of one chosen experiment left numbers for that one alone.
            if (!scoped && !each_fitted_alone && result.of_own_values() && project.experiments.size() > 1) {
                ExperimentBase* only = nullptr;
                int held = 0;
                for (const auto& experiment_item : project.experiments) {
                    if (!experiment_item->fit_n_data_points) continue;
                    only = experiment_item.get();
                    ++held;
                }
                if (held == 1) {
                    result.scope = "single";
                    only->fit_exit_reason = result.exit_reason;
                }
            }
        }
        // Each phase's R_Bragg and R_F, on the link of its experiment and structure.
        if (const auto phases = block.rows_with("_fit_result_phase.experiment_id", where, true)) {
            std::set<const LinkedStructure*> seen;
            std::map<std::pair<std::string, std::string>, LinkedStructure> gone_phases;
            for (const auto& row : phases->rows) {
                const std::string experiment_id =
                    loop_cell(*phases, row, "_fit_result_phase.experiment_id", where);
                const std::string structure_id = loop_cell(*phases, row, "_fit_result_phase.structure_id", where);
                loop_cell(*phases, row, "_fit_result_phase.bragg_r_factor", where);
                const std::string wanted = KeyTraits<Structure>::canonical(structure_id);
                LinkedStructure* phase = nullptr;
                for (auto& experiment_item : project.experiments) {
                    if (experiment_item->name != experiment_id) {
                        continue;
                    }
                    for (const auto& link : experiment_item->linked_structures) {
                        const std::string& linked = link->structure_id.value();
                        const std::string resolved = linked.empty() && !project.structures.empty()
                                                         ? project.structures.front()->name.value()
                                                         : linked;
                        phase = KeyTraits<Structure>::canonical(resolved) == wanted ? link.get() : phase;
                    }
                }
                if (phase == nullptr) {
                    result.lost_part = true;
                    phase = &gone_phases[{experiment_id, wanted}];
                }
                if (!seen.insert(phase).second) {
                    throw IoError(std::string("_fit_result_phase has two rows for ('").append(experiment_id).append("', '")
                                      .append(structure_id).append("'): ").append(where));
                }
                phase->fit_bragg_r_factor = cell(*phases, row, "_fit_result_phase.bragg_r_factor");
                phase->fit_f_r_factor = cell(*phases, row, "_fit_result_phase.f_r_factor");
                phase->fit_magnetic_r_factor = cell(*phases, row, "_fit_result_phase.magnetic_r_factor");
            }
        }
    }
}

// Whether a start value's row `id` can be the parameter `name`'s, which may be gone. The two spell a parameter differently
// (`structure.O.adp_iso`, `wish.Ho2BaCuO5.special_reflection[1].calib_d_to_tof_offset`), but the last two parts of the id
// after its block, the row and the field, are parts of the name too.
static bool is_start_of(const std::string& id, const std::string& name) {
    const auto parts = [](std::string text) {
        std::erase(text, ']');
        std::ranges::replace(text, '[', '.');
        std::vector<std::string> out;
        std::istringstream in(text);
        for (std::string part; std::getline(in, part, '.');) out.push_back(part);
        return out;
    };
    const std::vector<std::string> wanted = parts(id), all = parts(name);
    if (wanted.size() < 2) return false;
    return std::ranges::all_of(wanted.begin() + static_cast<std::ptrdiff_t>(std::max<std::size_t>(1, wanted.size() - 2)), wanted.end(),
                               [&all](const std::string& part) { return std::ranges::find(all, part) != all.end(); });
}

constexpr std::string_view kStructureStart = "structure.";

// The structure whose parameter `name` is (`lbco.cell.length_a`, `lbco.atom_site.La.occupancy`), which may be gone. Empty
// for an experiment's parameter.
static std::string structure_of_parameter(const std::string& name) {
    constexpr std::array<std::string_view, 7> kinds{"cell.length_", "cell.angle_", "atom_site.", "atom_site_aniso.", "atom_site_moment.", "magnetic_form_factor.",
                                                     "iso_"};
    for (std::size_t dot = name.find('.'); dot != std::string::npos; dot = name.find('.', dot + 1))
        if (std::ranges::any_of(kinds, [&](std::string_view kind) { return name.compare(dot + 1, kind.size(), kind) == 0; }) &&
            (name.compare(dot + 1, 4, "iso_") != 0 || name.find("mode.", dot) != std::string::npos))
            return name.substr(0, dot);
    return {};
}

// The structure that start values without a structure's name belong to. A project with one structure writes
// `structure.cell.length_a`, one with several `structure.lbco.cell.length_a`, and a structure file can be added, removed or
// replaced in between.
struct FittedStructure {
    std::string name;   // empty when it is not known
    bool gone = false;  // the fit's record names it, but the project no longer has it
};

// The fit's list and its correlations say which one, by its name. Only where they name none at all is it the one structure
// that has every such row: a value never goes to a structure that the record does not name.
static FittedStructure fitted_structure(const Project& project, const std::map<std::string, Parameter*>& slots,
                                        const std::vector<std::string>& gone, const Loop& rows) {
    std::set<std::string> named;
    const auto note = [&named](const std::string& name) {
        if (std::string structure = structure_of_parameter(name); !structure.empty()) named.insert(std::move(structure));
    };
    std::ranges::for_each(gone, note);
    for (const auto& member : project.fit_result.members) note(member->unique_name.value());
    for (const auto& pair : project.fit_result.correlations) {
        note(pair->parameter_unique_name_i.value());
        note(pair->parameter_unique_name_j.value());
    }
    std::vector<std::string> present;
    for (const auto& structure : project.structures) present.push_back(datablock_key(structure->name.value(), "structure"));
    if (!named.empty()) {
        std::erase_if(present, [&named](const std::string& name) { return !named.contains(name); });
        return {present.size() == 1 ? present.front() : std::string(), present.empty()};
    }
    if (present.size() > 1) {
        const int column = rows.column("_fit_parameter.id");
        std::erase_if(present, [&](const std::string& name) {
            return std::ranges::any_of(rows.rows, [&](const auto& row) {
                const std::string& id = row[static_cast<std::size_t>(column)];
                return id.starts_with(kStructureStart) && !slots.contains(id) &&
                       !slots.contains("structure." + name + id.substr(kStructureStart.size() - 1));
            });
        });
    }
    return {present.size() == 1 ? present.front() : std::string(), false};
}

// The id that start value's row `id` has in the project as it is now. Empty for a row of a structure that is gone, and `id`
// itself where nothing is known of it.
static std::string present_start_id(const std::string& id, const Project& project,
                                    const std::map<std::string, Parameter*>& slots, const FittedStructure& fitted) {
    if (!id.starts_with(kStructureStart)) return id;
    const std::string rest = id.substr(kStructureStart.size());
    if (project.structures.size() > 1) {
        if (slots.contains(id)) return id;
        if (fitted.gone) return {};
        const std::string present = "structure." + fitted.name + "." + rest;
        return !fitted.name.empty() && slots.contains(present) ? present : id;
    }
    if (!project.structures.empty()) {
        const std::string key = datablock_key(project.structures.front()->name.value(), "structure") + ".";
        if (const std::string present = "structure." + rest.substr(rest.starts_with(key) ? key.size() : 0);
            present != id && slots.contains(present))
            return present;
    }
    return fitted.gone ? std::string() : id;
}

// What the fit's record names and the project no longer has: parameters by their full names, experiments, structures, and every
// phase as `hrpt.lbco`, whose structure can be there without it.
static std::vector<std::string> gone_from_record(const Block& block, const std::string& where, Project& project,
                                                 std::vector<std::string> gone) {
    std::set<std::string> present;
    for (const NamedSlot& slot : named_slots(project)) present.insert(slot.unique_name);
    for (const auto& pair : project.fit_result.correlations)
        for (const std::string& name : {pair->parameter_unique_name_i.value(), pair->parameter_unique_name_j.value()})
            if (!present.contains(name)) gone.push_back(name);
    if (const auto banks = block.rows_with("_fit_result_bank.experiment_id", where, true))
        for (const auto& row : banks->rows)
            if (std::string id = loop_cell(*banks, row, "_fit_result_bank.experiment_id", where); !holds_experiment(project, id))
                gone.push_back(std::move(id));
    if (const auto phases = block.rows_with("_fit_result_phase.experiment_id", where, true)) {
        for (const auto& row : phases->rows) {
            const std::string id = loop_cell(*phases, row, "_fit_result_phase.structure_id", where);
            const bool held = std::ranges::any_of(project.structures, [&id](const auto& structure) {
                return KeyTraits<Structure>::canonical(structure->name.value()) == KeyTraits<Structure>::canonical(id);
            });
            if (!held) gone.push_back(id);
            gone.push_back(loop_cell(*phases, row, "_fit_result_phase.experiment_id", where) + "." + id);
        }
    }
    return gone;
}

// Whether the fit's record tells that what start value's row `id` belongs to is gone. Its owner is a leading part of the id:
// a structure (`structure.si`), an atom (`structure.O`, `structure.si.O`), an experiment (`hrpt`), a phase (`hrpt.si`). The
// owner is gone when it has no parameter left and the record names it.
static bool start_owner_is_gone(const std::string& id, const std::map<std::string, Parameter*>& slots,
                                const std::vector<std::string>& gone) {
    const auto has_part = [](const std::string& name, const std::string& part) {
        for (std::size_t at = name.find(part); at != std::string::npos; at = name.find(part, at + 1)) {
            const std::size_t end = at + part.size();
            if ((at == 0 || name[at - 1] == '.' || name[at - 1] == '[') && (end == name.size() || name[end] == '.' || name[end] == ']'))
                return true;
        }
        return false;
    };
    const bool of_structure = id.starts_with(kStructureStart);
    const std::string experiment = id.substr(0, id.find('.'));
    std::size_t from = of_structure ? kStructureStart.size() : 0;
    for (std::size_t dot = id.find('.', from); dot != std::string::npos; dot = id.find('.', from)) {
        const std::string owner = id.substr(0, dot + 1);
        const auto next = slots.lower_bound(owner);
        if (next == slots.end() || !next->first.starts_with(owner)) {
            const std::string part = id.substr(from, dot - from);
            if (std::ranges::any_of(gone, [&](const std::string& name) {
                    return has_part(name, part) && (of_structure || name == experiment || name.starts_with(experiment + "."));
                }))
                return true;
            break;
        }
        from = dot + 1;
    }
    return false;
}

// Whether start value's row `id` can be one of a part that is gone although the fit's record does not name it. The record
// names only what was fitted, so a row with an item of edi's can be one: its owner is not there (an atom whose B was tied),
// or is there without the item (one whose displacement became anisotropic). A misspelt name of a point or an atom looks the
// same, so such a row is named when it is left out. Anything else is a typing error.
static bool start_owner_can_be_gone(const std::string& id) {
    const bool of_structure = id.starts_with(kStructureStart);
    const std::string experiment = id.substr(0, id.find('.'));
    constexpr std::array structure_kinds{"cell", "atom_site", "atom_site_aniso", "atom_site_moment", "magnetic_form_factor"};
    constexpr std::array experiment_kinds{"peak_profile", "instrument_profile", "instrument", "absorption", "extinction",
                                          "surface_roughness", "linked_structure", "preferred_orientation", "microstructure",
                                          "microstructure_shape"};
    const auto is_item = [&](const char* kind) {
        return detail::is_numeric_dictionary_name(std::string("_") + kind + id.substr(id.rfind('.')));
    };
    // The id of a background point may hold a dot.
    const std::string points = experiment + ".background.";
    if (!of_structure && id.starts_with(points) && id.size() > points.size()) return true;
    // `<experiment>.<structure>.<coefficients>.<label>` and `structure.iso_<kind>mode.<n>.value`
    // name a row before or after the item.
    const std::size_t last = id.rfind('.');
    const std::size_t before = last == 0 || last == std::string::npos ? std::string::npos : id.rfind('.', last - 1);
    if (before != std::string::npos && last + 1 < id.size()) {
        const std::string table = id.substr(before + 1, last - before - 1);
        if (!of_structure && (table == detail::size_coefficient_category() || table == detail::strain_coefficient_category()))
            return true;
        const std::size_t start = before == 0 ? std::string::npos : id.rfind('.', before - 1);
        if (of_structure && start != std::string::npos && id.compare(start + 1, 4, "iso_") == 0 &&
            detail::is_numeric_dictionary_name("_" + id.substr(start + 1, before - start - 1) + id.substr(last)))
            return true;
    }
    return of_structure ? std::ranges::any_of(structure_kinds, is_item) : std::ranges::any_of(experiment_kinds, is_item);
}

// The last fit's correlations and the values its parameters started from, in the analysis file `where`. Gives the start
// values' rows left out without the record telling that their part is gone. `edited` is the file whose text is applied,
// empty for a project that is opened.
static std::vector<std::string> read_fit_parameter_state(const Block& block, const std::string& where, Project& project,
                                                         const std::map<std::string, std::string>& legacy_names,
                                                         const std::map<std::string, std::string>& legacy_ids,
                                                         const std::map<std::string, int>& experiment_versions, const std::string& edited) {
    // The fit's parameter correlations (diffraction-lib's `_fit_parameter_correlation`), crysta's read mirrored:
    // read whether or not a result is held, as a scan keeps each file's pairs with none. `file_path` is optional;
    // a coefficient outside [-1, 1] fails closed.
    if (const auto correlations = block.rows_with("_fit_parameter_correlation.id", where, true)) {
        const bool per_file = correlations->column("_fit_parameter_correlation.file_path") >= 0;
        std::vector<ItemVec<FitParameterCorrelation>::Ptr> rows;
        rows.reserve(correlations->rows.size());
        for (const auto& row : correlations->rows) {
            auto pair = std::make_shared<FitParameterCorrelation>();
            pair->id = loop_cell(*correlations, row, "_fit_parameter_correlation.id", where);
            pair->source_kind = loop_cell(*correlations, row, "_fit_parameter_correlation.source_kind", where);
            pair->parameter_unique_name_i = detail::current_parameter_reference(
                legacy_names, experiment_versions, loop_cell(*correlations, row, "_fit_parameter_correlation.parameter_unique_name_i", where));
            pair->parameter_unique_name_j = detail::current_parameter_reference(
                legacy_names, experiment_versions, loop_cell(*correlations, row, "_fit_parameter_correlation.parameter_unique_name_j", where));
            refuse_older_correlation_name(pair->parameter_unique_name_i.value());
            refuse_older_correlation_name(pair->parameter_unique_name_j.value());
            const std::string text = loop_cell(*correlations, row, "_fit_parameter_correlation.correlation", where);
            const double value = to_double(text, where);
            if (std::isnan(value) || value < -1.0 || value > 1.0) {
                throw IoError(std::string("_fit_parameter_correlation row '").append(pair->id.value()).append("' has correlation '")
                                  .append(text).append("' outside [-1, 1]: ").append(where));
            }
            pair->correlation = value;
            if (per_file) {
                pair->file_path = loop_cell(*correlations, row, "_fit_parameter_correlation.file_path", where);
            }
            rows.push_back(std::move(pair));
        }
        project.fit_result.correlations.assign(std::move(rows));
    }
    const std::vector<std::string> gone = read_fitted_parameters(block, project, legacy_names, experiment_versions, where);
    std::vector<std::string> unexplained;
    const auto refuse_start = [&where](const std::string& id) {
        throw IoError(detail::joined({"analysis.edi: _fit_parameter row '", id, "' names no parameter: ", where,
                                      ". The row only serves Undo of the last fit: correct its id or delete it"}));
    };
    // Read the persisted pre-fit snapshot back onto the model. Each row's id resolves
    // through the SAME slot walk the writer emits from, so the two cannot drift; a duplicate
    // id is refused, one of a parameter that is gone is left out: there is nothing to put its
    // earlier value back into. `.` = disengaged uncertainty.
    std::map<std::string, bool> had_none;  // whether the row it names has been read
    if (const Loop* states = block.loop_with("_fit_start_state.id")) {
        for (const auto& row : states->rows) {
            const std::string id = detail::current_parameter_reference(
                legacy_ids, experiment_versions,
                loop_cell(*states, row, "_fit_start_state.id", where));
            if (loop_cell(*states, row, "_fit_start_state.uncertainty", where) != "none" ||
                !had_none.emplace(id, false).second) {
                throw IoError(detail::joined({"analysis.edi: _fit_start_state row '", id,
                                              "' is given twice or is not `none`: ", where}));
            }
        }
    }
    const auto fit_rows = block.rows_with("_fit_parameter.id", where, true);
    if (fit_rows != nullptr) {
        // ADR-0016: the composed ids pass the one predicate, so a collision refuses by name
        // here rather than resolving first-wins.
        std::map<std::string, Parameter*> slot_map;
        std::vector<std::string> composed;
        for (const auto& [slot_id, parameter] : fit_state_slots(project)) {
            slot_map.emplace(slot_id, parameter);
            composed.push_back(slot_id);
        }
        try {
            require_unique_ids(composed, "fit-state row", "fit-state composition");
        } catch (const std::invalid_argument& error) {
            throw IoError(std::string(error.what()) + ": " + where);
        }
        // Review-9 (the start_tied mirror): the optional _fit_parameter.start_tied column
        // carries a tied basic's free-companion priors. Its per-row tokens are collected
        // here and resolved by the adapter (the constraint knowledge is crysta's, ADR-0003);
        // a file without the column seeds companions from their own coordinate su — under
        // the keep-prior rule that IS the prior.
        const bool has_tied = fit_rows->column("_fit_parameter.start_tied") >= 0;
        std::vector<TiedStartRow> tied_rows;
        const auto changes = older_unit_changes(block, project);
        std::map<std::string, Parameter> gone_starts;  // each read and checked as any other, and left out
        const FittedStructure fitted = fitted_structure(project, slot_map, gone, *fit_rows);
        const std::vector<std::string> gone_names = gone_from_record(block, where, project, gone);
        const bool own_text = edited == "analysis/analysis.edi";
        for (const auto& row : fit_rows->rows) {
            // An older file's position name is refused, never guessed.
            const std::string id = detail::current_parameter_reference(
                legacy_ids, experiment_versions,
                loop_cell(*fit_rows, row, "_fit_parameter.id", where));
            const std::string present = present_start_id(id, project, slot_map, fitted);
            const auto found = slot_map.find(present);
            const bool is_gone = found == slot_map.end();
            // The names of an experiment that is gone cannot be told from older ones.
            const std::string experiment = id.substr(0, id.find('.'));
            const bool experiment_gone = is_gone && !holds_experiment(project, experiment) && start_owner_is_gone(id, slot_map, gone_names);
            if (!experiment_gone) refuse_older_parameter_name(project, id);
            // One of what is gone, or that the text applied to another file took away; any other is a typing error. The text
            // of this file shows no row of what was gone before, so there a row the record does not explain was typed.
            if (is_gone && !present.empty() && (edited.empty() || own_text) && (!gone.empty() || !project.fit_result.members.empty()) &&
                std::ranges::none_of(gone, [&id](const std::string& name) { return is_start_of(id, name); }) &&
                !start_owner_is_gone(id, slot_map, gone_names)) {
                if (own_text || !start_owner_can_be_gone(id))
                    refuse_start(id);
                unexplained.push_back(id);
            }
            Parameter* const slot = is_gone ? &gone_starts[id] : found->second;
            if (slot->start_value.has_value()) {
                throw IoError(detail::joined({"analysis.edi: _fit_parameter declares '", id, "' more than once: ", where}));
            }
            const double start = to_double(
                loop_cell(*fit_rows, row, "_fit_parameter.start_value",
                          where),
                where);
            slot->start_value = start;
            const std::string su = loop_cell(*fit_rows, row,
                                              "_fit_parameter.start_uncertainty",
                                              where);
            const auto stated = had_none.find(id);
            const bool none = stated != had_none.end();
            if (none) stated->second = true;
            const Mark no_su = fit_rows->mark(row, fit_rows->column("_fit_parameter.start_uncertainty"));
            slot->start_uncertainty = start_state(su, no_su, none, where);
            if (const auto change = changes.find(slot); change != changes.end()) {
                slot->start_value = change->second(start);
                slot->start_uncertainty = in_present_unit(slot->start_uncertainty, change->second);
            }
            const std::optional<std::string> tied =
                has_tied ? std::optional<std::string>(loop_cell(*fit_rows, row, "_fit_parameter.start_tied", where))
                         : std::nullopt;
            if (!is_gone) tied_rows.emplace_back(slot, none, tied);
        }
        project.fit_result.lost_part = project.fit_result.lost_part || !gone_starts.empty();
        seed_positional_start_companions(project, tied_rows, where);
    }
    for (const auto& [id, read] : had_none)
        if (!read) {
            // With one start value left out, its name was misspelt. Of several it is not known which.
            if (unexplained.size() == 1) refuse_start(unexplained.front());
            throw IoError(detail::joined({"analysis.edi: _fit_start_state row '", id, "' names no _fit_parameter row: ", where}));
        }
    if (project.fit_result.lost_part) return unexplained;
    std::set<std::string> present;
    for (const NamedSlot& slot : named_slots(project)) present.insert(slot.unique_name);
    project.fit_result.lost_part = !gone.empty() || std::ranges::any_of(project.fit_result.correlations, [&present](const auto& pair) {
        return !present.contains(pair->parameter_unique_name_i.value()) || !present.contains(pair->parameter_unique_name_j.value());
    });
    return unexplained;
}

// analysis/analysis.edi: the fit's settings, the relations and the last fit's result, onto a project whose structures
// and experiments are read.
static void read_analysis_file(Project& project, const fs::path& analysis_file, bool assistant_result,
                               const PreparedTextEdit* edit,
                               const std::map<std::string, std::string>& legacy_names,
                               const std::map<std::string, std::string>& legacy_ids,
                               const std::map<std::string, int>& experiment_versions,
                               std::vector<RewrittenConstraint>& rewritten, const WarningSink& warn) {
    const ReadingScope reading(analysis_file.string());  // its reading and every check of its values
    const Block block = parse_block(read_file(analysis_file.string()), analysis_file.string(), false);
    if (const std::string* version = block.find("_edi.schema_version")) refuse_newer_schema(*version, analysis_file.string());
    const std::string* mode = block.find("_fitting_mode.type");
    if (assistant_result && (block.find("_sequential_fit.data_dir") || (mode && *mode == "sequential"))) {
        throw IoError("assistant result external scan declarations are unsupported");
    }
    if (mode != nullptr) {
        // Review-1 F4: the closed set is enforced at LOAD on this side too. Without it a
        // lookalike survived loading and then performed one plausible template fit through
        // the single-bank path, writing no scan CSV — a wrong answer that looked right.
        // A project saved while the scan's Joint fit was spelled `parametric` reads as Joint; no release wrote it.
        const std::string read = *mode == "parametric" ? std::string("joint") : *mode;
        if (!is_declared_fitting_mode(read)) {
            throw IoError("_fitting_mode.type is '" + *mode + "', expected " +
                          declared_fitting_modes() + ": " + analysis_file.string());
        }
        project.fitting_mode = read;
    }
    // ADR-0036 §7: the correlation chart's threshold and the pattern chart's x axis, each checked by crysta's rules.
    try {
        if (const std::string* threshold = block.find("_correlation_chart.threshold")) {
            project.correlation_threshold = detail::read_correlation_threshold(*threshold);
        }
        if (const std::string* axis = block.find("_pattern_chart.x_axis")) {
            project.pattern_x_axis = detail::read_pattern_x_axis(*axis);
        }
        if (const std::string* bars = block.find("_evolution_chart.error_bars")) {
            project.evolution_error_bars = detail::read_evolution_error_bars(*bars);
        }
        if (const std::string* range = block.find("_evolution_chart.range")) {
            project.evolution_range = detail::read_evolution_range(*range);
        }
        // A single-crystal fit's cutoff (edi ADR-0050).
        if (const std::string* cutoff = block.find("_refine_ls.threshold_sigma")) {
            project.refine_ls_threshold_sigma = detail::read_threshold_sigma(*cutoff, "_refine_ls.threshold_sigma");
        }
    } catch (const std::invalid_argument& error) {
        throw IoError(std::string(error.what()) + ": " + analysis_file.string());
    }
    read_minimizer_settings(block, analysis_file.string(), project, warn);
    read_scan_declaration(block, analysis_file.string(), project, legacy_names, experiment_versions);
    read_relation_rows(block, analysis_file.string(), project, legacy_names, experiment_versions);
    rewritten = convert_older_constraints(block, analysis_file.string(), project);
    // edi ADR-0081: independent without a scan fits each experiment alone; sequential needs one.
    if (project.fitting_mode == "sequential" &&
        !project.sequential_fit.declared()) {
        throw IoError("_fitting_mode.type is '" + project.fitting_mode +
                      "' but no _sequential_fit.data_dir is declared - a scan fit needs the "
                      "scan directory: " +
                      analysis_file.string());
    }
    const auto weights = block.rows_with("_joint_fit.experiment_id", analysis_file.string());
    if (weights != nullptr) {
        for (const auto& row : weights->rows) {
            const std::string id =
                loop_cell(*weights, row, "_joint_fit.experiment_id", analysis_file.string());
            const double weight =
                to_double(loop_cell(*weights, row, "_joint_fit.weight", analysis_file.string()),
                          analysis_file.string());
            for (auto& experiment_item : project.experiments) {
                ExperimentBase& experiment = *experiment_item;
                if (experiment.name == id) {
                    experiment.dataset_weight = weight;
                }
            }
        }
    }
    read_fit_result(block, analysis_file.string(), project);
    const std::vector<std::string> unexplained =
        read_fit_parameter_state(block, analysis_file.string(), project, legacy_names, legacy_ids, experiment_versions,
                                 edit != nullptr ? edit->relative : std::string());
    // Said on opening a project. A text edit says what any edit says, and no more.
    if (project.fit_result.lost_part && edit == nullptr) {
        std::string rows;
        for (const std::string& id : unexplained) rows += (rows.empty() ? "'" : ", '") + id + "'";
        if (!rows.empty())
            rows = ". Left out of _fit_parameter in analysis.edi, as the project has no such parameter: " + rows +
                   ". If a name is misspelt, correct it before you save";
        warn("The last fit's results name what the project no longer has. That was left out, and the results are outdated: "
             "fit again to renew them" + rows);
    }
}

// A project may hold experiments with measured data and experiments with a calculation grid side by
// side: a calculation covers every experiment, a fit only those with data.
// `source` names the file being read, for the caller's `warn`. The terms, versions and files of the experiments go to
// the last three arguments.
static void read_experiment_files(Project& project, const std::string& directory, const fs::path& root,
                                  const std::vector<std::string>& experiment_files, ProjectLoadPolicy policy,
                                  bool assistant_result, std::string& source, const WarningSink& warn,
                                  detail::LegacyWidthTerms& legacy_isotropic,
                                  std::map<std::string, int>& experiment_versions,
                                  std::map<std::string, std::string>& experiment_source, const Structure* edited) {
    const bool whole = policy == ProjectLoadPolicy::Complete;
    // `crysta` is the one calculator. Any other `_calculator.type` warns naming it, once per distinct
    // value, exactly as the minimizer below does, and the calculation runs with crysta. The category is
    // not modelled, so the value is not kept.
    std::set<std::string> warned_calculators;
    // crysta's rule, as for structures.
    for (const std::string& path : experiment_files) {
        const fs::path file(path);
        source = fs::path(path).lexically_relative(root).generic_string();
        // ADR-0134: an experiment file holds its datasets' blocks, including individual detector banks.
        const std::vector<std::string> texts =
            reading_file(file.string(), [&] { return dataset_texts(read_file(file.string()), file.string()); });
        for (const std::string& dataset_text : texts) {
            const Block experiment_block = reading_file(file.string(), [&] {
                return edi_text_block(dataset_text, file.string(), true, warn);
            });
            if (const std::string* calculator = experiment_block.find("_calculator.type")) {
                if (*calculator != "crysta" && warned_calculators.insert(*calculator).second) {
                    warn("unsupported _calculator.type \"" + *calculator + "\" - using crysta");
                }
            }
            std::vector<std::string> listed_terms;
            BraggPdExperiment experiment = reading_file(file.string(), [&] {
                const ListedTermMessages collect(listed_terms);
                return experiment_from_block(experiment_block, file.string(), assistant_result);
            });
            for (const std::string& message : listed_terms) warn(message);
            // Each block's own version says which older names it may hold (ADR-0129).
            const int version = detail::experiment_schema_version(
                experiment_block.require("_edi.schema_version", file.string()));
            experiment_versions.emplace(datablock_key(experiment.name.value(), "experiment"), version);
            if (experiment.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT &&
                std::any_of(kLegacyIsotropicTags.begin(), kLegacyIsotropicTags.end(),
                            [&](const char* tag) { return experiment_block.find(tag) != nullptr; })) {
                legacy_isotropic[experiment.name.value()] = detail::legacy_isotropic_terms(version);
            }
            if (auto moved = moved_tch_terms(experiment_block, experiment, file.string()); !moved.empty()) {
                legacy_isotropic[experiment.name.value()] = std::move(moved);
            }
            // Older files carry FullProf's second absorption coefficient, which has no effect on the
            // Hewat cylinder and is no longer kept. A nonzero value is said once; it is not saved again.
            if (const std::string* abscor2 = experiment_block.find("_absorption.abscor2")) {
                double value = 0.0;
                static_cast<void>(detail::read_number(abscor2->substr(0, abscor2->find('(')), value));
                if (value != 0.0) {
                    warn("experiment '" + experiment.name + "': _absorption.abscor2 has no effect and is ignored");
                }
            }
            // A time-of-flight single crystal has no instrument category: its calculation reads none. Items a file
            // carries for one are read past, and said so (the owner, 2026-10-23).
            if (experiment.reflections.has_value() &&
                experiment.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT) {
                std::vector<std::string> ignored;
                for (const auto& item : experiment_block.items) {
                    // The instrument's name and facility describe it, and are kept.
                    if (item.first.starts_with("_instrument.") && item.first != "_instrument.name" &&
                        item.first != "_instrument.facility") {
                        ignored.push_back(item.first);
                    }
                }
                if (!ignored.empty()) {
                    std::string list;
                    for (const std::string& tag : ignored) {
                        list += (list.empty() ? "" : ", ") + tag;
                    }
                    warn("experiment '" + experiment.name + "': a time-of-flight single crystal has no instrument; " +
                         list + " ignored");
                }
            }
            // The file's own contents declare its category — a `_data` loop means measured data
            // (its postconditions were proven during parsing), a `_data_range` grid means a
            // generated axis. Declaring neither is a load-time error naming the offending file
            // (declaring both already refused inside the parser). A linked data file is read here; a missing one leaves
            // the experiment without data and the project still opens.
            if (!experiment.data_path.empty()) {
                std::string linked = linked_data_file(directory, experiment.data_path);
                // An outside file an archive recorded is read as its checked copy, and only while it is the recorded
                // one (ADR-0069).
                if (!experiment.data_digest.empty() && experiment.collection_id.empty() && experiment.data_url.empty() &&
                    experiment.data_member.empty()) {
                    try {
                        linked = checked_linked_file(linked, experiment.data_digest);
                    } catch (const std::exception& refusal) {
                        warn("experiment '" + experiment.name + "': its data was not read: " + refusal.what());
                        linked.clear();
                    }
                }
                std::string refusal;
                if (std::filesystem::is_regular_file(linked)) refusal = linked_data_refusal(experiment, linked);
                if (!refusal.empty()) {
                    // Opened without its data rather than with wrong ones.
                    warn("experiment '" + experiment.name + "': its data was not read: " + refusal);
                } else if (std::filesystem::is_regular_file(linked)) {
                    // The declared experiment, its instrument and facility included, with the file's data.
                    std::string uncertainties;
                    read_linked_file(experiment, linked, file.string(), &uncertainties);
                    if (!uncertainties.empty()) {
                        warn(detail::joined({"experiment '", experiment.name.value(), "': ", linked, ": ", uncertainties}));
                    }
                }
            }
            if (!experiment.data.has_value() && !experiment.reflections.has_value() && experiment.data_path.empty() &&
                experiment.collection_id.empty() && experiment.data_url.empty() && whole) {
                throw IoError("project " + directory + ": experiment '" + experiment.name +
                              "' (" + file.string() +
                              ") declares neither an embedded _data loop nor a _data_range grid - a "
                              "project must say what it computes over");
            }
            // Ordinary incomplete GUI projects keep reference integrity. Only the
            // prior save-value adoption role omits this separate check (ADR-0052).
            if (policy!=ProjectLoadPolicy::SavedValues) {
                require_held_links(project, experiment, "project " + directory + ": ", file.string());
                require_structure_axes(project, experiment, file.string());
                settle_extracted_intensities(project, experiment, "project " + directory + ": ", warn, edited);
            }
            experiment_source[datablock_key(experiment.name, "experiment")] = source;
            std::string shared_dataset = shared_dataset_id(experiment_block, file.string());
            if (texts.size() > 1 || !shared_dataset.empty()) {
                ExperimentDataset member;
                member.dataset_id = experiment.name.value();
                member.experiment_id = file.stem().string();
                member.shared_dataset = std::move(shared_dataset);
                project.experiment_datasets.push_back(member);
            }
            project.experiments.push_back(std::move(experiment));
        }
    }
    // A one-block file whose block is named as a file of several blocks would merge with it (ADR-0134).
    require_distinct_experiment_files(project);
    source.clear();
}

// Every structure file is a structure (phase), in file order; two declaring one name refuse.
// Each is read as crysta reads one, so a CIF written in one is refused.
static void read_structure_files(Project& project, const fs::path& root,
                                 const std::vector<std::string>& structure_files, const PreparedTextEdit* prepared,
                                 std::string& source, const WarningSink& warn,
                                 std::map<std::string, std::string>& structure_source) {
    for (const std::string& path : structure_files) {
        const fs::path file(path);
        source = fs::path(path).lexically_relative(root).generic_string();
        const Structure* edited = prepared && prepared->relative == source ? prepared->edited : nullptr;
        const Structure* untouched = nullptr;
        if (prepared && !edited) {
            const auto& live = prepared->live.structures;
            const auto match = std::ranges::find_if(live, [&source](const auto& item) {
                return !item->mode_amplitudes.empty() &&
                       fs::path(entity_path("", "structure", item->name.value())).generic_string() == source;
            });
            if (match != live.end()) untouched = match->get();
        }
        const Structure* input = edited ? edited : untouched;
        Structure structure = input ? *input : load_structure_as_named(file.string(), warn);
        if (untouched) {
            // Text edits keep the live basis and coefficients. The analysis file supplies the starts below.
            for (auto* parameter : structure.parameters()) {
                if (parameter->start_value.get()) parameter->start_value = std::nullopt;
                if (!parameter->start_uncertainty.get().is_none()) parameter->start_uncertainty = Uncertainty::none();
            }
        }
        structure_source[datablock_key(structure.name, "structure")] = source;
        if (std::any_of(project.structures.begin(), project.structures.end(),
                        [&](const std::shared_ptr<Structure>& held) {
                            return datablock_key(held->name, "structure") ==
                                   datablock_key(structure.name, "structure");
                        })) {
            throw IoError("two structure files declare the datablock '" +
                          datablock_key(structure.name, "structure") + "' (" + file.string() +
                          "): a project's structures need distinct names");
        }
        project.structures.push_back(structure);
    }
}

// ADR-0036 §7: reports/report.edi, the report's settings and its saved-report rows, each checked by crysta's rules:
// a value an item does not take, an item the category does not have and a row without a known format are refused,
// naming them.
static void read_report_settings(Project& project, const fs::path& root, bool assistant_result, std::string& source) {
    const fs::path report_settings = root / "reports" / "report.edi";
    if (fs::is_regular_file(report_settings)) {
        source = "reports/report.edi";
        const std::string where = report_settings.string();
        const ReadingScope reading(where);  // its reading and every check of its values
        const Block block = parse_block(read_file(where), where, false);
        try {
            for (const auto& [tag, value] : block.items) {
                if (tag.rfind("_report.", 0) == 0) {
                    detail::read_report_item(std::string_view(tag).substr(std::string_view("_report.").size()), value,
                                             project);
                }
            }
            if (const auto files = block.rows_with("_report_file.name", where, true)) {
                if (assistant_result && !files->rows.empty()) throw IoError("assistant result external report files are unsupported");
                for (const auto& row : files->rows) {
                    ReportFile file;
                    file.name = loop_cell(*files, row, "_report_file.name", where);
                    file.format = detail::read_report_file_format(loop_cell(*files, row, "_report_file.format", where));
                    file.saved = loop_cell(*files, row, "_report_file.saved", where);
                    file.project_last_modified = loop_cell(*files, row, "_report_file.project_last_modified", where);
                    file.digest = loop_cell(*files, row, "_report_file.digest", where);
                    project.report_files.push_back(file);
                }
            }
        } catch (const std::invalid_argument& error) {
            throw IoError(std::string(error.what()) + ": " + where);
        }
    }
}

// Each value outside its admissible range — a fit may leave one there — is loaded and named in one
// warning; the app marks it red. Its source is the file of the datablock that holds it.
static void warn_values_outside_range(Project& project, const std::map<std::string, std::string>& structure_source,
                                      const std::map<std::string, std::string>& experiment_source,
                                      std::string& source, const WarningSink& warn) {
    for (const ParameterEntry& entry : parameter_entries(project)) {
        const ParameterSpec* spec = entry.parameter != nullptr ? entry.parameter->spec : nullptr;
        if (spec == nullptr) {
            continue;
        }
        const auto& sources = entry.block_kind == "structure" ? structure_source : experiment_source;
        const auto held = sources.find(datablock_key(entry.block_name, entry.block_kind));
        source = held != sources.end() ? held->second : std::string();
        const double value = entry.parameter->value;
        if (value < spec->range.min || value > spec->range.max) {
            std::ostringstream message;
            message.imbue(std::locale::classic());
            message << edi_name_of(entry) << " = " << value << " is outside its admissible range [" << spec->range.min
                    << ", " << spec->range.max << "]; loaded as saved (a fit may leave a value there)";
            warn(message.str());
        }
        // A roughness coefficient has no enforced range, only the one its model is meant for.
        if (entry.category != "surface_roughness") continue;
        if (const auto usual = surface_roughness_range(entry.name);
            usual && outside_surface_roughness_range(entry.name, value)) {
            std::ostringstream message;
            message.imbue(std::locale::classic());
            message << edi_name_of(entry) << " = " << value << " is outside the range [" << usual->first << ", "
                    << usual->second << "] in which the model describes a rough surface; loaded as saved";
            warn(message.str());
        }
    }
}

// A structure whose magnetic operators form no table setting takes no Wyckoff letter; each one a
// file supplies is said, as crysta says it (edi ADR-0078).
static void warn_letters_not_taken(const Project& project, const std::map<std::string, std::string>& structure_source,
                                   std::string& source, const WarningSink& warn) {
    for (const auto& structure : project.structures) {
        // A type IV structure's letters are crysta's, which warns only on a differing one.
        if (letter_source(*structure) != LetterSource::None) {
            continue;
        }
        const auto held = structure_source.find(datablock_key(structure->name, "structure"));
        source = held != structure_source.end() ? held->second : std::string();
        for (const auto& site : structure->atom_sites) {
            const std::string& letter = site->wyckoff_letter.value();
            if (!letter.empty() && letter != "." && letter != "?") {
                warn("crysta.domain.wyckoff_letter_not_taken: site '" + site->id.value() + "': Wyckoff letter '" +
                     letter + "' is not taken: the structure's symmetry comes from its magnetic operators, which "
                     "form no table setting");
            }
        }
    }
}

namespace {

// Whether edi reads the item `tag`, or wrote it in an earlier version as a result that a save works out again.
bool reads_item(const std::string& tag) {
    // Read or written by edi under names the dictionary does not list, as are an older file's peak items and a magnetic
    // file's mode tables.
    static const std::set<std::string> own{
        "_edi.dataset_id", "_joint_fit.experiment_id", "_minimizer.stop_rule", "_fit_result_bank.experiment_id",
        "_fit_result_phase.experiment_id", "_fit_result_phase.structure_id",
        // The agreement of a single-crystal fit, as 26.21 wrote it.
        "_refln.include_status", "_reflns.number_total", "_reflns.number_gt", "_refine_ls.number_reflns",
        "_refine_ls.r_factor_gt", "_refine_ls.wr_factor_gt", "_refine_ls.wr_factor_all", "_refine_ls.wr_factor_ref"};
    const std::string name = ascii_lower(detail::current_edi_name(tag, true));
    const std::string category = name.substr(0, name.find('.'));
    return own.contains(name) || known_covered_tags().contains(tag) || detail::is_dictionary_name(tag) ||
           category == "_peak" || category.starts_with("_iso_") || (category.starts_with("_edi") && category != "_edi");
}

// What the next save leaves out of a file it writes new from the project: comments, and items edi does not read, each
// with its line, unless their value is missing. Empty when there is nothing.
std::string left_out_by_a_save(const std::string& text, const std::string& where) {
    // The next `#` from `at` on. The CIF 2.0 heading is edi's own line, no comment, and 26.20 wrote one before each
    // dataset of a file.
    const auto next_mark = [&text](std::size_t at) {
        while ((at = text.find('#', at)) != std::string::npos && text.compare(at, kCif2Heading.size(), kCif2Heading) == 0) {
            const std::size_t rest = text.find_first_not_of(" \t", at + kCif2Heading.size());
            if (rest != std::string::npos && text[rest] != '\n' && text[rest] != '\r') break;
            at = rest;
        }
        return at;
    };
    // Measured data can be long, so the whole text is taken apart only where a word gives a reason to.
    std::size_t mark = next_mark(0);
    bool look = mark != std::string::npos;
    for (std::size_t at = text.find('_'); !look && at != std::string::npos; at = text.find('_', at + 1)) {
        if (at > 0 && std::string_view(" \t\r\n").find(text[at - 1]) == std::string_view::npos) continue;
        look = !reads_item(text.substr(at, text.find_first_of(" \t\r\n", at) - at));
    }
    if (!look) return {};
    std::size_t comments = 0;
    std::size_t from = 0;
    std::vector<std::string> tags;
    std::set<std::string> named;
    std::vector<std::string> unread;
    const auto line_at = [&text](std::size_t offset) {
        std::size_t line = 1;
        for (std::size_t at = 0; at < offset; ++at)
            if (text[at] == '\n' || (text[at] == '\r' && text[at + 1] != '\n')) ++line;
        return line;
    };
    // Between two tokens there is only white space and comments. `mark` is kept from token to token: searching from
    // each of them would read a long file once for every number in it.
    const auto count_comments = [&](std::size_t to) {
        if (mark < from) mark = next_mark(from);
        for (; mark < to; mark = next_mark(text.find_first_of("\r\n", mark))) ++comments;
    };
    const std::vector<Token> tokens = tokenize(text, where);
    for (std::size_t at = 0; at < tokens.size(); ++at) {
        const Token& token = tokens[at];
        count_comments(token.offset);
        from = token.end;
        if (!is_tag(token)) continue;
        tags.push_back(token.text);
        const Token* value = at + 1 < tokens.size() ? &tokens[at + 1] : nullptr;
        const bool missing = value != nullptr && !value->quoted && (value->text == "?" || value->text == ".");
        // An experiment file can give the same item once for each of its datasets.
        if (!missing && !reads_item(token.text) && named.insert(token.text).second) {
            unread.push_back(token.text + " in line " + std::to_string(line_at(token.offset)));
        }
    }
    count_comments(text.size());
    if (detail::is_cif_names(tags)) return {};  // a CIF's conversion says itself what it does not take over
    std::string found;
    if (comments > 0) found = comments == 1 ? "a comment" : std::to_string(comments) + " comments";
    if (!unread.empty()) {
        // A setting before the results of another program's fit, as only the first few are named.
        std::ranges::stable_partition(unread, [](const std::string& item) { return !item.starts_with("_fit_result"); });
        found += (found.empty() ? "" : " and ") + std::string("items edi does not read (") + named_files(unread) + ")";
    }
    return found;
}

}  // namespace

// `opened`: what the user opened when it is not `given`; empty when that is a copy of the program's own.
static Project load_project_folder(const std::string& given, const WarningSink& on_warning,
                                   ProjectLoadPolicy policy=ProjectLoadPolicy::Complete, bool assistant_result=false,
                                   const std::string& data_root = {}, const PreparedTextEdit* prepared = nullptr,
                                   const std::optional<std::string>& opened = std::nullopt) {
    const bool whole=policy==ProjectLoadPolicy::Complete;
    const std::string directory = real_project_folder(given);
    // ADR-0137: the folder is read under the project's lock, after any write a stopped writer left part way is
    // settled; one that cannot be settled refuses the load.
    // The lock comes before any look at the folder: a save swapping it leaves the path empty for a moment.
    const std::shared_ptr<void> project_lock = lock_project(directory);
    recover_project_writes(directory);
    // A fit's publication a crash interrupted is settled before the results are read; one that cannot be settled
    // refuses the load rather than reading half of it.
    recover_scan_publication(directory);
    // The project file being read, for a sourced sink (relative to the project; empty between files).
    std::string source;
    // One exit for the loader's warnings — the sourced sink while a file's text is applied, else the sink when given,
    // else stderr as before.
    const auto warn = [&on_warning, &source](const std::string& message) {
        if (sourced_warnings != nullptr) {
            (*sourced_warnings)(source, message);
        } else if (on_warning) {
            on_warning(message);
        } else {
            std::cerr << "Warning: " << message << "\n";
        }
    };
    const WarningSink file_warning = [&warn](const std::string& message) { warn(message); };
    const fs::path root(directory);
    if (!fs::is_directory(root)) {
        throw IoError("not a project directory: " + directory);
    }
    // Taken before the files are read: one changed while they are is asked about, never missed. A save's own readback
    // and a text edit's scratch folder are nobody's place.
    const std::shared_ptr<const ProjectFiles> as_read =
        prepared == nullptr && policy != ProjectLoadPolicy::SavedValues ? read_project_files(directory) : nullptr;
    const auto relative_to_root = [&root](const std::string& path) {
        return fs::path(path).lexically_relative(root).generic_string();
    };
    // Which file holds each datablock, for warnings raised after the files are read.
    std::map<std::string, std::string> structure_source;
    std::map<std::string, std::string> experiment_source;
    // crysta's rule: each `.edi` and `.cif`, the suffix in any case, a `.cif` beside a `.edi` of its
    // name reported and not read; any other file is passed over.
    std::vector<std::string> hidden;
    const std::vector<std::string> structure_files =
        detail::project_structure_files((root / "structures").string(), &hidden);
    const std::vector<std::string> experiment_files =
        detail::project_structure_files((root / "experiments").string(), &hidden);
    for (const std::string& path : hidden) {
        source = relative_to_root(path);
        warn(kCifReport + path + " not read: " + fs::path(path).stem().string() + ".edi in the same folder is read");
    }
    source.clear();
    if (structure_files.empty() && whole) {
        throw IoError("project has no structures/*.edi: " + directory);
    }
    Project project;
    // The loader REPLACES the default-constructed placeholders wholesale — a seeded default
    // surviving next to loaded banks would be a phantom nameless block.
    project.structures.clear();
    project.experiments.clear();
    read_structure_files(project, root, structure_files, prepared, source, file_warning, structure_source);

    detail::LegacyWidthTerms legacy_isotropic;  // ADR-0129
    std::map<std::string, int> experiment_versions;
    read_experiment_files(project, directory, root, experiment_files, policy, assistant_result, source, file_warning,
                          legacy_isotropic, experiment_versions, experiment_source,
                          prepared != nullptr ? prepared->edited : nullptr);

    read_report_settings(project, root, assistant_result, source);

    const fs::path analysis_file = root / "analysis" / "analysis.edi";
    source = "analysis/analysis.edi";
    // An older project's names of the experiments' size and strain terms, read as the first phase's copies.
    const std::map<std::string, std::string> legacy_names = detail::legacy_isotropic_names(project, legacy_isotropic, false);
    const std::map<std::string, std::string> legacy_ids = detail::legacy_isotropic_names(project, legacy_isotropic, true);
    std::vector<RewrittenConstraint> rewritten;
    if (fs::is_regular_file(analysis_file)) {
        read_analysis_file(project, analysis_file, assistant_result, prepared, legacy_names, legacy_ids, experiment_versions,
                           rewritten, file_warning);
    }
    detail::place_sites(project);

    // The completeness count: a successful return proves every experiment declared what it
    // computes over — measured data (fit-ready; per-bank validity — non-empty, required columns,
    // finite values, positive sigma — was enforced during parsing) or a declared calculation
    // grid. A project with no experiments at all declares neither, so it refuses here for the
    // same reason.
    if (project.experiments.empty() && whole) {
        throw IoError("project has no experiments/*.edi: " + directory);
    }

    source = "project.edi";
    const bool named = read_project_record(project, root, directory, file_warning);

    // Said only now that the project's own name is read; one without a name is called by the folder or archive the user
    // opened it from.
    source = "analysis/analysis.edi";
    for (const RewrittenConstraint& constraint : rewritten) {
        const std::string name = named ? project.metadata.name : opened ? *opened : last_name(directory);
        warn(detail::joined({"The units of size and strain changed, so the constraint '", constraint.before, "'",
                             name.empty() ? "" : " of the project '" + name + "'", " now reads '", constraint.now,
                             "'. It means the same."}));
    }
    source = "project.edi";

    project.path = directory;
    project.metadata.path = directory;
    project.scan_data_root = data_root;
    detail::group_legacy_isotropic(project, legacy_isotropic);
    // A linked scan's declaration, then a declared template dataset checked by the scan's source (ADR-0130).
    check_linked_scan_declaration(project);
    if (!project.sequential_fit.template_file.empty()) {
        // The app's open, a save's check of what it wrote and an edit of a project open without its folder take a
        // folder that is not there; every other reader refuses it.
        const bool open_without = prepared != nullptr && !missing_scan_folder(prepared->live).empty();
        check_scan_template_file(project, project.sequential_fit.template_file, !whole || open_without);
    }
    warn_values_outside_range(project, structure_source, experiment_source, source, file_warning);
    // The declared and symmetry relations, as crysta reads them: refused when they cannot hold,
    // every parameter marked, a dependent's free flag cleared with a warning (not for the bracket of a
    // dependent saved with its s.u.). No one file is their warnings' source.
    source.clear();
    bool relations_hold = true;
    {
        // The declared relations come from the analysis file: a refusal of one is about that file.
        const ReadingScope reading(fs::is_regular_file(analysis_file) ? analysis_file.string() : std::string());
        try {
            refresh_relations(project, warn, true);
        } catch (const std::exception& refusal) {
            const auto* validation = dynamic_cast<const ValidationError*>(&refusal);
            const bool selection_binding =
                validation != nullptr &&
                std::ranges::any_of(validation->diagnostics(), [](const Diagnostic& diagnostic) {
                    return diagnostic.code == "crysta.domain.selection_binding_unknown" ||
                           diagnostic.code == "crysta.domain.selection_held_binding" ||
                           diagnostic.code == "crysta.domain.selection_family_binding";
                });
            // The app opens such a project as an edit leaves one, saying why at once: the
            // calculation waits until the relations are fixed. A forbidden magnetic binding
            // refuses at every project entrance.
            // A constraint between displacement values of two kinds, and nothing else: versions before 27.1 saved it, so
            // a complete project opens with it too (ADR-0024). An edited text and an assistant's result are new.
            const bool saved_mixed =
                whole && prepared == nullptr && !assistant_result && validation != nullptr &&
                std::ranges::all_of(validation->diagnostics(), [](const Diagnostic& diagnostic) {
                    return diagnostic.code == kMixedDisplacementCode;
                });
            if ((whole && !saved_mixed) || selection_binding) {
                throw;
            }
            relations_hold = false;
            if (saved_mixed) {
                for (const std::string& problem : relation_problems(project))
                    if (problem.starts_with(kMixedDisplacementCode)) project.told_mixed_displacements.push_back(problem);
                warn(mixed_displacement_text(validation->diagnostics(), true));
            } else {
                warn(std::string("The aliases and constraints do not hold, so the calculation waits until they are "
                                 "fixed: ") +
                     refusal.what());
            }
        }
    }
    warn_letters_not_taken(project, structure_source, source, file_warning);
    // A free mark a fit could not honour (a descriptor, a value this fit's data cannot determine, one crysta cannot
    // differentiate) loads fixed, its value and s.u. kept, and is said (ADR-0053).
    // ADR-0116: a shared parameter counts as free; a name that cannot be shared is dropped. Settled first, so the
    // unfittable marks are cleared from the flags the groups end with, and a group stays one flag (the group rule).
    source.clear();
    settle_read_uncertainties(project);
    know_saved_fit_points(project);
    for (const std::string& note : settle_parametric_shared(project)) {
        warn("crysta.domain.shared_ignored: " + note);
    }
    // A held fit's shared copies, their groups settled above, and its dependents take their s.u. from their relations
    // and the seeds (crysta's rule); without a fit its dependents take theirs from what sets them. Relations that do not
    // hold give none, so the saved values and s.u. stay as written until they are fixed.
    if (relations_hold) {
        restore_dependent_uncertainties(project);
    }
    for (const std::string& note : clear_unfittable_free(project)) {
        warn("crysta.domain.unfittable_free_ignored: " + note);
    }
    for (const auto& structure : project.structures) {
        for (const std::string& type : assumed_europium(*structure)) {
            warn("crysta.domain.magnetic_ion_default: atom type '" + type +
                 "' takes the magnetic form factor of Eu2+ by default; if it is Eu3+, name that in "
                 "_magnetic_form_factor.ion");
        }
    }
    if (const std::string note = incomplete_neutron_lengths_note(project);
        !note.empty() && first_told(project, note)) {
        warn(note);
    }
    // The opening of a project only: an import says it of its own file.
    if (as_read) {
        for (const std::string& note : new_reciprocal_notes(project)) warn(note);
    }
    rename_for_saving(project, on_warning);
    if (relations_hold) {
        remember_saved_scan_names(project);
    }
    if (as_read) {
        for (const auto& [relative, digest] : as_read->digests) {
            // project.edi keeps both.
            if (relative == "project.edi" || !relative.ends_with(".edi") || digest.empty()) continue;
            const std::string file = (root / fs::path(relative)).string();
            if (const std::string lost = left_out_by_a_save(read_file(file), file); !lost.empty()) {
                source = relative;
                warn(detail::joined({relative, " holds ", lost, ", which a save does not keep"}));
            }
        }
        source.clear();
    }
    project.link()->files = as_read;
    if (as_read) note_written_digits(project);
    return project;
}

// A semicolon text field's lines as one text: a line break inside a paragraph is a space, an empty
// line a paragraph break (crysta's ADR on display metadata, item 12). `keep_returns`: the
// empty lines before and after the words are Returns of the text, which a save writes so for a
// description; the first line is the opening semicolon's own.
std::string text_field_paragraphs(const std::vector<std::string>& lines, bool keep_returns) {
    std::string text;
    std::size_t breaks = 0;
    bool opening = true;
    for (std::string line : lines) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) {
            line.pop_back();
        }
        if (line.empty()) {
            breaks += (text.empty() && !keep_returns) || opening ? 0U : 1U;
            opening = false;
            continue;
        }
        opening = false;
        if (!text.empty() || breaks > 0) {
            text += breaks > 0 ? std::string(breaks, '\n') : std::string(" ");
        }
        breaks = 0;
        text += line;
    }
    if (keep_returns) text.append(breaks, '\n');
    return text;
}

Project load_project(const std::string& path, const WarningSink& on_warning) {
    return load_project(path,ProjectLoadMode::Complete,on_warning);
}
Project load_project(const std::string& path, ProjectLoadMode mode, const WarningSink& on_warning) {
    if(mode!=ProjectLoadMode::Complete && mode!=ProjectLoadMode::Construction)throw IoError("unknown project load role");
    const auto policy=mode==ProjectLoadMode::Complete?ProjectLoadPolicy::Complete:ProjectLoadPolicy::Construction;
    // edi ADR-0052: a project opens from its folder, its project.edi or a .zip of the folder.
    std::error_code error;
    const fs::path given(path);
    // The notes of a conversion or an unpacking reach the same sinks as a folder's warnings: the sourced one, naming
    // the file.
    const auto file = given.filename().string();
    const WarningSink notes = [&on_warning, &file](const std::string& message) {
        if (sourced_warnings != nullptr) {
            (*sourced_warnings)(file, message);
        } else if (on_warning) {
            on_warning(message);
        } else {
            std::cerr << "Warning: " << message << "\n";
        }
    };
    // Another program's project file goes through its importer (ADR-0098).
    if (is_imported_project_path(path)) {
        return import_project(path, notes);
    }
    // project.edi names its folder; looked at only under the folder's lock (load_project_folder), as a save may be
    // swapping the folder in this moment.
    if (given.filename() == "project.edi" && !fs::is_directory(given, error)) {
        const fs::path folder = given.has_parent_path() ? given.parent_path() : fs::path(".");
        return load_project_folder(folder.string(), on_warning,policy);
    }
    if (is_project_archive(path)) {
        auto files = std::make_shared<ProjectFiles>(*read_project_files(path));
        files->members = project_members_in(path);
        const std::string folder = unpack_project_to_open(path, notes);
        Project project = load_project_folder(folder, on_warning, policy, false, {}, nullptr, file);
        project.link()->files = files;
        // The unpacked folder is edi's own: the project has no directory of its own until it is saved somewhere, and
        // reads its scan data from the unpacked folder meanwhile.
        project.scan_data_root = folder;
        project.path.clear();
        project.metadata.path.clear();
        (void)archived_scan_folder(project, files->members);  // while the folder is there
        if (const std::string others = files_beside_project(folder); !others.empty()) {
            notes(file + " also holds files beside the project: " + others +
                  ". Saving into this archive would remove them, so save the project under another name.");
        }
        return project;
    }
    return load_project_folder(path, on_warning,policy);
}
Project load_project(const std::string& path, ProjectLoadMode mode, const SourcedWarningSink& on_warning) {
    const SourcedWarningsScope scope(&on_warning);
    return load_project(path, mode, WarningSink{});
}
Project load_kept_copy(const std::string& directory, const SourcedWarningSink& on_warning) {
    const SourcedWarningsScope scope(&on_warning);
    return load_project_folder(directory, {}, ProjectLoadPolicy::Construction, false, {}, nullptr, std::string());
}

namespace detail {
Project load_assistant_project(const std::string& directory) {
    if(!fs::is_directory(directory))throw IoError("assistant result must be a captured project directory");
    return load_project_folder(directory,{},ProjectLoadPolicy::Complete,true);
}
} // namespace detail

Parameter parse_edi_parameter(const std::string& text, const std::string& where) { return parse_parameter(text, where); }

double parse_edi_double(const std::string& text, const std::string& where) {
    // Review-10 F2: the ONE numeric boundary, exported for the adapter's start_tied parsing —
    // finite, full-token, classic-locale (the loader's own to_double), so the new column can
    // never re-open the numeric seam the products already resolved.
    return to_double(text, where);
}

void apply_extinction_type(ExtinctionBase& extinction, const std::string& token) {
    const std::vector<std::string> types = extinction_type_tokens();
    if (std::find(types.begin(), types.end(), token) == types.end()) {
        throw std::invalid_argument("extinction type '" + token + "' is not supported (expected " +
                                    spelled_tokens(types) + ")");
    }
    extinction.type = token;
    const bool spread = token == "becker-coppens-type-1" || token == "becker-coppens-mixed";
    const auto keep = [](OptionalParameter& field, bool wanted, const ParameterSpec& spec, const char* start) {
        if (!wanted) {
            field.reset();
        } else if (!field.has_value()) {
            Parameter started = parse_parameter(start, "<extinction-type-default>");
            started.spec = &spec;
            field = started;
        }
    };
    const bool domain = token == "becker-coppens-type-2" || token == "becker-coppens-mixed";
    keep(extinction.domain_radius, domain, spec::extinction_domain_radius, "0");
    keep(extinction.mosaic_spread, spread, spec::extinction_mosaic_spread, "0");
    const bool larson = token == "larson-isotropic";
    const bool tensor = token == "larson-anisotropic";
    // 1 mm until the crystal's own radius is given (the owner, 2026-10-23).
    keep(extinction.crystal_radius, token != "none" && !larson && !tensor, spec::extinction_crystal_radius, "1");
    keep(extinction.coefficient, larson, spec::extinction_coefficient, "0");
    keep(extinction.coefficient_11, tensor, spec::extinction_coefficient_11, "0");
    keep(extinction.coefficient_22, tensor, spec::extinction_coefficient_22, "0");
    keep(extinction.coefficient_33, tensor, spec::extinction_coefficient_33, "0");
    keep(extinction.coefficient_12, tensor, spec::extinction_coefficient_12, "0");
    keep(extinction.coefficient_13, tensor, spec::extinction_coefficient_13, "0");
    keep(extinction.coefficient_23, tensor, spec::extinction_coefficient_23, "0");
    // Every Becker-Coppens type has a distribution: it selects the secondary extinction's coefficients, type II's
    // included, as in cryspy.
    if (!spread && !domain) {
        extinction.mosaic_distribution.reset();
    } else if (!extinction.mosaic_distribution) {
        extinction.mosaic_distribution = "gaussian";
    }
}

void apply_absorption_family(AbsorptionBase& absorption, const std::string& token) {
    // Review-8 F4: the ruled family contract at the MUTATION boundary — the same contract the
    // loader applies to a file, one spelling. A typed family's parameters exist IFF the type
    // says so: "none" clears the body; "cylinder" keeps declared coefficients and supplies a
    // missing one as the owner's general default ("0" ⇒ A ≡ 1); any other token refuses, so a
    // supported mutation can never leave the model in a state its own loaders would reject.
    if (token != "none" && token != "cylinder" && token != "cylinder-hewat" &&
        token != "cylinder-lobanov") {
        throw std::invalid_argument("unknown _absorption.type '" + token +
                                    "' (the registry spells none, cylinder, cylinder-hewat or "
                                    "cylinder-lobanov)");
    }
    absorption.type = token;
    const auto default_coefficient = [](const ParameterSpec& spec) -> Parameter {
        Parameter defaulted = parse_parameter("0", "<absorption-family-default>");
        defaulted.spec = &spec;
        return defaulted;
    };
    if (token == "cylinder") {
        if (!absorption.abscor1.has_value()) {
            absorption.abscor1 = default_coefficient(spec::absorption_abscor1);
        }
        absorption.mu_r.reset();
    } else if (token == "cylinder-hewat" || token == "cylinder-lobanov") {
        // The CW families carry the single mu_r body ("0" ⇒ A ≡ 1), never ABSCOR1.
        if (!absorption.mu_r.has_value()) {
            absorption.mu_r = default_coefficient(spec::absorption_mu_r);
        }
        absorption.abscor1.reset();
    } else {
        absorption.abscor1.reset();
        absorption.mu_r.reset();
    }
}

void apply_surface_roughness_type(SurfaceRoughnessBase& roughness, const std::string& token) {
    const std::vector<std::string> known = surface_roughness_tokens();
    if (std::find(known.begin(), known.end(), token) == known.end()) {
        throw std::invalid_argument("surface roughness type '" + token + "' is not supported (expected " +
                                    spelled_tokens(known) + ")");
    }
    const auto start = [](OptionalParameter& field, const ParameterSpec& specification) {
        if (field) return;
        Parameter started = parse_parameter("0", "<surface-roughness-default>");
        started.spec = &specification;
        field = started;
    };
    if (token == "suortti") {
        start(roughness.suortti_a, spec::surface_roughness_suortti_a);
        start(roughness.suortti_b, spec::surface_roughness_suortti_b);
    } else if (token == "pitschke") {
        start(roughness.pitschke_a, spec::surface_roughness_pitschke_a);
        start(roughness.pitschke_b, spec::surface_roughness_pitschke_b);
    }
    roughness.type = token;
}

std::vector<FitStartRow> fit_start_rows(const Project& project) {
    // The rows the writer emits: the slot walk's parameters carrying a start state (the app's
    // `_fit_parameter` table, one row per written row).
    std::vector<FitStartRow> rows;
    for (const auto& [id, parameter] : fit_state_slots(project)) {
        if (parameter->start_value.has_value()) {
            rows.push_back({id, parameter});
        }
    }
    return rows;
}

ActiveView::ActiveView(const Project& project) : project_(project) {
    // hidden_parameters only reads; it is non-const for the pointers it hands back.
    for (const Parameter* parameter : const_cast<Project&>(project).hidden_parameters()) hidden_.insert(parameter);
    for (const auto& slot : parameter_slots(project)) {
        by_name_[slot.id].push_back(slot.parameter);
        if (slot.unique_name != slot.id) by_name_[slot.unique_name].push_back(slot.parameter);
    }
    for (auto& [name, parameters] : by_name_) {
        std::sort(parameters.begin(), parameters.end());
        parameters.erase(std::unique(parameters.begin(), parameters.end()), parameters.end());
    }
    for (const auto& alias : project.aliases) {
        const Parameter* parameter = resolve(alias->parameter_unique_name.value());
        if (parameter != nullptr && hidden_.contains(parameter)) hidden_aliases_.insert(alias->id.value());
    }
}

const Parameter* ActiveView::resolve(const std::string& name) const {
    const auto found = by_name_.find(name);
    return found != by_name_.end() && found->second.size() == 1 ? found->second.front() : nullptr;
}

// The aliases a constraint names, read by crysta's own grammar: its target and its right-hand references.
std::vector<std::string> constraint_aliases(const std::string& expression) {
    try {
        return detail::constraint_names(expression);
    } catch (const std::invalid_argument&) {
        // A rule crysta cannot parse, inactive or kept for repair: every identifier it spells, read with crysta's
        // number grammar so `1.e-3` stays a number. A disabled phase's alias in it still hides it.
        std::vector<std::string> out;
        const auto digit = [&](std::size_t i) { return i < expression.size() && std::isdigit(static_cast<unsigned char>(expression[i])); };
        for (std::size_t i = 0; i < expression.size();) {
            const char c = expression[i];
            if (digit(i) || (c == '.' && digit(i + 1))) {  // digits, a point, digits, an exponent
                while (digit(i) || (i < expression.size() && expression[i] == '.')) ++i;
                if (i < expression.size() && (expression[i] == 'e' || expression[i] == 'E') &&
                    (digit(i + 1) || ((i + 1 < expression.size() && (expression[i + 1] == '+' || expression[i + 1] == '-')) &&
                                      digit(i + 2)))) {
                    i += digit(i + 1) ? 1U : 2U;
                    while (digit(i)) ++i;
                }
                continue;
            }
            if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
                std::size_t end = i;
                while (end < expression.size() &&
                       (std::isalnum(static_cast<unsigned char>(expression[end])) || expression[end] == '_'))
                    ++end;
                out.push_back(expression.substr(i, end - i));
                i = end;
                continue;
            }
            ++i;
        }
        return out;
    }
}

namespace {

std::vector<Parameter*> mode_targets(Structure& structure, const std::string& family) {
    std::vector<Parameter*> targets;
    if (family == "strain") {
        for (auto* parameter : structure.cell.parameters()) targets.push_back(parameter);
    } else if (family == "magnetic") {
        for (const auto& moment : structure.atom_site_moment) {
            for (auto* parameter : moment->parameters()) targets.push_back(parameter);
            for (auto* parameter : moment->spherical_parameters()) targets.push_back(parameter);
        }
    } else {
        for (const auto& site : structure.atom_sites) {
            if (family == "occupancy") {
                targets.push_back(&site->occupancy);
            } else {
                targets.insert(targets.end(), {&site->fract_x, &site->fract_y, &site->fract_z});
            }
        }
    }

    return targets;
}

}  // namespace

void detail::discard_mode_starts(Structure& structure, const std::string& family) {
    auto targets = mode_targets(structure, family);
    for (const auto& row : structure.mode_amplitudes) {
        if (row->type() == family) targets.push_back(&row->value);
    }
    for (auto* parameter : targets) {
        if (parameter->start_value.get()) parameter->start_value = std::nullopt;
        if (!parameter->start_uncertainty.get().is_none()) parameter->start_uncertainty = Uncertainty::none();
    }
}

void detail::discard_mode_relations(Structure& structure, const std::string& family, bool remove_magnetic_rows) {
    auto* project = structure.mode_amplitudes.host();
    if (!project) return;

    const auto physical = mode_targets(structure, family);
    std::set<const Parameter*> targets(physical.begin(), physical.end());
    if (remove_magnetic_rows) {
        for (const auto& factor : structure.magnetic_form_factors) {
            for (const auto* parameter : factor->parameters()) targets.insert(parameter);
        }
    }

    std::set<std::string> target_names;
    for (const auto& slot : parameter_slots(*project)) {
        if (!targets.contains(slot.parameter)) continue;
        target_names.insert(slot.id);
        target_names.insert(slot.unique_name);
    }
    const std::string block = datablock_key(structure.name.value(), "structure");
    const std::string category = ".iso_" + family + "mode.";
    const std::string prefix = block + category;
    const std::string fit_prefix = (project->structures.size() > 1 ? "structure." + block : "structure") + category;
    const auto changed = [&](const std::string& name) {
        return name.starts_with(prefix) || name.starts_with(fit_prefix) || target_names.contains(name);
    };
    std::set<std::string> aliases;
    for (const auto& alias : project->aliases) {
        if (changed(alias->parameter_unique_name.value())) aliases.insert(alias->id.value());
    }
    for (std::size_t i = project->constraints.size(); i > 0; --i) {
        const auto names = constraint_aliases(project->constraints[i - 1]->expression.value());
        if (std::ranges::any_of(names, [&aliases](const std::string& name) { return aliases.contains(name); })) {
            project->constraints.erase_at(i - 1);
        }
    }
    for (std::size_t i = project->aliases.size(); i > 0; --i) {
        if (aliases.contains(project->aliases[i - 1]->id.value())) project->aliases.erase_at(i - 1);
    }
    const auto drop_changed = [&changed](auto& rows) {
        for (std::size_t i = rows.size(); i > 0; --i) {
            if (changed(rows[i - 1]->parameter_unique_name.value())) rows.erase_at(i - 1);
        }
    };
    drop_changed(project->sequential_fit.shared);
    drop_changed(project->sequential_fit.starts);
    project->fit_result.forget_members(changed);
    auto& correlations = project->fit_result.correlations;
    for (std::size_t i = correlations.size(); i > 0; --i) {
        const auto& row = *correlations[i - 1];
        if (changed(row.parameter_unique_name_i.value()) || changed(row.parameter_unique_name_j.value())) {
            correlations.erase_at(i - 1);
        }
    }
}

bool ActiveView::shown(const ParameterConstraint& constraint) const {
    if (hidden_aliases_.empty()) return true;
    for (const std::string& alias : constraint_aliases(constraint.expression.value()))
        if (hidden_aliases_.contains(alias)) return false;
    return true;
}

std::vector<const ParameterAlias*> ActiveView::aliases() const {
    std::vector<const ParameterAlias*> out;
    for (const auto& alias : project_.aliases)
        if (shown(*alias)) out.push_back(alias.get());
    return out;
}

std::vector<const Structure*> ActiveView::structures() const {
    std::vector<const Structure*> out;
    for (const auto& structure : project_.structures)
        if (shown(*structure)) out.push_back(structure.get());
    return out;
}

std::vector<const LinkedStructure*> ActiveView::links_of(const BraggPdExperiment& experiment) {
    std::vector<const LinkedStructure*> out;
    for (const auto& link : experiment.linked_structures)
        if (link->enabled.get()) out.push_back(link.get());
    return out;
}

bool ActiveView::links_of(const BraggPdExperiment& experiment, const std::string& id) {
    return std::ranges::any_of(links_of(experiment), [&](const LinkedStructure* link) {
        return links_structure(experiment, *link, id);
    });
}

bool ActiveView::admits(const std::string& expression) const {
    for (const std::string& alias : constraint_aliases(expression))
        if (hidden_aliases_.contains(alias)) return false;
    return true;
}

std::set<std::string> ActiveView::spellings(const std::set<const Parameter*>& parameters) const {
    std::set<std::string> out;
    for (const auto& [name, held] : by_name_)
        if (std::any_of(held.begin(), held.end(), [&](const Parameter* p) { return parameters.contains(p); }))
            out.insert(name);
    return out;
}

std::optional<std::size_t> ActiveView::alias_index(std::size_t row) const {
    std::size_t shown_row = 0;
    for (std::size_t i = 0; i < project_.aliases.size(); ++i)
        if (shown(*project_.aliases[i]) && shown_row++ == row) return i;
    return std::nullopt;
}

std::optional<std::size_t> ActiveView::constraint_index(std::size_t row) const {
    std::size_t shown_row = 0;
    for (std::size_t i = 0; i < project_.constraints.size(); ++i)
        if (shown(*project_.constraints[i]) && shown_row++ == row) return i;
    return std::nullopt;
}

std::vector<const ParameterConstraint*> ActiveView::constraints() const {
    std::vector<const ParameterConstraint*> out;
    for (const auto& constraint : project_.constraints)
        if (shown(*constraint)) out.push_back(constraint.get());
    return out;
}

std::vector<NamedParameter> named_parameters(const Project& project) {
    std::vector<NamedParameter> named;
    for (const auto& slot : parameter_slots(project)) {
        if (slot.parameter->dependence == Dependence::Independent) {
            named.push_back({slot.unique_name, slot.parameter, slot.experiment});
        }
    }
    return named;
}

namespace detail {
std::size_t relation_name_preparation_bytes(const Project& project,std::size_t limit) {
    std::size_t bytes=0;(void)parameter_slots(project,nullptr,nullptr,0,&bytes,limit);return bytes;
}
}
std::size_t named_parameter_preparation_bytes(std::size_t maximum_name_bytes) {
    // Actual FIRST spelling expressions have at most two variable components;
    // 64 bounds every fixed category/member/separator suffix in this walk.
    // Two completed slot strings, their live concatenation/return intermediates
    // and the single retained slot fit eight such logical string owners.
    constexpr std::size_t owners=8,fixed=64;
    constexpr auto headers=owners*sizeof(std::string)+sizeof(ParameterSlot<const Parameter*>);
    const auto ceiling=std::numeric_limits<std::size_t>::max();
    if(maximum_name_bytes>(ceiling-headers-owners*fixed)/(2*owners))throw std::length_error("Parameter spelling scratch exceeds capacity");
    return headers+owners*(2*maximum_name_bytes+fixed);
}
std::optional<std::string> named_parameter(const Project& project,const Parameter* member,std::size_t maximum_name_bytes) {
    if(!member)return std::nullopt;
    (void)named_parameter_preparation_bytes(maximum_name_bytes); // Overflow is refused before growth.
    auto selected=parameter_slots(project,nullptr,member,maximum_name_bytes);
    if(selected.empty())return std::nullopt;
    if(selected.front().unique_name.size()>maximum_name_bytes)throw std::length_error("Parameter spelling exceeds capacity");
    return std::move(selected.front().unique_name);
}

std::vector<NamedParameter> named_dependents(const Project& project) {
    std::vector<NamedParameter> named;
    for (const auto& slot : parameter_slots(project)) {
        if (slot.parameter->dependence != Dependence::Independent) {
            named.push_back({slot.unique_name, slot.parameter, slot.experiment});
        }
    }
    return named;
}

std::vector<NamedSlot> named_slots(Project& project) {
    std::vector<NamedSlot> named;
    for (const auto& slot : parameter_slots(project)) {
        named.push_back({slot.unique_name, slot.parameter, slot.experiment, slot.id});
    }
    return named;
}

UndoFitOutcome undo_fit(Project& project) {
    // A constraint that does not hold at the start values refuses on a copy, before anything is put back (ADR-0024).
    if (!project.constraints.empty()) {
        Project earlier(project);
        if (!restore_fit_start(earlier).was_no_op) refresh_relations(earlier);
    }
    const UndoFitOutcome outcome = restore_fit_start(project);
    if (!outcome.was_no_op) {
        // / crysta, the undo half: an undone model is the PRE-FIT model, so the stored
        // calculated pattern must be the pre-fit one too. Without this, undoing left the FITTED
        // pattern beside pre-fit parameters — the same silent inconsistency the fit paths had.
        // Measured before the fix (LBCO/HRPT, 8 parameters restored): the stored pattern
        // disagreed with a fresh calculate by 2.679e+03 counts. Inside the was_no_op guard and
        // last, exactly as the fit tail: an undo that restores NOTHING still changes nothing.
        for (const auto& experiment : project.experiments) {
            record_fitted_background(*experiment);  // the restored points are the background again
        }
        project.refresh_calculated_pattern();
    }
    return outcome;
}

namespace {
// A shared group has one value, and the fit's start is kept only by the member it varied: the others take that one.
void restore_shared_copies(Project& project, const std::set<const Parameter*>& restored) {
    const auto marks = shared_marks(project);
    if (marks.empty()) return;
    for (const NamedSlot& slot : named_slots(project)) {
        Parameter* const copy = slot.parameter;
        const auto mark = marks.find(copy);
        if (mark == marks.end()) continue;
        // The leader's own start, or the first member's where the fit varied another in the leader's place.
        const Parameter* source = mark->second.leader;
        if (!restored.contains(source)) {
            const auto group = shared_group(project, *copy);
            const auto varied = std::ranges::find_if(group, [&](const Parameter* one) { return restored.contains(one); });
            if (varied == group.end()) continue;
            source = *varied;
        }
        if (copy->value.get() == source->value.get()) continue;
        copy->value = source->value.get();
        copy->given = source->given;
    }
}
}  // namespace

UndoFitOutcome restore_fit_start(Project& project) {
    // Restore each parameter carrying persisted start state and clear the snapshot; report the
    // structured outcome (upstream UndoFitOutcome). No persisted state = a reported no-op that
    // changes NOTHING, so a second undo is idempotent by construction. The walk is the writer's
    // own fit_state_slots, so undo restores exactly what the file persisted.
    UndoFitOutcome outcome;
    std::set<const Parameter*> restored;
    for (const auto& [id, parameter] : fit_state_slots(project)) {
        if (!parameter->start_value.has_value()) {
            continue;
        }
        parameter->value = *parameter->start_value;
        parameter->uncertainty = parameter->start_uncertainty;
        parameter->start_value.reset();
        parameter->start_uncertainty.reset();
        restored.insert(parameter);
        outcome.restored_parameters.push_back(id);
    }
    // The extracted intensities are fit state of their rows, outside the slot walk (edi ADR-0114 §1): rows the fit
    // replaced come back whole, fitted values come back from their starts.
    for (const auto& experiment : project.experiments) {
        ExperimentBase& bank = *experiment;
        const std::string prefix = bank.name.value() + ".extracted_intensity.";
        if (bank.extracted_intensities_before_fit) {
            copy_extracted_intensities(bank, *bank.extracted_intensities_before_fit);
            bank.extracted_intensities_before_fit.reset();
            outcome.restored_parameters.push_back(prefix + "rows");
            continue;
        }
        for (const auto& row : bank.extracted_intensities) {
            Parameter& intensity = row->f_squared;
            if (!intensity.start_value.has_value()) {
                continue;
            }
            intensity.value = *intensity.start_value;
            intensity.uncertainty = intensity.start_uncertainty;
            intensity.start_value.reset();
            intensity.start_uncertainty.reset();
            outcome.restored_parameters.push_back(prefix + row->structure_id.value() + "." +
                                                  std::to_string(row->index_h.get()) + "." +
                                                  std::to_string(row->index_k.get()) + "." +
                                                  std::to_string(row->index_l.get()));
        }
    }
    outcome.was_no_op = outcome.restored_parameters.empty();
    if (!outcome.was_no_op) {
        restore_shared_copies(project, restored);
        // Review-7 F1 (edi half): a restored representative pulls its symmetry-tied dependents
        // back too. Review-9 F1: the snapshot may ride a non-representative free axis, so the
        // positional pass derives the basic back from the restored axis sign-correctly and
        // never touches a fixed axis's uncertainty presence — an undone model matches the
        // pre-fit state on every axis. A no-op undo changes NOTHING, so the second undo stays
        // idempotent by construction.
        for (const auto& structure : project.structures) {
            restore_positional_dependents(*structure, restored);
        }
        // Every dependent follows its restored independents through crysta's applier and gets
        // back the e.s.d. it held before the fit.
        restore_dependents(project, restored);
        // The undone fit's result goes with it, and the uncertainties just restored stay, an unknown one included.
        detail::clear_fit_record(project);
        // A dependent that neither its start row nor this session gives one (a project of 26.20 has no row for a
        // symmetry follower) takes the one that follows from the restored values.
        restore_dependent_uncertainties(project, true);
    }
    return outcome;
}

void copy_fit_result(Project& to, const Project& from) {
    FitResultRecord prepared = from.fit_result;
    static_assert(std::is_nothrow_move_assignable_v<FitResultRecord>);
    to.fit_result = std::move(prepared);
    for (std::size_t index = 0; index < to.experiments.size() && index < from.experiments.size(); ++index) {
        copy_fit_share(*to.experiments[index], *from.experiments[index]);
        record_fitted_background(*to.experiments[index]);  // the fitted points, written before (ADR-0040)
    }
}

void copy_fit_share(ExperimentBase& to, const ExperimentBase& from) noexcept {
    to.fit_n_data_points = from.fit_n_data_points;
    to.fit_prof_r_factor = from.fit_prof_r_factor;
    to.fit_prof_wr_factor = from.fit_prof_wr_factor;
    to.fit_prof_wr_expected = from.fit_prof_wr_expected;
    to.fit_prof_cr_factor = from.fit_prof_cr_factor;
    to.fit_prof_cwr_factor = from.fit_prof_cwr_factor;
    to.fit_chi_square = from.fit_chi_square;
    to.fit_points = from.fit_points;
    to.fit_weight = from.fit_weight;
    to.opened_points = from.opened_points;
    to.opened_weight = from.opened_weight;
    to.fit_exit_reason = from.fit_exit_reason;
    to.admission = from.admission;  // the reflections that fit admitted
    for (const auto& link : to.linked_structures) {
        link->fit_bragg_r_factor.reset();
        link->fit_f_r_factor.reset();
        link->fit_magnetic_r_factor.reset();
        for (const auto& source : from.linked_structures) {
            if (source->structure_id.value() == link->structure_id.value()) {
                link->fit_bragg_r_factor = source->fit_bragg_r_factor;
                link->fit_f_r_factor = source->fit_f_r_factor;
                link->fit_magnetic_r_factor = source->fit_magnetic_r_factor;
            }
        }
    }
}

void clear_fit_share(ExperimentBase& experiment) {
    experiment.fit_n_data_points.reset();
    experiment.fit_points.reset();
    experiment.fit_weight.reset();
    experiment.opened_points.reset();
    experiment.opened_weight.reset();
    experiment.admission.reset();
    experiment.fit_exit_reason.clear();
    for (std::optional<double>* field :
         {&experiment.fit_prof_r_factor, &experiment.fit_prof_wr_factor, &experiment.fit_prof_wr_expected,
          &experiment.fit_prof_cr_factor, &experiment.fit_prof_cwr_factor, &experiment.fit_chi_square}) {
        field->reset();
    }
    for (const auto& link : experiment.linked_structures) {
        link->fit_bragg_r_factor.reset();
        link->fit_f_r_factor.reset();
        link->fit_magnetic_r_factor.reset();
    }
}

namespace {
// What the project's fit varied among the parameters of `original`, in their order. A result of an older file has no
// list; its start values say it. `original` may itself be a copy, so the project's block is found by its name.
template <class Block, class Held>
std::vector<bool> varied_in(const Project* project, const Block& original, const Held& held) {
    std::vector<bool> varied(const_cast<Block&>(original).parameters().size());  // only read
    if (project == nullptr || !project->fit_result.held()) return varied;
    const auto block = std::ranges::find_if(held, [&](const auto& one) { return one->name == original.name; });
    if (block == held.end()) return varied;
    const std::vector<Parameter*> parameters = (*block)->parameters();
    if (parameters.size() != varied.size()) return varied;
    std::set<const Parameter*> fitted;
    const std::set<std::string> names = varied_by_fit(const_cast<Project&>(*project));  // only read
    for (const auto& slot : parameter_slots(*project))
        if (names.contains(slot.unique_name)) fitted.insert(slot.parameter);
    for (std::size_t i = 0; i < varied.size(); ++i)
        varied[i] = fitted.contains(parameters[i]) ||
                    (!project->fit_result.members_recorded && parameters[i]->start_value.get().has_value());
    return varied;
}

void drop_fit_results(const std::vector<Parameter*>& parameters, const std::vector<bool>& varied) {
    const bool fitted = std::ranges::find(varied, true) != varied.end();
    for (std::size_t i = 0; i < parameters.size(); ++i) {
        Parameter& parameter = *parameters[i];
        // A value tied to a fitted one got its uncertainty from the fit too.
        const bool follows = parameter.dependence != Dependence::Independent &&
                             (fitted || !parameter.start_uncertainty.get().is_none());
        if (varied[i] || follows) parameter.uncertainty = Uncertainty::none();
        detail::clear_undefined_uncertainty(parameter);
        detail::clear_fit_start(parameter, varied[i]);
    }
}
}  // namespace

void drop_fit_results(ExperimentBase& copy, const ExperimentBase& original, const Project* project) {
    clear_fit_share(copy);
    drop_fit_results(copy.parameters(), project != nullptr ? varied_in(project, original, project->experiments)
                                                           : std::vector<bool>(copy.parameters().size()));
    // The intensities have no place in the list, and only a fit gives them an uncertainty or a start.
    copy.extracted_intensities_before_fit.reset();
    if (project == nullptr || !project->fit_result.held()) return;
    for (const auto& row : copy.extracted_intensities) {
        row->f_squared.uncertainty = Uncertainty::none();
        detail::clear_fit_start(row->f_squared, true);
    }
}

void drop_fit_results(Structure& copy, const Structure& original, const Project* project) {
    drop_fit_results(copy.parameters(), project != nullptr ? varied_in(project, original, project->structures)
                                                           : std::vector<bool>(copy.parameters().size()));
}

std::vector<ItemVec<FitParameterCorrelation>::Ptr> numbered_correlations(
    const std::vector<FitParameterCorrelation>& pairs) {
    std::vector<ItemVec<FitParameterCorrelation>::Ptr> rows;
    rows.reserve(pairs.size());
    std::set<std::string> taken;
    std::size_t next = 0;
    for (const FitParameterCorrelation& pair : pairs) {
        auto row = std::make_shared<FitParameterCorrelation>(pair);
        if (row->id.value().empty() || taken.contains(row->id.value())) {
            std::string fresh;
            do {
                fresh = std::to_string(++next);
            } while (taken.contains(fresh));
            row->id = fresh;
        }
        taken.insert(row->id.value());
        rows.push_back(std::move(row));
    }
    return rows;
}

void hold_template_rows(FitResultRecord& record, const std::vector<FitParameterCorrelation>& template_rows,
                        const std::vector<FitParameterCorrelation>& rows, const std::string& template_file) {
    std::map<std::string, std::vector<std::shared_ptr<const FitParameterCorrelation>>> read;
    for (const FitParameterCorrelation& row : rows) {
        const std::string& file = row.file_path.value();
        if (!file.empty() && file != template_file && !record.scan_results.contains(file)) {
            read[file].push_back(std::make_shared<const FitParameterCorrelation>(row));
        }
    }
    for (auto& [file, kept] : read) {
        auto bundle = std::make_shared<ScanFileResult>();
        bundle->read_rows = std::move(kept);
        record.scan_results.emplace(file, std::move(bundle));
    }
    std::vector<ItemVec<FitParameterCorrelation>::Ptr> loop;
    loop.reserve(template_rows.size());
    for (const FitParameterCorrelation& row : template_rows) {
        loop.push_back(std::make_shared<FitParameterCorrelation>(row));
    }
    record.correlations.assign(std::move(loop));
}

void clear_fit_result(Project& project) {
    const std::set<const Parameter*> fitted = detail::fitted_parameters(project);  // the list goes with the record
    detail::clear_fit_record(project);
    detail::clear_undefined_uncertainties(project);
    detail::clear_fit_starts(project, fitted);
}

static void save_project_impl(const Project& project, const std::string& directory,
                              std::vector<std::string>* migrated_results,
                              SaveFor purpose = SaveFor::Project) {
    // Edi's writer body is RETIRED — edi does not write, it asks crysta to: every structure, every
    // validation, the staging and the atomic publish are crysta's writer's own.
    // Review r63 F-b: refuse a datablock name carrying a reserved fit-identity delimiter BEFORE
    // any conversion or write — `.`, `[` and `]` are structural in the shared `_fit_parameter`
    // id grammar (`<exp>.<label>`, `<exp>.background[<i>]`), so a name containing them would
    // make its parameters unaddressable. Input validation, the one thing this shell owns;
    // serialization stays crysta's.
    const auto refuse_reserved_name = [](const std::string& name, const char* role) {
        if (name.find_first_of(".[]") != std::string::npos) {
            throw IoError(std::string(role) + " datablock name '" + detail::printable_id(name) +
                          "' carries a reserved identity delimiter ('.', '[' or ']'): the "
                          "shared fit-parameter id grammar cannot address its parameters");
        }
    };
    for (const auto& structure : project.structures) {
        refuse_reserved_name(structure->name, "structure");
    }
    for (const auto& experiment_item : project.experiments) {
        refuse_reserved_name(experiment_item->name, "experiment");
    }
    try {
        detail::check_mode_amplitude_save(project);
        // Whether the rows are of the scan's folder is asked where the project is: read from another place, two
        // spellings of one folder may part.
        const std::string& base = link_folder(project);
        const std::string& data = project.sequential_fit.data_dir;
        std::error_code apart;
        const bool moves = !base.empty() && project.sequential_fit.declared() &&
                           linked_scan_experiment(project) == nullptr &&
                           !std::filesystem::equivalent(base, directory, apart) &&
                           scan_results_name(project.path.empty() ? base : project.path, base, data);
        save_project_via_crysta(project, directory, nullptr, migrated_results, purpose);
        if (moves) {
            for (std::string& file :
                 move_scan_results(directory, detail::relinked_scan_folder(base, data, directory)))
                if (migrated_results != nullptr && std::ranges::find(*migrated_results, file) == migrated_results->end())
                    migrated_results->push_back(std::move(file));
        }
    } catch (const IoError&) {  // a coded refusal (a ValidationError) keeps its codes
        throw;
    } catch (const std::exception& error) {
        throw IoError(error.what());
    }
}

void save_project(const Project& project, const std::string& directory) {
    require_same_place(project);
    save_project_impl(project, directory, nullptr);
}

void save_project_copy(const Project& project, const std::string& directory) {
    save_project_impl(project, directory, nullptr, SaveFor::Copy);
}

void save_project_as(Project& project, const std::string& directory) {
    std::vector<std::string> migrated_results;
    save_project_as(project, directory, migrated_results);
}

void save_project_as(Project& project, const std::string& directory,
                     std::vector<std::string>& migrated_results) {
    require_same_place(project);
    const std::string previous = project.metadata.last_modified;
    project.metadata.update_last_modified();
    try {
        save_project_impl(project, directory, &migrated_results);
    } catch (...) {
        project.metadata.last_modified = previous;
        throw;
    }
    adopt_save_location(project, directory);
    project.link()->saved_scan_names.reset();
}


namespace {

// What a save wrote to `directory`, read as a reopen reads it, a project still being built included. The reopen's
// warnings were the save's own concern.
Project read_saved_project(const std::string& directory) {
    auto saved=load_project_folder(directory, [](const std::string&) {}, ProjectLoadPolicy::SavedValues);
    // Adopt/compare the same completed relation values as the calculation, not
    // separately rounded redundant tokens of tied/dependent parameters.
    // Independent values and every saved uncertainty still come from the file.
    complete_relations(saved);
    return saved;
}

}  // namespace

bool adopt_saved_values(Project& project, const std::string& directory) {
    return adopt_values(project, read_saved_project(directory));
}

// The uncertainty `saved` gives the same parameter, taken by `parameter`: a free value's whole, its number or its state,
// as a reopened project has it; a fixed value's digits alone, since it is written bare and its file cannot say what the
// open project still knows (ADR-0152). What a constraint sets is written with its own; a number written `v()`, as its
// source without one is, follows from nothing any more.
bool take_saved_uncertainty(Parameter& parameter, const Parameter& saved) {
    const Uncertainty &mine = parameter.uncertainty.get(), &its = saved.uncertainty.get();
    const bool constrained = parameter.dependence == Dependence::Constrained && saved.dependence == Dependence::Constrained;
    if (mine == its || !((parameter.free.get() && saved.free.get()) || constrained || (mine.is_known() && its.is_known()))) return false;
    parameter.uncertainty = constrained && mine.is_known() && its.is_unknown() ? Uncertainty::none() : its;
    return true;
}

bool adopt_values(Project& project, const Project& saved) {
    // Every bank's values round like any other's, a bank whose background estimate is due included; its estimate is
    // not run (ADR-0040).
    bool changed = false;
    std::map<std::string, const Parameter*> held;
    for (const auto& slot : parameter_slots(saved)) {
        held.emplace(slot.unique_name, slot.parameter);
    }
    std::vector<Uncertainty> before;
    for (const auto& slot : parameter_slots(project)) {
        before.push_back(slot.parameter->uncertainty.get());
        const auto found = held.find(slot.unique_name);
        if (found == held.end()) {
            continue;
        }
        Parameter& parameter = *slot.parameter;
        if (parameter.value != found->second->value.get()) {
            parameter.value = found->second->value.get();
            changed = true;
        }
        // Without its uncertainty in the file, a fitted value that was fixed has only its text to say its digits.
        if (!found->second->given.empty()) parameter.given = found->second->given;
        (void)take_saved_uncertainty(parameter, *found->second);
    }
    // And the fit's own list the digits written; which parameters it names never changes.
    for (const auto& row : project.fit_result.members) {
        const FittedParameter* stored = saved.fit_result.member(row->unique_name.value());
        if (stored == nullptr) continue;
        if (row->value.get() != stored->value.get()) {
            row->value = stored->value.get();
            changed = true;
        }
        const Uncertainty& written_su = stored->uncertainty.get();
        if (row->uncertainty.get().is_unknown() == written_su.is_unknown() && row->uncertainty.get() != written_su) {
            row->uncertainty = written_su;
            changed = true;
        }
    }
    // A Mode-based structure's values come with the family text that gives them (follow_mode_amplitudes): the file's
    // is taken with them, so the two still agree.
    for (const auto& structure : project.structures) {
        if (structure->mode_amplitudes.empty()) continue;
        for (const auto& stored : saved.structures) {
            if (stored->name.value() != structure->name.value()) {
                continue;
            }
            const auto& from = *stored->magnetic;
            if (from.kept_iso == structure->magnetic->kept_iso &&
                from.mode_family_refused == structure->magnetic->mode_family_refused &&
                from.mode_family_matrix == structure->magnetic->mode_family_matrix &&
                from.mode_family_cell == structure->magnetic->mode_family_cell) {
                continue;
            }
            structure->magnetic.modify([&from](MagneticDescription& magnetic) {
                magnetic.kept_iso = from.kept_iso;
                magnetic.mode_family_refused = from.mode_family_refused;
                magnetic.mode_family_matrix = from.mode_family_matrix;
                magnetic.mode_family_cell = from.mode_family_cell;
            });
            changed = true;
        }
    }
    // The extracted intensities take the values their file holds too (edi ADR-0114), row for row.
    for (const auto& experiment : project.experiments) {
        for (const auto& stored : saved.experiments) {
            if (stored->name.value() != experiment->name.value() ||
                stored->extracted_intensities.size() != experiment->extracted_intensities.size()) {
                continue;
            }
            for (std::size_t i = 0; i < experiment->extracted_intensities.size(); ++i) {
                ExtractedIntensity& row = *experiment->extracted_intensities[i];
                const ExtractedIntensity& file = *stored->extracted_intensities[i];
                if (row.structure_id.value() != file.structure_id.value() || row.index_h.get() != file.index_h.get() ||
                    row.index_k.get() != file.index_k.get() || row.index_l.get() != file.index_l.get()) {
                    continue;
                }
                if (row.f_squared.value != file.f_squared.value.get()) {
                    row.f_squared.value = file.f_squared.value.get();
                    changed = true;
                }
                changed = take_saved_uncertainty(row.f_squared, file.f_squared) || changed;
            }
        }
    }
    // An auto background's record of its points follows the rounded values the file holds, so the saved points are
    // still the estimate's (ADR-0040) and a changed setting estimates again rather than refusing them as edited.
    for (const auto& experiment : project.experiments) {
        for (const auto& stored : saved.experiments) {
            if (stored->name.value() == experiment->name.value() &&
                (experiment->background_estimate_inputs != stored->background_estimate_inputs ||
                 experiment->background_estimate_points != stored->background_estimate_points)) {
                experiment->background_estimate_inputs = stored->background_estimate_inputs;
                experiment->background_estimate_points = stored->background_estimate_points;
                changed = true;
            }
        }
    }
    // A time-of-flight bank angle is a setting, not a fit parameter: the project takes the digits its file holds.
    for (const auto& experiment : project.experiments) {
        for (const auto& stored : saved.experiments) {
            Parameter& bank = experiment->instrument.setup_twotheta_bank;
            const double written = stored->instrument.setup_twotheta_bank.value.get();
            if (stored->name.value() == experiment->name.value() && bank.value.get() != written) {
                bank.value = written;
                changed = true;
            }
        }
    }
    // The correlation rows a save wrote, by their two parameters and file, take the saved coefficients. A scan's
    // template then reads its pairs from those rows, as a reopened project does, not from its fit's table.
    using RowKey = std::tuple<std::string, std::string, std::string>;
    const auto key_of = [](const FitParameterCorrelation& row) {
        return RowKey{row.parameter_unique_name_i.value(), row.parameter_unique_name_j.value(), row.file_path.value()};
    };
    std::map<RowKey, double> written;
    for (const auto& row : saved.fit_result.correlations) {
        written.emplace(key_of(*row), row->correlation.get());
    }
    // Assigned once: replacing one row at a time copies and checks the whole table each time, minutes for the
    // correlations of a few hundred free parameters.
    std::vector<ItemVec<FitParameterCorrelation>::Ptr> rows(project.fit_result.correlations.begin(),
                                                            project.fit_result.correlations.end());
    bool rows_changed = false;
    for (auto& row : rows) {
        const auto found = written.find(key_of(*row));
        if (found != written.end() && row->correlation.get() != found->second) {
            auto adopted = std::make_shared<FitParameterCorrelation>(*row);
            adopted->correlation = found->second;
            row = std::move(adopted);
            rows_changed = true;
        }
    }
    if (rows_changed) {
        project.fit_result.correlations.assign(std::move(rows));
        changed = true;
    }
    for (const auto& [key, coefficient] : written) {
        const auto table = project.fit_result.scan_results.find(std::get<2>(key));
        if (!std::get<2>(key).empty() && table != project.fit_result.scan_results.end() && table->second &&
            table->second->correlations) {
            project.fit_result.scan_results.erase(table);
            changed = true;
        }
    }
    // The fit's agreement records the save recomputed from the rounded values: each bank's, its phases' and every
    // bank's together.
    for (const auto& experiment : project.experiments) {
        for (const auto& stored : saved.experiments) {
            if (stored->name.value() != experiment->name.value()) {
                continue;
            }
            const auto record = std::tie(experiment->fit_n_data_points, experiment->fit_prof_r_factor,
                                         experiment->fit_prof_wr_factor, experiment->fit_prof_wr_expected,
                                         experiment->fit_prof_cr_factor, experiment->fit_prof_cwr_factor,
                                         experiment->fit_chi_square, experiment->fit_exit_reason);
            const auto kept = std::tie(stored->fit_n_data_points, stored->fit_prof_r_factor,
                                       stored->fit_prof_wr_factor, stored->fit_prof_wr_expected,
                                       stored->fit_prof_cr_factor, stored->fit_prof_cwr_factor,
                                       stored->fit_chi_square, stored->fit_exit_reason);
            if (record != kept) {
                std::tie(experiment->fit_n_data_points, experiment->fit_prof_r_factor, experiment->fit_prof_wr_factor,
                         experiment->fit_prof_wr_expected, experiment->fit_prof_cr_factor,
                         experiment->fit_prof_cwr_factor, experiment->fit_chi_square,
                         experiment->fit_exit_reason) = kept;
                changed = true;
            }
            const std::size_t links = std::min(experiment->linked_structures.size(), stored->linked_structures.size());
            for (std::size_t index = 0; index < links; ++index) {
                LinkedStructure& link = *experiment->linked_structures[index];
                const LinkedStructure& held_link = *stored->linked_structures[index];
                if (link.fit_bragg_r_factor != held_link.fit_bragg_r_factor ||
                    link.fit_f_r_factor != held_link.fit_f_r_factor ||
                    link.fit_magnetic_r_factor != held_link.fit_magnetic_r_factor) {
                    link.fit_bragg_r_factor = held_link.fit_bragg_r_factor;
                    link.fit_f_r_factor = held_link.fit_f_r_factor;
                    link.fit_magnetic_r_factor = held_link.fit_magnetic_r_factor;
                    changed = true;
                }
            }
        }
    }
    FitResultRecord& result = project.fit_result;
    const FitResultRecord& kept = saved.fit_result;
    const auto pooled = std::tie(result.prof_wr_factor, result.prof_r_factor, result.prof_wr_expected,
                                 result.prof_cr_factor, result.prof_cwr_factor, result.reduced_chi_square,
                                 result.objective_value, result.n_data_points, result.degrees_of_freedom);
    const auto pooled_kept = std::tie(kept.prof_wr_factor, kept.prof_r_factor, kept.prof_wr_expected, kept.prof_cr_factor,
                                      kept.prof_cwr_factor, kept.reduced_chi_square, kept.objective_value,
                                      kept.n_data_points, kept.degrees_of_freedom);
    if (!result.result_kind.empty() && pooled != pooled_kept) {
        std::tie(result.prof_wr_factor, result.prof_r_factor, result.prof_wr_expected, result.prof_cr_factor,
                 result.prof_cwr_factor, result.reduced_chi_square, result.objective_value, result.n_data_points,
                 result.degrees_of_freedom) = pooled_kept;
        changed = true;
    }
    // A checksum the saved copy recorded for a linked file (an archive's, ADR-0069) is taken too: the project's text
    // holds one only for a collection's file, so the next archive write keeps the file first written.
    for (const auto& experiment : project.experiments) {
        if (!experiment->data_digest.empty() || !experiment->collection_id.empty() || experiment->data_path.empty())
            continue;
        for (const auto& other : saved.experiments) {
            if (other->name == experiment->name && !other->data_digest.empty()) {
                experiment->data_digest = std::string(other->data_digest);
                break;
            }
        }
    }
    // A dependent's uncertainty follows from its sources' and the correlations, taken above.
    follow_dependent_uncertainties(project);
    changed = changed || !std::ranges::equal(parameter_slots(project), before, [](const auto& slot, const Uncertainty& was) {
        return slot.parameter->uncertainty.get() == was;
    });
    return changed;
}

namespace {

// Every field a save's recalculation rewrites, of `project` and, beside it, the same field of `other`, a copy of the
// same project: the fit's agreement records, each bank's calculated columns and each structure's geometry.
template <class Visit>
void calculation_fields(Project& project, const Project& other, Visit&& visit) {
    visit(project.fit_result.success, other.fit_result.success);
    visit(project.fit_result.message, other.fit_result.message);
    visit(project.fit_result.exit_reason, other.fit_result.exit_reason);
    visit(project.fit_result.stopping_rule, other.fit_result.stopping_rule);
    visit(project.fit_result.stopping_value, other.fit_result.stopping_value);
    visit(project.fit_result.prof_wr_factor, other.fit_result.prof_wr_factor);
    visit(project.fit_result.prof_r_factor, other.fit_result.prof_r_factor);
    visit(project.fit_result.prof_wr_expected, other.fit_result.prof_wr_expected);
    visit(project.fit_result.prof_cr_factor, other.fit_result.prof_cr_factor);
    visit(project.fit_result.prof_cwr_factor, other.fit_result.prof_cwr_factor);
    visit(project.fit_result.reduced_chi_square, other.fit_result.reduced_chi_square);
    visit(project.fit_result.objective_value, other.fit_result.objective_value);
    visit(project.fit_result.n_data_points, other.fit_result.n_data_points);
    visit(project.fit_result.degrees_of_freedom, other.fit_result.degrees_of_freedom);
    for (std::size_t e = 0; e < project.experiments.size() && e < other.experiments.size(); ++e) {
        auto& experiment = *project.experiments[e];
        const auto& same = *other.experiments[e];
        visit(experiment.fit_n_data_points, same.fit_n_data_points);
        visit(experiment.fit_prof_r_factor, same.fit_prof_r_factor);
        visit(experiment.fit_prof_wr_factor, same.fit_prof_wr_factor);
        visit(experiment.fit_prof_wr_expected, same.fit_prof_wr_expected);
        visit(experiment.fit_prof_cr_factor, same.fit_prof_cr_factor);
        visit(experiment.fit_prof_cwr_factor, same.fit_prof_cwr_factor);
        visit(experiment.fit_chi_square, same.fit_chi_square);
        visit(experiment.fit_exit_reason, same.fit_exit_reason);
        for (std::size_t l = 0; l < experiment.linked_structures.size() && l < same.linked_structures.size(); ++l) {
            auto& link = *experiment.linked_structures[l];
            const auto& held = *same.linked_structures[l];
            visit(link.fit_bragg_r_factor, held.fit_bragg_r_factor);
            visit(link.fit_f_r_factor, held.fit_f_r_factor);
            visit(link.fit_magnetic_r_factor, held.fit_magnetic_r_factor);
        }
        if (experiment.data.has_value() && same.data.has_value()) {
            PdDataBase& data = *experiment.data;
            const PdDataBase& from = *same.data;
            visit(data.d_spacing, from.d_spacing);
            visit(data.intensity_calc, from.intensity_calc);
            visit(data.intensity_bkg, from.intensity_bkg);
            visit(data.calc_status, from.calc_status);
            visit(data.component_intensities_net, from.component_intensities_net);
            visit(data.component_intensities_magnetic, from.component_intensities_magnetic);
            visit(data.component_intensities_nuclear, from.component_intensities_nuclear);
            visit(data.component_order, from.component_order);
            visit(data.residual, from.residual);
            visit(data.negative_roughness, from.negative_roughness);
            visit(data.warnings, from.warnings);
        }
        if (experiment.reflections.has_value() && same.reflections.has_value()) {
            ReflnDataBase& reflections = *experiment.reflections;
            const ReflnDataBase& from = *same.reflections;
            visit(reflections.d_spacing, from.d_spacing);
            visit(reflections.sin_theta_over_lambda, from.sin_theta_over_lambda);
            visit(reflections.intensity_calc, from.intensity_calc);
            visit(reflections.generated_index_h, from.generated_index_h);
            visit(reflections.generated_index_k, from.generated_index_k);
            visit(reflections.generated_index_l, from.generated_index_l);
        }
        visit(experiment.refln, same.refln);
        visit(experiment.computed_source, same.computed_source);
        visit(experiment.carried_calculation, same.carried_calculation);
    }
    for (std::size_t s = 0; s < project.structures.size() && s < other.structures.size(); ++s) {
        visit(project.structures[s]->geometry, other.structures[s]->geometry);
        visit(project.structures[s]->geometry_source, other.structures[s]->geometry_source);
    }
}

// What a save's recalculation rewrites, as it was: every one of those fields as a step that puts it back.
std::vector<std::function<void()>> hold_calculation(Project& project) {
    std::vector<std::function<void()>> back;
    calculation_fields(project, project, [&back](auto& field, const auto&) {
        back.emplace_back([&field, value = field] { field = value; });
    });
    return back;
}

// Check the final original files, not a second formatting projection. The
// SavedValues reader preserves the same construction/relations role as adoption.
// The lookup borrows parameter identities from this one readback only.
void require_saved_parameters(const Project& project, const Project& saved) {
    // An optional profile coefficient the project leaves unset is not written, and reading the file
    // gives it the profile's declared default: that slot is the same project, not a new parameter.
    std::set<const Parameter*> defaulted;
    for (const auto& experiment : project.experiments) {
        const auto found = std::find_if(saved.experiments.begin(), saved.experiments.end(),
            [&experiment](const auto& held) { return held->name.value() == experiment->name.value(); });
        if (found == saved.experiments.end()) continue;
        for (const auto member : PeakBase::optional_parameter_members) {
            const auto& read = (*found)->peak.*member;
            if (read && !(experiment->peak.*member)) defaulted.insert(&*read);
        }
        // The line shifts too: reading the file gives an absent one at 0, fixed.
        for (const auto member : {&InstrumentBase::calib_sample_displacement, &InstrumentBase::calib_sample_transparency}) {
            const auto& read = (*found)->instrument.*member;
            if (read && !(experiment->instrument.*member) && !read->free.get() && read->value.get() == 0.0) {
                defaulted.insert(&*read);
            }
        }
    }
    std::map<std::string, const Parameter*> written;
    for (const auto& slot : parameter_slots(saved)) {
        if (defaulted.contains(slot.parameter)) continue;
        if (!written.emplace(slot.unique_name, slot.parameter).second) {
            throw IoError("saved parameter identity is ambiguous: " + slot.unique_name);
        }
    }
    // A sample displacement or transparency fixed at zero is not written (absent reads as zero), so
    // the file holds the same project without that slot.
    std::set<const Parameter*> unwritten;
    for (const auto& experiment : project.experiments) {
        const auto found = std::find_if(saved.experiments.begin(), saved.experiments.end(),
            [&experiment](const auto& held) { return held->name.value() == experiment->name.value(); });
        if (found == saved.experiments.end()) continue;
        for (const auto member : {&InstrumentBase::calib_sample_displacement, &InstrumentBase::calib_sample_transparency}) {
            const auto& held = experiment->instrument.*member;
            if (held && !((*found)->instrument.*member) && !held->free.get() && held->value.get() == 0.0) {
                unwritten.insert(&*held);
            }
        }
    }
    // A phase with no size or strain model and its isotropic terms at 0 and fixed has no row in the file (the sparse
    // writer, ADR-0129), so its row's parameters are not written either.
    for (const auto& experiment : project.experiments) {
        for (const auto& row : experiment->sample_broadening) {
            if (row_written(*row)) continue;
            unwritten.insert({&row->size_mixing, &row->strain_mixing});
            for (const auto term : kIsotropicTerms) unwritten.insert(&((*row).*term));
        }
    }
    auto current = parameter_slots(project);
    std::erase_if(current, [&unwritten](const auto& slot) { return unwritten.contains(slot.parameter); });
    if (current.size() != written.size()) {
        // Name one parameter only one side has, so the difference can be found.
        std::string differing;
        std::set<std::string> held;
        for (const auto& slot : current) {
            held.insert(slot.unique_name);
            if (differing.empty() && !written.contains(slot.unique_name)) differing = slot.unique_name + " is not written";
        }
        for (const auto& [name, parameter] : written) {
            if (differing.empty() && !held.contains(name)) differing = name + " is written but not held";
        }
        throw IoError("the final saved parameter list differs from the adopted project" +
                      (differing.empty() ? std::string() : ": " + differing));
    }
    // A fixed value is written bare, so its file cannot say what the open project still knows of it, nor what a
    // dependent has from it.
    const bool unsaid = std::ranges::any_of(current, [&written](const auto& slot) {
        const auto found = written.find(slot.unique_name);
        return found != written.end() && slot.parameter->dependence == Dependence::Independent && !slot.parameter->free.get() &&
               !slot.parameter->uncertainty.get().is_none() && found->second->uncertainty.get().is_none();
    });
    for (const auto& slot : current) {
        const auto found = written.find(slot.unique_name);
        const auto differs = [unsaid](const Parameter& held_here, const Parameter& in_file) {
            const Uncertainty &mine = held_here.uncertainty.get(), &its = in_file.uncertainty.get();
            return mine != its && (held_here.free.get() || !its.is_none()) &&
                   (!unsaid || held_here.dependence == Dependence::Independent);
        };
        if (found == written.end() || slot.parameter->value.get() != found->second->value.get() ||
            differs(*slot.parameter, *found->second)) {
            throw IoError("the final saved value or uncertainty differs from the adopted project: " +
                          slot.unique_name);
        }
    }
    for (const auto& experiment : project.experiments) {
        const auto found = std::find_if(saved.experiments.begin(), saved.experiments.end(),
            [&experiment](const auto& held) { return held->name.value() == experiment->name.value(); });
        if (found == saved.experiments.end() || experiment->instrument.setup_twotheta_bank.value.get() !=
            (*found)->instrument.setup_twotheta_bank.value.get()) {
            throw IoError("the final saved bank angle differs from the adopted project: " +
                          experiment->name.value());
        }
    }
}

}  // namespace

void adopt_settled_project(Project& project, const Project& settled) {
    // The settled copy's calculation sources name the copy's own collections and records, so `project` takes the
    // values and is then stamped current against its own; a calculation the copy did not hold current keeps the
    // source `project` already had.
    std::vector<bool> computed;
    std::vector<std::shared_ptr<const detail::ComputedSource>> computed_before;
    for (std::size_t e = 0; e < settled.experiments.size(); ++e) {
        computed.push_back(settled.experiments[e]->computed_current());
        computed_before.push_back(e < project.experiments.size() ? project.experiments[e]->computed_source : nullptr);
    }
    std::vector<bool> geometry;
    std::vector<std::shared_ptr<const detail::GeometrySource>> geometry_before;
    for (std::size_t s = 0; s < settled.structures.size(); ++s) {
        geometry.push_back(settled.structures[s]->geometry_current());
        geometry_before.push_back(s < project.structures.size() ? project.structures[s]->geometry_source : nullptr);
    }
    adopt_values(project, settled);
    calculation_fields(project, settled, [](auto& field, const auto& value) { field = value; });
    for (std::size_t e = 0; e < project.experiments.size() && e < computed.size(); ++e)
        if (!computed[e]) project.experiments[e]->computed_source = computed_before[e];
    for (std::size_t s = 0; s < project.structures.size() && s < geometry.size(); ++s)
        if (!geometry[s]) project.structures[s]->geometry_source = geometry_before[s];
    mark_calculation_current(project, computed, geometry);
    project.link()->digits = settled.link()->digits;
}

namespace {

// The second write can spell a value differently from the first: a dependent whose s.u. the first file held reads
// back undefined once no fitted parameter moves it (crysta's rule), and an undefined s.u. is written bare, which
// reads back as a fixed value's. The project takes what the final files hold, and they are written once more if
// that changed anything, so the open project and its files agree.
void settle_saved_values(Project& project, const std::function<Project()>& read, const std::function<void()>& write) {
    if (adopt_values(project, read())) write();
}

// The save sequence after its first write, over files that `read` reads back and `write` writes again.
bool settle_save(Project& project, const std::function<Project()>& read, const std::function<void()>& write) {
    // edi ADR-0052: the save sequence after its first write. The project takes what its files hold; one holding
    // results, calculated here or read from its file, is calculated again from those values and written once more, so
    // its calculated pattern and R factors describe the values beside them.
    // A project still being built (no structure yet, or an experiment without data) is read back too: its values are
    // adopted like any other's. A save that cannot be read back is a failed save.
    const bool changed = adopt_values(project, read());
    // A calculation made here, current or stale, is known by its source as well as by its values: one that was not a
    // result is held calculated with no values, and its records still need the refresh below.
    const bool calculated = std::any_of(project.experiments.begin(), project.experiments.end(), [](const auto& item) {
        return item->carried_calculation || item->computed_source != nullptr ||
               (item->data.has_value() && !item->data->intensity_calc.empty()) ||
               (item->reflections.has_value() && !item->reflections->intensity_calc.empty());
    });
    if (!calculated) {
        // Written once more from the values it took, so what a save derives from them (weight fractions, the
        // isotropic mirror of an anisotropic ADP) is derived from what the files hold, and the next save writes the
        // same bytes.
        if (changed) {
            write();
            settle_saved_values(project, read, write);
            require_saved_parameters(project, read());
        }
        note_written_digits(project);
        return changed;
    }
    // Calculated again with its due background estimates deferred (ADR-0040): every other bank's results describe its
    // rounded values, in the open project and in the file, and a due bank keeps and writes its own points.
    const std::vector<std::function<void()>> before = hold_calculation(project);
    try {
        {
            const std::shared_ptr<void> known = hold_known_warnings(project);
            project.refresh_calculated_pattern(DueEstimates::Defer);
        }
        // A new fit's figures settle with its results files, which are written next. A later save leaves those files, so
        // it leaves the figures of an outdated fit too, of one nothing says to be current, and those of independent fits
        // (ADR-0026, ADR-0152).
        if (detail::FitRecordLater::pending() || (project.fit_result.scope != "independent" && fit_known_current(project)))
            refresh_agreement_records(project);
        write();
        settle_saved_values(project, read, write);
        require_saved_parameters(project, read());
    } catch (...) {
        // The recalculation, the records or the second write refused: the project holds what the first write
        // left, the values it took with the results and records that write carried, and the save fails.
        for (const auto& step : before) {
            step();
        }
        throw;
    }
    note_written_digits(project);
    return changed;
}

}  // namespace

bool adopt_saved_project(Project& project, const std::string& directory, std::vector<std::string>* rewritten) {
    return settle_save(
        project, [&directory] { return read_saved_project(directory); },
        [&project, &directory, rewritten] {
            // A later write can update a carried file too (a scan's run record names the template it wrote), and the
            // caller's check of the carried files has to know.
            std::vector<std::string> changed;
            save_project_impl(project, directory, &changed);
            if (rewritten != nullptr) rewritten->insert(rewritten->end(), changed.begin(), changed.end());
        });
}

// ----: the text a save writes ------------------------------------------

namespace {

// A save of the project into a fresh scratch directory, removed when this object goes.
class ScratchSave {
   public:
    // A read of the scratch save is as complete as the project (one still being built has no structure or experiment
    // yet), and a scan's data files are read where the project's are.
    // A save whose values go into the open project is SaveFor::Project, one only shown or compared SaveFor::Text.
    ScratchSave(const Project& project, SaveFor purpose)
        : purpose_(purpose), whole_(!project.structures.empty() && !project.experiments.empty()),
          data_root_(project.scan_data_root.empty() ? project.path : project.scan_data_root) {
        std::random_device random;
        for (int attempt = 0; root_.empty(); ++attempt) {
            const fs::path candidate =
                fs::temp_directory_path() / ("edi-block-text-" + std::to_string(random()));
            if (fs::create_directory(candidate)) {
                root_ = candidate;
            } else if (attempt == 16) {
                throw IoError("cannot create a scratch directory under " +
                              fs::temp_directory_path().string());
            }
        }
        // The save starts from a source holding only the project record. Seeded from the project's own
        // directory it would copy every file there, a scan's data included, to write a few small texts.
        const fs::path source = root_ / "source";
        try {
            fs::create_directories(source);
            if (!project.path.empty()) {
                std::error_code absent;
                fs::copy_file(fs::path(project.path) / "project.edi", source / "project.edi", absent);
                link_scan_files(project, source);
            }
            write(project);
        } catch (...) {
            // No destructor runs for an object that was not made.
            std::error_code ignored;
            fs::remove_all(root_, ignored);
            throw;
        }
    }
    // The project itself, not a copy: a copy is never calculated, so its computed columns and categories would be left
    // out of the texts. Its files come from the source folder, with no scan data, through the writer a save delegates
    // to (save_project).
    void write(const Project& project) {
        const std::string from = (root_ / "source").string();
        try {
            save_project_via_crysta(project, (root_ / "project").string(), &from, nullptr, purpose_);
        } catch (const IoError&) {
            throw;
        } catch (const std::exception& error) {
            throw IoError(error.what());
        }
    }
    ~ScratchSave() {
        std::error_code ignored;
        fs::remove_all(root_, ignored);
    }
    ScratchSave(const ScratchSave&) = delete;
    ScratchSave& operator=(const ScratchSave&) = delete;

    // The written file's text, or empty when the writer wrote no such file.
    std::string text(const std::string& relative) const {
        const fs::path path = root_ / "project" / relative;
        return fs::is_regular_file(path) ? read_file(path.string()) : std::string();
    }

    // The saved project with the file at `relative` holding `text`, read back as an open reads it. The
    // report's settings file may be one the save did not write, as the project stated none yet.
    Project load_with(const PreparedTextEdit& prepared, const std::string& text,
                      const WarningSink& on_warning) const {
        const fs::path path = root_ / "project" / prepared.relative;
        fs::create_directories(path.parent_path());
        detail::replace_file((root_ / "project").string(), path.string(), text);
        return load(prepared, on_warning);
    }

    // What the scratch save holds, as adopting a save reads it (read_saved_project).
    Project saved_values() const {
        Project saved = read(ProjectLoadPolicy::SavedValues, nullptr, {});
        complete_relations(saved);
        return saved;
    }

    Project load(const PreparedTextEdit& prepared, const WarningSink& on_warning) const {
        // A project still being built reads with the construction role, which keeps reference integrity.
        return read(whole_ ? ProjectLoadPolicy::Complete : ProjectLoadPolicy::Construction, &prepared, on_warning);
    }

   private:
    // A scan whose data files lie in the project folder itself is written only where its files are found. The source
    // gets the files themselves, as links or, on another disk, copies: never a stand-in without their measurements.
    static void link_scan_files(const Project& project, const fs::path& source) {
        if (!project.sequential_fit.declared() || !project.scan_data_root.empty()) return;
        const fs::path folder = fs::absolute(project.path).lexically_normal();
        const fs::path data = (folder / project.sequential_fit.data_dir).lexically_normal();
        if (data.lexically_relative(folder) != ".") return;
        // A series in one HDF5 file lists its points; its file is the linked one.
        const BraggPdExperiment* series = hdf5_series_experiment(project);
        const std::vector<std::string> names =
            series ? std::vector<std::string>{series->data_path} : scan_data_files(scan_datasets(project));
        for (const std::string& name : names) {
            // The project record, which the pattern may select too, is there already.
            if (fs::path(name).has_parent_path() || !fs::is_regular_file(folder / name) || fs::exists(source / name)) {
                continue;
            }
            const fs::path file = fs::canonical(folder / name);
            std::error_code other_disk;
            fs::create_hard_link(file, source / name, other_disk);
            if (other_disk) fs::copy_file(file, source / name);
        }
    }

    Project read(ProjectLoadPolicy policy, const PreparedTextEdit* prepared, const WarningSink& on_warning) const {
        // A refusal or a warning names the project's own file, never the scratch folder.
        const std::string folder = (root_ / "project").string() + "/";
        const std::string named = "project " + (root_ / "project").string() + ": ";
        const auto local = [&folder, &named](std::string message) {
            if (message.starts_with(named)) message.erase(0, named.size());
            for (std::size_t at = message.find(folder); at != std::string::npos; at = message.find(folder, at)) {
                message.erase(at, folder.size());
            }
            return message;
        };
        // A sourced sink set by the caller gets the same text as a plain one, the scratch folder taken out.
        const SourcedWarningSink* outer = sourced_warnings;
        const SourcedWarningSink local_sourced = [outer, &local](const std::string& file, const std::string& message) {
            (*outer)(file, local(message));
        };
        const SourcedWarningsScope scope(outer != nullptr ? &local_sourced : nullptr);
        try {
            return load_project_folder(
                (root_ / "project").string(),
                [&on_warning, &local](const std::string& warning) {
                    if (on_warning) {
                        on_warning(local(warning));
                    }
                },
                policy, false, data_root_, prepared, prepared == nullptr ? std::string() : opened_name(prepared->live));
        } catch (const std::exception& refusal) {
            throw IoError(local(refusal.what()));
        }
    }

    SaveFor purpose_;
    bool whole_;
    std::string data_root_;
    fs::path root_;
};

}  // namespace

void save_settled_project(Project& project, const std::string& directory) {
    {
        ScratchSave scratch(project, SaveFor::Project);
        settle_save(
            project, [&scratch] { return scratch.saved_values(); }, [&scratch, &project] { scratch.write(project); });
    }
    save_project(project, directory);
    remember_project_files(project, directory);
}

void save_copy_in_place(const Project& project, Project& copy, const std::string& directory, bool overwrite,
                        const std::string& advice) {
    // One lock from the look at the files to the write, so no other save, fit or calculation comes between.
    const std::shared_ptr<void> held = lock_project(directory);
    require_same_place(project);  // before anything there is touched
    recover_project_writes(directory);
    if (!overwrite) require_unchanged_files(project, directory, advice);
    try {
        save_settled_project(copy, directory);
    } catch (...) {
        project.link()->files = copy.link()->files;  // what was written before the refusal is edi's own
        throw;
    }
    project.link()->files = copy.link()->files;
}

void save_project_in_place(Project& project, bool overwrite) {
    // On a copy: a save that is refused leaves the project as it was.
    Project candidate = project;
    candidate.metadata.update_last_modified();
    save_copy_in_place(project, candidate, project.path, overwrite, kOverwriteCommand);
    project.metadata.last_modified = candidate.metadata.last_modified;
    adopt_settled_project(project, candidate);
}

std::string keep_fit_beside(const Project& project, const std::string& place, const ChangedElsewhere& refusal,
                            const FitResultBase* outcome) {
    fs::path own = fs::absolute(fs::path(place)).lexically_normal();
    if (own.filename().empty()) own = own.parent_path();
    std::error_code error;
    const std::string name = (fs::is_directory(own, error) ? own.filename() : own.stem()).string() + "-fitted";
    std::string problem = "no free name";
    for (int number = 1; number < 100; ++number) {
        const fs::path beside = own.parent_path() / (number == 1 ? name : name + "-" + std::to_string(number));
        if (fs::exists(fs::symlink_status(beside, error))) continue;  // taken: the next name
        if (!fs::create_directory(beside, error)) {
            if (!error) continue;
            problem = error.message();
            break;
        }
        try {
            Project copy = project;
            const UnsavedCorrelations left_out;
            save_project_as(copy, beside.string());
            std::string table;  // the fit's results files belong to the copy as well
            if (outcome != nullptr) {
                FitResultBase ended = *outcome;
                (void)take_saved_outcome(copy, ended);
                table = detail::FitRecordLater::write_copy(ended, copy);
            }
            return refusal.found() + " The fitted project is kept in " + beside.string() +
                   ". To save it over the changed files instead, run the fit again with --overwrite" +
                   (left_out.note().empty() ? std::string() : ". " + left_out.note()) +
                   (table.empty() ? std::string() : ". " + results_problem_text(table));
        } catch (const std::exception& failed) {
            problem = failed.what();
            // Only an empty folder goes, never a file or a link: a save can fail after the project is written, and the
            // fit is in it then.
#if defined(_WIN32)
            if (fs::is_directory(fs::symlink_status(beside, error))) ::_wrmdir(beside.c_str());
#else
            ::rmdir(beside.c_str());
#endif
            if (const fs::file_status left = fs::symlink_status(beside, error); fs::is_directory(left) || !fs::status_known(left))
                problem += ". The folder " + (fs::is_directory(left) ? beside.string() + " remains" : "may remain at " + beside.string()) +
                           "; the fitted copy in it may be incomplete, check it before you use it.";
            break;
        }
    }
    return std::string(refusal.what()) + ". The fitted project could not be kept beside it either: " + problem;
}

void save_fitted_project(Project& project, FitResultBase& outcome, bool overwrite) {
    try {
        save_project_in_place(project, overwrite);
    } catch (const ChangedElsewhere& refusal) {
        throw IoError(keep_fit_beside(project, project.path, refusal, &outcome));
    }
    (void)take_saved_outcome(project, outcome);
}

namespace {

// The files a save writes, as paths relative to the project directory, in the loader's order.
std::vector<std::string> saved_file_order(const Project& project) {
    std::vector<std::string> files{"project.edi"};
    // ADR-0016: the paths come from the one path decision.
    for (const auto& structure : project.structures) {
        files.push_back(fs::path(entity_path("", "structure", structure->name)).generic_string());
    }
    // ADR-0134: an experiment of several datasets is one file.
    for (const auto& experiment : project.experiments) {
        std::string file = experiment_file(project, experiment->name);
        if (std::ranges::find(files, file) == files.end()) files.push_back(std::move(file));
    }
    files.emplace_back("analysis/analysis.edi");
    // The report's own settings and saved-report rows (ADR-0036 §7), when the project states any.
    files.emplace_back("reports/report.edi");
    return files;
}

// Compare two reads of the writer's representation so rounding on save does not look like a text edit.
bool same_observations(const ExperimentBase& before, const ExperimentBase& after) {
    if (!before.data_path.empty() || !before.collection_id.empty()) return true;
    if (before.calculation_only != after.calculation_only ||
        before.data.has_value() != after.data.has_value() ||
        before.reflections.has_value() != after.reflections.has_value()) return false;
    if (before.data) {
        const auto fields = [](const PdDataBase& data) {
            return std::tie(data.two_theta.get(), data.time_of_flight.get(),
                            data.intensity_meas.get(), data.intensity_meas_su.get());
        };
        return fields(*before.data) == fields(*after.data);
    }
    const auto fields = [](const ReflnDataBase& data) {
        return std::tie(data.index_h.get(), data.index_k.get(), data.index_l.get(),
                        data.intensity_meas.get(), data.intensity_meas_su.get(), data.wavelength.get());
    };
    return !before.reflections || fields(*before.reflections) == fields(*after.reflections);
}

void protect_scan_sources(const SequentialFitConfig& before, const SequentialFitConfig& after) {
    if (!before.declared() && !after.declared()) return;
    const auto refuse = [](const std::string& source) {
        throw IoError("Text cannot change scan measurements at " + source +
                      ". Use the scan controls to select a dataset or load a new scan");
    };
    if (before.data_dir != after.data_dir) refuse("_sequential_fit.data_dir");
    if (before.file_pattern != after.file_pattern) refuse("_sequential_fit.file_pattern");
    if (before.template_file != after.template_file) refuse("_sequential_fit.template_file");
    const auto patterns = [](const SequentialFitConfig& scan) {
        std::map<std::string, std::string> by_bank;
        for (const auto& bank : scan.experiments) {
            by_bank.emplace(KeyTraits<SequentialFitExperiment>::canonical(bank->experiment_id),
                            bank->file_pattern.value());
        }
        return by_bank;
    };
    const auto previous = patterns(before);
    auto edited = patterns(after);
    const auto refuse_bank = [&refuse](const std::string& bank) {
        refuse("_sequential_fit_experiment.file_pattern for experiment '" + bank + "'");
    };
    for (const auto& [bank, pattern] : previous) {
        const auto found = edited.find(bank);
        if (found == edited.end() || found->second != pattern) refuse_bank(bank);
        edited.erase(found);
    }
    if (!edited.empty()) refuse_bank(edited.begin()->first);
}

void protect_experiment_sources(const ExperimentBase& before, const ExperimentBase& after) {
    const std::pair<std::string_view, std::string ExperimentBase::*> fields[] = {
        {"_instrument_file.name", &ExperimentBase::instrument_file_name},
        {"_instrument_file.format", &ExperimentBase::instrument_file_format},
        {"_instrument_file.bank", &ExperimentBase::instrument_file_bank},
        {"_instrument_file.note", &ExperimentBase::instrument_file_note},
        {"_data_source.file_name", &ExperimentBase::data_file},
        {"_data_source.path", &ExperimentBase::data_path},
        {"_data_source.collection_id", &ExperimentBase::collection_id},
        {"_data_source.digest", &ExperimentBase::data_digest},
    };
    for (const auto& [tag, field] : fields) {
        if (before.*field != after.*field)
            throw IoError("Experiment '" + before.name + "': text cannot change " + std::string(tag) +
                          ". Use the instrument or data controls");
    }
    const auto file_item = [](const auto& item) {
        return std::tie(item->id.value(), item->tag.value(), item->value.value());
    };
    if (!std::ranges::equal(before.instrument_file_items, after.instrument_file_items, {}, file_item, file_item))
        throw IoError("Experiment '" + before.name +
                      "': text cannot change _instrument_file_item. Use the instrument controls");
}

void protect_calibration(BraggPdExperiment& held, BraggPdExperiment& before, BraggPdExperiment& after) {
    const auto refuse = [&](std::string_view item) {
        throw IoError("Experiment '" + held.name + "' has a calibrated instrument; text cannot change " +
                      std::string(item));
    };
    const auto laws = [](const BraggPdExperiment& experiment) {
        return std::tie(experiment.peak.gauss_law, experiment.peak.lorentz_law,
                        experiment.peak.resolution_kind, experiment.instrument.calib_d_to_tof_law);
    };
    if (effective_peak_type(before) != effective_peak_type(after) || laws(before) != laws(after))
        refuse("the peak profile or calibration law");
    const auto knot = [](const auto& row) {
        return std::tuple(row->id.value(), row->two_theta.get(), row->d_spacing.get(),
                          row->broad_gauss_fwhm.get(), row->broad_gauss_variance.get(),
                          row->broad_lorentz_fwhm.get(), row->rise_alpha.get(),
                          row->decay_beta.get(), row->centre_shift.get());
    };
    if (!std::ranges::equal(before.peak_table, after.peak_table, {}, knot, knot)) refuse("_instrument_profile_table");
    after.peak_table = held.peak_table;

    const auto parameters = [](BraggPdExperiment& experiment) {
        std::map<std::string_view, Parameter*> by_tag;
        for (Parameter* term : experiment.parameters()) {
            if (term->spec && is_instrument_item(*term->spec) && !is_zero_offset_tag(term->spec->edi_names[0]))
                by_tag.try_emplace(term->spec->edi_names[0], term);
        }
        return by_tag;
    };
    const auto previous = parameters(before);
    const auto edited = parameters(after);
    const bool calibrated_profile = !held.instrument_file_name.empty() || held.peak.resolution_kind == "table";
    for (const auto& [tag, term] : parameters(held)) {
        if (previous.contains(tag) && !edited.contains(tag)) refuse(tag);
    }
    for (const auto& [tag, term] : edited) {
        if (calibrated_profile && !previous.contains(tag)) refuse(tag);
    }
}

void protect_experiment_text_edits(const Project& held, Project& before, Project& after,
                                   std::vector<std::string>* changed_data) {
    protect_scan_sources(before.sequential_fit, after.sequential_fit);
    // The Text tab checks block names before publishing the replacement.
    if (held.experiments.size() != before.experiments.size() || held.experiments.size() != after.experiments.size())
        return;
    for (std::size_t i = 0; i < held.experiments.size(); ++i) {
        auto& current = *held.experiments[i];
        auto& original = *before.experiments[i];
        auto& edited = *after.experiments[i];
        if (current.name != edited.name) continue;
        protect_experiment_sources(original, edited);
        const auto type = [](const BraggPdExperiment& experiment) {
            const auto& declared = experiment.experiment_type;
            return std::tuple(declared.effective_sample_form(), experiment.effective_beam_mode(),
                              declared.effective_radiation_probe(), declared.effective_scattering_type());
        };
        if (type(original) != type(edited)) {
            if (const std::string refusal = experiment_type_refusal(current); !refusal.empty()) throw IoError(refusal);
        }
        if (!can_load_initial_measurements(current) && changed_data != nullptr && !same_observations(original, edited)) {
            changed_data->push_back(current.name.value());
        } else if (!can_load_initial_measurements(current)) {
            if (!same_observations(original, edited))
                throw IoError("Experiment '" + current.name +
                              "' already holds measured data. Create a new experiment to change its observations");
            edited.data = current.data;
            edited.reflections = current.reflections;
            edited.carried_reflections = current.carried_reflections;  // the text's are the last calculation's
            edited.calculation_only = current.calculation_only;
            edited.data_file = current.data_file;
            edited.data_path = current.data_path;
            edited.collection_id = current.collection_id;
            edited.data_digest = current.data_digest;
        }
        if (has_instrument_calibration(current)) protect_calibration(current, original, edited);
    }
}

}  // namespace

namespace {
// Every item `text` gives, scalar items and loop columns, as the reader's tokenizer finds them (several on a line, a loop
// header anywhere), each by its current name in lower case and as often as it is given.
std::vector<std::string> given_item_names(const std::string& text, bool every_name) {
    std::vector<std::string> names;
    for (const Token& token : tokenize(text, "text")) {
        if (is_tag(token)) {
            std::string name = detail::current_edi_name(token.text, every_name);
            name = ascii_lower(std::move(name));
            names.push_back(std::move(name));
        }
    }
    return names;
}

void keep_unedited_mode_values(Structure& edited, const Structure& live, const Structure& saved,
                               const std::vector<std::string>& replaced) {
    bool changed = false;
    for (const auto& row : edited.mode_amplitudes) {
        if (row->type() == "rotational" || std::ranges::find(replaced, row->type()) != replaced.end()) continue;
        const auto same_id = [&row](const auto& item) { return item->id.value() == row->id.value(); };
        const auto old = std::ranges::find_if(live.mode_amplitudes, same_id);
        const auto printed = std::ranges::find_if(saved.mode_amplitudes, same_id);
        if (old == live.mode_amplitudes.end() || printed == saved.mode_amplitudes.end()) continue;

        changed |= keep_text_parameter(row->value, (*old)->value, (*printed)->value);
    }
    if (changed) (void)follow_mode_amplitudes(edited);
}
}  // namespace

std::string project_relative_name(std::string name) {
    std::ranges::replace(name, '\\', '/');
    return name;
}

UnappliedItems unapplied_items(const Project& read, const std::string& given, const std::string& text,
                               const std::string& current, const ModeFamilyTextResult& mode_families) {
    const std::string relative = project_relative_name(given);
    const bool block = relative.starts_with("structures/") || relative.starts_with("experiments/");
    const std::string written =
        relative == "reports/report.edi" ? report_settings_text(read) : ScratchSave(read, SaveFor::Text).text(relative);
    const std::vector<std::string> kept = given_item_names(written, block);
    const std::vector<std::string> held = given_item_names(current, block);
    const auto among = [](const std::vector<std::string>& names, const std::string& name) {
        return std::ranges::find(names, name) != names.end();
    };
    const auto listed = [](const std::vector<UnappliedItem>& items, const UnappliedItem& item) {
        return std::ranges::any_of(items, [&item](const UnappliedItem& other) {
            return other.name == item.name && other.block == item.block;
        });
    };
    UnappliedItems refused;
    // An experiment file of several datasets holds one block per dataset (ADR-0134): an item is repeated only within
    // its own block, and each bank may state the same tags; a bank's items are checked against that bank as written
    // and as held, never against a sibling that states the same tag.
    int block_index = -1;
    std::vector<std::string> bank_kept, bank_held;
    std::set<std::string> seen;
    for (const UnappliedItem& item : text_tag_items(text, block)) {
        if (item.block != block_index) {
            block_index = item.block;
            seen.clear();
            const bool banks = !item.block_name.empty();
            bank_kept = banks ? given_item_names(with_cif2_heading(written, block_section(written, item.block_name)), block) : kept;
            bank_held = banks ? given_item_names(with_cif2_heading(current, block_section(current, item.block_name)), block) : held;
        }
        const std::string& name = item.name;
        // The header's version is the one item a text may repeat, as the reader allows.
        if (!seen.insert(name).second) {
            if (name != "_edi.schema_version" && !listed(refused.repeated, item)) {
                refused.repeated.push_back(item);
            }
            continue;
        }
        // An output the file holds now is kept as it is, though a read nobody calculated writes none; any other
        // item must be one the read writes back.
        const bool output = category_is_output(name.substr(1, name.find('.') - 1));
        // A mode reference or uncertainty the selection consumed is applied, not left unread.
        const bool consumed = relative.starts_with("structures/") &&
                              ((mode_families.consumed_reference && name == detail::kModeReferenceKey) ||
                               among(mode_families.consumed_uncertainties, name));
        if (!consumed && !among(bank_kept, name) && !(output && among(bank_held, name)) &&
            !listed(refused.unknown, item)) {
            refused.unknown.push_back(item);
        }
    }
    return refused;
}

std::vector<UnappliedItem> text_tag_items(const std::string& text, bool block) {
    // One block per dataset of an experiment file (ADR-0134), the file's one block otherwise, each with the file's
    // CIF 2.0 heading as the reader reads it.
    std::vector<std::string> sections = block ? data_block_texts(text, true) : std::vector<std::string>{};
    const bool banks = sections.size() >= 2;
    if (!banks) sections = {text};
    std::vector<UnappliedItem> items;
    for (std::size_t index = 0; index < sections.size(); ++index) {
        const std::string& section = sections[index];
        const std::vector<std::size_t> header = banks ? data_block_starts(section) : std::vector<std::size_t>{};
        const std::string bank = header.empty() ? std::string() : data_header_name(section, header.front());
        for (const Token& token : tokenize(section, "text")) {
            if (!is_tag(token)) continue;  // a comment or a value spelling a tag is none
            const int line = static_cast<int>(std::count(section.begin(), section.begin() + static_cast<std::ptrdiff_t>(token.offset), '\n')) + 1;
            items.push_back({ascii_lower(detail::current_edi_name(token.text, block)), bank, static_cast<int>(index), line});
        }
    }
    return items;
}

namespace {

struct TextValue {
    UnappliedItem item;  // the item, placed at its value
    std::string value;
    std::string loop;  // the first item of its loop; empty for a scalar item
    std::size_t row = 0;
    std::size_t from = 0, begin = 0, end = 0;  // in the whole text: its tag when it is a scalar item, and the value itself
};

// Every value of `text` with its item's name, block and line; a loop's values each under their column's name.
std::vector<TextValue> text_values(const std::string& text, bool block) {
    const std::vector<std::string> plain = block ? data_block_texts(text) : std::vector<std::string>{text};
    const std::vector<std::string> sections = block ? data_block_texts(text, true) : plain;
    std::vector<TextValue> values;
    std::size_t start = 0;  // the section's place in the text; one after the first is read with the heading before it
    for (std::size_t at = 0; at < sections.size(); start += plain[at++].size()) {
        const std::string& section = sections[at];
        const std::size_t heading = section.size() - plain[at].size();
        const auto place = [&](std::size_t offset) { return start + (offset > heading ? offset - heading : 0); };
        std::vector<std::string> columns;
        std::size_t column = 0, tag = 0;
        bool loop = false, header = false;
        int line = 1;
        std::size_t counted = 0;
        for (const Token& token : tokenize(section, "text")) {
            line += static_cast<int>(std::count(section.begin() + static_cast<std::ptrdiff_t>(counted),
                                                section.begin() + static_cast<std::ptrdiff_t>(token.offset), '\n'));
            counted = token.offset;
            if (is_loop_word(token)) {
                loop = header = true;
                columns.clear();
                column = 0;
            } else if (is_tag(token)) {
                if (!loop || !header) {  // a scalar item, which also ends a loop's rows
                    loop = false;
                    columns.clear();
                    column = 0;
                }
                tag = token.offset;
                columns.push_back(ascii_lower(detail::current_edi_name(token.text, block)));
            } else if (is_control(token)) {
                loop = header = false;
                columns.clear();
            } else if (!columns.empty()) {
                header = false;
                values.push_back({{columns[column % columns.size()], {}, static_cast<int>(at), line},
                                  token.text,
                                  loop ? columns.front() : std::string(),
                                  column / columns.size(),
                                  place(loop ? token.offset : tag),
                                  place(token.offset),
                                  place(token.end)});
                ++column;
            }
        }
    }
    return values;
}

// One thing an edit changed in a text, and the text's part to put back to have it as it was.
struct TextChange {
    UnappliedItem item;
    std::size_t begin = 0, end = 0;
    std::string before;               // the part as it was; empty when it was not there
    std::vector<std::string> values;  // what the edit wrote there
    std::string was;                  // the value before, for one value changed
    std::vector<std::string> names;
    std::vector<TextValue> cells{};  // an added row's values, each with its own place
};

std::vector<TextChange> text_changes(const std::string& text, const std::string& current, bool block) {
    const std::vector<TextValue> now = text_values(text, block), then = text_values(current, block);
    using Rows = std::vector<std::vector<const TextValue*>>;
    const auto grouped = [](const std::vector<TextValue>& values) {
        std::map<std::pair<int, std::string>, Rows> groups;  // each loop, and each scalar item, of each block
        for (const TextValue& each : values) {
            Rows& rows = groups[{each.item.block, each.loop.empty() ? each.item.name : each.loop}];
            if (rows.size() <= each.row) rows.resize(each.row + 1);
            rows[each.row].push_back(&each);
        }
        return groups;
    };
    const auto same = [](const std::vector<const TextValue*>& a, const std::vector<const TextValue*>& b) {
        return std::ranges::equal(a, b, [](const TextValue* x, const TextValue* y) {
            return x->value == y->value && x->item.name == y->item.name;
        });
    };
    const auto before = grouped(then);
    std::vector<TextChange> changes;
    for (const auto& [key, rows] : grouped(now)) {
        const auto held = before.find(key);
        const Rows none;
        const Rows& old = held == before.end() ? none : held->second;
        // Rows added or removed: those alike at both ends are the same rows.
        std::size_t first = 0, last = 0;
        const std::size_t common = std::min(rows.size(), old.size());
        if (rows.size() != old.size()) {
            while (first < common && same(rows[first], old[first])) ++first;
            while (last < common - first && same(rows[rows.size() - 1 - last], old[old.size() - 1 - last])) ++last;
        }
        for (std::size_t r = first; r + last < rows.size(); ++r) {
            const auto& row = rows[r];
            if (row.empty()) continue;
            if (rows.size() != old.size()) {
                TextChange added{row.front()->item, row.front()->from, row.back()->end, {}, {}, {}, {}};
                for (const TextValue* value : row) {
                    added.values.push_back(value->value);
                    added.names.push_back(value->item.name);
                    added.cells.push_back(*value);
                }
                changes.push_back(std::move(added));
                continue;
            }
            for (const TextValue* value : row) {
                const auto was = std::ranges::find_if(old[r], [&](const TextValue* each) { return each->item.name == value->item.name; });
                if (was == old[r].end() || (*was)->value == value->value) continue;
                changes.push_back({value->item, value->begin, value->end, current.substr((*was)->begin, (*was)->end - (*was)->begin),
                                   {value->value}, (*was)->value, {value->item.name}});
            }
        }
    }
    return changes;
}

}  // namespace

std::optional<UnappliedItem> text_refusal_item(const std::string& text, const std::string& current,
                                               const std::string& refusal, bool block, const TextReader& read) {
    std::vector<TextChange> changes = text_changes(text, current, block);
    if (changes.empty()) return std::nullopt;
    const auto says = [&](const std::vector<std::string>& said, const std::string& what) { return std::ranges::find(said, what) != said.end(); };
    if (!read || !says(read(text), refusal))  // not the reader's own: only an edit alone is certain
        return changes.size() == 1 ? std::optional<UnappliedItem>(changes.front().item) : std::nullopt;
    // The edits from the text's start that the refusal needs: with the first `kept` of them made and the rest put back,
    // the reader says it or not. The last one it needs is where it stopped, the first of several alike too, and halving
    // finds it in a pasted table of any length without reading once per value.
    std::ranges::sort(changes, {}, &TextChange::begin);
    const auto refused_with = [&](std::size_t kept) {
        std::string part = text, renamed = refusal;
        for (std::size_t at = changes.size(); at-- > kept;) {
            const TextChange& change = changes[at];
            part.replace(change.begin, change.end - change.begin, change.before);
            if (change.was.empty()) continue;
            // A label the refusal quotes to say where it is: put back, the same refusal quotes the label it was.
            const std::string now = "'" + change.values.front() + "'", was = "'" + change.was + "'";
            for (std::size_t place = renamed.find(now); place != std::string::npos; place = renamed.find(now, place + was.size()))
                renamed.replace(place, now.size(), was);
        }
        const std::vector<std::string> said = read(part);
        return says(said, refusal) || says(said, renamed);
    };
    if (refused_with(0)) return std::nullopt;  // the file as it is says it too
    std::size_t reads = 0, refuses = changes.size();
    while (refuses - reads > 1) {
        const std::size_t half = reads + (refuses - reads) / 2;
        (refused_with(half) ? refuses : reads) = half;
    }
    const TextChange& change = changes[refuses - 1];
    if (change.cells.empty()) return change.item;
    // Of a row added whole, the value the refusal quotes or names, on its own line.
    const TextValue* found = nullptr;
    int best = 0;
    for (const TextValue& cell : change.cells) {
        const int fits = (refusal.find("'" + cell.value + "'") != std::string::npos ? 2 : 0) +
                         (ascii_lower(refusal).find(cell.item.name) != std::string::npos ? 1 : 0);
        // The row's own label says where the refusal is, and a value it also quotes says what.
        if (fits > best || (fits == best && fits > 0)) {
            found = &cell;
            best = fits;
        }
    }
    return found != nullptr ? found->item : change.item;
}

detail::DeferInstrumentCheck::DeferInstrumentCheck() : outer_(instrument_check_deferred) {
    instrument_check_deferred = this;
}
detail::DeferInstrumentCheck::~DeferInstrumentCheck() { instrument_check_deferred = outer_; }
detail::DeferInstrumentCheck* detail::DeferInstrumentCheck::current() { return instrument_check_deferred; }

void check_resolution_table(const ExperimentBase& experiment, const std::string& where) {
    if (const char* problem = detail::resolution_table_problem(experiment)) {
        fail_domain(where, "resolution-table", problem);
    }
}

void check_instrument_readable(const ExperimentBase& experiment, const std::string& where) {
    const auto refuse = [&](const char* kind, const std::string& why) { fail_domain(where, kind, why); };
    // A finite pair whose |SyCos| + |SySin| overflows makes every reflection centre non-finite; crysta refuses it at
    // every use (ADR-0070).
    const auto held = [](const OptionalParameter& field) { return field ? field->value.get() : 0.0; };
    if (!std::isfinite(std::abs(held(experiment.instrument.calib_sample_displacement)) +
                       std::abs(held(experiment.instrument.calib_sample_transparency)))) {
        refuse("line-shift-domain", "|_instrument.calib_sample_displacement| + |_instrument.calib_sample_transparency| "
                                    "overflows: the shifted reflection centres would not be finite");
    }
    check_resolution_table(experiment, where);
    if (experiment.effective_beam_mode() == BeamModeEnum::TIME_OF_FLIGHT &&
        experiment.instrument.calib_d_to_tof_law == "crossover") {
        const Parameter* const polynomial[] = {&experiment.instrument.calib_d_to_tof_quadratic,
                                               &experiment.peak.rise_alpha_0, &experiment.peak.rise_alpha_1,
                                               &experiment.peak.decay_beta_0, &experiment.peak.decay_beta_1};
        for (const Parameter* parameter : polynomial) {
            if (parameter->value.get() != 0. || parameter->free.get())
                refuse("crossover-domain", "_instrument.calib_d_to_tof_quadratic and the _instrument_profile rise_alpha and decay_beta "
                                           "coefficients are not part of the crossover law and must be 0 and fixed");
        }
    }
}

class BlockTexts::Saved : public ScratchSave {
   public:
    using ScratchSave::ScratchSave;
};

BlockTexts::BlockTexts(const Project& project) : project_(project) {}
BlockTexts::~BlockTexts() = default;

std::string BlockTexts::text(BlockKind kind, const std::string& name) {
    if (!saved_) saved_ = std::make_unique<Saved>(project_, SaveFor::Text);
    switch (kind) {
        case BlockKind::PROJECT: return saved_->text("project.edi");
        case BlockKind::STRUCTURE: return saved_->text(entity_path("", "structure", name));
        case BlockKind::EXPERIMENT: return saved_->text(experiment_file(project_, name));
        case BlockKind::ANALYSIS: break;
    }
    return saved_->text("analysis/analysis.edi");
}

std::string block_edi_text(const Project& project, BlockKind kind, const std::string& name) {
    return BlockTexts(project).text(kind, name);
}

Project project_with_file_text(const Project& project, const std::string& relative, const std::string& text,
                               const SourcedWarningSink& on_warning, std::vector<std::string>* changed_modes,
                               ModeFamilyTextResult* mode_families,
                               std::vector<std::string>* changed_data) {
    // Every warning of this read goes to the sourced sink (the scratch read takes its folder out of the text).
    const SourcedWarningsScope scope(&on_warning);
    return project_with_file_text(project, relative, text, WarningSink{}, changed_modes, mode_families, changed_data);
}

namespace {
// Whether two uncertainties are written with the same digits in brackets: 0.000039 and 0.0039 are both `(39)`.
bool same_bracket(const Uncertainty& one, const Uncertainty& other) {
    if (one == other) return true;
    if (!one.is_known() || !other.is_known() || *one <= 0.0 || *other <= 0.0) return false;
    const double decades = std::log10(*one / *other);
    return std::abs(decades - std::round(decades)) < 1e-9;
}

// A number typed in a file's text over another one ends its uncertainty, as in a cell (ADR-0152): the bracket left
// behind it is the old number's. One typed anew is the user's and stays.
void end_typed_uncertainties(Project& read, const std::map<std::string, Parameter>& said) {
    bool ended = false;
    for (const auto& slot : parameter_slots(read)) {
        const auto was = said.find(slot.unique_name);
        if (was == said.end()) continue;
        Parameter& now = *slot.parameter;
        if (now.uncertainty.get().is_none() || !same_bracket(now.uncertainty.get(), was->second.uncertainty.get()) ||
            same_number(was->second, now.value.get()))
            continue;
        now.uncertainty = Uncertainty::none();
        ended = true;
    }
    if (ended) (void)apply_relations(read);
}

// Which points the fit used the text of an older file does not say, and the open project may know: it is taken from there, by an
// experiment's name, or its place where the text renamed it.
void keep_fitted_points(const Project& live, Project& read) {
    const bool same_places = live.experiments.size() == read.experiments.size();
    for (std::size_t index = 0; index < read.experiments.size(); ++index) {
        ExperimentBase& experiment = *read.experiments[index];
        const auto named = std::ranges::find_if(live.experiments, [&experiment](const auto& item) { return item->name.value() == experiment.name.value(); });
        const ExperimentBase* const own = named != live.experiments.end() ? &**named : same_places ? &*live.experiments[index] : nullptr;
        if (own != nullptr && own->fit_share_held() && experiment.fit_share_held()) {
            experiment.fit_points = own->fit_points;
            experiment.fit_weight = own->fit_weight;
            experiment.opened_points = own->opened_points;
            experiment.opened_weight = own->opened_weight;
        }
    }
}
}  // namespace

Project project_with_file_text(const Project& project, const std::string& given, const std::string& text,
                               const WarningSink& on_warning, std::vector<std::string>* changed_modes,
                               ModeFamilyTextResult* mode_families,
                               std::vector<std::string>* changed_data) {
    const std::string relative = project_relative_name(given);
    const std::vector<std::string> files = saved_file_order(project);
    if (std::find(files.begin(), files.end(), relative) == files.end()) {
        throw IoError("the project has no file " + relative);
    }
    const ScratchSave save(project, SaveFor::Project);
    // A Text edit that deletes the line of a term the instrument file record lists is refused, naming the term: read
    // without its line the term would take the listed value back unseen (ADR-0149).
    if (relative.starts_with("experiments/")) {
        const auto unstated = [&relative](const std::string& source) {
            std::set<std::string> tags;
            try {
                for (const std::string& dataset : dataset_texts(source, relative)) {
                    tags.merge(unstated_listed_terms(edi_text_block(dataset, relative, true, {})));
                }
            } catch (const std::exception&) {
                return std::set<std::string>{};  // a text the reader refuses is refused by the read below, in its words
            }
            return tags;
        };
        const std::set<std::string> before = unstated(save.text(relative));
        for (const std::string& tag : unstated(text)) {
            if (!before.contains(tag)) {
                fail_schema(relative, "listed-term-deleted",
                            tag + " is listed by the experiment's instrument file record, so its line cannot be "
                                  "deleted; set its value instead");
            }
        }
    }
    std::optional<Project> without_obsolete_state;
    std::optional<Structure> edited;
    ModeFamilyTextResult mode_result;
    std::vector<std::string> replaced;
    if (relative.starts_with("structures/")) {
        const auto held = std::ranges::find_if(project.structures, [&](const auto& structure) {
            return fs::path(entity_path("", "structure", structure->name.value())).generic_string() == relative;
        });
        if (held != project.structures.end()) {
            const auto saved = save.text(relative);
            if (saved != text || !(*held)->mode_amplitudes.empty()) {
                const auto saved_block = edi_text_block(saved, relative, false, {});
                const auto before = structure_from_block(saved_block, relative);
                const StructureTextEdit edit{**held, before, &mode_result};
                const auto warn = [&](const std::string& message) {
                    if (sourced_warnings) (*sourced_warnings)(relative, message);
                    else if (on_warning) on_warning(message);
                };
                const auto block = edi_text_block(text, relative, false, warn);
                edited.emplace(structure_from_block(block, relative, warn, &edit));
                if (saved != text) place_typed_sites(*edited, block, warn);
                // Compare at the same target precision so restoring an untouched
                // target cannot invalidate a family's fit state.
                std::optional<Structure> exact_before;
                if (!before.mode_amplitudes.empty()) {
                    const StructureTextEdit baseline{**held, before, nullptr};
                    exact_before.emplace(structure_from_block(saved_block, relative, {}, &baseline));
                }
                const auto& baseline = exact_before ? *exact_before : before;
                replaced = detail::changed_mode_bases(baseline, *edited);
                if (keep_text_moments(*edited, **held, before) &&
                    std::ranges::find(replaced, "magnetic") != replaced.end()) {
                    // The file check compares its rounded targets and coefficients. Once
                    // accepted, express the live moments in the replacement basis.
                    try {
                        detail::reconcile_text_magnetic_moments(*edited);
                    } catch (const std::invalid_argument& error) {
                        fail_schema(relative, "mode-family-refused",
                                    std::string(detail::kModeFamiliesKey) + ": " + error.what());
                    }
                }
                keep_unedited_mode_values(*edited, **held, baseline, replaced);
            }
            // Old relations and fit IDs can prevent opening the candidate if a column was removed.
            if (!replaced.empty()) {
                auto& candidate = without_obsolete_state.emplace(project);
                const auto index = static_cast<std::size_t>(held - project.structures.begin());
                auto& structure = *candidate.structures[index];
                for (const auto& family : replaced) {
                    detail::discard_mode_starts(structure, family);
                    detail::discard_mode_relations(structure, family);
                }
            }
        }
    }
    std::optional<Project> before_source_edit;
    const bool check_sources = relative == "analysis/analysis.edi" || relative.starts_with("experiments/") ||
                               std::ranges::any_of(project.experiments, [](const auto& experiment) {
                                   return !can_load_initial_measurements(*experiment) ||
                                          has_instrument_calibration(*experiment);
                               });
    if (check_sources && save.text(relative) != text) {
        const SourcedWarningsScope quiet(nullptr);
        before_source_edit = save.load(PreparedTextEdit{project, relative, nullptr}, {});
    }
    // What the file says now, by unique name, to tell which numbers the text changes.
    std::map<std::string, Parameter> said;
    if (save.text(relative) != text) {
        const SourcedWarningsScope quiet(nullptr);
        try {
            std::optional<Project> loaded;
            if (!before_source_edit) loaded = save.load(PreparedTextEdit{project, relative, nullptr}, {});
            for (const auto& slot : parameter_slots(before_source_edit ? *before_source_edit : *loaded))
                said.emplace(slot.unique_name, *slot.parameter);
        } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch) a file that does not read says no number
        }
    }
    const PreparedTextEdit prepared{project, relative, edited ? &*edited : nullptr};
    Project read = without_obsolete_state
        ? ScratchSave(*without_obsolete_state, SaveFor::Project).load_with(prepared, text, on_warning)
        : save.load_with(prepared, text, on_warning);
    if (edited) {
        // A symmetry typed in the text joins the extracted intensities as one chosen on the page does.
        for (const auto& structure : read.structures)
            if (datablock_key(structure->name, "structure") == datablock_key(edited->name, "structure")) rekey_extracted_intensities(*structure);
        for (const auto& experiment : read.experiments) settle_extracted_intensities(read, *experiment, "", {});
    }
    end_typed_uncertainties(read, said);
    // The files the text was read with hold no row of what was gone before.
    if (fit_lost_part(project)) read.fit_result.lost_part = true;
    // No file holds what else the fit's result depended on.
    if (read.fit_result.held()) read.fit_result.inputs = project.fit_result.inputs;
    // The scratch loader orders saved files by name. Text keeps the visible order of the open project.
    const auto keep_order = [](const auto& live, auto& loaded) {
        using Collection = std::remove_reference_t<decltype(loaded)>;
        std::vector<typename Collection::Ptr> ordered;
        if (live.size() != loaded.size()) return;
        for (const auto& block : live) {
            const auto match = std::ranges::find_if(loaded, [&](const auto& item) {
                return item->name.value() == block->name.value();
            });
            if (match == loaded.end()) return;
            ordered.push_back(*match);
        }
        loaded.assign(std::move(ordered));
    };
    keep_order(project.structures, read.structures);
    keep_order(project.experiments, read.experiments);
    keep_fitted_points(project, read);
    if (check_sources) {
        if (before_source_edit) keep_order(project.experiments, before_source_edit->experiments);
        protect_experiment_text_edits(project, before_source_edit ? *before_source_edit : read, read, changed_data);
    }
    if (changed_modes) *changed_modes = std::move(replaced);
    if (mode_families) *mode_families = std::move(mode_result);
    // The copy lives where the project does, so a later save writes back to it, and keeps what the scratch save
    // stamped: the project's record is the project's unless the edit is of it, and its times always are.
    read.path = project.path;
    read.scan_data_root = project.scan_data_root;
    if (relative != "project.edi") {
        read.metadata = project.metadata;
    } else {
        read.metadata.path = project.metadata.path;
        read.metadata.created = project.metadata.created;
        read.metadata.last_modified = project.metadata.last_modified;
        read.metadata.timestamp = project.metadata.timestamp;
    }
    return read;
}

std::vector<std::pair<std::string, std::string>> project_edi_files(const Project& project) {
    const ScratchSave save(project, SaveFor::Text);
    std::vector<std::pair<std::string, std::string>> files;
    for (const std::string& relative : saved_file_order(project)) {
        std::string text = save.text(relative);
        if (!text.empty()) {
            files.emplace_back(relative, std::move(text));
        }
    }
    return files;
}

}  // namespace edi

edi::EdiTextKind edi::edi_text_kind(const std::string& text) {
    std::vector<Token> tokens;
    try {
        tokens = tokenize(text, "<text>");
    } catch (const std::exception&) {
        return EdiTextKind::Other;
    }
    bool cell = false;
    for (const Token& token : tokens) {
        if (!is_tag(token)) {
            continue;
        }
        const std::string category = detail::one_row_category(token.text);
        if (category == "_experiment_type") {
            return EdiTextKind::Experiment;
        }
        cell = cell || category == "_cell";
    }
    return cell ? EdiTextKind::Structure : EdiTextKind::Other;
}

// The file whose reading failed most recently on this thread (edi::reading_file).
std::string& edi::detail::failed_file() {
    thread_local std::string file;
    return file;
}
