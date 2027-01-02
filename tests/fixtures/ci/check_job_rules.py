"""Checks of the runner and time-limit rules in tools/ci/ci_shape.py."""

import copy
import json
import sys
from pathlib import Path

import pytest

from tools.ci import ci_shape

sys.path.insert(0, str(Path(ci_shape.__file__).parent))

import ci_shard

WORKFLOWS = ci_shape.read_workflows(ci_shape.WORKFLOWS)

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


def test_each_limit_of_the_mac_tests_has_its_own_cap():
    workflow, _ = workflow_of('macOS')
    job = workflow['jobs']['test-macos']
    assert job['timeout-minutes'] == MAC_MINUTES, 'The Mac tests have one limit for each cadence'
    assert ci_shape.runner_timeouts('ci.yml', workflow) == [], 'Both limits are within their caps'
    for longer, key in (('240 || 31', 'test-macos'), ('241 || 30', 'test-macos · full')):
        job['timeout-minutes'] = MAC_MINUTES.replace('240 || 30', longer)
        (problem,) = ci_shape.runner_timeouts('ci.yml', workflow)
        assert f'ci.yml/{key}' in problem, f'A minute more is refused by name: {key}'


def test_a_job_without_an_entry_is_refused():
    job = {'runs-on': 'ubuntu-24.04', 'timeout-minutes': 5}
    (problem,) = ci_shape.runner_timeouts('x.yml', {'jobs': {'new': job}})
    assert 'x.yml/new has no measured duration' in problem


SYSTEMS = [
    ('Linux', 'night', 30),
    ('macOS', 'platform', 30),
    ('macOS', 'push', 240),
    ('Windows', 'night', 30),
    ('WebAssembly', 'night', 60),
]


# A full Mac run, with the assistant's interface, takes longer than the platform files alone.
MAC_MINUTES = "${{ needs.changes.outputs.macos_cadence == 'push' && 240 || 30 }}"


def planned_ends(monkeypatch, cadence, part, minutes):
    """Plan one part of this cadence to end at that minute, and every other at once."""
    plan = ci_shard.plan

    def ends(table, platform, asked):
        found = [0.0] * len(plan(table, platform, asked))
        if asked == cadence:
            found[part] = minutes * 60
        return found

    monkeypatch.setattr(ci_shard, 'ends', ends)


def workflow_of(platform):
    """ci.yml with the test job of this platform alone, and the table to match."""
    name = f'test-{platform.lower()}'
    table = ci_shard.table()
    table['shards'] = {platform: table['shards'][platform]}
    return {'jobs': {name: copy.deepcopy(WORKFLOWS['ci.yml']['jobs'][name])}}, table


def test_every_part_of_the_four_systems_ends_in_time():
    assert set(ci_shape.CADENCES) == set(ci_shard.table()['shards']), (
        'Each system with test parts names the full runs that are checked'
    )
    assert ci_shape.late_parts(WORKFLOWS['ci.yml'], ci_shard.table()) == [], (
        'No part of the committed plan ends too near its stop'
    )


@pytest.mark.parametrize(('platform', 'cadence', 'minutes'), SYSTEMS)
def test_a_part_that_ends_within_three_minutes_of_its_stop_is_refused(
    monkeypatch, platform, cadence, minutes
):
    workflow, table = workflow_of(platform)
    given = MAC_MINUTES if platform == 'macOS' else minutes
    assert workflow['jobs'][f'test-{platform.lower()}']['env']['JOB_MINUTES'] == given, (
        'The limit of each system is the one this test counts from'
    )
    # ADR-0147: tests stop 5 minutes before the job's limit, and a part ends 3 before that.
    last = minutes - 5 - 3
    planned_ends(monkeypatch, cadence, 0, last)
    assert ci_shape.late_parts(workflow, table) == [], 'Exactly three minutes are enough'
    planned_ends(monkeypatch, cadence, 0, last + 0.1)
    (problem,) = ci_shape.late_parts(workflow, table)
    assert problem.startswith(f'{platform} {cadence} part 1/'), 'The refusal names the part'
    assert f'{last + 0.1:.1f} minutes; its tests stop after {minutes - 5},' in problem, (
        'It gives the planned end and the stop'
    )


