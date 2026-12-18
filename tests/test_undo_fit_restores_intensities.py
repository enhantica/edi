# SPDX-License-Identifier: BSD-3-Clause
"""Undo of a Pawley fit gives the extracted intensities back with the parameters (edi ADR-0114)."""

from __future__ import annotations

import re
import shutil
from pathlib import Path

import edi

ROOT = Path(__file__).resolve().parents[1]
CASE = ROOT / 'docs/user/cli/pd-xray-cwl_pbso4-lab_pawley/project'
ROW = re.compile(r'^(\S+) (-?\d+) (-?\d+) (-?\d+) (\S+)$', re.MULTILINE)


def _rows(project: Path) -> dict[tuple[str, int, int, int], str]:
    text = next((project / 'experiments').glob('*.edi')).read_text('utf-8')
    loop = text[text.index('_extracted_intensity.structure_id') :]
    rows = {}
    for match in ROW.finditer(loop):
        rows[match[1], int(match[2]), int(match[3]), int(match[4])] = match[5]
    return rows


def test_undo_restores_the_fitted_intensities(tmp_path):
    target = tmp_path / 'project'
    shutil.copytree(CASE, target)
    before = _rows(target)
    assert before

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
