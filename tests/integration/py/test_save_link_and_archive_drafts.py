"""A save follows its project's folder link and removes only its stopped archive draft."""

import csv
import os
import re
import select
import shutil
import signal
import socket
import subprocess
import sys
import time
from contextlib import contextmanager
from pathlib import Path

import edi
import pytest

from tests.fixtures.constraint_expressions.project import materialize

ROOT = Path(__file__).resolve().parents[3]
AFTER = 'The edit belongs in the saved project'
SCAN = Path('experiments/scan')
WORKER = """
import sys
from pathlib import Path

import edi

source, target = map(Path, sys.argv[1:])
project = edi.Project.load(source)
project.metadata.title = 'The interrupted edit'
if source == target:
    project.save()
else:
    project.save_as(target)
"""


def scan_project(directory):
    source = materialize(directory)
    analysis = source / 'analysis/analysis.edi'
    analysis.write_text(
        analysis.read_text().replace('_fitting_mode.type single', '_fitting_mode.type sequential')
        + '_sequential_fit.data_dir experiments/scan\n_sequential_fit.file_pattern *.xy\n'
    )
    scan = source / SCAN
    scan.mkdir()
    for i in range(3):
        (scan / f'{i + 1:02}.xy').write_text(
            ''.join(f'{angle} {i * angle + 1} 1\n' for angle in range(20, 101, 2))
        )
    return source


def members(folder):
    return {
        path.relative_to(folder): path.read_bytes()
        for path in folder.glob('**/*')
        if path.is_file()
    }


def check_reopen(destination, tmp_path, measured):
    project = edi.Project.load(destination)
    assert project.metadata.title == AFTER, (
        'The edit is visible on independently reopening the project'
    )
    if destination.is_file():
        destination = tmp_path / 'reopened'
        project.save_as(destination)
    assert (destination / 'project.edi').is_file(), 'The saved tree includes the project record'
    assert (destination / 'analysis/analysis.edi').is_file(), (
        'The saved tree includes the analysis record'
    )
    assert members(destination / SCAN) == measured, (
        'Every measured scan member returns with identical bytes'
    )


@pytest.mark.skipif(sys.platform == 'win32', reason='Requires an unprivileged directory symlink')
@pytest.mark.parametrize('route', ['save', 'folder', 'zip', 'h5'])
def test_project_opened_through_folder_link_can_be_saved(tmp_path, monkeypatch, route):
    monkeypatch.setenv('EDI_WORK_DIR', str(tmp_path / 'work'))
    monkeypatch.setenv('TMPDIR', str(tmp_path))
    actual = scan_project(tmp_path / 'store' / 'source')
    link = tmp_path / 'project-link'
    link.symlink_to(actual.relative_to(tmp_path), target_is_directory=True)
    old_link = link.readlink()
    old_tree = members(actual)
    measured = members(actual / SCAN)
    assert len(measured) == 3, 'The fixture gives the project three measured scan entries'

    project = edi.Project.load(link)
    project.metadata.title = AFTER
    destination = actual if route == 'save' else tmp_path / f'saved.{route}'
    if route == 'save':
        project.save()
        link_kept = link.is_symlink() and link.readlink() == old_link
        real_changed = (actual / 'project.edi').read_bytes() != old_tree[Path('project.edi')]
        assert (link_kept, real_changed) == (True, True), (
            'In-place Save leaves its link intact and writes the edited record to the real folder'
        )
        assert (link / 'project.edi').samefile(actual / 'project.edi'), (
            'The linked name still reaches the saved project record'
        )
    else:
        project.save_as(destination)
        assert members(actual) == old_tree, 'Save As leaves the entire original folder unchanged'
    assert link.is_symlink() and link.readlink() == old_link, (
        'Saving through the link leaves its original relative target unchanged'
    )
    check_reopen(destination, tmp_path, measured)


