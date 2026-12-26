# SPDX-License-Identifier: BSD-3-Clause
"""A release attaches only what changed, resumes after publication, trusts only whole records."""

import gzip
import hashlib
import importlib.util
import json
import re
import subprocess
import sys
import tarfile
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'tools/release'))


def module(path):
    spec = importlib.util.spec_from_file_location(Path(path).stem, ROOT / path)
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


PROMOTE = module('tools/release/promote.py')
DIST = module('tools/release/distribution.py')
APP = 'org.easydiffraction.app'
ASSISTANT = 'org.easydiffraction.app.assistant'
LINUX = 'linux-x86_64'
REUSED = b'payload of a component an earlier release changed'


def sha1(data):
    return hashlib.sha1(data).hexdigest()  # noqa: S324 - the framework's own checksum


def identity(text):
    return hashlib.sha256(text.encode()).hexdigest()


def add_reused_component(publication):
    """Give the Linux repository a component the earlier release 2026.11.31 last changed."""
    repository = publication / 'incoming/repository/stable' / LINUX
    component = repository / ASSISTANT
    component.mkdir()
    (component / '2026.11.31runtime.7z').write_bytes(REUSED)
    (component / '2026.11.31runtime.7z.sha1').write_text(sha1(REUSED))
    (component / '2026.11.31meta.7z').write_bytes(b'assistant metadata')
    updates = (repository / 'Updates.xml').read_text()
    (repository / 'Updates.xml').write_text(
        updates.replace(
            '</Updates>',
            f'<PackageUpdate><Name>{ASSISTANT}</Name><Version>2026.11.31</Version>'
            '<DownloadableArchives>runtime.7z</DownloadableArchives></PackageUpdate></Updates>',
        )
    )
    record = json.loads((publication / 'assets/components.json').read_text())
    record['platforms'][LINUX][ASSISTANT] = {
        'version': '2026.11.31',
        'identity': identity('assistant'),
        'archives': [PROMOTE.component_asset(LINUX, ASSISTANT, '2026.11.31', 'runtime.7z')],
    }
    assets = publication / 'assets'
    (assets / 'components.json').write_text(json.dumps(record, indent=2) + '\n')
    (assets / 'SHA256SUMS').write_text(DIST.manifest(assets), encoding='utf-8')


def published_copies(tmp_path):
    publication = tmp_path / 'publication'
    DIST.fixture(publication, '26.17')
    add_reused_component(publication)
    output = tmp_path / 'copies'
    DIST.build(publication, output, [])
    return output


def test_the_release_attaches_no_reused_payload_not_even_inside_an_archive(tmp_path):
    output = published_copies(tmp_path)
    assert DIST.check(output, '26.17', []) == []
    for path in (output / 'release').iterdir():
        data = path.read_bytes()
        if path.name.endswith('.tar.gz'):
            data = gzip.decompress(data)
        assert REUSED not in data, path.name
    assert not list((output / 'release').glob('repository-*'))
    # The complete repository, reused archive included, stays in the off-GitHub copy.
    kept = output / 'offsite/repository' / LINUX / ASSISTANT / '2026.11.31runtime.7z'
    assert kept.read_bytes() == REUSED


@pytest.mark.parametrize('change', ['another', 'missing', 'added'])
def test_only_the_qualified_files_become_the_release(tmp_path, change):
    publication = tmp_path / 'publication'
    DIST.fixture(publication, '26.17')
    wheel = next((publication / 'assets').glob('*.whl'))
    if change == 'added':  # the web app and the crysta SDKs join after the list was made
        (publication / 'assets/webapp.zip').write_bytes(b'web app')
        DIST.build(publication, tmp_path / 'copies', [])
        assert (tmp_path / 'copies/release/webapp.zip').is_file()
        return
    if change == 'another':
        wheel.write_bytes(wheel.read_bytes() + b'x')
    else:
        wheel.unlink()
    with pytest.raises(ValueError, match=f'Not the qualified files: {re.escape(wheel.name)}'):
        DIST.build(publication, tmp_path / 'copies', [])


def test_a_complete_stable_repository_attached_again_is_refused(tmp_path):
    output = published_copies(tmp_path)
    attached = output / 'release'
    DIST.reproducible_archive(
        output / 'pages/repository' / LINUX,
        f'repository/{LINUX}',
        attached / f'repository-stable-{LINUX}.tar.gz',
    )
    (attached / 'SHA256SUMS').write_text(DIST.manifest(attached), encoding='utf-8')
    assert f'release: repository-stable-{LINUX}.tar.gz must not be attached' in DIST.check(
        output, '26.17', []
    )


def release(version, *assets, draft=False, prerelease=False):
    return {
        'tag_name': f'v{version}',
        'draft': draft,
        'prerelease': prerelease,
        'assets': [{'name': name} for name in assets],
    }


def record(version, platforms):
    return {'schema': PROMOTE.RECORD_SCHEMA, 'version': version, 'platforms': platforms}


