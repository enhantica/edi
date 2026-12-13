# SPDX-License-Identifier: BSD-3-Clause
"""A thresholded single-crystal fit keeps the reflections it fitted in every record of it.

The SENJU taurine example supplies 1540 reflections with a positive su and declares
_refine_ls.threshold_sigma 3. FullProf fits 947 of them (the example's PROVENANCE.md, from
FullProf's own reflection list). The fit's results files, the saved analysis.edi and a save after
reopening all count those 947, never the 1540 supplied.
"""

from __future__ import annotations

import csv
import re
import shutil
from pathlib import Path

import edi

ROOT = Path(__file__).resolve().parents[3]
EXAMPLE = ROOT / 'docs/user/cli/sc-neut-tof_taurine-senju/project'
FITTED = 947  # FullProf 8.40 over the same reflections (PROVENANCE.md)
SUPPLIED = 1540


def recorded_points(folder: Path) -> int:
    match = re.search(
        r'^_fit_result\.n_data_points\s+(\d+)\s*$',
        (folder / 'analysis/analysis.edi').read_text(encoding='utf-8'),
        re.MULTILINE,
    )
    assert match, 'the saved project records its fit'
    return int(match[1])


def test_the_fit_records_count_the_reflections_it_fitted(tmp_path):
    folder = tmp_path / 'taurine'
    shutil.copytree(EXAMPLE, folder)
    project = edi.Project.load(str(folder))
    project.analysis.fit(verbosity='off')

    with (folder / 'analysis/results_experiments.csv').open(encoding='utf-8', newline='') as file:
        rows = list(csv.DictReader(file))
    assert len(rows) == 6
    assert sum(int(row['fit_result.n_data_points']) for row in rows) == FITTED

    project.save()
    assert recorded_points(folder) == FITTED

    reopened = edi.Project.load(str(folder))
    reopened.save()
    assert recorded_points(folder) == FITTED != SUPPLIED
