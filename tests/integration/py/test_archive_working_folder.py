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
PROJECT = ROOT / 'tests/fixtures/projects/pd-neut-cwl_lbco_simulation/project'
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


def archive_lease(copy, base):
    for folder in (copy, *copy.parents):
        if folder == base or not folder.is_relative_to(base):
            break
        lease = folder.with_name(f'{folder.name}.lock')
        if lease.is_file():
            return folder, lease
    pytest.fail('The real opened archive must hold a lease beside its working root')


def age_archive_work(root, *leases):
    old = time.time() - 31 * 24 * 60 * 60
    for path in (root, *root.rglob('*'), *leases):
        os.utime(path, (old, old))


def unrelated_leftovers(owned, lease):
    other_host = owned.parent.with_name(owned.parent.name + '-other')
    candidates = [
        (owned.with_name('unmarked-' + owned.name), None),
        (owned.with_name('foreign-' + owned.name), b'Another program owns these files.\n'),
        (other_host / owned.name, lease.read_bytes()),
    ]
    for root, marker in candidates:
        root.mkdir(parents=True)
        (root / 'project.edi').write_bytes(b'An unrelated project to preserve.\n')
        lock = root.with_name(root.name + '.lock')
        if marker is not None:
            lock.write_bytes(marker)
            age_archive_work(root, lock)
        else:
            age_archive_work(root)
    return candidates


def assert_unrelated_leftovers(protected):
    for root, marker in protected:
        lock = root.with_name(root.name + '.lock')
        assert (root / 'project.edi').read_bytes() == b'An unrelated project to preserve.\n', (
            f'The sweep preserves unrelated project bytes at {root.name}'
        )
        assert (lock.read_bytes() if lock.is_file() else None) == marker, (
            f'The sweep leaves the unrelated lease state alone at {root.name}'
        )


def test_another_open_reaps_dead_work_and_leaves_live_work(tmp_path, locations, archive):
    base, _ = locations
    ready = tmp_path / 'live'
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
        age_archive_work(*archive_lease(live_copy, base))

        # Both child processes leave their working copies without normal shutdown.
        receipt = tmp_path / 'recent'
        subprocess.run(spawn_open(base, archive, receipt, 'dead'), check=True, timeout=10)
        recent_copy = Path(receipt.read_text(encoding='utf-8'))
        recent_bytes = (recent_copy / 'project.edi').read_bytes()
        recent_work = archive_lease(recent_copy, base)
        age_archive_work(*recent_work)
        # One recent member protects the whole copy even if the directory and lease are old.
        os.utime(recent_copy / 'project.edi', None)

        receipt = tmp_path / 'dead'
        subprocess.run(spawn_open(base, archive, receipt, 'dead'), check=True, timeout=10)
        dead_copy = Path(receipt.read_text(encoding='utf-8'))
        assert (
            len({live_copy, recent_copy, dead_copy}) == 3 and (dead_copy / 'project.edi').is_file()
        ), 'The three actual opens use distinct working copies and leave the dead copy present'
        dead_root, dead_lease = archive_lease(dead_copy, base)
        age_archive_work(dead_root, dead_lease)
        protected = unrelated_leftovers(dead_root, dead_lease)

        subprocess.run(
            spawn_open(base, archive, tmp_path / 'probe', 'normal'), check=True, timeout=10
        )
        assert not dead_root.exists() and not dead_lease.exists(), (
            'A later open reaps the aged work with a released lease'
        )
        assert live.poll() is None, 'The same sweep leaves the live process running'
        archive_lease(live_copy, base)
        assert (live_copy / 'project.edi').read_bytes() == live_bytes, (
            'A held lease protects the exact live project bytes'
        )
        assert (
            recent_work[1].is_file() and (recent_copy / 'project.edi').read_bytes() == recent_bytes
        ), 'A released lease does not authorize removal of recent work'
        assert_unrelated_leftovers(protected)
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
