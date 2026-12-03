# SPDX-License-Identifier: BSD-3-Clause
"""Shared icon references and shipped assets."""

import hashlib
import json
import os
import re
import runpy
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
REFERENCE = json.loads(
    (ROOT / 'tests/fixtures/icon_set/reference.json').read_text(encoding='utf-8')
)
GLYPHS = REFERENCE['glyphs']
STYLES = ('ed-solid', 'ed-light', 'ed-tech')
PREFIX = r'ed(?:-solid|-light|-tech)?'
NAME = r'[a-z0-9][a-z0-9-]*'
COLON_REF = re.compile(rf"""['"`](ed(?:-[a-z][a-z-]*)?):({NAME})['"`]""")
WEB_REFS = (
    COLON_REF,
    re.compile(rf':({PREFIX})-({NAME}):'),
    re.compile(rf"""(?<![\w-])({PREFIX})/({NAME})(?=\.svg\b|['"\s,\]])"""),
)


def references(paths, suffixes, patterns):
    result = subprocess.run(
        ['git', 'grep', '-IlzE', '(^|[^[:alnum:]_-])ed(-[a-z-]+)?[:/]|:ed-', '--', *paths],
        cwd=ROOT,
        capture_output=True,
        check=False,
    )
    if result.returncode != 1:
        result.check_returncode()
    refs = set()
    for path in result.stdout.decode().split('\0'):
        if Path(path).suffix not in suffixes:
            continue
        source = (ROOT / path).read_text(encoding='utf-8')
        for pattern in patterns:
            refs.update((path, style, name) for style, name in pattern.findall(source))
    return refs


def unknown_names(refs):
    return sorted(
        f'{path}: {style}:{name}'
        for path, style, name in refs
        if name not in GLYPHS or style not in {'ed', *STYLES}
    )


def test_qml_icon_references():
    refs = references(('app/qml',), {'.qml', '.js'}, (COLON_REF,))
    unknown = unknown_names(refs)
    assert refs, 'The desktop QML must use the shared icon set'
    assert not unknown, 'Every QML icon name must exist in the shared glyph table'


def test_website_icon_references():
    refs = references(
        ('website', 'mkdocs.yml', 'zensical.toml'),
        {'.md', '.toml', '.yaml', '.yml', '.py', '.json', '.html', '.js'},
        WEB_REFS,
    )
    unknown = unknown_names(refs)
    assert refs, 'The website must use the shared icon set'
    assert not unknown, 'Every website icon name must exist in the shared glyph table'
    module = runpy.run_path(str(ROOT / 'website/icon_fonts.py'))
    assert module['glyphs']() == GLYPHS, 'Website templates must use the shared codepoints'
    assert module['STYLES'] == {'ed': 'ed-solid', **dict(zip(STYLES, STYLES, strict=True))}, (
        'Website templates must expose all three icon styles and default to Solid'
    )


def test_report_icon_references():
    path = ROOT / 'data/report/report.js'
    source = path.read_text(encoding='utf-8')
    match = re.search(r'(?m)^const ICONS = (\{.*?^\});', source, re.DOTALL)
    assert match, 'The offline report must provide a shared icon path table'
    script = source[: match.start()] + source[match.end() :]
    refs = set(COLON_REF.findall(script))
    assert refs, 'The report toolbar must use the shared icon set'
    unknown = unknown_names(
        (path.relative_to(ROOT).as_posix(), style, name) for style, name in refs
    )
    assert not unknown, 'Every report icon name must exist in the shared glyph table'
    icons = json.loads(match[1])
    absent = sorted(
        f'{style}:{name}'
        for style, name in refs
        if not icons.get(f'{style}:{name}', '').startswith('M')
    )
    assert not absent, 'Every report toolbar icon must have a nonempty offline SVG path'


