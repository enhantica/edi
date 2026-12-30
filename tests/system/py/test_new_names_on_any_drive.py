"""Fresh Python saves and exports on drives without exclusive rename or hard links."""

from __future__ import annotations

import os
import plistlib
import re
import shutil
import subprocess
import sys
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[3]
SOURCE = ROOT / 'docs/user/cli/pd-neut-cwl_lbco-hrpt/project'
NAMES = {'folder': 'saved', 'zip': 'saved.zip', 'h5': 'saved.h5', 'export': 'fullprof'}
FOREIGN = b"another writer's file\n"


def invoke(*args, env=None):
    return subprocess.run(
        args,
        env=env,
        capture_output=True,
        check=False,
        timeout=30,
    )


def hdiutil(*args):
    result = invoke('/usr/bin/hdiutil', *args)
    assert result.returncode == 0, f'hdiutil {args[0]} must succeed: {result.stderr!r}'
    return result.stdout


def detach_image(image):
    # Even a failed attach can leave a device behind. Match only this fixture's image.
    images = plistlib.loads(hdiutil('info', '-plist'))['images']
    for info in images:
        if Path(info['image-path']).resolve() == image.resolve():
            device = next(
                item['dev-entry']
                for item in info['system-entities']
                if re.fullmatch(r'/dev/disk\d+', item['dev-entry'])
            )
            result = invoke('/usr/bin/hdiutil', 'detach', device)
            if result.returncode:
                hdiutil('detach', '-force', device)


@pytest.fixture(scope='module', params=['ExFAT', 'MS-DOS FAT32'], ids=['exfat', 'fat32'])
def disk_image(request, tmp_path_factory):
    scratch = tmp_path_factory.mktemp('fresh-drive')
    image = scratch / 'save.dmg'
    mount = scratch / 'volume'
    mount.mkdir()
    hdiutil('create', '-size', '128m', '-fs', request.param, '-volname', 'EDI_TEST', image)
    try:
        hdiutil('attach', '-nobrowse', '-noautoopen', '-mountpoint', mount, image)
        assert mount.is_mount(), 'The saves must reach the mounted disk image'
        yield mount
    finally:
        detach_image(image)


def snapshot(path):
    if path.is_file():
        return path.read_bytes()
    return {
        item.relative_to(path).as_posix(): item.read_bytes() if item.is_file() else None
        for item in path.rglob('*')
    }


def save(source, route, target):
    project = edi.Project.load(source)
    if route == 'export':
        return project.export('FullProf', target, fixed=True)
    project.save_as(target)
    return None


def assert_saved(target, route, exported):
    if route == 'export':
        entry = Path(exported)
        assert entry.parent.resolve() == target.resolve() and entry.suffix == '.pcr', (
            'The program export must report its control file inside the chosen folder'
        )
        assert entry.read_bytes().strip(), 'The exported control file contains program input'
    else:
        reopened = edi.Project.load(target)
        authored = edi.Project.load(SOURCE)
        assert reopened.name == authored.name, (
            'The new project can be reopened with its original identity'
        )
        assert reopened.structures[0].cell.length_a.value == (
            authored.structures[0].cell.length_a.value
        ), 'The saved project retains its cell length'


@pytest.mark.skipif(sys.platform != 'darwin', reason='requires macOS DiskImages')
@pytest.mark.parametrize('route', NAMES)
def test_macos_saves_a_new_name_and_preserves_it_on_refusal(disk_image, tmp_path, route):
    source = shutil.copytree(SOURCE, tmp_path / 'project')
    destination = disk_image / route
    destination.mkdir()
    target = destination / NAMES[route]
    try:
        exported = save(source, route, target)
    except edi.IoError as error:
        pytest.fail(f'{route} must save at a fresh name on the mounted drive: {error}')
    assert_saved(target, route, exported)
    before = snapshot(destination)
    with pytest.raises(edi.IoError, match='already exists') as refusal:
        save(source, route, target)
    assert target.name in str(refusal.value), 'The refusal names the destination already there'
    assert snapshot(destination) == before, (
        'The second save preserves every byte and name beside and inside the first output'
    )


