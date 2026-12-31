#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Find Python access paths by traversing the bound model and its committed category census.

python tools/docs/python-reference.py            # write the reference's python-paths.json
python tools/docs/python-reference.py --check    # compare it, part of `pixi run cli-projects`
"""

from __future__ import annotations

import argparse
import json
from collections.abc import Iterator
from pathlib import Path

import edi

ROOT = Path(__file__).resolve().parents[2]
REFERENCE = ROOT / 'website/surfaces/docs/assets/reference'
PROFILE_VIEWS = {
    'peak_profile': 'peak_profile',
    'instrument_profile': 'instrument_profile',
    'microstructure': 'microstructure',
    'microstructure_shape': 'microstructure_shape',
    'microstructure_size_coefficient': 'microstructure_size_coefficients',
    'microstructure_strain_coefficient': 'microstructure_strain_coefficients',
}
# No bundled example has a preferred-orientation row; this lesson's project does.
MORE_EXAMPLES = ['pd-neut-cwl_lbco-hrpt_start-2']


def _profile_paths(
    experiment: edi.PdExperimentBase, path: str, dictionary: dict
) -> Iterator[tuple[str, str]]:
    """Read the fields from their schema category on a live experiment."""
    for category in dictionary['categories']:
        name = category['id']
        attr = PROFILE_VIEWS.get(name)
        if attr is None:
            continue
        view = getattr(experiment, attr, None)
        if view is None:
            continue
        base = f'{path}.{attr}'
        if category['loop']:
            if not len(view):
                continue
            view = view[0]
            base += '[0]'
        for item in dictionary['items']:
            if item['category'] == name and getattr(view, item['name'], None) is not None:
                yield item['uid'], f'{base}.{item["name"]}'


def _named_paths(obj, path: str, dictionary: dict) -> Iterator[tuple[str, str]]:
    """Read the fields Python offers under exactly their dictionary category and item names."""
    items: dict[str, list[dict]] = {}
    for item in dictionary['items']:
        items.setdefault(item['category'], []).append(item)
    for category in dictionary['categories']:
        name = category['id']
        if name in PROFILE_VIEWS:
            continue
        # A loop's Python collection mostly has the plural name, and its first row stands for all
        # rows; a table kept as columns has the category's own name.
        plural = name + ('es' if name.endswith('s') else 's')
        for attr in (plural, name) if category['loop'] else (name,):
            view = getattr(obj, attr, None)
            base = f'{path}.{attr}'
            if category['loop'] and hasattr(view, '__len__') and hasattr(view, '__getitem__'):
                if not len(view):
                    continue
                view = view[0]
                base += '[0]'
            if view is None or callable(view):
                continue
            found = False
            for item in items.get(name, []):
                # The type's attribute, since reading a computed column runs a calculation.
                field = getattr(type(view), item['name'], None)
                if field is not None and not callable(field):
                    found = True
                    yield item['uid'], f'{base}.{item["name"]}'
            if found:
                break


def _census_paths(obj, path: str, categories: list[dict]) -> Iterator[tuple[str, str]]:
    """Read the fields whose Python names match the model census."""
    for category in categories:
        if category['name'].lstrip('_') in PROFILE_VIEWS:
            continue
        # A category without an owner or row type (scattering lengths, a map on
        # Structure) is held by the type its members name.
        columns = category.get('columns') or [{'member': ''}]
        owner_name = (
            category.get('owner') or category.get('row') or columns[0]['member'].split('::')[0]
        )
        owner = getattr(edi, owner_name, None)
        if not isinstance(owner, type) or not isinstance(obj, owner):
            continue
        for column in category['columns']:
            member = column['member'].split('::')[-1]
            if not hasattr(obj, member):
                continue
            value = getattr(obj, member)
            if callable(value):
                continue
            for item in column.get('items', []):
                uid = category['name'].lstrip('_') + '.' + item
                yield uid, f'{path}.{member}'


def generate(dictionary: dict) -> dict:
    """The Python paths of the dictionary's items, read from the bundled examples."""
    census = json.loads((ROOT / 'data/category-census.json').read_text())
    members = {entry['member'].split('::')[-1] for entry in census['members']}
    excluded = {
        'structure',
        'experiment',
        'parameters',
        'free_parameters',
        'geometry',
        'geom_bond',
        'expanded_atom_sites',
        'atom_sites_cartn_transform',
        'space_group_symop',
        'refln',
        'data',
    }
    references: dict[str, set[str]] = {}
    named: dict[str, set[str]] = {}
    examples = json.loads((ROOT / 'app/examples/metadata.json').read_text())['examples']
    loaded = []
    for example in [*examples, *MORE_EXAMPLES]:
        folder = ROOT / 'docs/user/cli' / example / 'project'
        project = edi.Project.load(folder)
        loaded.append(example)

        def walk(obj, path: str, depth: int = 0) -> None:
            if (
                obj is None
                or depth > 6
                or isinstance(obj, (str, bytes, int, float, bool, edi.Parameter))
            ):
                return
            cls = type(obj)
            if cls.__module__ not in {'edi._edi', 'edi'}:
                return
            if isinstance(obj, edi.PdExperimentBase):
                for uid, reference in _profile_paths(obj, path, dictionary):
                    references.setdefault(uid, set()).add(reference)
            if isinstance(obj, (edi.Project, edi.Structure, edi.ExperimentBase)):
                for uid, reference in _named_paths(obj, path, dictionary):
                    named.setdefault(uid, set()).add(reference)
            for uid, reference in _census_paths(obj, path, census['categories']):
                references.setdefault(uid, set()).add(reference)
            if hasattr(obj, '__len__') and hasattr(obj, '__getitem__'):
                if len(obj):
                    walk(obj[0], path + '[0]', depth + 1)
                return
            for name in sorted(set(dir(obj)) & members - excluded):
                value = getattr(obj, name)
                if not callable(value):
                    walk(value, path + '.' + name, depth + 1)

        walk(project, 'project')
        for uid, reference in _named_paths(project.analysis, 'project.analysis', dictionary):
            named.setdefault(uid, set()).add(reference)
    # The census says where a field is held; the same name in Python serves the fields it misses.
    references = named | references
    known = {item['uid'] for item in dictionary['items']}
    return {
        'edi_build_commit': edi.__build_commit__,
        'examples': loaded,
        'paths': {
            key: sorted(values) for key, values in sorted(references.items()) if key in known
        },
    }


def main() -> None:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument('--output', type=Path, default=REFERENCE / 'python-paths.json')
    parser.add_argument('--dictionary', type=Path, default=REFERENCE / 'dictionary.json')
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    generated = generate(json.loads(args.dictionary.read_text()))
    if not args.check:
        args.output.write_text(json.dumps(generated, indent=2) + '\n')
        return
    # The build commit changes with every commit, so only what the reference shows is compared.
    old, new = json.loads(args.output.read_text())['paths'], generated['paths']
    changed = sorted(uid for uid in old.keys() | new.keys() if old.get(uid) != new.get(uid))
    if changed:
        raise SystemExit(
            f'{args.output} differs from the built module for {len(changed)} names '
            f'({", ".join(changed[:10])}): run python tools/docs/python-reference.py'
        )
    print('Python paths of the parameter reference: PASS')


if __name__ == '__main__':
    main()
