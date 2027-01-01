"""A save follows its project's folder link and removes only its stopped archive draft."""

import csv
import os
import re
import select
import shutil
import signal
import subprocess
import sys
import time
from contextlib import contextmanager
from pathlib import Path
from zipfile import ZipFile

import edi
import pytest

from tests.conftest import corpus_case_dir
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


@pytest.fixture
def tmp_path(memory_path):
    return memory_path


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


CORPUS_SCAN = 'cosio-d20-scan-3f'
CORPUS_DATA = Path('experiments/d20_scan')


def linked_scan_project(directory):
    return shutil.copytree(corpus_case_dir(CORPUS_SCAN) / 'project', directory)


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
@pytest.mark.parametrize('stopped', [False, True], ids=['complete', 'stopped-save'])
def test_core_save_refuses_a_retargeted_parent_link_before_recovery(tmp_path, stopped):
    original = materialize(tmp_path / 'A' / 'run')
    other = materialize(tmp_path / 'B' / 'run')
    (other / 'foreign.bin').write_bytes(b'the other run belongs to the user\0')
    current = tmp_path / 'current'
    current.symlink_to(original.parent, target_is_directory=True)
    project = edi.Project.load(current / 'run')
    project.metadata.title = AFTER
    original_bytes = members(original.parent)
    holder = other.with_name(f'.{other.name}.crysta-save-stopped')
    if stopped:
        holder.mkdir()
        (holder / 'journal').write_text(f'crysta-folder-swap\naside\n{other.name}\n')
        other.rename(holder / 'previous')
    other_bytes = members(other.parent)
    current.unlink()
    current.symlink_to(other.parent, target_is_directory=True)

    with pytest.raises(edi.IoError) as failure:
        project.save()

    assert members(other.parent) == other_bytes, (
        'The other run and its stopped save must be untouched even if Save refuses'
    )
    if stopped:
        assert holder.is_dir() and not other.exists(), (
            'The refused Save leaves the stopped exchange in its original aside phase'
        )
    note = str(failure.value)
    assert str(original.resolve()) in note and str(other.parent.resolve() / 'run') in note, (
        'The refusal names both the opened folder and the new destination: ' + note
    )
    assert members(original.parent) == original_bytes, (
        'The refused Save leaves the open project intact'
    )
    assert current.is_symlink() and current.readlink() == other.parent, (
        'Save must not replace or retarget the parent link'
    )

    if not stopped:
        current.unlink()
        current.symlink_to(original.parent, target_is_directory=True)
        project.save()
        assert edi.Project.load(original).metadata.title == AFTER, (
            'Putting the link back allows the same open project to save its edit'
        )
        assert members(other.parent) == other_bytes, (
            'The successful retry still leaves B untouched'
        )


@pytest.mark.skipif(sys.platform == 'win32', reason='Requires an unprivileged directory symlink')
@pytest.mark.parametrize('route', ['folder', 'zip'])
@pytest.mark.parametrize('missing_source', [False, True], ids=['original', 'original-missing'])
def test_core_save_as_carries_only_the_opened_run_after_a_parent_link_switch(
    tmp_path, monkeypatch, route, missing_source
):
    monkeypatch.setenv('EDI_WORK_DIR', str(tmp_path / 'work'))
    original = scan_project(tmp_path / 'A' / 'run')
    other = scan_project(tmp_path / 'B' / 'run')
    (other / SCAN / '01.xy').write_text('20 903 1\n30 904 1\n40 905 1\n')
    (other / SCAN / '04.xy').write_text('20 906 1\n30 907 1\n40 908 1\n')
    (original / 'notes.bin').write_bytes(b'User notes for A\0')
    (other / 'notes.bin').write_bytes(b'User notes for B\0')
    (other / 'foreign-only.bin').write_bytes(b'Not a member of the open project')
    original_bytes, other_bytes = members(original), members(other)
    current = tmp_path / 'current'
    current.symlink_to(original.parent, target_is_directory=True)
    project = edi.Project.load(current / 'run')
    project.metadata.title = AFTER
    current.unlink()
    current.symlink_to(other.parent, target_is_directory=True)
    destination = tmp_path / ('copied.zip' if route == 'zip' else 'copied')

    aside = original.with_name('parked')
    if missing_source:
        original.rename(aside)

    with pytest.raises(edi.IoError, match=re.escape(str(original.resolve()))) as failure:
        project.save_as(destination)

    assert str(other.resolve()) in str(failure.value), 'The refusal also names the new run'
    assert not destination.exists(), 'A refused Save As creates no destination'
    if missing_source:
        assert not original.exists(), 'The refused copy does not recreate the missing source'
    assert members(aside if missing_source else original) == original_bytes, (
        'The refused copy leaves the opened project intact'
    )
    assert members(other) == other_bytes, 'The refused copy leaves every file in B untouched'
    assert current.is_symlink() and current.readlink() == other.parent, (
        'Save As leaves the parent link pointing to B'
    )

    if missing_source:
        aside.rename(original)
    current.unlink()
    current.symlink_to(original.parent, target_is_directory=True)
    project.save_as(destination)

    if route == 'zip':
        with ZipFile(destination) as archive:
            files = [item for item in archive.infolist() if not item.is_dir()]
            saved = {Path(item.filename): archive.read(item) for item in files}
            assert len(saved) == len(files), 'The copied archive contains each file only once'
    else:
        saved = members(destination)
    expected = {name: data for name, data in original_bytes.items() if name.suffix != '.edi'}
    assert {name: data for name, data in saved.items() if name.suffix != '.edi'} == expected, (
        'With the link restored, only scan and side files from A are copied'
    )
    assert edi.Project.load(destination).metadata.title == AFTER, (
        'The retried Save As reopens with the edit to the originally opened model'
    )
    assert members(original) == original_bytes, 'The successful retry leaves A intact'
    assert members(other) == other_bytes, 'The successful retry leaves B intact'


