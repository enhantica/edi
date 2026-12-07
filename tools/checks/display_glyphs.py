#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
r"""Every non-ASCII character the app can display, and the bundled font that draws it.

Every character the app shows comes from a bundled font, at the face it is drawn with; none comes
from the platform (edi ADR-0033). The app draws text in PT Sans and PT Mono, with the bundled Noto
Sans and Noto Sans Mono substituted behind them for the characters they lack (the Greek letters,
the subscripts; see engine_setup.cpp), and icons in Font Awesome Solid. A character no bundled font
of the chain has sends Qt to the system's fonts; on macOS that search goes through FreeType and
logs "Failed to create FreeType font engine". Legend marks are drawn shapes, not characters.

The census reads app and core string literals, the app's authored text resources, and display
names from the linked crysta dictionary. --write regenerates data/display-glyphs.json from those
sources and the font files. --check also checks the census against both sources and font files
(edi ADR-0125).
Each row records the character's source sites, font chain, and the face that has the glyph.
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
    ('app/src', ('.cpp', '.hpp')),
    ('core/src', ('.cpp', '.hpp')),
    ('core/include', ('.hpp',)),
]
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
FONTS = {
    'PT Sans': [
        BASE_FONTS / 'PT_Sans/PTSans-Regular.ttf',
        BASE_FONTS / 'PT_Sans/PTSans-Bold.ttf',
        BASE_FONTS / 'PT_Sans/PTSans-Italic.ttf',
    ],
    'PT Mono': [BASE_FONTS / 'PT_Mono/PTMono-Regular.ttf'],
    'Noto Sans': [ROOT / 'app/resources/fonts/Noto_Sans/NotoSans-Regular.ttf'],
    'Noto Sans Light': [ROOT / 'app/resources/fonts/Noto_Sans/NotoSans-Light.ttf'],
    'Noto Sans Mono': [ROOT / 'app/resources/fonts/Noto_Sans_Mono/NotoSansMono-Regular.ttf'],
    'Baloo 2': [
        ROOT / 'app/resources/fonts/Baloo_2/Baloo2-Regular.ttf',
        ROOT / 'app/resources/fonts/Baloo_2/Baloo2-SemiBold.ttf',
    ],
    'Encode Sans': [BASE_FONTS / 'Encode_Sans/EncodeSans-Regular.ttf'],
    'Font Awesome': [BASE_FONTS / 'FontAwesome/Font Awesome 5 Free-Solid-900.otf'],
}
# The fonts Qt tries in turn for a text in each family; the Noto fonts are substituted behind PT's
# (engine_setup.cpp).
CHAINS = {
    'PT Sans': ['PT Sans', 'Noto Sans', 'Noto Sans Mono'],
    'PT Mono': ['PT Mono', 'Noto Sans Mono'],
    'Noto Sans': ['Noto Sans'],
    'Noto Sans Light': ['Noto Sans Light'],
    'Baloo 2': ['Baloo 2'],
    'Encode Sans': ['Encode Sans'],
    'Font Awesome': ['Font Awesome'],
}
# The sites drawn in other families than PT Sans alone: a path, or a path and one character in it.
SITE_FONTS = {
    # These literals are drawn by labels that set the icon family.
    ('app/qml/Base/Gui/Elements/CheckIndicator.qml', '\uf00c'): ('Font Awesome',),
    ('app/qml/Base/Gui/Elements/ComboBox.qml', '\uf0d7'): ('Font Awesome',),
    ('app/qml/Pages/Analysis/ParametersGroup.qml', '\uf0d7'): ('Font Awesome',),
    'app/qml/Components/HomeIntro.qml': ('Baloo 2',),
    'app/qml/Components/Wordmark.qml': ('Baloo 2',),
    # The Wyckoff list, drawn in Noto Sans (AtomSitesGroup).
    'app/src/structure_view_model.cpp': ('Noto Sans',),
    # The fit's status, its values drawn in PT Mono and its names and tooltips in PT Sans.
    'app/qml/Components/StatusBar.qml': ('PT Sans', 'PT Mono'),
    'app/qml/Globals/FitOutcomes.qml': ('PT Sans', 'PT Mono'),
    'app/src/fit_view_model.cpp': ('PT Sans', 'PT Mono'),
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
    return SITE_FONTS.get((relative, ch), SITE_FONTS.get(relative, ('PT Sans',)))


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


def declarations() -> Iterator[tuple[str, str, str]]:
    """Yield the source sites with non-ASCII text and their drawing fonts."""
    for ch in dictionary_characters():
        yield DICTIONARY_SITE, ch, 'PT Sans'
    sources = [ROOT / REPORT_SCRIPT]
    sources.extend(
        path
        for directory, suffixes in SOURCES
        for path in sorted((ROOT / directory).rglob('*'))
        if path.suffix in suffixes and path.is_file()
    )
    for path in sources:
        relative = path.relative_to(ROOT).as_posix()
        if relative in NOT_SHOWN:
            continue
        cpp = path.suffix in {'.cpp', '.hpp'}
        text = strip_comments(path.read_text(encoding='utf-8'), cpp=cpp)
        strings = (
            cpp_strings(text) if cpp else (decoded(match[0]) for match in LITERAL.finditer(text))
        )
        characters = {ch for string in strings for ch in string}
        characters |= {chr(int(match[1], 16)) for match in QCHAR.finditer(text)}
        for ch in characters:
            if ord(ch) >= 128:
                for font in fonts_of(relative, ch):
                    yield relative, ch, font
    resources = [ROOT / path for path in JSON_RESOURCES]
    resources.extend((ROOT / 'app/tutorials').rglob('*.json'))
    for path in resources:
        relative = path.relative_to(ROOT).as_posix()
        resource = json.loads(path.read_text(encoding='utf-8'))
        yield from json_characters(resource, relative)
    for relative in TEXT_RESOURCES:
        text = rich_text((ROOT / relative).read_text(encoding='utf-8'))
        yield from ((relative, ch, 'PT Sans') for ch in set(text) if ord(ch) >= 128)


def json_characters(
    value: object, relative: str, font: str = 'PT Sans'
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
    """Each bundled family's shared code points and its first face's weight."""
    fonts = {}
    for name, bundled in FONTS.items():
        paths = [
            gui_components / GUI_COMPONENTS / path.relative_to(BASE_FONTS)
            if gui_components is not None and path.is_relative_to(BASE_FONTS)
            else path
            for path in bundled
        ]
        codes = set.intersection(*[cmap_codepoints(p) for p in paths])
        missing_ascii = set(range(32, 127)) - codes
        if name != 'Font Awesome' and missing_ascii:
            missing = ''.join(map(chr, sorted(missing_ascii)))
            raise ValueError(f'{name} lacks printable ASCII: {missing!r}')
        fonts[name] = {'codes': codes, 'weight': weight(paths[0])}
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


def drawn_by(ch: str, font: str, fonts: dict[str, dict]) -> str | None:
    """The first font of the chain that has the character, or None."""
    return next((name for name in CHAINS[font] if ord(ch) in fonts[name]['codes']), None)


def resolved(entry: dict, fonts: dict[str, dict]) -> dict:
    """The font that draws the character and the weight of its face."""
    drawn = drawn_by(entry['char'], entry['font'], fonts)
    return {'drawn_by': drawn, 'weight': fonts[drawn]['weight'] if drawn else None}


def block(text: str, start: int) -> str:
    """The braced QML object starting at the first brace from `start`."""
    depth = 0
    for i in range(text.index('{', start), len(text)):
        depth += {'{': 1, '}': -1}.get(text[i], 0)
        if depth == 0:
            return text[start : i + 1]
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
                disclosure = 'Fonts.icon("fa-solid:caret-down")' in body
                if (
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
            line = text.count('\n', 0, match.start()) + 1
            findings.append(f'{path.relative_to(ROOT)}:{line}: use a shared icon pixel size')
    return findings


def write(found: dict[str, dict], fonts: dict[str, dict]) -> int:
    rows = [
        {**found[key], **resolved(found[key], fonts)}
        for key in sorted(found, key=lambda k: (ord(found[k]['char']), found[k]['font']))
    ]
    metrics = icon_metrics()
    if print_font_findings(rows, metrics):
        return 1
    census = {'characters': rows, 'icon_metrics': metrics}
    CENSUS.write_text(json.dumps(census, indent=1, ensure_ascii=False) + '\n', encoding='utf-8')
    print(f'display_glyphs: wrote {len(rows)} character/font pairs, {len(metrics)} icon metrics')
    return 0


def print_font_findings(rows: list[dict], metrics: list[dict]) -> int:
    """Report each missing glyph or copied icon font and count the findings."""
    findings = [
        f'{row["code"]} {row["char"]!r} in no font of the {row["font"]} chain'
        f' at {", ".join(row["sites"])}'
        for row in rows
        if row['drawn_by'] is None
    ]
    findings.extend(
        f'{site}: use the PT Sans separator \u203a or words in tutorial text'
        for row in rows
        if row['char'] == '→' and row['font'] == 'PT Sans' and row['drawn_by'] != 'PT Sans'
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


def check(found: dict[str, dict], fonts: dict[str, dict]) -> int:
    """Check real glyph coverage and compare the current sources with the census."""
    census = json.loads(CENSUS.read_text(encoding='utf-8'))
    by_key = {f'{row["code"]} {row["font"]}': row for row in census['characters']}
    findings = icon_size_findings()
    metrics = icon_metrics()
    font_findings = print_font_findings(
        [{**entry, **resolved(entry, fonts)} for entry in found.values()], metrics
    )
    if metrics != census['icon_metrics']:
        findings.append('the icon metrics changed (run --write)')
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
    print(f'display_glyphs: {len(found)} character/font pairs, {total} findings')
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
    try:
        fonts = coverage(args.gui_components_src or configured_gui_components())
    except (OSError, ValueError, struct.error) as error:
        print(f'display_glyphs: cannot check bundled fonts: {error}', file=sys.stderr)
        return 1
    found = scan()
    if args.check:
        return check(found, fonts)
    return write(found, fonts)


if __name__ == '__main__':
    sys.exit(main())
