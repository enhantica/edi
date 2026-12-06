# SPDX-License-Identifier: BSD-3-Clause
"""Documentation reuse admission, without network or native compilation."""

import importlib.util
import json
import os
import tempfile
from pathlib import Path
from subprocess import CompletedProcess
from unittest.mock import patch

import pytest

ROOT = Path(__file__).resolve().parents[3]


def module(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / 'tools/ci' / f'{name}.py')
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


finder = module('find_native_artifact')
native = module('edi_native')


def run(number, **changes):
    return {
        'id': number,
        'head_sha': 'a' * 40,
        'head_repository': {'full_name': 'enhantica/edi'},
        'status': 'completed',
    } | changes


def artifact(name='edi-native-linux-64', *, expired=False):
    return {'name': name, 'expired': expired}


def find_mocked(runs, artifacts):
    calls = []

    def api(path):
        calls.append(path)
        if '/workflows/ci.yml/' in path:
            return [{'workflow_runs': runs}, {'workflow_runs': []}]
        if '/workflows/installers.yml/' in path:
            return [{'workflow_runs': []}]
        number = int(path.split('/runs/')[1].split('/')[0])
        return [{'artifacts': artifacts.get(number, [])}]

    with patch.object(finder, 'api', api):
        selected = finder.find('enhantica/edi', 'a' * 40, 'linux-64')
    return selected, calls


def test_newest_completed_matching_artifact():
    selected, calls = find_mocked(
        [run(20), run(21), run(22)],
        {20: [artifact()], 21: [artifact()], 22: [artifact(expired=True)]},
    )
    assert selected == '21'
    assert not any('/runs/20/' in call for call in calls)


def test_foreign_or_running_runs_and_other_platforms_are_not_reused():
    selected, _ = find_mocked(
        [
            run(20, head_sha='b' * 40),
            run(21, status='in_progress'),
            run(22, head_repository={'full_name': 'someone/edi'}),
            run(23),
        ],
        {
            20: [artifact()],
            21: [artifact()],
            22: [artifact()],
            23: [artifact('edi-native-osx-arm64')],
        },
    )
    assert not selected


def test_absent_artifact_builds_without_waiting():
    assert not find_mocked([], {})[0]
    assert not find_mocked([run(20)], {})[0]


def app_job(number, attempt, platform, **changes):
    return {
        'name': f'build · {platform}',
        'head_sha': 'a' * 40,
        'run_id': number,
        'run_attempt': attempt,
        'status': 'completed',
        'conclusion': 'success',
        'steps': [{'name': finder.APP_LINT, 'conclusion': 'success'}],
    } | changes


def find_app(
    monkeypatch, platform, producer, candidates, *, reader='99', attempt='1', requested=None
):
    monkeypatch.setenv('GITHUB_RUN_ID', reader)
    monkeypatch.setenv('GITHUB_RUN_ATTEMPT', attempt)
    artifacts = [artifact(f'edi-app-test-{platform}-{a}') for a in candidates]

    def api(path):
        if '/workflows/ci.yml/' in path:
            assert 'status=' not in path, 'A successful producer may precede its test shards'
            return [{'workflow_runs': [producer]}]
        if '/artifacts?' in path:
            return [{'artifacts': artifacts}]
        selected = int(path.split('/attempts/')[1].split('/')[0])
        return [{'jobs': candidates[selected]}]

    with patch.object(finder, 'api', api):
        return finder.find_app('enhantica/edi', 'a' * 40, platform, producer=requested)


@pytest.mark.parametrize('platform', ['Linux', 'macOS', 'Windows'])
def test_app_reuse_admits_successful_producer_before_other_jobs_finish(monkeypatch, platform):
    producer = run(20, run_attempt=1, status='in_progress')
    job = app_job(20, 1, platform)
    assert find_app(monkeypatch, platform, producer, {1: [job]}) == (
        '20',
        '1',
        f'edi-app-test-{platform}-1',
    ), 'An active workflow can already have an eligible finished platform build'


def test_retry_selects_earlier_attempt_and_never_its_current_artifact(monkeypatch):
    producer = run(20, run_attempt=2, status='in_progress')
    candidates = {n: [app_job(20, n, 'Linux')] for n in (1, 2)}
    assert find_app(monkeypatch, 'Linux', producer, candidates, reader='20', attempt='2') == (
        '20',
        '1',
        'edi-app-test-Linux-1',
    ), 'A retry may restore a previous attempt of its own run'
    assert find_app(monkeypatch, 'Linux', producer, candidates, reader='20') == (
        '',
        '',
        '',
    ), 'The first attempt must never consume its own or a later artifact'


