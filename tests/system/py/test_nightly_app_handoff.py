# SPDX-License-Identifier: BSD-3-Clause
"""Nightly system coverage still receives an app when its optional observer fails."""

import inspect
import subprocess
import sys
from pathlib import Path

import pytest
import yaml

from tests.fixtures.e04_t1 import project_actor
from tests.fixtures.e09_t75_workflow import (
    ARCHIVE_OUTPUTS,
    archive_download_context,
    archive_downloads,
    archive_readers,
    archive_step_context,
    ci_route,
    condition_text,
    selector_archive_guard,
)
from tests.integration.app.test_single_crystal_views import app_result
from tests.system.py.ci_execution_contract import (
    archive_output_bindings,
    producer_receipt_bindings,
    render,
    value,
)

ROOT = Path(__file__).resolve().parents[3]
APP_CONSUMERS = {'build-linux': 'system', 'build-macos': 'test-macos'}
APP_SHARDS = {
    'build-linux': {'app-inputs-linux', 'test-linux', 'system', 'builders', 'cif', 'selector'},
    'build-macos': {'test-macos', 'system-macos', 'cif-macos'},
}
STATIC_SHARDS = {'build-linux': {'static-linux'}, 'build-macos': {'static-macos'}}
BUILD_PLATFORMS = [('build-linux', 'Linux'), ('build-macos', 'macOS')]


def eligible(step, context):
    return value(condition_text(step), context)


def app_steps(workflow, job):
    steps = workflow['jobs'][job]['steps']
    (observer,) = [step for step in steps if step.get('id') == 'observer']
    (pack,) = [step for step in steps if step.get('id') == 'app-artifact']
    (upload,) = [
        step
        for step in steps
        if step.get('with', {}).get('artifact', '').startswith('edi-app-test-')
    ]
    assert steps.index(observer) < steps.index(pack) < steps.index(upload), (
        'The app archive is packed after observing the optional observer outcome and then uploaded'
    )
    return observer, pack, upload


def moc_upload_step(producer):
    (upload,) = [
        step
        for step in producer['steps']
        if step.get('with', {}).get('path') == 'build/moc-artifact'
    ]
    return upload


def build_context(platform):
    return {
        'runner.os': platform,
        'env.APP_PLATFORM': platform,
        'github.repository': 'enhantica/edi',
        'github.event_name': 'workflow_dispatch',
        'github.event.pull_request.head.repo.full_name': None,
        'github.event.pull_request.head.repo.fork': None,
        'inputs.scheduled': True,
        'needs.changes.outputs.mode': 'full',
        'needs.changes.outputs.macos_only': str(platform == 'macOS').lower(),
        'needs.changes.outputs.test_cadence': 'night',
        'needs.changes.outputs.cif': 'true',
        'needs.changes.outputs.fast_core': 'false',
        'needs.changes.outputs.fast_cli': 'false',
        'needs.changes.outputs.static_macos': '1',
        'needs.app-inputs-linux.result': 'success',
        'needs.selector-receipt.result': 'success',
        'steps.apphost.outcome': 'success',
        'steps.observer.outcome': 'failure',
        'steps.app-artifact.outcome': 'success',
        'steps.moc.outcome': 'success',
        'success()': False,
        'cancelled()': False,
        'failure()': True,
    }


def started_shards(jobs, job, producer, context, *, result='failure'):
    outputs = archive_output_bindings(job, producer, context)
    context = {**context, **outputs, f'needs.{job}.result': result}
    downloads = archive_downloads(jobs, job)
    assert {receipt: set(readers) for receipt, readers in downloads.items()} == {
        'app_archive': APP_SHARDS[job],
        'moc_archive': STATIC_SHARDS[job],
    }, 'The jobs downloading the producer archives must match the intended reader sets'
    started = set()
    for receipt, readers in downloads.items():
        for shard, steps in readers.items():
            reader = jobs[shard]
            if not eligible(reader, context):
                continue
            preceding = archive_download_context(reader, context, app_selected=True)
            if shard == 'selector':
                guard = selector_archive_guard(reader, steps)
                if eligible(guard, preceding):
                    failed_guard = preceding | {'success()': False, 'failure()': True}
                    assert not any(eligible(step, failed_guard) for step in steps), (
                        'A selector job that reports a missing app must skip the archive download'
                    )
                    continue
            started.add(shard)
            for step in steps:
                assert eligible(step, preceding), (
                    f'{shard} must run its {receipt} download when a red build kept the archive'
                )
    return started


