# SPDX-License-Identifier: BSD-3-Clause
"""An option given with an empty value is refused with exit code 2, and nothing is written.

A script that passes ``--output "$OUT"`` with an unset variable gives an empty value. It must not
count as no --output, which saves the fit into the input project. Code 2 is what both command lines
give for a missing value.
"""

import os
import runpy
import subprocess
from importlib.util import find_spec
from pathlib import Path

import pytest
from edi import __main__ as cli

ROOT = next(
    folder for folder in Path(__file__).resolve().parents if (folder / 'docs/user').is_dir()
)
FIXTURE = ROOT / 'tests/fixtures/fit_quality/joint_fit_record_repro.py'
COLLECTION = ROOT / 'docs/user/collection-example'


def _native(folder, *arguments):
    extension = find_spec('edi._edi')
    assert extension is not None and extension.origin is not None, (
        'The built extension names the build folder'
    )
    program = Path(extension.origin).resolve().parents[2] / 'cli' / 'easydiffraction'
    return subprocess.run(
        [str(program if program.is_file() else program.with_suffix('.exe')), *arguments],
        # An empty --source taken as none reads this folder, never the web.
        env={**os.environ, 'OMP_NUM_THREADS': '1', 'EDI_COLLECTION': str(COLLECTION)},
        cwd=folder,
        capture_output=True,
        text=True,
        encoding='utf-8',
        timeout=60,
        check=False,
    )


def _tree(root):
    return {
        str(path.relative_to(root)): path.read_bytes() if path.is_file() else None
        for path in root.rglob('*')
    }


@pytest.fixture
def project(tmp_path):
    root = tmp_path / 'one'
    root.mkdir()
    runpy.run_path(str(FIXTURE))['_write_project'](root, {'east': (8, 8, 12, 12)})
    (root / 'analysis/analysis.edi').write_text(
        '_edi.schema_version 3\n_fitting_mode.type single\n'
    )
    return root


def test_native_fit_leaves_the_input_project_alone(tmp_path, project):
    before = _tree(tmp_path)
    result = _native(tmp_path, 'fit', str(project), '--output', '')
    assert result.returncode == 2, 'An empty output is a usage error'
    assert result.stderr.startswith('edi: missing value for --output\n'), (
        'The message names the option without a value'
    )
    assert _tree(tmp_path) == before, 'A refused fit writes nothing'


@pytest.mark.parametrize('command', ['fit', 'calc'])
def test_python_fit_and_calc_leave_the_input_project_alone(tmp_path, project, command, capsys):
    before = _tree(tmp_path)
    with pytest.raises(SystemExit) as stopped:
        cli.main([command, str(project), '--output', ''])
    assert stopped.value.code == 2, 'An empty output is a usage error'
    assert 'argument --output: ' in capsys.readouterr().err, 'The message names the refused option'
    assert _tree(tmp_path) == before, 'A refused command writes nothing'


@pytest.mark.parametrize('option', ['-d', '--destination', '--source'])
def test_native_download_refuses_an_empty_value(tmp_path, option):
    result = _native(tmp_path, 'download-data', 'lbco', option, '')
    assert result.returncode == 2, 'An empty value is a usage error'
    assert f'missing value for {option}\n' in result.stderr, (
        'The message names the option without a value'
    )
    assert not _tree(tmp_path), 'A refused download writes nothing'


@pytest.mark.parametrize(
    'arguments',
    [
        ['export', 'p', '-o', ''],
        ['report', 'p', '--output', ''],
        ['collection', '--source', '', 'list'],
        ['collection', 'fetch', 'lbco', '--into', ''],
        ['list-data', '--source', ''],
        ['download-data', 'lbco', '-d', ''],
        ['download-tutorial', 'first', '-d', ''],
        ['download-all-tutorials', '-d', ''],
    ],
)
def test_python_refuses_an_empty_path(arguments, capsys):
    with pytest.raises(SystemExit) as stopped:
        cli.build_parser().parse_args(arguments)
    assert stopped.value.code == 2, 'An empty path is a usage error'
    assert 'the value is empty' in capsys.readouterr().err, (
        'The message says that the value is empty'
    )
