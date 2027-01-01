"""The native command line opens a project that ties a B to a U, and does not fit it."""

import os
import subprocess
from pathlib import Path

import pytest

from tests.fixtures.constraint_expressions.project import mixed_saved_fit

ROOT = Path(__file__).resolve().parents[3]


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
    assert run.stderr.count("constraint 'tie' mixes") >= 2, (
        'The native CLI warns as it opens the project, and names the constraint as it refuses'
    )
    assert files() == before, (
        'The native refusal leaves the old fitted project byte for byte intact'
    )
