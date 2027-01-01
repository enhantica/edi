# SPDX-License-Identifier: BSD-3-Clause
"""Saving a scan whose data files lie in the project itself (ADR-0069, ADR-0137).

Whatever happens during a save, no measured byte is lost, and a saved project never holds a
changed file without saying so.
"""

import os
import shutil
import subprocess
import sys
from collections import Counter
from contextlib import contextmanager, suppress
from pathlib import Path

import pytest

from tests.integration.app.online_load_host import ROOT, run_online_host
from tests.system.app.test_save_linked_scan import SOURCE, Saver, files_of, tree

pytestmark = pytest.mark.skipif(
    sys.platform != 'linux', reason='The steps of a save are seen through the C library on Linux'
)

FAULTS = ROOT / 'tests/fixtures/carried_scan_saves/save_faults.c'
DATA = 'experiments/d20_scan'
# The first part of each pattern is enough: no test here judges a calculation.
POINTS = 60


def build_project(root, count):
    """A project that holds `count` small scan files."""
    project = root / 'project'
    shutil.copytree(SOURCE, project)
    frames = project / DATA
    lines = (frames / 'all594791.dat').read_bytes().splitlines(keepends=True)
    shutil.rmtree(frames)
    frames.mkdir()
    for index in range(count):
        (frames / f'{index:04d}.dat').write_bytes(
            b''.join(lines[:4]) + b'! frame %04d\n' % index + b''.join(lines[5:POINTS])
        )
    return project


class Carried(Saver):
    def __init__(self, host, mailbox):
        super().__init__(host, mailbox)
        self.orders, self.list = mailbox / 'save-order', mailbox / 'save-steps'

    @contextmanager
    def disturbed(self, what, at, root, name, new=''):
        """One thing done to a save at its step number `at`; yields nothing, see `steps`."""
        self.list.write_text('')
        pending = self.mailbox / 'save-order.next'
        chosen = root / 'project' / DATA / name
        pending.write_text('\n'.join(map(str, [what, at, root, name, chosen, new, self.list])))
        pending.replace(self.orders)
        try:
            yield
        finally:
            self.orders.unlink()

    def steps(self):
        return [line.split('\t') for line in self.list.read_text().splitlines()]


@pytest.fixture(scope='module')
def faults(tmp_path_factory):
    library = tmp_path_factory.mktemp('save-faults') / 'save-faults.so'
    compiler = shutil.which('cc') or shutil.which('gcc')
    assert compiler, 'Disturbing a save needs a C compiler'
    built = subprocess.run(
        [compiler, '-shared', '-fPIC', str(FAULTS), '-o', str(library), '-ldl', '-lpthread'],
        capture_output=True,
        text=True,
        check=False,
        timeout=20,
    )
    assert built.returncode == 0, f'The save faults compile: {built.stderr}'
    return library


@contextmanager
def running(mailbox, faults):
    with pytest.MonkeyPatch.context() as patch:
        patch.setenv('LD_PRELOAD', str(faults), prepend=':')
        patch.setenv('EDI_TEST_SAVE_ORDER', str(mailbox / 'save-order'))
        with run_online_host(
            mailbox,
            session_type='LinkedScanSaveSession',
            failure_entries=False,
            load_groups_only=True,
        ) as host:
            yield Carried(host, mailbox)


@pytest.fixture(scope='module')
def saver(tmp_path_factory, faults):
    with running(tmp_path_factory.mktemp('saves'), faults) as host:
        yield host


NEWER = bytes.maketrans(b'123456789', b'234567891')
COUNT, CHOSEN = 3, '0001.dat'
# A save copies the files on a disk without hard links, and those with a name elsewhere.
ORDERS = {'two names': 'list', 'no hard links': 'nolinks', 'a third name': 'list'}
LATE = ('after its last reading', 'just before the swap')


def newer_bytes(frame, size):
    """Other bytes for a file: as many, or one line more."""
    newer = frame.translate(NEWER)
    return newer if size == 'same size' else newer + newer.splitlines(keepends=True)[-1]


def frames_of(project):
    return tree(project / DATA)


def news(outcome):
    """What the app says since the save began."""
    told = [line for line in outcome['messages'] if line not in outcome['opened']]
    return '\n'.join([outcome['error'], *told])


def named_outside(project):
    """Give every scan file of the project a third name while it is saved."""
    outside = project.parent / 'outside'
    outside.mkdir()
    for name in frames_of(project):
        os.link(project / DATA / name, outside / name)


