"""The published powder projects exercise the ordinary fit command and its saved state."""

import hashlib
import json
import math
import os
import shutil
import subprocess
from pathlib import Path

import edi
import gemmi
import pytest

from tests.fixtures.example_catalogue.current_selection import SUCROSE_PAWLEY
from tests.fixtures.example_catalogue.sucrose_reference import (
    REFERENCE,
    fullprof_data,
    fullprof_quantities,
)
from tests.fixtures.powder_calculation import PAWLEY_EXAMPLE, use_pawley_test_stop

ROOT = Path(__file__).resolve().parents[3]
METHOD = '_structure.calc_method'
INTENSITY_FIELDS = ('structure_id', 'index_h', 'index_k', 'index_l', 'f_squared')

SUCROSE = ROOT / 'tests/fixtures/projects' / SUCROSE_PAWLEY
SUCROSE_CELL_BOUNDS = {
    'param.cell_length_a.value': 0.0002,
    'param.cell_length_b.value': 0.0002,
    'param.cell_length_c.value': 0.0002,
    'param.cell_angle_beta.value': 0.0003,
}


@pytest.mark.parametrize(
    ('example', 'method'),
    [
        ('pd-neut-cwl_lbco-hrpt_le-bail', 'le_bail'),
        (PAWLEY_EXAMPLE, 'pawley'),
    ],
)
def test_example_fits_and_saves_extracted_rows(tmp_path, example, method):
    source = ROOT / 'tests/fixtures/projects' / example / 'project'
    assert (source / 'project.edi').is_file(), (
        'The documented powder fit supplies a native project'
    )
    work = tmp_path / 'project'
    shutil.copytree(source, work)
    if example == PAWLEY_EXAMPLE:
        use_pawley_test_stop(work)
    phase = only_block(work / 'structures')
    detector = only_block(work / 'experiments')
    structure = read_block(phase).name
    assert read_block(phase).find_value(METHOD) == method, (
        'The shipped project declares its intended calculation method on the structure'
    )
    run = subprocess.run(
        [str(cli()), 'fit', str(work), '--report', 'machine'],
        capture_output=True,
        text=True,
        check=False,
        timeout=20,
        env={**os.environ, 'OMP_NUM_THREADS': '1', 'OPENBLAS_NUM_THREADS': '1'},
    )
    assert run.returncode == 0, (
        'The ordinary fit command runs the declared powder method: ' + run.stdout + run.stderr
    )
    assert 'converged=true' in run.stdout.splitlines(), (
        'The shipped measured powder fit reports convergence through the CLI'
    )
    assert read_block(phase).find_value(METHOD) == method, 'CLI write-back preserves the method'
    data = read_block(detector)
    rows = data.find([f'_extracted_intensity.{name}' for name in INTENSITY_FIELDS])
    assert len(rows) > 0, 'The fit command publishes the native extracted-intensity loop'
    keys = [(row[0], *(int(row[index]) for index in range(1, 4))) for row in rows]
    assert len(keys) == len(set(keys)), (
        'CLI output stores one squared factor per structure and hkl'
    )
    assert all(key[0] == structure for key in keys), 'The CLI fit state names its owning structure'
    reopened = edi.Project.load(work).experiment.extracted_intensities
    assert {(row.structure_id, row.index_h, row.index_k, row.index_l) for row in reopened} == set(
        keys
    ), 'The native reader restores every orbit written by the CLI'
    strengths = [row.f_squared for row in reopened]
    assert all(math.isfinite(value) and value >= 0 for value in strengths), (
        'The fitted CLI example saves finite nonnegative squared factors'
    )
    assert any(value > 0 for value in strengths), (
        'The measured CLI fit extracts at least one positive squared factor'
    )
    if method == 'pawley':
        assert any(
            row.f_squared_su is not None
            and math.isfinite(row.f_squared_su)
            and row.f_squared_su > 0
            for row in reopened
        ), 'The Pawley CLI example retains a positive fitted intensity standard uncertainty'


