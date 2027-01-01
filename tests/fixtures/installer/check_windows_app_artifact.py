# SPDX-License-Identifier: BSD-3-Clause
"""Verify that Windows app shards require the exact same-run executable set."""

import json
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'tools' / 'ci'))
import windows_app_artifact as artifact


@pytest.fixture
def packed(tmp_path, monkeypatch):
    observed = {
        'run': '17',
        'workspace': 'D:/a/edi/edi',
        'source': 'a' * 40,
        'tree': 'b' * 40,
        'version': 'v26.20-12-gaaaaaaa',
        'installer_lock_sha256': 'c' * 64,
        'packages': ['qt6-main-6.11.2-build.json'],
        'crysta_sha': 'd' * 40,
        'crysta_sdk_sha256': 'e' * 64,
        'crysta_library_sha256': 'f' * 64,
    }
    monkeypatch.setattr(
        artifact, 'identity', lambda _sdk, attempt: observed | {'attempt': attempt}
    )
    monkeypatch.setenv('GITHUB_RUN_ATTEMPT', '1')
    monkeypatch.setenv('GITHUB_OUTPUT', str(tmp_path / 'output'))
    source, bundle = tmp_path / 'build', tmp_path / 'cache'
    for name in artifact.PROGRAMS:
        path = source / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(name.encode())
    artifact.pack(source, bundle, tmp_path / 'sdk')
    assert (tmp_path / 'output').read_text(encoding='utf-8') == 'app_attempt=1\n'
    return bundle


def test_restores_all_programs_in_the_original_layout(packed, tmp_path):
    target = tmp_path / 'restored'
    artifact.restore(packed, target, tmp_path / 'sdk', '1')
    assert artifact.program_digests(target) == artifact.program_digests(packed)


def test_restores_after_a_release_tag_was_set(packed, tmp_path, monkeypatch):
    observed = artifact.identity
    monkeypatch.setattr(
        artifact,
        'identity',
        lambda sdk, attempt: observed(sdk, attempt) | {'version': 'v26.20.2-3-gaaaaaaa'},
    )
    target = tmp_path / 'restored'
    artifact.restore(packed, target, tmp_path / 'sdk', '1')
    assert artifact.program_digests(target) == artifact.program_digests(packed)


@pytest.mark.parametrize(
    'field',
    [
        'run',
        'attempt',
        'workspace',
        'source',
        'tree',
        'installer_lock_sha256',
        'packages',
        'crysta_sha',
        'crysta_sdk_sha256',
        'crysta_library_sha256',
    ],
)
def test_refuses_foreign_identity_before_restoring(packed, tmp_path, field):
    manifest = packed / artifact.MANIFEST
    data = json.loads(manifest.read_text(encoding='utf-8'))
    data[field] = 'different'
    manifest.write_text(json.dumps(data), encoding='utf-8')
    target = tmp_path / 'restored'
    with pytest.raises(ValueError, match=field):
        artifact.restore(packed, target, tmp_path / 'sdk', '1')
    assert not target.exists()


@pytest.mark.parametrize('missing', [False, True])
def test_refuses_changed_or_missing_runner_before_restoring(packed, tmp_path, missing):
    runner = packed / 'app/edi_app_tests.exe'
    if missing:
        runner.unlink()
    else:
        runner.write_bytes(b'changed')
    target = tmp_path / 'restored'
    with pytest.raises(ValueError, match=r'missing app/edi_app_tests\.exe|programs'):
        artifact.restore(packed, target, tmp_path / 'sdk', '1')
    assert not target.exists()
