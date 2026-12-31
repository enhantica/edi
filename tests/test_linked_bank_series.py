# SPDX-License-Identifier: BSD-3-Clause
"""A series of several detector banks whose files are linked from a data collection (ADR-0130)."""

import hashlib
import json
import shutil
from pathlib import Path

import easydiffraction as edi
import pytest

CASE = Path(__file__).resolve().parents[1] / 'tests/fixtures/projects'
WISH = CASE / 'pd-neut-tof_y2cugamn4o12-wish_scan-32p'
LATP = CASE / 'pd-xray-cwl_latp-bm01_scan'


def served(case: Path, folder: Path) -> Path:
    """A collection folder that publishes the case's scan files as one entry."""
    entry = f'{case.name}-scan-files'
    target = folder / 'collection' / 'data' / entry
    shutil.copytree(case / 'scan', target)
    files = [
        {
            'path': f'data/{entry}/{file.name}',
            'format': file.suffix[1:],
            'sha256': hashlib.sha256(file.read_bytes()).hexdigest(),
            'bytes': file.stat().st_size,
        }
        for file in sorted(target.iterdir(), key=lambda file: file.name.encode())
    ]
    document = {
        'schema': 'edi-data-index/1',
        'entries': [{'id': entry, 'kind': 'data', 'files': files}],
    }
    (folder / 'collection' / 'index.json').write_text(json.dumps(document), encoding='utf-8')
    return folder / 'collection'


@pytest.mark.parametrize(
    ('case', 'name', 'points'),
    # 195 rows of the second hold -1 with an uncertainty of 0: not measured, so they stay
    # without weight.
    [(WISH, 'wish_2_9', 4399), (LATP, 'bm01', 3358)],
    ids=['banks', 'one-experiment'],
)
def test_a_linked_example_takes_its_template_data_from_the_collection(
    tmp_path, monkeypatch, case, name, points
):
    monkeypatch.setenv('EDI_COLLECTION', str(served(case, tmp_path)))
    monkeypatch.setenv('EDI_CACHE_DIR', str(tmp_path / 'cache'))
    shutil.copytree(case / 'project', tmp_path / 'project')
    project = edi.Project.load(str(tmp_path / 'project'))
    project.analysis.calculate()
    banks = {
        bank.name: bank
        for experiment in project.experiments
        for dataset in getattr(experiment, 'datasets', (experiment,))
        for bank in getattr(dataset, 'banks', (dataset,))
    }
    assert len(banks[name].data.intensity_meas) == points
