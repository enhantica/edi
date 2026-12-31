// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app

// What an assistant reply shows as text: a formula keeps its own source, the rest is read as Markdown.
Item {
    id: surface
    width: 640
    height: 480

    TextEdit {
        id: body
        width: 560
        readOnly: true
        textFormat: TextEdit.PlainText
        wrapMode: TextEdit.Wrap
        AssistantMarkdown {
            id: reply
            anchors.fill: parent
            document: body.textDocument
            editor: body
            textColor: body.color
            bodyFont: body.font
            markdown: true
        }
    }

    TestCase {
        name: "AssistantFormulaText"
        when: windowShown

        // The reply as a reader copies it, character by character: a drawn formula gives its source back.
        function shown() {
            let text = "";
            for (let at = 0; at < 2000; ++at) {
                const piece = reply.selectedSource(at, at + 1);
                if (piece.length === 0)
                    break;
                text += piece;
            }
            return text;
        }
        function init() {
            reply.markdown = true;
            reply.source = "";
        }

        function test_one_paragraph_data() {
            return [
                {
                    tag: "dollar-formula",
                    source: "Energy $E=m*c*d$ is *known*.",
                    shown: "Energy $E=m*c*d$ is known."
                },
                {
                    tag: "paren-formula",
                    source: "First $a*b*c$ then \\(p*q*r\\) end.",
                    shown: "First $a*b*c$ then \\(p*q*r\\) end."
                },
                {
                    tag: "nine-formulas",
                    source: "$a*a$ $b*b$ $c*c$ $d*d$ $e*e$ $f*f$ $g*g$ $h*h$ $i*i$",
                    shown: "$a*a$ $b*b$ $c*c$ $d*d$ $e*e$ $f*f$ $g*g$ $h*h$ $i*i$"
                },
                {
                    tag: "quoted-dollar",
                    source: "Costs \\$5 for *two* and \\$6 today.",
                    shown: "Costs $5 for two and $6 today."
                },
                // The next three rows hold today's output: a dollar sign beside a space or a digit is not a formula's.
                {
                    tag: "space-before-closer",
                    source: "Pay $5 for *two* or $6 now.",
                    shown: "Pay $5 for two or $6 now."
                },
                {
                    tag: "digit-after-closer",
                    source: "Gain $1 *net* and x$2 later.",
                    shown: "Gain $1 net and x$2 later."
                },
                {
                    tag: "space-after-opener",
                    source: "A $ *b* $ c.",
                    shown: "A $ b $ c."
                },
                {
                    tag: "code-span",
                    source: "Code `a $` then $x*y*z$ end.",
                    shown: "Code a $ then $x*y*z$ end."
                },
                {
                    tag: "link-target",
                    source: "[shop](http://example.org/?a=$1&b=$2) costs $x*y*z$ now.",
                    shown: "shop costs $x*y*z$ now."
                },
                {
                    tag: "image",
                    source: "Look ![diagram](http://example.org/a.png) and $x*y*z$ end.",
                    shown: "Look diagram and $x*y*z$ end."
                }
            ];
        }
        function test_one_paragraph(data) {
            reply.source = data.source;
            compare(shown(), data.shown);
        }

        function test_several_blocks_data() {
            return [
                {
                    tag: "fenced-code",
                    source: "```\nsum $1 *and*\n```\n\nThen $x*y*z$ and *more*.",
                    parts: ["sum $1 *and*", "Then $x*y*z$ and more."]
                },
                {
                    tag: "indented-code",
                    source: "Text\n\n    cost $1 *and*\n\nThen $x*y*z$ and *more*.",
                    parts: ["cost $1 *and*", "Then $x*y*z$ and more."]
                },
                {
                    tag: "display-alone",
                    source: "Before.\n\n$$s*t*u$$\n\nAfter *all*.",
                    parts: ["Before.", "$$s*t*u$$", "After all."]
                },
                // This row holds today's output: a formula that never closes ends at the empty line.
                {
                    tag: "never-closed",
                    source: "Open \\(a*b never closes.\n\nNext *para*.",
                    parts: ["Open \\(a*b never closes.", "Next para."]
                }
            ];
        }
        function test_several_blocks(data) {
            reply.source = data.source;
            const text = shown();
            for (const part of data.parts)
                verify(text.indexOf(part) >= 0, "'" + part + "' is shown in: " + text);
        }

        function test_plain_text_is_not_read_as_markdown() {
            reply.markdown = false;
            reply.source = "A *b* $c*d*e$ `f`";
            compare(shown(), "A *b* $c*d*e$ `f`");
        }

        // Drawn, a display formula inside a sentence stands on a line of its own; not drawn, the sentence is unchanged.
        function test_display_formula_inside_a_sentence() {
            reply.source = "Before $$x^2$$ after.";
            const text = shown();
            verify(text === "Before $$x^2$$ after." || text === "Before \n$$x^2$$\n after.", text);
        }
    }
}
