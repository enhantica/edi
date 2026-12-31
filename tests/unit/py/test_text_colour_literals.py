"""Check that every text colour in the app QML comes from the named text roles, never a literal."""

import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
QML = ROOT / 'app' / 'qml'

# A colour written in place: a hex string or a Qt colour constructor.
LITERAL = re.compile(r"""(["']#[0-9A-Fa-f]{3,8}["']|Qt\.(rgba|rgb|hsla|hsva|hsl|hsv)\s*\()""")
# Properties that only ever colour text, whatever the element.
TEXT_COLOUR_PROPERTY = re.compile(
    r'\b(textColor|placeholderTextColor|selectedTextColor|linkColor|[a-z][A-Za-z]*TextColor)\s*:\s*(.*)'
)
# A colour property declared for text greys (the old per-file values that fold into the roles).
TEXT_GREY_DECLARATION = re.compile(
    r'\bproperty\s+color\s+(themeForeground\w*|text[A-Z]?\w*Color|\w*TextColor)\s*:\s*(.*)'
)
COLOUR_PROPERTY = re.compile(r'(?:^|[;{\s])(?:color|font\.color)\s*:\s*(.*)')
ELEMENT = re.compile(r'(?:^|[;{\s])([A-Z][A-Za-z0-9_.]*)\s*\{')
TEXT_ELEMENT = re.compile(r'(Text|Label|TextField|TextArea|TextInput|TextEdit)$')


def strip_comment(line):
    if '//' not in line:
        return line
    out, quote = [], None
    i = 0
    while i < len(line):
        c = line[i]
        if quote:
            out.append(c)
            if c == '\\' and i + 1 < len(line):
                out.append(line[i + 1])
                i += 1
            elif c == quote:
                quote = None
        elif c in '"\'`':
            quote = c
            out.append(c)
        elif line.startswith('//', i):
            break
        else:
            out.append(c)
        i += 1
    return ''.join(out)


def text_colour_literals(path):
    """Lines of one QML file where a text colour is a literal: (line number, line)."""
    found = []
    stack = []
    braces = re.compile(r'[{}]')
    for number, raw in enumerate(path.read_text(encoding='utf-8').splitlines(), 1):
        if '#' not in raw and 'Qt.' not in raw and '{' not in raw and '}' not in raw:
            continue
        line = strip_comment(raw)
        if ('#' in line or 'Qt.' in line) and LITERAL.search(line):
            prop = TEXT_COLOUR_PROPERTY.search(line) or TEXT_GREY_DECLARATION.search(line)
            if prop and LITERAL.search(prop.group(2)):
                found.append((number, raw.strip()))
            else:
                colour = COLOUR_PROPERTY.search(line)
                if colour and LITERAL.search(colour.group(1)):
                    inner = ELEMENT.findall(line)
                    owner = inner[-1] if inner else (stack[-1] if stack else '')
                    if TEXT_ELEMENT.search(owner.split('.')[-1]):
                        found.append((number, raw.strip()))
        for match in braces.finditer(line):
            if match.group() == '{':
                # An element opens with its type name; any other brace (a script block, an
                # object literal) stays inside the element around it.
                tail = re.search(r'(?:^|[^\w.])([A-Z][A-Za-z0-9_.]*)\s*$', line[: match.start()])
                stack.append(tail.group(1) if tail else (stack[-1] if stack else ''))
            elif stack:
                stack.pop()
    return found


def test_scanner_refuses_a_literal_text_colour_and_admits_a_role(tmp_path):
    bad = tmp_path / 'Bad.qml'
    bad.write_text(
        'import QtQuick\nItem {\n    Text {\n        text: "a"\n        color: "#858585"\n    }\n'
        '    Rectangle { color: "#ffffff" }\n'
        '    TextField { placeholderTextColor: Qt.rgba(0, 0, 0, 0.5) }\n'
        '    readonly property color themeForegroundMinor: light ? "#aaa" : Colors.minor\n}\n',
        encoding='utf-8',
    )
    good = tmp_path / 'Good.qml'
    good.write_text(
        'import QtQuick\nItem {\n    Text {\n        text: "a"\n'
        '        color: EaStyle.Colors.textTitle\n    }\n'
        '    Rectangle { color: "#ffffff" }\n}\n',
        encoding='utf-8',
    )
    assert [n for n, _ in text_colour_literals(bad)] == [5, 8, 9], (
        'The scan must find a literal text colour, placeholder colour and text grey, '
        'and leave a rectangle fill alone'
    )
    assert text_colour_literals(good) == [], 'A text coloured by a named role is not a literal'


def test_no_text_colour_literal_in_app_qml():
    found = [
        f'{path.relative_to(ROOT)}:{number}: {line}'
        for path in sorted(QML.rglob('*.qml'))
        for number, line in text_colour_literals(path)
    ]
    assert found == [], (
        'Every text colour in app/qml must come from the named text roles, never a literal:\n'
        + '\n'.join(found)
    )
