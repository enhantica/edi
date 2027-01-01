# SPDX-License-Identifier: BSD-3-Clause
"""What a saved fit was of: its points and weights, kept with it and compared after opening.

Each bank holds only a constant background on a grid beyond the largest d-spacing, so the
figures follow from the observations alone, and any other points or weights would give others.
"""

from __future__ import annotations

import html
import os
import re
import runpy
import shutil
import subprocess
import sys
from pathlib import Path

import edi
import pytest

from tools.testing.project_fixtures import fixture_project

FIXTURE = Path(__file__).parent / 'fixtures' / 'fit_quality' / 'joint_fit_record_repro.py'
OBSERVED = {'east': (8, 9, 12, 13), 'west': (17, 18, 23, 26)}
COLUMNS = ('points_digest', 'dataset_weight')


def _command(*arguments: object) -> None:
    done = subprocess.run(
        [sys.executable, '-m', 'edi', *map(str, arguments)],
        env={**os.environ, 'OMP_NUM_THREADS': '2'},
        capture_output=True,
        text=True,
        check=False,
        timeout=60,
    )
    assert done.returncode == 0, done.stderr[-500:]


def _fitted(root: Path, *, held: str | None = None, window: float = 5001.0) -> Path:
    """A joint fit of both banks without the point at `window`, made by the command line."""
    root.mkdir()
    runpy.run_path(str(FIXTURE))['_write_project'](root, OBSERVED)
    project = edi.Project.load(root)
    for bank in project.experiments:
        bank.excluded_regions.create(id='cut', start=window - 0.5, end=window + 0.5)
        bank.background_terms[0].coef.free = bank.name != held
    project.save()
    _command('fit', root)
    return root


def _loop(root: Path, category: str) -> list[dict[str, str]]:
    lines = (root / 'analysis/analysis.edi').read_text(encoding='utf-8').splitlines()
    names = [
        line.split('.')[1].strip() for line in lines if re.fullmatch(rf'{category}\.\S+', line)
    ]
    if not names:
        return []
    start = lines.index(f'{category}.{names[-1]}') + 1
    rows = []
    for line in lines[start:]:
        if not line.strip():
            break
        rows.append(dict(zip(names, line.split(), strict=True)))
    return rows


def _figures(root: Path) -> list[str]:
    """Every line of the fit's record, its experiments' rows included, as the file has them."""
    text = (root / 'analysis/analysis.edi').read_text(encoding='utf-8')
    return re.findall(r'^_fit_result\.\S+ .*$', text, re.MULTILINE) + [
        f'{name} {value}' for row in _loop(root, '_fit_result_bank') for name, value in row.items()
    ]


def _changed(project: edi.Project) -> str:
    """What the report names as changed since the fit; empty while the result is current."""
    text = html.unescape(re.sub(r'<[^>]+>', '\n', project.report.as_html(offline=False)))
    lines = [line.strip() for line in text.splitlines() if line.strip()]
    return (
        lines[lines.index('Changed since the fit') + 1] if 'Changed since the fit' in lines else ''
    )


@pytest.mark.parametrize('held', [None, 'west'])
def test_a_fit_says_which_points_and_weights_it_had(held, tmp_path: Path) -> None:
    rows = _loop(_fitted(tmp_path / 'fit', held=held), '_fit_result_bank')
    assert [row['experiment_id'] for row in rows] == ['east', 'west']
    assert all(re.fullmatch(r'[0-9a-f]{16}', row['points_digest']) for row in rows)
    assert rows[0]['points_digest'] != rows[1]['points_digest']
    assert [float(row['dataset_weight']) for row in rows] == [1.0, 1.0]


def test_a_save_and_what_only_the_next_fit_reads_change_nothing(tmp_path: Path) -> None:
    root = _fitted(tmp_path / 'fit')
    before = _figures(root)
    project = edi.Project.load(root)
    assert not _changed(project)
    project.experiments['east'].background_terms[0].coef.free = False
    project.analysis.stop_rules = 'chi_square_change'
    project.calculate()
    project.save()
    assert _figures(root) == before
    assert not _changed(edi.Project.load(root))


def _other_weight(project: edi.Project) -> None:
    project.experiments['west'].dataset_weight = 3.0


def _other_window(project: edi.Project) -> None:
    # As many points as before, but others.
    project.experiments['west'].excluded_regions = [(5003.5, 5004.5)]


def _gone(project: edi.Project) -> None:
    project.experiments.remove('west')


@pytest.mark.parametrize('held', [None, 'west'])
@pytest.mark.parametrize(
    ('change', 'named'),
    [
        (_other_weight, 'the weight of west'),
        (_other_window, 'the fitted data points of west'),
        (_gone, 'a part the fit used was removed'),
    ],
)
def test_a_save_leaves_the_figures_of_a_fit_of_something_else(
    change, named, held, tmp_path: Path
) -> None:
    root = _fitted(tmp_path / 'fit', held=held)
    before = _figures(root)
    project = edi.Project.load(root)
    change(project)
    assert named in _changed(project)
    kept = [line for line in before if line.startswith('_fit_result.')]
    for _ in range(2):  # the second save is of the project as the first left it
        project.calculate()
        project.save()
        now = _figures(root)
        assert [line for line in now if line.startswith('_fit_result.')] == kept
        assert set(now) <= set(before)
        assert change is _gone or now == before
        project = edi.Project.load(root)
        assert named in _changed(project)
    _command('fit', root)
    assert _figures(root) != before
    assert not _changed(edi.Project.load(root))


