# SPDX-License-Identifier: BSD-3-Clause
"""Exercise the CI route, dependencies and pytest verdict with public inputs."""

import dataclasses
import os
import subprocess
import sys
from pathlib import Path

import pytest

from tests.fixtures.e09_t75_workflow import active, ci_route, expression_value, load_workflow
from tests.fixtures.fast_ci.generate import run_record
from tools.ci import fast_inputs, known_reds, system_shard_time

ROOT = Path(__file__).resolve().parents[3]
WORKFLOWS = Path(os.environ.get('EDI_CADENCE_WORKFLOWS', ROOT / '.github/workflows'))


def reach(jobs, event, route):
    pending = dict(jobs)
    results = {}
    while pending:
        ready = []
        for name, job in pending.items():
            dependencies = job.get('needs', [])
            dependencies = [dependencies] if isinstance(dependencies, str) else dependencies
            if set(dependencies) <= results.keys():
                states = {dep: results[dep] for dep in dependencies}
                result = 'success' if active(job, event, states=states, **route) else 'skipped'
                results[name] = result
                ready.append(name)
        assert ready, f'Unresolved dependencies for {sorted(pending)}'
        for name in ready:
            del pending[name]
    return {name for name, result in results.items() if result == 'success'}


def test_fast_app_build_produces_the_programs_its_checks_run(tmp_path):
    jobs = load_workflow(WORKFLOWS / 'ci.yml')['jobs']
    steps = jobs['build-linux']['steps']
    build = next(step for step in steps if step.get('id') == 'apphost')
    check = next(step for step in steps if step.get('name') == 'Check the selected App area')
    witness = next(
        step
        for step in steps
        if step.get('name') == 'Check assistant UI witnesses before app artifact transfer'
    )
    pixi = tmp_path / 'pixi'
    pixi.write_text('#!/bin/sh\nprintf "%s\\n" "$EDI_APP_TARGETS"\n', encoding='utf-8')
    pixi.chmod(0o755)
    result = subprocess.run(
        ['bash', '-ec', build['run']],
        cwd=tmp_path,
        env={
            **os.environ,
            'FAST': 'true',
            'REUSED': 'false',
            'PATH': f'{tmp_path}{os.pathsep}{os.environ["PATH"]}',
        },
        check=True,
        text=True,
        capture_output=True,
        timeout=5,
    )
    targets = result.stdout.split()
    assert targets == [
        'edi_app',
        Path(check['env']['EDI_APP_TEST_RUNNER']).name,
        next(
            Path(word).name
            for word in witness['run'].split()
            if word.startswith('./build/app/app/')
        ),
    ]


@pytest.mark.parametrize('event', ['push', 'pull_request'])
def test_dev_gate_uses_linux_only(event):
    jobs = load_workflow(WORKFLOWS / 'ci.yml')['jobs']
    route = ci_route(
        jobs,
        event,
        'dev' if event == 'pull_request' else '',
        ref='refs/heads/dev' if event == 'push' else None,
        bindings=planned(),
    )
    ran = reach(jobs, event, route)
    assert ran == {
        'changes',
        'crysta-sdk',
        'lint',
        'runtimes',
        'native-linux',
        'build-linux',
        'app-programs-linux',
        'test-linux',
        'portable',
        'fast-gate',
        'report',
        *({'prune-caches'} if event == 'push' else ()),
    }, 'The dev gate must run the Linux builds and only the jobs needed for Linux verification'
    taken = jobs['crysta-sdk']['with']['platforms']
    assert expression_value(taken, event, **route) == 'linux-64'


NO_NATIVE_STATIC = {'static-macos', 'static-windows'}
EVERYWHERE = {
    f'{role}-{platform}'
    for platform in ('linux', 'macos', 'windows', 'webassembly')
    for role in ('build', 'test', 'static', 'report')
} - NO_NATIVE_STATIC
SINGLE = {
    'lint',
    'runtimes',
    'motif-check',
    'audit',
    'docs',
    'notebooks',
    'system',
    'app-programs-linux',
}


def planned(*, macos_only: bool = False, cif: bool = False, **inputs) -> dict:
    """The inputs of a dispatch, and what the changes job decides from them."""
    given = {'release': False, 'scheduled': False, 'macos_full': False} | inputs
    return {
        **{f'inputs.{name}': value for name, value in given.items()},
        'needs.changes.outputs.macos_only': str(macos_only).lower(),
        'needs.changes.outputs.cif': str(cif).lower(),
    }