def entry(version, name, archive='content.7z'):
    return {
        'version': version,
        'identity': identity(name),
        'archives': [PROMOTE.component_asset(LINUX, name, version, archive)],
    }


def github(monkeypatch, latest, releases, records):
    """GitHub as promote.py reads it: the latest release (None for its 404), the list, assets."""

    def api(_repo, suffix):
        assert suffix == 'releases/latest'
        if latest is None:
            raise subprocess.CalledProcessError(1, ['gh'], b'', b'gh: Not Found (HTTP 404)')
        return latest

    monkeypatch.setattr(PROMOTE, 'api', api)
    monkeypatch.setattr(PROMOTE, 'listed_releases', lambda _repo: releases)

    def fetch(tag, name, folder):
        (folder / name).write_text(json.dumps(records[tag]))

    return fetch


PLATFORMS = sorted(PROMOTE.INSTALLER_PLATFORMS)


def indexes(*platforms):
    return [f'repoindex-stable-{platform}.tar.gz' for platform in platforms or PLATFORMS]


def whole_record(version, *platforms):
    """A record naming each platform (all three by default), each with the app."""
    return record(version, {p: {APP: entry(version, APP)} for p in platforms or PLATFORMS})


def test_a_retry_after_publication_reads_the_record_of_the_release_before_it(monkeypatch):
    earlier = whole_record('2026.11.31')
    current = release('26.17', PROMOTE.RECORD)
    fetch = github(
        monkeypatch,
        current,
        [
            current,
            release('26.18', draft=True),
            release('26.16', prerelease=True),
            release('2026.11.31', PROMOTE.RECORD, *indexes()),
            release('2026.11.30', PROMOTE.RECORD),
        ],
        {'v2026.11.31': earlier},
    )
    assert PROMOTE.previous_record('o/r', '26.17', fetch) == earlier


def test_a_first_release_has_no_predecessor(monkeypatch):
    fetch = github(monkeypatch, None, [release('26.17', draft=True)], {})
    assert PROMOTE.previous_record('o/r', '26.17', fetch) is None


def test_this_version_as_latest_without_a_published_listing_is_refused(monkeypatch):
    fetch = github(monkeypatch, release('26.17'), [], {})
    with pytest.raises(ValueError, match='not older'):
        PROMOTE.previous_record('o/r', '26.17', fetch)


def test_a_later_published_release_is_refused(monkeypatch):
    fetch = github(monkeypatch, None, [release('26.18')], {})
    with pytest.raises(ValueError, match='not older'):
        PROMOTE.previous_record('o/r', '26.17', fetch)


def refused_record(monkeypatch, earlier, assets, match):
    latest = release('2026.11.31', PROMOTE.RECORD, *assets)
    fetch = github(monkeypatch, latest, [latest], {'v2026.11.31': earlier})
    with pytest.raises(ValueError, match=match):
        PROMOTE.previous_record('o/r', '26.17', fetch)


def test_a_record_that_leaves_out_an_indexed_platform_is_refused(monkeypatch):
    earlier = whole_record('2026.11.31', LINUX)
    refused_record(
        monkeypatch, earlier, indexes(LINUX, 'windows-x86_64'), 'leaves out macos-arm64, windows'
    )


def test_a_platform_missing_from_both_the_record_and_the_indexes_is_refused(monkeypatch):
    earlier = whole_record('2026.11.31', LINUX, 'macos-arm64')
    refused_record(
        monkeypatch, earlier, indexes(LINUX, 'macos-arm64'), 'leaves out windows-x86_64'
    )


def test_an_empty_record_with_no_indexes_is_refused(monkeypatch):
    refused_record(monkeypatch, record('2026.11.31', {}), [], 'leaves out linux-x86_64, macos')


def test_a_whole_record_whose_release_lacks_an_index_is_refused(monkeypatch):
    earlier = whole_record('2026.11.31')
    refused_record(
        monkeypatch,
        earlier,
        indexes(LINUX, 'windows-x86_64'),
        'attaches no repository index for macos-arm64',
    )


def test_a_release_without_a_record_still_makes_every_component_changed(monkeypatch):
    latest = release('2026.11.31', *indexes())
    fetch = github(monkeypatch, latest, [latest], {})
    assert PROMOTE.previous_record('o/r', '26.17', fetch) is None


def repository(folder, versions):
    """A repository in repogen's layout: one data archive and one metadata archive each."""
    updates = []
    for name, version in versions.items():
        component = folder / name
        component.mkdir(parents=True)
        data = f'{name} {version}'.encode()
        (component / f'{version}content.7z').write_bytes(data)
        (component / f'{version}content.7z.sha1').write_text(sha1(data))
        (component / f'{version}meta.7z').write_bytes(f'{name} metadata'.encode())
        updates.append(
            f'<PackageUpdate><Name>{name}</Name><Version>{version}</Version>'
            '<DownloadableArchives>content.7z</DownloadableArchives></PackageUpdate>'
        )
    (folder / 'Updates.xml').write_text('<Updates>' + ''.join(updates) + '</Updates>')
    return folder


