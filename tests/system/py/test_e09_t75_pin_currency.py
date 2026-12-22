"""The pinned commit feeds builds and independent crysta qualification."""

from __future__ import annotations

import shutil
import subprocess
from pathlib import Path

import pytest
import yaml

from tests.system.py.test_e09_t74_ci_crysta_resolution import RemoteFixture

ROOT = Path(__file__).resolve().parents[3]


def pin_text(sha):
    return f'[activation.env]\nCRYSTA_COMMIT = "{sha}"\n'


def currency_world(tmp_path, shape):
    build = RemoteFixture(tmp_path)
    shutil.copytree(ROOT / 'tools/ci', build.edi / 'tools/ci')
    # A candidate object and tag can exist without being an ancestor of main.
    build._git('checkout', '-qb', 'candidate', build.first)
    (build.sibling / 'candidate.txt').write_text('unlanded candidate bytes\n')
    build._git('add', 'candidate.txt')
    build._git('commit', '-qm', 'Candidate')
    candidate = build._git('rev-parse', 'HEAD').strip()
    build._git('checkout', '-q', 'main')
    # : a paired fixture has unlanded work, not just a branch at main.
    pin = candidate if shape == 'paired-current' else build.first
    if shape.startswith('unpaired-') and shape != 'unpaired-ancestor':
        pin = candidate
    build._git('tag', 'build-' + pin, pin)
    if shape.startswith('paired-'):
        build._git('branch', 'paired-topic', candidate)
    if shape == 'unpaired-squashed':
        tree = build._git('rev-parse', candidate + '^{tree}').strip()
        squash = build._git('commit-tree', tree, '-p', build.second, '-m', 'Landed tree').strip()
        build._git('update-ref', 'refs/heads/main', squash)
    (build.edi / 'pixi.toml').write_text(
        pin_text(pin if shape == 'unpaired-main-pin' else build.first)
    )
    for args in [
        ('init', '-q'),
        ('add', 'pixi.toml'),
        ('commit', '-qm', 'Edi main'),
        ('branch', '-M', 'main'),
    ]:
        subprocess.run(
            [
                build.git,
                '-C',
                str(build.edi),
                '-c',
                'user.name=Fixture',
                '-c',
                'user.email=fixture@example.invalid',
                *args,
            ],
            check=True,
            capture_output=True,
        )
    subprocess.run(
        [build.git, '-C', str(build.edi), 'remote', 'add', 'origin', str(build.edi)], check=True
    )
    (build.edi / 'pixi.toml').write_text(pin_text(pin))
    # Git's standard URL mapping substitutes only transport; all selection,
    # fetch, ancestry, tree and pin reads execute real production code.
    config = tmp_path / 'gitconfig'
    source = str(build.sibling if shape != 'lookup-error' else tmp_path / 'missing')
    config.write_text(
        f'[url "{source}"]\n'
        '  insteadOf = https://x-access-token:fixture-token@github.com/enhantica/crysta\n'
    )
    build.env.update(
        GIT_CONFIG_GLOBAL=str(config),
        GIT_CONFIG_NOSYSTEM='1',
        GITHUB_EVENT_NAME='pull_request',
        GITHUB_HEAD_REF='paired-topic',
        GITHUB_TOKEN='fixture-token',  # noqa: S106 — public, inert transport credential
        GITHUB_OUTPUT=str(tmp_path / 'outputs'),
    )
    return build, pin


@pytest.mark.parametrize(
    'shape',
    [
        'paired-current',
        'paired-stale',
        'unpaired-ancestor',
        'unpaired-unlanded',
        'unpaired-main-pin',
        'unpaired-squashed',
        'lookup-error',
    ],
)
def test_public_currency_boundary_and_pin_reader_have_distinct_obligations(tmp_path, shape):
    build, pin = currency_world(tmp_path, shape)
    observed = build.run('crysta-source.sh')
    assert observed.returncode == 0 and observed.stdout.strip() == pin, (
        ' seq42 changes must emit the committed pin even when freshness is red'
    )
    assert (tmp_path / 'outputs').read_text() == 'sha=' + pin + '\n', (
        ' seq42 the downstream build handoff carries exactly the selected pin'
    )
    (build.edi / 'pixi.toml').write_text(
        f'[target.linux-64.activation.env]\nCRYSTA_SDK_TAG = "build-{pin}"\n'
    )
    refused = build.run('crysta-source.sh')
    assert refused.returncode != 0 and not refused.stdout, (
        'Retired platform tags alone cannot select a build or qualification commit'
    )
    assert (tmp_path / 'outputs').read_text() == 'sha=' + pin + '\n', (
        'A refused selection must not publish a second output'
    )


def test_workflow_keeps_currency_required_without_blocking_build_selection():
    workflows = ROOT / '.github/workflows'
    jobs = yaml.safe_load((workflows / 'ci.yml').read_text())['jobs']
    pin_jobs = yaml.safe_load((workflows / 'crysta-pin.yml').read_text())['jobs']
    pin = pin_jobs['pin']
    select = next(step for step in pin['steps'] if step.get('id') == 'commit')
    assert 'tools/ci/crysta_sdk.py pins pixi.toml' in select['run'], (
        'Qualification defaults to the same committed pin as the build'
    )
    for job in ('crysta-sdk', 'crysta'):
        assert pin_jobs[job]['needs'] == 'pin' and pin_jobs[job]['with']['crysta-sha'] == (
            '${{ needs.pin.outputs.sha }}'
        ), 'Both qualification producers use the selected commit'
    qualification = pin_jobs['qualification']
    assert set(qualification['needs']) == {'pin', 'crysta-sdk', 'crysta'}, (
        'Qualification waits for both the SDK and the suite for the selected commit'
    )
    assert any(
        'tools/ci/qualification.py --commit "$SHA"' in step.get('run', '')
        for step in qualification['steps']
    ), 'Qualification proves outcomes at the selected commit'
    changes = jobs['changes']
    assert any(
        step.get('id') == 'crysta-source' and 'crysta-source.sh' in step.get('run', '')
        for step in changes['steps']
    ), 'The build independently reads the committed pin'
    assert changes['outputs']['crysta_sha'] == '${{ steps.crysta-source.outputs.sha }}', (
        'Downstream build jobs receive the independent pin reader output'
    )
