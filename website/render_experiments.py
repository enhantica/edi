#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Render experiment tags and a searchable catalogue from native app metadata."""

from __future__ import annotations

import argparse
import hashlib
import html
import json
import re
import shutil
import subprocess
from itertools import starmap
from pathlib import Path

import yaml
from icon_fonts import glyphs as edi_icon_glyphs

ROOT = Path(__file__).resolve().parent
DOCS = ROOT / 'surfaces/docs'
ASSETS = DOCS / 'assets/reference'
APP_EXAMPLES = ROOT.parent / 'app/examples/metadata.json'
PROJECTS = ROOT.parent / 'docs/user/cli/projects.yml'


def badge(family: str, token: str, *, prefix: str = '../') -> str:
    definitions = json.loads((ASSETS / 'experiment-tags.json').read_text())
    item = definitions['tags'][family][token]
    icon = item.get('icon', '')
    glyph = chr(edi_icon_glyphs()[icon[3:]]) if icon.startswith('ed:') else item.get('glyph', '')
    symbol = (
        f'<span class="ed-reference-icon" aria-hidden="true">{html.escape(glyph)}</span>'
        if glyph
        else ''
    )
    return (
        f'<a class="ed-tag ed-tag--{item["tone"]}" data-ed-tag="{family}" '
        f'data-ed-token="{html.escape(token, quote=True)}" '
        f'href="{prefix}user-guide/glossary/#{item["anchor"]}" '
        f'title="{html.escape(item["meaning"], quote=True)}">'
        f'{symbol}{html.escape(item["label"])}</a>'
    )


def replace(path: Path, key: str, content: str) -> None:
    start, end = '<!-- ' + key + ' -->', '<!-- /' + key + ' -->'
    text = path.read_text(encoding='utf-8')
    if start not in text:
        text += '\n\n' + start + '\n' + end + '\n'
    text, count = re.subn(
        re.escape(start) + '.*?' + re.escape(end),
        lambda _: start + '\n' + content + '\n' + end,
        text,
        flags=re.DOTALL,
    )
    if count != 1:
        raise ValueError(f'Duplicate marker {key}: {path}')
    path.write_text(text, encoding='utf-8')


