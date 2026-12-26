"""Public checks for the gh calls of crysta's qualification parts."""

import importlib.util
import subprocess
from pathlib import Path
from subprocess import CompletedProcess

import pytest

ROOT = Path(__file__).resolve().parents[3]


def module():
    path = ROOT / 'tools/ci/crysta_parts.py'
    spec = importlib.util.spec_from_file_location('crysta_parts', path)
    loaded = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(loaded)
    return loaded


def fake(monkeypatch, parts, answers):
    calls, waits = [], []

    def run(command, **_):
        calls.append(command)
        code, out, err = answers.pop(0)
        return CompletedProcess(command, code, out, err)

    monkeypatch.setattr(parts.subprocess, 'run', run)
    monkeypatch.setattr(parts.time, 'sleep', waits.append)
    return calls, waits


def test_a_failed_list_call_is_tried_again_and_its_pages_read(monkeypatch):
    parts = module()
    answers = [(1, '', 'HTTP 503'), (1, '', 'HTTP 503'), (0, '{"id": 1}\n{"id": 2}\n', '')]
    calls, waits = fake(monkeypatch, parts, answers)
    assert parts.api('repos/o/r/actions/runs/7/jobs?filter=all&per_page=100', 'jobs') == [
        {'id': 1},
        {'id': 2},
    ]
    assert len(calls) == 3 and len(set(map(tuple, calls))) == 1
    assert calls[0][:3] == ['gh', 'api', '--paginate']
    assert waits == list(parts.RETRY_DELAYS[:2])


def test_the_last_failure_prints_gh_errors_and_fails(monkeypatch, capsys):
    parts = module()
    tries = len(parts.RETRY_DELAYS) + 1
    answers = [(1, '', f'HTTP 503 try {n}\n') for n in range(1, tries + 1)]
    calls, waits = fake(monkeypatch, parts, answers)
    with pytest.raises(subprocess.CalledProcessError):
        parts.api('repos/o/r/actions/runs/7/jobs', 'jobs')
    assert len(calls) == tries
    assert waits == list(parts.RETRY_DELAYS)
    assert capsys.readouterr().err == f'HTTP 503 try {tries}\n'


def test_an_artifact_download_keeps_its_bytes(monkeypatch):
    parts = module()
    calls, waits = fake(monkeypatch, parts, [(1, b'', b'HTTP 502'), (0, b'PK\x03\x04', b'')])
    assert parts.gh('api', 'repos/o/r/actions/artifacts/9/zip', text=False) == b'PK\x03\x04'
    assert len(calls) == 2 and waits == [parts.RETRY_DELAYS[0]]


@pytest.mark.parametrize('again', [True, False])
def test_a_cancelled_placeholder_counts_until_its_job_runs_again(again):
    parts = module()
    placeholder = 'crysta / compile · ${{ matrix.platform }}'
    rows = [(1, placeholder, 'cancelled'), (1, 'crysta / ${{ matrix.name }}', 'skipped')]
    rows += [(2, 'crysta / compile · Linux', 'success')] if again else []
    jobs = [
        {'id': i, 'run_attempt': a, 'name': name, 'status': 'completed', 'conclusion': conclusion}
        for i, (a, name, conclusion) in enumerate(rows)
    ]
    problems = parts.choose(parts.latest(jobs), [], {}, None, linux_set=True)[2]
    assert problems == ([] if again else [f'{placeholder} is completed/cancelled'])
