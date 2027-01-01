"""Fresh Python saves and exports on drives without exclusive rename or hard links."""

from __future__ import annotations

import os
import plistlib
import re
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

import edi
import numpy as np
import pytest

from tests.fixtures.online_links.hdf5 import archived_project_bytes

ROOT = Path(__file__).resolve().parents[3]
SOURCE = ROOT / 'tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project'
NAMES = {'folder': 'saved', 'zip': 'saved.zip', 'h5': 'saved.h5'}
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


def image_entities(image):
    images = plistlib.loads(hdiutil('info', '-plist'))['images']
    return [
        item
        for info in images
        if info.get('image-path') and Path(info['image-path']).resolve() == image.resolve()
        for item in info['system-entities']
    ]


def image_device(image):
    devices = [
        item['dev-entry']
        for item in image_entities(image)
        if re.fullmatch(r'/dev/disk\d+', item.get('dev-entry', ''))
    ]
    assert len(devices) <= 1, 'Only the whole disk belonging to this image may be detached'
    return devices[0] if devices else None


def detach_image(image, mount):
    device = image_device(image)
    if device and invoke('/usr/bin/hdiutil', 'detach', device).returncode:
        # A recycled device identifier could now belong to an unrelated disk.
        current = image_device(image)
        if current:
            hdiutil('detach', '-force', current)
    assert not image_entities(image) and not mount.is_mount(), (
        'The test image and its mount are gone before the backing file is removed'
    )
    image.unlink(missing_ok=True)
    assert not image.exists(), 'The fixture deletes its detached backing image'


def assert_mounted_image(image, mount, filesystem):
    expected = [
        item['dev-entry']
        for item in image_entities(image)
        if item.get('mount-point') and Path(item['mount-point']).resolve() == mount.resolve()
    ]
    result = invoke('/usr/sbin/diskutil', 'info', '-plist', mount)
    assert result.returncode == 0, (
        f'The mounted test volume must be inspectable: {result.stderr!r}'
    )
    info = plistlib.loads(result.stdout)
    assert mount.is_mount() and expected == [info['DeviceNode']], (
        'The queried mount belongs to this exact disposable disk image'
    )
    assert info.get('FilesystemType') == ('exfat' if filesystem == 'ExFAT' else 'msdos'), (
        f'The image mounted with the requested filesystem: {info!r}'
    )
    if filesystem == 'MS-DOS FAT32':
        names = (
            info.get(field, '')
            for field in ('FilesystemName', 'FilesystemUserVisibleName', 'FileSystemPersonality')
        )
        assert any('FAT32' in value.upper() for value in names), (
            f'MS-DOS must be FAT32 on the mounted test volume: {info!r}'
        )


@pytest.fixture(scope='module', params=['ExFAT', 'MS-DOS FAT32'], ids=['exfat', 'fat32'])
def disk_image(request, tmp_path_factory):
    scratch = tmp_path_factory.mktemp('fresh-drive')
    image = scratch / 'save.dmg'
    mount = scratch / 'volume'
    mount.mkdir()
    try:
        hdiutil('create', '-size', '128m', '-fs', request.param, '-volname', 'EDI_TEST', image)
        hdiutil('attach', '-nobrowse', '-noautoopen', '-mountpoint', mount, image)
        assert_mounted_image(image, mount, request.param)
        yield mount
    finally:
        detach_image(image, mount)


def snapshot(path):
    if path.is_file():
        return path.read_bytes()
    return {
        item.relative_to(path).as_posix(): item.read_bytes() if item.is_file() else None
        for item in path.rglob('*')
    }


DRIVE_ADVICE = 'save as a .zip or .h5 file there'


def archive_contents(path):
    if path.suffix == '.h5':
        return archived_project_bytes(path)
    with zipfile.ZipFile(path) as archive:
        members = [name for name in archive.namelist() if not name.endswith('/')]
        assert len(set(members)) == len(members), 'The ZIP contains no duplicate project member'
        return {name: archive.read(name) for name in members}


def assert_complete_archive(target, source, control):
    control.mkdir()
    reference = control / target.name
    edi.Project.load(source).save_as(reference)
    expected = archive_contents(reference)
    authored = {
        path.relative_to(source).as_posix() for path in source.rglob('*') if path.is_file()
    }
    assert authored <= expected.keys(), 'The comparison includes every authored project member'
    actual = archive_contents(target)
    assert actual.keys() == expected.keys(), 'The fallback archive retains the exact member list'
    for name in expected:
        # The two saves occur at different times. Compare every other byte of the record.
        stamp = rb'(?m)^(_metadata[.](?:created|last_modified)[ 	]+)[^\r\n]+'
        expected_bytes, actual_bytes = expected[name], actual[name]
        if name == 'project.edi':
            expected_bytes = re.sub(stamp, rb'\1<CLOCK>', expected_bytes)
            actual_bytes = re.sub(stamp, rb'\1<CLOCK>', actual_bytes)
        assert actual_bytes == expected_bytes, (
            f'The fallback archive preserves all bytes of {name}'
        )


