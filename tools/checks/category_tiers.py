#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Every category of the model has its sidebar place (ADR-0118) and an icon of our set (ADR-0127).

A category missing from the table of places in app/src/category_list_model.cpp falls through to
the Extra tab, which is how ISODISTORT's mode norms ended up there as editable groups. This check
reads every category of edi's model from data/category-census.json and refuses one that the table
does not name.

A category missing from `categoryIcons` (app/qml/Globals/ParameterNames.qml) shows the glyph of the
old font the dictionary names, bigger than its neighbours and sometimes the same drawing. The check
refuses a category the app can show without an entry there, an entry the icon set does not hold, an
entry of the parameter list's category filter that is no icon of the set, and two groups of one
sidebar tab with the same drawing. Groups fold into a line of icons without text, so two alike
cannot be told apart. The sites it accepts are listed below with their reason.

Usage: category_tiers.py               check the tree
       category_tiers.py --self-test   plants each fault and expects it refused
"""

from __future__ import annotations

import json
import re
import sys
from itertools import combinations
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CENSUS = ROOT / 'data/category-census.json'
PLACES = ROOT / 'app/src/category_list_model.cpp'
NAMES = ROOT / 'app/qml/Globals/ParameterNames.qml'
FILTER = ROOT / 'app/src/parameter_table_model.cpp'
LABELS = ROOT / 'app/data/labels.tsv'
ICONS = ROOT / 'website/icons.json'
GROUPS = ROOT / 'website/application-groups.json'
PAGES = ROOT / 'app/qml/Pages'
TABLE = re.compile(r'static const QHash<QString, Place> places\{(.*?)\n    \};', re.DOTALL)
KEY = re.compile(r'\{QStringLiteral\("([a-z0-9_]+)"\),')
PLACE = re.compile(r'\{QStringLiteral\("([a-z0-9_]+)"\), \{T::(\w+)(, true)?')
# A group the list model makes besides the categories of the file.
MADE = re.compile(r'\bid == QStringLiteral\("([a-z0-9_]+)"\)')
ENTRIES = re.compile(r'categoryIcons: \(\{(.*?)\}\)', re.DOTALL)
ENTRY = re.compile(r'"([a-z0-9_]+)": "([^"]*)"')
FILTER_ENTRY = re.compile(r'::tr\("([^"]+)"\),\s*QStringLiteral\("([^"]*)"\)')
TAB = re.compile(
    r'^    (basic|extras|info|tools|settings)Item: Component \{(.*?)^    \}',
    re.MULTILINE | re.DOTALL,
)

# The page of each category that has none in website/application-groups.json, the website's list.
PAGE_OF = {
    'structure': (
        'atom_type_scat geom_bond geom_bond_rule irrep iso_deltamoment iso_displacivemode '
        'iso_magneticmodematrix iso_magneticmodenorm iso_moment iso_occupancymode '
        'iso_rotationalmode iso_strainmode space_group_magn_transforms '
        'space_group_symop_magn_centering'
    ),
    'experiment': (
        'excluded_reflection extracted_intensity instrument_correction instrument_file '
        'instrument_file_item instrument_profile_table pd_calc peak_correction special_reflection'
    ),
    'analysis': (
        'correlation_chart evolution_chart experiment_set experiment_set_member '
        'parametric_fit_shared parametric_fit_start pattern_chart sequential_fit_experiment'
    ),
    'project': 'metadata project_experiment',
}
# Categories whose settings a page shows in a group of its own.
OWN_GROUP = {'report', 'structure_view', 'su_format'}
# Categories whose page puts them on another tab than the table of places says.
TAB_OF = {
    ('experiment', 'background_estimate'): 'tools',
    ('project', 'metadata'): 'info',
    ('report', 'report_file'): 'info',
}

# Categories still without an icon of the set, and why.
NO_ICON = {
    'geom_bond_rule': 'a new drawing, or Bond settings beside it has the same icon',
    'irrep': 'a new drawing: the set has nothing for an order parameter',
    'iso_displacivemode': 'a new drawing, or Atomic displacement beside it has the same icon',
    'iso_magneticmode': 'a new drawing, or Magnetic moments beside it has the same icon',
    'iso_magneticmodenorm': 'a new drawing: the set has nothing for a length',
    'iso_rotationalmode': 'a new drawing: the set has nothing for a turned group of atoms',
    'peak_correction': 'a new drawing, or Peak cutoff beside it has the same icon',
}
# Groups of one tab that share a drawing, and why.
SAME_ICON = {
    'analysis extras: sequential_fit, sequential_fit_experiment': 'a scan and its files',
    'analysis info: fit_result, fit_result_bank': 'one fit, whole and by experiment',
    'analysis info: fit_result, fit_result_phase': 'one fit, whole and by structure',
    'analysis info: fit_result_bank, fit_result_phase': 'one fit by experiment and by structure',
    'experiment basic: BanksGroup, DatasetsGroup': 'both list the measured data',
    'structure extras: atom_type_scat, magnetic_form_factor': "both hold an ion's form factor",
    'structure info: space_group_symop, space_group_symop_magn_operation': 'both list operators',
}


def code(source: str, name: str) -> set[str]:
    """The category names in one of the list model's arrays."""
    found = re.search(rf'{name}\[\] = \{{(.*?)\}};', source, re.DOTALL)
    if found is None:
        raise SystemExit(f'{PLACES.relative_to(ROOT)}: no {name}')
    return set(re.findall(r'"([a-z0-9_]+)"', found.group(1)))


