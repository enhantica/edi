"""ADR-0121 platform fan-out, table authority and report delivery."""

import io
import json
import os
import re
import runpy
import shutil
import subprocess
import sys
from collections import Counter
from pathlib import Path
from types import SimpleNamespace

import pytest
from pytest_split.algorithms import Algorithms

from tests.fixtures.e09_t75_workflow import active, artifact_options, ci_route, load_workflow
from tests.fixtures.native_process import environment_bash
from tools.ci import app_test_shard, ci_shard

ROOT = Path(__file__).resolve().parents[3]
TABLE = Path('tools/ci/ci-shards.json')
PLATFORMS = ('Linux', 'macOS', 'Windows', 'WebAssembly')
WORKFLOW = ROOT / '.github/workflows'
REPORT = 'tools/ci/run_report.py'


def _workflow(name):
    return load_workflow(WORKFLOW / name)['jobs']


def _needs(job):
    needs = job.get('needs', [])
    return {needs} if isinstance(needs, str) else set(needs)


def _first_step(job, predicate):
    return next((step for step in job.get('steps', []) if predicate(step)), None)


def _matrix_key(expression):
    match = re.fullmatch(
        r'\$\{\{\s*fromJSON\(needs\.([\w-]+)\.outputs\.([\w-]+)\)\s*\}\}', expression
    )
    assert match, 'Shard fan-out must consume a named output of its actual planning job'
    return match.groups()


def _planned_matrix(jobs, expression, directory, counts, outputs):
    producer, output = _matrix_key(expression)
    binding = jobs[producer]['outputs'][output]
    step_id = re.fullmatch(r'\$\{\{\s*steps\.([\w-]+)\.outputs\.([\w-]+)\s*\}\}', binding)
    assert step_id, 'Shard fan-out must receive its output from an executed planner step'
    key = (producer, step_id[1])
    if key not in outputs:
        outputs[key] = _planner_outputs(jobs[producer], step_id[1], directory, counts)
    values = outputs[key]
    assert step_id[2] in values, 'The planner must emit the matrix consumed by the shard job'
    return json.loads(values[step_id[2]])


def _planner_outputs(producer, step_id, directory, counts):
    step = _first_step(producer, lambda item: item.get('id') == step_id)
    assert step, 'The workflow must declare the step that produces the shard matrix'

    tools = directory / 'tools'
    tools.mkdir(exist_ok=True)
    shutil.copytree(ROOT / 'tools/ci', tools / 'ci', dirs_exist_ok=True)
    groups = Path('tests/test-groups.json')
    (directory / groups.parent).mkdir(exist_ok=True)
    shutil.copy2(ROOT / groups, directory / groups)
    table = json.loads((ROOT / TABLE).read_text(encoding='utf-8'))
    (directory / TABLE).write_text(
        json.dumps({
            **table,
            'shards': counts.get('shards', counts),
            **{key: value for key, value in counts.items() if key != 'shards' and key in table},
        }),
        encoding='utf-8',
    )
    output_path = directory / 'outputs'
    output_path.unlink(missing_ok=True)
    inputs = {
        '${{ inputs.crysta-sha }}': 'a' * 40,
        '${{ inputs.set }}': 'round',
        '${{ inputs.linux-only }}': 'false',
        '${{ github.event_name }}': 'push',
        '${{ github.sha }}': 'b' * 40,
        '${{ steps.inputs.outputs.run }}': 'true',
        '${{ needs.changes.outputs.full }}': 'true',
    }
    env = {
        **os.environ,
        **{
            key: inputs.get(value, value if '${{' not in value else '')
            for key, value in step.get('env', {}).items()
        },
        'CADENCE': 'pr',
        'MACOS_CADENCE': 'pr',
        'GITHUB_EVENT_NAME': 'push',
        'GITHUB_WORKSPACE': str(directory),
        'GITHUB_OUTPUT': str(output_path),
    }
    result = subprocess.run(
        [environment_bash(), '-e', '-c', step['run']],
        cwd=directory,
        env=env,
        capture_output=True,
        text=True,
        timeout=5,
        check=False,
    )
    assert result.returncode == 0 and output_path.is_file(), (
        f'The shard planner must run with only its checked-out inputs: {result.stderr}'
    )
    return dict(
        line.split('=', 1)
        for line in output_path.read_text(encoding='utf-8').splitlines()
        if '=' in line
    )


