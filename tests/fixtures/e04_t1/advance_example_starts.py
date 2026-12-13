"""Advance the live WISH app witnesses from the committed starting model."""

import hashlib
import json
from pathlib import Path

from tests.fixtures import experiment_blocks
from tests.fixtures.e04_t1.generate import numeric, report_cell, scalars, structure_scalars
from tests.fixtures.metadata_transition import example_starts

HERE = Path(__file__).parent
ROOT = HERE.resolve().parents[2]
PROJECT = f'docs/user/cli/{example_starts.COPPER}/project'
CELL = ('length_a', 'length_b', 'length_c', 'angle_alpha', 'angle_beta', 'angle_gamma')


def current_bytes(name):
    data = experiment_blocks.read_source(ROOT / name)
    expected = example_starts.rows()[name]['after_sha256']
    assert hashlib.sha256(data).hexdigest() == expected, (
        'A live app witness must match the complete committed starting input'
    )
    return data


def widths(data):
    return {
        name.removeprefix('_instrument_profile.'): numeric(value)
        for line in data.decode().splitlines()
        if line.startswith('_instrument_profile.broad_gauss_sigma_')
        for name, value in [line.split()]
    }


def advance_oracle(oracle):
    [project] = [row for row in oracle['projects'] if row['path'] == PROJECT]
    for member in project['files']:
        name = f'{PROJECT}/{member}'
        if name in example_starts.rows():
            project['files'][member] = hashlib.sha256(current_bytes(name)).hexdigest()
    analysis = ROOT / PROJECT / 'analysis/analysis.edi'
    key = '_minimizer.max_iterations'
    project['analysis'][key] = scalars(analysis)[key]
    [structure] = [row for row in project['structures'] if row['name'] == 'Ho2O3']
    file = ROOT / PROJECT / 'structures/Ho2O3.edi'
    values = structure_scalars(file)
    structure['cell'] = [values['_cell.' + key]['value'] for key in CELL]
    structure['cellA'] = structure['cell'][0]
    structure['displayCell'] = report_cell(file)
    for bank in (row for row in oracle['corpus'] if row['project'] == PROJECT):
        name = f'{PROJECT}/experiments/{bank["experiment"]}.edi'
        data = current_bytes(name)
        old = widths(example_starts.previous_bytes(name, data))
        for label, field in widths(data).items():
            if old[label] != field:
                bank['scalars']['_peak.' + label] = field
        bank['sha256'] = hashlib.sha256(data).hexdigest()


def advance_display(display):
    for name in display['sources'].keys() & example_starts.rows().keys():
        display['sources'][name] = hashlib.sha256(current_bytes(name)).hexdigest()


def main():
    for name, update, ascii_only in (
        ('oracle.js', advance_oracle, False),
        ('display_oracle.js', advance_display, True),
    ):
        path = HERE / name
        header, data = path.read_text().split('var frozen = ', 1)
        document = json.loads(data.removesuffix(';\n'))
        update(document)
        payload = json.dumps(document, indent=2, ensure_ascii=ascii_only)
        path.write_text(header + 'var frozen = ' + payload + ';\n')


if __name__ == '__main__':
    main()
