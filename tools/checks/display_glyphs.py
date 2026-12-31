#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
r"""Every non-ASCII character the app can display, and the bundled font that draws it.

The Edi Sans and Edi Mono faces carry the Noto glyphs that PT Sans and PT Mono lack.
This keeps text in bundled fonts without runtime fallback (ADR-0015 §10). Legend marks
are drawn shapes, and Font Awesome draws the interface icons.

The census reads app and core string literals, the app's authored text resources, and display
names from the linked crysta dictionary. Native placeholders also check the C++ sources of the
linked crysta so coverage holds across calls and forwarded errors. --write regenerates
data/display-glyphs.json from those sources and the font files. --check compares the
census with the sources and font files (edi ADR-0125).
Each row records the character's source sites and the face that has the glyph.
An icon measure must use the font from the item drawing it, including an invisible Text measure.
"""

from __future__ import annotations

import argparse
import json
import os
import re
import struct
import sys
from collections.abc import Iterator
from html import unescape
from html.entities import html5
from pathlib import Path

import yaml

ROOT = Path(__file__).resolve().parents[2]
CENSUS = ROOT / 'data' / 'display-glyphs.json'
SOURCES = [
    ('app/qml', ('.qml', '.js')),
    ('app/docs', ('.js',)),
]
EDI_NATIVE_DIRS = ('app/src', 'core/src', 'core/include')
CRYSTA_NATIVE_DIRS = ('src', 'include')
CPP_SUFFIXES = {
    '.c',
    '.cc',
    '.cpp',
    '.cxx',
    '.h',
    '.hh',
    '.hpp',
    '.hxx',
    '.inc',
    '.inl',
    '.ipp',
    '.tpp',
}
REPORT_SCRIPT = 'data/report/report.js'
JSON_RESOURCES = (
    'app/examples/metadata.json',
    'app/examples/tags.json',
    'data/distribution.json',
    'data/releases.json',
)
TEXT_RESOURCES = ('app/data/labels.tsv', 'data/changelog.md', 'CITATION.cff')
GUI_COMPONENTS = Path('src/EasyApplication/Gui/Resources/Fonts')
BASE_FONTS = ROOT / 'build/app/_deps/gui_components-src' / GUI_COMPONENTS
EDI_FONTS = ROOT / 'app/resources/fonts'
FONTS = {
    'Edi Sans': [
        EDI_FONTS / 'PT_Sans/EdiSans-Regular.ttf',
        EDI_FONTS / 'PT_Sans/EdiSans-Bold.ttf',
        EDI_FONTS / 'PT_Sans/EdiSans-Italic.ttf',
        EDI_FONTS / 'PT_Sans/EdiSans-BoldItalic.ttf',
    ],
    'Edi Mono': [EDI_FONTS / 'PT_Mono/EdiMono-Regular.ttf'],
    'Edi Sans Light': [EDI_FONTS / 'Noto_Sans/EdiSans-Light.ttf'],
    'Edi Sans ExtraLight': [EDI_FONTS / 'Noto_Sans/EdiSans-ExtraLight.ttf'],
    'Baloo 2': [
        EDI_FONTS / 'Baloo_2/Baloo2-Regular.ttf',
        EDI_FONTS / 'Baloo_2/Baloo2-SemiBold.ttf',
    ],
    'Encode Sans': [BASE_FONTS / 'Encode_Sans/EncodeSans-Regular.ttf'],
    'Font Awesome': [BASE_FONTS / 'FontAwesome/Font Awesome 5 Free-Solid-900.otf'],
}
# The sites drawn in other families than Edi Sans: a path, or a path and one character in it.
SITE_FONTS = {
    # These literals are drawn by labels that set the icon family.
    ('app/qml/Base/Gui/Elements/CheckIndicator.qml', '\uf00c'): ('Font Awesome',),
    ('app/qml/Base/Gui/Elements/ComboBox.qml', '\uf0d7'): ('Font Awesome',),
    ('app/qml/Pages/Analysis/ParametersGroup.qml', '\uf0d7'): ('Font Awesome',),
    'app/qml/Components/HomeIntro.qml': ('Baloo 2',),
    'app/qml/Components/Wordmark.qml': ('Baloo 2',),
    # The fit's status, its values drawn in PT Mono and its names and tooltips in PT Sans.
    'app/qml/Components/StatusBar.qml': ('Edi Sans', 'Edi Mono'),
    'app/qml/Globals/FitOutcomes.qml': ('Edi Sans', 'Edi Mono'),
    'app/src/fit_view_model.cpp': ('Edi Sans', 'Edi Mono'),
    # The fit's change arrow, split out of the status text and drawn by its own Text.
    ('app/qml/Components/StatusBar.qml', '\u2192'): ('Encode Sans',),
    ('app/src/fit_view_model.cpp', '\u2192'): ('Encode Sans',),
    # The arrow between two values, drawn in Encode Sans while the digits keep the value's font.
    ('app/qml/Components/DigitText.qml', '\u2192'): ('Encode Sans',),
    # DigitText's split of its text into runs, ported to C++; the arrow it finds is drawn as above.
    ('app/src/app_info.cpp', '\u2192'): ('Encode Sans',),
}
# The dictionary's names reach the pages at run time, through the display bridge.
DICTIONARY = 'data/dictionary/parameters.yaml'
DICTIONARY_SITE = f'crysta:{DICTIONARY}'
# The sources whose strings never reach the app's pages: the terminal report and progress line,
# and the JSON writer, whose line separators are escapes, never shown.
NOT_SHOWN = {'core/src/report.cpp', 'core/src/json.cpp'}
# crysta compares the start of a file or a line with this mark and leaves the mark out; no message
# holds it. Only this literal in this file: the character anywhere else is a finding.
BYTE_ORDER_MARK = ('crysta:src/core/text_util.hpp', '\ufeff')
# The release notes' three section headings carry an emoji before the name; the What's new
# dialog reads the name after it and draws its own icon, so the emoji is never drawn. Only
# these headings, only in the notes the dialog reads.
NOTE_HEADINGS = re.compile(
    r'(?:^|(?<=^## ))(?:\u2795 (?=Added$)|\U0001F504 (?=Changed$)|\U0001F41E (?=Fixed$))',
    re.MULTILINE,
)
NOTE_SITES = {'app/src/desktop_updates.cpp', 'data/changelog.md'}

