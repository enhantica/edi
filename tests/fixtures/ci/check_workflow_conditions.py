"""Public checks for workflow predecessor outputs and trusted runner routing."""

import json
import os
import re
import subprocess
import sys
from pathlib import Path

import pytest

from tests.fixtures.e09_t75_workflow import (
    ARCHIVE_PRODUCERS,
    active,
    archive_download_context,
    archive_downloads,
    archive_expression,
    archive_readers,
    ci_route,
    condition_text,
    load_workflow,
    selector_archive_guard,
)
from tools.ci import ci_shard, run_report

WORKFLOWS = Path(__file__).resolve().parents[3] / '.github/workflows'
CI = load_workflow(WORKFLOWS / 'ci.yml')['jobs']
CRYSTA = load_workflow(WORKFLOWS / 'crysta.yml')['jobs']


@pytest.mark.parametrize(
    ('event', 'base', 'lint', 'motif'),
    [
        ('push', '', True, False),
        ('pull_request', 'main', False, False),
        ('workflow_dispatch', '', True, True),
    ],
    ids=['push-', 'pull_request-main', 'workflow_dispatch-'],
)
def test_full_checks_run_after_the_changes_plan(event, base, lint, motif):
    route = ci_route(CI, event, base, ref='refs/heads/dev' if event == 'push' else None)
    assert active(CI['lint'], event, **route) is lint, 'Lint runs on dev and full dispatches'
    assert active(CI['motif-check'], event, **route) is motif, 'Motif runs on full dispatches'
    assert active(CI['report'], event, **route), 'Report also summarizes the release pull request'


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


def test_focused_app_qualification_reuses_linux_replay_only():
    event = 'workflow_dispatch'
    enabled = {'inputs.replay_app_from': '123/1', 'inputs.qualify_app_cases': True}
    route = ci_route(CI, event, bindings=enabled)
    focused = CI['qualify-app-linux']
    assert active(focused, event, **route)
    assert focused['env']['APP_PLATFORM'] == 'Linux'
    replay_steps = CI['replay-app']['steps']
    shared = focused['steps'][:-4]
    assert len(shared) == 6 and shared == replay_steps[:1] + replay_steps[2:-1], (
        'Replay and qualification share the dev guard, checkout, setup, and producer downloads'
    )
    assert replay_steps[1].get('if') == "runner.os == 'Windows'", (
        'Only ordinary replay needs the Windows checkout preparation'
    )
    replay_restore = replay_steps[-1]
    focused_restore, native, source, check = focused['steps'][-4:]
    assert (
        replay_restore.get('env') == focused_restore.get('env')
        and 'tools/ci/build-crysta.sh' in replay_restore.get('run', '')
        and 'tools/ci/windows_app_artifact.py' in replay_restore.get('run', '')
        and 'app-configure' not in replay_restore.get('run', '')
        and 'app-configure' in focused_restore.get('run', '')
        and all(
            'tools/ci/app_test_artifact.py restore' in step.get('run', '')
            for step in (replay_restore, focused_restore)
        )
    ), 'Each route verifies the earlier App with its own toolchain setup'
    assert (
        native.get('uses') == './.github/actions/edi-native'
        and source.get('uses') == './.github/actions/crysta-source'
        and 'python -m tools.ci.app_case_qualification' in check.get('run', '')
        and check.get('env', {}).items() >= {'PYTEST_PLUGINS': '', 'PYTEST_ADDOPTS': ''}.items()
        and all(
            'if' not in step and not step.get('continue-on-error')
            for step in (focused_restore, native, source, check)
        )
    ), 'Protected qualification alone restores native inputs and runs strict cases'
    assert not active(CI['replay-app'], event, **route)
    for job in ('crysta-sdk', 'cli-native', 'fast-gate'):
        assert not active(CI[job], event, **route)
    assert not active(CI['build-linux'], event, states={'crysta-sdk': 'skipped'}, **route)
    assert not active(CI['test-linux'], event, states={'build-linux': 'skipped'}, **route)
    assert 'qualify-app-linux' in CI['report']['needs']
    with pytest.raises(subprocess.CalledProcessError) as invalid:
        ci_route(CI, event, bindings=enabled | {'inputs.scheduled': True})
    assert 'requires a dev replay producer' in invalid.value.stderr, (
        'Changes refuses focused qualification combined with a scheduled run'
    )


