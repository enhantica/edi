# SPDX-License-Identifier: BSD-3-Clause
"""The native save routes preserve separately authored destinations and links."""

import json
import os
import pathlib
import re
import shutil
import stat
import subprocess
import zipfile

import pytest

from tests.integration.app.test_e04_t1_projects import APP_TESTS, ROOT, runner

FORMATS = ('folder', 'zip', 'h5')
NOTES = 'These notebook notes belong to the user.\n'
DATA = b'15.125 231 7\n19.375 127 4\n'
OLD_TITLE = 'Independent destination project'
H5_PROJECT = ROOT / 'tests/fixtures/projects/pd-neut-cwl_lbco-hrpt_h5/project.h5'
H5_TITLE = 'La₀.₅Ba₀.₅CoO₃ [Pm-3m] · HRPT @ PSI'
NEW_TITLE = 'Only the saving project has this title'
TUTORIAL_FILES = {'folder': 'lbco_hrpt_copy', 'zip': 'lbco_simulation.zip', 'h5': 'lbco.h5'}
EXAMPLE = ROOT / 'tests/fixtures/projects/pd-neut-cwl_nio-d20_synthetic/project'
CASES = [
    (route, action, kind, collision)
    for route, action, kinds, collisions in [
        ('window', 'move', FORMATS, ('project', 'notes', 'link', 'new')),
        ('window', 'copy', FORMATS, ('project', 'notes', 'link', 'new')),
        ('guard', 'move', FORMATS, ('project', 'new')),
        ('untitled', 'move', FORMATS, ('project', 'new')),
        ('report', 'move', ('folder',), ('project', 'empty', 'new')),
        ('tutorial', 'move', FORMATS, ('project', 'new')),
        (
            'window',
            'move',
            ('folder',),
            ('empty', 'own', 'interrupted', 'interrupted-link', 'interrupted-swap'),
        ),
        (
            'window',
            'copy',
            ('folder',),
            ('empty', 'interrupted', 'interrupted-link', 'interrupted-swap'),
        ),
        ('ordinary', 'move', FORMATS, ('own',)),
        ('create', 'move', ('folder',), ('project',)),
    ]
    for kind in kinds
    for collision in collisions
]


def author_project(path, kind, title):
    members = {
        'project.edi': (
            f'_edi.schema_version 3\n_metadata.name specimen\n_metadata.title "{title}"\n'
        ).encode(),
        'structures/nio.edi': (EXAMPLE / 'structures/nio.edi').read_bytes(),
        'notes.txt': NOTES.encode(),
        'measurements/raw.dat': DATA,
    }
    if kind == 'zip':
        with zipfile.ZipFile(path, 'w') as archive:
            for name, value in members.items():
                archive.writestr(name, value)
    elif kind == 'h5':
        shutil.copyfile(H5_PROJECT, path)
    else:
        for name, value in members.items():
            item = path / name
            item.parent.mkdir(parents=True, exist_ok=True)
            item.write_bytes(value)


def replaces(route, action, kind, collision):
    """Whether the system's save dialog may put the project in the place of this one (ADR-0052).

    A project's .zip or .h5, which goes to the trash or stays beside under a second name; and the
    project's own folder, which is then an ordinary Save.
    """
    if route not in {'window', 'guard', 'untitled'}:
        return False
    return (kind != 'folder' and collision == 'project') or (action, collision) == ('move', 'own')


def earlier_files(target):
    """The replaced file under its second name, beside the new one or in the system's trash."""
    mounted = target.parent
    while not mounted.is_mount():
        mounted = mounted.parent
    user = os.getuid()
    trashes = [
        target.parents[1] / 'data/Trash',
        mounted / f'.Trash-{user}',
        mounted / f'.Trash/{user}',
    ]
    second = re.compile(
        re.escape(target.stem)
        + r' \(replaced \d{4}-\d\d-\d\d \d\d\.\d\d\)'
        + re.escape(target.suffix)
    )
    return [
        entry
        for folder in [target.parent, *(trash / 'files' for trash in trashes)]
        if folder.is_dir()
        for entry in folder.iterdir()
        if second.match(entry.name)
    ]