def test_shipped_icon_fonts_equal_reference():
    pin_path = ROOT / 'tools/motif/pin.json'
    assert pin_path.is_file(), 'The shipped icon fonts must name one pinned Motif commit'
    pin = json.loads(pin_path.read_text(encoding='utf-8'))
    commit = pin['commit']
    assert re.fullmatch(r'[0-9a-f]{40}', commit), 'The Motif pin must name a full commit SHA'
    assert commit == REFERENCE['commit'], (
        'Regenerate the independent icon reference from the newly pinned Motif commit'
    )
    font_dirs = {
        'ttf': 'app/resources/fonts/Icons',
        'woff2': 'website/surfaces/docs/assets/gui-icons',
    }
    motif = os.environ.get('MOTIF_PATH')
    motif_paths = (
        subprocess
        .check_output(['git', '-C', motif, 'ls-tree', '-r', '-z', '--name-only', commit])
        .decode()
        .split('\0')
        if motif
        else ()
    )
    mismatches = []
    for extension, directory in font_dirs.items():
        for style in STYLES:
            filename = f'{style}.{extension}'
            relative = f'{directory}/{filename}'
            font = ROOT / relative
            if not font.is_file():
                mismatches.append(relative)
                continue
            content = font.read_bytes()
            expected = REFERENCE['sha256'][filename]
            if (
                hashlib.sha256(content).hexdigest() != expected
                or pin['files'].get(relative) != expected
            ):
                mismatches.append(relative)
            if motif:
                (path,) = [path for path in motif_paths if Path(path).name == filename]
                upstream = subprocess.check_output([
                    'git',
                    '-C',
                    motif,
                    'show',
                    f'{commit}:{path}',
                ])
                if content != upstream:
                    mismatches.append(relative)
    assert not mismatches, 'The six shipped icon fonts must match the pinned Motif build'


def test_motif_sources_are_absent():
    paths = (ROOT / 'icons', ROOT / 'tools/icons')
    remaining = [path for path in paths if path.exists() or path.is_symlink()]
    assert not remaining, 'The icon catalogue and builder must live only in Motif'


def test_qml_resolver_maps_every_glyph_in_each_style():
    style_dir = ROOT / 'app/qml/Base/Gui/Style'
    glyph_file = style_dir / 'IconGlyphs.js'
    assert glyph_file.is_file(), 'QML must ship the shared glyph resolver'
    fonts_qml = style_dir / 'Fonts.qml'
    assert re.search(
        r"""^import ["']IconGlyphs\.js["'] as Glyphs$""",
        fonts_qml.read_text(encoding='utf-8'),
        re.MULTILINE,
    ), 'QML Fonts must import the shared glyph map'
    result = subprocess.run(
        [
            'node',
            '-e',
            r"""
            const fs = require('node:fs');
            const vm = require('node:vm');
            const expected = JSON.parse(fs.readFileSync(0, 'utf8'));
            const glyphSource = fs.readFileSync(process.argv[1], 'utf8');
            const qmlSource = fs.readFileSync(process.argv[2], 'utf8');
            const context = vm.createContext({});
            vm.runInContext(glyphSource.replace(/^\.pragma library\s*$/m, ''), context);
            if (Object.keys(context.edi).length !== Object.keys(expected).length)
                throw Error('The QML glyph map must have exactly the shared glyph names');
            const fonts = ['ed-solid', 'ed-light', 'ed-tech'];
            const resolver = {
                Glyphs: context,
                FontLoader: { Ready: 1 },
                edSolid: { status: 1, name: fonts[0] },
                edLight: { status: 1, name: fonts[1] },
                edTech: { status: 1, name: fonts[2] },
                fontAwesomeRegular: { status: 1, name: 'Font Awesome Regular' },
                fontAwesomeSolid: { status: 1, name: 'Font Awesome Solid' },
            };
            const methods = /^    function (ediFont|icon)\([^\n]*\n[\s\S]*?^    }/gm;
            for (const [definition] of qmlSource.matchAll(methods))
                vm.runInNewContext(definition, resolver);
            for (const style of fonts) {
                resolver.iconStyle = style;
                for (const [name, code] of Object.entries(expected)) {
                    for (const prefix of ['ed', style]) {
                        const ref = prefix + ':' + name;
                        const actual = resolver.icon(ref);
                        if (actual.family !== style || actual.text !== String.fromCodePoint(code))
                            throw Error(style + ' resolves ' + ref + ' incorrectly');
                    }
                }
            }
            """,
            str(glyph_file),
            str(fonts_qml),
        ],
        input=json.dumps(GLYPHS),
        capture_output=True,
        text=True,
        check=False,
    )
    print(result.stderr, end='')
    assert result.returncode == 0, 'The QML resolver must return each glyph in all three families'
