# SPDX-License-Identifier: BSD-3-Clause
"""Expected calculation labels from native structure records (ADR-0114).

An example with several structures carries the method of each, in the order of the labels.
"""

import shlex

import yaml

from tests.fixtures.example_catalogue.fit_regression import REGISTRY, ROOT

LABELS = {'rietveld': 'Rietveld', 'le bail': 'Le Bail', 'pawley': 'Pawley'}
METHOD_TAGS = {'_structure.calc_method', '_edi_structure.calc_method'}


def catalogue_rows():
    return yaml.safe_load((ROOT / REGISTRY).read_text(encoding='utf-8'))['projects']


def calculation_method(path):
    for line in path.read_text(encoding='utf-8').splitlines():
        if line.startswith('_') and line.split()[0] in METHOD_TAGS:
            return shlex.split(line, comments=True)[1].replace('_', ' ')
    return 'rietveld'


def example_methods():
    methods = {}
    for row in catalogue_rows():
        if not (row.get('user-facing') or row.get('app-only')):
            continue
        structures = ROOT / REGISTRY.parent / row['id'] / 'project/structures'
        values = {calculation_method(path) for path in structures.glob('*.edi')}
        assert values and values <= LABELS.keys(), (
            f'Example {row["id"]} needs a recognized calculation method for each structure'
        )
        methods[row['id']] = [method for method in LABELS if method in values]
    return methods
