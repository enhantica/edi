#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Only the shared table code measures a table's rows (edi ADR-0103 T5).

A column width found by reading every row makes a long table slower with each row: loading a scan
of 44000 patterns froze the window. DataTable.qml and its code in app_info.cpp read a bounded
number of rows. This check refuses, in every other QML file:

* a loop over a model's rows (its bound is a `count` or `rowCount()`) that measures text, itself or
  through functions of the same file;
* an array method (`map`, `reduce`, `forEach`) that measures the texts such a loop collected;
* a call of DataTable's own row measuring (`textColumnWidth`, `naturalTextColumnWidth`).

Usage: table_widths.py [QML file or folder ...]   (default: app/qml)
       table_widths.py --self-test                plants each kind of loop and expects it refused
"""

from __future__ import annotations

import re
import sys
import tempfile
from pathlib import Path

SHARED = {'DataTable.qml'}
# The places each file may keep: its own rule (DatasetsGroup) or a short list. One more is refused.
EXCEPTIONS = {
    'AboutDialog.qml': 1,
    'DatasetsGroup.qml': 1,
    'DescriptionTab.qml': 2,
    'ExperimentsGroup.qml': 1,
    'FitResultsDialog.qml': 1,
    'MagneticPopup.qml': 1,
    'SelectorField.qml': 1,
    'StructuresGroup.qml': 1,
}

MEASURES = re.compile(r'\b(?:advanceWidth|boundingRect|tightBoundingRect)\s*\(')
TABLE_CALL = re.compile(r'\b(?:textColumnWidth|naturalTextColumnWidth)\s*\(')
NAMED = re.compile(
    r'\bfunction\s+(\w+)\s*\(|\b(?:const|let|var)\s+(\w+)\s*=|\bproperty\s+[\w.<>]+\s+(\w+)\s*:'
)
LOOP = re.compile(r'\b(?:for|while)\s*\(')
ROWS = re.compile(r'\bcount\b|\browCount\s*\(')
METHOD = re.compile(r'\b(\w+)\s*\.\s*(?:map|reduce|forEach)\s*\(')
TOKEN = re.compile(
    r"""//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*'|`(?:\\.|[^`\\])*`""", re.DOTALL
)
PAIRS = {'(': ')', '{': '}', '[': ']'}


def blanked(text: str) -> str:
    """The code with comments and quoted strings blanked, line numbers kept; a template stays."""

    def blank(match: re.Match[str]) -> str:
        token = match.group()
        if token.startswith('`'):
            return token
        return re.sub(r'[^\n]', ' ', token)

    return TOKEN.sub(blank, text)


def closing(text: str, start: int) -> int:
    """The index just past the bracket that closes the one at `start`."""
    stack: list[str] = []
    for at in range(start, len(text)):
        char = text[at]
        if char in PAIRS:
            stack.append(PAIRS[char])
        elif stack and char == stack[-1]:
            stack.pop()
            if not stack:
                return at + 1
    return len(text)


def statement(text: str, start: int) -> int:
    """The index where the block, statement or expression starting at `start` ends."""
    at = start
    while at < len(text):
        char = text[at]
        if char in PAIRS:
            at = closing(text, at)
            if char == '{':
                return at
            continue
        if char in ';)}],':
            return at
        if char == '\n':
            before = text[start:at].rstrip()
            after = text[at:].lstrip()
            going = not before or before[-1] in '=>+-*/?:&|(' or after[:1] in tuple('.?:+-*/&|')
            if not going:
                return at
        at += 1
    return at


def definitions(text: str) -> dict[str, str]:
    """The text of each function, variable and property the file defines, by name."""
    found: dict[str, str] = {}
    for match in NAMED.finditer(text):
        name = next(group for group in match.groups() if group)
        if match.group(1):
            start = text.find('{', closing(text, match.end() - 1))
            end = closing(text, start)
        else:
            start, end = match.end(), statement(text, match.end())
        found[name] = found.get(name, '') + '\n' + text[start:end]
    return found


def row_loops(text: str, counts: frozenset[str] = frozenset()) -> list[tuple[int, str]]:
    """Where each loop bounded by a row count (or a name in `counts`) starts, and its text."""
    loops = []
    for match in LOOP.finditer(text):
        header = closing(text, match.end() - 1)
        words = set(re.findall(r'\w+', text[match.end() : header]))
        if ROWS.search(text[match.end() : header]) or words & counts:
            start = header + len(text[header:]) - len(text[header:].lstrip())
            loops.append((match.start(), text[match.start() : statement(text, start)]))
    return loops