def test_a_part_with_a_single_case_has_the_three_minutes_of_grace(monkeypatch):
    workflow, table = workflow_of('Linux')
    parts = ci_shard.plan(table, 'Linux', 'night')
    single = [k for k, part in enumerate(parts) if part.get('long_app_node')]
    assert single == [108, 109], 'The two long app cases have the last parts of the night'
    for part in single:
        planned_ends(monkeypatch, 'night', part, 25)
        assert ci_shape.late_parts(workflow, table) == [], 'A single case may end at the stop'
        planned_ends(monkeypatch, 'night', part, 25.1)
        (problem,) = ci_shape.late_parts(workflow, table)
        assert parts[part]['long_app_node'] in problem, 'The refusal names the case'
        assert 'its tests stop after 28,' in problem, 'The stop of a single case is 3 later'
    planned_ends(monkeypatch, 'night', single[0] - 1, 25)
    assert len(ci_shape.late_parts(workflow, table)) == 1, 'The part before them has no grace'


@pytest.mark.parametrize(
    ('platform', 'unit'),
    [
        ('Linux', 'replay'),
        ('macOS', 'assistant_ui'),
        ('Windows', 'cpp_unit'),
        ('WebAssembly', 'browser_fits'),
    ],
)
def test_a_unit_that_takes_longer_makes_its_own_part_late(platform, unit):
    workflow, table = workflow_of(platform)
    for key in ('seconds', 'night_seconds'):
        if platform in table['units'][unit].get(key, {}):
            table['units'][unit][key][platform] = 4 * 3600
    problems = ci_shape.late_parts(workflow, table)
    assert problems, 'A plan with a unit of four hours cannot end in time'
    assert all(unit in problem for problem in problems), 'Only the part of that unit is late'


@pytest.mark.parametrize('minutes', [None, '30', True, 29.5])
@pytest.mark.parametrize('platform', ['Linux', 'macOS', 'Windows', 'WebAssembly'])
def test_a_test_job_without_its_minutes_is_refused(platform, minutes):
    workflow, table = workflow_of(platform)
    name = f'test-{platform.lower()}'
    settings = workflow['jobs'][name]['env']
    if minutes is None:
        del settings['JOB_MINUTES']
    else:
        settings['JOB_MINUTES'] = minutes
    message = f'{name} gives no JOB_MINUTES to stop its tests by'
    assert ci_shape.late_parts(workflow, table) == [message], (
        'A part cannot be checked against a stop that is not given as whole minutes'
    )
    del workflow['jobs'][name]['env']
    assert ci_shape.late_parts(workflow, table) == [message], 'Nor without any setting'
    assert ci_shape.late_parts({'jobs': {}}, table) == [message], 'Nor without the job'


def test_the_lint_job_refuses_a_late_part(tmp_path, capsys):
    text = (ci_shape.WORKFLOWS / 'ci.yml').read_text(encoding='utf-8')
    head, job, rest = text.partition('\n  test-windows:\n')
    assert job and 'JOB_MINUTES: 30' in rest, 'ci.yml still gives the Windows tests 30 minutes'
    path = tmp_path / 'ci.yml'
    path.write_text(
        head + job + rest.replace('JOB_MINUTES: 30', 'JOB_MINUTES: 20', 1), encoding='utf-8'
    )
    assert ci_shape.main([str(path)]) == 1, 'The check of the lint job is red'
    assert 'Windows night part 1/2' in capsys.readouterr().err, 'and names the late part'


@pytest.mark.parametrize(('counted', 'before'), [(False, 60), (True, 0)])
def test_the_app_files_fill_the_parts_that_end_first(monkeypatch, counted, before):
    # By hand: 300 s of files. 200 lift the first part to the second, 100 lift both by 50.
    shards = [
        {'seconds': 100 + 75, 'app_share': 75, 'app_python': True},
        {'seconds': 700 + 75, 'app_share': 75, 'app_python': True},
        {'seconds': 300 + 75, 'app_share': 75, 'app_python': True},
        {'seconds': 20, 'app_python': False},
        {'seconds': 500 + 75, 'app_share': 75, 'app_python': True},
    ]
    monkeypatch.setattr(ci_shard, 'plan', lambda *_: shards)
    data = {'set_up': {'Linux': 60}}
    if counted:
        data['night_start'] = {'Linux': {'part': 475, 'core': 100}}
    ends = ci_shard.ends(data, 'Linux', 'night')
    assert ends == pytest.approx([x + before for x in (350, 700, 350, 20, 500)]), (
        'The files go to the parts with the least, a part without them keeps its time, and the '
        'set-up is added once'
    )