def test_core_save_as_from_readonly_archive(tmp_path, monkeypatch):
    monkeypatch.setenv('EDI_WORK_DIR', str(tmp_path / 'work'))
    source = scan_project(tmp_path / 'source')
    original = tmp_path / 'read-only.zip'
    edi.Project.load(source).save_as(original)
    original.chmod(0o444)
    before = original.read_bytes()

    project = edi.Project.load(original)
    project.metadata.title = AFTER
    destination = tmp_path / 'copied.zip'
    project.save_as(destination)

    assert original.read_bytes() == before, 'Save As leaves the read-only archive byte for byte'
    assert original.stat().st_mode & 0o222 == 0, 'Save As does not alter the archive permissions'
    check_reopen(destination, tmp_path, members(source / SCAN))


def test_core_never_saved_project_can_save_as(tmp_path):
    source = materialize(tmp_path / 'fixture')
    (structure,) = (source / 'structures').glob('*.edi')
    (experiment,) = (source / 'experiments').glob('*.edi')
    project = edi.Project()
    project.structures.clear()
    project.structures.add_from_edi_path(structure)
    project.experiments.clear()
    project.experiments.add_from_edi_path(experiment)
    project.metadata.title = AFTER
    destination = tmp_path / 'first-save'

    project.save_as(destination)

    assert edi.Project.load(destination).metadata.title == AFTER, (
        "Save As publishes a never-saved project's edit"
    )


@pytest.mark.skipif(sys.platform == 'win32', reason='Requires an unprivileged directory symlink')
def test_parent_relative_scan_data_belongs_to_the_real_project_folder(tmp_path):
    actual = linked_scan_project(tmp_path / 'store' / 'source')
    scans = actual.parent / 'observations'
    (actual / CORPUS_DATA).rename(scans)
    original = members(scans)
    analysis = actual / 'analysis/analysis.edi'
    analysis.write_text(analysis.read_text().replace(CORPUS_DATA.as_posix(), '../observations'))
    (tmp_path / 'links').mkdir()
    link = tmp_path / 'links' / 'project-link'
    link.symlink_to(actual, target_is_directory=True)
    wrong = tmp_path / 'links' / 'observations'
    wrong.mkdir()
    shutil.copyfile(scans / min(original), wrong / 'wrong.dat')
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


