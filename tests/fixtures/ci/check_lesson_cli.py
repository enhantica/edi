# SPDX-License-Identifier: BSD-3-Clause
"""A lesson that fails on the command line says in the log which step failed and why."""

import os
import sys
from operator import itemgetter
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
sys.path[:0] = [str(ROOT / 'tools/docs'), str(ROOT / 'tools/ci')]

import lesson_cli  # noqa: E402
import lesson_execution  # noqa: E402
import lesson_pages  # noqa: E402

STEPS = ['echo first', 'seq 40; echo "server said 504" >&2; exit 22', 'echo never']


class Outcomes:
    def start(self, test):
        self.test = test

    def end(self, test, outcome, _duration, message=''):
        self.ended = (test, outcome, message)


def lesson(steps, **more):
    return {
        'id': '0.1',
        'interfaces': ['cli'],
        'steps': [
            {'id': f'step-{n}', 'action': f'Step {n}', 'cli': cli}
            for n, cli in enumerate(steps, start=1)
        ],
        **more,
    }


@pytest.fixture
def run(monkeypatch, tmp_path, capsys):
    monkeypatch.setattr(
        lesson_execution, 'cli_commands', lambda record: [s['id'] for s in record['steps']]
    )
    monkeypatch.setattr(lesson_execution, 'saved_result_requirements', lambda _: None)
    monkeypatch.setattr(lesson_execution, 'check_output', lambda *_: None)
    monkeypatch.setattr(lesson_pages, 'prepare_start', lambda *_: None)
    monkeypatch.setattr(lesson_pages, 'lesson_title', lambda _: '0.1. A lesson')
    monkeypatch.setattr(lesson_pages, 'step_text', itemgetter('action'))

    def go(record):
        target = Outcomes()
        ok = lesson_cli.run_recorded(record, tmp_path, dict(os.environ), target)
        return ok, capsys.readouterr().out, target.ended

    return go


def test_a_failed_step_is_named_with_its_exit_code_and_last_lines(run):
    ok, log, (_, outcome, message) = run(lesson(STEPS))
    assert not ok
    assert outcome == 'failed'
    assert 'lesson_cli: 0.1 FAILED (1/3 steps)' in log
    for text in (log, message):
        assert 'step 2 (step-2): exit 22' in text
        assert 'server said 504' in text
        assert '\n40\n' in text
        assert '\n20\n' not in text  # only the end of the output


def test_a_wrong_displayed_result_is_told(run, monkeypatch):
    def wrong(*_):
        raise ValueError('step-1 does not show 1.36')

    monkeypatch.setattr(lesson_execution, 'check_output', wrong)
    ok, log, (_, _, message) = run(lesson(['echo 1.41']))
    assert not ok
    assert 'displayed result: step-1 does not show 1.36' in log
    assert 'displayed result: step-1 does not show 1.36' in message


def test_a_failed_check_of_the_saved_result_is_told(run, monkeypatch):
    def wrong(*_):
        raise ValueError('the saved project has no fit')

    monkeypatch.setattr(lesson_execution, 'saved_result_requirements', lambda _: {})
    monkeypatch.setattr(lesson_execution, 'check_saved_result', wrong)
    _, log, _ = run(lesson(['true'], cli_verify='echo nothing'))
    assert 'result check: the saved project has no fit' in log
    _, log, _ = run(lesson(['true'], cli_verify='echo no such file; exit 3'))
    assert 'result check: exit 3\nno such file' in log


def test_a_lesson_that_passes_gives_no_reason(run):
    ok, log, (_, outcome, message) = run(lesson(['true', 'true']))
    assert ok
    assert (outcome, message) == ('passed', '')
    assert log == 'lesson_cli: 0.1 ok (2/2 steps)\n'