@pytest.mark.parametrize(('job', 'platform'), BUILD_PLATFORMS)
def test_failed_observer_does_not_starve_the_nightly_system_shards(job, platform):
    workflow = yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text(encoding='utf-8'))
    observer, pack, upload = app_steps(workflow, job)
    jobs = workflow['jobs']
    producer = jobs[job]
    moc_upload = moc_upload_step(producer)
    context = build_context(platform)
    assert all(eligible(step, context) for step in (pack, upload, moc_upload)), (
        'A failed observer must still allow packing the app and publishing both archives'
    )
    assert all(
        not eligible(step, {**context, 'cancelled()': True}) for step in (pack, upload, moc_upload)
    ), 'A cancelled app job must not publish the system-test inputs'
    assert not observer.get('continue-on-error') and not producer.get('continue-on-error'), (
        'The observer failure must remain a failed build in the run report'
    )
    before_observer = context | {'success()': True, 'failure()': False}
    scenario = archive_step_context(producer, before_observer, value, {'observer': 'failure'})
    assert scenario['failure()'], 'An observer failure stays a failed step on the full route'
    assert started_shards(jobs, job, producer, scenario) == APP_SHARDS[job] | STATIC_SHARDS[job], (
        'A red build with both uploads kept must leave all nightly archive readers eligible'
    )
    for kind, expected in (('app', STATIC_SHARDS[job]), ('moc', APP_SHARDS[job])):
        one_upload = archive_step_context(
            producer, before_observer, value, {'observer': 'failure', f'{kind}-archive': 'failure'}
        )
        assert started_shards(jobs, job, producer, one_upload) == expected, (
            'A failed observer and a failed upload leave only the other archive readers eligible'
        )


def check_green_archive_route(jobs, job, platform):
    producer = jobs[job]
    event = 'workflow_dispatch'
    planned = ci_route(jobs, event, bindings={'inputs.scheduled': True})
    context = {
        **build_context(platform),
        **planned['bindings'],
        'success()': True,
        'failure()': False,
    }
    if platform == 'macOS':
        context['needs.changes.outputs.static_macos'] = '1'
    prefix = f'needs.{job}.outputs.'
    keys = [prefix + output for output in ARCHIVE_OUTPUTS]

    def receipts(candidate, plan):
        bound = producer_receipt_bindings({'jobs': candidate}, plan)
        return tuple(bound.get(key, '') for key in keys)

    assert receipts(jobs, context) == ('success', 'success'), (
        'A green full producer publishes both archive receipts through their real upload steps'
    )
    for upload, expected in (('app-archive', ('', 'success')), ('moc-archive', ('success', ''))):
        guarded = {
            **producer,
            'steps': [
                {**step, 'if': f'failure() && ({condition_text(step)})'}
                if step.get('id') == upload
                else step
                for step in producer['steps']
            ],
        }
        assert receipts(jobs | {job: guarded}, context) == expected, (
            'A failure-only upload cannot supply a receipt on a green full route'
        )
    for inputs in ({'inputs.pr_cadence': True}, {'inputs.core_only': True}):
        planned = ci_route(jobs, event, bindings=inputs)
        assert receipts(jobs, context | planned['bindings']) == ('', ''), (
            'Fast and core routes have no archive receipts'
        )


def check_reader_controls(jobs, job):
    reader = APP_CONSUMERS[job]
    original = jobs[reader]
    # Keep the archive download and dependency but restore the old result-only guard.
    added = {**original, 'if': f"needs.{job}.result == 'success'"}
    expected = archive_readers(jobs, job)
    assert archive_readers(jobs | {'new-reader': added}, job) == {
        **expected,
        'app_archive': expected['app_archive'] | {'new-reader'},
    }, 'The census detects a new reader even when its old guard would hold it after a red build'
    no_download = {
        **original,
        'steps': [
            step
            for step in original['steps']
            if not step.get('uses', '').startswith('actions/download-artifact@')
        ],
    }
    assert archive_readers(jobs | {reader: no_download}, job) == {
        **expected,
        'app_archive': expected['app_archive'] - {reader},
    }, 'A job with its download removed no longer counts as an archive reader'
    no_dependency = {**original, 'needs': [name for name in original['needs'] if name != job]}
    with pytest.raises(AssertionError, match=f'{reader} must depend on {job}'):
        archive_readers(jobs | {reader: no_dependency}, job)