def _render(text, row):
    return re.sub(
        r'\$\{\{\s*matrix\.([\w-]+)\s*\}\}',
        lambda match: str(row.get(match[1], match[0])),
        text,
    )


def _rows(jobs, job, directory, counts, outputs):
    matrix = job.get('strategy', {}).get('matrix', {})
    if isinstance(matrix, str):
        matrix = _planned_matrix(jobs, matrix, directory, counts, outputs)
    if 'include' in matrix:
        rows = matrix['include']
        return (
            _planned_matrix(jobs, rows, directory, counts, outputs)
            if isinstance(rows, str)
            else rows
        )
    if 'shard' in matrix:
        axis = matrix['shard']
        if isinstance(axis, str):
            axis = _planned_matrix(jobs, axis, directory, counts, outputs)
        return [{'shard': part} for part in axis]
    return [{}]


def _platform_stages(jobs, directory, counts):
    """Resolve the actual display names used by GitHub as report identities."""
    stages = {platform: {} for platform in counts}
    outputs = {}
    for key, job in jobs.items():
        name = job.get('name', key)
        role = name.split(' · ', 1)[0].lower()
        role = {'test': 'tests', 'shard': 'tests'}.get(role, role)
        if role not in {'build', 'tests', 'static', 'report'}:
            continue
        for row in _rows(jobs, job, directory, counts, outputs):
            title = _render(name, row)
            fields = title.split(' · ')
            if len(fields) >= 2 and fields[1] in stages:
                stages[fields[1]].setdefault(role, []).append((key, title, job, row))
    return stages


def _counts():
    return json.loads((ROOT / TABLE).read_text(encoding='utf-8'))['shards']


def _restored_artifacts(job, row, producer, build):
    outputs = {
        '${{ needs.' + producer + '.outputs.' + key + ' }}': value
        for key, value in build.get('outputs', {}).items()
    }
    return {
        _render(outputs.get(name, name), row)
        for step in job['steps']
        if step.get('uses', '').startswith('actions/download-artifact@')
        if (name := step.get('with', {}).get('name'))
    }


def _app_builds_again(step):
    program = step.get('run', '').replace('\\\n', ' ')
    configure_only = str(step.get('env', {}).get('EDI_APP_CONFIGURE_ONLY')) == '1'
    for line in program.splitlines():
        if re.search(r'\bapp-build\b(?!-)', line) and not configure_only:
            return True
        if re.search(r'\bapp-windows-build\.py\b', line) and '--configure-only' not in line:
            return True
    return False


def _require_moc_handoff(name, job, producer, build, uploads):
    output = build.get('outputs', {}).get('moc_artifact')
    assert output and output in uploads, (
        f'{producer} must expose its generated moc upload to static checks'
    )
    assert job.get('env', {}).get('MOC_ARTIFACT') == (
        '${{ needs.' + producer + '.outputs.moc_artifact }}'
    ), f'{name} must use the generated moc files from its own platform build'
    download = _first_step(
        job,
        lambda step: (
            step.get('uses', '').startswith('actions/download-artifact@')
            and step.get('with', {}).get('name') == '${{ env.MOC_ARTIFACT }}'
        ),
    )
    restore = _first_step(
        job, lambda step: 'tools/ci/moc_artifact.py restore' in step.get('run', '')
    )
    path = download.get('with', {}).get('path') if download else None
    assert (
        path
        and restore
        and path in restore['run'].split()
        and job['steps'].index(download) < job['steps'].index(restore)
    ), f'{name} must download the platform moc files before restoring them for analysis'


