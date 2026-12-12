#!/usr/bin/env python3
"""Text in app/qml takes its colour from the text roles of EaStyle.Colors (ADR-0140).

Refused: a colour literal ("#1a1a1a", Qt.rgba(0.1, ...), any named colour such as "white") given
to a text's colour, that is the `color`, `placeholderTextColor`, `selectedTextColor` or
`linkColor` of a Text, Label, TextField, TextInput, TextArea or TextEdit (any element whose type
ends so), on its own line or after the brace, or to a property named as a text colour
(`...Foreground...`, `textColor`, `labelColor`, `ink`, `fillInk`), declared or set. The roles' own
values are set in one place, the `lightText` and `darkText` maps of
app/qml/Base/Gui/Style/Colors.qml.

    python tools/checks/text_colours.py [--self-test]

--self-test checks the scan itself on a made-up file with and without a literal.
"""

from __future__ import annotations

import re
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from display_glyphs import block, strip_comments

ROOT = Path(__file__).resolve().parents[2]
ADVICE = 'use a text role of EaStyle.Colors'
# The SVG colour names QML reads from a string.
NAMED = (
    'aliceblue antiquewhite aqua aquamarine azure beige bisque black blanchedalmond blue blueviolet '
    'brown burlywood cadetblue chartreuse chocolate coral cornflowerblue cornsilk crimson cyan '
    'darkblue darkcyan darkgoldenrod darkgray darkgreen darkgrey darkkhaki darkmagenta '
    'darkolivegreen darkorange darkorchid darkred darksalmon darkseagreen darkslateblue '
    'darkslategray darkslategrey darkturquoise darkviolet deeppink deepskyblue dimgray dimgrey '
    'dodgerblue firebrick floralwhite forestgreen fuchsia gainsboro ghostwhite gold goldenrod gray '
    'grey green greenyellow honeydew hotpink indianred indigo ivory khaki lavender lavenderblush '
    'lawngreen lemonchiffon lightblue lightcoral lightcyan lightgoldenrodyellow lightgray '
    'lightgreen lightgrey lightpink lightsalmon lightseagreen lightskyblue lightslategray '
    'lightslategrey lightsteelblue lightyellow lime limegreen linen magenta maroon '
    'mediumaquamarine mediumblue mediumorchid mediumpurple mediumseagreen mediumslateblue '
    'mediumspringgreen mediumturquoise mediumvioletred midnightblue mintcream mistyrose moccasin '
    'navajowhite navy oldlace olive olivedrab orange orangered orchid palegoldenrod palegreen '
    'paleturquoise palevioletred papayawhip peachpuff peru pink plum powderblue purple red '
    'rosybrown royalblue saddlebrown salmon sandybrown seagreen seashell sienna silver skyblue '
    'slateblue slategray slategrey snow springgreen steelblue tan teal thistle tomato turquoise '
    'violet wheat white whitesmoke yellow yellowgreen'
).split()
LITERAL = re.compile(
    r'["\']#[0-9a-fA-F]{3,8}["\']'
    r'|Qt\.(?:rgba|rgb|hsla|hsva)\(\s*[\d.]'
    r'|["\'](?i:' + '|'.join(NAMED) + r')["\']'
)
TEXT_ELEMENT = re.compile(r'\b([\w.]*(?:Text|Label|TextField|TextInput|TextArea|TextEdit))\s*\{')
# A binding on its own line or after an object's opening brace or a semicolon.
TEXT_COLOUR = re.compile(
    r'(?:^|[{;])[ \t]*(color|placeholderTextColor|selectedTextColor|linkColor)\s*:([^;}\n]*)',
    re.MULTILINE,
)
# A property named for a text's colour, declared or set on any object: ...Foreground...,
# textColor, labelColor, ink, fillInk. An icon's colour (statusBarIconForeground) is not a text's,
# nor is a palette, a list or map of colours (the charts', the tags' tones).
FOREGROUND = re.compile(
    r'(?:^|[{;])[ \t]*(?:(?:readonly\s+)?property\s+\w+\s+)?'
    r'((?!\w*Icon)\w*Foreground\w*|\w*[tT]extColou?r|\w*[lL]abelColou?r|ink|\w+Ink)'
    r'\s*:([^;}\n]*)',
    re.MULTILINE,
)


def own_level(text: str) -> str:
    """The object's own lines, its nested objects blanked (line count kept)."""
    out = []
    depth = 0
    for c in text:
        if c == '{':
            depth += 1
            out.append(c)
        elif c == '}':
            depth -= 1
            out.append(c)
        elif depth > 1 and c != '\n':
            out.append(' ')
        else:
            out.append(c)
    return ''.join(out)


def scan(path: Path, shown: str) -> list[str]:
    text = strip_comments(path.read_text(encoding='utf-8'))
    found = []
    for match in TEXT_ELEMENT.finditer(text):
        body = own_level(block(text, match.start()))
        for colour in TEXT_COLOUR.finditer(body):
            if LITERAL.search(colour[2]):
                line = (
                    text.count('\n', 0, match.start()) + body.count('\n', 0, colour.start(1)) + 1
                )
                found.append(
                    f'{shown}:{line}: {match[1]}.{colour[1]} is a colour literal; {ADVICE}'
                )
    for prop in FOREGROUND.finditer(text):
        if LITERAL.search(prop[2]) and '[' not in prop[2] and '({' not in prop[2]:
            line = text.count('\n', 0, prop.start(1)) + 1
            found.append(f'{shown}:{line}: {prop[1]} is a colour literal; {ADVICE}')
    return found


def findings(root: Path = ROOT) -> list[str]:
    found = []
    for path in sorted((root / 'app/qml').rglob('*.qml')):
        found += scan(path, str(path.relative_to(root)))
    return found


def self_test() -> int:
    bad = (
        'import QtQuick\nItem {\n    Text {\n        color: "#1a1a1a"\n    }\n'
        '    property color fooForeground: Qt.rgba(0, 0, 0, 1)\n'
        '    readonly property color labelColor: on ? "white" : EaStyle.Colors.textDisabled\n'
        '    Text { color: "#123456" }\n'
        '    Label {\n        color: "SteelBlue"\n    }\n'
        '    property color fillInk: "white"\n'
        '    Card { ink: selected ? "white" : EaStyle.Colors.textPrimary }\n}\n'
    )
    good = (
        'import QtQuick\nItem {\n    Text {\n        color: EaStyle.Colors.textPrimary\n'
        '        Rectangle { color: "#fff" }\n    }\n    Rectangle { color: "#eee" }\n'
        '    readonly property var tagInk: ["#424242", "#dedede"]\n}\n'
    )
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / 'Made.qml'
        path.write_text(bad, encoding='utf-8')
        caught = scan(path, 'Made.qml')
        path.write_text(good, encoding='utf-8')
        clean = scan(path, 'Made.qml')
    if len(caught) != 7 or clean:
        print(
            f'text_colours self-test failed: with literals {caught}, without {clean}',
            file=sys.stderr,
        )
        return 1
    return 0


def main() -> int:
    if sys.argv[1:] == ['--self-test']:
        return self_test()
    found = findings()
    for line in found:
        print(line, file=sys.stderr)
    return 1 if found else 0


if __name__ == '__main__':
    sys.exit(main())
