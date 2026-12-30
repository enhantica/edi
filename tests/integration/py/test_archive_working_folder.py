# SPDX-License-Identifier: BSD-3-Clause
"""The folder a project saved as an archive works in is closed to other users (ADR-0137)."""

import os
import shutil
import stat
import subprocess
import sys
import time
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[3]
PROJECT = ROOT / 'docs/user/cli/pd-neut-cwl_lbco_simulation/project'
posix_mode = pytest.mark.skipif(sys.platform == 'win32', reason='folders have no mode there')


@pytest.fixture(autouse=True)
def usual_mask():
    before = os.umask(0o022)
    yield
    os.umask(before)


@pytest.fixture(autouse=True)
def locations(tmp_path, monkeypatch):
    own = tmp_path / 'work'
    temporary = tmp_path / 'temporary'
    temporary.mkdir()
    monkeypatch.setenv('EDI_WORK_DIR', str(own))
    for key in ('TMPDIR', 'TMP', 'TEMP'):
        monkeypatch.setenv(key, str(temporary))
    return own, temporary


@pytest.fixture
def project(tmp_path):
    """A project opened from a folder only its owner may open."""
    folder = shutil.copytree(PROJECT, tmp_path / 'project')
    folder.chmod(0o700)
    return edi.Project.load(folder)


def closed_to_others(project: edi.Project, working_base: Path) -> bool:
    """Whether one of edi's own folders on the way to the project's files is the user's alone."""
    folder = Path(project.metadata.path).resolve()
    base = working_base.resolve()
    assert folder.is_relative_to(base) and folder != base, (
        'The working copy stays under the test-owned EDI_WORK_DIR'
    )
    return any(
        stat.S_IMODE(place.stat().st_mode) == 0o700
        for place in (folder, *folder.parents)
        if place != base and place.is_relative_to(base)
    )


@posix_mode
@pytest.mark.parametrize('name', ['one.zip', 'one.h5'])
def test_the_working_folder_is_closed_after_save_as(tmp_path, project, name, locations):
    project.save_as(tmp_path / name)
    assert (Path(project.metadata.path) / 'project.edi').is_file(), (
        'the project works from an unpacked copy of its archive'
    )
    assert closed_to_others(project, locations[0]), (
        'Nobody else reaches the files of a private project'
    )


@posix_mode
def test_the_working_folder_is_closed_after_a_later_save(tmp_path, project, locations):
    project.save_as(tmp_path / 'one.zip')
    before = Path(project.metadata.path)
    project.save()
    after = Path(project.metadata.path)
    assert closed_to_others(project, locations[0]), (
        'Nobody else reaches the files of a private project'
    )
    assert after != before, 'a save to the archive works from a new copy'
    assert not before.parent.exists(), 'the earlier copy goes with the private folder around it'
    assert edi.Project.load(tmp_path / 'one.zip').name == project.name, 'the archive opens again'


@pytest.fixture
def archive(tmp_path):
    source = tmp_path / 'source.zip'
    edi.Project.load(PROJECT).save_as(source)
    return source


_OPEN = """
import os
from pathlib import Path
import sys
import edi

root, archive, receipt, mode = sys.argv[1:]
before = set(Path(root).rglob('project.edi'))
project = edi.Project.load(archive)
opened = set(Path(root).rglob('project.edi')) - before
assert len(opened) == 1, (root, opened)
folder = opened.pop().parent
ready = Path(receipt).with_suffix('.writing')
ready.write_text(str(folder), encoding='utf-8')
ready.replace(receipt)
if mode == 'dead':
    os._exit(0)
if mode == 'live':
    sys.stdin.buffer.read(1)
"""


def spawn_open(base, archive, receipt, mode):
    return [sys.executable, '-c', _OPEN, str(base), str(archive), str(receipt), mode]


def test_another_open_reaps_dead_work_and_leaves_live_work(tmp_path, locations, archive):
    base, _ = locations
    ready = tmp_path / 'live'
    gone = tmp_path / 'dead'
    probe = tmp_path / 'probe'
    live = subprocess.Popen(
        spawn_open(base, archive, ready, 'live'),
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
    )
    try:
        until = time.monotonic() + 10
        while not ready.exists() and live.poll() is None and time.monotonic() < until:
            time.sleep(0.02)
        assert ready.exists() and live.poll() is None, (
            'A separate live owner has opened the actual archive and is still alive'
        )
        live_copy = Path(ready.read_text(encoding='utf-8'))
        live_bytes = (live_copy / 'project.edi').read_bytes()

        subprocess.run(spawn_open(base, archive, gone, 'dead'), check=True, timeout=10)
        dead_copy = Path(gone.read_text(encoding='utf-8'))
        assert dead_copy != live_copy and (dead_copy / 'project.edi').is_file(), (
            'A different process really died leaving its working copy behind'
        )

        subprocess.run(spawn_open(base, archive, probe, 'normal'), check=True, timeout=10)
        assert not dead_copy.exists(), 'A later open reaps the dead process working copy'
        assert live.poll() is None and (live_copy / 'project.edi').read_bytes() == live_bytes, (
            'The same sweep leaves the live process and its exact project bytes alone'
        )
    finally:
        if live.poll() is None:
            live.terminate()
        live.communicate(timeout=10)


@posix_mode
@pytest.mark.skipif(
    getattr(os, 'geteuid', lambda: -1)() == 0, reason='root can write through mode bits'
)
def test_open_falls_back_to_temporary_when_the_state_home_is_read_only(
    tmp_path, monkeypatch, locations, archive
):
    _, temporary = locations
    home = tmp_path / 'read-only-home'
    home.mkdir(mode=0o500)
    receipt = tmp_path / 'fallback'
    monkeypatch.delenv('EDI_WORK_DIR')
    monkeypatch.setenv('HOME', str(home))
    monkeypatch.setenv('XDG_STATE_HOME', str(home))
    try:
        assert not os.access(home, os.W_OK), 'The isolated home is genuinely read-only'
        subprocess.run(spawn_open(temporary, archive, receipt, 'dead'), check=True, timeout=10)
        working = Path(receipt.read_text(encoding='utf-8'))
        assert working.is_relative_to(temporary) and (working / 'project.edi').is_file(), (
            'Archive open leaves a real working copy inside the isolated temporary fallback'
        )
        assert not list(home.iterdir()), 'The read-only home stays untouched'
    finally:
        home.chmod(0o700)


def test_open_uses_the_platform_state_home_when_no_override_is_set(
    tmp_path, monkeypatch, locations, archive
):
    _, temporary = locations
    home = tmp_path / 'home'
    state = tmp_path / 'state'
    home.mkdir()
    state.mkdir()
    monkeypatch.delenv('EDI_WORK_DIR')
    monkeypatch.setenv('HOME', str(home))
    monkeypatch.setenv('XDG_STATE_HOME', str(state))
    monkeypatch.setenv('LOCALAPPDATA', str(state))
    base = home / 'Library' / 'Application Support' if sys.platform == 'darwin' else state
    expected = base / 'EasyDiffraction' / 'EasyDiffraction' / 'projects'
    receipt = tmp_path / 'default-location'

    subprocess.run(spawn_open(expected, archive, receipt, 'dead'), check=True, timeout=10)

    working = Path(receipt.read_text(encoding='utf-8'))
    assert working.is_relative_to(expected) and not working.is_relative_to(temporary), (
        'Default archive work uses the private platform state location'
    )
    assert (working / 'project.edi').is_file(), (
        'The real archive was unpacked into that state location'
    )