LITERAL = re.compile(
    r'"(?:[^"\\\n]|\\[\s\S])*"'
    r"|'(?:[^'\\\n]|\\[\s\S])*'"
    r'|`(?:[^`\\]|\\[\s\S])*`'
)
JS_ESCAPE = re.compile(r'\\(?:\\|u\{([0-9a-fA-F]+)\}|u([0-9a-fA-F]{4})|x([0-9a-fA-F]{2}))')
CPP_LITERAL = re.compile(
    r'''(?:u8|[uUL])?(?:R"(?P<delimiter>[^\s()\\]{0,16})\((?P<raw>.*?)\)(?P=delimiter)"'''
    r"""|"(?P<string>(?:[^"\\\n]|\\.)*)"|'(?P<character>(?:[^'\\\n]|\\.)*)')""",
    re.DOTALL,
)
CPP_ESCAPE = re.compile(
    r'\\(?:\\|u([0-9a-fA-F]{4})|U([0-9a-fA-F]{8})|x([0-9a-fA-F]+)|([0-7]{1,3}))'
)
ENTITY = re.compile(r'&(?:#[xX][0-9a-fA-F]+|#[0-9]+|[a-zA-Z][a-zA-Z0-9]+);')
QCHAR = re.compile(r'QChar\(\s*0x([0-9a-fA-F]+)\s*\)')
METRICS = re.compile(r'\b(?P<kind>TextMetrics|FontMetrics|Text)\s*\{')
HIDDEN_TEXT = re.compile(r'^\s*(?:visible:\s*false|opacity:\s*0)\s*$', re.MULTILINE)
COPIED_FONT = re.compile(r'^\s*font:\s*([\w.]+\.font)\s*$', re.MULTILINE)


def strip_comments(text: str, *, cpp: bool = False) -> str:
    """The text with // and /* */ comments blanked, string literals kept (lines stay)."""
    out = []
    i = 0
    n = len(text)
    while i < n:
        c = text[i]
        literal = CPP_LITERAL.match(text, i) if cpp and c in '"RuUL' else None
        if c in '"\'`' or literal:
            match = literal or LITERAL.match(text, i)
            end = match.end() if match else i + 1
            out.append(text[i:end])
            i = end
        elif text.startswith('//', i):
            end = text.find('\n', i)
            end = n if end < 0 else end
            out.append(' ' * (end - i))
            i = end
        elif text.startswith('/*', i):
            end = text.find('*/', i + 2)
            end = n if end < 0 else end + 2
            out.append(''.join('\n' if ch == '\n' else ' ' for ch in text[i:end]))
            i = end
        else:
            out.append(c)
            i += 1
    return ''.join(out)


def rich_text(text: str) -> str:
    """Decode named and numeric HTML references once."""

    def entity(match: re.Match[str]) -> str:
        spelling = match[0]
        if spelling.startswith('&#') or spelling[1:] in html5:
            return unescape(spelling)
        return spelling

    return ENTITY.sub(entity, text)


def decoded(literal: str) -> str:
    """Decode JavaScript escapes and join UTF-16 surrogate pairs."""

    def character(match: re.Match[str]) -> str:
        code = match[1] or match[2] or match[3]
        return chr(int(code, 16)) if code else '\\'

    text = JS_ESCAPE.sub(character, literal).encode('utf-16-le', 'surrogatepass')
    return rich_text(text.decode('utf-16-le', 'surrogatepass'))


def cpp_bytes(literal: re.Match[str]) -> bytes:
    """Decode a C++ token before concatenation, so hex digits stop at the token boundary."""
    if literal['raw'] is not None:
        return literal['raw'].encode('utf-8')
    text = literal['string'] if literal['string'] is not None else literal['character']
    token = bytearray()
    end = 0
    for escaped in CPP_ESCAPE.finditer(text):
        token.extend(text[end : escaped.start()].encode('utf-8'))
        if escaped[3] or escaped[4]:
            value = int(escaped[3], 16) if escaped[3] else int(escaped[4], 8)
            wide = literal[0].startswith(('u"', 'U"', 'L"', "u'", "U'", "L'"))
            token.extend(chr(value).encode('utf-8') if wide else bytes([value]))
        elif escaped[1] or escaped[2]:
            token.extend(chr(int(escaped[1] or escaped[2], 16)).encode('utf-8'))
        else:
            token.extend(b'\\')
        end = escaped.end()
    token.extend(text[end:].encode('utf-8'))
    return bytes(token)


def cpp_strings(text: str) -> Iterator[str]:
    """Decode adjacent string tokens together, including UTF-8 split across tokens."""
    end = 0
    parts = []
    for literal in CPP_LITERAL.finditer(text):
        if parts and text[end : literal.start()].strip():
            yield rich_text(b''.join(parts).decode('utf-8', 'ignore'))
            parts.clear()
        parts.append(cpp_bytes(literal))
        end = literal.end()
    if parts:
        yield rich_text(b''.join(parts).decode('utf-8', 'ignore'))


def fonts_of(relative: str, ch: str) -> tuple[str, ...]:
    """Return the bundled families used at a source site."""
    return SITE_FONTS.get((relative, ch), SITE_FONTS.get(relative, ('Edi Sans',)))


def crysta_source() -> Path:
    """The crysta source whose dictionary the app links."""
    named = os.environ.get('CRYSTA_CONSUMER_SRC')
    return Path(named) if named else ROOT / 'build/crysta-src'


