"""Public checks for workflow predecessor outputs and trusted runner routing."""

from pathlib import Path

import pytest

from tests.fixtures.e09_t75_workflow import active, ci_route, crysta_macos_host, load_workflow

WORKFLOWS = Path(__file__).resolve().parents[3] / '.github/workflows'
CI = load_workflow(WORKFLOWS / 'ci.yml')['jobs']
CRYSTA = load_workflow(WORKFLOWS / 'crysta.yml')['jobs']


@pytest.mark.parametrize(
    ('event', 'base'), [('push', ''), ('pull_request', 'main'), ('workflow_dispatch', '')]
)
def test_full_checks_run_after_the_changes_plan(event, base):
    route = ci_route(CI, event, base)
    assert active(CI['lint'], event, **route)
    assert active(CI['motif-check'], event, **route)
    assert active(CI['report'], event, **route)


def test_replay_route_uses_the_changes_plan():
    event = 'workflow_dispatch'
    default = ci_route(CI, event)
    replay = ci_route(CI, event, bindings={'inputs.replay_app_from': '123/1'})
    assert CI['replay-app']['name'] == 'replay · ${{ matrix.platform }}'
    assert not active(CI['replay-app'], event, **default)
    assert active(CI['replay-app'], event, **replay)
    assert active(CI['cli-native'], event, **replay)
    assert not active(CI['lint'], event, **replay)
    assert not active(CI['motif-check'], event, **replay)
    assert active(CI['report'], event, **replay)
    assert not active(CI['replay-app'], 'push', **ci_route(CI, 'push'))


def test_changes_publishes_cadence_and_fast_groups():
    outputs = CI['changes']['outputs']
    assert outputs['mode'] == '${{ steps.cadence.outputs.mode }}'
    for group in ('core', 'cli', 'app', 'lessons'):
        assert outputs[f'fast_{group}'] == '${{ steps.fast-inputs.outputs.' + group + ' }}'
    assert outputs['fast_crysta'] == '${{ steps.fast-crysta.outputs.run }}'


@pytest.mark.parametrize('job', ['sdk-macos', 'moc-macos', 'static-macos', 'report-macos'])
def test_macos_reachable_only_on_full_native_routes(job):
    assert active(CI[job], 'push', **ci_route(CI, 'push'))
    assert not active(CI[job], 'push', **ci_route(CI, 'push', ref='refs/heads/dev'))
    assert not active(
        CI[job],
        'workflow_dispatch',
        **ci_route(CI, 'workflow_dispatch', bindings={'inputs.replay_app_from': '123/1'}),
    )


def test_macos_test_uses_its_build_result():
    route = ci_route(CI, 'push')
    assert active(CI['test-macos'], 'push', **route)
    assert not active(CI['test-macos'], 'push', states={'build-macos': 'skipped'}, **route)
    report = CI['report-macos']
    step = next(s for s in report['steps'] if s.get('name') == 'C++ unit tests')
    assert active(step, 'push', **route)


@pytest.mark.parametrize('selected', [True, False])
def test_fast_checks_use_the_declared_predecessor_receipts(selected):
    event, ref = 'push', 'refs/heads/dev'
    outputs = {
        ('cadence', 'mode'): 'fast',
        ('fast-inputs', 'core'): str(selected).lower(),
        ('fast-inputs', 'cli'): 'false',
        ('fast-crysta', 'run'): str(selected).lower(),
    }
    assert active(CI['lint'], event, ref, outputs=outputs)
    assert active(CI['test-linux'], event, ref, outputs=outputs) is selected
    assert active(CI['crysta'], event, ref, outputs=outputs) is selected
    assert not active(CI['build-webassembly'], event, ref, outputs=outputs)
    assert not active(CI['notebooks'], event, ref, outputs=outputs)


@pytest.mark.parametrize('mode', ['fast', 'full'])
def test_qml_shard_checks_follow_app_transfer(mode):
    build = next(step for step in CI['build-linux']['steps'] if step.get('id') == 'app-lint')
    shard = {step.get('id', step.get('name')): step for step in CI['test-linux']['steps']}
    outputs = {
        ('apphost', 'outcome'): 'success',
        ('inputs', 'run'): 'true',
        ('shard', 'app'): 'true',
        ('shard', 'qml'): 'true',
    }
    bindings = {'needs.changes.outputs.mode': mode, 'runner.os': 'Linux'}
    assert active(build, 'push', outputs=outputs, bindings=bindings)
    for check in (
        'app-artifact',
        "qmllint over edi's QML (zero warnings)",
        'qmlformat changes nothing',
    ):
        assert active(shard[check], 'push', outputs=outputs, bindings=bindings) is (mode == 'full')


def test_undelivered_and_unknown_outputs_remain_distinct():
    assert not active(CI['lint'], 'push', states={'changes': 'failure'})
    with pytest.raises(AssertionError, match='preceding outputs'):
        active(CI['lint'], 'push')
    assert active(CI['report'], 'push', states={'changes': 'failure'})
    with pytest.raises(AssertionError, match='preceding outputs'):
        active({'if': "needs.changes.outputs.mode == 'fast'"}, 'push')
    with pytest.raises(AssertionError, match='preceding outputs'):
        active({'needs': 'changes', 'if': "needs.changes.outputs.unknown == ''"}, 'push')


def test_opted_in_mac_mini_still_requires_a_trusted_branch_event():
    assert crysta_macos_host(CRYSTA['full-macos']['runs-on']) == 'macos-15'
