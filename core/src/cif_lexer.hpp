// SPDX-License-Identifier: BSD-3-Clause
// edi's one CIF lexer (ADR-0016), shared by the project reader and the instrument file readers so a file's tokens
// mean the same in both: a format sniff or a bank count never sees a token the parse would not.
#ifndef EDI_CIF_LEXER_HPP
#define EDI_CIF_LEXER_HPP

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace edi::cif_lexer {

// A token is decoded exactly once, here, and remembers whether it was delimited: a quoted `'data_x'`, `'_x'` or
// `'loop_'` is a value, never a control word.
struct Token {
    std::string text;
    bool quoted = false;
    std::size_t offset = 0;  // where the token starts in the text, for a refusal's line
    std::size_t end = 0;     // one past its last character
    bool compound = false;   // a CIF 2.0 list or table, never a scalar (a CIF 1.1 bare `{t1}` is one)
};

// The tokens of a CIF text; an unterminated quoted string, text field or list is refused (a syntax error). `strict`
// reads a CIF 2.0 text by the whole CIF2 grammar: a quoted string ends at its own delimiter, white space follows it,
// and a bare value holds no bracket and is no name, frame reference or reserved word. It is how a foreign source is
// read; edi's own projects were written for the lenient reading, which a quote inside a value relies on.
std::vector<Token> tokenize(const std::string& text, const std::string& where, bool strict = false);

// Number of bytes in the optional initial UTF-8 byte-order mark.
std::size_t utf8_bom_size(std::string_view text) noexcept;

// Where a CIF 2.0 file's heading line ends (after its line end, a byte-order mark before it allowed), or npos when the
// text is not CIF 2.0: every reader and rewriter asks this one question.
std::size_t cif2_heading_end(const std::string& text);

}  // namespace edi::cif_lexer

#endif