def check_core_download(jobs, job, context):
    core = ci_route(jobs, 'workflow_dispatch', bindings={'inputs.core_only': True})
    test_shard = job.replace('build-', 'test-', 1)
    reader = jobs[test_shard]
    route = (
        context
        | core['bindings']
        | {
            'github.ref': core['ref'],
            f'needs.{job}.result': 'success',
            f'needs.{job}.outputs.app_archive': '',
            'needs.app-inputs-linux.result': 'skipped',
            'success()': job == 'build-macos',
            'failure()': False,
        }
    )
    assert eligible(reader, route), (
        f'{test_shard} must still start for its core tests without an app archive'
    )
    without_app = archive_download_context(reader, route, app_selected=False)
    for step in archive_downloads(jobs, job)['app_archive'][test_shard]:
        assert not eligible(step, without_app), (
            f'{test_shard} must skip its app download when only core tests are selected'
        )


@pytest.mark.parametrize(('job', 'platform'), BUILD_PLATFORMS)
def test_nightly_archive_readers_require_their_own_kept_upload(job, platform):
    workflow = yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text(encoding='utf-8'))
    jobs = workflow['jobs']
    producer = jobs[job]
    check_green_archive_route(jobs, job, platform)
    check_reader_controls(jobs, job)
    context = build_context(platform)
    check_core_download(jobs, job, context)

    for outcome in ('failure', 'skipped'):
        for unavailable, available, expected in (
            ('app', 'moc', STATIC_SHARDS[job]),
            ('moc', 'app', APP_SHARDS[job]),
        ):
            one_kept = {
                **context,
                f'steps.{unavailable}-archive.outcome': outcome,
                f'steps.{unavailable}-archive.conclusion': (
                    'success' if outcome == 'failure' else outcome
                ),
                f'steps.{available}-archive.outcome': 'success',
            }
            assert started_shards(jobs, job, producer, one_kept) == expected, (
                'A failed or skipped upload only blocks its own readers, regardless of conclusion'
            )
        neither_kept = {
            **context,
            'steps.app-archive.outcome': outcome,
            'steps.moc-archive.outcome': outcome,
        }
        assert not started_shards(jobs, job, producer, neither_kept), (
            'A failed or skipped pair of uploads leaves no archive reader eligible'
        )

    early_failure = {
        **context,
        'steps.apphost.outcome': 'failure',
        'steps.observer.outcome': 'skipped',
        'steps.app-artifact.outcome': 'skipped',
        'steps.moc.outcome': 'skipped',
    }
    _, pack, upload = app_steps(workflow, job)
    assert all(
        not eligible(step, early_failure) for step in (pack, upload, moc_upload_step(producer))
    ), 'After failure before either archive is prepared, neither upload is eligible'
    assert not started_shards(jobs, job, producer, early_failure), (
        'An early failed build with no upload outcomes starts no archive reader'
    )
    kept = {
        **context,
        'steps.app-archive.outcome': 'success',
        'steps.moc-archive.outcome': 'success',
    }
    cancelled = {**kept, 'cancelled()': True, 'failure()': False}
    assert not started_shards(jobs, job, producer, cancelled, result='cancelled'), (
        'A cancelled run starts no archive reader even with both archives already available'
    )

    for published in (
        {},
        {name + '_typo': expression for name, expression in producer['outputs'].items()},
        dict.fromkeys(('app_archive', 'moc_archive'), '${{ steps.misspelled.outcome }}'),
    ):
        damaged = {**producer, 'outputs': published}
        bindings = archive_output_bindings(job, damaged, kept)
        resolved = tuple(
            value(f'needs.{job}.outputs.{name}', bindings)
            for name in ('app_archive', 'moc_archive')
        )
        assert resolved == ('', ''), (
            'GitHub Actions dereferences an absent job output or step outcome to an empty string'
        )
        assert not started_shards(jobs, job, damaged, kept), (
            'Missing or misspelled outputs and step IDs cannot stand in for kept archives'
        )


