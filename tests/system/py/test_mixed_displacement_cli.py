"""The native command line opens a project that ties a B to a U, and does not fit it."""

import os
import shutil
import subprocess
from pathlib import Path

import edi
import pytest

from tests.fixtures.constraint_expressions.project import mixed_saved_fit

ROOT = Path(__file__).resolve().parents[3]
RELEASE = ROOT / 'tests/fixtures/released_projects/26.21'
# The native commands that save into the project itself, beside fit.
SAVING = {
    'bonds-set': ['bonds', 'set', 'PROJECT', 'phase', 'Fe', 'Fe', '1', '3'],
    'bonds-reset': ['bonds', 'reset', 'PROJECT', 'phase', 'Fe', 'Fe'],
    'bonds-margin': ['bonds', 'margin', 'PROJECT', 'phase', '0.3'],
    'instrument-load': ['instrument', 'load', 'PROJECT', 'bank', 'INSTRUMENT'],
}


@pytest.mark.parametrize('place', ['in-place', 'output'])
def test_native_cli_refuses_the_saved_mixed_constraint(tmp_path, place):
    project = mixed_saved_fit(tmp_path / 'old')

    def files():
        return {path: path.read_bytes() for path in project.rglob('*') if path.is_file()}

    before = files()
    binary = Path(os.environ.get('EDI_CLI_EXECUTABLE', ROOT / 'build/ci/cli/easydiffraction'))
    assert binary.is_file(), 'This gate uses the built native Edi command line'
    output = tmp_path / 'fitted'
    run = subprocess.run(
        [
            str(binary),
            'fit',
            str(project),
            *(['--output', str(output)] if place == 'output' else []),
        ],
        capture_output=True,
        text=True,
        timeout=15,
        check=False,
    )
    assert run.returncode != 0 and not output.exists(), (
        'The native command refuses a mixed constraint before writing any output'
    )
    older = (
        'Earlier versions copied the number without converting it, '
        'so the saved value may be wrong.'
    )
    assert all(
        text in run.stderr
        for text in (
            "constraint 'tie' mixes",
            'A (Biso)',
            'B (Uiso)',
            older,
        )
    ), 'The native CLI names the constraint, both displacement kinds and the earlier bare copy'
    *opening, refusal = run.stderr.rstrip().splitlines()
    assert refusal.startswith('edi fit: ') and "constraint 'tie' mixes" in refusal, (
        'The last line of the native CLI is its refusal, which names the constraint'
    )
    assert any("constraint 'tie' mixes" in line for line in opening), (
        'The native CLI has warned of the constraint before, as it opened the project'
    )
    assert files() == before, (
        'The native refusal leaves the old fitted project byte for byte intact'
    )


@pytest.mark.parametrize('name', ['fitted', 'mixed_displacements'])
@pytest.mark.parametrize('command', SAVING)
def test_native_command_saves_a_healthy_project_and_leaves_a_mixed_one(tmp_path, command, name):
    project = Path(shutil.copytree(RELEASE / name, tmp_path / name))
    instrument = tmp_path / 'bank.instprm'
    healthy = edi.Project.load(str(RELEASE / 'fitted'))
    healthy.experiments['bank'].save_instrument_file(str(instrument))
    binary = Path(os.environ.get('EDI_CLI_EXECUTABLE', ROOT / 'build/ci/cli/easydiffraction'))

    def files():
        return {path: path.read_bytes() for path in project.rglob('*') if path.is_file()}

    before = files()
    places = {'PROJECT': str(project), 'INSTRUMENT': str(instrument)}
    run = subprocess.run(
        [str(binary), *(places.get(word, word) for word in SAVING[command])],
        capture_output=True,
        text=True,
        timeout=15,
        check=False,
    )
    if name == 'fitted':
        assert run.returncode == 0 and files() != before, (
            f'{command} saves into the project it is given: {run.stderr}'
        )
    else:
        assert run.returncode != 0 and "constraint 'tie' mixes" in run.stderr, (
            f'{command} refuses the project before its repair and names the constraint'
        )
        assert files() == before, f'{command} leaves every byte of the project'