def test_changes_publishes_cadence_and_fast_groups():
    outputs = CI['changes']['outputs']
    assert outputs['mode'] == '${{ steps.cadence.outputs.mode }}'
    for group in ('core', 'cli', 'app', 'lessons'):
        assert outputs[f'fast_{group}'] == '${{ steps.fast-inputs.outputs.' + group + ' }}'


@pytest.mark.parametrize('job', ['build-macos', 'static-macos', 'report-macos'])
def test_macos_reachable_only_on_full_native_routes(job):
    event = 'workflow_dispatch'
    expected = job != 'static-macos'
    assert active(CI[job], event, **ci_route(CI, event)) is expected, (
        'Full dev dispatch builds and reports on macOS, with static analysis disabled'
    )
    candidate = ci_route(CI, event, bindings={'inputs.release': True})
    assert active(CI[job], event, **candidate) is expected, (
        'The candidate builds and reports on macOS, with static analysis disabled'
    )
    assert not active(CI[job], 'push', **ci_route(CI, 'push', ref='refs/heads/dev'))
    assert not active(
        CI[job],
        'workflow_dispatch',
        **ci_route(CI, 'workflow_dispatch', bindings={'inputs.replay_app_from': '123/1'}),
    )


def test_macos_test_uses_its_build_result():
    event = 'workflow_dispatch'
    route = ci_route(CI, event)
    assert active(CI['test-macos'], event, **route), 'The native build makes macOS tests reachable'
    assert not active(CI['test-macos'], event, states={'build-macos': 'skipped'}, **route), (
        'macOS tests require a successful build'
    )
    report = CI['report-macos']
    step = next(s for s in report['steps'] if s.get('name') == 'C++ unit tests')
    assert active(step, event, **route), 'macOS still reports its C++ tests'


# The intended reader membership and any plan inputs unique to that route.
READER_PLANS = {
    ('build-linux', 'app_archive', 'app-inputs-linux'): {},
    ('build-linux', 'app_archive', 'test-linux'): {},
    ('build-linux', 'app_archive', 'system'): {},
    ('build-linux', 'app_archive', 'builders'): {},
    ('build-linux', 'app_archive', 'cif'): {'needs.changes.outputs.cif': 'true'},
    ('build-linux', 'app_archive', 'selector'): {},
    ('build-linux', 'app_archive', 'performance'): {},
    ('build-linux', 'moc_archive', 'static-linux'): {},
    ('build-macos', 'app_archive', 'test-macos'): {},
    ('build-macos', 'app_archive', 'system-macos'): {'needs.changes.outputs.macos_only': 'true'},
    ('build-macos', 'app_archive', 'cif-macos'): {'needs.changes.outputs.macos_only': 'true'},
    ('build-macos', 'moc_archive', 'static-macos'): {'needs.changes.outputs.static_macos': '1'},
}
READER_CASES = [
    pytest.param(build, archive, job, id=job)
    for build in ARCHIVE_PRODUCERS
    for archive, readers in archive_readers(CI, build).items()
    for job in sorted(readers)
]