@pytest.mark.parametrize('platform', PLATFORMS)
def test_edi_platforms_have_the_same_build_test_static_report_graph(platform, tmp_path):
    jobs = _workflow('ci.yml')
    stages = _platform_stages(jobs, tmp_path, _counts())
    assert set(stages) == set(PLATFORMS), 'The shard table must cover every supported edi platform'
    roles = stages[platform]
    expected_roles = {'build', 'tests', 'report'}
    if platform != 'macOS':
        expected_roles.add('static')
    assert roles.keys() == expected_roles, (
        f'{platform} needs a build, its selected tests and static checks, and a report'
    )
    assert len(roles['build']) == 1, f'{platform} must build and upload once'
    producer, _, build, row = roles['build'][0]
    uploads = {
        _render(options['name'], row)
        for step in build['steps']
        if (options := artifact_options(step)).get('name')
    }
    assert uploads, f'{platform} build must upload an artifact for its consumers'
    checks = [*roles['tests'], *roles.get('static', [])]
    check_keys = {key for key, _, _, _ in checks}
    static_keys = {key for key, _, _, _ in roles.get('static', [])}
    for key, name, job, row in checks:
        is_static = key in static_keys
        needs = _needs(job)
        expected = set() if is_static and platform == 'WebAssembly' else {producer}
        assert needs & ({producer} | check_keys) == expected, (
            f'{name} must run independently of peers and wait for its platform build when needed'
        )
        if is_static and platform == 'WebAssembly':
            assert _first_step(
                job, lambda step: 'tools/ci/wasm_static.py' in step.get('run', '')
            ), 'The WebAssembly static sibling must check browser sources'
        elif is_static:
            _require_moc_handoff(name, job, producer, build, uploads)
        else:
            restores = _restored_artifacts(job, row, producer, build)
            assert restores & uploads or any(
                step.get('uses') == './.github/actions/edi-native' for step in job['steps']
            ), f'{name} must restore its platform build artifact'
        assert not any(_app_builds_again(step) for step in job['steps']), (
            f'{name} can restore or configure the built app without invoking another app build'
        )
        assert not job.get('continue-on-error'), f'{name} must retain failure conclusions'
    assert all(
        job['strategy'].get('fail-fast') is False for _, _, job, _ in checks if 'strategy' in job
    ), f'{platform} test and static shard failures must leave every sibling running'


@pytest.mark.parametrize('platform', PLATFORMS)
def test_edi_shard_fanout_follows_changed_counts_in_the_one_table(platform, tmp_path):
    jobs = _workflow('ci.yml')
    counts = _counts()
    route = ci_route(jobs, 'workflow_dispatch')
    for total in (counts[platform], counts[platform] + 1):
        roles = _platform_stages(jobs, tmp_path, {**counts, platform: total})[platform]
        shards = roles.get('tests', [])
        parts = [title.rsplit(' · ', 1)[-1] for _, title, _, _ in shards]
        assert sorted(parts) == sorted(f'{part}/{total}' for part in range(1, total + 1)), (
            f'{platform} must instantiate each shard in the actual table-backed matrix'
        )
        producer, _, _, _ = roles['build'][0]
        for key in {key for key, _, _, _ in shards}:
            assert active(jobs[key], 'workflow_dispatch', **route), (
                f'{platform} must run its table-backed shards after a successful build'
            )
            assert not active(
                jobs[key], 'workflow_dispatch', states={producer: 'skipped'}, **route
            ), f'{platform} must keep its shards out of a run without a build'


@pytest.mark.parametrize(
    ('cadence', 'total', 'before', 'core_count'),
    [('night', 63, 2, 54), ('pr', 6, 0, 5)],
    ids=['night', 'pr'],
)
def test_linux_core_plan_routes_every_test_to_one_outer_part(cadence, total, before, core_count):
    plan = ci_shard.plan(ci_shard.table(), 'Linux', cadence, qt=False)
    assert len(plan) == total, 'The actual Linux plan has its published job count'
    core_parts = [p['core_shard'] for p in plan]
    assert core_parts == [
        *(['none'] * before),
        *(f'{part}/{core_count}' for part in range(1, core_count + 1)),
        *(['none'] * (total - before - core_count)),
    ], 'Each core shard appears once and dedicated parts carry no core shard'

    items = [
        SimpleNamespace(nodeid=f'tests/integration/py/test_example.py::test_case[{k}]')
        for k in range(core_count * 2)
    ]
    timings = {case.nodeid: float(k % 7 + 1) for k, case in enumerate(items)}
    splits = Algorithms.least_duration.value(core_count, items, timings)
    assigned = [
        case.nodeid
        for shard in core_parts
        if shard != 'none'
        for case in splits[int(shard.partition('/')[0]) - 1].selected
    ]
    assert Counter(assigned) == Counter(timings.keys()), (
        'The workflow numbering sends every collected core case to exactly one test job'
    )