def _write_tag_css(registry: dict) -> None:
    css = [
        '/* Generated from the app experiment tag registry. */',
        (
            '.ed-tag {display:inline-flex;align-items:center;gap:.28em;white-space:nowrap;'
            'border-radius:3px;padding:.08em .38em;margin:.12em .16em .12em '
            '0;font-size:.82em;line-height:1.5;text-decoration:none!important}'
        ),
        '.ed-tag .ed-reference-icon {margin:0}',
        (
            '.ed-tag:hover,.ed-tag:focus-visible {text-decoration:underline!important;'
            'outline-offset:2px}'
        ),
        # Two controls to a line, each the same width and height; the reset is square, beside the
        # search field (the owner, 2026-11-08).
        (
            '.ed-example-filters {display:grid;grid-template-columns:repeat(2,minmax(0,1fr));'
            'gap:.5rem;margin-block:.7rem}'
        ),
        (
            '.ed-example-filters input,.ed-example-filters select,.ed-example-filters button '
            '{font:inherit;box-sizing:border-box;height:2.4em;width:100%;min-width:0;'
            'padding:.4em .6em;border:1px solid var(--md-default-fg-color--lightest);'
            'border-radius:5px;background:var(--md-default-bg-color);'
            'color:var(--md-default-fg-color)}'
        ),
        '.ed-example-search {display:flex;gap:.5rem;min-width:0}',
        # After an even number of selectors the search field has a line of its own, as in the app.
        '.ed-example-search:nth-child(odd) {grid-column:1/-1}',
        (
            '.ed-example-search button {flex:none;width:2.4em;padding:0;display:inline-flex;'
            'align-items:center;justify-content:center;cursor:pointer}'
        ),
        '.ed-example-search button svg {width:1em;height:1em;fill:currentColor}',
        '.ed-example-name {display:block}',
        '.ed-example-tags {display:block;margin-top:.25em}',
        '.ed-tutorial-section th {font-weight:700}',
        # The table spans the content at every filter state, and a section row reads as a heading:
        # no hover, no side borders, the line above it drawn as the previous row's bottom edge (the
        # owner, 2026-11-09).
        '.md-typeset [data-example-catalogue] table:not([class]) {border:none}',
        (
            '.md-typeset [data-example-catalogue] tr:not(.ed-tutorial-section) > :first-child '
            '{border-left:.05rem solid var(--md-typeset-table-color)}'
        ),
        (
            '.md-typeset [data-example-catalogue] tr:not(.ed-tutorial-section) > :last-child '
            '{border-right:.05rem solid var(--md-typeset-table-color)}'
        ),
        (
            '.md-typeset [data-example-catalogue] thead th '
            '{border-top:.05rem solid var(--md-typeset-table-color)}'
        ),
        # The closing line under the last visible row (example-catalogue.js marks it after each
        # filter); the last row without the script.
        (
            '.md-typeset [data-example-catalogue] tbody tr:last-child td,'
            '.md-typeset [data-example-catalogue] tbody tr.ed-last-visible td '
            '{border-bottom:.05rem solid var(--md-typeset-table-color)}'
        ),
        (
            '.md-typeset [data-example-catalogue] .ed-tutorial-section th '
            '{border-top:.05rem solid var(--md-typeset-table-color);background:none}'
        ),
        (
            '.md-typeset [data-example-catalogue] tbody tr.ed-tutorial-section:hover '
            '{background-color:transparent;box-shadow:none}'
        ),
        '.ed-tutorial-section .twemoji {margin-right:.35em}',
        # An interface column is one icon plus its padding wide; the tutorial text takes the rest.
        '.ed-tutorial-link {text-align:center;white-space:nowrap;width:1%}',
        '.ed-tutorial-link svg {flex:none;width:1.2em;height:1.2em;fill:currentColor}',
        '[data-example-row][hidden],[data-tutorial-section][hidden] {display:none}',
    ]
    for tone, colors in registry['tones'].items():
        for scheme, key in [('default', 'light'), ('slate', 'dark')]:
            color = colors[key]
            if not re.fullmatch(r'#[0-9a-fA-F]{6}', color):
                raise ValueError('Invalid tag colour')
            css.append(
                f'[data-md-color-scheme="{scheme}"] .ed-tag--{tone} '
                f'{{color:{color};background:{color}21}}'
            )
    (DOCS / 'assets/experiment-tags.css').write_text('\n'.join(css) + '\n')


