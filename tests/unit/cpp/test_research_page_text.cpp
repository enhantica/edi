// SPDX-License-Identifier: BSD-3-Clause
#include <doctest/doctest.h>

#include <string>
#include <utility>
#include <vector>

#include "edi/research.hpp"

using edi::research::text_from_html;

// Comments, scripts, style sheets and the other elements named here hold nothing a reader sees on the page.
TEST_CASE("Comments and elements without readable text are left out of a page") {
    CHECK_MESSAGE(text_from_html("one<!-- <p>two</p> -->three") == "onethree", "A comment ends at its own mark");
    CHECK_MESSAGE(text_from_html("one <!-- two") == "one", "A comment that never ends takes the rest of the page");
    for (const std::string name : {"script", "style", "noscript", "template", "svg", "SCRIPT"}) {
        CAPTURE(name);
        CHECK_MESSAGE(text_from_html("one <" + name + " id=\"x\">a<b</" + name + " > two") == "one two",
                      "The element is left out up to the end of its closing tag");
        CHECK_MESSAGE(text_from_html("one <" + name + ">two") == "one", "Without a closing tag nothing follows");
    }
}

TEST_CASE("The start of a block begins a new line and other tags only part words") {
    CHECK_MESSAGE(text_from_html("<li>One<li class=\"x\">Two <b>bold</b> words") == "One\nTwo bold words",
                  "Each list item has its line, and a bold word stays in it");
    CHECK_MESSAGE(text_from_html("one<br>two<BR/>three") == "one\ntwo\nthree", "A line break is one new line");
    CHECK_MESSAGE(text_from_html("one <b") == "one", "A tag that never ends is not text");
}

// The bytes are those of the UTF-8 table of RFC 3629, at the first and last numbers of its longer forms.
TEST_CASE("Character references become the characters they name") {
    CHECK_MESSAGE(text_from_html("&lt;a&gt; &quot;b&quot; &apos;c&apos;&nbsp;&amp;") == "<a> \"b\" 'c' &",
                  "The named references are decoded");
    const std::vector<std::pair<std::string, std::string>> numbers = {
        {"&#65;", "A"}, {"&#x7e;", "~"}, {"&#x80;", "\xC2\x80"}, {"&#XE9;", "\xC3\xA9"}, {"&#x7FF;", "\xDF\xBF"},
        {"&#x800;", "\xE0\xA0\x80"}, {"&#8364;", "\xE2\x82\xAC"}, {"&#xFFFF;", "\xEF\xBF\xBF"},
        {"&#x10000;", "\xF0\x90\x80\x80"}, {"&#x10FFFF;", "\xF4\x8F\xBF\xBF"}};
    for (const auto& number : numbers) {
        CAPTURE(number.first);
        CHECK_MESSAGE(text_from_html(number.first) == number.second, "A number gives the UTF-8 bytes of its character");
    }
}

// Zero, the surrogates D800 to DFFF and the numbers above 10FFFF name no character.
TEST_CASE("Text that only looks like a character reference stays as written") {
    for (const std::string text : {"a & b", "a & b;", "&other;", "&#;", "&#x;", "&#0;", "&#12x;", "&#xD800;",
                                   "&#xDFFF;", "&#x110000;"}) {
        CAPTURE(text);
        CHECK_MESSAGE(text_from_html(text) == text, "Nothing is decoded and nothing is lost");
    }
}

TEST_CASE("Runs of blanks and empty lines are collapsed") {
    CHECK_MESSAGE(text_from_html("  one \t two \n three\r\n\r\n\n four \n") == "one two\nthree\n\nfour",
                  "One space, one new line or one empty line is left, and none at the ends");
    CHECK_MESSAGE(text_from_html(" \n<p></p>\n ").empty(), "A page of blanks has no text");
}