def test_linux_night_app_plan_keeps_each_case_in_one_part():
    start, pinned = app_test_shard.part_starts(ci_shard.table(), 'Linux', 'night')
    assert set(pinned.values()) == {0, 1}, 'The first two jobs pin their own setup-heavy app files'
    weight = 61.0
    free_file = 'tests/integration/app/test_unpinned_example.py'
    files = [*pinned, free_file]
    cases = [
        SimpleNamespace(nodeid=f'{file}::test_case[{k}]') for file in files for k in range(12)
    ]
    assigned = app_test_shard.plan_files(
        [case.nodeid for case in cases],
        {case.nodeid: weight for case in cases},
        len(start),
        start,
        pinned,
    )
    routed = {}
    for part, selectors in enumerate(assigned):
        items = list(cases)
        app_test_shard.keep(items, selectors, set())
        for item in items:
            routed.setdefault(item.nodeid, []).append(part)
    assert routed.keys() == {case.nodeid for case in cases}, 'The app plan covers every case'
    assert all(len(parts) == 1 for parts in routed.values()), (
        'Whole files and split app files give each case one job'
    )
    assert all(
        routed[case.nodeid] == [pinned[file]]
        for case in cases
        if (file := case.nodeid.partition('::')[0]) in pinned
    ), 'Pinned app cases stay together in their designated jobs'


def test_crysta_linux_python_fanout_follows_the_shared_table(tmp_path):
    jobs = _workflow('crysta.yml')
    python = jobs['python-full']
    assert python['strategy']['fail-fast'] is False, (
        'Crysta Python failures must leave every sibling shard running'
    )
    table = json.loads((ROOT / TABLE).read_text(encoding='utf-8'))
    counts = table['crysta_python_full']['Linux']
    for others in (counts['others'], counts['others'] + 1):
        totals = {'nightly': counts['nightly'], 'others': others}
        table_override = {'crysta_python_full': {**table['crysta_python_full'], 'Linux': totals}}
        rows = _rows(jobs, python, tmp_path, {'shards': _counts(), **table_override}, {})
        expected = [
            {'group': group, 'select': select, 'shard': f'{part}/{total}'}
            for (group, total), select in zip(totals.items(), ('nightly', '!nightly'), strict=True)
            for part in range(1, total + 1)
        ]
        assert rows == expected, 'The actual crysta Linux matrix follows both table-backed groups'
    test = _first_step(
        python,
        lambda step: step.get('env', {}).get('CRYSTA_PYTEST_SHARD') == '${{ matrix.shard }}',
    )
    assert test and 'cpp-ci suite-coverage' in test.get('run', ''), (
        'Every crysta shard must pass its own assigned slice to the numerical suite'
    )