@pytest.mark.parametrize(('build', 'archive', 'job'), READER_CASES)
def test_a_red_build_starts_the_jobs_whose_archive_it_kept(build, archive, job):
    event = 'workflow_dispatch'
    route = ci_route(CI, event, bindings={'inputs.scheduled': True})
    route['bindings'] |= READER_PLANS.get((build, archive, job), {})
    kept = f'needs.{build}.outputs.{archive}'
    reader = CI[job]
    downloads = archive_downloads(CI, build)[archive][job]

    def starts(result, upload, **context):
        bound = {**route, 'bindings': route['bindings'] | {kept: upload}}
        states = {build: result}
        if job == 'selector':
            receipt_runs = active(CI['selector-receipt'], event, **bound, **context)
            states['selector-receipt'] = 'success' if receipt_runs else 'skipped'
        return active(reader, event, states=states, **bound, **context)

    assert starts('success', 'success')
    assert starts('failure', 'success'), 'Another red step of the build does not hold the job back'
    full = archive_download_context(
        reader,
        route['bindings']
        | {
            'github.event_name': event,
            'github.ref': route['ref'],
            f'needs.{build}.result': 'failure',
            kept: 'success',
        },
        app_selected=True,
    )
    for step in downloads:
        assert archive_expression(condition_text(step), full), (
            f'{job} must run its {archive} download after a red build with the archive kept'
        )

    if job in {'test-linux', 'test-macos'}:
        core = ci_route(CI, event, bindings={'inputs.core_only': True})
        states = {build: 'success'}
        if job == 'test-linux':
            states['app-inputs-linux'] = 'skipped'
        assert active(reader, event, states=states, **core), (
            f'{job} must still start for its core tests without an app archive'
        )
        without_app = archive_download_context(
            reader,
            core['bindings']
            | {'github.event_name': event, 'github.ref': core['ref'], kept: ''}
            | {f'needs.{name}.result': result for name, result in states.items()},
            app_selected=False,
        )
        for step in downloads:
            assert not archive_expression(condition_text(step), without_app), (
                f'{job} must skip its app download when only core tests are selected'
            )

    assert not starts('failure', 'success', cancelled=True)
    if job == 'selector':
        check_selector_missing_archive(reader, downloads, starts, kept, full)
    else:
        for upload in ('failure', 'skipped', ''):
            assert not starts('failure', upload), 'Without the archive the job does not start'
    route['bindings']['needs.changes.outputs.mode'] = 'content'
    if not job.startswith('test-'):
        assert not starts('failure', 'success'), 'The archive selects no job of another route'


def check_selector_missing_archive(reader, downloads, starts, kept, full):
    guard = selector_archive_guard(reader, downloads)
    assert not archive_expression(condition_text(guard), full), (
        'A kept archive bypasses the selector diagnostic'
    )
    diagnostic = subprocess.run(
        ['bash', '-c', guard['run']], capture_output=True, text=True, timeout=5, check=False
    )
    assert diagnostic.returncode == 1 and (
        '::error::The Linux build job stored no app in this run' in diagnostic.stdout
    ), 'The real guard step fails with a specific missing-archive diagnostic'
    for upload in ('failure', 'skipped', ''):
        assert starts('failure', upload), 'The selector starts to report the missing archive'
        context = full | {kept: upload}
        assert archive_expression(condition_text(guard), context)
        failed_guard = context | {'success()': False, 'failure()': True}
        assert all(
            not archive_expression(condition_text(step), failed_guard) for step in downloads
        ), 'The selector cannot fetch an archive after the guard fails'


