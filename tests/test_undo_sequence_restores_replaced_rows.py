# SPDX-License-Identifier: BSD-3-Clause
"""Undo of a fit sequence returns the extracted intensity rows to the state before it (ADR-0114).

The standard sequence adopts its result through the prepared exchange, an independent fit through
the fit policy's write-back; both carry the rows the fit replaced, so one Undo restores them with
the parameters. The pattern is cut at 60 degrees, so the fit lists far fewer reflections than the
saved project and runs in seconds. Two further cases start from a fit already made in memory: a
sequence that keeps the row list, and a sequence that replaces the list after that prior fit.
"""

from __future__ import annotations

import shutil
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[1]
CASE = ROOT / 'tests/fixtures/projects/pd-xray-cwl_pbso4-lab_pawley/project'
LIMIT = 60.0


def _truncate_data(project: Path) -> None:
    file = next((project / 'experiments').glob('*.edi'))
    text = file.read_text('utf-8')
    start = text.index('_data.two_theta')
    kept = []
    for line in text[start:].splitlines(keepends=True):
        parts = line.split()
        if len(parts) == 3 and parts[0].replace('.', '', 1).isdigit() and float(parts[0]) > LIMIT:
            continue
        kept.append(line)
    file.write_text(text[:start] + ''.join(kept), 'utf-8')


def _rows(experiment) -> dict[tuple[str, int, int, int], tuple[float, float | None]]:
    # Each row's value and standard uncertainty: Undo returns both.
    return {
        (row.structure_id, row.index_h, row.index_k, row.index_l): (
            row.f_squared,
            row.f_squared_su,
        )
        for row in experiment.extracted_intensities
    }


def _project(tmp_path: Path, mode: str | None, max_iterations: int | None):
    target = tmp_path / 'project'
    shutil.copytree(CASE, target)
    _truncate_data(target)
    analysis = target / 'analysis/analysis.edi'
    text = analysis.read_text('utf-8')
    if mode:
        text = text.replace('_fitting_mode.type single\n', f'_fitting_mode.type {mode}\n', 1)
    if max_iterations:
        text = text.replace(
            '_minimizer.type crysta\n',
            f'_minimizer.type crysta\n_minimizer.max_iterations {max_iterations}\n',
            1,
        )
    analysis.write_text(text, 'utf-8')
    return edi.Project.load(str(target))


@pytest.mark.parametrize('door', ['sequence', 'independent'])
def test_undo_restores_the_replaced_rows(tmp_path, door):
    project = _project(
        tmp_path, None if door == 'sequence' else 'independent', None if door == 'sequence' else 1
    )
    experiment = project.experiments[0]
    before = _rows(experiment)
    assert before
    cell_a = project.structures[0].cell.length_a.value
    if door == 'sequence':
        report = project.fit_sequence()
        assert report['status'] == 'completed', report['status']
    else:
        project.fit_independent()
    after = _rows(experiment)
    assert set(after) != set(before), 'the fit should have replaced the row list'
    assert 0 < len(after) < len(before)

    restored, no_op = project._undo_fit()
    assert not no_op
    assert 'lab.extracted_intensity.rows' in restored
    undone = _rows(experiment)
    assert set(undone) == set(before)
    assert _same(undone, before)
    assert project.structures[0].cell.length_a.value == cell_a
    # A second Undo has nothing left to restore.
    assert project._undo_fit()[1] is True


def _state(project):
    experiment = project.experiments[0]
    return _rows(experiment), project.structures[0].cell.length_a.value


def _same(rows, other) -> bool:
    return set(rows) == set(other) and all(
        abs(rows[key][0] - other[key][0]) < 1e-12 and rows[key][1] == other[key][1] for key in rows
    )


def _keep_rows(project_dir, keys):
    """Trim the experiment file's extracted intensity loop to the given reflections."""
    file = next((project_dir / 'experiments').glob('*.edi'))
    kept, in_loop = [], False
    for line in file.read_text(encoding='utf-8').splitlines(keepends=True):
        if line.startswith('_extracted_intensity.'):
            in_loop = True
        elif in_loop:
            parts = line.split()
            if len(parts) == 5 and parts[0] == 'pbso4':
                if (parts[0], int(parts[1]), int(parts[2]), int(parts[3])) in keys:
                    kept.append(line)
                continue
            in_loop = False
        kept.append(line)
    file.write_text(''.join(kept), encoding='utf-8')


