"""A source export uses the exact SDK tree and respects the producer lock."""

from __future__ import annotations

import json
import subprocess
import tomllib

import pytest

from tests.fixtures.native_process import environment_bash
from tests.integration.py import test_e09_t75_sdk_consumer as sdk
from tests.system.py.test_e09_t74_ci_crysta_resolution import RemoteFixture


def source_world(base, monkeypatch):
    history = base / 'history'
    history.mkdir(parents=True)
    remote = RemoteFixture(history)
    (remote.sibling / 'source.txt').write_text('independent source A\n')
    for folder, variable in [('web_parallel', 'SOURCE_PATHS'), ('web_simd', 'PATHS')]:
        builder = remote.sibling / 'tests/fixtures' / folder / 'build.py'
        builder.parent.mkdir(parents=True)
        builder.write_text(f'{variable} = ("source.txt",)\n')
    remote._git('add', '.')
    remote._git('commit', '-qm', 'Pinned source with receipt inputs')
    pin = remote._git('rev-parse', 'HEAD').strip()
    tree = remote._git('rev-parse', pin + '^{tree}').strip()
    remote._git('checkout', '--detach', remote.second)
    monkeypatch.setattr(sdk, 'SHA', pin)
    monkeypatch.setattr(sdk, 'TREE', tree)
    workspace = base / 'caller'
    workspace.mkdir()
    env, repo, _ = sdk.consumer(workspace, platform='linux-64', download=True, prepare_only=True)
    (workspace / 'bin/git').unlink()
    env.update(CRYSTA_SRC=str(remote.sibling), EDI_CORE_BUILD_LOCK_WAIT_S='0')
    env.pop('PYTEST_XDIST_WORKER', None)
    prefix = repo / 'build/crysta-prefix'
    manifest = prefix / 'share/crysta-sdk/manifest.json'
    manifest.parent.mkdir(parents=True)
    manifest.write_text(json.dumps({'source_tree': tree}))
    (prefix / '.crysta-sha').write_text(pin + '\n')
    source = repo / 'build/crysta-src'
    source.mkdir()
    (source / 'CRYSTA_SOURCE_SHA').write_text(remote.second + '\n')
    (source / 'source.txt').write_text('independent source B\n')
    (source / 'untracked-reader').write_text('owned in-progress source\n')
    (repo / 'CMakeLists.txt').write_text('project(fixture)\n')
    return remote, pin, env, repo, source


@pytest.mark.parametrize('caller', ['direct-source', 'sdk-task', 'core'])
def test_non_diagnostic_source_writers_reach_the_checkout_and_preserve_a_holder(
    tmp_path, monkeypatch, caller
):
    if caller == 'sdk-task':
        task = tomllib.loads((sdk.ROOT / 'pixi.toml').read_text())['tasks']['crysta-sdk']
        command = task if isinstance(task, str) else task['cmd']
    else:
        command = 'bash tools/ci/' + (
            'crysta-src.sh' if caller == 'direct-source' else 'core-build.sh'
        )
    for held in (False, True):
        remote, pin, env, repo, source = source_world(tmp_path / str(held), monkeypatch)
        assert 'CRYSTA_SDK_DIR' not in env, (
            ' review17 F3 the source route must not take the diagnostic early return'
        )
        if held:
            (repo / 'build/.core-build.lock.d').mkdir()
        result = subprocess.run(
            [environment_bash(), '-eu', '-c', command],
            cwd=repo,
            env=env,
            text=True,
            capture_output=True,
            timeout=3,
            check=False,
        )
        source_bytes = (source / 'source.txt').read_text()
        if held:
            assert result.returncode != 0, (
                ' review17 F3 a held producer refuses another source writer'
            )
            assert source_bytes == 'independent source B\n', (
                'A refused writer preserves the existing source export'
            )
            assert (source / 'untracked-reader').read_text() == 'owned in-progress source\n', (
                ' review17 F3 refusal precedes the destructive source clean'
            )
            assert (source / 'CRYSTA_SOURCE_SHA').read_text().strip() == remote.second, (
                ' review17 F3 refusal preserves the held source marker'
            )
        else:
            assert result.returncode == (91 if caller == 'core' else 0), (
                ' review17 F3 clean source and nested producer handoff must run: ' + result.stderr
            )
            assert source_bytes == 'independent source A\n', (
                'The export comes from the SDK pin even when the checkout is ahead'
            )
            receipt = json.loads((source / 'runner-source-objects.json').read_text())
            blob = remote._git('rev-parse', pin + ':source.txt').strip()
            assert receipt == {'source.txt': blob}, (
                'The source receipt names the exported file by its Git object at the pin'
            )
            assert not (source / '.git').exists(), 'The exported source contains no Git metadata'
            assert not (source / 'untracked-reader').exists(), (
                ' review17 F3 the positive control reaches the actual source clean'
            )
            assert (source / 'CRYSTA_SOURCE_SHA').read_text().strip() == pin, (
                ' review17 F3 the positive control writes the acquired source identity'
            )