@pytest.mark.skipif(sys.platform == 'win32', reason='Requires an unprivileged directory symlink')
def test_parent_link_preserves_the_typed_project_base_for_parent_relative_data(tmp_path):
    actual = linked_scan_project(tmp_path / 'physical' / 'anchor' / 'project')
    physical_data = actual.parents[1] / 'shared'
    typed_parent = tmp_path / 'typed' / 'anchor'
    typed_parent.mkdir(parents=True)
    typed_data = typed_parent / 'shared'
    opened_at = typed_parent / 'view' / actual.name
    opened_at.parent.symlink_to(actual.parent, target_is_directory=True)
    (actual / CORPUS_DATA).rename(typed_data)
    first, second, third = sorted(typed_data.glob('*.dat'))
    physical_data.mkdir()
    second.rename(physical_data / 'other.dat')
    first.rename(typed_data / 'typed.dat')
    third.unlink()
    analysis = actual / 'analysis/analysis.edi'
    analysis.write_text(analysis.read_text().replace(CORPUS_DATA.as_posix(), '../../shared'))
    expected_data, other_data = members(typed_data), members(physical_data)

    project = edi.Project.load(opened_at)
    assert Path(project.location) == opened_at, (
        'Opening through a parent link retains the path the user typed'
    )
    project.experiments[0].linked_structures[0].scale.free = True
    project.fit_sequential()
    result = actual / 'analysis/results.csv'
    with result.open(newline='') as stream:
        measured = [row['file_path'] for row in csv.DictReader(stream)]
    assert measured == ['../../shared/other.dat'], (
        'The parent-relative declaration reads the same file through a parent alias as 26.20'
    )
    project.metadata.title = AFTER
    project.save()

    reopened = edi.Project.load(opened_at)
    assert (Path(reopened.location), reopened.metadata.title) == (opened_at, AFTER), (
        'Save persists the edit and a new opening still uses the typed parent alias'
    )
    assert members(typed_data) == expected_data and members(physical_data) == other_data, (
        'The two data folders keep their different measured inputs unchanged'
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


def draft_lock(folder):
    return folder.with_suffix('.lock')


def draft_mark(folder):
    return f'edi work folder {folder.name}\n'.encode()


def age_draft(path, days):
    then = time.time() - days * 24 * 60 * 60
    for member in (*path.iterdir(), path) if path.is_dir() else (path,):
        os.utime(member, (then, then))


def plant_draft(folder, archive, *, marker='correct', extra=False):
    folder.mkdir()
    (folder / 'archive').write_bytes(archive)
    if marker == 'correct':
        draft_lock(folder).write_bytes(draft_mark(folder))
    elif marker == 'wrong':
        draft_lock(folder).write_bytes(draft_mark(folder.with_name('some-other-folder')))
    if extra:
        (folder / 'personal.bin').write_bytes(b'the user owns these bytes\0')
    age_draft(folder, 31)
    if draft_lock(folder).is_file():
        age_draft(draft_lock(folder), 31)
    return folder


def draft_snapshot(folder):
    lock = draft_lock(folder)
    return members(folder), lock.read_bytes() if lock.is_file() else None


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

    before = draft_snapshot(draft.parent)
    lock = draft_lock(draft.parent)
    payload = draft.read_bytes()
    protected = {}
    for index, (marker, extra) in enumerate((
        ('correct', True),
        ('absent', False),
        ('wrong', False),
    )):
        folder = plant_draft(
            tmp_path / f'publish-{stopped.pid}-0-{index}', payload, marker=marker, extra=extra
        )
        protected[folder] = draft_snapshot(folder)
    live = plant_draft(tmp_path / f'publish-{stopped.pid}-0-3', payload)
    protected[live] = draft_snapshot(live)

    with hold_draft_lock(draft_lock(live)) as living:
        project = edi.Project.load(target)
        project.metadata.title = 'A fresh Save leaves young interrupted work'
        age_draft(draft.parent, 29)
        if lock.is_file():
            age_draft(lock, 31)
        project.save()
        assert draft_snapshot(draft.parent) == before, (
            'An old lock cannot make a young draft eligible for cleanup'
        )
        age_draft(draft.parent, 31)
        if lock.is_file():
            age_draft(lock, 29)
        project.save()
        assert draft_snapshot(draft.parent) == before, (
            'An old draft cannot make its young sibling lock eligible for cleanup'
        )
        if lock.is_file():
            age_draft(lock, 31)
        age_draft(draft, 29)
        project.save()
        assert draft_snapshot(draft.parent) == before, (
            'A newer archive member protects an older marked folder from cleanup'
        )
        age_draft(draft, 31)
        project.metadata.title = AFTER
        project.save()
        assert living.poll() is None, (
            'The same archive still has a live draft owner during cleanup'
        )
        for directory, expected in protected.items():
            assert draft_snapshot(directory) == expected, (
                f'Cleanup leaves the files and sibling marker of {directory.name} byte for byte'
            )
        stopped_draft_removed = not draft.parent.exists() and not lock.exists()
        check_reopen(target, tmp_path, measured)
        assert stopped_draft_removed, (
            'The next save removes the aged stopped draft and its sibling lock'
        )
    assert before == ({Path('archive'): payload}, draft_mark(draft.parent)), (
        'An interrupted in-place save has the real sibling marker and only its archive'
    )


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
    first_draft = draft_snapshot(draft.parent)
    lock = draft_lock(draft.parent)
    project = edi.Project.load(source)
    project.save_as(target)
    assert draft_snapshot(draft.parent) == first_draft, (
        'A fresh Save As keeps the younger interrupted first archive and its sibling marker'
    )
    rescued = tmp_path / f'rescued.{kind}'
    shutil.copyfile(draft, rescued)
    assert edi.Project.load(rescued).metadata.title == 'The interrupted edit', (
        'The preserved draft is the only archive with the earlier unsaved edit'
    )
    age_draft(draft.parent, 31)
    if lock.is_file():
        age_draft(lock, 31)
    project.metadata.title = AFTER
    another = tmp_path / f'another.{kind}'
    project.save_as(another)
    assert not draft.parent.exists() and not lock.exists(), (
        'A successful fresh Save As also removes a stopped draft and sibling lock after 30 days'
    )
    assert first_draft == ({Path('archive'): rescued.read_bytes()}, draft_mark(draft.parent)), (
        'An interrupted first save holds exactly its archive and the real sibling marker'
    )
    check_reopen(another, tmp_path, members(source / SCAN))
