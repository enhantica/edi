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
VISITED = 4  # enough files for a test that opens each of them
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


@pytest.fixture(scope='module')
def saver(tmp_path_factory, faults):
    mailbox = tmp_path_factory.mktemp('saves')
    with pytest.MonkeyPatch.context() as patch:
        patch.setenv('LD_PRELOAD', str(faults), prepend=':')
        patch.setenv('EDI_TEST_COPY_ORDER', str(mailbox / 'order'))
        with run_online_host(
            mailbox,
            session_type='LinkedScanSaveSession',
            failure_entries=False,
            load_groups_only=True,
        ) as host:
            yield Saver(host, mailbox)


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
    # At its new place the project's shown dataset is read again, once, for its extracted values.
    allowed = [] if action == 'save' else ['0000.dat']
    assert opened in ([], allowed), (
        f'A save that keeps the data linked opened {len(set(opened))} of {count} data files, '
        f'{len(opened)} times: {sorted(set(opened))[:3]}'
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


def test_stop_while_copying_leaves_the_old_project_and_no_half_folder(saver, tmp_path):
    count = COUNTS[0]
    project, frames = build_project(tmp_path, count)
    destination = tmp_path / 'saved'
    saver.open(project, count, destination)
    before = tree(tmp_path)
    with saver.order('slow', 200, frames / '0005.dat', frames):
        outcome = saver.run('interrupt')
    assert tree(tmp_path) == before, 'Stop leaves the old project whole and no part of the new one'
    assert outcome['modified'], 'The change that was to be saved is still unsaved'
    assert Path(outcome['place']) == project, 'The open project stays at its old place'


def test_an_edit_and_a_second_save_during_a_copying_save_change_nothing(saver, tmp_path):
    count = COUNTS[0]
    project, frames = build_project(tmp_path, count)
    destination = tmp_path / 'saved'
    saver.open(project, count, destination)
    before = tree(project)
    with saver.order('slow', 200, frames / '0005.dat', frames):
        outcome = saver.run('meanwhile')
    assert outcome['tried'] == {'title': outcome['title'], 'saved': False}, (
        'An edit and a second Save are refused while a save copies the files'
    )
    assert Path(outcome['place']) == destination, 'The first save ends at its own place'
    assert outcome['title'] == f'Saved as copy {count}', 'The title is the one the save began with'
    assert outcome['title'].encode() in (destination / 'project.edi').read_bytes(), (
        'The saved project holds the title the save began with'
    )
    assert tree(project) == before, 'The old project stays as it was'
    assert {path.name for path in tmp_path.iterdir()} == {'frames', 'project', 'saved'}, (
        'The refused save leaves nothing behind'
    )


def put_results(analysis):
    for name, text in RESULTS.items():
        (analysis / name).write_bytes(text.format(folder='../frames').encode())


def put_aside(analysis, name, files):
    folder = analysis / '.edi-set-aside' / name
    folder.mkdir(parents=True)
    for file, data in files.items():
        (folder / file).write_bytes(data)
    return folder


# The program's own names: a run's earlier results, and the run record a single fit replaced.
OWN_RESULTS = ('results-1764547200000-1', 'results-1764547260000-2')
OWN_RUN = 'run-1764547320000-3'
NOT_OURS = 'my results before the repair'
RUN = b'{"version": 1}\n'


def put_leftovers(analysis):
    """Folders earlier versions left behind: each repeats a file the project still holds."""
    put_results(analysis)
    (analysis / 'scan-run.json').write_bytes(RUN)
    held = {'results.csv': (analysis / 'results.csv').read_bytes()}
    for name in OWN_RESULTS:
        put_aside(analysis, name, held)
    put_aside(analysis, OWN_RUN, {'scan-run.json': RUN})


def files_of(saved):
    """What a saved project holds, by the names inside it."""
    if saved.suffix != '.zip':
        return {name: data for name, data in tree(saved).items() if isinstance(data, bytes)}
    with zipfile.ZipFile(saved) as archive:
        return {name: archive.read(name) for name in archive.namelist() if name[-1] != '/'}


@pytest.mark.parametrize('action', ['folder', 'zip', 'copy'])
def test_save_as_leaves_old_set_aside_folders_behind(saver, tmp_path, action):
    count = COUNTS[0]
    project, _frames = build_project(tmp_path, count)
    put_leftovers(project / 'analysis')
    put_aside(project / 'analysis', NOT_OURS, {'results.csv': b"somebody's own results\n"})
    destination = tmp_path / ('saved.zip' if action == 'zip' else 'saved')
    saver.open(project, count, destination)
    outcome = saver.run('copy' if action == 'copy' else 'link')
    assert not outcome['error'], f'The save ends without an error: {outcome}'
    names = list(files_of(destination))
    assert 'analysis/results.csv' in names, 'The results of the scan go with the project'
    assert not [name for name in names if '.edi-set-aside' in name], (
        'Folders an earlier version left behind stay out of the new project'
    )


def check_kept_beside_the_results(saver, tmp_path, action, folders):
    """ADR-0017 section 19: whose results a project holds is not known, so both stay, and the app
    says where the earlier ones are. Opening the project names their folder kept-... for
    results-..., so that no later opening puts them back.
    """
    project = tmp_path / 'project'
    analysis = project / 'analysis'
    results = {name: (analysis / name).read_bytes() for name in RESULTS}
    place = analysis / '.edi-set-aside'
    earlier = {'kept-' + folder.name.removeprefix('results-'): tree(folder) for folder in folders}
    destination = tmp_path / ('saved.zip' if action == 'zip' else 'saved')
    saver.open(project, COUNTS[0], destination)
    outcome = saver.run(action if action in {'save', 'copy'} else 'link')
    assert not outcome['error'], f'The save ends without an error: {outcome}'
    assert {name: (analysis / name).read_bytes() for name in RESULTS} == results, (
        'The results of the project stay as they were'
    )

    def set_aside():
        found = [path for path in place.iterdir() if path.name != OWN_RUN]
        return {path.name: tree(path) for path in found}

    assert set_aside() == earlier, (
        'The earlier results stay whole, each in its own renamed folder and in no other'
    )
    for folder in map(place.joinpath, earlier):
        opened = [text for text in outcome['opened'] if str(folder) in text]
        assert len(opened) == 1, f'The opened project says once where they are: {outcome}'
        after = [text for text in outcome['messages'] if str(folder) in text]
        assert len(after) <= 1, f'The save does not say it a second time: {outcome}'
    if action != 'save':
        held = files_of(destination)
        assert 'analysis/results.csv' in held, 'The results of the scan go with the project'
        assert not [name for name in held if '.edi-set-aside' in name], (
            'The earlier results are not carried along to the new project'
        )
        return
    saver.open(project, COUNTS[0])
    outcome = saver.run('save')
    assert set_aside() == earlier, 'Opening the project again leaves the earlier results there'
    for folder in map(place.joinpath, earlier):
        assert len([text for text in outcome['opened'] if str(folder) in text]) == 1, (
            f'The project opened again still says where the earlier results are: {outcome}'
        )


@pytest.mark.parametrize('action', ['save', 'folder', 'zip', 'copy'])
def test_set_aside_results_that_repeat_the_projects_stay_beside_them(saver, tmp_path, action):
    project, _frames = build_project(tmp_path, COUNTS[0])
    analysis = project / 'analysis'
    put_leftovers(analysis)
    folders = [analysis / '.edi-set-aside' / name for name in OWN_RESULTS]
    check_kept_beside_the_results(saver, tmp_path, action, folders)


def test_a_save_leaves_the_run_record_of_an_undo_and_a_foreign_folder(saver, tmp_path):
    """Another window may still need a run record for its Undo."""
    count = COUNTS[0]
    project, _frames = build_project(tmp_path, count)
    analysis = project / 'analysis'
    put_results(analysis)
    put_aside(analysis, OWN_RUN, {'scan-run.json': RUN})
    put_aside(analysis, NOT_OURS, {'results.csv': b"somebody's own results\n"})
    place = analysis / '.edi-set-aside'
    before = tree(place)
    saver.open(project, count)
    outcome = saver.run('save')
    assert not outcome['error'], f'The save ends without an error: {outcome}'
    assert tree(place) == before, (
        'The run record and the folder with a name nobody owns stay with all they hold'
    )


@pytest.mark.parametrize('rows', ['as many', 'fewer', 'none'])
@pytest.mark.parametrize('kind', ['taken', 'replaced'])
def test_results_of_earlier_versions_go_only_when_the_project_has_as_many(
    saver, tmp_path, kind, rows
):
    """Versions 26.17 to 26.20 left these folders; one may hold the only copy of a result."""
    count = COUNTS[0]
    project, _frames = build_project(tmp_path, count)
    analysis = project / 'analysis'
    put_results(analysis)
    full = (analysis / 'results.csv').read_bytes()
    header, first, *_rest = full.splitlines(keepends=True)
    if rows == 'fewer':
        (analysis / 'results.csv').write_bytes(header + first)
    elif rows == 'none':
        for name in RESULTS:
            (analysis / name).unlink()
    folder = put_aside(analysis, f'{kind}-1763000000000-1', {'results.csv': full})
    own = {name: data for name, data in files_of(analysis).items() if name in RESULTS}
    saver.open(project, count)
    outcome = saver.run('save')
    assert not outcome['error'], f'The save ends without an error: {outcome}'
    if rows == 'as many':
        assert not folder.exists(), 'Results the project holds as many rows of are cleared'
    else:
        assert tree(folder) == {'results.csv': full}, (
            'Results the project does not hold in full stay where an earlier version put them'
        )
    held = {name: data for name, data in files_of(analysis).items() if name in RESULTS}
    assert held == own, "The project's own results stay as they were"


@pytest.mark.parametrize('action', ['save', 'folder', 'zip', 'copy'])
def test_a_result_held_only_in_a_set_aside_folder_is_in_the_saved_project(saver, tmp_path, action):
    """A stopped program leaves the only copy of the results in its own folder."""
    count = COUNTS[0]
    project, _frames = build_project(tmp_path, count)
    analysis = project / 'analysis'
    put_results(analysis)
    only = {name: (analysis / name).read_bytes() for name in RESULTS}
    for name in only:
        (analysis / name).unlink()
    put_aside(analysis, OWN_RESULTS[0], only)
    destination = tmp_path / ('saved.zip' if action == 'zip' else 'saved')
    saver.open(project, count, destination)
    outcome = saver.run(action if action in {'save', 'copy'} else 'link')
    assert not outcome['error'], f'The save ends without an error: {outcome}'
    for saved in {project, project if action == 'save' else destination}:
        held = files_of(saved)
        # Copied data are named where the copies are, in the rows too (ADR-0069 point 5).
        folder = data_folder(held) if saved == destination else '../frames'
        expected = {
            f'analysis/{name}': text.format(folder=folder).encode()
            for name, text in RESULTS.items()
        }
        assert {name: held.get(name) for name in expected} == expected, (
            f'The only copy of the results is back in its place in {saved.name}'
        )


@pytest.mark.parametrize('action', ['save', 'folder', 'zip', 'copy'])
def test_other_set_aside_results_stay_beside_the_projects(saver, tmp_path, action):
    project, _frames = build_project(tmp_path, COUNTS[0])
    analysis = project / 'analysis'
    put_results(analysis)
    other = b'file_path,fit_result.reduced_chi_square\n../frames/0007.dat,1.125\n'
    folder = put_aside(analysis, OWN_RESULTS[0], {'results.csv': other})
    check_kept_beside_the_results(saver, tmp_path, action, [folder])


def test_removed_results_stay_removed_after_save_as_and_undo(saver, tmp_path):
    """Reset fits has no Undo (ADR-0026, ADR-0034): Undo takes back the change before the save."""
    count = COUNTS[0]
    project, _frames = build_project(tmp_path, count)
    put_results(project / 'analysis')
    destination = tmp_path / 'saved'
    saver.open(project, count, destination)
    outcome = saver.run('reset')
    assert not outcome['error'], f'Undo after the save ends without an error: {outcome}'
    assert not outcome['title'].startswith('Saved as'), 'Undo takes the new title back'
    assert Path(outcome['place']) == destination, 'Undo leaves the project at its new place'
    assert not outcome['fitted'], 'The removed results are not shown again'
    for saved in (project, destination):
        names = [name for name in files_of(saved) if Path(name).name in RESULTS]
        assert not names, f'No removed result is left in {saved.name} to come back later'


def data_folder(files):
    """The data folder a saved project names, as its text says it."""
    lines = files['analysis/analysis.edi'].decode().splitlines()
    [folder] = [line.split(None, 1)[1] for line in lines if line.startswith(DATA_DIR)]
    return folder.strip('"')


DATA_DIR = '_sequential_fit.data_dir '


@pytest.mark.parametrize('action', ['folder', 'zip'])
def test_save_as_at_another_depth_names_the_same_data(saver, tmp_path, action):
    count = VISITED
    project, frames = build_project(tmp_path, count)
    put_results(project / 'analysis')
    destination = tmp_path / 'one/two' / ('saved.zip' if action == 'zip' else 'saved')
    destination.parent.mkdir(parents=True)
    saver.open(project, count, destination)
    outcome = saver.run('link')
    assert not outcome['error'], f'The save ends without an error: {outcome}'
    held = files_of(destination)
    # From one/two/saved the folder beside the first project is three steps up; a .zip counts as
    # a folder at its own path (ADR-0069 point 3).
    assert data_folder(held) == '../../../frames', 'The saved project names the data from there'
    for name, text in RESULTS.items():
        assert held[f'analysis/{name}'] == text.format(folder='../../../frames').encode(), (
            f'The rows of {name} name the data from there and keep every other byte'
        )
    if action == 'folder':
        saver.open(destination, count)
        outcome = saver.run('visit')
        assert not outcome['error'], f'Every dataset opens from the new place: {outcome}'
        assert outcome['fitted'], 'The results at the new place belong to the scan'
    assert len(list(frames.iterdir())) == count, 'The data stay where they are'


def test_a_copying_save_reads_its_copies(saver, tmp_path):
    count = VISITED
    project, frames = build_project(tmp_path, count)
    put_results(project / 'analysis')
    destination = tmp_path / 'one/two/saved'
    destination.parent.mkdir(parents=True)
    saver.open(project, count, destination)
    outcome = saver.run('copy')
    assert not outcome['error'], f'The save ends without an error: {outcome}'
    frames.rename(tmp_path / 'away')
    project.rename(tmp_path / 'earlier')
    held = files_of(destination)
    folder = data_folder(held)
    inside = (destination / folder).resolve()
    assert inside.is_relative_to(destination), 'The saved project names a folder of its own'
    for name, text in RESULTS.items():
        assert held[f'analysis/{name}'] == text.format(folder=folder).encode(), (
            f'The rows of {name} name the copies and keep every other byte'
        )
    saver.open(destination, count)
    outcome = saver.run('visit')
    assert not outcome['error'], f'Every dataset opens without the originals: {outcome}'
    assert outcome['fitted'], 'The results belong to the copied data'


@pytest.mark.parametrize('reading', [1, 2])
def test_a_copy_without_one_of_its_files_leaves_nothing_behind(saver, tmp_path, reading):
    """A data file is taken away while an earlier one is copied."""
    count = COUNTS[0]
    project, frames = build_project(tmp_path, count)
    original = tree(frames)
    gone = frames / '0008.dat'
    saver.open(project, count, tmp_path / 'saved')
    before = tree(tmp_path)
    with saver.order('remove', reading, frames / '0002.dat', gone) as receipt:
        outcome = saver.run('copy')
        removed = receipt.exists()
    # A save may need one reading only; then there is no second one to act on.
    assert removed or reading > 1, 'The file is taken away during the first reading'
    if outcome['error']:
        assert gone.name in outcome['error'], 'The refusal names the file that is gone'
        del before['frames/0008.dat']
        assert tree(tmp_path) == before, (
            'A refused save leaves the project as it was and no part of the new one'
        )
        assert outcome['modified'], 'The change that was to be saved is still unsaved'
        return
    copied = {path.name: path.read_bytes() for path in (tmp_path / 'saved').rglob('*.dat')}
    assert copied == original, 'A save that ends well holds every file whole'


@pytest.mark.parametrize('action', ['save', 'link', 'copy'])
@pytest.mark.parametrize('linked', ['inside', 'place'])
def test_a_link_among_set_aside_folders_is_never_followed(saver, tmp_path, action, linked):
    count = COUNTS[0]
    project, _frames = build_project(tmp_path, count)
    analysis = project / 'analysis'
    put_results(analysis)
    other = tmp_path / 'other'
    target = put_aside(other, OWN_RESULTS[0], {'results.csv': b"somebody's own results\n"})
    theirs = target.parent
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