def dictionary_characters() -> set[str]:
    """The non-ASCII characters of the dictionary's titles, labels, units and option names."""
    path = crysta_source() / DICTIONARY
    try:
        data = yaml.safe_load(path.read_text(encoding='utf-8'))
    except (OSError, yaml.YAMLError) as error:
        sys.exit(f"display_glyphs: cannot read crysta's dictionary at {path}: {error}")
    texts = []
    for category in data.get('categories') or []:
        texts += [category.get('title'), category.get('loop_title')]
    for entry in list(data.get('parameters') or []) + list(data.get('items') or []):
        texts += [entry.get('display_name'), entry.get('display_units')]
        texts += [option.get('display_name') for option in entry.get('options') or []]
        for variant in (entry.get('variants') or {}).values():
            if isinstance(variant, dict):
                texts += [variant.get('display_name'), variant.get('display_units')]
    return {ch for text in texts if text for ch in rich_text(str(text)) if ord(ch) >= 128}


def qml_font_regions(text: str) -> list[tuple[int, int, str]]:
    """Locate text bindings that inherit a specific placeholder or measurement face."""
    regions = []
    for match in re.finditer(r'\b(?:EmptyStateLabel|TextMetrics|TextInput|Label)\s*\{', text):
        body = block(text, match.start())
        if match[0].startswith('EmptyStateLabel') or 'Fonts.secondFontFamily' in body:
            family = 'Edi Sans ExtraLight'
        elif 'Fonts.notoSansLight' in body:
            family = 'Edi Sans Light'
        else:
            continue
        regions.append((match.start(), match.start() + len(body), family))
    for match in re.finditer(r'(?m)^([ \t]*)defaultInfo\s*:', text):
        # A binding's continuation lines end at the next sibling or the end of its object.
        following = re.search(rf'\n[ \t]{{0,{len(match[1])}}}(?=\S)', text[match.end() :])
        end = match.end() + following.start() if following else len(text)
        regions.append((match.start(), end, 'Edi Sans ExtraLight'))
    return regions


def qml_strings(text: str) -> Iterator[tuple[str, str | None]]:
    """Yield the literal and the role of the QML item that displays it."""
    regions = qml_font_regions(text)
    for match in LITERAL.finditer(text):
        family = next(
            (role for start, end, role in reversed(regions) if start <= match.start() < end),
            None,
        )
        yield decoded(match[0]), family


# These properties cross into native code. ExtraLight checks the native sources as a whole,
# including exception text from functions called through headers or across the engine boundary.
NATIVE_TEXT_BINDINGS = {
    ('app/qml/Components/AssistantPanel.qml', 'panel.assistant.connectionLabel'),
    ('app/qml/Components/CorrelationChart.qml', 'chart.correlations.emptyText'),
    # The online search's message line: the search's progress and message (OnlineSearch), and the
    # download's outcome, its own literals or a refusal the native load forwards
    # (OnlineDelivery.refused).
    ('app/qml/Components/OnlineLoadDialog.qml', 'delivery.message'),
    ('app/qml/Components/OnlineLoadDialog.qml', 'dialog.search.message'),
    ('app/qml/Components/OnlineLoadDialog.qml', 'dialog.search.progress'),
    ('app/qml/Pages/Report/ReportCorrelations.qml', 'chart.correlations.empty_text'),
    ('app/qml/Components/ScanViewChart.qml', 'chart.scan.error'),
}
RUNTIME_TEXT_BINDINGS = {('app/qml/Pages/Project/DescriptionTab.qml', 'tab.project.name')}
QML_TEXT_BINDING = re.compile(
    r'(?m)(?:^|(?<=[{;]))([ 	]*)'
    r'(?:(?:readonly\s+)?property\s+\w+\s+)?'
    r'(?P<name>[A-Za-z_]\w*)[ 	]*:(?![=:])'
)
QML_REFERENCE = re.compile(r'\b(?:[A-Za-z_]\w*\.)*[A-Za-z_]\w*\b')


def mask_literals(text: str) -> str:
    """Keep offsets while hiding punctuation inside string literals."""
    return LITERAL.sub(lambda match: re.sub(r'[^\n]', ' ', match[0]), text)


def qml_bindings(text: str) -> Iterator[tuple[str, int, str]]:
    """Read QML property bindings and their source offsets."""
    masked = mask_literals(text)
    for match in QML_TEXT_BINDING.finditer(masked):
        start = match.end()
        end = re.search(
            rf';|}}|\n[ \t]{{0,{len(match[1])}}}(?=[\w}}])',
            masked[start:],
        )
        stop = start + end.start() if end else len(text)
        yield match['name'], match.start(), text[start:stop]


def text_references(expression: str) -> set[str]:
    """Collect references that supply text, including arguments and both conditional branches."""
    references = {
        ref
        for match in LITERAL.finditer(expression)
        if match[0].startswith('`')
        for part in re.findall(r'\$\{([^{}]*)\}', match[0])
        for ref in text_references(part)
    }
    # The predicate does not supply display text. A nested ternary has another question mark
    # before its branch, so discard that predicate as well.
    masked = mask_literals(expression)
    for branch in masked.split(':'):
        values = branch.rsplit('?', 1)[-1]
        for match in QML_REFERENCE.finditer(values):
            ref = match[0]
            if values[match.end() :].lstrip().startswith('('):
                if ref not in {'qsTr', 'qsTranslate', 'arg'}:
                    references.add(ref)
            elif ref not in {'true', 'false', 'null', 'undefined'}:
                references.add(ref)
    return references


def cpp_display_strings(text: str) -> Iterator[str]:
    """Decode literal and numeric character expressions on the same source surface."""
    yield from cpp_strings(text)
    yield from (chr(int(match[1], 16)) for match in QCHAR.finditer(text))


def qml_scopes(text: str) -> tuple[dict[int, int], dict[int, int]]:
    """Index brace ownership and end offsets for QML bindings."""
    owners = {-1: -1}
    ends = {-1: len(text)}
    stack = [-1]
    masked = mask_literals(text)
    for match in re.finditer(r'[{}]', masked):
        offset = match.start()
        if match[0] == '{':
            owners[offset] = stack[-1]
            stack.append(offset)
        elif len(stack) > 1:
            ends[stack.pop()] = offset
    return owners, ends


def qml_owner(offset: int, ends: dict[int, int]) -> int:
    """Find the smallest scope containing a binding."""
    return max(start for start, end in ends.items() if start <= offset <= end)