def assert_saved(target):
    reopened = edi.Project.load(target)
    authored = edi.Project.load(SOURCE)
    assert reopened.name == authored.name, (
        'The new project can be reopened with its original identity'
    )
    assert (
        reopened.structures[0].cell.length_a.value == authored.structures[0].cell.length_a.value
    ), 'The saved project retains its cell length'
    assert [experiment.name for experiment in reopened.experiments] == [
        experiment.name for experiment in authored.experiments
    ], 'Every measured experiment is present under its original name after reopening'
    for kept, original in zip(reopened.experiments, authored.experiments, strict=True):
        for field in ('two_theta', 'intensity_meas', 'intensity_meas_su'):
            expected = np.asarray(getattr(original.data, field), dtype=np.float64)
            actual = np.asarray(getattr(kept.data, field), dtype=np.float64)
            assert expected.size > 0 and actual.shape == expected.shape, (
                f'Every measured {field} sample must be present after reopening'
            )
            assert actual.tobytes() == expected.tobytes(), (
                f'The saved project retains every measured {field} value byte for byte'
            )


@pytest.mark.skipif(sys.platform != 'darwin', reason='requires macOS DiskImages')
@pytest.mark.parametrize('route', NAMES)
def test_macos_saves_a_new_name_and_preserves_it_on_refusal(disk_image, tmp_path, route):
    source = shutil.copytree(SOURCE, tmp_path / 'project')
    destination = disk_image / route
    destination.mkdir()
    target = destination / NAMES[route]
    if route == 'folder':
        with pytest.raises(edi.IoError, match=re.escape(DRIVE_ADVICE)):
            edi.Project.load(source).save_as(target)
        assert not list(destination.iterdir()), 'Refusing a folder leaves nothing beside the name'
        return
    try:
        edi.Project.load(source).save_as(target)
    except edi.IoError as error:
        pytest.fail(f'{route} must save at a fresh name on the mounted drive: {error}')
    assert_saved(target)
    assert_complete_archive(target, source, tmp_path / 'normal')
    before = snapshot(destination)
    with pytest.raises(edi.IoError, match='already exists') as refusal:
        edi.Project.load(source).save_as(target)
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


def worker(library, source, target, receipt, mode, *, cli=False):
    env = dict(os.environ)
    env['LD_PRELOAD'] = os.pathsep.join(
        value for value in (str(library), env.get('LD_PRELOAD')) if value
    )
    env.update(
        EDI_TEST_PUBLICATION_PARENT=str(target.parent.resolve()),
        EDI_TEST_PUBLICATION_NAME=target.name,
        EDI_TEST_PUBLICATION_RECEIPT=str(receipt),
        EDI_TEST_PUBLICATION_MODE=mode,
        LC_ALL='C',
    )
    arguments = (
        ['-m', 'edi', 'calc', source, '--output', target, '--verbosity', 'off']
        if cli
        else [
            '-c',
            'import edi, sys; edi.Project.load(sys.argv[1]).save_as(sys.argv[2])',
            source,
            target,
        ]
    )
    return invoke(sys.executable, *arguments, env=env)


