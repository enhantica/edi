# SPDX-License-Identifier: BSD-3-Clause
"""The native fit command writes --output once, as a new folder, and refuses a name already in use.

Each bank holds only a constant background, because its grid lies beyond the crystal's largest
d-spacing. With equal uncertainties the fitted constant is the mean of the observations.
"""

import os
import re
import runpy
import shutil
import subprocess
import sys
from importlib.util import find_spec
from pathlib import Path

import edi
import pytest

FIXTURE = Path(__file__).parent / 'fixtures' / 'fit_quality' / 'joint_fit_record_repro.py'
SCAN = Path(__file__).parent / 'fixtures' / 'parametric_series' / 'cubic'
OBSERVED = {'east': (8, 8, 12, 12), 'west': (17, 17, 23, 23)}
MEAN = {'east': 10.0, 'west': 20.0}


def _native_cli():
    extension = find_spec('edi._edi')
    assert extension is not None and extension.origin is not None
    cli = Path(extension.origin).resolve().parents[2] / 'cli' / 'easydiffraction'
    return cli if cli.is_file() else cli.with_suffix('.exe')


def _fit(*arguments):
    return subprocess.run(
        [str(_native_cli()), 'fit', *map(str, arguments)],
        env={**os.environ, 'OMP_NUM_THREADS': '1'},
        capture_output=True,
        text=True,
        encoding='utf-8',
        timeout=60,
        check=False,
    )


def _project(root, banks, mode):
    root.mkdir()
    runpy.run_path(str(FIXTURE))['_write_project'](root, {bank: OBSERVED[bank] for bank in banks})
    (root / 'analysis/analysis.edi').write_text(
        f'_edi.schema_version 3\n_fitting_mode.type {mode}\n'
    )
    if mode == 'independent':
        # Each experiment fits alone, so it needs a structure of its own.
        crystal = (root / 'structures/crystal.edi').read_text()
        for bank in banks:
            (root / f'structures/{bank}_crystal.edi').write_text(
                crystal.replace('data_crystal', f'data_{bank}_crystal')
            )
            path = root / f'experiments/{bank}.edi'
            path.write_text(re.sub(r'(?m)^crystal ', f'{bank}_crystal ', path.read_text()))
        (root / 'structures/crystal.edi').unlink()
    return root


def _tree(root):
    return {
        str(path.relative_to(root)): path.read_bytes() if path.is_file() else None
        for path in root.rglob('*')
    }


@pytest.mark.parametrize(
    ('mode', 'banks'),
    [('single', ['east']), ('independent', ['east', 'west']), ('joint', ['east', 'west'])],
)
def test_output_holds_the_fitted_project_and_nothing_else_is_left(tmp_path, mode, banks):
    source = _project(tmp_path / 'one', banks, mode)
    before = _tree(source)
    output = tmp_path / 'run'
    result = _fit(source, '--output', output)
    assert result.returncode == 0, result.stderr
    fitted = edi.Project.load(output).experiments
    for bank in banks:
        assert fitted[bank].background_terms[0].coef.value == pytest.approx(MEAN[bank], abs=0.01)
    assert _tree(source) == before
    assert sorted(path.name for path in tmp_path.iterdir()) == ['one', 'run']


def test_a_dry_run_reports_the_fit_and_changes_no_file(tmp_path):
    source = _project(tmp_path / 'one', ['east'], 'single')
    before = _tree(tmp_path)
    result = _fit(source, '--dry')
    assert result.returncode == 0, result.stderr
    assert result.stdout.startswith('edi fit: ')
    assert '  done · ' in result.stdout
    assert _tree(tmp_path) == before


# The messages are pins of the command's present text.
@pytest.mark.parametrize(
    ('taken', 'message'),
    [
        ('file', '--output must name a new project directory'),
        ('folder', '--output must name a new project directory'),
        (
            'stopped save',
            (
                '--output {output}: a save was stopped there; open that project to get it back, '
                'or give a new folder'
            ),
        ),
        (
            'inside the input',
            '--output {output} is the input project or overlaps it: give a new folder',
        ),
    ],
)
def test_an_output_that_is_not_free_is_refused_before_the_fit(tmp_path, taken, message):
    source = _project(tmp_path / 'one', ['east'], 'single')
    output = source / 'run' if taken == 'inside the input' else tmp_path / 'run'
    if taken == 'file':
        output.write_text('kept\n')
    elif taken == 'folder':
        output.mkdir()
    elif taken == 'stopped save':
        # What a folder save leaves when it stops between its two renames.
        earlier = tmp_path / '.run.crysta-save-1' / 'previous'
        earlier.mkdir(parents=True)
        (earlier / 'project.edi').write_text('the earlier project')
    before = _tree(tmp_path)
    result = _fit(source, '--output', output)
    assert result.returncode == 1
    assert result.stderr.splitlines()[-1] == f'edi fit: {message.format(output=output)}'
    assert not result.stdout
    assert _tree(tmp_path) == before