def qml_components(text: str, owners: dict[int, int]) -> dict[int, int]:
    """Group IDs within their own QML component, including inline components."""
    components = {-1: -1}
    masked = mask_literals(text)
    for scope, parent in owners.items():
        prefix = masked[masked.rfind('\n', 0, scope) + 1 : scope]
        if parent == -1 or re.search(r'\b(?:Component|component\s+\w+\s*:\s*[\w.]+)\s*$', prefix):
            components[scope] = scope
        else:
            components[scope] = components[parent]
    return components


def local_binding(
    ref: str,
    scope: int,
    owners: dict[int, int],
    components: dict[int, int],
    ids: dict[tuple[int, str], list[int]],
    definitions: dict[tuple[int, str], list[str]],
) -> tuple[int, list[str]]:
    """Resolve the actual object of a qualified property, or its lexical owner."""
    qualifier, dot, name = ref.rpartition('.')
    if dot:
        if qualifier == 'parent':
            target = owners[scope]
            return target, definitions.get((target, name), [])
        while scope != -1:
            candidates = ids.get((components[scope], qualifier), [])
            if candidates:
                target = candidates[0]
                return target, definitions.get((target, name), []) if len(candidates) == 1 else []
            scope = owners[components[scope]]
        return -1, []
    while scope != -1:
        candidates = definitions.get((scope, name), [])
        if candidates:
            return scope, candidates
        scope = owners[scope]
    return -1, []


def bound_qml_strings(path: Path) -> Iterator[tuple[str, str, str]]:
    """Carry the drawing face through its correctly scoped QML and native sources."""
    relative = path.relative_to(ROOT).as_posix()
    text = strip_comments(path.read_text(encoding='utf-8'))
    regions = qml_font_regions(text)
    if not regions:
        return
    owners, ends = qml_scopes(text)
    components = qml_components(text, owners)
    definitions = {}
    ids = {}
    bindings = []
    for name, start, value in qml_bindings(text):
        scope = qml_owner(start, ends)
        bindings.append((name, start, scope, value))
        definitions.setdefault((scope, name), []).append(value)
        if name == 'id':
            ids.setdefault((components[scope], value.strip()), []).append(scope)
    for name, start, scope, expression in bindings:
        if name not in {'text', 'placeholderText', 'defaultInfo'}:
            continue
        for left, right, role in regions:
            if not left <= start < right:
                continue
            if name != 'defaultInfo' and text.index('{', left) != scope:
                continue
            for source, value in bound_values(
                expression, scope, owners, components, ids, definitions, (relative, role)
            ):
                yield source, value, role


def bound_values(
    expression: str,
    scope: int,
    owners: dict[int, int],
    components: dict[int, int],
    ids: dict[tuple[int, str], list[int]],
    definitions: dict[tuple[int, str], list[str]],
    site: tuple[str, str],
) -> Iterator[tuple[str, str]]:
    """Resolve local aliases and recognize native text checked by the source census."""
    path, role = site
    pending = [(scope, expression)]
    seen = set()
    while pending:
        owner, value = pending.pop()
        if (owner, value) in seen:
            continue
        seen.add((owner, value))
        yield from ((path, decoded(match[0])) for match in LITERAL.finditer(value))
        for ref in text_references(value):
            target, candidates = local_binding(ref, owner, owners, components, ids, definitions)
            binding = (path, ref)
            if len(candidates) == 1:
                pending.append((target, candidates[0]))
            elif role == 'Edi Sans ExtraLight' and binding in NATIVE_TEXT_BINDINGS:
                continue
            elif binding not in RUNTIME_TEXT_BINDINGS:
                raise ValueError(f'{path}: declare the font census source of {ref!r}')


def authored_strings(path: Path) -> Iterator[tuple[str, str | None]]:
    """Read display literals and their font roles without treating comments as text."""
    cpp = path.suffix in CPP_SUFFIXES
    text = strip_comments(path.read_text(encoding='utf-8'), cpp=cpp)
    if path.suffix == '.qml':
        yield from qml_strings(text)
    elif cpp:
        yield from ((value, None) for value in cpp_display_strings(text))
    else:
        yield from ((decoded(match[0]), None) for match in LITERAL.finditer(text))


def native_declarations(
    root: Path, directories: tuple[str, ...], *, crysta: bool = False
) -> Iterator[tuple[str, str, str]]:
    """Check all native literals that could reach an ExtraLight placeholder."""
    for directory in directories:
        source_dir = root / directory
        if not source_dir.is_dir():
            raise ValueError(f'native glyph source directory is missing: {source_dir}')
        for path in sorted(source_dir.rglob('*')):
            if path.suffix not in CPP_SUFFIXES or not path.is_file():
                continue
            relative = path.relative_to(root).as_posix()
            site = f'crysta:{relative}' if crysta else relative
            characters = {
                ch
                for value, _ in authored_strings(path)
                for ch in (NOTE_HEADINGS.sub('', value) if site in NOTE_SITES else value)
                if ord(ch) >= 128 and (site, value) != BYTE_ORDER_MARK
            }
            for ch in characters:
                yield site, ch, 'Edi Sans ExtraLight'
                if not crysta and relative not in NOT_SHOWN:
                    for font in fonts_of(relative, ch):
                        yield site, ch, font