def _write_experiment_types(registry: dict) -> None:
    prose = {
        'model': (
            'Model',
            (
                'An atom-based structure is fitted by its atoms; a mode-based one by the '
                'amplitudes of its symmetry modes.'
            ),
        ),
        'calculation': (
            'Calculation',
            (
                'Rietveld calculates the intensities from the structure; Le Bail and Pawley fit '
                'them freely.'
            ),
        ),
        'modes': (
            'Symmetry modes',
            (
                'A structure may describe its distortion from a parent by symmetry modes: '
                'displacive, occupancy, strain or magnetic.'
            ),
        ),
        'purpose': (
            'Purpose',
            'Choose whether to calculate a model alone or fit it to observations.',
        ),
        'fittingMode': (
            'Fitting mode',
            (
                'Choose how experiments contribute to a fit. This is separate from their '
                'measurement type.'
            ),
        ),
        'sampleForm': (
            'Sample form',
            (
                'Powder profiles contain overlapping reflections; single-crystal data '
                'identify individual reflections.'
            ),
        ),
        'probe': (
            'Probe',
            (
                'Neutrons and X-rays interact with the sample differently. Select the probe '
                'used for the measurement.'
            ),
        ),
        'beamMode': (
            'Beam mode',
            (
                'Constant-wavelength powder data use scattering angle; time-of-flight data '
                'use arrival time and an instrument calibration.'
            ),
        ),
        'scatteringType': (
            'Scattering type',
            'Bragg diffraction describes the crystalline contribution from lattice reflections.',
        ),
        'dimensionality': (
            'Dimensionality',
            'A one-dimensional pattern gives intensity against one axis.',
        ),
        'polarisation': (
            'Neutron polarisation',
            'Unpolarised neutrons carry no chosen spin direction.',
        ),
        'structure': (
            'Structure',
            (
                'A crystal structure describes the atoms in the unit cell. A magnetic structure '
                'also gives each magnetic atom a moment.'
            ),
        ),
        'interface': (
            'Interface',
            'A tutorial that works with an AI assistant, built in or your own.',
        ),
    }
    meanings = {
        'fitting': (
            'Compare a calculated model with measured intensities and fit its parameters.'
        ),
        'simulation': 'Calculate the pattern from the current model without measured intensities.',
        'bragg-diffraction': 'Model the crystalline contribution from lattice reflections.',
        'single-fit': 'Fit one experiment.',
        'joint-fit': 'Fit several experiments together with shared model quantities.',
        'sequential-fit': (
            'Fit a scan in order, using the preceding result as the next starting point.'
        ),
        'independent-fit': 'Fit each dataset from the same starting model.',
        'powder-diffraction': (
            'Diffraction from many crystallite orientations, usually measured as an '
            'intensity profile.'
        ),
        'single-crystal-diffraction': (
            'Diffraction from an oriented crystal, measured as individual reflection intensities.'
        ),
        'neutron-diffraction': (
            'Diffraction using neutrons; nuclear scattering and, where modelled, magnetic '
            'scattering contribute.'
        ),
        'x-ray-diffraction': (
            'Diffraction using X-rays; the scattering model depends on the electron distribution.'
        ),
        'constant-wavelength': (
            'A specified incident wavelength; powder patterns are commonly expressed against 2θ.'
        ),
        'crystal-structure': 'Atoms, their positions and displacements in the unit cell.',
        'total-scattering': (
            'Bragg and diffuse scattering together, as a pair distribution function uses.'
        ),
        'atom-based': 'The structure is described by its atoms.',
        'mode-based': (
            'The structure is described by symmetry-mode amplitudes from a parent structure.'
        ),
        'atom-and-mode-based': 'Structures of both kinds in one project.',
        'rietveld': 'Reflection intensities calculated from the structure.',
        'le-bail': 'Reflection intensities fitted freely, iterated from the observed pattern.',
        'pawley': 'Reflection intensities fitted freely as parameters.',
        'magnetic-structure': (
            'A crystal structure whose magnetic atoms also carry moments, related by magnetic '
            'symmetry.'
        ),
        'time-of-flight': (
            'Neutron wavelengths are separated by arrival time. Calibration relates flight '
            'time to diffraction geometry.'
        ),
        'ai-assistant': (
            'An assistant such as ChatGPT or Claude sets up and fits the project from your '
            'request.'
        ),
    }
    intro = (
        'An experiment combines one label from each family below. For example, the first '
        'fitting is '
        + ' '.join(
            starmap(
                badge,
                [
                    ('sampleForm', 'powder'),
                    ('probe', 'neutron'),
                    ('beamMode', 'constant wavelength'),
                ],
            )
        )
        + '. Choose the measurement type before loading data; a listed attribute does not imply '
        'every combination is available.'
    )
    blocks = [intro]
    seen = set()
    for family, values in registry['tags'].items():
        title, _explanation = prose[family]
        rows = ['### ' + title, '', '| Label | Meaning |', '| --- | --- |']
        for token, item in values.items():
            if item['anchor'] in seen:
                continue
            seen.add(item['anchor'])
            rows.append(
                '| <span id="'
                + item['anchor']
                + '"></span>'
                + badge(family, token)
                + ' | '
                + meanings.get(item['anchor'], item['meaning'])
                + ' |'
            )
        blocks.append('\n'.join(rows))
    replace(DOCS / 'user-guide/glossary.md', 'experiment-type-tables', '\n\n'.join(blocks))


