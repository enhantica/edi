# SPDX-License-Identifier: BSD-3-Clause
"""A scan saved before the peak width model reopens with its TCH widths (edi ADR-0143)."""

from __future__ import annotations

import csv
import re
import shutil
from pathlib import Path

import edi

SCAN = Path(__file__).parents[1] / 'tests/fixtures/projects/pd-neut-cwl_cosio-d20_scan-3f/project'
OLD = 'd20.peak.broad_lorentz_y'
NOW = 'd20.instrument_profile.broad_lorentz_y'


def _rows(folder: Path):
    with (folder / 'analysis/results.csv').open(newline='', encoding='utf-8') as handle:
        return list(csv.DictReader(handle))


def _historical_scan(tmp_path: Path) -> Path:
    folder = tmp_path / 'scan'
    shutil.copytree(SCAN, folder)
    project = edi.Project.load(str(folder))
    (experiment,) = list(project.experiments)
    experiment.peak_profile.width_model = 'combined'
    experiment.instrument_profile.broad_lorentz_y = 0.05
    experiment.instrument_profile.broad_lorentz_y.free = True
    project.analysis.fit()
    project.save()
    # As saved before schema 5: no microstructure loop, and the results name the width the old way.
    path = folder / 'experiments/d20.edi'
    text = path.read_text(encoding='utf-8')
    assert '_microstructure.structure_id' not in text
    path.write_text(
        text.replace('_edi.schema_version 6', '_edi.schema_version 4'), encoding='utf-8'
    )
    results = folder / 'analysis/results.csv'
    header, rest = results.read_text(encoding='utf-8').split('\n', 1)
    header = re.sub(rf'(^|,){re.escape(NOW)}(?=,|\.uncertainty)', rf'\g<1>{OLD}', header)
    results.write_text(header + '\n' + rest, encoding='utf-8')
    return folder


def test_a_scan_saved_before_the_width_model_reopens_with_its_widths(tmp_path):
    folder = _historical_scan(tmp_path)
    saved = [(row[OLD], row[f'{OLD}.uncertainty']) for row in _rows(folder)]
    assert len(saved) == 3
    assert all(float(value) != 0 and float(error) > 0 for value, error in saved)

    project = edi.Project.load(str(folder))
    (experiment,) = list(project.experiments)
    assert experiment.peak_profile.width_model == 'combined'
    assert list(experiment.microstructure) == []
    project.save()

    assert [(row[NOW], row[f'{NOW}.uncertainty']) for row in _rows(folder)] == saved
