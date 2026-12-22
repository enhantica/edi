# SPDX-License-Identifier: BSD-3-Clause
"""Project loading and exclusion write-back through the CLI."""

import math
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

import gemmi
import pytest

from tests.fixtures.unmeasured_powder import (
    BEAM_MODES,
    YAP,
    YAP_EXPERIMENT,
    observations,
    yap_unmeasured_points,
)
from tools.checks.cli_projects import run_project

ROOT = Path(__file__).resolve().parents[3]
EXAMPLES = ROOT / 'docs/user/cli'
TEMPLATES = {
    'constant wavelength': ('pd-neut-cwl_cosio-d20_2k', 'd20', 'two_theta'),
    'time-of-flight': ('pd-neut-tof_ceo2-pearl', 'pearl', 'time_of_flight'),
}


def stage_project(folder, beam_mode, rows):
    example, bank, axis = TEMPLATES[beam_mode]
    shutil.copytree(EXAMPLES / example / 'project', folder)
    record = folder / 'experiments' / f'{bank}.edi'
    data_header = f'loop_\n_data.{axis}\n'
    setup = record.read_text(encoding='utf-8').split(data_header, 1)[0]
    setup = re.sub(r'(?m)^loop_\n_excluded_region.id\n(?:[^\n]+\n)+\n', '', setup)
    setup = setup.replace('_background_estimate.mode auto\n', '')
    table = ''.join(f'{x} {y} {su}\n' for x, y, su in rows)
    record.write_text(
        setup + data_header + '_data.intensity_meas\n_data.intensity_meas_su\n' + table,
        encoding='utf-8',
    )
    return record


def calculate(project, *options):
    run = subprocess.run(
        [sys.executable, '-m', 'edi', 'calc', str(project), *options],
        capture_output=True,
        text=True,
        check=False,
        timeout=20,
        env={**os.environ, 'OMP_NUM_THREADS': '1', 'OPENBLAS_NUM_THREADS': '1'},
    )
    assert run.returncode == 0, 'The CLI calculates with the detected exclusions: ' + run.stderr


def read_block(path):
    return gemmi.cif.read_file(str(path)).sole_block()


def read_regions(block):
    rows = block.find(['_excluded_region.start', '_excluded_region.end'])
    return sorted((float(start), float(end)) for start, end in rows)


@pytest.mark.parametrize('beam_mode', BEAM_MODES, ids=['cwl', 'tof'])
@pytest.mark.parametrize('padded', [True, False], ids=['padded', 'measured'])
def test_cli_preserves_automatic_exclusions_on_save(tmp_path, beam_mode, padded):
    rows, expected = observations(beam_mode, padded)
    project = tmp_path / 'project'
    record = stage_project(project, beam_mode, rows)
    output = tmp_path / 'calculated'
    calculate(project, '--output', str(output))
    block = read_block(output / record.relative_to(project))
    assert read_regions(block) == expected, (
        'The explicit calculation output saves both padded runs and the exact singleton'
    )
    _, _, axis = TEMPLATES[beam_mode]
    measured = block.find([f'_data.{axis}', '_data.intensity_meas', '_data.intensity_meas_su'])
    assert [tuple(map(float, row)) for row in measured] == rows, (
        'The native project keeps the measured zero with positive uncertainty'
    )
    calculate(project)
    block = read_block(record)
    assert read_regions(block) == [], 'In-place calc leaves the source region table alone'
    calculated = block.find(['_data_calc.x', '_data_calc.intensity_calc'])
    assert [float(x) for x, _ in calculated] == [x for x, _, _ in rows], (
        'The calculated series covers the authored grid'
    )
    assert [float(x) for x, y in calculated if y == '.'] == [x for x, _, su in rows if su == 0], (
        'In-place calc masks only the unmeasured rows'
    )
    assert all(math.isfinite(float(y)) for _, y in calculated if y != '.'), (
        'In-place calc returns finite values at measured rows, including the measured zero'
    )


def test_yap_retains_the_original_zero_uncertainties_and_fit():
    unmeasured = yap_unmeasured_points()
    path = ROOT / YAP_EXPERIMENT
    block = gemmi.cif.read_file(str(path)).sole_block()
    observations = block.find([
        '_data.two_theta',
        '_data.intensity_meas',
        '_data.intensity_meas_su',
    ])
    assert [float(row[0]) for row in observations if float(row[1]) == float(row[2]) == 0] == (
        unmeasured
    ), 'The example exercises the original unmeasured SPODI observations from the FullProf archive'
    regions = block.find(['_excluded_region.start', '_excluded_region.end'])
    assert all(
        not any(float(region[0]) <= x <= float(region[1]) for region in regions)
        for x in unmeasured
    ), 'The example leaves exclusion of the unmeasured SPODI observations to the detector'
    deviations = run_project(ROOT, YAP)
    assert not deviations, (
        'The fitted SPODI sample count, residuals and parameters match the retained references: '
        + '; '.join(deviations)
    )