@pytest.fixture(scope='module')
def sucrose_fit(tmp_path_factory):
    reference = json.loads(REFERENCE.read_text(encoding='utf-8'))
    expected = json.loads((SUCROSE / 'expected.json').read_text(encoding='utf-8'))
    committed = expected['quantities']
    independent = reference['quantities']
    quantities = {'n_points_fitted', 'rwp', *SUCROSE_CELL_BOUNDS}
    assert committed.keys() == independent.keys() == quantities, (
        'The fit compares every named observation, residual and cell quantity with FullProf'
    )
    assert all(spec['kind'] == 'reference' for spec in committed.values()), (
        'The committed sucrose expectations are externally referenced quantities'
    )
    project = tmp_path_factory.mktemp('sucrose-pawley') / 'project'
    shutil.copytree(SUCROSE / 'project', project)
    run = subprocess.run(
        [str(cli()), 'fit', str(project), '--dry', '--report', 'machine', '--verbosity', 'full'],
        capture_output=True,
        text=True,
        check=False,
        timeout=20,
        env={**os.environ, 'OMP_NUM_THREADS': '4', 'OPENBLAS_NUM_THREADS': '1'},
    )
    assert run.returncode == 0, f'The ordinary CLI completes the sucrose Pawley fit: {run.stderr}'
    report = dict(line.split('=', 1) for line in run.stdout.splitlines() if '=' in line)
    assert report.get('status') == 'done' and report.get('converged') == 'true', (
        'The sucrose Pawley fit converges from the committed starting model'
    )
    assert quantities <= report.keys(), (
        'The machine report exposes all reference quantities for the finished fit'
    )
    artifact = SUCROSE / expected['source']['artifact']
    return report, reference, fullprof_quantities(artifact), expected


def test_sucrose_pawley_fit_uses_all_fullprof_observations(sucrose_fit):
    report, reference, fullprof, expected = sucrose_fit
    data = fullprof_data(SUCROSE / 'project/experiments/bm11.edi')
    assert hashlib.sha256(data).hexdigest() == reference['sha256']['lebail.dat'], (
        'The Pawley fit uses all the same angles, intensities and uncertainties as FullProf'
    )
    assert (
        hashlib.sha256((SUCROSE / 'fullprof/le-bail.inp').read_bytes()).hexdigest()
        == reference['sha256']['lebail.pcr']
    ), 'The independent Le Bail comparison uses the committed FullProf starting conditions'
    assert (
        int(report['n_points_fitted'])
        == reference['quantities']['n_points_fitted']
        == fullprof['n_points_fitted']
    ), 'Both fits cover every observation in the committed sucrose range'
    artifact = SUCROSE / expected['source']['artifact']
    digest = hashlib.sha256(artifact.read_bytes()).hexdigest()
    assert digest == reference['sha256']['lebail.out'], (
        'The canonical source is the corrected FullProf output pinned by the independent receipt'
    )
    assert (
        fullprof
        == reference['quantities']
        == {name: spec['value'] for name, spec in expected['quantities'].items()}
    ), 'The cited FullProf output agrees with the independent receipt and canonical expectations'


def test_sucrose_pawley_cell_matches_fullprof(sucrose_fit):
    report, _, fullprof, _ = sucrose_fit
    for name, bound in SUCROSE_CELL_BOUNDS.items():
        assert float(report[name]) == pytest.approx(fullprof[name], abs=bound, rel=0), (
            f'{name} from the Pawley fit must agree with the cited FullProf output'
        )


def test_sucrose_pawley_residual_matches_fullprof(sucrose_fit):
    report, _, fullprof, _ = sucrose_fit
    measured = float(report['rwp'])
    assert measured == pytest.approx(fullprof['rwp'], abs=0, rel=0.10), (
        'The weighted profile residual agrees with the cited FullProf output'
    )


def only_block(folder):
    paths = sorted(folder.glob('*.edi'))
    assert len(paths) == 1, 'Each shipped powder fit defines one structure and one experiment'
    return paths[0]


def read_block(path):
    return gemmi.cif.read_file(str(path)).sole_block()


def cli():
    leaf = 'easydiffraction.exe' if os.name == 'nt' else 'easydiffraction'
    candidates = [
        os.environ.get('EDI_CLI_EXECUTABLE'),
        ROOT / 'build/ci-consumer/cli' / leaf,
        ROOT / 'build/ci/cli' / leaf,
    ]
    binary = next((Path(path) for path in candidates if path and Path(path).is_file()), None)
    assert binary is not None, 'The published powder projects run through the standalone command'
    return binary