def require_confirmed_replacement(receipt, target, before):
    assert receipt['asksToOverwrite'], (
        'An archive is replaced only after the person confirmed it in the system dialog'
    )
    assert receipt['settlements'] == [True], 'The confirmed replacement succeeds once'
    assert before in [entry.read_bytes() for entry in earlier_files(target)], (
        'The replaced file keeps every byte, beside the new one or in the trash'
    )


def snapshot(path):
    if path.is_symlink():
        return ('link', pathlib.Path(path).readlink())
    if path.is_dir():
        identity = path.stat()
        return (
            identity.st_dev,
            identity.st_ino,
            stat.S_IMODE(identity.st_mode),
            {entry.name: snapshot(entry) for entry in path.iterdir()},
        )
    return path.read_bytes() if path.exists() else None


def mark_as_own(path, kind, case):
    """Give the archive of one case bytes no other has, where its format takes them."""
    if kind == 'zip':
        with zipfile.ZipFile(path, 'a') as archive:
            archive.comment = case.encode()
    elif kind == 'h5':
        with path.open('ab') as file:
            file.write(case.encode())


def prepare(tmp_path, route, kind, collision):
    suffix = '' if kind == 'folder' else '.' + kind
    source_kind = kind if route == 'ordinary' else 'folder'
    source = tmp_path / ('source' + ('.' + source_kind if source_kind != 'folder' else ''))
    author_project(source, source_kind, 'Independent source project')
    if route in {'guard', 'report'}:
        source.chmod(0o555)
    name = TUTORIAL_FILES[kind] if route == 'tutorial' else 'destination' + suffix
    destination = tmp_path / name
    linked = tmp_path / 'outside-destination'
    if collision == 'own':
        destination = source
    elif collision == 'project':
        author_project(destination, kind, OLD_TITLE)
        # All cases share one trash, where this file must be told from another case's.
        mark_as_own(destination, kind, tmp_path.name)
    elif collision == 'notes' and kind == 'folder':
        destination.mkdir()
        (destination / 'notes.txt').write_text(NOTES, encoding='utf-8')
        (destination / 'raw.dat').write_bytes(DATA)
    elif collision == 'notes':
        destination.write_bytes(DATA)
    elif collision == 'link':
        author_project(linked, kind, OLD_TITLE)
        destination.symlink_to(linked, target_is_directory=kind == 'folder')
    elif collision == 'empty':
        destination.mkdir(mode=0o750)
    elif collision in {'interrupted', 'interrupted-link'}:
        interrupted = destination if collision == 'interrupted' else linked
        author_project(interrupted, kind, OLD_TITLE)
        journal = interrupted / '.crysta-write-interrupted'
        journal.mkdir()
        (journal / 'journal').write_bytes(
            b'prepared\nfile\t0\t1\tnotes.txt\nfile\t1\t0\traw.dat\n'
        )
        (journal / 'old-0').write_bytes(b'Notes before an interrupted ordinary Save.\n')
        (interrupted / 'raw.dat').write_bytes(DATA)
        if collision == 'interrupted-link':
            destination.symlink_to(interrupted, target_is_directory=True)
    elif collision == 'interrupted-swap':
        linked = destination.with_name(f'.{destination.name}.crysta-save-interrupted')
        author_project(linked / 'previous', kind, OLD_TITLE)
        (linked / 'journal').write_bytes(
            f'crysta-folder-swap\naside\n{destination.name}\n'.encode()
        )
    return source, destination, linked


