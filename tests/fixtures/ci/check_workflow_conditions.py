"""Public checks for workflow predecessor outputs and trusted runner routing."""

from pathlib import Path

import pytest

from tests.fixtures.e09_t75_workflow import (
    MACOS_PLAN,
    active,
    crysta_macos_host,
    expression_value,
    load_workflow,
)

WORKFLOWS = Path(__file__).resolve().parents[3] / '.github/workflows'
CI = load_workflow(WORKFLOWS / 'ci.yml')['jobs']
CRYSTA = load_workflow(WORKFLOWS / 'crysta.yml')['jobs']


@pytest.mark.parametrize('event', ['push', 'pull_request', 'workflow_dispatch'])
def test_full_checks_run_after_the_changes_plan(event):
    assert active(CI['lint'], event)
    assert active(CI['motif-check'], event)
    assert active(CI['report'], event)


@pytest.mark.parametrize('job', ['lint', 'motif-check'])
def test_nightly_stand_down_blocks_normal_jobs(job):
    assert not active(CI[job], 'schedule', outputs={('macos-plan', 'nightly_run'): 'false'})


def test_replay_route_uses_the_changes_plan():
    assert not active(CI['replay-app'], 'workflow_dispatch')
    assert active(CI['replay-app'], 'workflow_dispatch', replay_app_from='123/1')
    assert not active(CI['lint'], 'workflow_dispatch', replay_app_from='123/1')
    assert active(CI['report'], 'workflow_dispatch', replay_app_from='123/1')
    assert not active(CI['replay-app'], 'push', replay_app_from='123/1')


def test_report_remains_reachable_after_a_nightly_stand_down():
    assert active(CI['report'], 'schedule', outputs={('macos-plan', 'nightly_run'): 'false'})


def test_changes_publishes_all_named_macos_outputs():
    outputs = CI['changes']['outputs']
    for name, step_output in MACOS_PLAN.items():
        assert outputs[name] == f'${{{{ steps.macos-plan.outputs.{step_output} }}}}'


@pytest.mark.parametrize(
    ('job', 'output'),
    [
        ('sdk-macos', 'build'),
        ('build-macos', 'build'),
        ('test-macos', 'app'),
        ('moc-macos', 'static'),
        ('static-macos', 'static'),
    ],
)
def test_macos_reuse_uses_each_preceding_output(job, output):
    assert active(CI[job], 'push')
    assert not active(CI[job], 'push', outputs={('macos-plan', output): 'false'})


def test_macos_report_uses_the_app_receipt():
    report = CI['report-macos']
    step = next(s for s in report['steps'] if s.get('name') == 'C++ unit tests')
    for outcome in ('true', 'false'):
        macos_app = expression_value(
            report['env']['MACOS_APP'],
            'push',
            states={'changes': 'success'},
            outputs={('macos-plan', 'app'): outcome},
        )
        expected = outcome == 'true'
        assert active(step, 'push', bindings={'env.MACOS_APP': macos_app}) is expected


def test_undelivered_and_unknown_outputs_remain_distinct():
    assert not active(CI['lint'], 'push', states={'changes': 'failure'})
    assert active(CI['report'], 'push', states={'changes': 'failure'})
    with pytest.raises(AssertionError, match='preceding outputs'):
        active({'if': "needs.changes.outputs.nightly_run != 'false'"}, 'push')
    with pytest.raises(AssertionError, match='preceding outputs'):
        active({'needs': 'changes', 'if': "needs.changes.outputs.unknown == ''"}, 'push')


def test_opted_in_mac_mini_still_requires_a_trusted_branch_event():
    assert crysta_macos_host(CRYSTA['full-macos']['runs-on']) == 'macos-15'