def declarations() -> Iterator[tuple[str, str, str]]:
    """Yield the source sites with non-ASCII text and their drawing fonts."""
    for ch in dictionary_characters():
        yield DICTIONARY_SITE, ch, 'Edi Sans'
        yield DICTIONARY_SITE, ch, 'Edi Sans ExtraLight'
    yield from native_declarations(ROOT, EDI_NATIVE_DIRS)
    yield from native_declarations(crysta_source(), CRYSTA_NATIVE_DIRS, crysta=True)
    sources = [ROOT / REPORT_SCRIPT]
    sources.extend(
        path
        for directory, suffixes in SOURCES
        for path in sorted((ROOT / directory).rglob('*'))
        if path.suffix in suffixes and path.is_file()
    )
    for path in sources:
        relative = path.relative_to(ROOT).as_posix()
        for value, role in authored_strings(path):
            for ch in {ch for ch in value if ord(ch) >= 128}:
                for font in (role,) if role else fonts_of(relative, ch):
                    yield relative, ch, font
    for path in sorted((ROOT / 'app/qml').rglob('*.qml')):
        for source, value, role in bound_qml_strings(path):
            for ch in {ch for ch in value if ord(ch) >= 128}:
                yield source, ch, role
    resources = [ROOT / path for path in JSON_RESOURCES]
    resources.extend((ROOT / 'app/tutorials').rglob('*.json'))
    for path in resources:
        relative = path.relative_to(ROOT).as_posix()
        resource = json.loads(path.read_text(encoding='utf-8'))
        yield from json_characters(resource, relative)
    for relative in TEXT_RESOURCES:
        text = (ROOT / relative).read_text(encoding='utf-8')
        text = rich_text(NOTE_HEADINGS.sub('', text) if relative in NOTE_SITES else text)
        yield from ((relative, ch, 'Edi Sans') for ch in set(text) if ord(ch) >= 128)


def json_characters(
    value: object, relative: str, font: str = 'Edi Sans'
) -> Iterator[tuple[str, str, str]]:
    """Yield the characters of resource strings after JSON escapes have been decoded."""
    if isinstance(value, dict):
        for key, child in value.items():
            is_icon = relative == 'app/examples/tags.json' and key == 'glyph'
            family = 'Font Awesome' if is_icon else font
            yield from json_characters(child, relative, family)
    elif isinstance(value, list):
        for child in value:
            yield from json_characters(child, relative, font)
    elif isinstance(value, str):
        for ch in set(rich_text(value)):
            if font == 'Font Awesome' or ord(ch) >= 128:
                yield relative, ch, font


def scan() -> dict[str, dict]:
    """Each displayed character, by its drawing font, with the files using it."""
    found: dict[str, dict] = {}
    sites = sorted(set(declarations()), key=lambda site: (site[0] != DICTIONARY_SITE, *site))
    for relative, ch, font in sites:
        code = f'U+{ord(ch):04X}'
        entry = found.setdefault(
            f'{code} {font}', {'char': ch, 'code': code, 'font': font, 'sites': []}
        )
        entry['sites'].append(relative)
    return found


def cmap_format4(data: bytes, start: int) -> set[int]:
    segments = struct.unpack('>H', data[start + 6 : start + 8])[0] // 2

    def array(at: int, kind: str = 'H') -> tuple[int, ...]:
        return struct.unpack(f'>{segments}{kind}', data[at : at + 2 * segments])

    ends = array(start + 14)
    starts = array(start + 16 + 2 * segments)
    deltas = array(start + 16 + 4 * segments, 'h')
    range_base = start + 16 + 6 * segments
    offsets = array(range_base)
    codes = set()
    for s in range(segments):
        for c in range(starts[s], ends[s] + 1):
            if offsets[s] == 0:
                glyph = (c + deltas[s]) & 0xFFFF
            else:
                at = range_base + 2 * s + offsets[s] + 2 * (c - starts[s])
                glyph = struct.unpack('>H', data[at : at + 2])[0]
                glyph = (glyph + deltas[s]) & 0xFFFF if glyph else 0
            if glyph and c != 0xFFFF:
                codes.add(c)
    return codes


def cmap_format12(data: bytes, start: int) -> set[int]:
    codes = set()
    for g in range(struct.unpack('>I', data[start + 12 : start + 16])[0]):
        at = start + 16 + 12 * g
        first, last, glyph = struct.unpack('>III', data[at : at + 12])
        codes.update(c for k, c in enumerate(range(first, last + 1)) if glyph + k != 0)
    return codes


def table(path: Path, data: bytes, name: bytes) -> int:
    """The offset of a font's table."""
    for i in range(struct.unpack('>H', data[4:6])[0]):
        tag, _, offset, _ = struct.unpack('>4sIII', data[12 + 16 * i : 28 + 16 * i])
        if tag == name:
            return offset
    raise ValueError(f'{path}: no {name.decode()} table')


def weight(path: Path) -> int:
    """The face's weight class (OS/2 usWeightClass: 400 regular, 700 bold, 900 black)."""
    data = path.read_bytes()
    os2 = table(path, data, b'OS/2')
    return struct.unpack('>H', data[os2 + 4 : os2 + 6])[0]


def cmap_codepoints(path: Path) -> set[int]:
    """The code points a TrueType or OpenType font maps to a glyph (cmap format 12, else 4)."""
    data = path.read_bytes()
    cmap = table(path, data, b'cmap')
    formats = {}
    for i in range(struct.unpack('>H', data[cmap + 2 : cmap + 4])[0]):
        offset = struct.unpack('>I', data[cmap + 8 + 8 * i : cmap + 12 + 8 * i])[0]
        start = cmap + offset
        formats.setdefault(struct.unpack('>H', data[start : start + 2])[0], start)
    if 12 in formats:
        return cmap_format12(data, formats[12])
    if 4 in formats:
        return cmap_format4(data, formats[4])
    raise ValueError(f'{path}: no format 4 or 12 cmap')


def coverage(gui_components: Path | None = None) -> dict[str, dict]:
    """Read each style separately, including the two light faces."""
    fonts = {}
    for name, bundled in FONTS.items():
        paths = [
            gui_components / GUI_COMPONENTS / path.relative_to(BASE_FONTS)
            if gui_components is not None and path.is_relative_to(BASE_FONTS)
            else path
            for path in bundled
        ]
        faces = {}
        for path in paths:
            codes = cmap_codepoints(path)
            missing_ascii = set(range(32, 127)) - codes
            if name != 'Font Awesome' and missing_ascii:
                missing = ''.join(map(chr, sorted(missing_ascii)))
                raise ValueError(f'{path.name} lacks printable ASCII: {missing!r}')
            faces[path.name] = codes
        fonts[name] = {'faces': faces, 'weight': weight(paths[0])}
    return fonts


