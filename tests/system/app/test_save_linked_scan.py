# SPDX-License-Identifier: BSD-3-Clause
"""Saving a scan whose data files lie outside the project (ADR-0069, ADR-0137, ADR-0152)."""

import ctypes
import json
import os
import shutil
import struct
import subprocess
import sys
import zipfile
from contextlib import contextmanager
from pathlib import Path

import pytest

from tests.integration.app.online_load_host import ROOT, run_online_host

pytestmark = pytest.mark.skipif(
    sys.platform != 'linux', reason='The kernel reports the opens of a folder here on Linux'
)

SOURCE = ROOT / 'tests/fixtures/scan_template/project'
FAULTS = ROOT / 'tests/fixtures/linked_scan_saves/copy_faults.c'
COUNTS = (10, 400)
# The first part of each pattern is enough: no test here judges a calculation.
POINTS = 400
RESULTS = {
    # Digits, an empty cell and an unfinished last line: no rewritten file would repeat them.
    'results.csv': (
        'file_path,fit_result.reduced_chi_square,fit_result.success,fit_result.iterations,'
        'cosio.cell.length_a,cosio.cell.length_a.uncertainty\n'
        '{folder}/0000.dat,2.50,True,3,10.310000,0.000120\n'
        '{folder}/0001.dat,2.750,True,4,10.3120,'
    ),
    'results_experiments.csv': 'point,experiment,rwp\n0000,d20,0.05290\n0001,d20,0.0611',
}


def build_project(root, count):
    """A project that links `count` small scan files from a folder beside it."""
    project = root / 'project'
    shutil.copytree(SOURCE, project)
    measured = project / 'experiments/d20_scan'
    lines = (measured / 'all594791.dat').read_bytes().splitlines(keepends=True)
    shutil.rmtree(measured)
    frames = root / 'frames'
    frames.mkdir()
    for index in range(count):
        # Every file has bytes of its own, so a copy under another's name is seen.
        (frames / f'{index:04d}.dat').write_bytes(
            b''.join(lines[:4]) + b'! frame %04d\n' % index + b''.join(lines[5:POINTS])
        )
    analysis = project / 'analysis/analysis.edi'
    text = analysis.read_text(encoding='utf-8')
    linked = text.replace(
        '_sequential_fit.data_dir experiments/d20_scan', '_sequential_fit.data_dir ../frames'
    )
    assert linked != text, 'The scan fixture names its data folder as expected'
    analysis.write_text(linked, encoding='utf-8')
    return project, frames


def tree(folder):
    """Every entry below `folder`: a file's bytes, a link's target, a folder's mark."""
    held = {}
    for base, folders, files in os.walk(folder):
        for name in folders + files:
            path = Path(base, name)
            key = path.relative_to(folder).as_posix()
            if path.is_symlink():
                held[key] = ('link', str(path.readlink()))
            else:
                held[key] = 'folder' if path.is_dir() else path.read_bytes()
    return held


class Opens:
    """The kernel's own record of the files opened in one folder, by any program and any call."""

    OPEN, FOLDER, OVERFLOW = 0x20, 0x40000000, 0x4000

    def __init__(self, folder):
        self.library = ctypes.CDLL(None, use_errno=True)
        self.queue = self.library.inotify_init1(os.O_NONBLOCK | os.O_CLOEXEC)
        assert self.queue >= 0, 'The kernel watches a folder for this test'
        watch = self.library.inotify_add_watch(self.queue, os.fsencode(folder), self.OPEN)
        assert watch >= 0, 'The linked folder is watched'

    def take(self):
        """The names opened since the last call."""
        names = []
        while True:
            try:
                events = os.read(self.queue, 1 << 20)
            except BlockingIOError:
                return names
            while events:
                _, mask, _, size = struct.unpack_from('iIII', events)
                assert not mask & self.OVERFLOW, 'No open is lost'
                if size and not mask & self.FOLDER:
                    names.append(os.fsdecode(events[16 : 16 + size].rstrip(b'\0')))
                events = events[16 + size :]


@contextmanager
def watched(folder):
    opens = Opens(folder)
    try:
        yield opens
    finally:
        os.close(opens.queue)


class Saver:
    def __init__(self, host, mailbox):
        self.host = host
        self.mailbox = mailbox

    def open(self, project, count, destination=None):
        destination = destination or project.with_name('unused')
        (self.mailbox / 'save.json').write_text(
            json.dumps({
                'project': project.as_uri(),
                'files': count,
                'destination': destination.as_uri(),
                'zip': destination.suffix == '.zip',
            })
        )
        self.host.check('open')

    def run(self, action):
        outcome = self.mailbox / 'outcome.json'
        outcome.unlink(missing_ok=True)
        self.host.check(action)
        return json.loads(outcome.read_text())

    @contextmanager
    def order(self, mode, reading, chosen, other):
        """Act on `chosen` at its given reading; yields where the act is recorded."""
        order, receipt = self.mailbox / 'order', self.mailbox / 'receipt'
        receipt.unlink(missing_ok=True)
        pending = self.mailbox / 'order.next'
        pending.write_text('\n'.join([mode, str(reading), str(chosen), str(other), str(receipt)]))
        pending.replace(order)
        try:
            yield receipt
        finally:
            order.unlink()