@pytest.mark.parametrize('command', ['python', 'native'])
@pytest.mark.parametrize('measured', [0, 1])
def test_a_scan_fails_only_when_none_of_its_files_was_fitted(tmp_path, command, measured):
    project = tmp_path / 'scan'
    shutil.copytree(SCAN, project)
    analysis = project / 'analysis' / 'analysis.edi'
    settings = analysis.read_text().split('loop_')[0]
    analysis.write_text(
        settings.replace('_fitting_mode.type joint', '_fitting_mode.type sequential')
    )
    for name in sorted(path.name for path in (project / 'scan').iterdir())[measured:]:
        file = project / 'scan' / name
        rows = [line.split() for line in file.read_text().splitlines() if line[:1].isdigit()]
        file.write_text(''.join(f'{row[0]} 0\n' for row in rows))
    start = [sys.executable, '-m', 'edi'] if command == 'python' else [str(_native_cli())]
    result = subprocess.run(
        [*start, 'fit', str(project), '--dry'],
        env={**os.environ, 'OMP_NUM_THREADS': '1'},
        capture_output=True,
        text=True,
        encoding='utf-8',
        timeout=60,
        check=False,
    )
    reason = 'edi fit: no file of the scan was fitted: no file has an intensity above zero'
    assert result.returncode == (0 if measured else 1), result.stderr
    assert (reason in result.stderr) == (not measured)


def _scan_from(first, project):
    """The scan to fit in ``project``, its start dataset called ``first``."""
    shutil.copytree(SCAN, project)
    analysis = project / 'analysis' / 'analysis.edi'
    settings = analysis.read_text().split('loop_')[0]
    analysis.write_text(
        settings.replace('_fitting_mode.type joint', '_fitting_mode.type sequential').replace(
            'p?.xy', '*.xy'
        )
    )
    (project / 'scan' / 'p0.xy').rename(project / 'scan' / first)
    return project


@pytest.mark.parametrize('command', ['python', 'native'])
@pytest.mark.parametrize(
    ('first', 'packed'),
    [('p0.xy', False), ('mesur\u00e9 0.xy', False), ('mesur\u00e9 0.xy', True)],
)
def test_a_save_says_when_it_leaves_out_the_correlations(tmp_path, command, first, packed):
    project = _scan_from(first, tmp_path / 'scan')
    output = tmp_path / 'fitted' if packed else project
    if packed:
        archive = shutil.make_archive(str(project), 'zip', project)
    start = [sys.executable, '-m', 'edi'] if command == 'python' else [str(_native_cli())]
    result = subprocess.run(
        [*start, 'fit', *([archive, '--output', str(output)] if packed else [str(project)])],
        # Python raising its warnings must not keep the results from being written.
        env={**os.environ, 'OMP_NUM_THREADS': '1', 'PYTHONWARNINGS': 'error::UserWarning'},
        capture_output=True,
        text=True,
        encoding='utf-8',
        timeout=60,
        check=False,
    )
    assert result.returncode == 0, result.stderr
    kept = first.isascii()
    note = f'warning: The fit was saved without the correlations of "{first}": its file name has'
    assert result.stderr.count(note) == (0 if kept else 1)
    assert (
        '_fit_parameter_correlation.id' in (output / 'analysis' / 'analysis.edi').read_text()
    ) == kept
    assert len((output / 'analysis' / 'results.csv').read_text().splitlines()) > 5


@pytest.mark.parametrize('command', ['python', 'native'])
def test_a_kept_run_says_which_correlations_it_left_out(tmp_path, command):
    project = _scan_from('mesur\u00e9 0.xy', tmp_path / 'scan')
    output = tmp_path / 'fitted'
    start = [sys.executable, '-m', 'edi'] if command == 'python' else [str(_native_cli())]
    with subprocess.Popen(
        [*start, 'fit', str(project), '--output', str(output)],
        env={**os.environ, 'OMP_NUM_THREADS': '1'},
        stdout=subprocess.DEVNULL,
        stderr=subprocess.PIPE,
        text=True,
        encoding='utf-8',
    ) as running:
        # Another run makes the output once this one works in its private copy.
        while running.poll() is None and set(tmp_path.iterdir()) == {project}:
            pass
        output.mkdir()
        _, said = running.communicate(timeout=60)
    assert running.returncode != 0
    (kept,) = set(tmp_path.iterdir()) - {project, output}
    note = 'The fit was saved without the correlations of "mesur\u00e9 0.xy"'
    assert f'; this run is kept in {kept}. {note}' in said
    assert said.count(note) == 1