def run_matrix(tmp_path, inputs):
    # The wrapper supplies only test-owned paths. The actual actions stay in the QML actor.
    actor = tmp_path / 'actor'
    actor.mkdir()
    shutil.copyfile(APP_TESTS / 'DesktopSaveCollision.qml', actor / 'DesktopSaveCollision.qml')
    wrapper = actor / 'tst_desktop_save_collision.qml'
    wrapper.write_text(
        'import QtQuick\nDesktopSaveCollision { inputs: ' + json.dumps(inputs) + ' }\n'
    )
    result = subprocess.run(
        [str(runner()), '-input', str(wrapper), '-o', '-,txt'],
        cwd=ROOT,
        capture_output=True,
        text=True,
        timeout=420,
        check=False,
        env={
            **os.environ,
            'QT_QPA_PLATFORM': 'offscreen',
            'QT_QUICK_BACKEND': 'software',
            'XDG_CONFIG_HOME': str(tmp_path / 'config'),
            'XDG_CACHE_HOME': str(tmp_path / 'cache'),
            'XDG_DATA_HOME': str(tmp_path / 'data'),
        },
    )
    output = result.stdout + result.stderr
    reports = [json.loads(match) for match in re.findall(r'SAVE_RESULT (\{[^\n]+\})', output)]
    print(output, flush=True)
    return {report['tag']: report for report in reports}, output


@pytest.fixture(scope='module')
def desktop_matrix(request, tmp_path_factory):
    root = tmp_path_factory.mktemp('desktop-save-matrix')
    inputs, observations = [], {}
    for node in request.session.items:
        if node.module is not request.module:
            continue
        route, action, kind, collision = (
            node.callspec.params[key] for key in ('route', 'action', 'kind', 'collision')
        )
        tag = f'{route}-{action}-{kind}-{collision}'
        case = root / tag
        case.mkdir()
        source, target, linked = prepare(case, route, kind, collision)
        refuse = (
            collision != 'new'
            and route not in {'ordinary', 'create'}
            and not replaces(route, action, kind, collision)
        )
        inputs.append({
            'tag': tag,
            'route': route,
            'action': action,
            'kind': kind,
            'source': source.as_uri(),
            'target': target.as_uri(),
            'parent': case.as_uri(),
            'name': target.name,
            'title': NEW_TITLE,
            'notes': NOTES,
            'validCollision': collision == 'project',
            'collisionTitle': H5_TITLE if kind == 'h5' else OLD_TITLE,
            'reopen': not refuse,
        })
        observations[tag] = (target, linked, snapshot(target), snapshot(linked), refuse)
    try:
        receipts, output = run_matrix(root, inputs)
    finally:
        for case in inputs:
            if case['route'] in {'guard', 'report'}:
                (root / case['tag'] / 'source').chmod(0o755)
    return receipts, output, observations


@pytest.mark.parametrize(('route', 'action', 'kind', 'collision'), CASES)
def test_native_destination_policy(desktop_matrix, route, action, kind, collision):
    receipts, output, observations = desktop_matrix
    tag = f'{route}-{action}-{kind}-{collision}'
    target, linked, before, linked_before, refuse = observations[tag]
    context = '\n'.join(line for line in output.splitlines() if f'({tag})' in line)
    assert (
        tag in receipts
        and f'PASS   : edi_app::DesktopSaveCollision::test_selected_save({tag})' in output
    ), 'The native action must settle in the real host:\n' + (context or output)
    receipt = receipts[tag]
    if refuse:
        preserved = snapshot(target) == before and snapshot(linked) == linked_before
        assert preserved, (
            'Both save commands must preserve every old byte at the destination and link target'
        )
        declined = not any((
            receipt['replace'],
            receipt['continued'],
            *receipt['settlements'],
        ))
        assert declined, (
            'An occupied name must refuse without Replace, continuation, or reported success'
        )
        assert receipt['asksToOverwrite'] == (
            kind != 'folder' and route in {'window', 'guard', 'untitled'}
        ), "Only the system's dialog for a .zip or .h5 asks before it gives a taken name"
        assert re.search(
            r'(choose|pick|supply|try|use).*(another|different|fresh|new) name',
            receipt['error'],
            re.IGNORECASE,
        ), 'A refusal must ask for another name: ' + receipt['error']
    else:
        assert snapshot(target) != before and not receipt['error'], (
            'Each permitted write must publish bytes that the real Open can read'
        )
        if kind != 'folder' and replaces(route, action, kind, collision):
            require_confirmed_replacement(receipt, target, before)

        if route == 'report':
            report = target / 'reports/specimen.html'
            assert report.is_file() and NEW_TITLE in report.read_text(encoding='utf-8'), (
                'A permitted first save resumes Export and writes the edited project report'
            )