def moments_of(saver, root, route):
    """The numbers of the steps that the cases below act at, from one undisturbed save."""
    project = build_project(root, COUNT)
    if route == 'a third name':
        named_outside(project)
    saver.open(project, COUNT)
    with saver.disturbed(ORDERS[route], 0, root, CHOSEN):
        outcome = saver.run('save')
    assert not outcome['error'], f'An undisturbed save ends well: {outcome}'
    steps = list(enumerate(saver.steps(), 1))
    reads = [at for at, step in steps if step[0] == 'read']
    staged = [
        at
        for at, (kind, source, target, _) in steps
        if (kind == 'link' and target.endswith(CHOSEN))
        or (kind == 'create' and source.endswith(CHOSEN))
    ]
    [aside] = [at for at, step in steps if step[0] == 'rename' and step[1] == str(project)]
    [swapped] = [at for at, step in steps if step[0] == 'rename' and step[2] == str(project)]
    assert reads[0] < staged[0] < reads[-1] < aside < swapped, (
        'A save notes the files, fills its stage, reads the file there and then swaps the folders'
    )
    return {
        'before the save reads it': 1,
        'once it is in the stage': staged[0] + 1,
        'at its last reading': reads[-1],
        'after its last reading': reads[-1] + 1,
        'just before the swap': aside,
        'in the swap': swapped,
    }


@pytest.fixture(scope='module')
def moments(saver, tmp_path_factory):
    return {route: moments_of(saver, tmp_path_factory.mktemp('listed'), route) for route in ORDERS}


def check_changed_file_is_kept(saver, project, order, step, moment, size):
    """A save during which another program changes a file; `order` says how."""
    saver.open(project, COUNT)
    before = tree(project)
    new = newer_bytes(before[f'{DATA}/{CHOSEN}'], size)
    root = project.parent
    source = root / 'newer.bin'
    source.write_bytes(new)
    with saver.disturbed(order, step, root, CHOSEN, source):
        outcome = saver.run('save')
        assert ['done'] in saver.steps(), 'The file was changed at the chosen moment'
    after = tree(project)
    assert after[f'{DATA}/{CHOSEN}'] == new, (
        f'What the other program wrote is gone; the app says: {news(outcome)!r}'
    )
    others = {name: data for name, data in before.items() if name.startswith(DATA)}
    others[f'{DATA}/{CHOSEN}'] = new
    assert {name: after.get(name) for name in others} == others, 'Every other file is unchanged'
    if outcome['error']:
        assert CHOSEN in outcome['error'], 'The refusal names the file that changed'
        assert after == before | others, 'A refused save leaves the project as it was'
        assert outcome['modified'], 'The change that was to be saved is still unsaved'
        return
    if moment == 'before the save reads it':
        return
    # Written into the file itself after the last reading: as if written just after the save.
    if not (moment in LATE and 'write' in order and size == 'same size'):
        assert CHOSEN in news(outcome), 'The app names a file that changed while it was saved'


@pytest.mark.parametrize('size', ['same size', 'other size'])
@pytest.mark.parametrize('way', ['write', 'replace'])
@pytest.mark.parametrize(
    'moment',
    [
        'before the save reads it',
        'once it is in the stage',
        'at its last reading',
        'after its last reading',
        'just before the swap',
    ],
)
def test_a_file_another_program_changes_during_a_save_is_not_lost(
    saver, moments, tmp_path, moment, way, size
):
    project = build_project(tmp_path, COUNT)
    check_changed_file_is_kept(saver, project, way, moments['two names'][moment], moment, size)


@pytest.mark.parametrize(
    ('moment', 'size'),
    [
        ('once it is in the stage', 'same size'),
        ('at its last reading', 'same size'),
        ('after its last reading', 'same size'),
        ('just before the swap', 'same size'),
        ('after its last reading', 'other size'),
    ],
)
@pytest.mark.parametrize('way', ['write', 'replace'])
@pytest.mark.parametrize('route', ['no hard links', 'a third name'])
def test_a_file_changed_during_a_save_that_copies_it_is_not_lost(
    saver, moments, tmp_path, route, way, moment, size
):
    project = build_project(tmp_path, COUNT)
    if route == 'a third name':
        named_outside(project)
    order = f'{way} nolinks' if route == 'no hard links' else way
    check_changed_file_is_kept(saver, project, order, moments[route][moment], moment, size)


@pytest.mark.parametrize(
    'moment',
    [
        'once it is in the stage',
        'at its last reading',
        'after its last reading',
        'just before the swap',
    ],
)
def test_a_file_added_during_a_save_is_not_lost(saver, moments, tmp_path, moment):
    project = build_project(tmp_path, COUNT)
    saver.open(project, COUNT)
    before = frames_of(project)
    added = tmp_path / '0003.dat'
    added.write_bytes(newer_bytes(before[CHOSEN], 'same size'))
    with saver.disturbed('add', moments['two names'][moment], tmp_path, CHOSEN, added):
        outcome = saver.run('save')
        assert ['done'] in saver.steps(), 'The file was added at the chosen moment'
    assert frames_of(project) == before | {added.name: added.read_bytes()}, (
        f'The new file and the old ones are in the project; the app says: {news(outcome)!r}'
    )
    if outcome['error']:
        assert added.name in outcome['error'], 'The refusal names the file that came'