@pytest.mark.skipif(sys.platform == 'win32', reason='Requires an unprivileged directory symlink')
def test_ordinary_project_saved_through_its_folder_link(tmp_path):
    actual = materialize(tmp_path / 'store' / 'source')
    link = tmp_path / 'project-link'
    link.symlink_to(actual, target_is_directory=True)
    project = edi.Project.load(link)
    assert project.structures[0].cell.length_a.value == 4.1, (
        'The linked name opens the independently authored ordinary project'
    )
    project.structures[0].cell.length_a.value = 4.2
    project.save()
    assert link.is_symlink() and link.readlink() == actual, (
        'In-place Save preserves the ordinary project folder link'
    )
    assert edi.Project.load(actual).structures[0].cell.length_a.value == 4.2, (
        'The changed cell is saved in the actual ordinary project folder'
    )


@pytest.mark.skipif(sys.platform == 'win32', reason='Requires an unprivileged directory symlink')
def test_save_keeps_the_folder_resolved_at_opening_when_link_is_retargeted(tmp_path):
    actual = materialize(tmp_path / 'store' / 'source')
    other = materialize(tmp_path / 'store' / 'other')
    link = tmp_path / 'project-link'
    link.symlink_to(actual, target_is_directory=True)
    old_other = members(other)
    project = edi.Project.load(link)
    project.metadata.title = AFTER
    link.unlink()
    link.symlink_to(other, target_is_directory=True)

    project.save()

    assert edi.Project.load(actual).metadata.title == AFTER, (
        'Save writes to the folder opened in this session after the link has been retargeted'
    )
    assert members(other) == old_other, 'Save preserves the other project byte for byte'
    assert link.is_symlink() and link.readlink() == other, (
        'Save preserves the new target of the link without rewriting it'
    )


@pytest.mark.skipif(sys.platform == 'win32', reason='Requires an unprivileged directory symlink')
def test_parent_relative_scan_data_belongs_to_the_real_project_folder(tmp_path):
    actual = scan_project(tmp_path / 'store' / 'source')
    scans = actual.parent / 'observations'
    (actual / SCAN).rename(scans)
    original = members(scans)
    analysis = actual / 'analysis/analysis.edi'
    analysis.write_text(analysis.read_text().replace(str(SCAN), '../observations'))
    (tmp_path / 'links').mkdir()
    link = tmp_path / 'links' / 'project-link'
    link.symlink_to(actual, target_is_directory=True)
    wrong = tmp_path / 'links' / 'observations'
    wrong.mkdir()
    (wrong / 'wrong.xy').write_text('20 100 1\n')
    wrong_bytes = members(wrong)

    project = edi.Project.load(link)
    project.experiments[0].linked_structures[0].scale.free = True
    project.fit_sequential()
    result = actual / 'analysis' / 'results.csv'
    assert result.is_file(), 'The fit writes its result into the real project folder'
    with result.open(newline='') as stream:
        measured = [Path(row['file_path']) for row in csv.DictReader(stream)]
    actual_paths = [(actual / path).resolve() for path in measured]
    assert actual_paths == [scans / name for name in sorted(original)], (
        'Fit reads every original measured file in order, relative to the real folder'
    )
    project.metadata.title = AFTER
    project.save()

    with result.open(newline='') as stream:
        saved = [Path(row['file_path']) for row in csv.DictReader(stream)]
    assert [(actual / path).resolve() for path in saved] == actual_paths, (
        'The saved result still names the same measured files from the real project folder'
    )
    reopened = edi.Project.load(actual)
    assert reopened.metadata.title == AFTER and (
        actual / reopened.analysis.sequential_fit.data_dir
    ).samefile(scans), (
        'Save writes the edit and the same parent-relative scan reference to the real project'
    )
    assert members(scans) == original and members(wrong) == wrong_bytes, (
        'The actual measured files and the unrelated directory beside the link keep their bytes'
    )


@pytest.fixture(scope='module')
def archive_pause(tmp_path_factory):
    library = tmp_path_factory.mktemp('archive-pause') / 'archive-pause.so'
    result = subprocess.run(
        [
            'cc',
            '-shared',
            '-fPIC',
            '-Wall',
            '-Wextra',
            '-Werror',
            ROOT / 'tests/fixtures/project_output/archive_pause.c',
            '-ldl',
            '-o',
            library,
        ],
        capture_output=True,
        text=True,
        check=False,
        timeout=20,
    )
    assert result.returncode == 0, 'The archive pause fixture compiles: ' + result.stderr
    return library


