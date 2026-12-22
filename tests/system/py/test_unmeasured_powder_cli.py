# SPDX-License-Identifier: BSD-3-Clause
"""Project loading and exclusion write-back through the CLI."""

import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

import gemmi
import pytest

from tests.fixtures.unmeasured_powder import BEAM_MODES, observations
from tools.checks.cli_projects import run_project

ROOT = Path(__file__).resolve().parents[3]
EXAMPLES = ROOT / 'docs/user/cli'
YAP = 'pd-neut-cwl_yap-spodi_3k'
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


@pytest.mark.parametrize('beam_mode', BEAM_MODES, ids=['cwl', 'tof'])
@pytest.mark.parametrize('padded', [True, False], ids=['padded', 'measured'])
def test_cli_preserves_automatic_exclusions_on_save(tmp_path, beam_mode, padded):
    rows, expected = observations(beam_mode, padded)
    project = tmp_path / 'project'
    record = stage_project(project, beam_mode, rows)
    run = subprocess.run(
        [sys.executable, '-m', 'edi', 'calc', str(project)],
        capture_output=True,
        text=True,
        check=False,
        timeout=20,
        env={**os.environ, 'OMP_NUM_THREADS': '1', 'OPENBLAS_NUM_THREADS': '1'},
    )
    assert run.returncode == 0, 'The CLI calculates with the detected exclusions: ' + run.stderr
    block = gemmi.cif.read_file(str(record)).sole_block()
    regions = block.find(['_excluded_region.start', '_excluded_region.end'])
    assert sorted((float(region[0]), float(region[1])) for region in regions) == expected, (
        'CLI write-back keeps just the padded ends and the isolated unmeasured point'
    )


def test_yap_retains_the_original_zero_uncertainties_and_fit():
    archive = ROOT / 'knowledge/fitting/fullprof' / YAP / 'yap_3k.dat'
    original = [tuple(map(float, row.split())) for row in archive.read_text().splitlines()]
    unmeasured = [x for x, counts, su in original if counts == 0 and su == 0]
    path = EXAMPLES / YAP / 'project/experiments/spodi.edi'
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
