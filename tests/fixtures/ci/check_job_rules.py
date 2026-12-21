"""Checks of the runner and time-limit rules in tools/ci/ci_shape.py."""

import copy
import json

import pytest

from tools.ci import ci_shape

WORKFLOWS = ci_shape.read_workflows(ci_shape.WORKFLOWS)
SDK = WORKFLOWS['crysta-sdk.yml']


def sdk(old='', new='', include=None):
    """crysta-sdk.yml with a changed row script or another build matrix."""
    changed = copy.deepcopy(SDK)
    step = next(s for s in changed['jobs']['resolve']['steps'] if s.get('id') == 'build')
    assert old in step['run']
    step['run'] = step['run'].replace(old, new) if old else step['run']
    if include:
        changed['jobs']['build']['strategy']['matrix']['include'] = include
    return changed


def refused(workflow):
    problems = ci_shape.runner_problems('crysta-sdk.yml', workflow)
    start = 'crysta-sdk.yml: build must run on a GitHub-hosted runner'
    return len(problems) == 1 and problems[0].startswith(start)


def test_sdk_runners_are_the_rows_the_step_writes():
    runners = ci_shape.matrix_runners(SDK, SDK['jobs']['build'], 'runner')
    assert set(runners) == {'ubuntu-24.04', 'macos-15', 'windows-2022'}
    assert ci_shape.runner_problems('crysta-sdk.yml', SDK) == []


@pytest.mark.parametrize(
    ('old', 'new'),
    [
        ('"macos-15"', '"self-hosted"'),
        ('"runner":"macos-15"', '"machine":"macos-15"'),
        ('"macos-15"', '"${{ vars.MACHINE }}"'),
        ("echo 'build=[", "echo 'other=["),
        ("echo 'build=[", "rows=own; echo 'build=["),
        ("'compile=[]'", '"build=$ROWS"'),
        ('fi\n', 'fi\npython3 rows.py >> "$GITHUB_OUTPUT"\n'),
    ],
    ids=['self-hosted', 'no-runner', 'expression', 'no-output', 'command', 'variable', 'program'],
)
def test_changed_sdk_rows_are_refused(old, new):
    assert refused(sdk(old, new))


def test_reading_the_rows_runs_nothing(tmp_path):
    marker = tmp_path / 'ran'
    assert refused(sdk('fi\n', f'fi\ntouch {marker}\n'))
    assert not marker.exists()


@pytest.mark.parametrize('source', ['steps.recipe.outputs.sha', 'vars.SDK_BUILD'])
def test_the_named_output_is_the_one_read(source):
    changed = sdk()
    changed['jobs']['resolve']['outputs']['build'] = f'${{{{ {source} }}}}'
    assert refused(changed)


HOSTED = '[{"runner":"macos-15"}]'


@pytest.mark.parametrize(
    'include',
    [
        f"${{{{ fromJSON(needs.resolve.outputs.build || '{HOSTED}') }}}}",
        f"${{{{ fromJSON(inputs.linux-only && needs.x.outputs.y || '{HOSTED}') }}}}",
        f"${{{{ fromJSON(inputs.linux-only && '{HOSTED}' || vars.SDK_BUILD) }}}}",
        f'${{{{ fromJSON(inputs.linux-only && \'{HOSTED}\' || \'[{{"runner":"own"}}]\') }}}}',
        f'${{{{ fromJSON(inputs.linux-only && \'{HOSTED}\' || \'[{{"platform":"x"}}]\') }}}}',
        "${{ fromJSON('[]') }}",
    ],
    ids=['output-or', 'output-and', 'variable', 'own-machine', 'no-runner', 'no-rows'],
)
def test_an_inline_matrix_not_written_as_hosted_rows_is_refused(include):
    assert refused(sdk(include=include))


def test_a_runner_axis_beside_added_rows_is_read_too():
    job = {'runs-on': '${{ matrix.runner }}'}
    for axis, count in ((['macos-15'], 0), (['self-hosted'], 1), ('${{ vars.RUNNERS }}', 1)):
        matrix = {'runner': axis, 'include': [{'runner': 'ubuntu-24.04'}]}
        workflow = {'jobs': {'job': {**job, 'strategy': {'matrix': matrix}}}}
        assert len(ci_shape.runner_problems('x.yml', workflow)) == count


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