@contextmanager
def archive_draft(source, target, scratch, library):
    environment = dict(os.environ)
    environment.update(
        LD_PRELOAD=os.pathsep.join(filter(None, (str(library), environment.get('LD_PRELOAD')))),
        EDI_TEST_ARCHIVE_PARENT=str(target.parent.resolve()),
        EDI_WORK_DIR=str(scratch / 'work'),
        TMPDIR=str(scratch),
    )
    with subprocess.Popen(
        [sys.executable, '-c', WORKER, source, target],
        env=environment,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        bufsize=0,
    ) as child:
        try:
            # The worker may print ordinary save progress before the interposed flush.
            received = bytearray()
            deadline = time.monotonic() + 10
            while b'archive-draft ' not in received or not received.endswith(b'\n'):
                ready, _, _ = select.select(
                    [child.stdout], [], [], max(0, deadline - time.monotonic())
                )
                assert ready, f'The writer reaches the private draft flush: {received!r}'
                part = os.read(child.stdout.fileno(), 4096)
                assert part, f'The writer reaches the flush before exiting: {received!r}'
                received.extend(part)
            marker = next(
                line for line in received.splitlines() if line.startswith(b'archive-draft ')
            )
            staged = Path(os.fsdecode(bytes(marker.removeprefix(b'archive-draft '))))
            assert staged.parent.parent.samefile(target.parent) and staged.parent.name.startswith(
                f'publish-{child.pid}-'
            ), 'The real archive writer made this private draft next to its target'
            assert staged.stat().st_size > 0, (
                'The observed draft is a populated archive before publication'
            )
            yield child, staged
        finally:
            if child.poll() is None:
                child.kill()
            child.wait(timeout=5)


@contextmanager
def hold_draft_lock(lock):
    script = """
import fcntl, sys
with open(sys.argv[1], 'r+b') as handle:
    fcntl.flock(handle, fcntl.LOCK_EX | fcntl.LOCK_NB)
    print('locked', flush=True)
    sys.stdin.buffer.read(1)
"""
    with subprocess.Popen(
        [sys.executable, '-c', script, lock],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
    ) as child:
        try:
            ready, _, _ = select.select([child.stdout], [], [], 5)
            assert ready and child.stdout.readline() == b'locked\n', (
                'The live writer owns the matching draft lock before cleanup'
            )
            yield child
        finally:
            child.communicate(input=b'', timeout=5)


def draft_mark(archive, host):
    return f'edi draft of {archive} on-{host}\n'.encode()


def age_draft(path, days):
    then = time.time() - days * 24 * 60 * 60
    for member in (*path.iterdir(), path) if path.is_dir() else (path,):
        os.utime(member, (then, then))


def plant_draft(folder, archive, marker=None, *, extra=False):
    folder.mkdir()
    (folder / 'archive').write_bytes(archive)
    if marker is not None:
        (folder / 'mark').write_bytes(marker)
        (folder / 'lock').touch()
    if extra:
        (folder / 'personal.bin').write_bytes(b'the user owns these bytes\0')
    return folder