@pytest.mark.parametrize(
    'moment', ['after its last reading', 'just before the swap', 'in the swap']
)
def test_a_save_that_fails_late_leaves_the_old_project(saver, moments, tmp_path, moment):
    project = build_project(tmp_path, COUNT)
    saver.open(project, COUNT)
    before = tree(tmp_path)
    with saver.disturbed('fail', moments['two names'][moment], tmp_path, CHOSEN):
        outcome = saver.run('save')
    assert outcome['error'] and outcome['modified'], 'The app says that the save failed'
    assert tree(tmp_path) == before, 'The old project is whole, and nothing is left beside it'
    saver.open(project, COUNT)


@pytest.fixture
def ending(tmp_path, faults):
    """A program of its own, for a test that ends it."""
    with suppress(pytest.fail.Exception), running(tmp_path / 'other', faults) as host:
        yield host


@pytest.mark.parametrize(
    'moment', ['once it is in the stage', 'just before the swap', 'in the swap']
)
def test_a_program_that_ends_during_a_save_leaves_the_old_project(
    saver, ending, moments, tmp_path, moment
):
    root = tmp_path / 'held'
    root.mkdir()
    project = build_project(root, COUNT)
    before = tree(project)
    ending.open(project, COUNT)
    with (
        ending.disturbed('stop', moments['two names'][moment], root, CHOSEN),
        pytest.raises(pytest.fail.Exception),
    ):
        ending.run('save')
    assert ending.host.process.wait(timeout=5) == 86, 'The program ended at the chosen step'
    saver.open(project, COUNT)
    assert tree(project) == before, 'The old project is whole and opens'


@pytest.mark.parametrize('place', ['outside', 'set aside'])
def test_a_file_with_another_name_is_the_projects_own_after_a_save(saver, tmp_path, place):
    project = build_project(tmp_path, COUNT)
    names = tmp_path / 'outside'
    if place == 'set aside':
        names = project / 'analysis/.edi-set-aside/kept by the user'
    names.mkdir(parents=True)
    for name in frames_of(project):
        os.link(project / DATA / name, names / name)
    saver.open(project, COUNT)
    before = frames_of(project)
    outcome = saver.run('save')
    assert not outcome['error'], f'The save ends well: {outcome}'
    assert frames_of(project) == before, 'The save changes no measured byte'
    assert tree(names) == before, 'The files under the other names stay as they were'
    for name in before:
        with (names / name).open('r+b') as file:
            file.write(b'written later')
    assert frames_of(project) == before, 'A write to the other name does not reach the project'


@pytest.mark.parametrize('action', ['folder', 'zip', 'copy'])
def test_repeated_saves_keep_the_files_and_a_copy_has_its_own(saver, tmp_path, action):
    project = build_project(tmp_path, COUNT)
    saved = tmp_path / ('saved.zip' if action == 'zip' else 'saved')
    before = frames_of(project)
    saver.open(project, COUNT, saved)
    for step in ('save', 'save', 'undo', 'save'):
        outcome = saver.run(step)
        assert not outcome['error'], f'{step} ends well: {outcome}'
        assert frames_of(project) == before, f'{step} keeps every file as it was'
    outcome = saver.run('copy' if action == 'copy' else 'link')
    assert not outcome['error'], f'The save at the other place ends well: {outcome}'

    def held():
        return {
            name.rsplit('/', 1)[-1]: data
            for name, data in files_of(saved).items()
            if name.endswith('.dat')
        }

    assert held() == before, 'The project at the other place has every file'
    for name in before:
        with (project / DATA / name).open('r+b') as file:
            file.write(b'written later')
    assert held() == before, 'A write to the first project does not reach the other one'


def test_a_folder_that_takes_no_hard_links_saves_the_same_files(saver, tmp_path):
    # Stands for such a disk: every link is refused as FAT refuses it.
    project = build_project(tmp_path, COUNT)
    saver.open(project, COUNT)
    before = frames_of(project)
    with saver.disturbed('nolinks', 0, tmp_path, CHOSEN):
        outcome = saver.run('save')
        assert [step for step in saver.steps() if step[0] == 'link'], 'The save tried a link'
    assert not outcome['error'], f'The save ends well: {outcome}'
    assert frames_of(project) == before, 'The save changes no measured byte'


def test_a_save_reads_each_of_many_files_twice(saver, tmp_path):
    count = 2000
    project = build_project(tmp_path, count)
    saver.open(project, count)
    before = frames_of(project)
    with saver.disturbed('list', 0, tmp_path, '*'):
        outcome = saver.run('save')
        steps = saver.steps()
    assert not outcome['error'], f'The save ends well: {outcome}'
    assert frames_of(project) == before, 'The save changes no measured byte'
    reads = Counter(Path(step[1]).name for step in steps if step[0] == 'read')
    reads = {name: reads[name] for name in before}
    # Once to note it when the save begins, once in the stage (ADR-0069).
    assert set(reads.values()) == {2}, f'Readings of a file: {Counter(reads.values())}'