@pytest.mark.parametrize(
    ('timings', 'expected'),
    [
        ((11, 10, 4, 3), [{'test_a', 'test_d'}, {'test_b', 'test_c'}]),
        ((10, 11, 4, 3), [{'test_b', 'test_d'}, {'test_a', 'test_c'}]),
    ],
    ids=['a-longest', 'b-longest'],
)
def test_crysta_shard_collection_balances_measured_nodes(tmp_path, timings, expected):
    tests = tmp_path / 'tests'
    tests.mkdir()
    (tests / 'test_example.py').write_text(
        ''.join(f'def test_{name}():\n    pass\n\n' for name in ('a', 'b', 'c', 'd')),
        encoding='utf-8',
    )
    (tests / 'per-pr-runtimes.tsv').write_text(
        ''.join(
            f'{seconds}\ttests/test_example.py::test_{name}\n'
            for name, seconds in zip(('a', 'b', 'c', 'd'), timings, strict=True)
        ),
        encoding='utf-8',
    )
    for part, selection in enumerate(expected, 1):
        run = subprocess.run(
            [sys.executable, '-m', 'pytest', '-p', 'crysta_pytest', '--collect-only', '-q'],
            cwd=tmp_path,
            env={
                **os.environ,
                'PYTHONPATH': str(ROOT / 'tools/ci'),
                'PYTEST_DISABLE_PLUGIN_AUTOLOAD': '1',
                'GITHUB_REPOSITORY_OWNER': 'enhantica',
                'CRYSTA_SOURCE': 'crysta-private',
                'CRYSTA_PYTEST_SHARD': f'{part}/2',
            },
            text=True,
            capture_output=True,
            check=False,
            timeout=5,
        )
        assert run.returncode == 0, (
            f'The declared Crysta Python shard {part} must collect successfully: {run.stderr}'
        )
        observed = set(re.findall(r'tests/test_example\.py::(test_\w+)', run.stdout))
        assert observed == selection, (
            'Crysta rebalances disjoint same-file nodes when committed seconds change'
        )


def test_edi_every_platform_has_its_own_report(tmp_path):
    stages = _platform_stages(_workflow('ci.yml'), tmp_path, _counts())
    for platform in PLATFORMS:
        reports = stages.get(platform, {}).get('report', [])
        assert len(reports) == 1, f'{platform} must have exactly one platform report'
        assert _first_step(reports[0][2], lambda step: REPORT in step.get('run', '')), (
            f'{platform} report must call the run-report tool'
        )


def _run_report(step, row, environment, jobs, summary, monkeypatch, *, test_parts):
    # Bash assembles the actual arguments, including the cadence-specific checks.
    command = 'python3() { printf "%s\\0" "$@"; }\n' + _render(step['run'], row)
    bindings = {
        '${{ needs.changes.outputs.mode }}': 'full',
        '${{ needs.changes.outputs.test_cadence }}': 'night',
        '${{ needs.changes.outputs.shards_linux }}': json.dumps(test_parts),
        '${{ needs.changes.outputs.macos_cadence }}': 'platform',
        '${{ needs.changes.outputs.shards_macos }}': json.dumps(test_parts),
        '${{ github.token }}': 'offline-report-fixture',
    }
    env = {key: bindings.get(value, value) for key, value in environment.items()}
    result = subprocess.run(
        [environment_bash(), '-eu', '-c', command],
        cwd=ROOT,
        env=os.environ | env,
        capture_output=True,
        timeout=5,
        check=False,
    )
    assert result.returncode == 0, f'The platform report command must execute: {result.stderr!r}'
    arguments = result.stdout.decode('utf-8').split('\0')[:-1]
    assert arguments[:1] == [REPORT], 'The workflow must run the real reporter'

    def api(request, timeout):
        assert '/runs/81/jobs?filter=all&' in request.full_url, (
            'The report requests every attempt so successful earlier shards remain visible'
        )
        assert timeout > 0, 'The report API request must be bounded'
        return io.BytesIO(json.dumps({'total_count': len(jobs), 'jobs': jobs}).encode())

    monkeypatch.setattr('urllib.request.urlopen', api)
    monkeypatch.setattr(sys, 'argv', arguments)
    monkeypatch.setenv('GITHUB_RUN_ID', '81')
    monkeypatch.setenv('GITHUB_RUN_ATTEMPT', '2')
    monkeypatch.setenv('GITHUB_REPOSITORY', 'enhantica/edi')
    monkeypatch.setenv('GITHUB_TOKEN', 'offline-report-fixture')
    monkeypatch.setenv('GITHUB_STEP_SUMMARY', str(summary))
    with pytest.raises(SystemExit) as result:
        runpy.run_path(str(ROOT / REPORT), run_name='__main__')
    return result.value.code