@pytest.mark.skipif(
    sys.platform != 'linux', reason='Uses the Linux archive flush and SIGSTOP observer'
)
@pytest.mark.parametrize('kind', ['zip', 'h5'])
def test_next_archive_save_reaps_only_the_unused_edi_draft(
    tmp_path, monkeypatch, archive_pause, kind
):
    monkeypatch.setenv('EDI_WORK_DIR', str(tmp_path / 'work'))
    monkeypatch.setenv('TMPDIR', str(tmp_path))
    source = scan_project(tmp_path / 'source')
    measured = members(source / SCAN)
    target = tmp_path / f'project.{kind}'
    edi.Project.load(source).save_as(target)
    prior = target.read_bytes()

    with archive_draft(target, target, tmp_path, archive_pause) as (stopped, draft):
        assert target.read_bytes() == prior, (
            'The pause occurs before any replacement of the prior archive'
        )
        stopped.kill()
        assert stopped.wait(timeout=5) == -signal.SIGKILL, (
            'The writer really ends before cleanup can run'
        )
    assert draft.is_file(), 'An interrupted save leaves a genuine private draft for the next save'

    draft_files = members(draft.parent)
    host = re.sub(r'[^A-Za-z0-9-]', '_', socket.gethostname())
    same_archive = draft_mark(target.name, host)
    other_archive = draft_mark(f'other.{kind}', host)
    other_host = draft_mark(target.name, host + '-different')
    payload = draft.read_bytes()
    protected = {}
    for index, (marker, extra) in enumerate((
        (same_archive, True),
        (None, False),
        (other_archive, False),
        (other_host, False),
    )):
        folder = plant_draft(
            tmp_path / f'publish-{stopped.pid}-0-{index}', payload, marker, extra=extra
        )
        age_draft(folder, 31)
        protected[folder] = members(folder)
    live = plant_draft(tmp_path / f'publish-{stopped.pid}-0-4', payload, same_archive)
    age_draft(live, 31)
    protected[live] = members(live)

    with hold_draft_lock(live / 'lock') as living:
        project = edi.Project.load(target)
        project.metadata.title = 'A fresh Save leaves young interrupted work'
        age_draft(draft.parent, 29)
        project.save()
        assert members(draft.parent) == draft_files, (
            'A stopped draft younger than thirty days keeps the interrupted edit'
        )
        age_draft(draft.parent, 31)
        age_draft(draft, 29)
        project.save()
        assert members(draft.parent) == draft_files, (
            'A newer draft member protects an older marked folder from cleanup'
        )
        age_draft(draft.parent, 31)
        project.metadata.title = AFTER
        project.save()
        assert living.poll() is None, (
            'The same archive still has a live draft owner during cleanup'
        )
        for directory, before in protected.items():
            assert members(directory) == before, f'Cleanup leaves {directory.name} byte for byte'
        stopped_draft_removed = not draft.parent.exists()
        check_reopen(target, tmp_path, measured)
        assert stopped_draft_removed, (
            'The next save removes the stopped Edi draft beside this archive'
        )
    assert (
        set(draft_files) == {Path('archive'), Path('mark'), Path('lock')}
        and draft_files[Path('mark')] == same_archive
    ), 'An in-place writer marks exactly its private archive, name and host before publication'


@pytest.mark.skipif(
    sys.platform != 'linux', reason='Uses the Linux archive flush and SIGSTOP observer'
)
@pytest.mark.parametrize('kind', ['zip', 'h5'])
def test_first_archive_save_leaves_its_only_copy_if_stopped(
    tmp_path, monkeypatch, archive_pause, kind
):
    monkeypatch.setenv('EDI_WORK_DIR', str(tmp_path / 'work'))
    monkeypatch.setenv('TMPDIR', str(tmp_path))
    source = scan_project(tmp_path / 'source')
    target = tmp_path / f'new.{kind}'
    with archive_draft(source, target, tmp_path, archive_pause) as (stopped, draft):
        assert not target.exists(), (
            'A stopped first save has never published an archive at the chosen name'
        )
        stopped.kill()
        assert stopped.wait(timeout=5) == -signal.SIGKILL, (
            'The new archive writer really stops before publication'
        )
    first_draft = members(draft.parent)
    assert set(first_draft) == {Path('archive')}, (
        'The only copy of a first Save As has no removable in-place draft marker'
    )
    age_draft(draft.parent, 31)
    project = edi.Project.load(source)
    project.save_as(target)
    project.metadata.title = AFTER
    project.save()
    assert members(draft.parent) == first_draft, (
        'Later Save As and Save preserve the interrupted first archive byte for byte'
    )
    rescued = tmp_path / f'rescued.{kind}'
    shutil.copyfile(draft, rescued)
    assert edi.Project.load(rescued).metadata.title == 'The interrupted edit', (
        'The preserved draft is the only archive with the earlier unsaved edit'
    )
    check_reopen(target, tmp_path, members(source / SCAN))