@pytest.mark.parametrize(
    ('options', 'expected', 'left_out'),
    [
        (
            planned(release=True, cif=True),
            EVERYWHERE | SINGLE | {'cif'},
            {'system-macos', 'cif-macos', 'fast-gate'},
        ),
        (
            planned(scheduled=True),
            EVERYWHERE | SINGLE,
            {'cif', 'system-macos', 'cif-macos', 'fast-gate'},
        ),
        (planned(), EVERYWHERE | SINGLE, {'cif', 'system-macos', 'cif-macos', 'fast-gate'}),
        # The weekly macOS full run carries the macOS system and CIF tiers.
        (
            planned(macos_full=True, macos_only=True),
            {'build-macos', 'test-macos', 'report-macos', 'system-macos', 'cif-macos'},
            {name for name in EVERYWHERE if not name.endswith('macos')}
            | {'audit', 'docs', 'notebooks', 'system', 'cif', 'motif-check', 'fast-gate'}
            | {'app-programs-linux'},
        ),
    ],
    ids=['candidate', 'nightly', 'by hand', 'macOS full'],
)
def test_each_full_route_runs_its_own_jobs(options, expected, left_out):
    workflow = load_workflow(WORKFLOWS / 'ci.yml')
    route = ci_route(workflow['jobs'], 'workflow_dispatch', ref='refs/heads/dev', bindings=options)
    ran = reach(workflow['jobs'], 'workflow_dispatch', route)
    assert expected | {'changes', 'crysta-sdk', 'report'} <= ran
    assert not ran & (left_out | NO_NATIVE_STATIC), (
        'Full routes omit their out-of-scope jobs and never run macOS or Windows static analysis'
    )
    plugins = workflow['env']['PYTEST_PLUGINS']
    assert expression_value(plugins, 'workflow_dispatch', **route) == 'tools.ci.known_reds'


def test_no_test_waits_for_the_app_programs():
    jobs = load_workflow(WORKFLOWS / 'ci.yml')['jobs']
    waiting = {name for name, job in jobs.items() if 'app-programs-linux' in job.get('needs', [])}
    assert waiting == {'report'}


def test_the_release_pull_request_and_main_run_no_tests():
    workflow = load_workflow(WORKFLOWS / 'ci.yml')
    assert workflow[True]['push'] == {'branches': ['dev']}
    route = ci_route(workflow['jobs'], 'pull_request', 'main', bindings=planned())
    assert route['bindings']['needs.changes.outputs.mode'] == 'content'
    assert reach(workflow['jobs'], 'pull_request', route) == {'changes', 'report'}


def test_dev_schedule_and_push_groups_are_independent():
    workflow = load_workflow(WORKFLOWS / 'ci.yml')
    schedule = load_workflow(WORKFLOWS / 'dev-nightly.yml')
    assert schedule[True]['schedule'] == [{'cron': '0 5 * * *'}]
    scheduler = schedule['jobs']['dispatch']
    assert 'gh workflow run ci.yml' in scheduler['steps'][0]['run'], (
        'The scheduled job still dispatches the full Tests workflow'
    )
    for event in schedule[True]:
        assert active(scheduler, event) is (event == 'schedule'), (
            'Only a registered scheduled event can dispatch the full Tests workflow'
        )
    assert not active(scheduler, 'schedule', repository='outside/edi'), (
        'The schedule cannot dispatch Tests from another repository'
    )
    group = workflow['concurrency']['group']
    assert "inputs.scheduled == true && 'schedule' || inputs.macos_full" in group
    cancel = workflow['concurrency']['cancel-in-progress']
    for event, expected in [('push', True), ('pull_request', True), ('workflow_dispatch', False)]:
        assert expression_value(cancel, event, ref='refs/heads/dev') == expected


