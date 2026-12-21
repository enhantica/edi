"""Checks of the runner and time-limit rules in tools/ci/ci_shape.py."""

import copy
import json

import pytest

from tools.ci import ci_shape

WORKFLOWS = ci_shape.read_workflows(ci_shape.WORKFLOWS)
SDK = WORKFLOWS['crysta-sdk.yml']


def sdk(old='', new=''):
    """crysta-sdk.yml with one change to the step that prints the build matrix."""
    changed = copy.deepcopy(SDK)
    step = next(s for s in changed['jobs']['resolve']['steps'] if s.get('id') == 'build')
    assert old in step['run']
    step['run'] = step['run'].replace(old, new) if old else step['run']
    return changed


def test_sdk_runners_come_from_the_rows_the_step_prints():
    build = SDK['jobs']['build']
    runners = ci_shape.matrix_runners(SDK, build, 'runner')
    assert set(runners) == {'ubuntu-24.04', 'macos-15', 'windows-2022'}
    assert ci_shape.runner_problems('crysta-sdk.yml', SDK) == []


@pytest.mark.parametrize(
    ('old', 'new'),
    [
        ('macos-15', 'self-hosted'),
        # The hosted name stays in the script, but the printed row has another machine.
        ("linux='{", 'old=\'{"runner":"ubuntu-24.04"}\'\nlinux=\'{"runner":"own","x":"y"}\' #'),
        ('\\"runner\\":\\"macos-15\\"', '\\"machine\\":\\"macos-15\\"'),
        ('\\"macos-15\\"', '\\"$RUNNER_CHOICE\\"'),
        ('build=[$linux]', 'other=[$linux]'),
        ('build=[$linux]', 'build=$linux'),
    ],
    ids=['self-hosted', 'unused-label', 'no-runner', 'unset-variable', 'no-output', 'not-a-list'],
)
def test_a_changed_sdk_matrix_is_refused(old, new):
    (problem,) = ci_shape.runner_problems('crysta-sdk.yml', sdk(old, new))
    assert problem.startswith('crysta-sdk.yml: build must run on a GitHub-hosted runner')


def test_the_named_output_is_the_one_read():
    changed = sdk()
    changed['jobs']['resolve']['outputs']['build'] = '${{ steps.recipe.outputs.sha }}'
    assert ci_shape.runner_problems('crysta-sdk.yml', changed)
    changed['jobs']['resolve']['outputs']['build'] = '${{ vars.SDK_BUILD }}'
    assert ci_shape.runner_problems('crysta-sdk.yml', changed)


def test_a_repository_variable_cannot_feed_the_matrix_step():
    changed = sdk()
    step = next(s for s in changed['jobs']['resolve']['steps'] if s.get('id') == 'build')
    step['env']['EXTRA'] = '${{ vars.MACHINE }}'
    assert ci_shape.runner_problems('crysta-sdk.yml', changed)


@pytest.mark.parametrize(
    ('entry', 'limit'),
    [
        ({'measured': {'x.yml/job': {'minutes': 36.3}}}, 55),
        ({'measured': {'x.yml/job': {'minutes': 20}}}, 30),
        ({'measured': {'x.yml/job': {'minutes': 0.08}}}, 5),
        ({'measured': {'x.yml/job': {'minutes': 3.6}}}, 6),
        ({'waits': {'x.yml/job': {'limit': 250, 'why': 'waits'}}}, 250),
        ({'unmeasured': {'x.yml/job': {'limit': 120, 'why': 'no run'}}}, 120),
    ],
    ids=['rounded-up', 'whole', 'floor', 'above-floor', 'waits', 'unmeasured'],
)
def test_a_limit_may_reach_its_cap_and_no_further(tmp_path, monkeypatch, entry, limit):
    table = tmp_path / 'durations.json'
    table.write_text(json.dumps({'measured': {}, 'waits': {}, 'unmeasured': {}, **entry}))
    monkeypatch.setattr(ci_shape, 'DURATIONS', table)
    job = {'runs-on': 'ubuntu-24.04', 'timeout-minutes': limit}
    assert ci_shape.runner_timeouts('x.yml', {'jobs': {'job': job}}) == []
    job['timeout-minutes'] = limit + 1
    assert len(ci_shape.runner_timeouts('x.yml', {'jobs': {'job': job}})) == 1


def test_a_job_without_an_entry_is_refused():
    job = {'runs-on': 'ubuntu-24.04', 'timeout-minutes': 5}
    (problem,) = ci_shape.runner_timeouts('x.yml', {'jobs': {'new': job}})
    assert 'x.yml/new has no measured duration' in problem