@pytest.fixture(scope='module')
def faults(tmp_path_factory):
    library = tmp_path_factory.mktemp('copy-faults') / 'copy-faults.so'
    compiler = shutil.which('cc') or shutil.which('gcc')
    assert compiler, 'Acting on a file while it is copied needs a C compiler'
    built = subprocess.run(
        [compiler, '-shared', '-fPIC', str(FAULTS), '-o', str(library), '-ldl', '-lpthread'],
        capture_output=True,
        text=True,
        check=False,
        timeout=20,
    )
    assert built.returncode == 0, f'The copy faults compile: {built.stderr}'
    return library


@contextmanager
def running(mailbox, faults, *, whole_window):
    with pytest.MonkeyPatch.context() as patch:
        patch.setenv('LD_PRELOAD', str(faults), prepend=':')
        patch.setenv('EDI_TEST_COPY_ORDER', str(mailbox / 'order'))
        with run_online_host(
            mailbox,
            session_type='LinkedScanSaveSession',
            failure_entries=False,
            load_groups_only=not whole_window,
        ) as host:
            yield Saver(host, mailbox)


@pytest.fixture(scope='module')
def saver(tmp_path_factory, faults):
    with running(tmp_path_factory.mktemp('saves'), faults, whole_window=False) as app:
        yield app


@pytest.fixture
def window(tmp_path_factory, faults):
    """The whole window, as what a save shows while it copies stands there."""
    with running(tmp_path_factory.mktemp('window'), faults, whole_window=True) as app:
        yield app


@pytest.mark.parametrize('count', COUNTS)
@pytest.mark.parametrize('action', ['save', 'folder', 'zip'])
def test_a_save_that_keeps_the_data_linked_opens_no_data_file(saver, tmp_path, action, count):
    project, frames = build_project(tmp_path, count)
    destination = tmp_path / ('elsewhere/saved.zip' if action == 'zip' else 'elsewhere/saved')
    destination.parent.mkdir()
    with watched(frames) as opens:
        saver.open(project, count, destination)
        assert opens.take(), 'Opening the project reads its shown file, so the watch sees opens'
        outcome = saver.run('save' if action == 'save' else 'link')
        opened = opens.take()
    assert not outcome['error'] and not outcome['modified'], (
        f'The save ends without an error: {outcome}'
    )
    if action == 'zip':
        with zipfile.ZipFile(destination) as archive:
            names = archive.namelist()
    else:
        names = list(tree(project if action == 'save' else destination))
    assert 'project.edi' in names, 'The project is at the place it was saved to'
    assert not [name for name in names if name.endswith('.dat')], 'The data stay where they are'
    assert not opened, (
        f'A save that keeps the data linked opened {len(set(opened))} of {count} data files'
    )


def test_a_copying_save_copies_every_file_byte_for_byte(saver, tmp_path):
    count = COUNTS[0]
    project, frames = build_project(tmp_path, count)
    destination = tmp_path / 'saved'
    original = tree(frames)
    saver.open(project, count, destination)
    outcome = saver.run('copy')
    assert not outcome['error'], f'The save ends without an error: {outcome}'
    copied = {path.name: path.read_bytes() for path in destination.rglob('*.dat')}
    assert copied == original, 'Every copied file is byte for byte the original'
    assert tree(frames) == original, 'The originals stay as they were'


@pytest.mark.parametrize('reading', [1, 2])
def test_a_file_that_changes_while_it_is_copied_is_never_saved_mixed(saver, tmp_path, reading):
    count = COUNTS[0]
    project, frames = build_project(tmp_path, count)
    destination = tmp_path / 'saved'
    chosen = frames / '0005.dat'
    earlier = chosen.read_bytes()
    later = earlier.translate(bytes.maketrans(b'123456789', b'234567891'))
    assert len(later) == len(earlier) and later != earlier, 'The rewritten file has the same size'
    replacement = tmp_path / 'later.dat'
    replacement.write_bytes(later)
    saver.open(project, count, destination)
    before = tree(project)
    with saver.order('rewrite', reading, chosen, replacement) as receipt:
        outcome = saver.run('copy')
        rewritten = receipt.exists()
    # A save may need one reading only; then there is no second one to disturb.
    assert rewritten or reading > 1, 'The file changes half way through its first reading'
    assert chosen.read_bytes() == (later if rewritten else earlier), 'The rewrite was whole'
    if outcome['error']:
        assert chosen.name in outcome['error'], 'The refusal names the file that changed'
        assert not destination.exists(), 'A refused save leaves nothing at its destination'
        assert tree(project) == before, 'A refused save leaves the project as it was'
        return
    [copied] = destination.rglob(chosen.name)
    assert copied.read_bytes() in {earlier, later}, (
        'The saved file is one whole state of the original'
    )


