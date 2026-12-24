"""Known failures retain their pytest identity and expire within thirty days."""

import os
import subprocess
import sys
from datetime import UTC, date, datetime, timedelta
from pathlib import Path

import pytest

from tests.fixtures.e09_t75_workflow import active, ci_route, expression_value, load_workflow
from tests.fixtures.native_process import environment_bash
from tools.ci.known_reds import read

ROOT = Path(__file__).resolve().parents[3]
CASES = """import pytest

@pytest.fixture
def setup():
    raise RuntimeError('setup failed')

@pytest.mark.parametrize('value', ['old', 'new'])
def test_calls(value):
    assert False, value

def test_setup(setup):
    pass
"""


def entry(node, expiry=None):
    expiry = expiry or datetime.now(UTC).date() + timedelta(days=10)
    return (
        f'[[test]]\nnodeid="{node}"\nowner="Simulation"\n'
        f'reason="Existing failure in the fixture"\nexpires={expiry}\n'
        'platforms=["Linux"]\nissue="pending-fixture"\n'
    )


@pytest.mark.parametrize(
    ('nodes', 'selected', 'plugin', 'exitcode', 'reports', 'runner'),
    [
        (['test_calls[old]'], 'test_calls[old]', True, 0, True, 'Linux'),
        (['test_calls[old]'], 'test_calls', True, 1, True, 'Linux'),
        (['test_calls'], 'test_calls[old]', True, 1, False, 'Linux'),
        (['test_setup'], 'test_setup', True, 1, False, 'Linux'),
        (['test_calls[old]'], 'test_calls[old]', False, 1, False, 'Linux'),
        (['test_calls[old]'], 'test_calls[old]', True, 1, False, 'macOS'),
    ],
)
def test_registry_normalizes_only_exact_known_call_failures(
    tmp_path, nodes, selected, plugin, exitcode, reports, runner
):
    test_dir = tmp_path / 'tests'
    test_dir.mkdir()
    (test_dir / 'test_control.py').write_text(CASES)
    registry = ROOT / 'tools/ci/known_reds.py'
    (tmp_path / 'known_reds.py').write_text(registry.read_text())
    expiry = datetime.now(UTC).date() + timedelta(days=10)
    (tmp_path / 'known-reds.toml').write_text(
        ''.join(
            entry(f'tests/test_control.py::{node}', expiry)
            + 'error="AssertionError tests/test_control.py:9"\n'
            for node in nodes
        )
    )
    summary = tmp_path / 'summary'
    env = {
        **os.environ,
        'PYTEST_DISABLE_PLUGIN_AUTOLOAD': '1',
        'GITHUB_STEP_SUMMARY': str(summary),
        'RUNNER_OS': runner,
        'GITHUB_JOB': 'test-desktop',
    }
    for key in ('PYTEST_ADDOPTS', 'PYTEST_PLUGINS'):
        env.pop(key, None)
    if plugin:
        env['PYTEST_PLUGINS'] = 'known_reds'
    result = subprocess.run(
        [sys.executable, '-m', 'pytest', '-q', f'tests/test_control.py::{selected}'],
        cwd=tmp_path,
        env=env,
        text=True,
        capture_output=True,
        check=False,
        timeout=10,
    )
    assert result.returncode == exitcode, (
        f'Known reds must preserve pytest outcomes: {result.stdout}{result.stderr}'
    )
    assert ('KNOWN RED: ' in result.stdout) is reports, (
        'Known call failures must remain visible alongside normal pytest output'
    )
    assert summary.exists() is reports, 'Only observed known calls enter the Actions summary'
    if reports:
        assert f'Simulation, expires {expiry}' in summary.read_text(), (
            'The summary identifies the owner and expiry of the observed failure'
        )


@pytest.mark.parametrize('expiry', ['2026-12-05', '2026-12-06'])
def test_expired_entries_leave_only_the_others_in_force(tmp_path, expiry):
    registry = tmp_path / 'known-reds.toml'
    ended, active = (f'tests/test_control.py::test_calls[{value}]' for value in ('old', 'new'))
    registry.write_text(entry(ended, expiry) + entry(active, '2026-12-07'))
    assert set(read(registry, today=date(2026, 12, 6))) == {active}, (
        'From its expiry date an entry excuses nothing, and the other entries still hold'
    )


@pytest.mark.parametrize(('days', 'accepted'), [(30, True), (31, False)])
def test_known_red_expiry_has_a_thirty_day_limit(tmp_path, days, accepted):
    today = date(2026, 12, 6)
    registry = tmp_path / 'known-reds.toml'
    node = 'tests/test_control.py::test_calls[old]'
    registry.write_text(entry(node, today + timedelta(days=days)))
    if accepted:
        assert node in read(registry, today=today), 'An expiry exactly thirty days away is valid'
    else:
        with pytest.raises(ValueError, match='over 30 days ahead'):
            read(registry, today=today)