def configured_gui_components() -> Path | None:
    """Read an offline source override from the existing app build."""
    cache = ROOT / 'build/app/CMakeCache.txt'
    if cache.is_file():
        override = re.search(
            r'^FETCHCONTENT_SOURCE_DIR_GUI_COMPONENTS:\w+=(.+)$',
            cache.read_text(encoding='utf-8'),
            re.MULTILINE,
        )
        if override:
            return Path(override[1])
    named = os.environ.get('EDI_GUI_COMPONENTS_SRC')
    return Path(named) if named else None


def resolved(entry: dict, fonts: dict[str, dict]) -> dict:
    """The font that draws the character and the weight of its face."""
    family = entry['font']
    face = fonts[family]
    if all(ord(entry['char']) in codes for codes in face['faces'].values()):
        return {'drawn_by': family, 'weight': face['weight']}
    return {'drawn_by': None, 'weight': None}


def block(text: str, start: int) -> str:
    """The braced QML object starting at the first brace from `start`."""
    depth = 0
    tokens = re.compile(rf'{LITERAL.pattern}|(?P<brace>[{{}}])')
    for match in tokens.finditer(text, text.index('{', start)):
        brace = match['brace']
        if brace is None:
            continue
        depth += 1 if brace == '{' else -1
        if depth == 0:
            return text[start : match.end()]
    return text[start:]


def icon_metrics() -> list[dict]:
    """The QML objects that measure an icon and the source of their font.

    An icon is measured in the font it is drawn in, copied from the drawn item (`font: x.font`); a
    font built from the family alone can resolve another face of it, one without the glyph, and the
    platform's fonts are searched (the free column's arrow measure did, on macOS).
    """
    rows = []
    for path in sorted((ROOT / 'app/qml').rglob('*.qml')):
        relative = path.relative_to(ROOT).as_posix()
        text = strip_comments(path.read_text(encoding='utf-8'))
        for match in METRICS.finditer(text):
            body = block(text, match.start())
            if match['kind'] == 'Text' and not HIDDEN_TEXT.search(body):
                continue
            icon = 'iconsFamily' in body or any(
                0xE000 <= ord(ch) <= 0xF8FF for m in LITERAL.finditer(body) for ch in decoded(m[0])
            )
            if icon:
                copied = COPIED_FONT.search(body)
                rows.append({'site': relative, 'font': copied[1] if copied else None})
    return rows


# The one icon size that is not a shared tier: the Fit button draws the Auto fit wand a little
# larger (the owner, 2026-12-14). It holds only as this whole binding on that file's root object.
WAND_SIZE = (
    'app/qml/Components/StatusBarFitButton.qml',
    'showsWand ? Math.round(EaStyle.Sizes.fontPixelSize * 1.1) : EaStyle.Sizes.smallIconPixelSize',
)


def qml_root(owners: dict[int, int]) -> int:
    """The brace of the file's root object."""
    return min(
        (start for start, owner in owners.items() if owner == -1 and start != -1), default=-1
    )


def root_icon_size(text: str) -> str | None:
    """The initializer of the root object's own iconPixelSize declaration, if it has one."""
    owners, ends = qml_scopes(text)
    root = qml_root(owners)
    declaration = re.compile(r'\s*(?:readonly\s+)?property\s+int\s+iconPixelSize\b')
    for name, offset, expression in qml_bindings(text):
        if (
            name == 'iconPixelSize'
            and declaration.match(text, offset)
            and qml_owner(offset, ends) == root
        ):
            return expression.strip()
    return None


def icon_size_property_findings(path: Path, text: str, shared_size: re.Pattern[str]) -> list[str]:
    """Every iconPixelSize binding, inline or over several lines, must be a shared size."""
    relative = path.relative_to(ROOT).as_posix()
    owners, ends = qml_scopes(text)
    root = qml_root(owners)
    findings = []
    for name, offset, expression in qml_bindings(text):
        if name != 'iconPixelSize':
            continue
        value = expression.strip()
        if shared_size.fullmatch(value):
            continue
        if (relative, value) == WAND_SIZE and qml_owner(offset, ends) == root:
            continue
        line = text.count('\n', 0, offset) + 1
        findings.append(f'{relative}:{line}: use a shared icon pixel size')
    return findings


def icon_size_findings() -> list[str]:
    """Keep icon labels on the three shared sizes, including font overrides."""
    labels = re.compile(r'\b(?:Text|Label|IconLabel)\s*\{')
    icon_family = re.compile(
        r'^\s*font\.family:[^\n]*(?:\.iconsFamily|resolvedIcon\.family)', re.MULTILINE
    )
    size_binding = re.compile(r'^\s*font\.pixelSize:[ \t]*(\S[^\n]*)', re.MULTILINE)
    tier = r'EaStyle\.Sizes\.(?:small|medium|large)IconPixelSize'
    shared_size = re.compile(rf'(?:[\w.]+ \? {tier} : )?{tier}')
    line_icon_size = re.compile(r'\breadonly property int iconPixelSize: ([^\n]+)')
    findings = []
    for path in sorted((ROOT / 'app/qml').rglob('*.qml')):
        text = strip_comments(path.read_text(encoding='utf-8'))
        rows = [
            (row.start(), row.start() + len(block(text, row.start())))
            for row in re.finditer(r'\b(?:TableRow|ListViewDelegate)\s*\{', text)
        ]
        for match in labels.finditer(text):
            body = block(text, match.start())
            if not icon_family.search(body):
                continue
            size = size_binding.search(body)
            if size and shared_size.fullmatch(size[1].strip()):
                in_table_row = any(start < match.start() < end for start, end in rows)
                # A caret, as the combo box draws it (\uf0d7) or by name.
                disclosure = 'Fonts.icon("fa-solid:caret-down")' in body or '"\\uf0d7"' in body
                title = path.name == 'GroupBox.qml' and bool(re.search(r'\bcontrol\.icon\b', body))
                title = title or (
                    path.name == 'AppPreferencesDialog.qml' and 'groupTitle.icon' in body
                )
                title = title or (path.name == 'IconLink.qml' and 'link.fontIcon' in body)
                if title and size[1].strip() != 'EaStyle.Sizes.mediumIconPixelSize':
                    line = text.count('\n', 0, match.start()) + 1
                    findings.append(
                        f'{path.relative_to(ROOT)}:{line}: use Medium for '
                        + ('a link icon' if path.name == 'IconLink.qml' else 'a group title icon')
                    )
                elif (
                    path.name == 'TagChip.qml'
                    and size[1].strip() != 'EaStyle.Sizes.smallIconPixelSize'
                ):
                    line = text.count('\n', 0, match.start()) + 1
                    findings.append(
                        f'{path.relative_to(ROOT)}:{line}: use Small for a tag chip icon'
                    )
                elif (
                    in_table_row
                    and not disclosure
                    and size[1].strip() != 'EaStyle.Sizes.mediumIconPixelSize'
                ):
                    line = text.count('\n', 0, match.start()) + 1
                    findings.append(
                        f'{path.relative_to(ROOT)}:{line}: use Medium for a table icon'
                    )
                continue
            if (
                path.name == 'IconLine.qml'
                and size
                and size[1] == 'isIcon ? line.iconPixelSize : line.pixelSize'
                and (line_size := line_icon_size.search(text))
                and line_size[1] == 'EaStyle.Sizes.mediumIconPixelSize'
            ):
                continue
            # Its root's iconPixelSize, a shared size by default, which every binding below keeps
            # to a shared size.
            if (
                path.relative_to(ROOT).as_posix() == 'app/qml/Components/FitStatusItem.qml'
                and size
                and size[1] == 'control.iconPixelSize'
                and (default := root_icon_size(text)) is not None
                and shared_size.fullmatch(default)
            ):
                continue
            line = text.count('\n', 0, match.start()) + 1
            findings.append(f'{path.relative_to(ROOT)}:{line}: use a shared icon pixel size')
        findings += icon_size_property_findings(path, text, shared_size)
    return findings


