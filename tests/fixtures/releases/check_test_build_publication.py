# SPDX-License-Identifier: BSD-3-Clause
"""Verify that retries accept only the existing, byte-identical test build."""

import hashlib
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'tools/release'))
import test_build

VERSION = '26.18.1'
COMMIT = 'a' * 40
LEGACY_BODY = f'Test build of edi {COMMIT}, offered to installations that include test builds.'
BODY = f'## \u2795 Added\n\n- {LEGACY_BODY}'


@pytest.fixture
def release(tmp_path, monkeypatch):
    assets = []
    for name in ['components.json', 'release-history.json', 'SHA256SUMS']:
        data = name.encode()
        (tmp_path / name).write_bytes(data)
        assets.append({
            'name': name,
            'state': 'uploaded',
            'digest': f'sha256:{hashlib.sha256(data).hexdigest()}',
        })
    release = {
        'name': f'Test build {VERSION}',
        'tag_name': f'v{VERSION}',
        'body': BODY,
        'draft': False,
        'prerelease': True,
        'assets': assets,
    }
    monkeypatch.setattr(test_build, 'listed_releases', lambda _repo: [release])
    return release


@pytest.mark.parametrize('body', [BODY, BODY.replace('\u2795 Added', 'Added'), LEGACY_BODY])
def test_a_matching_public_pre_release_is_reused(tmp_path, release, body):
    assert test_build.publication_notes(COMMIT) == BODY
    release['body'] = body
    assert test_build.published(VERSION, COMMIT, tmp_path)
    assert not test_build.published('26.18.2', COMMIT, tmp_path)


@pytest.mark.parametrize('change', ['source', 'draft', 'stable', 'missing', 'extra', 'digest'])
def test_a_changed_release_cannot_resume_publication(tmp_path, release, change):
    if change == 'source':
        release['body'] = 'Build from a different source'
    elif change == 'draft':
        release['draft'] = True
    elif change == 'stable':
        release['prerelease'] = False
    elif change == 'missing':
        release['assets'].pop()
    elif change == 'extra':
        release['assets'].append({'name': 'unqualified.zip'})
    else:
        release['assets'][0]['digest'] = None
    with pytest.raises(ValueError, match='test build'):
        test_build.published(VERSION, COMMIT, tmp_path)


def test_platform_handoff_does_not_take_unrelated_root_entries(tmp_path):
    root = tmp_path / 'testing'
    for platform in test_build.INSTALLER_PLATFORMS:
        (root / platform).mkdir(parents=True)
        (root / platform / 'Updates.xml').write_text('<Updates/>')
    test_build.require_platforms(tmp_path)
    (root / 'feed.json').write_text('{}')
    with pytest.raises(ValueError, match='all platforms'):
        test_build.require_platforms(tmp_path)