@pytest.mark.parametrize(
    ('head', 'base', 'fork', 'release'),
    [
        ('dev', 'main', False, True),
        ('feature', 'dev', False, False),
        ('feature', 'main', False, False),
        ('dev', 'main', True, False),
    ],
)
def test_only_release_pull_requests_build_installers(head, base, fork, release):
    jobs = load_workflow(WORKFLOWS / 'installers.yml')['jobs']
    options = {'base_ref': base, 'head_ref': head, 'fork': fork}
    inputs = {
        'inputs.verify_published_preview': '',
        'inputs.preview_run': '',
        'inputs.capture_pages': False,
    }
    assert active(jobs['pin'], 'pull_request', **options, bindings=inputs) is release
    states = {'preview-version': 'skipped'}
    assert (
        active(jobs['installers'], 'pull_request', **options, bindings=inputs, states=states)
        is release
    )


def test_known_red_executes_and_is_reported(tmp_path, monkeypatch):
    sample = tmp_path / 'test_sample.py'
    sample.write_text('def test_known():\n    assert False\n\ndef test_new():\n    assert False\n')
    nodeid = 'test_sample.py::test_known'
    entry = known_reds.KnownRed(
        'maintainer',
        'comparison falls outside its bound',
        known_reds.date(2099, 1, 1),
        ('Linux',),
        error='AssertionError test_sample.py:2',
    )
    summary = tmp_path / 'summary.md'
    monkeypatch.setenv('GITHUB_STEP_SUMMARY', str(summary))
    options = ['-q', '-c', '/dev/null', '--rootdir', str(tmp_path)]
    monkeypatch.setattr(known_reds, 'read', lambda: {nodeid: entry})
    monkeypatch.delenv('GITHUB_JOB', raising=False)
    monkeypatch.setenv('RUNNER_OS', 'Linux')
    selected = [*options, str(sample) + '::test_known']
    assert pytest.main(selected, plugins=[known_reds]) == 0
    assert 'KNOWN RED' in summary.read_text()
    # An entry naming another failure of the same test does not cover this one.
    elsewhere = dataclasses.replace(entry, error='AssertionError test_sample.py:5')
    monkeypatch.setattr(known_reds, 'read', lambda: {nodeid: elsewhere})
    assert pytest.main(selected, plugins=[known_reds]) == 1
    monkeypatch.setattr(known_reds, 'read', lambda: {nodeid: entry})
    monkeypatch.setenv('RUNNER_OS', 'macOS')
    assert pytest.main(selected, plugins=[known_reds]) == 1
    monkeypatch.setenv('RUNNER_OS', 'Linux')
    monkeypatch.setenv('GITHUB_JOB', 'test-webassembly')
    assert pytest.main(selected, plugins=[known_reds]) == 1
    mixed = known_reds.Reporter({nodeid: entry})
    assert pytest.main([*options, str(sample)], plugins=[mixed]) == 1
    stopped = known_reds.Reporter({nodeid: entry})
    assert pytest.main([*options, str(sample), '-x'], plugins=[stopped]) == 1
    assert pytest.main([*options, str(sample) + '::test_known']) == 1


def known_red_entry(name, expires):
    return (
        f'[[test]]\nnodeid="tests/test_expiry_sample.py::{name}"\nowner="maintainer"\n'
        f'reason="comparison outside bound"\nexpires={expires}\nplatforms=["Linux"]\n'
        f'error="AssertionError tests/test_expiry_sample.py:2"\nissue="1"\n'
    )


def test_expired_entry_ends_alone(tmp_path):
    registry = tmp_path / 'known-reds.toml'
    ended, active = (
        known_red_entry('test_ended', '2026-01-01'),
        known_red_entry('test_active', '2026-01-02'),
    )
    registry.write_text(ended + active)
    day = known_reds.date(2026, 1, 1)
    assert set(known_reds.read(registry, today=day)) == {
        'tests/test_expiry_sample.py::test_active'
    }
    # An expired entry is still checked: twice the same test, or no owner, refuses the list.
    for broken in (ended + ended, ended.replace('maintainer', ' ') + active):
        registry.write_text(broken)
        with pytest.raises(ValueError, match=r'duplicate|owner'):
            known_reds.read(registry, today=day)