def _give_zero_rows_an_uncertainty(project_dir):
    """Write the saved zero intensities as 0.0(1): the fit leaves them at zero without one."""
    file = next((project_dir / 'experiments').glob('*.edi'))
    lines = file.read_text(encoding='utf-8').splitlines(keepends=True)
    file.write_text(
        ''.join(
            line.replace(' 0()', ' 0.0(1)') if line.startswith('pbso4 ') else line
            for line in lines
        ),
        encoding='utf-8',
    )


def _select_nothing(project):
    for parameter in list(project.free_parameters):
        parameter.free = False


@pytest.mark.parametrize('ticked', [True, False], ids=['ticked', 'nothing-ticked'])
def test_undo_after_a_kept_row_list_restores_the_rows_before_the_sequence(tmp_path, ticked):
    # One fit of what is ticked changes the intensities. With nothing ticked the groups are
    # fitted one after the other, and the intensities end at the project's values without an
    # uncertainty. The saved list is first settled to the one the sequence produces, so the
    # sequence keeps it. One Undo still returns to the rows before it, the rows whose uncertainty
    # alone changed included.
    seed = _project(tmp_path / 'seed', None, 1)
    seed.fit()
    settling = tmp_path / 'settling'
    _project(settling, None, None)
    _keep_rows(settling / 'project', set(_rows(seed.experiments[0])))
    settled = edi.Project.load(str(settling / 'project'))
    if not ticked:
        _select_nothing(settled)
    settled.fit_sequence()
    kept = set(_rows(settled.experiments[0]))
    target = tmp_path / 'kept'
    _project(target, None, None)
    _keep_rows(target / 'project', kept)
    _give_zero_rows_an_uncertainty(target / 'project')
    project = edi.Project.load(str(target / 'project'))
    if not ticked:
        _select_nothing(project)
    before, cell_before = _state(project)
    assert set(before) == kept
    report = project.fit_sequence()
    assert report['status'] == 'completed'
    kept_fits = sum(row['status'] in {'accepted', 'reduced'} for row in report['stages'])
    assert kept_fits >= (1 if ticked else 2), 'Without a tick several fits are kept'
    after, _ = _state(project)
    assert set(after) == set(before), 'The run keeps the list of rows'
    moved = sum(abs(before[key][0] - after[key][0]) > 1e-9 for key in before)
    assert moved > 10 if ticked else moved == 0, 'Only the fit of ticked intensities changes them'
    assert any(
        before[key][0] == after[key][0] and before[key][1] != after[key][1] for key in before
    ), 'a row whose uncertainty alone changed is part of this case'
    assert not project._undo_fit()[1], 'There is a fit to undo'
    back, cell_back = _state(project)
    assert _same(back, before)
    assert cell_back == cell_before
    assert project._undo_fit()[1] is True


def test_undo_after_a_replacement_following_a_prior_fit_stops_at_that_fit(tmp_path):
    # A plain fit leaves its starts on the rows; a sequence that then replaces the list (the
    # region above 60 degrees excluded) keeps the rows as that fit left them, without its starts,
    # so one Undo returns to the fitted rows and a second Undo has nothing left to undo.
    target = tmp_path / 'project'
    shutil.copytree(CASE, target)
    project = edi.Project.load(str(target))
    project.fit()
    fitted, cell_fitted = _state(project)
    assert len(fitted) == 397
    project.experiments[0].excluded_regions = [[LIMIT, 180.0]]
    report = project.fit_sequence()
    assert report['status'] == 'completed', report['reason']
    replaced, _ = _state(project)
    assert len(replaced) < 100 and set(replaced) != set(fitted)
    restored, no_op = project._undo_fit()
    assert not no_op
    assert 'lab.extracted_intensity.rows' in restored
    back, cell_back = _state(project)
    assert _same(back, fitted)
    assert cell_back == cell_fitted
    assert project._undo_fit()[1] is True
