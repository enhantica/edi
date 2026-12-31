# SPDX-License-Identifier: BSD-3-Clause
"""A scan fit asks what a data file holds when it reaches the file, not before (ADR-0026)."""

import ctypes
import os
import shutil
import struct
import sys
from pathlib import Path

import edi
import pytest

PROJECT = Path(__file__).resolve().parents[1] / 'tests/fixtures/scan_template/project'
FIRST, SECOND, LAST = 'all594687.dat', 'all594791.dat', 'all594842.dat'
# A GSAS data file by its BANK record, with one row of ten counts.
GSAS = 'Co2SiO4\nBANK 1 10 1 CONST 1000 10 0 0 STD\n' + '     100' * 10 + '\n'


@pytest.fixture
def scan(tmp_path):
    """The shipped scan of three D20 patterns, and its data folder."""
    shutil.copytree(PROJECT, tmp_path / 'project')
    return tmp_path / 'project', tmp_path / 'project/experiments/d20_scan'


def fit(folder, **callbacks):
    """The files fitted, and those left out with why."""
    project = edi.Project.load(folder)
    done = []
    also = callbacks.pop('on_file_complete', None)

    def complete(row):
        done.append(row.file_name)
        if also is not None:
            also(row)

    project.analysis.fit(on_file_complete=complete, **callbacks)
    return done, dict(project._scan_notes()['refused'])


@pytest.mark.parametrize('mode', ['sequential', 'independent'])
def test_a_file_of_another_format_is_left_out_with_its_reason(scan, mode):
    folder, data = scan
    analysis = folder / 'analysis/analysis.edi'
    text = analysis.read_text(encoding='utf-8')
    analysis.write_text(text.replace('type sequential', f'type {mode}'), encoding='utf-8')
    (data / SECOND).write_text(GSAS, encoding='utf-8')
    done, refused = fit(folder)
    assert done == [FIRST, LAST]
    assert list(refused) == [SECOND]
    assert f'{SECOND} is a GSAS data file (it has a BANK record)' in refused[SECOND]


def test_a_later_file_is_not_looked_at_before_the_fit_reaches_it(scan):
    folder, data = scan
    good = (data / LAST).read_bytes()
    (data / LAST).write_text(GSAS, encoding='utf-8')

    def repair(row):
        if row.file_name == FIRST:
            (data / LAST).write_bytes(good)

    done, refused = fit(folder, on_file_complete=repair)
    assert done == [FIRST, SECOND, LAST]
    assert refused == {}


def test_a_file_named_as_another_format_refuses_the_fit_before_it_starts(scan):
    folder, data = scan
    shutil.move(data / LAST, data / 'all594842.nxs')
    analysis = folder / 'analysis/analysis.edi'
    text = analysis.read_text(encoding='utf-8')
    assert 'file_pattern *.dat' in text
    pattern = text.replace('file_pattern *.dat', 'file_pattern all594*')
    analysis.write_text(pattern, encoding='utf-8')
    with pytest.raises(ValueError, match=r'all594842\.nxs is a NeXus or HDF5 file'):
        fit(folder)
    assert not (folder / 'analysis/results.csv').exists()


@pytest.mark.skipif(sys.platform != 'linux', reason='counts openings with inotify')
def test_the_last_file_is_opened_only_by_its_own_fit(scan):
    folder, data = scan
    libc = ctypes.CDLL(None, use_errno=True)
    watch = libc.inotify_init1(os.O_NONBLOCK)
    assert watch >= 0
    opening, closing = 0x20, 0x10  # both watched, as inotify joins two equal events in a row
    try:
        assert libc.inotify_add_watch(watch, os.fsencode(data), opening | closing) >= 0

        def opened(name):
            """How often `name` was opened since the last call."""
            try:
                events = os.read(watch, 1 << 20)
            except BlockingIOError:
                return 0
            count = at = 0
            while at < len(events):
                _, mask, _, size = struct.unpack_from('iIII', events, at)
                file = events[at + 16 : at + 16 + size].rstrip(b'\0')
                count += bool(mask & opening) and file == name.encode()
                at += 16 + size
            return count

        seen = {}
        fit(folder, on_file_complete=lambda row: seen.update({row.file_name: opened(LAST)}))
    finally:
        os.close(watch)
    assert seen[FIRST] == seen[SECOND] == 0
    # What the file holds, its points, and the value the extract rule reads.
    assert seen[LAST] == 3