def test_expired_entry_fails_only_its_own_test(tmp_path, monkeypatch):
    monkeypatch.setenv('RUNNER_OS', 'Linux')
    monkeypatch.delenv('GITHUB_JOB', raising=False)
    (tmp_path / 'tests').mkdir()
    sample = tmp_path / 'tests' / 'test_expiry_sample.py'
    sample.write_text(
        'def test_ended():\n    assert False\n\ndef test_active():\n    assert False\n'
    )
    registry = tmp_path / 'known-reds.toml'
    active = known_red_entry('test_active', '2026-01-02').replace('.py:2', '.py:5')
    registry.write_text(known_red_entry('test_ended', '2026-01-01') + active)
    options = ['-q', '--noconftest', '-c', '/dev/null', '--rootdir', str(tmp_path), str(sample)]
    days = (
        (known_reds.date(2025, 12, 31), 0, []),
        (known_reds.date(2026, 1, 1), 1, ['test_ended']),
    )
    for today, status, unlisted in days:
        reporter = known_reds.for_runner(known_reds.read(registry, today=today))
        assert pytest.main(options, plugins=[reporter]) == status
        assert reporter.unlisted == [f'tests/test_expiry_sample.py::{n} (call)' for n in unlisted]
        assert 'tests/test_expiry_sample.py::test_active' in reporter.known


def test_expired_check_and_finding_end_alone(tmp_path):
    registry = tmp_path / 'known-reds.toml'
    shared = 'owner="maintainer"\nreason="old finding"\nplatforms=["Linux"]\n'
    registry.write_text(
        f'[[check]]\ncheck="per-pr-audit"\nexpires=2026-01-01\n{shared}'
        f'[[check]]\ncheck="cppcheck"\nerror="a.cpp:1 x"\nissue="1"\nexpires=2026-01-01\n{shared}'
        f'[[check]]\ncheck="cppcheck"\nerror="a.cpp:2 x"\nissue="1"\nexpires=2026-01-02\n{shared}'
    )
    day = known_reds.date(2026, 1, 1)
    assert known_reds.read(registry, today=day) == {}
    assert known_reds.read_checks(registry, today=day) == {}
    assert set(known_reds.read_findings(registry, today=day)) == {('cppcheck', 'a.cpp:2 x')}


def test_missing_comparison_selects_every_fast_group():
    run = subprocess.run(
        [
            sys.executable,
            '-m',
            'tools.ci.fast_inputs',
            '--event',
            'dev-push',
            '--head',
            'HEAD',
            '--base',
            '',
        ],
        cwd=ROOT,
        check=True,
        capture_output=True,
        text=True,
        timeout=5,
    )
    assert dict(line.split('=') for line in run.stdout.splitlines()) == dict.fromkeys(
        ('core', 'cli', 'app', 'lessons', 'history'), 'true'
    )


@pytest.mark.parametrize(
    ('paths', 'expected'),
    [
        (['core/src/fit.cpp'], {'core'}),
        (['core/src/history.cpp'], {'core', 'app', 'history'}),
        (['core/include/edi/sequence_undo.hpp'], {'core', 'app', 'history'}),
        (['app/src/fit_view_model.cpp'], {'app', 'history'}),
        (['app/tests/scan_save_tests.cpp'], {'app', 'history'}),
        (['app/src/scan_view_model.cpp'], {'app'}),
        (['core/src/fit_job.cpp', 'unclassified.toml'], {*fast_inputs.GROUPS, 'history'}),
        (['lib/edi/__main__.py'], {'cli'}),
        (['app/qml/Panel.qml'], {'app'}),
        (['docs/user/lessons/records/intro.yml'], {'app', 'cli', 'lessons'}),
        (['docs/dev/overview.md'], set()),
        (['unclassified.toml'], set(fast_inputs.GROUPS)),
    ],
)
def test_changed_areas_select_their_fast_groups(paths, expected):
    assert fast_inputs.groups(paths) == expected


def test_scheduled_dev_timing_uses_a_scheduled_dev_baseline():
    identity = {
        'event': 'workflow_dispatch',
        'display_title': 'Tests scheduled dev',
        'path': '.github/workflows/ci.yml',
    }
    current = run_record('dev', [90], current=True) | identity
    scheduled = run_record('dev', [60]) | identity
    report = system_shard_time.compare(current, scheduled, event='schedule')
    assert len(report) == 1 and 'dev took 1m00s' in report[0]
    manual = scheduled | {'display_title': 'Tests full dev'}
    with pytest.raises(system_shard_time.RefusedError, match='scheduled Tests dispatch'):
        system_shard_time.compare(current, manual, event='schedule')
