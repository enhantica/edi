# SPDX-License-Identifier: BSD-3-Clause
"""Undo of a fit that replaced the extracted intensity rows gives the old rows back (edi ADR-0114).

The standard sequence adopts its result through the prepared exchange, an independent fit through
the fit policy's write-back; both carry the rows the fit replaced, so one Undo restores them with
the parameters. The pattern is cut at 60 degrees, so the fit lists far fewer reflections than the
saved project and runs in seconds.
"""

from __future__ import annotations

import shutil
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[1]
CASE = ROOT / 'docs/user/cli/pd-xray-cwl_pbso4-lab_pawley/project'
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


def _rows(experiment) -> dict[tuple[str, int, int, int], float]:
    return {
        (row.structure_id, row.index_h, row.index_k, row.index_l): row.f_squared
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
    assert all(abs(undone[key] - before[key]) < 1e-12 for key in before)
    assert project.structures[0].cell.length_a.value == cell_a
    # A second Undo has nothing left to restore.
    assert project._undo_fit()[1] is True