def test_the_command_line_leaves_them_too(tmp_path: Path) -> None:
    root = _fitted(tmp_path / 'fit')
    before = _figures(root)
    for path in root.glob('experiments/west.edi'):
        text = path.read_text(encoding='utf-8')
        assert '5000.5 5001.5' in text
        path.write_text(text.replace('5000.5 5001.5', '5003.5 5004.5'), encoding='utf-8')
    _command('calc', root)
    assert _figures(root) == before
    assert 'the fitted data points of west' in _changed(edi.Project.load(root))


def _without_columns(root: Path) -> None:
    """The file as a version before the two columns wrote it."""
    path = root / 'analysis/analysis.edi'
    lines = path.read_text(encoding='utf-8').splitlines()
    names = [f'_fit_result_bank.{name}' for name in COLUMNS]
    at = lines.index(names[0])
    assert lines[at + 1] == names[1]
    end = next(i for i in range(at, len(lines)) if not lines[i].strip())
    rows = [' '.join(line.split()[:-2]) for line in lines[at + 2 : end]]
    path.write_text('\n'.join(lines[:at] + rows + lines[end:]) + '\n', encoding='utf-8')


def test_an_older_file_saves_as_it_was_and_is_not_called_outdated(tmp_path: Path) -> None:
    root = _fitted(tmp_path / 'fit')
    _without_columns(root)
    before = _figures(root)
    project = edi.Project.load(root)
    assert not _changed(project)
    project.calculate()
    project.save()
    assert _figures(root) == before
    assert not _changed(edi.Project.load(root))
    # What is changed after opening is seen, though the file did not say what the fit was of.
    _other_window(project)
    assert 'the fitted data points of west' in _changed(project)
    project.save()
    assert _figures(root) == before
    _command('fit', root)
    assert all(set(COLUMNS) <= set(row) for row in _loop(root, '_fit_result_bank'))


def _every_second_point(root: Path) -> None:
    """Leave out every other measured point: a joint fit of all of them takes over five seconds."""
    for path in (root / 'experiments').glob('*.edi'):
        before, tag, loop = path.read_text(encoding='utf-8').rpartition('\n_data.')
        name, *rows = loop.splitlines()
        assert len(rows) > 2000
        assert all(len(row.split()) == 3 for row in rows)
        path.write_text('\n'.join([before + tag + name, *rows[::2]]) + '\n', encoding='utf-8')


@pytest.mark.parametrize(
    'example',
    [
        'pd-neut-cwl_lbco-hrpt',
        'pd-neut-cwl_cosio-d20_2k',  # the program places its background points
        'pd-neut-xray-cwl_pbso4-d1a-lab',
        'sc-neut-cwl_tb2ti2o7-heidi_exclusions',
    ],
)
def test_a_real_fit_stays_current_through_saves(example, tmp_path: Path) -> None:
    root = Path(shutil.copytree(fixture_project(example), tmp_path / 'project'))
    if example == 'pd-neut-xray-cwl_pbso4-d1a-lab':
        _every_second_point(root)
    project = edi.Project.load(root)
    project.analysis.fit()
    project.save()
    first = _loop(root, '_fit_result_bank')
    figures = _figures(root)
    assert first
    assert all(row['points_digest'] != '.' for row in first)
    assert not _changed(project)
    project = edi.Project.load(root)
    assert not _changed(project)
    project.calculate()
    project.save()
    assert _figures(root) == figures
    assert not _changed(edi.Project.load(root))


def test_a_fixed_value_changed_in_its_seventh_digit_is_a_change(tmp_path: Path) -> None:
    root = Path(shutil.copytree(fixture_project('pd-neut-cwl_lbco-hrpt'), tmp_path / 'project'))
    project = edi.Project.load(root)
    wavelength = project.experiments[0].instrument.setup_wavelength
    wavelength.value = 1.494123
    project.analysis.fit()
    project.save()
    assert not _changed(project)
    wavelength.value = 1.494124
    assert _changed(project) == 'Wavelength (hrpt)'


def test_a_digest_that_is_none_is_refused_by_name(tmp_path: Path) -> None:
    root = _fitted(tmp_path / 'fit')
    path = root / 'analysis/analysis.edi'
    digest = _loop(root, '_fit_result_bank')[0]['points_digest']
    path.write_text(path.read_text(encoding='utf-8').replace(digest, 'xyz'), encoding='utf-8')
    with pytest.raises(Exception, match=r"_fit_result_bank\.points_digest 'xyz'"):
        edi.Project.load(root)
