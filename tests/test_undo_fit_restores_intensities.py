# SPDX-License-Identifier: BSD-3-Clause
"""Undo of a Pawley fit gives the extracted intensities back with the parameters (edi ADR-0114)."""

from __future__ import annotations

import re
import shutil
from decimal import Decimal
from pathlib import Path

import edi

ROOT = Path(__file__).resolve().parents[1]
CASE = ROOT / 'tests/fixtures/projects/pd-xray-cwl_pbso4-lab_pawley/project'
ROW = re.compile(r'^(\S+) (-?\d+) (-?\d+) (-?\d+) (\S+)$', re.MULTILINE)


def _in_last_digits(token: str) -> str:
    """The example's `0.0024(1.5)` as a save writes it, `0.0024(15000)`."""
    value, _, bracket = token.rstrip(')').partition('(')
    if '.' not in bracket:
        return token
    return f'{value}({int(Decimal(bracket).scaleb(len(value.partition(".")[2])))})'


def _rows(project: Path) -> dict[tuple[str, int, int, int], str]:
    text = next((project / 'experiments').glob('*.edi')).read_text('utf-8')
    loop = text[text.index('_extracted_intensity.structure_id') :]
    rows = {}
    for match in ROW.finditer(loop):
        reflection = match[1], int(match[2]), int(match[3]), int(match[4])
        rows[reflection] = _in_last_digits(match[5])
    return rows


def test_undo_restores_the_fitted_intensities(tmp_path):
    target = tmp_path / 'project'
    shutil.copytree(CASE, target)
    # One iteration moves the intensities; the full fit is the example's business, not this test's.
    analysis = target / 'analysis/analysis.edi'
    analysis.write_text(
        analysis.read_text('utf-8').replace(
            '_minimizer.type crysta\n', '_minimizer.type crysta\n_minimizer.max_iterations 1\n', 1
        ),
        'utf-8',
    )
    before = _rows(target)
    assert before, 'The example must hold extracted intensities'

    project = edi.Project.load(str(target))
    project.fit()
    project.save()
    fitted = _rows(target)
    assert fitted.keys() == before.keys()
    assert fitted != before

    restored, was_no_op = project._undo_fit()
    assert not was_no_op
    assert any('extracted_intensity' in name for name in restored)
    project.save()
    assert _rows(target) == before

    # Nothing is left to undo: a second undo changes nothing.
    assert project._undo_fit()[1]
