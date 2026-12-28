# SPDX-License-Identifier: BSD-3-Clause
"""Nightly system coverage still receives an app when its optional observer fails."""

import inspect
import re
import subprocess
import sys
from pathlib import Path

import pytest
import yaml

from tests.fixtures.e04_t1 import project_actor
from tests.integration.app.test_single_crystal_views import app_result
from tests.system.py.ci_execution_contract import archive_output_bindings, render, value

ROOT = Path(__file__).resolve().parents[3]
APP_CONSUMERS = {'build-linux': 'system', 'build-macos': 'test-macos'}
APP_SHARDS = {
    'build-linux': {'app-inputs-linux', 'test-linux', 'system', 'builders', 'cif'},
    'build-macos': {'test-macos', 'system-macos', 'cif-macos'},
}
STATIC_SHARDS = {'build-linux': {'static-linux'}, 'build-macos': {'static-macos'}}
BUILD_PLATFORMS = [('build-linux', 'Linux'), ('build-macos', 'macOS')]


def eligible(step, context):
    condition = step.get('if') or 'success()'
    qualified = re.search(r'\b(?:always|cancelled|failure|success)\(\)', condition)
    return (qualified or context['success()']) and value(condition, context)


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
    shards = APP_SHARDS[job] | STATIC_SHARDS[job]
    assert all(job in jobs[shard]['needs'] for shard in shards), (
        'Every archive reader waits for the build that produces its inputs'
    )
    return {shard for shard in shards if eligible(jobs[shard], context)}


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
    assert all(not eligible(step, {**context, 'cancelled()': True}) for step in (pack, upload)), (
        'A cancelled app job must not publish the system-test inputs'
    )
    assert not observer.get('continue-on-error') and not producer.get('continue-on-error'), (
        'The observer failure must remain a failed build in the run report'
    )
    context |= {'steps.app-archive.outcome': 'success', 'steps.moc-archive.outcome': 'success'}
    assert started_shards(jobs, job, producer, context) == APP_SHARDS[job] | STATIC_SHARDS[job], (
        'A red build with both uploads kept must leave all nightly archive readers eligible'
    )


@pytest.mark.parametrize(('job', 'platform'), BUILD_PLATFORMS)
def test_nightly_archive_readers_require_their_own_kept_upload(job, platform):
    workflow = yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text(encoding='utf-8'))
    jobs = workflow['jobs']
    producer = jobs[job]
    context = build_context(platform)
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
        if actor == 'single-crystal-views':
            selector = command[-3]
            launches.append(selector)
            if selector.endswith(':timed-out'):
                raise subprocess.TimeoutExpired(command, kwargs['timeout'])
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
        monkeypatch.setattr(project_actor, 'project_cases_for_session', lambda _: ('fixture',))
        result = project_actor.run_projects(object(), sys.executable, str(tmp_path))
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
