# SPDX-License-Identifier: BSD-3-Clause
# ruff: noqa: S101 - pytest tests
"""The copy of the fitting corpus a test run makes goes with the run, however the run ends.

pixi run corpus-copy-test

Each run here is a pytest process of its own with the real fit policy, a small corpus and a
stand-in for the edi package, in a temporary folder of its own.
"""

from __future__ import annotations

import os
import shutil
import signal
import subprocess
import sys
import time
from collections.abc import Callable, Iterator
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
LOCK = '.edi-corpus-lock'

EDI = """
from types import SimpleNamespace

_edi = SimpleNamespace(__file__=__file__)


class Project:
    def fit(self):
        pass

    fit_independent = fit_joint = fit_joint_scan = fit_sequence = fit_sequential = fit


class Analysis:
    pass
"""
HELD_TEST = """
import os
from pathlib import Path


def test_held():
    copy = Path(os.environ['EDI_CRYSTA_CORPUS_ROOT'])
    os.write(1, f'copy {copy}\\n'.encode())
    os.read(0, 1)
    assert (copy / 'manifest.yml').read_text() == 'cases: []\\n'
"""


class Run:
    """A pytest run that has made its copy and waits inside a test."""

    def __init__(self, folder: Path, **environment: str) -> None:
        env = {name: value for name, value in os.environ.items() if name != 'RUNNER_TEMP'}
        env |= {
            'PYTHONPATH': os.pathsep.join((str(folder / 'lib'), str(ROOT))),
            'TMPDIR': str(folder / 'tmp'),
            'EDI_CRYSTA_CORPUS_ROOT': str(folder / 'source/tests/fitting'),
            'PYTEST_DISABLE_PLUGIN_AUTOLOAD': '1',
        }
        options = ('-ptools.testing.fit_policy', '-pno:cacheprovider', '-c', os.devnull, '-qs')
        self.process = subprocess.Popen(
            (sys.executable, '-m', 'pytest', *options, str(folder / 'test_held.py')),
            cwd=folder,
            env=env | environment,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            start_new_session=True,
        )
        said = b''
        for line in self.process.stdout:
            said += line
            if line.startswith(b'copy '):
                break
        else:
            raise AssertionError(said.decode())
        self.corpus = Path(line.decode().removeprefix('copy ').strip())
        self.copy = self.corpus.parents[1]

    def finish(self) -> int:
        self.process.communicate(b'.')
        return self.process.returncode

    def stop(self, number: signal.Signals) -> None:
        os.killpg(self.process.pid, number)
        self.process.communicate()


@pytest.fixture
def folder(tmp_path: Path) -> Path:
    for path, text in {
        'lib/edi/__init__.py': EDI,
        'test_held.py': HELD_TEST,
        'source/tests/fitting/manifest.yml': 'cases: []\n',
        'source/tests/fitting/case/data.xye': '1 2 3\n',
        'tmp/other/kept': '',
    }.items():
        (tmp_path / path).parent.mkdir(parents=True, exist_ok=True)
        (tmp_path / path).write_text(text)
    return tmp_path


@pytest.fixture
def start(folder: Path) -> Iterator[Callable[..., Run]]:
    runs = []

    def started(**environment: str) -> Run:
        runs.append(Run(folder, **environment))
        return runs[-1]

    yield started
    for run in runs:
        if run.process.poll() is None:
            run.stop(signal.SIGKILL)


def gone(path: Path) -> bool:
    until = time.monotonic() + 10
    while path.exists() and time.monotonic() < until:
        time.sleep(0.02)
    return not path.exists()


def left(folder: Path) -> set[str]:
    return {path.name for path in (folder / 'tmp').iterdir()}


def without_helper(folder: Path) -> dict[str, str]:
    """An environment whose `sh` does nothing, so a killed run leaves its copy.

    So does a run that is killed together with its helper.
    """
    (folder / 'bin').mkdir()
    (folder / 'bin/sh').symlink_to(shutil.which('true'))
    return {'PATH': f'{folder / "bin"}{os.pathsep}{os.environ["PATH"]}'}


def test_a_whole_run_removes_its_copy(folder: Path, start: Callable[..., Run]) -> None:
    run = start()
    assert run.copy.parent == folder / 'tmp'
    assert run.finish() == 0
    assert left(folder) == {'other'}


@pytest.mark.parametrize('number', [signal.SIGTERM, signal.SIGKILL])
def test_a_stopped_run_leaves_no_copy(
    folder: Path, start: Callable[..., Run], number: signal.Signals
) -> None:
    run = start()
    run.stop(number)
    assert run.process.returncode == -number
    assert gone(run.copy)
    assert left(folder) == {'other'}


def test_the_next_run_removes_an_abandoned_copy(folder: Path, start: Callable[..., Run]) -> None:
    run = start(**without_helper(folder))
    run.stop(signal.SIGKILL)
    assert (run.corpus / 'case/data.xye').exists()  # nobody was there to remove it
    following = start()
    assert not run.copy.exists()
    assert following.finish() == 0


def test_a_run_removes_no_copy_in_use(folder: Path, start: Callable[..., Run]) -> None:
    first = start()
    second = start()
    # A worker takes over its run's environment, and so copies that run's copy.
    worker = start(EDI_CRYSTA_CORPUS_ROOT=str(first.corpus))
    assert len({first.copy, second.copy, worker.copy}) == 3
    worker.stop(signal.SIGKILL)
    assert gone(worker.copy)
    assert second.finish() == 0
    assert left(folder) == {'other', first.copy.name}
    assert (first.corpus / 'case/data.xye').read_text() == '1 2 3\n'
    assert first.finish() == 0


def test_a_run_removes_only_marked_folders(folder: Path, start: Callable[..., Run]) -> None:
    tmp = folder / 'tmp'
    # Marked, but reached through a link, or under another name; and an old copy without the mark.
    for name in ('elsewhere/linked', 'tmp/other', 'tmp/edi-corpus-abandoned'):
        (folder / name / 'tests').mkdir(parents=True)
        (folder / name / LOCK).touch()
    (tmp / 'edi-corpus-link').symlink_to(folder / 'elsewhere/linked')
    (tmp / 'edi-corpus-unmarked/tests').mkdir(parents=True)
    (tmp / 'edi-corpus-file').touch()
    # Its mark is a link to a file elsewhere.
    (tmp / 'edi-corpus-false').mkdir()
    (tmp / 'edi-corpus-false' / LOCK).symlink_to(folder / 'elsewhere/linked' / LOCK)
    # What an abandoned copy links to stays.
    (tmp / 'edi-corpus-abandoned/tests/link').symlink_to(folder / 'elsewhere/linked')

    assert start().finish() == 0
    assert left(folder) == {
        'other', 'edi-corpus-link', 'edi-corpus-unmarked', 'edi-corpus-file', 'edi-corpus-false',
    }  # fmt: skip
    assert (folder / 'elsewhere/linked/tests').is_dir()
    assert (folder / 'elsewhere/linked' / LOCK).exists()