@pytest.mark.parametrize('actor', ['project-inventory', 'single-crystal-views'])
def test_qt_diagnostic_capture_preserves_the_child_status_and_valid_receipt(
    monkeypatch, tmp_path, actor
):
    marker = b'PASS   : completed-case'
    # The project walk starts its programs side by side, so it opens them without `run`.
    entry = 'Popen' if actor == 'project-inventory' else 'run'
    launch = getattr(subprocess, entry)
    launches = []

    def launch_fixture(command, **kwargs):
        selector = command[-3]
        launches.append(selector)
        if selector.endswith(':timed-out'):
            if actor == 'single-crystal-views':
                raise subprocess.TimeoutExpired(command, kwargs['timeout'])
            return launch([sys.executable, '-c', 'import time; time.sleep(10)'], **kwargs)
        return launch(
            [
                sys.executable,
                '-c',
                'import os; os.write(1, ' + repr(marker + b'\ncut: \xe2\n') + ');'
                'os.write(2, ' + repr(b'error: \xb2\n') + '); raise SystemExit(17)',
            ],
            **kwargs,
        )

    monkeypatch.setattr(subprocess, entry, launch_fixture)
    if actor == 'project-inventory':
        cases = ('fixture:timed-out', 'fixture:completed')
        monkeypatch.setattr(project_actor, 'project_cases_for_session', lambda _: cases)
        start = project_actor.started
        monkeypatch.setattr(
            project_actor, 'started', lambda commands, envs, _limit, ended: (
                start(commands, envs, 1, ended)
            ),
        )
        with project_actor.run_projects(object(), sys.executable, str(tmp_path)) as running:
            with pytest.raises(subprocess.TimeoutExpired):
                project_actor.project_result(running[cases[0]])
            result = project_actor.project_result(running[cases[1]])
    else:
        monkeypatch.setenv('EDI_APP_TEST_RUNNER', sys.executable)
        monkeypatch.delenv('EDI_SINGLE_CRYSTAL_FUNCTIONS', raising=False)
        observe = inspect.unwrap(app_result)()
        assert not launches, 'Constructing the fixture must not start any native observer'
        function = 'test_chart_table_and_sidebar'
        with pytest.raises(subprocess.TimeoutExpired):
            observe(function, 'timed-out')
        result = observe(function, 'completed')
        assert observe(function, 'completed') is result, (
            'Only equivalent Qt selectors may share a cached receipt'
        )
        assert launches == [
            f'SingleCrystalViews::{function}:timed-out',
            f'SingleCrystalViews::{function}:completed',
        ], 'A timed-out Qt row must leave the next selected row runnable'
    assert result.returncode == 17 and marker.decode() in result.stdout, (
        'The native actor preserves child failure and complete Qt receipt lines when output is cut'
    )
    assert r'\xe2' in result.stdout and r'\xb2' in result.stderr, (
        'Invalid diagnostic bytes remain identifiable without interrupting Qt receipt decoding'
    )


@pytest.mark.parametrize('job', ['build-linux', 'build-macos'])
def test_optional_tutorial_observer_has_a_separate_handoff_from_the_required_app(job):
    workflow = yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text(encoding='utf-8'))
    observer, pack, upload = app_steps(workflow, job)
    optional = pack['env']['OBSERVER']
    for outcome, expected in (('success', '--observer'), ('failure', ''), ('skipped', '')):
        assert render(optional, {'steps.observer.outcome': outcome}) == expected, (
            'Only a completed observer may be included in the otherwise required archive'
        )
    assert 'tutorial-transactions' in observer['run'] and (
        'app_test_artifact.py pack ${OBSERVER:+--observer}' in pack['run']
    ), 'The observer outcome controls inclusion in the actual app pack command'
    consumer = workflow['jobs'][APP_CONSUMERS[job]]
    (download,) = [step for step in consumer['steps'] if step.get('id') == 'app-artifact']
    (restore,) = [
        step for step in consumer['steps'] if 'app_test_artifact.py restore' in step.get('run', '')
    ]
    assert upload['with']['path'] == download['with']['path'], (
        'Ordinary shards restore the same required app archive even without the observer'
    )
    assert '--observer' not in restore['run'] and not restore.get('continue-on-error'), (
        'The ordinary app restore verifies the archive without requiring the optional observer'
    )
