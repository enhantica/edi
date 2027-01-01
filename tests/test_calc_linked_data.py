# SPDX-License-Identifier: BSD-3-Clause
"""`edi calc` of a scan whose measured files are linked from a collection (ADR-0137).

Its data arrive with the calculation, after calc chose what it writes.
"""

import os
import subprocess
import sys
from pathlib import Path

import pytest

from tests.test_linked_scan_refit import FILES, LATP, link_two_files


def calc(folder: Path, *options: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, '-m', 'edi', 'calc', str(folder / 'project'), *options],
        capture_output=True,
        text=True,
        check=False,
        timeout=300,
        env={
            **os.environ,
            'EDI_COLLECTION': str(folder / 'collection'),
            'EDI_CACHE_DIR': str(folder / 'cache'),
        },
    )


def contents(folder: Path) -> dict[str, bytes]:
    return {
        str(path.relative_to(folder)): path.read_bytes()
        for path in folder.rglob('*')
        if path.is_file()
    }


def calculated_positions(document: Path) -> list[float]:
    text = document.read_text(encoding='utf-8')
    rows = text.split('_data_calc.intensity_calc\n', 1)[1].split('\n\n', 1)[0]
    return [float(row.split()[1]) for row in rows.splitlines() if row[:1].isdigit()]


def measured_positions(file: Path) -> list[float]:
    rows = (line.split() for line in file.read_text(encoding='utf-8').splitlines())
    return [float(row[0]) for row in rows if row and row[0][0].isdigit()]


@pytest.fixture(params=['named start', 'no named start'])
def linked(request, tmp_path: Path) -> Path:
    project = link_two_files(tmp_path)
    if request.param == 'no named start':
        analysis = project / 'analysis' / 'analysis.edi'
        lines = analysis.read_text(encoding='utf-8').splitlines(keepends=True)
        kept = [line for line in lines if not line.startswith('_sequential_fit.template_file')]
        assert len(kept) == len(lines) - 1
        analysis.write_text(''.join(kept), encoding='utf-8')
    return tmp_path


def test_the_series_goes_into_the_project_s_own_document(linked: Path) -> None:
    before = contents(linked / 'project')
    collection = contents(linked / 'collection')
    done = calc(linked)
    assert done.returncode == 0, done.stderr[-1500:]
    after = contents(linked / 'project')
    assert {name for name in after if after[name] != before.get(name)} == {'experiments/bm01.edi'}
    assert set(after) == set(before)
    assert contents(linked / 'collection') == collection
    # The document holds six figures.
    first = measured_positions(LATP / 'scan' / FILES[0])
    written = calculated_positions(linked / 'project' / 'experiments' / 'bm01.edi')
    assert written == pytest.approx(first, rel=1e-5)
    # The project with its new series is read and calculated again, to the same text.
    assert calc(linked).returncode == 0
    assert contents(linked / 'project') == after


def test_output_leaves_the_source_as_it_was(linked: Path) -> None:
    before = contents(linked / 'project')
    done = calc(linked, '--output', str(linked / 'copy'))
    assert done.returncode == 0, done.stderr[-1500:]
    assert contents(linked / 'project') == before
    # The document holds six figures.
    first = measured_positions(LATP / 'scan' / FILES[0])
    written = calculated_positions(linked / 'copy' / 'experiments' / 'bm01.edi')
    assert written == pytest.approx(first, rel=1e-5)


@pytest.mark.parametrize('where', ['in place', 'output'])
@pytest.mark.parametrize('fault', ['missing', 'changed'])
def test_data_that_do_not_come_are_refused(linked: Path, fault: str, where: str) -> None:
    for file in (linked / 'collection' / 'data').rglob('*.dat'):
        if fault == 'missing':
            file.unlink()
        else:
            file.write_bytes(file.read_bytes() + b'70 1 1\n')
    before = contents(linked / 'project')
    done = calc(linked, *(['--output', str(linked / 'copy')] if where == 'output' else []))
    assert done.returncode != 0
    assert 'Traceback' not in done.stderr
    assert 'latp' in done.stderr
    assert contents(linked / 'project') == before
    assert not (linked / 'copy').exists()


def test_a_dry_run_writes_nothing(linked: Path) -> None:
    before = contents(linked / 'project')
    done = calc(linked, '--dry')
    assert done.returncode == 0, done.stderr[-1500:]
    assert contents(linked / 'project') == before