def test_a_record_that_leaves_out_an_indexed_component_is_refused(tmp_path):
    # The earlier release indexed both components, but its record names only the app.
    index = repository(tmp_path / 'index', {APP: '2026.11.31', ASSISTANT: '2026.11.31'})
    bundle = tmp_path / f'repoindex-stable-{LINUX}.tar.gz'
    with tarfile.open(bundle, 'w:gz') as tar:
        tar.add(index, f'repository/{LINUX}')

    def fetch(_tag, name, folder):
        (folder / name).write_bytes(bundle.read_bytes())

    current = repository(tmp_path / 'current', {APP: '26.17', ASSISTANT: '26.17'})
    earlier = record('2026.11.31', {LINUX: {APP: entry('2026.11.31', APP)}})
    identities = {APP: identity('changed app'), ASSISTANT: identity(ASSISTANT)}
    with pytest.raises(ValueError, match='does not name each linux-x86_64 component'):
        PROMOTE.reuse_unchanged(current, LINUX, '26.17', identities, earlier, fetch)


WEBAPP = module('tools/release/webapp_archive.py')
COMMIT = 'a' * 40


def publication_for(tmp_path, version='26.17'):
    publication = tmp_path / 'publication'
    (publication / 'assets').mkdir(parents=True)
    (publication / 'release.json').write_text(json.dumps({'version': version, 'commit': COMMIT}))
    return publication


ARTIFACT = '4242'
ARTIFACT_DIGEST = 'sha256:' + 'b' * 64


def published_webapp(
    monkeypatch, published_bytes, served_bytes, *, draft=False, receipt_artifact=ARTIFACT
):
    """GitHub with this version published carrying a web app archive and its source receipt.

    The receipt names the Pages artifact the archive was made from; Pages must not be read.
    """
    name = 'EasyDiffraction-26.17-webapp.zip'
    receipt = WEBAPP.source_name('26.17')
    digest = 'sha256:' + hashlib.sha256(published_bytes).hexdigest()

    def optional_api(_repo, path):
        assert path == 'releases/tags/v26.17'
        if draft:
            return None
        return {
            'draft': False,
            'target_commitish': COMMIT,
            'assets': [{'name': name, 'digest': digest}, {'name': receipt, 'digest': 'sha256:0'}],
        }

    def download(_repo, tag, asset, folder):
        assert tag == 'v26.17'
        if asset == name:
            (folder / asset).write_bytes(served_bytes)
            return
        assert asset == receipt
        archive = folder / 'published.zip'
        archive.write_bytes(published_bytes)
        record = json.loads(WEBAPP.source_record(receipt_artifact, ARTIFACT_DIGEST, archive))
        archive.unlink()
        record['archive'] = name
        (folder / asset).write_text(json.dumps(record, indent=2, sort_keys=True) + '\n')

    def pages(_repo, _commit, _artifact, _digest):
        raise AssertionError('a published release must not be rebuilt from a Pages artifact')

    monkeypatch.setattr(WEBAPP, 'optional_api', optional_api)
    monkeypatch.setattr(WEBAPP, 'download_asset', download)
    monkeypatch.setattr(WEBAPP, 'proven_artifact', pages)
    return name


def attach(publication):
    return WEBAPP.attach('o/r', publication, ARTIFACT, ARTIFACT_DIGEST)


def test_a_retry_after_publication_takes_the_published_web_app(monkeypatch, tmp_path):
    publication = publication_for(tmp_path)
    name = published_webapp(monkeypatch, b'original web app', b'original web app')
    assert attach(publication) == name
    assert (publication / 'assets' / name).read_bytes() == b'original web app'


def test_a_published_web_app_with_other_bytes_is_refused(monkeypatch, tmp_path):
    publication = publication_for(tmp_path)
    name = published_webapp(monkeypatch, b'original web app', b'rebuilt web app')
    with pytest.raises(ValueError, match=r'differs from the one v26\.17 published'):
        attach(publication)
    assert not (publication / 'assets' / name).exists()


def test_a_published_web_app_from_another_artifact_is_refused(monkeypatch, tmp_path):
    publication = publication_for(tmp_path)
    name = published_webapp(
        monkeypatch, b'original web app', b'original web app', receipt_artifact='4241'
    )
    with pytest.raises(ValueError, match='made from another artifact than 4242'):
        attach(publication)
    assert not (publication / 'assets' / name).exists()


def test_an_unpublished_release_builds_the_web_app_from_pages(monkeypatch, tmp_path):
    publication = publication_for(tmp_path)
    published_webapp(monkeypatch, b'', b'', draft=True)
    with pytest.raises(AssertionError, match='Pages artifact'):
        attach(publication)