def place_problems(census: dict, source: str) -> list[str]:
    table = TABLE.search(source)
    if table is None:
        return [f'{PLACES.relative_to(ROOT)}: no table of places found']
    placed = set(KEY.findall(table.group(1)))
    names = sorted({c['name'].lstrip('_') for c in census['categories']})
    return [
        f'{name}: no sidebar place in {PLACES.relative_to(ROOT)}'
        for name in names
        if name not in placed
    ]


def entries(names: str) -> dict[str, str]:
    table = ENTRIES.search(names)
    if table is None:
        raise SystemExit(f'{NAMES.relative_to(ROOT)}: no categoryIcons found')
    return dict(ENTRY.findall(table.group(1)))


def titled() -> set[str]:
    """The categories with a title; the app shows none of the others."""
    return {line.split('\t')[0] for line in LABELS.read_text(encoding='utf-8').splitlines()}


def icon_problems(source: str, names: str, chooser: str) -> list[str]:
    icons = entries(names)
    drawings = {f'ed:{name}' for name in json.loads(ICONS.read_text(encoding='utf-8'))}
    made = set(MADE.findall(source))
    hidden = code(source, 'kNotGenerated') - set(icons)
    shown = ((set(KEY.findall(source)) & titled()) | made) - hidden
    found = [
        f'{name}: no icon in categoryIcons ({NAMES.relative_to(ROOT)})'
        for name in sorted(shown - set(icons) - set(NO_ICON))
    ]
    found += [
        f'{name}: has an icon now; drop it from NO_ICON'
        for name in sorted(set(NO_ICON) & set(icons))
    ]
    found += [
        f'{name}: {icon} is not in the icon set'
        for name, icon in icons.items()
        if icon not in drawings
    ]
    found += [
        f'category filter, {title}: {icon} is not in the icon set'
        for title, icon in FILTER_ENTRY.findall(chooser)
        if icon not in drawings
    ]
    return found


def own_groups(page: str) -> list[tuple[str, str, str]]:
    """The groups a page declares itself, with their tab and icon."""
    folder = PAGES / page.capitalize()
    text = (folder / f'{page.capitalize()}Page.qml').read_text(encoding='utf-8')
    found = []
    for tab, body in TAB.findall(text):
        for group in re.findall(r'\b(\w+Group) \{', body):
            files = [folder / f'{group}.qml', ROOT / f'app/qml/Components/{group}.qml']
            file = next(path for path in files if path.is_file())
            icon = re.search(
                r'^    icon: "([^"]+)"', file.read_text(encoding='utf-8'), re.MULTILINE
            )
            if group != 'CategoryGroup' and icon:
                found.append((tab, group, icon.group(1)))
    return found


def tabs(source: str, names: str) -> tuple[dict[tuple[str, str], dict[str, str]], list[str]]:
    """Every tab's groups with their icons, and the categories without a page."""
    icons = entries(names)
    stages = json.loads(GROUPS.read_text(encoding='utf-8'))['stages']
    pages: dict[str, set[str]] = {
        page: {entry['category'] for entry in stages[page] if entry.get('category')}
        for page in stages
    }
    own = {page: own_groups(page) for page in stages}
    # A category whose group the page declares itself is that group, with its icon.
    for page, groups in own.items():
        declared = {group for _, group, _ in groups}
        for entry in stages[page]:
            if declared & set(entry.get('components', [])):
                pages[page].discard(entry.get('category'))
    for page, listed in PAGE_OF.items():
        pages[page].update(listed.split())
    table = TABLE.search(source)
    places = {
        name: {tier.lower()} | ({'extras'} if part else set())
        for name, tier, part in PLACE.findall(table.group(1) if table else '')
    }
    places |= {'magnetic_reflections': {'extras'}, 'space_group_magn_symbols': {'info'}}
    elsewhere = code(source, 'kShownElsewhere')
    grouped = {name for name in icons if name in places and name not in elsewhere}
    known = set().union(*pages.values())
    found: dict[tuple[str, str], dict[str, str]] = {}
    for page, categories in pages.items():
        for tab, group, icon in own[page]:
            found.setdefault((page, tab), {})[group] = icon
        for name in sorted(categories & grouped):
            shown = {TAB_OF[page, name]} if (page, name) in TAB_OF else places[name]
            for tab in shown:
                found.setdefault((page, tab), {})[name] = icons[name]
    never = code(source, 'kNotGenerated') | OWN_GROUP
    lost = [
        f'{name}: no page; add it to PAGE_OF in tools/checks/category_tiers.py'
        for name in sorted(grouped - known - never)
    ]
    return found, lost