def problems(path: Path) -> list[str]:
    """What the file does that only the shared table code may do."""
    text = blanked(path.read_text(encoding='utf-8'))
    defined = definitions(text)
    measuring = {name for name, body in defined.items() if MEASURES.search(body)}

    def measures(code: str) -> bool:
        return bool(MEASURES.search(code)) or any(
            re.search(rf'\b{name}\s*\(', code) for name in measuring
        )

    while True:
        more = {name for name, body in defined.items() if name not in measuring and measures(body)}
        if not more:
            break
        measuring |= more
    # A name that only stands for the row count: `const rows = model.count`.
    counts = frozenset(
        name
        for name, body in defined.items()
        if ROWS.search(body) and len(body) < 120 and '{' not in body
    )
    collected = {
        name
        for name, body in defined.items()
        if row_loops(body, counts) or re.search(r'Array\.from\(\{\s*length:[^}]*\bcount\b', body)
    }

    found = {
        text.count('\n', 0, at) + 1: 'a loop over the rows measures text'
        for at, loop in row_loops(text, counts)
        if measures(loop)
    }
    for match in METHOD.finditer(text):
        if match.group(1) in collected and measures(
            text[match.start() : closing(text, match.end() - 1)]
        ):
            found[text.count('\n', 0, match.start()) + 1] = (
                'texts collected from the rows are measured'
            )
    for match in TABLE_CALL.finditer(text):
        found[text.count('\n', 0, match.start()) + 1] = "DataTable's row measuring is called"
    return [f'{path}:{line}: {what}' for line, what in sorted(found.items())]


PLANTED = {
    'a loop that measures': """
        readonly property real w: {
            let widest = 0;
            for (let row = 0; row < rows.count; ++row)
                widest = Math.max(widest, metrics.advanceWidth(rows.text(row, "name")));
            return widest;
        }""",
    'a loop that measures through a function': """
        function advance(text) {
            return metrics.advanceWidth(text);
        }
        function widest() {
            let most = 0;
            for (let row = 0; row < model.rowCount(); ++row) {
                most = Math.max(most, advance(model.text(row)));
            }
            return most;
        }""",
    'a loop over a renamed count': """
        function widest() {
            const n = model.count;
            let row = 0, most = 0;
            while (row < n)
                most = Math.max(most, metrics.advanceWidth(model.text(row++)));
            return most;
        }""",
    'texts collected, then measured': """
        readonly property var names: {
            const all = [];
            for (let i = 0; i < rows.count; ++i)
                all.push(rows.text(i, "name"));
            return all;
        }
        readonly property real w: names.reduce(
            (most, name) => Math.max(most, metrics.advanceWidth(name)), 0)""",
    "DataTable's own measuring": """
        columns: [naturalTextColumnWidth("name", qsTr("Name"))]""",
}
ALLOWED = {
    'a loop that measures nothing': """
        function only() {
            for (let row = 0; row < rows.count; ++row)
                if (rows.text(row, "enabled") === "true")
                    return row;
            return -1;
        }
        readonly property real w: metrics.advanceWidth("0.000")""",
    'the chips of one row': """
        function chips(tags) {
            let width = 0;
            for (const tag of tags)
                width += metrics.advanceWidth(tag.label);
            return width;
        }""",
    'a comment': """
        // for (row < rows.count) metrics.advanceWidth(text); naturalTextColumnWidth("name")""",
}


def self_test() -> int:
    """Each planted loop is refused and each allowed text passes."""
    wrong = []
    with tempfile.TemporaryDirectory() as folder:
        planted = Path(folder) / 'Planted.qml'
        for cases, refused in ((PLANTED, True), (ALLOWED, False)):
            for what, code in cases.items():
                planted.write_text(f'Item {{{code}\n}}\n', encoding='utf-8')
                if (main([str(planted)], quiet=True) == 1) != refused:
                    wrong.append(
                        f'table_widths: {what} was {"accepted" if refused else "refused"}'
                    )
        # A file with an exception keeps its places and gets no new one.
        loop = PLANTED['a loop that measures']
        for name, allowed in EXCEPTIONS.items():
            kept = Path(folder) / name
            for count, refused in ((allowed, False), (allowed + 1, True)):
                kept.write_text('Item {' + loop * count + '\n}\n', encoding='utf-8')
                if (main([str(kept)], quiet=True) == 1) != refused:
                    verdict = 'accepted' if refused else 'refused'
                    wrong.append(f'table_widths: {count} places in {name} were {verdict}')
    for line in wrong:
        print(line, file=sys.stderr)
    return 1 if wrong else 0


def main(arguments: list[str], *, quiet: bool = False) -> int:
    """Check the files given, or app/qml."""
    if arguments == ['--self-test']:
        return self_test()
    roots = [Path(argument) for argument in arguments] or [Path('app/qml')]
    files = [
        f for root in roots for f in ([root] if root.is_file() else sorted(root.rglob('*.qml')))
    ]
    if not files:
        print('table_widths: no QML file found', file=sys.stderr)
        return 1
    found = []
    for f in files:
        places = [] if f.name in SHARED else problems(f)
        allowed = EXCEPTIONS.get(f.name, 0)
        if len(places) > allowed:
            found += places
            if allowed:
                found.append(f'{f}: {len(places)} places, {allowed} allowed')
    if found and not quiet:
        print('\n'.join(found), file=sys.stderr)
        print(
            'table_widths: declare the column to DataTable (columnKinds, columnTexts) instead; '
            'see ADR-0103 T5',
            file=sys.stderr,
        )
    return 1 if found else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