ICON_GLYPHS = ROOT / 'app/qml/Base/Gui/Style/IconGlyphs.js'
# The faces Fonts.icon() draws from (app/qml/Base/Gui/Style/Fonts.qml), by icon style. The base
# ships no Font Awesome Regular face, so that loader never becomes ready and fa-regular names draw
# in Solid.
ICON_FACES = {
    'ed-solid': EDI_FONTS / 'Icons/ed-solid.ttf',
    'ed-light': EDI_FONTS / 'Icons/ed-light.ttf',
    'ed-tech': EDI_FONTS / 'Icons/ed-tech.ttf',
    'fa-solid': BASE_FONTS / 'FontAwesome/Font Awesome 5 Free-Solid-900.otf',
}
ED_STYLES = ('ed-solid', 'ed-light', 'ed-tech')
ICON_TOKEN = re.compile(
    r'["\'](ed|ed-solid|ed-light|ed-tech|fa-solid|fa-regular):([a-z0-9-]+)["\']'
)
# BarButton draws "ed:" + iconName.
BAR_ICON_NAME = re.compile(r'^\s*iconName:\s*"([a-z0-9-]+)"', re.MULTILINE)
ICON_SOURCES = [
    ('app/qml', ('.qml', '.js')),
    ('app/src', tuple(CPP_SUFFIXES)),
    ('core/src', tuple(CPP_SUFFIXES)),
    ('app/examples', ('.json',)),
]
RESOLVED_ICON = re.compile(r'readonly property var (\w+): EaStyle\.Fonts\.icon\(')


def icon_maps() -> dict[str, dict]:
    """The name tables of IconGlyphs.js that Fonts.icon() reads."""
    text = ICON_GLYPHS.read_text(encoding='utf-8')
    maps = {}
    for name in ('edi', 'faSolid', 'faRegular', 'faFromEdi'):
        match = re.search(rf'^var {name} = (\{{.*?^\}});', text, re.MULTILINE | re.DOTALL)
        if match is None:
            raise ValueError(f'{ICON_GLYPHS.relative_to(ROOT)}: no {name} table')
        maps[name] = json.loads(match[1])
    return maps


def icon_faces(gui_components: Path | None) -> dict[str, set[int]]:
    faces = {}
    for style, bundled in ICON_FACES.items():
        path = bundled
        if gui_components is not None and bundled.is_relative_to(BASE_FONTS):
            path = gui_components / GUI_COMPONENTS / bundled.relative_to(BASE_FONTS)
        faces[style] = cmap_codepoints(path)
    return faces


def icon_tokens() -> dict[str, list[str]]:
    """Every icon token the app names, with the files naming it."""
    tokens: dict[str, set[str]] = {}
    for folder, suffixes in ICON_SOURCES:
        for path in sorted((ROOT / folder).rglob('*')):
            if path.suffix not in suffixes or path == ICON_GLYPHS or not path.is_file():
                continue
            text = path.read_text(encoding='utf-8')
            site = str(path.relative_to(ROOT))
            found = {f'{m[1]}:{m[2]}' for m in ICON_TOKEN.finditer(text)}
            if path.suffix == '.qml':
                found |= {f'ed:{name}' for name in BAR_ICON_NAME.findall(text)}
            for token in found:
                tokens.setdefault(token, set()).add(site)
    return {token: sorted(sites) for token, sites in sorted(tokens.items())}


def resolve_icon(token: str, maps: dict[str, dict]) -> list[tuple[str, int | None]]:
    """The faces and code point Fonts.icon() draws a token with.

    An ed token is drawn in each of the three styles a user can choose, else in Font Awesome.
    """
    prefix, name = token.split(':', 1)
    if prefix.startswith('ed'):
        code = maps['edi'].get(name)
        if code is not None:
            return [(style, code) for style in (ED_STYLES if prefix == 'ed' else (prefix,))]
        name = maps['faFromEdi'].get(name, '')
    return [('fa-solid', maps['faSolid'].get(name))]


