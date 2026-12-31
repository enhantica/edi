"""Native CLI load refusal. Waiting for the Crysta pin to include ef216ef2e."""

import os
import subprocess
from pathlib import Path

from tests.fixtures.constraint_expressions.project import mixed_saved_fit

ROOT = Path(__file__).resolve().parents[3]


def test_native_cli_refuses_the_saved_mixed_constraint(tmp_path):
    project = mixed_saved_fit(tmp_path / 'old')
    before = {path.relative_to(project): path.read_bytes() for path in project.rglob('*.edi')}
    binary = Path(os.environ.get('EDI_CLI_EXECUTABLE', ROOT / 'build/ci/cli/easydiffraction'))
    assert binary.is_file(), 'This gate uses the built native Edi command line'
    output = tmp_path / 'calculated'
    run = subprocess.run(
        [str(binary), 'calc', str(project), '--output', str(output)],
        capture_output=True,
        text=True,
        timeout=15,
        check=False,
    )
    assert run.returncode != 0 and not output.exists(), (
        'The native command refuses a mixed constraint before writing calculated output'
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
    assert {
        path.relative_to(project): path.read_bytes() for path in project.rglob('*.edi')
    } == before, 'The native refusal leaves the old fitted project byte for byte intact'