def test_stop_while_copying_leaves_the_old_project_and_no_half_folder(window, tmp_path):
    count = COUNTS[0]
    project, frames = build_project(tmp_path, count)
    destination = tmp_path / 'saved'
    window.open(project, count, destination)
    before = tree(tmp_path)
    release = window.mailbox / 'release'
    release.unlink(missing_ok=True)
    with window.order('hold', 1, frames / '0005.dat', release):
        outcome = window.run('interrupt')
    assert tree(tmp_path) == before, 'Stop leaves the old project whole and no part of the new one'
    assert outcome['modified'], 'The change that was to be saved is still unsaved'
    assert Path(outcome['place']) == project, 'The open project stays at its old place'


def put_results(analysis):
    for name, text in RESULTS.items():
        (analysis / name).write_bytes(text.format(folder='../frames').encode())


def put_taken(analysis, stamp, files):
    folder = analysis / '.edi-set-aside' / f'taken-{stamp}'
    folder.mkdir(parents=True)
    for name, data in files.items():
        (folder / name).write_bytes(data)
    return folder


@pytest.mark.parametrize('action', ['folder', 'zip', 'copy'])
def test_save_as_leaves_old_set_aside_folders_behind(saver, tmp_path, action):
    count = COUNTS[0]
    project, _frames = build_project(tmp_path, count)
    analysis = project / 'analysis'
    put_results(analysis)
    for stamp in ('1764547200000', '1764547260000'):
        put_taken(analysis, stamp, {'results.csv': (analysis / 'results.csv').read_bytes()})
    destination = tmp_path / ('saved.zip' if action == 'zip' else 'saved')
    saver.open(project, count, destination)
    outcome = saver.run('copy' if action == 'copy' else 'link')
    assert not outcome['error'], f'The save ends without an error: {outcome}'
    if action == 'zip':
        with zipfile.ZipFile(destination) as archive:
            names = archive.namelist()
    else:
        names = list(tree(destination))
    assert 'analysis/results.csv' in names, 'The results of the scan go with the project'
    assert not [name for name in names if '.edi-set-aside' in name], (
        'Folders an earlier version left behind stay out of the new project'
    )


@pytest.mark.parametrize('action', ['save', 'link'])
@pytest.mark.parametrize('beside', ['no-results', 'newer-results'])
def test_a_result_held_only_in_a_set_aside_folder_is_never_removed(
    saver, tmp_path, action, beside
):
    count = COUNTS[0]
    project, _frames = build_project(tmp_path, count)
    analysis = project / 'analysis'
    if beside == 'newer-results':
        put_results(analysis)
    only = b'file_path,fit_result.reduced_chi_square\n../frames/0007.dat,1.125\n'
    folder = put_taken(
        analysis, '1764547200000', {'results.csv': only, 'scan-notes.csv': b'kept\n'}
    )
    saver.open(project, count, tmp_path / 'saved')
    outcome = saver.run(action)
    assert not outcome['error'], f'The save ends without an error: {outcome}'
    held = [data for data in tree(project).values() if isinstance(data, bytes)]
    assert only in held and b'kept\n' in held, (
        f'The only copy of a result stays in the project, in {folder.name} or back in its place'
    )


@pytest.mark.parametrize('action', ['save', 'link', 'copy'])
@pytest.mark.parametrize('linked', ['inside', 'place'])
def test_a_link_among_set_aside_folders_is_never_followed(saver, tmp_path, action, linked):
    count = COUNTS[0]
    project, _frames = build_project(tmp_path, count)
    analysis = project / 'analysis'
    put_results(analysis)
    other = tmp_path / 'other'
    put_taken(other, '1764547200000', {'results.csv': b"somebody's own results\n"})
    theirs = other / '.edi-set-aside'
    target = theirs / 'taken-1764547200000'
    place = analysis / '.edi-set-aside'
    if linked == 'place':
        place.symlink_to(theirs, target_is_directory=True)
    else:
        place.mkdir()
        (place / target.name).symlink_to(target, target_is_directory=True)
    before = tree(other)
    destination = tmp_path / 'saved'
    with watched(target) as opens:
        saver.open(project, count, destination)
        outcome = saver.run(action)
        opened = opens.take()
    assert not outcome['error'], f'The save ends without an error: {outcome}'
    assert tree(other) == before, 'What the link names stays exactly as it was'
    assert not opened, 'No file behind the link is read'
    if action != 'save':
        assert not [name for name in tree(destination) if '.edi-set-aside' in name], (
            'Neither the link nor what it names goes with the new project'
        )


@pytest.mark.parametrize('action', ['save', 'link'])
def test_a_save_keeps_the_results_files_byte_for_byte(saver, tmp_path, action):
    count = COUNTS[0]
    project, _frames = build_project(tmp_path, count)
    analysis = project / 'analysis'
    put_results(analysis)
    before = {name: (analysis / name).read_bytes() for name in RESULTS}
    destination = tmp_path / 'saved'
    saver.open(project, count, destination)
    outcome = saver.run(action)
    assert not outcome['error'], f'The save ends without an error: {outcome}'
    for saved in {project, destination if action == 'link' else project}:
        now = {name: (saved / 'analysis' / name).read_bytes() for name in RESULTS}
        assert now == before, f'The results files in {saved.name} keep every byte'