@pytest.mark.parametrize('build', ['build-linux', 'build-macos'])
def test_each_archive_output_is_the_result_of_its_upload(build):
    readers = archive_readers(CI, build)
    assert readers == {
        archive: {
            job
            for producer, receipt, job in READER_PLANS
            if (producer, receipt) == (build, archive)
        }
        for archive in ('app_archive', 'moc_archive')
    }, 'The live downloads must match the intended reader sets'
    steps = {step.get('id'): step for step in CI[build]['steps'] if step.get('id')}
    event = 'workflow_dispatch'
    full = {'inputs.scheduled': True}
    if build == 'build-macos':
        full['needs.changes.outputs.static_macos'] = '1'
    for ident, output, name in (
        ('app-archive', 'app_archive', 'edi-app-test-'),
        ('moc-archive', 'moc_archive', '${{ steps.moc.outputs.artifact }}'),
    ):
        assert CI[build]['outputs'][output] == f'${{{{ steps.{ident}.outcome }}}}'
        assert steps[ident]['uses'] == './.github/actions/store'
        assert steps[ident]['with']['artifact'].startswith(name)
        assert steps[ident]['with']['if-no-files-found'] == 'error'
        assert not steps[ident].get('continue-on-error')
        # Test the receipt separately from readers that also accept a green build.
        receipt = {
            'needs': ['changes', build],
            'if': f"needs.{build}.outputs.{output} == 'success'",
        }
        assert active(receipt, event, **ci_route(CI, event, bindings=full)), (
            'The full route must upload the archive before a reader can use its receipt'
        )
        guarded = {**steps[ident], 'if': f'failure() && ({condition_text(steps[ident])})'}
        producer = {
            **CI[build],
            'steps': [guarded if step is steps[ident] else step for step in CI[build]['steps']],
        }
        damaged = CI | {build: producer}
        assert not active(receipt, event, **ci_route(damaged, event, bindings=full)), (
            'A failure-only upload cannot supply a receipt on a green full route'
        )
        receipt['if'] = f"needs.{build}.outputs.{output} == ''"
        for inputs in ({'inputs.pr_cadence': True}, {'inputs.core_only': True}):
            assert active(receipt, event, **ci_route(CI, event, bindings=inputs)), (
                'Fast and core routes have no archive receipts'
            )
    assert not steps['observer'].get('continue-on-error'), 'A failed observer makes the build red'


@pytest.mark.parametrize('selected', [True, False])
def test_fast_checks_use_the_declared_predecessor_receipts(selected):
    event, ref = 'push', 'refs/heads/dev'
    outputs = {
        ('cadence', 'mode'): 'fast',
        ('cadence', 'macos_only'): 'false',
        ('fast-inputs', 'core'): str(selected).lower(),
        ('fast-inputs', 'cli'): 'false',
    }
    assert active(CI['lint'], event, ref, outputs=outputs), 'Fast dev still runs lint'
    assert active(CI['test-linux'], event, ref, outputs=outputs) is selected
    assert active(CI['crysta-sdk'], event, ref, outputs=outputs), 'Fast dev still needs the SDK'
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
    assert active(CI['report'], 'push', states={'changes': 'failure'}), (
        'Report stays reachable when Changes fails'
    )
    with pytest.raises(AssertionError, match='preceding outputs'):
        active({'if': "needs.changes.outputs.mode == 'fast'"}, 'push')
    with pytest.raises(AssertionError, match='preceding outputs'):
        active({'needs': 'changes', 'if': "needs.changes.outputs.unknown == ''"}, 'push')


def test_crysta_macos_suite_runs_on_the_hosted_image():
    assert CRYSTA['full-macos']['runs-on'] == 'macos-15'


@pytest.mark.parametrize('platform', ['Linux', 'macOS', 'Windows'])
@pytest.mark.parametrize('core_only', [True, False])
def test_native_report_checks_only_the_planned_app_and_static_work(platform, core_only):
    event = 'workflow_dispatch'
    route = ci_route(CI, event, bindings={'inputs.core_only': core_only})
    report = CI[f'report-{platform.lower()}']
    static = platform == 'Linux' and not core_only
    assert active(report, event, **route)
    assert active(CI[f'static-{platform.lower()}'], event, **route) is static, (
        'The full native route runs static analysis only on Linux'
    )
    bindings = {
        **route['bindings'],
        'env.APP_PLATFORM': platform,
        'env.STATIC_PARTS': '3' if platform == 'Linux' else '0',
    }
    outputs = {('inputs', 'run'): str(not core_only).lower()}
    report_route = {**route, 'outputs': outputs, 'bindings': bindings}
    steps = {step.get('name'): step for step in report['steps']}
    app = (
        'App cases on Windows'
        if platform == 'Windows'
        else "qmllint over edi's QML (zero warnings)"
    )
    for name, expected in {
        app: not core_only,
        'The static parts processed every unit of the full build with zero findings': static,
    }.items():
        assert active(steps[name], event, **report_route) is expected, (
            'The platform report checks only the work selected for the route'
        )
    assert active(steps['C++ unit tests'], event, **route)


