# SPDX-License-Identifier: BSD-3-Clause
"""A release attaches only the component archives that changed."""

import gzip
import hashlib
import importlib.util
import json
import sys
from pathlib import Path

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
    (publication / 'assets/components.json').write_text(json.dumps(record, indent=2) + '\n')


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
