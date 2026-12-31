# SPDX-License-Identifier: BSD-3-Clause
"""The number of threads or cores never changes a sequential scan's results (ADR-0116).

The scan has three files and is saved with Parallel fits 3, so its files are one group, and every
file of the first group starts from the template. An independent scan starts every file from the
template too, by definition, so it writes the expected results file.
"""

import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
SCAN = ROOT / 'tests/fixtures/projects/pd-neut-cwl_cosio-d20_scan-3f/project'
FREE = ('_cell.length_', '_instrument.calib_twotheta_offset', 'cosio ')
RUNS = ('threads-1', 'cores-1', 'cores-2', 'cores-8')

# What --threads N and --cores N set, without the commands' saves; --cores N sets N threads too.
# The threads come first, since a cores count stays set in its process.
FITS = """
import sys, edi
from edi import _edi
for project in sys.argv[1:]:
    option, count = project.rsplit('/', 1)[1].split('-')
    if option == 'threads':
        _edi._set_engine_threads(int(count))
    else:
        _edi._set_cores_for_fitting(int(count))
    edi.Project.load(project).analysis.fit(verbosity='off')
"""


def replaced(text: str, old: str, new: str) -> str:
    assert text.count(old) == 1, 'the example holds the setting this test changes'
    return text.replace(old, new)


def scan_project(folder: Path, mode: str) -> Path:
    """The example's files from 25 to 45 degrees; cell, offset and scale free."""
    shutil.copytree(SCAN, folder)
    for name in ('structures/cosio.edi', 'experiments/d20.edi'):
        lines = (folder / name).read_text(encoding='utf-8').splitlines()
        lines = [line if line.startswith(FREE) else line.replace('()', '') for line in lines]
        (folder / name).write_text('\n'.join(lines) + '\n', encoding='utf-8')
    for file in (folder / 'experiments/d20_scan').glob('*.dat'):
        # 6 header lines, then steps of 0.1 degrees
        lines = file.read_text(encoding='utf-8').splitlines()
        file.write_text('\n'.join(lines[:6] + lines[256:456]) + '\n', encoding='utf-8')
    analysis = folder / 'analysis/analysis.edi'
    text = analysis.read_text(encoding='utf-8')
    text = replaced(text, '_fitting_mode.type sequential', f'_fitting_mode.type {mode}')
    text = replaced(
        text,
        '_sequential_fit.reverse false',
        '_sequential_fit.reverse false\n_sequential_fit.parallel_fits 3',
    )
    analysis.write_text(text, encoding='utf-8')
    return folder


def test_no_thread_or_core_count_changes_a_scan(tmp_path):
    template = scan_project(tmp_path / 'independent' / 'threads-1', 'independent')
    scans = [scan_project(tmp_path / run, 'sequential') for run in RUNS]
    run = subprocess.run(
        [sys.executable, '-c', FITS, *(path.as_posix() for path in (template, *scans))],
        capture_output=True,
        text=True,
        check=False,
        timeout=60,
        env={**os.environ, 'OMP_NUM_THREADS': '1'},
    )
    assert run.returncode == 0, f'every scan is fitted: {run.stdout[-1500:]}{run.stderr[-1500:]}'

    expected = (template / 'analysis/results.csv').read_bytes()
    assert expected.count(b'\n') == 4, 'the results hold a header and one row for each file'
    results = {scan.name: (scan / 'analysis/results.csv').read_bytes() for scan in scans}
    assert [name for name, result in results.items() if result != expected] == [], (
        'a scan gives the same numbers on every machine, whatever its threads and cores'
    )
