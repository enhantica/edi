"""Saved CLI constraints and the executing external-reference notebook."""

import math
import re
import runpy
import subprocess
import sys
from pathlib import Path

import edi
import pytest
import yaml

from tests.fixtures.public_verification import run_verification_notebook

ROOT = Path(__file__).resolve().parents[3]
MATERIALIZE = runpy.run_path(str(ROOT / 'tests/fixtures/constraint_expressions/project.py'))[
    'materialize'
]


@pytest.mark.parametrize(
    'case', ['pd-neut-cwl_cosio-d20_scan-3f', 'pd-neut-cwl_cosio-d20_scan-324f']
)
def test_cosio_scan_projects_restore_the_constraint_and_execute(case):
    folder = ROOT / 'tests/fixtures/projects' / case / 'project'
    analysis = (folder / 'analysis/analysis.edi').read_text()
    assert '_alias.parameter_unique_name' in analysis, (
        'each CoSiO scan must declare both Biso aliases'
    )
    assert re.search(r'biso_Co2\s*=\s*biso_Co1', analysis), (
        'each CoSiO scan must restore the removed equality'
    )
    assert '.atom_site.Co1.adp_iso' in analysis and '.atom_site.Co2.adp_iso' in analysis, (
        'the tie must target both actual CoSiO sites'
    )
    registry = (ROOT / 'tests/fixtures/projects/projects.yml').read_text()
    payload = yaml.safe_load(registry)
    rows = payload.get('projects', payload) if isinstance(payload, dict) else payload
    assert any(row.get('id') == case and row.get('executing') is True for row in rows), (
        'both restored scan projects must remain in the executing registry'
    )
    atom_file = next((folder / 'structures').glob('*.edi'))
    tables = runpy.run_path(str(ROOT / 'tests/fixtures/e04_t1/generate.py'))['tables']
    co1 = next(row for row in tables(atom_file)['atom_site'] if row['id'] == 'Co1')
    assert co1['adp_iso']['free'], 'restoring the tie must leave the Co1 Biso leader free'


def test_tied_biso_notebook_executes_its_fullprof_comparison_and_fit():
    page = ROOT / 'docs/dev/verification/pd-neut-cwl_cosio-d20_biso-tied.py'
    converged, parameters = run_verification_notebook(
        page,
        ROOT,
        '',
        '('
        'result.converged, [(p.value, p.uncertainty, p.user_constrained) '
        'for p in (biso_co1, biso_co2)])',
    )
    assert converged, 'The CoSiO contributor notebook must execute a converged tied fit'
    leader, dependent = parameters
    assert dependent[2] and dependent[0] == leader[0], (
        'The fitted Co2 Biso is constrained and follows the fitted Co1 Biso'
    )
    # FullProf's saved result and the original combined-uncertainty bound (edi e0d36cdd4).
    for value, uncertainty, _ in parameters:
        assert abs(value - 0.67350078) <= 5 * math.hypot(0.10028064, uncertainty), (
            'The fitted CoSiO Biso stays within the saved FullProf combined uncertainty'
        )


def test_cli_reads_a_dependents_bracket_as_its_uncertainty(tmp_path):
    directory = MATERIALIZE(
        tmp_path / 'project',
        [('a', 'phase.atom_site.A.adp_iso'), ('b', 'phase.atom_site.B.adp_iso')],
        ['b = 2*a + 1'],
        dependent_free=True,
    )
    result = subprocess.run(
        [sys.executable, '-m', 'edi', 'calc', str(directory), '--verbosity', 'compact'],
        text=True,
        capture_output=True,
        check=False,
        timeout=20,
    )
    assert result.returncode == 0, (
        'a dependent free bracket must not prevent CLI calculation: ' + result.stderr
    )
    # A save writes `()` for a dependent whose uncertainty is unknown, so this is no free mark.
    assert 'dependent_free_ignored' not in result.stderr, (
        "a dependent's own bracket must open without a warning"
    )
    assert not edi.Project.load(directory).structures['phase'].atom_sites['B'].adp_iso.free, (
        'a value a constraint sets must stay fixed whatever its bracket says'
    )
    assert '(1)' not in (directory / 'structures/phase.edi').read_text(), (
        'the CLI must not invent an uncertainty for a dependent'
    )


@pytest.mark.parametrize('expression', ['b = a.__class__', 'b = 1/0'])
def test_cli_refuses_an_invalid_loaded_relation(tmp_path, expression):
    directory = MATERIALIZE(
        tmp_path / 'project',
        [('a', 'phase.atom_site.A.adp_iso'), ('b', 'phase.atom_site.B.adp_iso')],
        [expression],
    )
    result = subprocess.run(
        [sys.executable, '-m', 'edi', 'calc', str(directory), '--verbosity', 'compact'],
        text=True,
        capture_output=True,
        check=False,
        timeout=20,
    )
    assert result.returncode != 0, 'the CLI must never calculate an invalid declared relation'
    assert 'crysta.domain.constraint_' in result.stderr, (
        'the CLI refusal must preserve the engine diagnostic code'
    )