def _require_report_route(jobs, platform, report, checks):
    deps = _needs(report)
    assert any(jobs[key].get('name') == f'build · {platform}' for key in deps), (
        f'{platform} report must wait for its build'
    )
    assert {key for key, _, _, _ in checks} <= deps, (
        f'{platform} report must wait for every test shard and static check'
    )
    assert not report.get('continue-on-error'), f'{platform} report must retain failures'
    if platform == 'WebAssembly':
        fast = ci_route(jobs, 'push', ref='refs/heads/dev')
        states = dict.fromkeys(deps - {'changes'}, 'skipped')
        assert not active(report, 'push', states=states, **fast), (
            'An unselected WebAssembly platform does not publish an empty report'
        )
    event = 'workflow_dispatch'
    route = ci_route(jobs, event)
    for key in deps - {'changes'}:
        for conclusion in ('success', 'failure', 'skipped', 'cancelled'):
            states = dict.fromkeys(deps, 'success')
            states[key] = conclusion
            assert active(report, event, states=states, **route), (
                f'{platform} report must run when a check concludes {conclusion}'
            )
    step = _first_step(
        report, lambda item: REPORT in item.get('run', '') and '--ran' not in item['run']
    )
    assert step and not step.get('continue-on-error'), (
        f'{platform} must retain failure from its aggregate report'
    )
    prior = report['steps'][: report['steps'].index(step)]
    states = {'earlier-report-step': 'failure'} if any(item.get('run') for item in prior) else {}
    assert active(step, 'push', states=states), (
        f'{platform} must report once checked out, including after an earlier check fails'
    )
    return step


@pytest.mark.parametrize('platform', PLATFORMS)
def test_edi_reports_receive_every_shard_and_static_failure(platform, tmp_path, monkeypatch):
    jobs = _workflow('ci.yml')
    roles = _platform_stages(jobs, tmp_path, _counts())[platform]
    reports = roles.get('report', [])
    assert reports, f'{platform} must have a failure-reporting job'
    _, _, report, row = reports[0]
    checks = [*roles.get('tests', []), *roles.get('static', [])]
    assert roles.get('tests'), f'{platform} must report results from its test shards'
    step = _require_report_route(jobs, platform, report, checks)
    names = [name for _, name, _, _ in checks]
    api_jobs = [
        {
            'name': name,
            'conclusion': 'failure',
            'run_attempt': 2 if index % 2 else 1,
            'steps': [{'name': f'diagnostic {index}', 'conclusion': 'failure'}],
        }
        for index, name in enumerate(names)
    ]
    foreign = 'test · other-platform · 1/1'
    api_jobs.append({'name': foreign, 'conclusion': 'failure', 'steps': []})
    api_jobs.extend(
        {'name': name, 'run_attempt': 3, 'conclusion': 'success', 'steps': []} for name in names
    )
    summary = tmp_path / f'{platform}.md'
    test_parts = [part['shard'] for _, _, _, part in roles['tests'] if 'shard' in part]
    if platform == 'macOS':
        assert step['env']['MACOS_CADENCE'] == '${{ needs.changes.outputs.macos_cadence }}', (
            'The Mac report uses the Mac test cadence selected by the changes job'
        )
        assert step['env']['MACOS_TEST_SHARDS'] == '${{ needs.changes.outputs.shards_macos }}', (
            'The Mac report receives the Mac matrix output from the changes job'
        )
    report_status = _run_report(
        step,
        row,
        report.get('env', {}) | step.get('env', {}),
        api_jobs,
        summary,
        monkeypatch,
        test_parts=test_parts,
    )
    assert report_status == 1, f'{platform} report must fail when its test or static checks fail'
    contents = summary.read_text(encoding='utf-8')
    assert foreign not in contents, f'{platform} report must stay within its own platform'
    for index, name in enumerate(names):
        assert re.search(rf'{re.escape(name)}[^\n]*diagnostic {index}(?!\d)', contents), (
            f'{platform} report must name {name} and its failed step together'
        )