def icon_rows(gui_components: Path | None) -> list[dict]:
    maps = icon_maps()
    faces = icon_faces(gui_components)
    rows = []
    for token, sites in icon_tokens().items():
        drawn = resolve_icon(token, maps)
        code = drawn[0][1]
        rows.append({
            'token': token,
            'code': None if code is None else f'U+{code:04X}',
            'faces': [ICON_FACES[style].name for style, _ in drawn],
            'missing_in': [
                ICON_FACES[style].name for style, c in drawn if c is None or c not in faces[style]
            ],
            'sites': sites,
        })
    return rows


def icon_family_findings() -> list[str]:
    """Find icons drawn without their resolved family and style.

    An item drawing a resolved icon takes that icon's family and style, so no text font reaches the
    platform's fallback for it.
    """
    findings = []
    for path in sorted((ROOT / 'app/qml').rglob('*.qml')):
        text = path.read_text(encoding='utf-8')
        for match in RESOLVED_ICON.finditer(text):
            name = match[1]
            start = text.rindex('{', 0, match.start())
            body = block(text, start)
            line = text.count('\n', 0, match.start()) + 1
            if not re.search(rf'\b{name}\.text\b', body):
                continue
            # Set on the drawing item, or passed with the style to the font it is drawn in.
            site = f'{path.relative_to(ROOT)}:{line}'
            findings.extend(
                f'{site}: the icon is drawn without {name}.{part}'
                for part in ('family', 'style')
                if not re.search(rf'\b{name}\.{part}\b', body)
            )
    return findings


def print_icon_findings(rows: list[dict]) -> int:
    findings = [
        f'{row["token"]} has no glyph in {", ".join(row["missing_in"])} at {row["sites"][0]}'
        for row in rows
        if row['missing_in']
    ]
    findings.extend(icon_family_findings())
    for finding in findings:
        print(f'display_glyphs: {finding}', file=sys.stderr)
    return len(findings)


def write(found: dict[str, dict], fonts: dict[str, dict], icons: list[dict]) -> int:
    rows = [
        {**found[key], **resolved(found[key], fonts)}
        for key in sorted(found, key=lambda k: (ord(found[k]['char']), found[k]['font']))
    ]
    metrics = icon_metrics()
    if print_font_findings(rows, metrics, fonts) + print_icon_findings(icons):
        return 1
    census = {'characters': rows, 'icon_metrics': metrics, 'icons': icons}
    CENSUS.write_text(json.dumps(census, indent=1, ensure_ascii=False) + '\n', encoding='utf-8')
    print(
        f'display_glyphs: wrote {len(rows)} character/font pairs, {len(metrics)} icon metrics, '
        f'{len(icons)} icon tokens'
    )
    return 0


def print_font_findings(rows: list[dict], metrics: list[dict], fonts: dict[str, dict]) -> int:
    """Report each missing glyph or copied icon font and count the findings."""
    findings = [
        f'{row["code"]} {row["char"]!r} missing in {face} at {", ".join(row["sites"])}'
        for row in rows
        for face, codes in fonts[row['font']]['faces'].items()
        if ord(row['char']) not in codes
    ]
    findings.extend(
        f'{site}: use the PT Sans separator \u203a or words in tutorial text'
        for row in rows
        if row['char'] == '→' and row['font'] == 'Edi Sans'
        for site in row['sites']
        if site == 'app/qml/Components/TutorialPanel.qml' or site.startswith('app/tutorials/')
    )
    findings.extend(
        f'{row["site"]}: an icon is measured in a font not copied from the item drawing it'
        for row in metrics
        if row['font'] is None
    )
    for finding in findings:
        print(f'display_glyphs: {finding}', file=sys.stderr)
    return len(findings)


def check(found: dict[str, dict], fonts: dict[str, dict], icons: list[dict]) -> int:
    """Check real glyph coverage and compare the current sources with the census."""
    census = json.loads(CENSUS.read_text(encoding='utf-8'))
    by_key = {f'{row["code"]} {row["font"]}': row for row in census['characters']}
    findings = icon_size_findings()
    metrics = icon_metrics()
    font_findings = print_font_findings(list(found.values()), metrics, fonts)
    if metrics != census['icon_metrics']:
        findings.append('the icon metrics changed (run --write)')
    font_findings += print_icon_findings(icons)
    if icons != census.get('icons'):
        findings.append('the icon tokens changed (run --write)')
    for key, entry in found.items():
        name = f'{entry["code"]} {entry["char"]!r}'
        row = by_key.get(key)
        if row is None:
            findings.append(f'{name} in {entry["font"]} at {entry["sites"][0]} is not recorded')
        elif sorted(row['sites']) != sorted(entry['sites']):
            findings.append(f'{name}: its sites changed (run --write)')
        if row is not None:
            now = resolved(entry, fonts)
            if (row['drawn_by'], row['weight']) != (now['drawn_by'], now['weight']):
                findings.append(f'{name}: recorded {row["drawn_by"]}, fonts say {now["drawn_by"]}')
    for key, row in by_key.items():
        name = f'{row["code"]} {row["char"]!r}'
        if key not in found:
            findings.append(f'{name} is recorded but no longer in the sources (run --write)')
    for finding in findings:
        print(f'display_glyphs: {finding}', file=sys.stderr)
    total = len(findings) + font_findings
    print(
        f'display_glyphs: {len(found)} character/font pairs, {len(icons)} icon tokens, '
        f'{total} findings'
    )
    return int(bool(total))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument('--write', action='store_true')
    mode.add_argument('--check', action='store_true')
    parser.add_argument(
        '--gui-components-src',
        type=Path,
        help='the pinned gui-components source used by the app build',
    )
    args = parser.parse_args()
    gui_components = args.gui_components_src or configured_gui_components()
    try:
        fonts = coverage(gui_components)
        icons = icon_rows(gui_components)
    except (OSError, ValueError, struct.error) as error:
        print(f'display_glyphs: cannot check bundled fonts: {error}', file=sys.stderr)
        return 1
    try:
        found = scan()
    except (OSError, ValueError) as error:
        print(f'display_glyphs: {error}', file=sys.stderr)
        return 1
    if args.check:
        return check(found, fonts, icons)
    return write(found, fonts, icons)


if __name__ == '__main__':
    sys.exit(main())