def _badge_models_table(source: str, relative: str) -> str:
    """Replace beam-mode abbreviations in the model table with labels."""
    lines = source.splitlines()
    for index, line in enumerate(lines):
        if line.startswith('|') and not line.startswith('| ---'):
            cells = line.split('|')
            if len(cells) == 5:
                cells[2] = re.sub(
                    r'\b(?:CW|CWL|TOF)\b',
                    lambda match, relative=relative: badge(
                        'beamMode',
                        'time-of-flight' if match[0] == 'TOF' else 'constant wavelength',
                        prefix=relative,
                    ),
                    cells[2],
                )
                lines[index] = '|'.join(cells)
    return '\n'.join(lines) + '\n'


# The Features page's experiment-type tags (owner record 2026-11-09), from one declared mapping.
FEATURE_TYPES = ROOT / 'feature_types.yml'
TYPE_TOKENS = {
    'pd': ('sampleForm', 'powder'),
    'sc': ('sampleForm', 'single crystal'),
    'neut': ('probe', 'neutron'),
    'xray': ('probe', 'xray'),
    'cwl': ('beamMode', 'constant wavelength'),
    'tof': ('beamMode', 'time-of-flight'),
}
ALL_TYPES = (
    '<span class="ed-tag ed-tag--neutral" data-ed-tag="all" '
    'title="Applies to every experiment type">All types</span>'
)
# A row links its feature, or names it in plain text, then its tags, while no interface has it.
FEATURE_ROW = re.compile(
    r'^\| (?:\[([^\]\n]+)\]\(([^)\n]+)\)|([^|<\[\n]+?)(?= *<(?:a|span) class="ed-tag))'
    r'((?: *<(?:a|span) class="ed-tag[^>]*>.*?</(?:a|span)>)*)'
)


def feature_types() -> dict[str, list]:
    """Each row text's declared types, one per row in page order: 'all' or a list of tokens."""
    rows = yaml.safe_load(FEATURE_TYPES.read_text(encoding='utf-8'))['rows']
    out = {}
    for text, value in rows.items():
        occurrences = (
            value['occurrences'] if isinstance(value, dict) and 'occurrences' in value else None
        )
        entries = occurrences if occurrences is not None else [value]
        out[text] = [entry['types'] if isinstance(entry, dict) else entry for entry in entries]
    return out


def feature_code(text: str) -> dict:
    """The experiment setting the code accepts only for some types, for a row that names one."""
    value = yaml.safe_load(FEATURE_TYPES.read_text(encoding='utf-8'))['rows'].get(text)
    return value.get('code', {}) if isinstance(value, dict) else {}


def _tag_features(source: str, relative: str) -> str:
    """Give every Features row its declared experiment-type tags, replacing any earlier ones."""
    declared = feature_types()
    seen: dict[str, int] = {}
    lines = source.splitlines()
    for index, line in enumerate(lines):
        match = FEATURE_ROW.match(line)
        if not match:
            continue
        text = match[1] or match[3]
        entries = declared.get(text)
        if entries is None:
            raise SystemExit(f'Features row has no declared experiment types: {text}')
        position = seen.get(text, 0)
        seen[text] = position + 1
        if position >= len(entries):
            raise SystemExit(f'Features row {text!r} occurs more often than its declared types')
        types = entries[position]
        if types == 'all':
            tags = ALL_TYPES
        else:
            tags = ' '.join(badge(*TYPE_TOKENS[token], prefix=relative) for token in types)
        name = f'[{text}]({match[2]})' if match[1] else text
        lines[index] = f'| {name} {tags}' + line[match.end() :]
    for text, entries in declared.items():
        if seen.get(text, 0) != len(entries):
            raise SystemExit(f'Features mapping row {text!r} matches {seen.get(text, 0)} rows')
    return '\n'.join(lines) + '\n'


