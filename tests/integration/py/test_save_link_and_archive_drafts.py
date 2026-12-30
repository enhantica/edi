"""A save follows its project's folder link and removes only its stopped archive draft."""

import os
import select
import signal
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

    user = tmp_path / f'publish-{stopped.pid}-0-0'
    user.mkdir()
    (user / 'personal.bin').write_bytes(b'the user owns these bytes\0')
    unmarked = tmp_path / f'publish-{stopped.pid}-0-1'
    unmarked.mkdir()
    (unmarked / 'archive').write_bytes(draft.read_bytes())
    protected = {user: members(user), unmarked: members(unmarked)}

    second_target = tmp_path / f'second.{kind}'
    with archive_draft(source, second_target, tmp_path, archive_pause) as (living, live_draft):
        protected[live_draft.parent] = members(live_draft.parent)
        project = edi.Project.load(target)
        project.metadata.title = AFTER
        project.save()
        assert living.poll() is None, 'The other archive publisher is still alive during cleanup'
        assert not second_target.exists(), 'The live writer had not reached publication'
        for directory, before in protected.items():
            assert members(directory) == before, f'Cleanup leaves {directory.name} byte for byte'
        stopped_draft_removed = not draft.parent.exists()
        check_reopen(target, tmp_path, measured)
        assert stopped_draft_removed, (
            'The next save removes the stopped Edi draft beside this archive'
        )
