"""Advance app witnesses from the committed WISH start and fitted Pawley project."""

import argparse
import hashlib
import json
from pathlib import Path

from tests.fixtures import experiment_blocks
from tests.fixtures.e04_t1.generate import numeric, report_cell, scalars, structure_scalars
from tests.fixtures.e04_t1.wish_start_inputs import rows as wish_start_rows
from tests.fixtures.metadata_transition import example_starts

HERE = Path(__file__).parent
ROOT = HERE.resolve().parents[2]
PROJECT = f'docs/user/cli/{example_starts.COPPER}/project'
PAWLEY = 'docs/user/cli/pd-xray-cwl_pbso4-lab_pawley/project'
PAWLEY_STRUCTURE = 'structures/pbso4.edi'
PAWLEY_EXPERIMENT = 'experiments/lab.edi'
PAWLEY_FITTED_INPUTS = {f'{PAWLEY}/{member}' for member in (PAWLEY_STRUCTURE, PAWLEY_EXPERIMENT)}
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


def advance_cell(structure, file):
    values = structure_scalars(file)
    structure['cell'] = [values['_cell.' + key]['value'] for key in CELL]
    structure['cellA'] = structure['cell'][0]
    structure['displayCell'] = report_cell(file)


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
    advance_cell(structure, file)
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


def advance_pawley(oracle):
    [project] = [row for row in oracle['projects'] if row['path'] == PAWLEY]
    for member in (PAWLEY_STRUCTURE, PAWLEY_EXPERIMENT):
        file = ROOT / PAWLEY / member
        project['files'][member] = hashlib.sha256(file.read_bytes()).hexdigest()
    [structure] = project['structures']
    file = ROOT / PAWLEY / PAWLEY_STRUCTURE
    advance_cell(structure, file)

    [experiment] = [row for row in oracle['corpus'] if row['project'] == PAWLEY]
    experiment['sha256'] = project['files'][PAWLEY_EXPERIMENT]
    saved = scalars(ROOT / PAWLEY / PAWLEY_EXPERIMENT)
    for field in ('u', 'v', 'w'):
        name = f'broad_gauss_{field}'
        experiment['scalars'][f'_peak.{name}'] = saved[f'_instrument_profile.{name}']
    for field in ('a0', 'b0'):
        experiment['scalars'][f'_peak.asym_beba_{field}'] = saved[
            f'_instrument_profile.asym_bb_{field}'
        ]
    experiment['scalars']['_peak.mixing_eta_0'] = saved['_peak_profile.mixing_eta_0']
    offset = '_instrument.calib_twotheta_offset'
    experiment['scalars'][offset] = saved[offset]


def advance_pawley_display(display):
    for name in sorted(PAWLEY_FITTED_INPUTS):
        display['sources'][name] = hashlib.sha256((ROOT / name).read_bytes()).hexdigest()


def release_wish_banks():
    for name, row in wish_start_rows().items():
        if Path(name).parent.name == 'experiments':
            data = experiment_blocks.read_source(ROOT / name)
            digest = hashlib.sha256(data).hexdigest()
            assert digest == row['after_sha256'], (
                'The released WISH bank must match the complete committed fit-start receipt'
            )
            yield name, digest


def advance_release_oracle(oracle):
    advance_pawley(oracle)
    [project] = [row for row in oracle['projects'] if row['path'] == PROJECT]
    for name, digest in release_wish_banks():
        member = Path(name).relative_to(PROJECT).as_posix()
        project['files'][member] = digest
        [bank] = [
            row
            for row in oracle['corpus']
            if row['project'] == PROJECT and row['experiment'] == Path(name).stem
        ]
        bank['sha256'] = digest


def advance_release_display(display):
    advance_pawley_display(display)
    display['sources'].update(release_wish_banks())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--release-starts', action='store_true')
    args = parser.parse_args()
    for name, update, ascii_only in (
        ('oracle.js', advance_release_oracle if args.release_starts else advance_oracle, False),
        (
            'display_oracle.js',
            advance_release_display if args.release_starts else advance_display,
            True,
        ),
    ):
        path = HERE / name
        header, data = path.read_text().split('var frozen = ', 1)
        document = json.loads(data.removesuffix(';\n'))
        update(document)
        payload = json.dumps(document, indent=2, ensure_ascii=ascii_only)
        path.write_text(header + 'var frozen = ' + payload + ';\n')


if __name__ == '__main__':
    main()