@pytest.mark.parametrize(
    ('reader', 'branch', 'event', 'requested', 'expected'),
    [
        ('99', 'dev', 'push', (20, 1), ('20', '1', 'edi-app-test-Linux-1')),
        ('99', 'dev', 'push', (20, 3), ('', '', '')),
        ('99', 'dev', 'push', (21, 1), ('', '', '')),
        ('20', 'dev', 'push', (20, 1), ('', '', '')),
        ('99', 'main', 'push', (20, 1), ('', '', '')),
        ('99', 'dev', 'workflow_dispatch', (20, 1), ('', '', '')),
    ],
)
def test_replay_requires_its_exact_distinct_dev_producer(
    monkeypatch, reader, branch, event, requested, expected
):
    producer = run(20, run_attempt=2, head_branch=branch, event=event)
    candidates = {n: [app_job(20, n, 'Linux')] for n in (1, 2)}
    assert (
        find_app(monkeypatch, 'Linux', producer, candidates, reader=reader, requested=requested)
        == expected
    ), 'A replay must consume its declared dev push attempt without falling back'


@pytest.mark.parametrize('title', ['Tests scheduled dev', 'Tests full dev', 'Tests release'])
def test_replay_can_use_the_full_dev_dispatch(monkeypatch, title):
    producer = run(20, run_attempt=1, head_branch='dev', event='workflow_dispatch')
    producer['display_title'] = title
    candidates = {1: [app_job(20, 1, 'Linux')]}
    assert find_app(monkeypatch, 'Linux', producer, candidates, requested=(20, 1)) == (
        '20',
        '1',
        'edi-app-test-Linux-1',
    )


@pytest.mark.parametrize(
    'changes',
    [
        {'conclusion': 'cancelled'},
        {'status': 'in_progress'},
        {'head_sha': 'b' * 40},
        {'run_attempt': 1},
        {'run_id': 88},
        {'steps': []},
    ],
)
def test_app_reuse_rejects_bad_attempt_and_falls_back_to_qualified_one(monkeypatch, changes):
    candidates = {1: [app_job(20, 1, 'Linux')], 2: [app_job(20, 2, 'Linux', **changes)]}
    assert find_app(monkeypatch, 'Linux', run(20, run_attempt=2), candidates) == (
        '20',
        '1',
        'edi-app-test-Linux-1',
    ), 'The archive and job must both qualify for the same attempt before reuse'


def test_api_failure_is_not_absence():
    with (
        patch.object(finder, 'api', side_effect=RuntimeError('API unavailable')),
        pytest.raises(RuntimeError),
    ):
        finder.find('enhantica/edi', 'a' * 40, 'linux-64')


def test_app_job_keeps_its_utf8_name_with_a_windows_code_page():
    job = app_job(20, 1, 'Windows', steps=[])
    raw = json.dumps([{'jobs': [job]}], ensure_ascii=False).encode('utf-8')

    def run_gh(args, *, check, capture_output, text=False, encoding=None):
        assert check and capture_output
        output = raw.decode(encoding or 'cp1252') if text or encoding else raw
        return CompletedProcess(args, 0, stdout=output)

    with patch.object(finder.subprocess, 'run', side_effect=run_gh):
        assert finder.approved_app_job('enhantica/edi', 'a' * 40, 'Windows', 20, 1)


def test_restore_rejects_wrong_producer_or_source():
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        (root / native.TAR).write_bytes(b'not extracted')
        expected = {
            'run_id': '123',
            'source_sha': 'a' * 40,
            'sha256': native.sha256(root / native.TAR),
        }
        for field, wrong in [('run_id', '456'), ('source_sha', 'b' * 40)]:
            record = expected | {field: wrong}
            (root / native.MANIFEST).write_text(json.dumps(record))
            with (
                patch.object(native, 'observed', return_value=expected),
                pytest.raises(native.RefusedError, match=field),
            ):
                native.restore(root)


def test_explicit_producer_retains_other_identity_fields():
    base = {'GITHUB_RUN_ID': '456', 'GITHUB_WORKSPACE': str(native.ROOT)}
    with (
        patch.dict(os.environ, base, clear=True),
        patch.object(native, 'sdk_platform', return_value='linux-64'),
        patch.object(native, 'git', return_value='a' * 40),
        patch.object(native.crysta_sdk, 'pinned', return_value='a' * 40),
        patch.object(native.crysta_sdk, 'check', return_value={'source_sha': 'a' * 40}),
        patch.object(native.crysta_sdk, 'tested_paths', return_value=['lib/crysta.so']),
        patch.object(native, 'sha256', return_value='digest'),
    ):
        current = native.observed()
        with patch.dict(os.environ, {'EDI_NATIVE_PRODUCER_RUN_ID': '123'}):
            producer = native.observed()
    assert current['run_id'] == '456'
    assert producer == current | {'run_id': '123'}