@pytest.fixture(scope='module')
def unsupported_publication(tmp_path_factory):
    root = tmp_path_factory.mktemp('unsupported-publication')
    library = root / 'unsupported.so'
    result = invoke(
        'cc',
        '-shared',
        '-fPIC',
        '-Wall',
        '-Wextra',
        '-Werror',
        ROOT / 'tests/fixtures/project_output/no_exclusive_publication.c',
        '-ldl',
        '-o',
        library,
    )
    assert result.returncode == 0, f'The publication stand-in must compile: {result.stderr!r}'
    return library


def worker(library, source, target, receipt, late):
    env = dict(os.environ)
    env['LD_PRELOAD'] = os.pathsep.join(
        value for value in (str(library), env.get('LD_PRELOAD')) if value
    )
    env.update(
        EDI_TEST_PUBLICATION_PARENT=str(target.parent.resolve()),
        EDI_TEST_PUBLICATION_NAME=target.name,
        EDI_TEST_PUBLICATION_RECEIPT=str(receipt),
    )
    env.pop('EDI_TEST_PUBLICATION_LATE', None)
    if late:
        env['EDI_TEST_PUBLICATION_LATE'] = late
    return invoke(
        sys.executable,
        '-c',
        'import edi, sys; edi.Project.load(sys.argv[1]).save_as(sys.argv[2])',
        source,
        target,
        env=env,
    )


@pytest.mark.skipif(sys.platform != 'linux', reason='uses Linux native publication calls')
@pytest.mark.parametrize('route', ['folder', 'zip'])
@pytest.mark.parametrize('when', ['fresh', 'taken-before', 'taken-during'])
def test_linux_save_with_no_exclusive_rename_or_links(
    tmp_path, unsupported_publication, route, when
):
    source = shutil.copytree(SOURCE, tmp_path / 'project')
    destination = tmp_path / 'destination'
    destination.mkdir()
    target = destination / NAMES[route]
    receipt = tmp_path / 'publication.log'
    if when == 'taken-before':
        if route == 'folder':
            target.mkdir()
        else:
            target.write_bytes(FOREIGN)
    before = snapshot(destination)
    existing_inode = target.stat().st_ino if when == 'taken-before' else None
    outcome = worker(
        unsupported_publication,
        source,
        target,
        receipt,
        route if when == 'taken-during' else None,
    )
    if when == 'taken-before':
        assert not receipt.exists(), 'Save refuses a taken name before attempting publication'
        assert snapshot(destination) == before and target.stat().st_ino == existing_inode, (
            'An existing file or empty folder is neither replaced nor changed'
        )
    else:
        events = receipt.read_text() if receipt.is_file() else ''
        assert 'exclusive rename unsupported' in events, (
            f'Save must meet the stand-in at the requested destination: {outcome.stderr!r}'
        )
    if when == 'fresh':
        assert outcome.returncode == 0, (
            f'A free name must be saved: {outcome.stderr!r}; publication calls: {events!r}'
        )
        assert_saved(target, route, None)
        assert [path.name for path in destination.iterdir()] == [target.name], (
            'The completed save leaves no extra stage beside the new project'
        )
        return
    if when == 'taken-during':
        planted = re.search(r'^late inode (\d+)$', events, re.MULTILINE)
        assert planted is not None, (
            'Another writer obtains the name after the last pre-publication check'
        )
        expected = None if route == 'folder' else FOREIGN
        assert snapshot(destination) == {target.name: expected} and target.stat().st_ino == int(
            planted.group(1)
        ), "Refusal leaves only the other writer's original file or empty folder"
    taken = (b'already exists', b'without replacing an existing entry')
    assert outcome.returncode != 0 and any(note in outcome.stderr for note in taken), (
        f'Save must explain that the requested name is taken: {outcome.stderr!r}'
    )
    assert os.fsencode(target) in outcome.stderr, 'The refusal names the taken destination'
