"""Public export entry points used by the independent format gates."""

import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest


def export(source, output, program, filename, *, fixed=False):
    from edi import Project  # noqa: PLC0415

    result = Path(Project.load(source).export(program, output, fixed=fixed))
    assert result == output / filename, 'The public export returns the requested program project'
    assert (output / 'export_notes.txt').read_text().strip(), (
        'The exported copy records the conversions and known limits'
    )
    return result


def refusal(source, output, program, requirement, *, fixed=False):
    from edi import Project  # noqa: PLC0415

    project = Project.load(source)
    with pytest.raises((ValueError, RuntimeError), match=requirement):
        project.export(program, output, fixed=fixed)
    assert not output.exists(), 'A refused export must leave the destination absent'


def command_export(source, output, program, surface, *, fixed=False):
    command = [sys.executable, '-m', 'edi']
    if surface == 'native':
        root = Path(__file__).resolve().parents[3]
        choices = (
            os.environ.get('EDI_CLI_EXECUTABLE'),
            root / 'build/ci-consumer/cli/easydiffraction',
            root / 'build/ci/cli/easydiffraction',
            shutil.which('easydiffraction'),
        )
        binary = next((str(path) for path in choices if path and Path(path).is_file()), None)
        assert binary is not None, 'The native export test requires the standalone CLI'
        command = [binary]
    arguments = [*command, 'export', program, str(source), str(output)]
    if fixed:
        arguments.append('--fixed')
    return subprocess.run(arguments, capture_output=True, text=True, timeout=20, check=False)


def constrain(directory, target, source, expression):
    folder = directory / 'analysis'
    folder.mkdir()
    (folder / 'analysis.edi').write_text(
        '_edi.schema_version 3\n\n'
        'loop_\n_alias.id\n_alias.parameter_unique_name\n'
        f'target {target}\nsource {source}\n\n'
        f'loop_\n_constraint.expression\n"{expression}"\n'
    )