def test_webassembly_report_runs_on_full_even_with_a_skipped_build():
    event = 'workflow_dispatch'
    report = CI['report-webassembly']
    states = {'build-webassembly': 'skipped'}
    assert active(report, event, states=states, **ci_route(CI, event))
    core = ci_route(CI, event, bindings={'inputs.core_only': True})
    assert not active(report, event, states=states, **core)


@pytest.mark.parametrize(
    ('platform', 'mode', 'static_parts', 'stage', 'result', 'expected'),
    [
        ('Linux', 'core', 0, 'static', 'skipped', 0),
        ('Linux', 'core', 0, 'static', None, 0),
        ('Linux', 'full', 1, 'static', 'success', 0),
        ('Linux', 'full', 1, 'static', 'skipped', 1),
        ('Linux', 'full', 1, 'static', None, 1),
        ('Windows', 'full', 0, 'static', 'skipped', 0),
        ('macOS', 'full', 0, 'static', None, 0),
        ('Windows', 'full', 0, 'static', 'failure', 1),
        ('macOS', 'full', 0, 'static', 'cancelled', 1),
        ('Windows', 'core', 0, 'test', 'skipped', 1),
        ('Windows', 'core', 0, 'test', None, 1),
        ('Windows', 'full', 0, 'build', 'skipped', 1),
    ],
)
def test_platform_report_verdict_tracks_the_plan(
    monkeypatch, platform, mode, static_parts, stage, result, expected
):
    names = {
        'build': f'build · {platform}',
        'test': f'test · {platform} · 1/2',
        'static': f'static · {platform} · 1/1',
    }
    jobs = [{'name': name, 'conclusion': 'success'} for key, name in names.items() if key != stage]
    if stage != 'test' or result is not None:
        jobs.append({'name': f'test · {platform} · 2/2', 'conclusion': 'success'})
    if result is not None:
        jobs.append({'name': names[stage], 'conclusion': result})
    monkeypatch.setattr(run_report, 'jobs', lambda *_: jobs)
    monkeypatch.setattr(
        sys,
        'argv',
        ['run_report.py', '--run', '1', '--summary', '', '--platform', platform, '--mode', mode],
    )
    monkeypatch.setenv('GITHUB_REPOSITORY', 'enhantica/edi')
    monkeypatch.setenv('GITHUB_TOKEN', 'fixture-token')
    monkeypatch.setenv('STATIC_PARTS', str(static_parts))
    assert run_report.main() == expected, (
        'A platform report requires planned stages and reports any failed or cancelled stage'
    )


REPORT_WITH_JOBS = """
import json, os, runpy, sys
sys.path.insert(0, 'tools/ci')
if sys.argv[1].endswith('run_report.py'):
    import run_report
    run_report.jobs = lambda *_: json.loads(os.environ['FOUND_JOBS'])
    sys.argv = sys.argv[1:]
    sys.exit(run_report.main())
sys.argv = sys.argv[1:]
runpy.run_path(sys.argv[0], run_name='__main__')
"""


ASSISTANT_PARTS = {
    'assistant_load_night': 'Check the project-load cases of this Linux night part',
    'assistant_ui': "Check the assistant's interface",
    'assistant_ui_slow': 'Check the slow shown Auto fit cases',
    'assistant_ui_sequence': 'Check the shown Auto fit sequence cases',
}