@pytest.mark.skipif(sys.platform != 'linux', reason='uses Linux native publication calls')
@pytest.mark.parametrize('route', ['zip', 'h5'])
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
        target.write_bytes(FOREIGN)
    before = snapshot(destination)
    existing_inode = target.stat().st_ino if when == 'taken-before' else None
    outcome = worker(
        unsupported_publication,
        source,
        target,
        receipt,
        'take-file' if when == 'taken-during' else when,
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
        assert 'hard link unsupported' in events, 'The fresh save reaches the second refusal'
        assert_saved(target)
        assert_complete_archive(target, source, tmp_path / 'normal')
        assert [path.name for path in destination.iterdir()] == [target.name], (
            'The completed save leaves no extra stage beside the new project'
        )
        return
    if when == 'taken-during':
        planted = re.search(r'^late inode (\d+)$', events, re.MULTILINE)
        assert planted is not None, (
            'Another writer obtains the name after the last pre-publication check'
        )
        assert snapshot(destination) == {target.name: FOREIGN} and target.stat().st_ino == int(
            planted.group(1)
        ), "Refusal leaves only the other writer's original file or empty folder"
    taken = (b'already exists', b'without replacing an existing entry')
    assert outcome.returncode != 0 and any(note in outcome.stderr for note in taken), (
        f'Save must explain that the requested name is taken: {outcome.stderr!r}'
    )
    assert os.fsencode(target) in outcome.stderr, 'The refusal names the taken destination'


@pytest.mark.skipif(sys.platform != 'linux', reason='uses Linux native publication calls')
@pytest.mark.parametrize('cli', [False, True], ids=['python', 'cli'])
def test_linux_refuses_a_fresh_folder_without_exclusive_rename(
    tmp_path, unsupported_publication, cli
):
    source = shutil.copytree(SOURCE, tmp_path / 'project')
    destination = tmp_path / 'destination'
    destination.mkdir()
    target = destination / 'saved'
    receipt = tmp_path / 'publication.log'
    outcome = worker(unsupported_publication, source, target, receipt, 'fresh', cli=cli)
    assert receipt.is_file() and 'exclusive rename unsupported' in receipt.read_text(), (
        f'The requested folder reaches the unsupported rename: {outcome.stderr!r}'
    )
    assert outcome.returncode != 0 and b'.zip' in outcome.stderr and b'.h5' in outcome.stderr, (
        f'The folder refusal advises saving an archive on the drive: {outcome.stderr!r}'
    )
    assert not list(destination.iterdir()), 'Folder refusal leaves neither a copy nor a draft'


@pytest.mark.skipif(sys.platform != 'linux', reason='uses Linux native publication calls')
@pytest.mark.parametrize(
    ('route', 'mode'),
    [
        ('zip', 'rival-name'),
        ('zip', 'rival-after-close'),
        ('zip', 'full-disk'),
        ('h5', 'full-disk'),
    ],
)
def test_linux_fallback_refuses_incomplete_publication(
    tmp_path, unsupported_publication, route, mode
):
    source = shutil.copytree(SOURCE, tmp_path / 'source')
    destination = tmp_path / 'destination'
    destination.mkdir()
    target = destination / NAMES[route]
    receipt = tmp_path / 'publication.log'
    outcome = worker(unsupported_publication, source, target, receipt, mode)
    events = receipt.read_text() if receipt.is_file() else ''
    assert 'exclusive rename unsupported' in events, (
        f'The fallback meets a drive without exclusive rename: {outcome.stderr!r}'
    )
    assert 'hard link unsupported' in events, 'The fallback meets a drive without hard links'
    if mode.startswith('rival'):
        assert 'rival written after reservation' in events, (
            f'The rival writes after publication takes the name: {outcome.stderr!r}'
        )
        expected = FOREIGN
        if mode == 'rival-after-close':
            equal_size = re.search(r'^rival size (\d+)$', events, re.MULTILINE)
            assert equal_size is not None, 'The replacement has the completed archive size'
            size = int(equal_size.group(1))
            assert size > 0 and (destination / 'earlier-owner-held').stat().st_size == size, (
                'The original completed archive and the rival have the same size'
            )
            expected = b'R' * size
        assert target.is_file() and target.read_bytes() == expected, (
            'Neither publication nor failure cleanup can overwrite or delete the rival bytes'
        )
    else:
        assert 'prefix written before ENOSPC' in events, (
            f'The disk fills after actual bytes reach the public output: {outcome.stderr!r}'
        )
        assert 0 < target.stat().st_size <= 64, (
            'The bytes written before the disk fills remain at the incomplete output'
        )
    destination = os.fsencode(target)
    safe_note = (
        b'The copy at ' + destination + b' could not be saved completely. Save under another name.'
    )
    assert outcome.returncode != 0 and outcome.stderr.strip().endswith(safe_note), (
        f'The refusal names the destination and points only to a new name: {outcome.stderr!r}'
    )
    with pytest.raises((edi.IoError, ValueError, RuntimeError), match=r'.+'):
        edi.Project.load(target)


@pytest.mark.skipif(sys.platform != 'linux', reason='uses Linux native publication calls')
def test_linux_hard_link_permission_denial_does_not_copy(tmp_path, unsupported_publication):
    source = shutil.copytree(SOURCE, tmp_path / 'source')
    destination = tmp_path / 'destination'
    destination.mkdir()
    target = destination / NAMES['zip']
    receipt = tmp_path / 'publication.log'
    outcome = worker(unsupported_publication, source, target, receipt, 'link-denied')
    assert receipt.is_file() and receipt.read_text().splitlines() == [
        'exclusive rename unsupported',
        'hard link denied',
    ], 'The exclusive rename is unsupported but the real link attempt is denied'
    assert (
        outcome.returncode != 0
        and b'Permission denied' in outcome.stderr
        and os.fsencode(target) in outcome.stderr
    ), f'The archive reports the permission refusal: {outcome.stderr!r}'
    assert not list(destination.iterdir()), 'Permission refusal leaves no archive or draft'