def _features_filter(registry: dict) -> list[str]:
    """The tutorials catalogue's filter bar for Features: three types, search and reset."""
    selects = []
    for family, title in [
        ('sampleForm', 'Sample form'),
        ('probe', 'Probe'),
        ('beamMode', 'Beam mode'),
    ]:
        tokens = sorted({TYPE_TOKENS[t][1] for t in TYPE_TOKENS if TYPE_TOKENS[t][0] == family})
        labels = [(token, registry['tags'][family][token]['meaning']) for token in tokens]
        selects.append((family, title, labels))
    controls = _filter_bar(selects, 'feature', 'Search features', 'Search features')
    controls[0] = '<div class="ed-example-filters" data-feature-bar>'
    return [*controls, '</div>']


def _write_page_labels(registry: dict) -> None:
    tokens = {
        item['label']: (family, token)
        for family, values in registry['tags'].items()
        for token, item in values.items()
        if family in {'sampleForm', 'probe', 'beamMode'}
    }
    for path in DOCS.rglob('*.md'):
        source = path.read_text()
        relative = '../' * len(path.relative_to(DOCS).parent.parts)
        source = re.sub(
            r'<a class="ed-tag[^"\n]*" data-ed-tag="([^"\n]+)" '
            r'data-ed-token="([^"\n]+)"[^>]*>.*?</a>',
            lambda match, relative=relative: badge(
                match[1], html.unescape(match[2]), prefix=relative
            ),
            source,
        )
        if path.relative_to(DOCS).as_posix() == 'physics/models.md':
            source = _badge_models_table(source, relative)
        if path.relative_to(DOCS).as_posix() == 'user-guide/features.md':
            source = _tag_features(source, relative)
        blocks = re.split(r'(^```[^\n]*\n.*?^```[^\n]*$)', source, flags=re.MULTILINE | re.DOTALL)
        for index in range(0, len(blocks), 2):
            for label, (family, token) in tokens.items():
                blocks[index] = blocks[index].replace(
                    '`' + label + '`', badge(family, token, prefix=relative)
                )
        path.write_text(''.join(blocks))


def _filter_bar(selects: list, kind: str, label: str, placeholder: str) -> list[str]:
    """One filter bar, the tutorials catalogue's and the Features page's alike.

    Its selectors two to a line, then the search field and a square reset (the owner, 2026-11-08),
    sized by the same styles. `kind` names the data attributes the page's script reads
    (`data-<kind>-filter`, `-search`, `-reset`). The caller closes the returned `<div>`.
    """
    controls = ['<div class="ed-example-filters">']
    for family, title, labels in selects:
        options = ['<option value="">All ' + title.lower() + 's</option>']
        options.extend(
            f'<option value="{html.escape(token, quote=True)}">{html.escape(text)}</option>'
            for token, text in labels
        )
        controls.append(
            f'<select data-{kind}-filter="{family}" aria-label="{title}">'
            + ''.join(options)
            + '</select>'
        )
    reset = (ROOT / 'surfaces/overrides/.icons/fa5/eraser.svg').read_text(encoding='utf-8')
    reset = re.sub(r'<!--.*?-->', '', reset).strip()
    controls.append(
        f'<div class="ed-example-search"><input type="search" data-{kind}-search '
        f'aria-label="{label}" placeholder="{placeholder}">'
        f'<button type="button" data-{kind}-reset title="Clear all filters" '
        f'aria-label="Clear all filters">{reset}</button></div>'
    )
    return controls


# The app's Examples filters, in its order, and the chips of a row, in page order.
EXAMPLE_FILTERS = [
    ('purpose', 'Purpose'),
    ('calculation', 'Fit method'),
    ('fittingMode', 'Fitting mode'),
    ('sampleForm', 'Sample form'),
    ('probe', 'Probe'),
    ('beamMode', 'Beam mode'),
]
EXAMPLE_TAGS = [
    'structure',
    'calculation',
    'sampleForm',
    'probe',
    'beamMode',
    'scatteringType',
    'purpose',
    'fittingMode',
]