@pytest.mark.parametrize('unit', ASSISTANT_PARTS)
@pytest.mark.parametrize(
    ('conclusion', 'expected'), [('success', 0), ('cancelled', 1), ('skipped', 1), (None, 1)]
)
def test_the_linux_night_report_requires_each_assistant_part(tmp_path, unit, conclusion, expected):
    root = WORKFLOWS.parents[1]

    def planned(*arguments: str) -> list[str]:
        done = subprocess.run(
            [sys.executable, 'tools/ci/ci_shard.py', *arguments],
            cwd=root,
            check=True,
            capture_output=True,
            text=True,
        )
        return json.loads(done.stdout)

    parts = planned('unit-matrix', 'Linux', 'night', unit)
    assert len(parts) > 1, 'Each group has several parts'
    others = [
        planned('unit-matrix', 'Linux', 'night', other)
        for other in ASSISTANT_PARTS
        if other != unit
    ]
    assert not {part for other in others for part in other} & set(parts), (
        'and shares them with no other group'
    )
    name = ASSISTANT_PARTS[unit]
    steps = [] if conclusion is None else [{'name': name, 'conclusion': conclusion}]
    result = 'success' if conclusion == 'success' else 'cancelled'
    done = [{'name': name, 'conclusion': 'success'}]
    jobs = [
        {'name': f'test · Linux · {part}', 'conclusion': 'success', 'steps': done}
        for part in parts[:-1]
    ]
    jobs.append({'name': f'test · Linux · {parts[-1]}', 'conclusion': result, 'steps': steps})
    script = tmp_path / 'report.py'
    script.write_text(REPORT_WITH_JOBS, encoding='utf-8')
    shim = tmp_path / 'python3'
    shim.write_text(
        '#!/bin/sh\n'
        f'case "$1" in *run_report.py) exec "{sys.executable}" "{script}" "$@" ;; esac\n'
        f'exec "{sys.executable}" "$@"\n',
        encoding='utf-8',
    )
    shim.chmod(0o755)
    step = next(s for s in CI['report-linux']['steps'] if s.get('name') == name)
    env = os.environ | {
        'PATH': f'{tmp_path}{os.pathsep}{os.environ["PATH"]}',
        'FOUND_JOBS': json.dumps(jobs),
        'APP_PLATFORM': 'Linux',
        'GITHUB_REPOSITORY': 'enhantica/edi',
        'GITHUB_RUN_ID': '1',
        'GITHUB_TOKEN': 'fixture-token',
        'GITHUB_STEP_SUMMARY': str(tmp_path / 'summary.md'),
    }
    done = subprocess.run(
        ['bash', '-e', '-o', 'pipefail', '-c', step['run']],
        cwd=root,
        env=env,
        check=False,
        capture_output=True,
        text=True,
    )
    print(done.stdout, done.stderr)
    assert done.returncode == expected, 'A group that was cut or did not run is red'


def assistant_selectors(tmp_path, names, rows=(), program='runner'):
    root = WORKFLOWS.parents[1]
    listing = tmp_path / 'functions'
    listing.write_text(''.join(f'{name}()\n' for name in names), encoding='utf-8')
    tags = tmp_path / 'tags'
    tags.write_text(''.join(f'Suite {row}\n' for row in rows), encoding='utf-8')
    runner = tmp_path / program
    runner.write_text(
        f'#!/bin/sh\n[ "$1" = -functions ] && exec cat "{listing}"\n'
        f'[ "$1" = -datatags ] && exec cat "{tags}"\nprintf "%s\\n" "$@"\n',
        encoding='utf-8',
    )
    runner.chmod(0o755)

    def ran(mode: str, part: str = '1/1') -> list[str]:
        done = subprocess.run(
            ['bash', 'tools/ci/app-test-assistant-ui.sh', str(runner)],
            cwd=root,
            env=os.environ | {'EDI_ASSISTANT_UI_CASES': mode, 'EDI_ASSISTANT_UI_PART': part},
            check=True,
            capture_output=True,
            text=True,
        )
        return done.stdout.splitlines()

    return ran


def assistant_functions(source):
    declared = re.findall(
        r'^    void (\w+)\(\) \{', source.read_text(encoding='utf-8'), re.MULTILINE
    )
    return list(dict.fromkeys(declared))


