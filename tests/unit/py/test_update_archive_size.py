"""The update repository must fit its publishing service's file limit."""

import hashlib
import json
import os
import sys
from pathlib import Path
from stat import ST_SIZE
from unittest import mock

import pytest

from tests.unit.py.test_release_promotion import PROMOTE, module

with mock.patch.dict(sys.modules, {'promote': PROMOTE}):
    PREVIEW = module('preview')
VERSION = '2026.11.24'
PLATFORM = 'macos-arm64'
APP = 'org.easydiffraction.app'
ASSISTANT = APP + '.assistant'
MAINTENANCE = APP + '.maintenancetool'
TESTING_COMPONENTS = frozenset({APP, ASSISTANT, MAINTENANCE})
STABLE_COMPONENTS = TESTING_COMPONENTS | {APP + '.voice'}
PREVIEW_LIMIT = 95_000_000
STABLE_LIMIT = 2_000_000_000


def checksum(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha1').hexdigest()


def repository(folder, components):
    folder.mkdir(parents=True)
    records = []
    for component in sorted(components):
        target = folder / component
        target.mkdir()
        hashes = {}
        for name in ('content.7z', 'meta.7z'):
            path = target / (VERSION + name)
            path.write_bytes(f'{component}/{name}'.encode())
            hashes[name] = checksum(path)
            if name == 'content.7z':
                path.with_suffix('.7z.sha1').write_text(hashes[name])
        records.append(
            f'<PackageUpdate><Name>{component}</Name><Version>{VERSION}</Version>'
            '<DownloadableArchives>content.7z</DownloadableArchives>'
            f'<SHA1>{hashes["meta.7z"]}</SHA1></PackageUpdate>'
        )
    (folder / 'Updates.xml').write_text('<Updates>' + ''.join(records) + '</Updates>')
    return folder


def set_archive_size(archive, size, monkeypatch):
    # Supply the file's logical size to the real size check while keeping checksum I/O small.
    original_stat = Path.stat

    def stat(path, **kwargs):
        result = original_stat(path, **kwargs)
        if path == archive:
            fields = list(result)
            fields[ST_SIZE] = size
            return os.stat_result(fields)
        return result

    monkeypatch.setattr(Path, 'stat', stat)


@pytest.fixture
def preview_delivery(tmp_path):
    commit = 'a' * 40
    delivery = tmp_path / 'delivery'
    delivery.mkdir()
    name = f'EasyDiffraction-Installer-{VERSION}-macOS-arm64.dmg'
    payload = b'qualified installer'
    (delivery / name).write_bytes(payload)
    metadata = {
        'download': name,
        'version': VERSION,
        'platform': PLATFORM,
        'kind': 'online',
        'edi_commit': commit,
        'repository_url': f'https://download.easydiffraction.org/repository/testing/{PLATFORM}/',
        'download_sha256': hashlib.sha256(payload).hexdigest(),
    }
    for filename, data in {
        'installer.json': metadata,
        'build-inputs.json': {'edi_commit': commit},
        'qualification.json': {'passed': True, 'smoke': {'passed': True}},
    }.items():
        (delivery / filename).write_text(json.dumps(data))
    return delivery, commit


@pytest.mark.parametrize('size', [61_000_000, 71_000_000, PREVIEW_LIMIT])
def test_admit_current_and_boundary_archive_sizes(tmp_path, preview_delivery, size, monkeypatch):
    delivery, commit = preview_delivery
    components = tmp_path / 'components'
    folder = repository(components / 'testing' / PLATFORM, TESTING_COMPONENTS)
    archive = folder / APP / f'{VERSION}content.7z'
    set_archive_size(archive, size, monkeypatch)
    output = tmp_path / 'out'
    PREVIEW.copy_preview(delivery, components, output, PLATFORM, VERSION, commit)
    published = output / 'components/testing' / PLATFORM / APP / f'{VERSION}content.7z'
    assert published.read_bytes() == archive.read_bytes(), (
        'ADR-0068: a qualified preview carries the complete archive at or below 95 MB'
    )


@pytest.mark.parametrize('component', [APP, ASSISTANT, MAINTENANCE])
@pytest.mark.parametrize('member', ['content.7z', 'meta.7z'])
def test_refuse_any_component_archive_over_publishing_limit(
    tmp_path, preview_delivery, component, member, monkeypatch
):
    delivery, commit = preview_delivery
    components = tmp_path / 'components'
    folder = repository(components / 'testing' / PLATFORM, TESTING_COMPONENTS)
    set_archive_size(folder / component / (VERSION + member), PREVIEW_LIMIT + 1, monkeypatch)
    output = tmp_path / 'out'
    with pytest.raises(ValueError, match=r'95,000,001 bytes, over the 95,000,000-byte limit'):
        PREVIEW.copy_preview(delivery, components, output, PLATFORM, VERSION, commit)
    assert not output.exists(), 'An over-limit preview must leave no files staged for publication'


@pytest.mark.parametrize('size', [STABLE_LIMIT, STABLE_LIMIT + 1])
def test_stable_archive_size_boundary(tmp_path, monkeypatch, size):
    folder = repository(tmp_path / 'repository', STABLE_COMPONENTS)
    archive = folder / APP / f'{VERSION}content.7z'
    set_archive_size(archive, size, monkeypatch)
    if size == STABLE_LIMIT:
        assert PROMOTE.validate_repository(folder, VERSION, expected=STABLE_COMPONENTS) is None, (
            'ADR-0071: stable promotion must admit an archive at its 2 GB release-asset limit'
        )
    else:
        with pytest.raises(
            ValueError, match=r'2,000,000,001 bytes, over the 2,000,000,000-byte limit'
        ):
            PROMOTE.validate_repository(folder, VERSION, expected=STABLE_COMPONENTS)