def same_icon_problems(source: str, names: str) -> list[str]:
    drawings = {
        f'ed:{name}': row['solid']
        for name, row in json.loads(ICONS.read_text(encoding='utf-8')).items()
    }
    listed, found = tabs(source, names)
    used = set()
    for (page, tab), groups in sorted(listed.items()):
        for one, other in combinations(sorted(groups), 2):
            if drawings.get(groups[one], one) != drawings.get(groups[other], other):
                continue
            pair = f'{page} {tab}: {one}, {other}'
            if pair in SAME_ICON:
                used.add(pair)
            else:
                found.append(
                    f'{page}, {tab} tab: {one} and {other} have the same icon {groups[one]}'
                )
    found += [
        f'{pair}: not the same icon any more; drop it from SAME_ICON'
        for pair in SAME_ICON
        if pair not in used
    ]
    return found


def problems(census: dict, source: str, names: str, chooser: str) -> list[str]:
    return (
        place_problems(census, source)
        + icon_problems(source, names, chooser)
        + same_icon_problems(source, names)
    )


def self_test(census: dict, source: str, names: str, chooser: str) -> int:
    name = min(c['name'].lstrip('_') for c in census['categories'])
    dropped = re.sub(rf'\{{QStringLiteral\("{name}"\), \{{[^}}]*\}}\}},', '', source, count=1)
    roughness = '"surface_roughness": "ed:surface-roughness"'
    where = NAMES.relative_to(ROOT)
    faults = {
        'a dropped place': (
            place_problems(census, dropped),
            f'{name}: no sidebar place in {PLACES.relative_to(ROOT)}',
        ),
        'a dropped icon': (
            icon_problems(source, names.replace(roughness, ''), chooser),
            f'surface_roughness: no icon in categoryIcons ({where})',
        ),
        'an icon of the old font': (
            icon_problems(
                source, names.replace(roughness, '"surface_roughness": "tint"'), chooser
            ),
            'surface_roughness: tint is not in the icon set',
        ),
        'an old icon in the category filter': (
            icon_problems(source, names, chooser.replace('ed:site-position', 'map-marker-alt')),
            'category filter, Atomic coordinates: map-marker-alt is not in the icon set',
        ),
        "a neighbour's icon": (
            same_icon_problems(
                source, names.replace(roughness, '"surface_roughness": "ed:absorption"')
            ),
            (
                'experiment, extras tab: absorption and surface_roughness '
                'have the same icon ed:absorption'
            ),
        ),
        "a page's own group's icon": (
            same_icon_problems(
                source, names.replace('"cell": "ed:cell"', '"cell": "ed:structure"')
            ),
            'structure, basic tab: StructuresGroup and cell have the same icon ed:structure',
        ),
        'a category without a page': (
            same_icon_problems(
                source.replace('{QStringLiteral("absorption"),', '{QStringLiteral("new_one"),'),
                names.replace(roughness, roughness + ', "new_one": "ed:tools"'),
            ),
            'new_one: no page; add it to PAGE_OF in tools/checks/category_tiers.py',
        ),
    }
    for fault, (found, expected) in faults.items():
        if found != [expected]:
            print(f'category_tiers self-test: {fault} gave {found}', file=sys.stderr)
            return 1
    print(f'category_tiers self-test: {", ".join(faults)} are refused')
    return 0


def main() -> int:
    census = json.loads(CENSUS.read_text(encoding='utf-8'))
    sources = [path.read_text(encoding='utf-8') for path in (PLACES, NAMES, FILTER)]
    if sys.argv[1:] == ['--self-test']:
        return self_test(census, *sources)
    found = problems(census, *sources)
    for line in found:
        print(line, file=sys.stderr)
    if not found:
        count = len(census['categories'])
        print(f'category_tiers: {count} census categories all have a sidebar place')
        print(
            f'category_tiers: icons checked; {len(NO_ICON)} missing, '
            f'{len(SAME_ICON)} pairs alike (listed)'
        )
    return 1 if found else 0


if __name__ == '__main__':
    sys.exit(main())