@pytest.mark.skipif(os.name == 'nt', reason='the script runs on Linux and macOS')
@pytest.mark.parametrize(
    'modes',
    [('ordinary', 'shown', 'sequence'), ('ordinary', 'shown-sequence')],
)
def test_the_assistant_groups_run_every_function_once(tmp_path, modes):
    root = WORKFLOWS.parents[1]
    names = assistant_functions(root / 'app/tests/assistant_ui_tests.cpp')
    ran = assistant_selectors(tmp_path, names)
    groups = [ran(mode) for mode in modes]
    assert all(groups), 'Each interface part has tests to run'
    together = [line for group in groups for line in group]
    assert sorted(together) == sorted(ran('all')), 'The split keeps every original invocation'
    assert len(together) == len(set(together)), 'No selector runs twice'
    assert {line.split(':')[0] for line in together} - {'--companion-suites'} == set(names), (
        'The split still covers every listed function'
    )


NIGHT_MODES = {
    'assistant_ui': 'ordinary',
    'assistant_ui_slow': 'shown',
    'assistant_ui_sequence': 'sequence',
    'assistant_load_night': 'load',
}


def night_parts(program):
    """The mode and the part K/N of each Linux night job that runs cases of this program."""
    units = ci_shard.table()['night_apart']['Linux']
    for unit, mode in NIGHT_MODES.items():
        if (mode == 'load') != (program == 'load_attempt'):
            continue
        step = next(
            s
            for s in CI['test-linux']['steps']
            if mode in (s.get('env') or {}).get('EDI_ASSISTANT_UI_CASES', '')
            and f'outputs.{unit} ' in s.get('if', '')
        )
        assert step['env']['EDI_ASSISTANT_UI_PART'] == '${{ steps.shard.outputs.unit_part }}'
        count = units.count(unit)
        yield from ((mode, f'{number}/{count}') for number in range(1, count + 1))


@pytest.mark.skipif(os.name == 'nt', reason='the script runs on Linux and macOS')
@pytest.mark.parametrize('program', ['assistant_ui', 'load_attempt'])
def test_the_linux_night_parts_run_every_case_once_within_their_time(tmp_path, program):
    root = WORKFLOWS.parents[1]
    names = assistant_functions(root / f'app/tests/{program}_tests.cpp')
    seconds = json.loads((root / 'tools/ci/assistant-seconds.json').read_text(encoding='utf-8'))
    known = {
        name: took if isinstance(took, dict) else {'': took}
        for name, took in seconds[f'edi_{program}_tests'].items()
    }
    every = [(name, tag) for name in names for tag in known.get(name, {'': 0})]
    rows = [f'{name} {tag}'.rstrip() for name, tag in every]
    ran = assistant_selectors(tmp_path, names, rows, f'edi_{program}_tests')
    cases = []
    for mode, number in night_parts(program):
        part = []
        for selector in ran(mode, number):
            name, _, tag = selector.partition(':')
            part += [case for case in every if case[0] == name and tag in {'', case[1]}]
        took = sum(known.get(name, {}).get(tag, 0) for name, tag in part)
        assert 0 < took <= 15 * 60, f'{mode} {number} takes {took / 60:.0f} minutes'
        cases += part
    assert sorted(cases) == sorted(every), 'Every case is in exactly one part'


@pytest.mark.skipif(os.name == 'nt', reason='the script runs on Linux and macOS')
def test_the_load_attempt_steps_run_every_function_once_in_order(tmp_path):
    root = WORKFLOWS.parents[1]
    names = assistant_functions(root / 'app/tests/load_attempt_tests.cpp')
    ran = assistant_selectors(tmp_path, names)
    groups = [ran(mode) for mode in ('load-first', 'load-middle', 'load-last')]
    assert all(groups), 'Each load step has tests to run'
    assert [name for group in groups for name in group] == names, (
        'Every listed load function runs once, in its original order'
    )


