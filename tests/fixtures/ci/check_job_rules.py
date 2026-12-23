"""Checks of the runner and time-limit rules in tools/ci/ci_shape.py."""

import copy
import json

import pytest

from tools.ci import ci_shape

LINUX = '[{"runner":"ubuntu-24.04"}]'
MACOS = '[{"runner":"macos-15"}]'
ROWS = 'needs.resolve.outputs.build'
# A called workflow whose caller chooses between two written lists of rows.
SDK = {
    'on': {'workflow_call': {'inputs': {'linux-only': {'type': 'boolean'}}}},
    'jobs': {
        'resolve': {
            'runs-on': 'ubuntu-24.04',
            'outputs': {'build': f"${{{{ inputs.linux-only && '{LINUX}' || '{MACOS}' }}}}"},
        },
        'build': {
            'needs': 'resolve',
            'runs-on': '${{ matrix.runner }}',
            'strategy': {'matrix': {'include': f'${{{{ fromJSON({ROWS}) }}}}'}},
        },
    },
}


def sdk(rows=None, include=None):
    """The workflow with other rows in the job output, or another build matrix."""
    changed = copy.deepcopy(SDK)
    if rows is not None:
        changed['jobs']['resolve']['outputs']['build'] = f'${{{{ {rows} }}}}'
    if include is not None:
        matrix = changed['jobs']['build']['strategy']['matrix']
        matrix['include'] = f'${{{{ fromJSON({include}) }}}}'
    return changed


def refused(workflow):
    problems = ci_shape.runner_problems('sdk.yml', workflow)
    start = 'sdk.yml: build must run on a GitHub-hosted runner'
    return len(problems) == 1 and problems[0].startswith(start)


def test_sdk_runners_are_the_rows_written_in_the_output():
    runners = ci_shape.matrix_runners(SDK, SDK['jobs']['build'], 'runner')
    assert set(runners) == {'ubuntu-24.04', 'macos-15'}
    assert ci_shape.runner_problems('sdk.yml', SDK) == []


@pytest.mark.parametrize('place', ['rows', 'include'])
@pytest.mark.parametrize(
    'text',
    [
        # One of the two choices has no rows of its own.
        f"inputs.linux-only && '{LINUX}'",
        f"inputs.linux-only && '{LINUX}' || ''",
        f"inputs.linux-only && '{LINUX}' || '[]'",
        f"inputs.linux-only && '{LINUX}' || steps.build.outputs.build",
        # Something other than a declared input chooses among hosted rows.
        f"vars.LINUX_ONLY && '{LINUX}' || '{MACOS}'",
        f"inputs.linux-only && vars.LINUX_ONLY && '{LINUX}' || '{MACOS}'",
        f"inputs.linux-onyl && '{LINUX}' || '{MACOS}'",
        f"github.ref == 'refs/heads/dev' && '{LINUX}' || '{MACOS}'",
        # A row has no runner, or another machine.
        f'inputs.linux-only && \'{LINUX}\' || \'[{{"platform":"x"}}]\'',
        f'inputs.linux-only && \'{LINUX}\' || \'[{{"runner":"self-hosted"}}]\'',
        f"inputs.linux-only && '{LINUX}' || '[\"macos-15\"]'",
        'vars.SDK_BUILD',
    ],
)
def test_other_sdk_rows_are_refused(place, text):
    assert not refused(sdk(**{place: f"inputs.linux-only && '{LINUX}' || '{MACOS}'"}))
    assert refused(sdk(**{place: text}))


def test_the_matrix_job_must_wait_for_the_job_whose_rows_it_reads():
    changed = sdk()
    changed['jobs']['build']['needs'] = []
    assert refused(changed)


@pytest.mark.parametrize(
    ('matrix', 'hosted'),
    [
        ({'runner': ['macos-15'], 'include': [{'runner': 'ubuntu-24.04'}]}, True),
        ({'runner': ['self-hosted'], 'include': [{'runner': 'ubuntu-24.04'}]}, False),
        ({'runner': '${{ vars.RUNNERS }}', 'include': [{'runner': 'ubuntu-24.04'}]}, False),
        # A row that fits a combination takes its runner; a new combination needs its own.
        ({'runner': ['macos-15'], 'os': ['a'], 'include': [{'os': 'a', 'x': 1}]}, True),
        ({'runner': ['macos-15'], 'os': ['a'], 'include': [{'os': 'b'}]}, False),
        ({'runner': ['macos-15'], 'os': ['a'], 'include': [{'os': 'b', 'runner': 'own'}]}, False),
        (
            {
                'runner': ['macos-15'],
                'os': ['a', 'b'],
                'exclude': [{'os': 'b'}],
                'include': [{'os': 'b'}],
            },
            False,
        ),
    ],
    ids=['hosted', 'own-axis', 'variable-axis', 'joined', 'new', 'new-own', 'excluded'],
)
def test_a_runner_axis_and_its_added_rows_are_both_read(matrix, hosted):
    job = {'runs-on': '${{ matrix.runner }}', 'strategy': {'matrix': matrix}}
    assert (ci_shape.runner_problems('x.yml', {'jobs': {'job': job}}) == []) is hosted


def test_a_caller_cannot_choose_the_rows_with_a_repository_variable():
    call = {'uses': './.github/workflows/sdk.yml', 'with': {'linux-only': True}}
    assert ci_shape.runner_problems('x.yml', {'jobs': {'sdk': call}}) == []
    call['with']['linux-only'] = "${{ vars.LINUX_ONLY == 'true' }}"
    (problem,) = ci_shape.runner_problems('x.yml', {'jobs': {'sdk': call}})
    assert 'must not pass a repository variable as linux-only' in problem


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


def test_the_first_measurement_replaces_the_provisional_limit():
    table = {'waits': {}, 'measured': {}, 'unmeasured': {'x.yml/job': {'limit': 120}}}
    assert ci_shape.job_cap('x.yml/job', table) == 120
    table['measured']['x.yml/job'] = {'minutes': 20}
    assert ci_shape.job_cap('x.yml/job', table) == 30


def test_a_job_without_an_entry_is_refused():
    job = {'runs-on': 'ubuntu-24.04', 'timeout-minutes': 5}
    (problem,) = ci_shape.runner_timeouts('x.yml', {'jobs': {'new': job}})
    assert 'x.yml/new has no measured duration' in problem
