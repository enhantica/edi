# SPDX-License-Identifier: BSD-3-Clause
"""A single crystal's fit record keeps the reflections the fit admitted after the cell moves.

The HEiDi exclusions example leaves out reflections with d between 0.85 and 0.90 Angstrom. Which
reflections fall in that range follows from the cell. After a fit, a cell edit moves some of them
across a boundary; the fit's record, written again by a Save in the same session, still counts the
reflections that fit admitted, as its results file did when it completed.
"""

from __future__ import annotations

import csv
import math
import re
import shutil
from pathlib import Path

import edi

ROOT = Path(__file__).resolve().parents[3]
EXAMPLE = ROOT / 'docs/user/cli/sc-neut-cwl_tb2ti2o7-heidi_exclusions/project'
START = 10.13  # the example's cubic cell, Angstrom
MOVED = START * 0.97
RANGE = (0.85, 0.90)  # the example's _excluded_region, d spacing


def in_range(folder: Path, a: float) -> set[tuple[int, int, int]]:
    """The measured reflections whose d at cubic cell `a` lies in the excluded range."""
    text = (folder / 'experiments/heidi.edi').read_text(encoding='utf-8')
    block = text[text.index('_refln.id') :]
    rows = set()
    for line in block.splitlines():
        cells = line.split()
        if len(cells) >= 6 and all(re.fullmatch(r'-?\d+', c) for c in cells[:4]):
            h, k, ell = (int(c) for c in cells[1:4])
            d = a / math.sqrt(h * h + k * k + ell * ell)
            if RANGE[0] <= d <= RANGE[1]:
                rows.add((h, k, ell))
    return rows


def recorded_points(folder: Path) -> int:
    match = re.search(
        r'^_fit_result\.n_data_points\s+(\d+)\s*$',
        (folder / 'analysis/analysis.edi').read_text(encoding='utf-8'),
        re.MULTILINE,
    )
    assert match, 'the saved project records its fit'
    return int(match[1])


def test_the_fit_record_keeps_its_reflections_when_the_cell_moves(tmp_path):
    folder = tmp_path / 'heidi'
    shutil.copytree(EXAMPLE, folder)
    assert in_range(folder, START) != in_range(folder, MOVED), 'the edit moves reflections across'

    project = edi.Project.load(str(folder))
    project.analysis.fit(verbosity='off')
    with (folder / 'analysis/results_experiments.csv').open(encoding='utf-8', newline='') as file:
        completed = int(next(csv.DictReader(file))['fit_result.n_data_points'])

    project.save()
    assert recorded_points(folder) == completed

    project.structures[0].cell.length_a.value = MOVED
    project.save()
    assert recorded_points(folder) == completed


def completed_points(folder: Path) -> int:
    with (folder / 'analysis/results_experiments.csv').open(encoding='utf-8', newline='') as file:
        return int(next(csv.DictReader(file))['fit_result.n_data_points'])


def test_a_fit_after_a_tied_cell_edit_records_the_reflections_its_solver_used(tmp_path):
    # Only a is set: b and c follow it through the cubic ties when a fit or calculation
    # applies them, so the solver admits at a = b = c = MOVED. A fit straight after the
    # edit records the same population as one after a calculation has applied the ties.
    counts = []
    for calculate_first in (True, False):
        folder = tmp_path / f'heidi-{calculate_first}'
        shutil.copytree(EXAMPLE, folder)
        project = edi.Project.load(str(folder))
        project.structures[0].cell.length_a.value = MOVED
        if calculate_first:
            project.analysis.calculate()
        project.analysis.fit(verbosity='off')
        project.save()
        counts.append((completed_points(folder), recorded_points(folder)))
    assert counts[0][0] == counts[0][1]
    assert counts[1] == counts[0], 'the fit records what its solver admitted, ties applied'
