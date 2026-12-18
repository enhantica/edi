#!/usr/bin/env python3
"""Every menu that loads measured data or an instrument file is a LoadFileMenu (ADR-0017 §4).

The file types come from the core's tables, so no other QML file may:

- hold a list or a filter of measured-data or instrument file types;
- use the FileFamilies type, which hands those tables to the menu;
- open a data or instrument file chooser outside a handler declared inside a LoadFileMenu.

A type belongs to one family of its table only. `.cif` and `.h5` are types of other files too: the
routes that name them for structures, experiments and projects are listed in OTHER_ROUTES, each by
its file and text, and the browser choosers for other files in OTHER_CHOOSERS.
"""

import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from display_glyphs import block, strip_comments

ROOT = Path(__file__).resolve().parents[2]
MENU = 'app/qml/Components/LoadFileMenu.qml'
DATA_TABLES = 'core/src/file_families.cpp'
INSTRUMENT_TABLE = 'core/src/instrument_file.cpp'
# A family's name is written out, or is the dictionary's title of a category.
FAMILY = re.compile(r'\{"([\w-]+)", ("[^"]+"|category_label\("\w+"\)), \{((?:"\.\w+"(?:, )?)+)\}')
OTHER_ROUTES = {
    'app/qml/Main.qml': {
        'edi project archives (*.zip *.h5)',
        'NeXus projects (*.h5)',
        '.h5',  # the ending a project saved as one file gets
    },
    'app/qml/Pages/Experiment/ExperimentsGroup.qml': {
        '.edi .cif',
        'Experiment files (*.cif *.edi)',
        'CIF files (*.cif)',
    },
    'app/qml/Pages/Project/GetStartedGroup.qml': {'.h5'},  # Save project as
    'app/qml/Pages/Structure/StructuresGroup.qml': {
        '.cif .mcif .edi',
        'Structure files (*.cif *.mcif *.edi)',
        'CIF files (*.cif *.mcif)',
    },
}
OTHER_CHOOSERS = {
    'app/qml/Main.qml': {'importer.webAccept'},  # another program's project
    'app/qml/Components/FeedbackDialog.qml': {'""'},  # attachments, any file
}
# A list of types (".xye,.xy", "*.irf *.prm") or a chooser's filter ("Data files (*.xye)").
LITERAL = re.compile(r'"((?:[^"\\\n]|\\.)*)"|\'((?:[^\'\\\n]|\\.)*)\'|`([^`]*)`')
TYPES_ONLY = re.compile(r'\s*(?:\*?\.\w+[\s,;]*)+')
GLOB = re.compile(r'\*(\.\w+)')
# The calls that open a data or instrument chooser. A new one is added here. WebFiles.openFiles
# counts unless OTHER_CHOOSERS lists its file and first argument.
CHOOSERS = re.compile(
    r'\bchooseExperimentData\s*\(|\b(?:dataDialog|instrumentDialog)\.(?:open\s*\(|visible\s*=[^=])'
    r'|\bWebFiles\.openFiles\s*\(\s*(?P<asked>[^,)]*)'
)
HANDLER = re.compile(r'^\s*on\w+Chosen\s*:', re.MULTILINE)


def families(root: Path = ROOT) -> list[tuple[str, dict[str, list[str]]]]:
    """The tables, each a map of family key to its file types."""
    data = (root / DATA_TABLES).read_text(encoding='utf-8')
    tables = []
    for name in ('powder', 'single_crystal'):
        start = data.index(f'{name}{{')
        tables.append((name, data[start : data.index('};', start)]))
    text = (root / INSTRUMENT_TABLE).read_text(encoding='utf-8')
    start = text.index('formats{')
    tables.append(('instrument', text[start : text.index('};', start)]))
    listed = []
    for name, table in tables:
        held: dict[str, list[str]] = {}
        for key, program, types in FAMILY.findall(table):
            # One line holds both programs' instrument files, as in file_families.cpp.
            line = 'gsas' if program in {'"GSAS"', '"GSAS-II"'} else key
            held.setdefault(line, []).extend(re.findall(r'\.\w+', types))
        listed.append((name, held))
    return listed


def line_names(root: Path = ROOT) -> set[str]:
    """The objectName of every line the app's LoadFileMenus build."""
    tables = dict(families(root))
    names = set()
    for path in (root / 'app/qml').rglob('*.qml'):
        text = strip_comments(path.read_text(encoding='utf-8'))
        for match in re.finditer(r'\bLoadFileMenu\s*\{', text):
            body = block(text, match.start())
            prefix = re.search(r'\bnamePrefix:\s*"([^"]+)"', body)
            if prefix is None:
                continue
            if 'LoadFileMenu.InstrumentFile' in body:
                names |= {f'{prefix[1]}.{key}' for key in tables['instrument']}
            else:
                keys = [*tables['powder'], *tables['single_crystal']]
                names |= {f'{prefix[1]}.{key}' for key in keys}
                others = ('Series', 'Folder', 'Web', 'Address')
                names |= {f'{prefix[1]}{line}' for line in others}
    return names


def own_types(literal: str, types: set[str]) -> list[str]:
    held = (
        re.findall(r'\.\w+', literal) if TYPES_ONLY.fullmatch(literal) else GLOB.findall(literal)
    )
    return sorted({item.lower() for item in held} & types)


def findings(root: Path = ROOT) -> list[str]:
    found = []
    tables = families(root)
    for name, table in tables:
        if not table:
            found.append(f'no file families read from the {name} table')
        owners: dict[str, str] = {}
        for key, types in table.items():
            for kind in types:
                if kind in owners:
                    found.append(f'{name} families: {kind} is in {owners[kind]} and {key}')
                owners[kind] = key
    types = {kind for _, table in tables for held in table.values() for kind in held}
    for path in sorted((root / 'app/qml').rglob('*.qml')):
        where = path.relative_to(root)
        if where == Path(MENU):
            continue
        text = strip_comments(path.read_text(encoding='utf-8'))

        def at(position: int, text: str = text, where: Path = where) -> str:
            return f'{where}:{text.count(chr(10), 0, position) + 1}'

        for match in LITERAL.finditer(text):
            literal = next(filter(None, match.groups()), '')
            held = own_types(literal, types)
            if held and literal not in OTHER_ROUTES.get(where.as_posix(), set()):
                found.append(f'{at(match.start())}: {" ".join(held)} come from the core families')
        found.extend(
            f'{at(match.start())}: only LoadFileMenu uses FileFamilies'
            for match in re.finditer(r'\bFileFamilies\b', text)
        )
        handlers = []
        for menu in re.finditer(r'\bLoadFileMenu\s*\{', text):
            body = block(text, menu.start())
            for handler in HANDLER.finditer(body):
                start = menu.start() + handler.start()
                line_end = text.index('\n', start + len(handler[0]))
                end = line_end
                if '{' in text[start:line_end]:
                    end = start + len(block(text, start))
                handlers.append((start, end))
        found.extend(
            f'{at(match.start())}: a file chooser opens outside a LoadFileMenu handler'
            for match in CHOOSERS.finditer(text)
            if not any(start < match.start() < end for start, end in handlers)
            and (match['asked'] or '').strip() not in OTHER_CHOOSERS.get(where.as_posix(), set())
        )
    return found


def main() -> int:
    found = findings()
    for line in found:
        print(line, file=sys.stderr)
    return 1 if found else 0


if __name__ == '__main__':
    sys.exit(main())