@pytest.mark.parametrize(
    ('cadence', 'fault', 'expected'),
    [
        ('push', '', 0),
        ('push', 'part missing', 1),
        ('push', 'part failed', 1),
        ('push', 'step skipped', 1),
        ('push', 'step absent', 1),
        ('push', 'step on another part', 1),
        ('push', 'shown step skipped', 1),
        ('push', 'load step absent', 1),
        ('platform', '', 0),
        ('platform', 'part missing', 1),
        ('platform', 'part failed', 1),
    ],
)
def test_the_macos_report_requires_every_planned_part(tmp_path, cadence, fault, expected):
    root = WORKFLOWS.parents[1]
    planned = subprocess.run(
        [sys.executable, 'tools/ci/ci_shard.py', 'matrix', 'macOS', cadence],
        cwd=root,
        check=True,
        capture_output=True,
        text=True,
    ).stdout
    parts = json.loads(planned)
    interface = "Check the assistant's interface"
    units = {
        'assistant_ui': [interface],
        'assistant_ui_long': ['Check the shown and sequence assistant interface cases on macOS'],
        'assistant_load': [
            'Check the first project-load cases',
            'Check the middle project-load cases',
            'Check the remaining project-load cases',
        ],
    }
    absent = {'step absent': interface, 'load step absent': units['assistant_load'][1]}
    skipped = {'step skipped': interface, 'shown step skipped': units['assistant_ui_long'][0]}
    jobs = [{'name': f'{stage} · macOS', 'conclusion': 'success'} for stage in ('native', 'build')]
    plan = ci_shard.plan(ci_shard.table(), 'macOS', cadence)
    assert len(plan) == len(parts), 'The workflow matrix and plan name the same number of parts'
    for part, assignment in zip(parts, plan, strict=True):
        if part == parts[-1] and fault == 'part missing':
            continue
        steps = [
            {'name': name, 'conclusion': 'skipped' if skipped.get(fault) == name else 'success'}
            for unit in assignment['units']
            for name in units.get(unit, ())
            if cadence == 'push'
            and absent.get(fault) != name
            and (name != interface or fault != 'step on another part')
        ]
        if part == parts[0] and fault == 'step on another part':
            steps.append({'name': interface, 'conclusion': 'success'})
        jobs.append({'name': f'test · macOS · {part}', 'conclusion': 'success', 'steps': steps})
    if fault == 'part failed':
        jobs[-2]['conclusion'] = 'failure'
    script = tmp_path / 'report.py'
    script.write_text(REPORT_WITH_JOBS, encoding='utf-8')
    shim = tmp_path / 'python3'
    shim.write_text(f'#!/bin/sh\nexec "{sys.executable}" "{script}" "$@"\n', encoding='utf-8')
    shim.chmod(0o755)
    step = next(
        s
        for s in CI['report-macos']['steps']
        if s.get('name') == "Every job's and step's result on this platform"
    )
    env = os.environ | {
        'PATH': f'{tmp_path}{os.pathsep}{os.environ["PATH"]}',
        'FOUND_JOBS': json.dumps(jobs),
        'APP_PLATFORM': 'macOS',
        'MODE': 'full',
        'CI_CADENCE': 'night',
        'MACOS_CADENCE': cadence,
        'MACOS_TEST_SHARDS': planned,
        'GITHUB_REPOSITORY': 'enhantica/edi',
        'GITHUB_RUN_ID': '1',
        'GITHUB_TOKEN': 'fixture-token',
        'GITHUB_STEP_SUMMARY': str(tmp_path / 'summary.md'),
    }
    done = subprocess.run(
        ['bash', '-e', '-o', 'pipefail', '-c', step['run']],
        cwd=root,
        env=env,
        check=False,
        capture_output=True,
        text=True,
    )
    print(done.stdout, done.stderr)
    assert done.returncode == expected, 'The report requires the planned parts and their steps'
