# SPDX-License-Identifier: BSD-3-Clause
"""Preserve the producer's qualified assistant runtimes in desktop test shards."""

import json
import sys
import tarfile
from pathlib import Path
from types import SimpleNamespace

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'tools' / 'ci'))
import app_test_artifact as artifact

pytestmark = pytest.mark.skipif(sys.platform == 'win32', reason='requires POSIX executable modes')


@pytest.fixture(params=['linux', 'darwin'])
def build(request, tmp_path, monkeypatch):
    source, bundle = tmp_path / 'producer', tmp_path / 'bundle'
    commit = 'a' * 40
    monkeypatch.setattr(artifact, 'sys', SimpleNamespace(platform=request.param))
    monkeypatch.setattr(artifact, 'ROOT', source)
    monkeypatch.setattr(artifact, 'ARTIFACT', bundle)
    monkeypatch.setattr(
        artifact,
        'identity',
        lambda run, attempt: {'source': commit, 'run': run, 'attempt': attempt},
    )
    monkeypatch.setattr(artifact, 'fonts', tuple)
    runtime_files = {}
    for provider, base in artifact.runtime_bases().items():
        stage = f'{base}/runtime-{"f" * 64}'
        receipt, executable = artifact.RUNTIME_RECEIPTS[provider]
        runtime_files[f'{stage}/{receipt}'] = 0o644
        runtime_files[f'{stage}/{executable}'] = 0o755
    files = dict.fromkeys(artifact.PROGRAMS, 0o755) | dict.fromkeys(artifact.RECEIPTS, 0o644)
    files[f'{artifact.GUI_BASE}/EasyApplication/Gui/Elements/Button.qml'] = 0o644
    if request.param == 'linux':
        files[f'{artifact.DESKTOP}/bin/edi_app'] = 0o755
    for name, mode in (files | runtime_files).items():
        path = source / name
        path.parent.mkdir(parents=True, exist_ok=True)
        content = name
        if name == artifact.APP_HOST:
            content += f'\nedi-build-commit:{commit}\n'
        path.write_text(content, encoding='utf-8')
        path.chmod(mode)
    return source, bundle, runtime_files


def test_restores_runtime_receipts_and_executable_modes(build, tmp_path, monkeypatch):
    _, bundle, runtime_files = build
    artifact.pack('71', '1', observer=False)
    consumer = tmp_path / 'consumer'
    monkeypatch.setattr(artifact, 'ROOT', consumer)
    artifact.restore(bundle, '71', '1', observer=False)
    for name, mode in runtime_files.items():
        assert (consumer / name).read_text(encoding='utf-8') == name
        assert (consumer / name).stat().st_mode & 0o777 == mode


def seen_as(monkeypatch, **changed):
    """Let the restoring job observe other values than the packing one."""
    observed = artifact.identity
    monkeypatch.setattr(
        artifact, 'identity', lambda run, attempt: observed(run, attempt) | changed
    )


def test_restores_after_a_release_tag_was_set(build, tmp_path, monkeypatch):
    _, bundle, _ = build
    seen_as(monkeypatch, version='v26.20-12-gaaaaaaa')
    artifact.pack('71', '1', observer=False)
    consumer = tmp_path / 'consumer'
    monkeypatch.setattr(artifact, 'ROOT', consumer)
    seen_as(monkeypatch, version='v26.20.2-3-gaaaaaaa')
    artifact.restore(bundle, '71', '1', observer=False)
    assert (consumer / artifact.APP_HOST).is_file()
    record = json.loads((bundle / 'manifest.json').read_text(encoding='utf-8'))
    assert record['version'] == 'v26.20-12-gaaaaaaa'


@pytest.mark.parametrize('field', ['source', 'tree', 'lock', 'packages', 'crysta_sdk'])
def test_a_refusal_names_the_field_that_differs(build, tmp_path, monkeypatch, field):
    _, bundle, _ = build
    artifact.pack('71', '1', observer=False)
    consumer = tmp_path / 'consumer'
    monkeypatch.setattr(artifact, 'ROOT', consumer)
    seen_as(monkeypatch, **{field: 'different'})
    with pytest.raises(ValueError, match=f'differ from .*: {field}$'):
        artifact.restore(bundle, '71', '1', observer=False)
    assert not consumer.exists()


def test_carries_the_whole_gui_base(build, tmp_path, monkeypatch):
    source, bundle, _ = build
    artifact.pack('71', '1', observer=False)
    consumer = tmp_path / 'consumer'
    monkeypatch.setattr(artifact, 'ROOT', consumer)
    artifact.restore(bundle, '71', '1', observer=False)
    packed = [path.relative_to(source) for path in (source / artifact.GUI_BASE).rglob('*.qml')]
    assert packed
    for path in packed:
        assert (consumer / path).read_bytes() == (source / path).read_bytes()


def test_refuses_missing_producer_runtime(build):
    source, _, runtime_files = build
    for name in runtime_files:
        if artifact.runtime_member(name) == 'assistant-runtime':
            (source / name).unlink()
    with pytest.raises(ValueError, match='one qualified assistant-runtime publication'):
        artifact.pack('71', '1', observer=False)


def test_refuses_a_lost_runtime_executable_even_with_a_matching_payload_digest(
    build, tmp_path, monkeypatch
):
    _, bundle, _ = build
    artifact.pack('71', '1', observer=False)
    payload, edited = bundle / 'payload.tar', bundle / 'edited.tar'
    with tarfile.open(payload) as original, tarfile.open(edited, 'w') as archive:
        for member in original.getmembers():
            if not member.name.endswith('/bin/codex-app-server'):
                archive.addfile(member, original.extractfile(member))
    edited.replace(payload)
    manifest = bundle / 'manifest.json'
    record = json.loads(manifest.read_text(encoding='utf-8'))
    record['digest'] = artifact.sha256(payload)
    manifest.write_text(json.dumps(record), encoding='utf-8')
    consumer = tmp_path / 'consumer'
    monkeypatch.setattr(artifact, 'ROOT', consumer)
    with pytest.raises(ValueError, match='missing the assistant-runtime receipt or executable'):
        artifact.restore(bundle, '71', '1', observer=False)
    assert not consumer.exists()