def test_entries_without_platforms_refuse_before_test_selection(tmp_path):
    registry = tmp_path / 'known-reds.toml'
    text = entry('tests/test_control.py::test_calls[old]')
    registry.write_text(text.replace('platforms=["Linux"]\n', ''))
    with pytest.raises(ValueError, match='needs nodeid, owner, reason, expires and platforms'):
        read(registry, today=date(2026, 12, 6))


@pytest.mark.parametrize(
    ('event', 'base', 'ref', 'inputs', 'expected'),
    [
        ('push', '', 'refs/heads/dev', {}, True),
        ('push', '', 'refs/heads/main', {}, True),
        ('pull_request', 'dev', None, {}, True),
        ('pull_request', 'main', None, {}, True),
        ('workflow_dispatch', '', 'refs/heads/dev', {'inputs.scheduled': True}, True),
        ('workflow_dispatch', '', 'refs/heads/dev', {}, True),
        ('workflow_dispatch', '', 'refs/heads/next-release', {'inputs.release': True}, True),
        ('workflow_dispatch', '', 'refs/heads/dev', {'inputs.replay_app_from': '123'}, False),
    ],
)
def test_trusted_ci_routes_load_the_registry_except_focused_replay(
    event, base, ref, inputs, expected
):
    workflow = load_workflow(ROOT / '.github/workflows/ci.yml')
    route = ci_route(workflow['jobs'], event, base, ref=ref, bindings=inputs)
    plugin = expression_value(workflow['env']['PYTEST_PLUGINS'], event, **route)
    assert plugin == ('tools.ci.known_reds' if expected else ''), (
        'Trusted CI routes, including release candidates, use the same known-red list'
    )


@pytest.mark.parametrize(
    ('base', 'head', 'fork', 'qualified'),
    [
        ('main', 'dev', False, True),
        ('main', 'topic', False, False),
        ('dev', 'topic', False, False),
        ('main', 'dev', True, False),
    ],
)
def test_installers_only_qualify_the_trusted_release_pull_request(base, head, fork, qualified):
    workflow = load_workflow(ROOT / '.github/workflows/installers.yml')
    assert workflow.get('on', workflow.get(True))['pull_request'] == {
        'branches': ['main'],
        'types': ['ready_for_review'],
    }, 'Installer pull requests target the protected release branch'
    reached = expression_value(
        workflow['jobs']['pin']['if'],
        'pull_request',
        base_ref=base,
        head_ref=head,
        fork=fork,
        bindings={'inputs.verify_published_preview': ''},
    )
    assert reached is qualified, 'Only a trusted dev-to-main pull request can qualify installers'


def test_fast_gate_requires_a_real_selected_result(tmp_path):
    workflow = load_workflow(ROOT / '.github/workflows/ci.yml')
    gate = workflow['jobs']['fast-gate']
    assert set(gate['needs']) == {
        'changes',
        'lint',
        'runtimes',
        'build-linux',
        'test-linux',
        'portable',
    }, (
        'The fast gate observes lint, the recorded runtimes, the Linux build, the portability '
        'matrix and the selected tests'
    )
    event = 'pull_request'
    route = ci_route(workflow['jobs'], event, 'dev')
    assert active(gate, event, states={'portable': 'failure'}, **route), (
        'The fast gate runs when a pull request fails a portability compile'
    )
    step = next(
        step
        for step in gate['steps']
        if step['name'] == 'The Linux build and selected tests passed'
    )
    for core, cli in ((False, False), (True, False), (False, True)):
        expected = 'success' if core or cli else 'skipped'
        unexpected = 'skipped' if expected == 'success' else 'success'
        for tests, portable, runtimes in (
            (expected, 'success', 'success'),
            ('failure', 'success', 'success'),
            (unexpected, 'success', 'success'),
            (expected, 'failure', 'success'),
            (expected, 'skipped', 'success'),
            (expected, 'cancelled', 'success'),
            (expected, 'success', 'failure'),
            (expected, 'success', 'skipped'),
            (expected, 'success', 'cancelled'),
        ):
            states = {
                'lint': 'success',
                'runtimes': runtimes,
                'build-linux': 'success',
                'test-linux': tests,
                'portable': portable,
            }
            bindings = {
                'needs.changes.outputs.fast_core': str(core).lower(),
                'needs.changes.outputs.fast_cli': str(cli).lower(),
            }
            env = {
                key: expression_value(value, event, states=states, bindings=bindings)
                for key, value in step['env'].items()
            }
            result = subprocess.run(
                [environment_bash(), '-eu', '-c', step['run']],
                cwd=tmp_path,
                env={**os.environ, **env},
                capture_output=True,
                check=False,
                timeout=5,
            )
            accepted = (tests, portable, runtimes) == (expected, 'success', 'success')
            assert (result.returncode == 0) is accepted, (
                'The fast gate requires the due Linux test result, a green portability matrix '
                'and recorded runtimes'
            )