def example_catalogue(registry: dict) -> str:
    """Every example of the app's list, with its chips, a search field and the app's filters.

    The rows come from the metadata the app itself ships, so the two lists cannot differ.
    """
    examples = json.loads(APP_EXAMPLES.read_text(encoding='utf-8'))['examples']
    projects = yaml.safe_load(PROJECTS.read_text(encoding='utf-8'))['projects']
    listed = [row['id'] for row in projects if row['id'] in examples]
    if len(listed) != len(examples):
        raise SystemExit('An app example is not in docs/user/cli/projects.yml')
    selects = []
    for family, title in EXAMPLE_FILTERS:
        used = {token for name in listed for token in examples[name]['values'][family]}
        labels = [
            (token, item['label'] if family == 'calculation' else item['meaning'])
            for token, item in registry['tags'][family].items()
            if token in used
        ]
        selects.append((family, title, labels))
    out = [
        '<div data-example-catalogue data-example-noun="examples">',
        *_filter_bar(selects, 'example', 'Search examples', 'Search examples'),
        '</div>',
        '<p data-example-count aria-live="polite"></p>',
        '<table><thead><tr><th>Example</th></tr></thead><tbody>',
    ]
    for name in listed:
        example = examples[name]
        values = example['values']
        title = ' · '.join(filter(None, [' / '.join(example['samples']), example['origin']]))
        chips = [
            (family, token)
            for family in EXAMPLE_TAGS
            for token in values[family]
            if token in registry['tags'][family]
        ]
        words = [
            title,
            example['detail'],
            *example['searchAliases'],
            *(registry['tags'][family][token]['label'] for family, token in chips),
        ]
        tokens = ' '.join(
            f'data-{family.lower()}="{html.escape(json.dumps(values[family]), quote=True)}"'
            for family, _ in EXAMPLE_FILTERS
        )
        out.append(
            f'<tr data-example-row data-example-id="{name}" {tokens} '
            f'data-search="{html.escape(" ".join(words).lower(), quote=True)}"><td>'
            f'<span class="ed-example-name">{html.escape(title)}</span>'
            f'<span class="ed-example-tags">'
            f'{" ".join(badge(family, token, prefix="../../") for family, token in chips)}</span>'
            f'{html.escape(example["detail"])}</td></tr>'
        )
    return '\n'.join([*out, '</tbody></table>', '</div>'])


def render() -> None:
    if not (ASSETS / 'experiment-tags.json').exists():
        return
    registry = json.loads((ASSETS / 'experiment-tags.json').read_text())
    _write_tag_css(registry)
    _write_experiment_types(registry)
    _write_page_labels(registry)
    replace(
        DOCS / 'application/project/examples.md',
        'example-catalogue',
        example_catalogue(registry),
    )
    replace(
        DOCS / 'user-guide/features.md', 'features-filter', '\n'.join(_features_filter(registry))
    )


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--import-native', type=Path)
    args = parser.parse_args()
    if args.import_native:
        ASSETS.mkdir(parents=True, exist_ok=True)
        source = args.import_native.resolve()
        provenance = {
            'edi_commit': subprocess.check_output(
                ['git', 'rev-parse', 'HEAD'], cwd=source, text=True
            ).strip(),
            'files': {},
        }
        for name, filename in [('tags', 'tags.json'), ('examples', 'metadata.json')]:
            path = source / 'app/examples' / filename
            data = path.read_bytes()
            provenance['files'][filename] = hashlib.sha256(data).hexdigest()
            shutil.copyfile(
                path, ASSETS / ('experiment-tags.json' if name == 'tags' else 'examples.json')
            )
        (ASSETS / 'experiment-provenance.json').write_text(json.dumps(provenance, indent=2) + '\n')
    render()


if __name__ == '__main__':
    main()
