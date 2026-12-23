# SPDX-License-Identifier: BSD-3-Clause
"""Which crysta commits may predate crysta.yml's newest checks: those this change did not pin."""

from __future__ import annotations

import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'tools/ci'))
from crysta_pin import existing  # noqa: E402 - the script under test

OLD, NEW = 'a' * 40, 'b' * 40


@pytest.fixture
def base(tmp_path, monkeypatch):
    subprocess.run(['git', 'init', '-q', str(tmp_path)], check=True)
    # Single quotes and an indented key: TOML as the SDK reader takes it.
    (tmp_path / 'pixi.toml').write_text(f"[activation.env]\n  CRYSTA_COMMIT = '{OLD}'\n")
    subprocess.run(['git', '-C', str(tmp_path), 'add', 'pixi.toml'], check=True)
    subprocess.run(
        ['git', '-C', str(tmp_path), '-c', 'user.name=t', '-c', 'user.email=t@localhost']
        + ['commit', '-qm', 'base'],
        check=True,
    )
    monkeypatch.chdir(tmp_path)
    return subprocess.check_output(['git', 'rev-parse', 'HEAD'], text=True).strip()


@pytest.mark.usefixtures('base')
def test_a_commit_named_by_hand_is_existing():
    assert existing(NEW, 'workflow_dispatch', NEW, '')


@pytest.mark.usefixtures('base')
def test_the_pinned_commit_of_a_run_by_hand_is_existing():
    assert existing(OLD, 'workflow_dispatch', '', '')


@pytest.mark.parametrize('event', ['push', 'pull_request'])
def test_a_pin_the_base_has_is_existing(base, event):
    assert existing(OLD, event, '', base)


@pytest.mark.parametrize('event', ['push', 'pull_request'])
def test_a_new_pin_is_not(base, event):
    assert not existing(NEW, event, '', base)


@pytest.mark.usefixtures('base')
def test_no_base_to_read_is_not():
    assert not existing(OLD, 'push', '', '')


QUALIFYING = 7  # the run that stored the qualification


class Run:
    """The qualifying run as GitHub lists it: its jobs over every attempt, and its artifacts."""

    def __init__(self) -> None:
        self.jobs: list[dict] = []
        self.artifacts: list[dict] = []
        self.logs: dict[int, dict[int, str]] = {}

    def job(self, name, attempt, conclusion='success', records=()):
        """One execution of a job, and the records its log names as uploaded."""
        job = {
            'id': len(self.jobs) + 100,
            'name': name,
            'run_attempt': attempt,
            'conclusion': conclusion,
        }
        self.jobs.append(job)
        self.logs[job['id']] = {}
        for title in records:
            artifact = {
                'id': len(self.artifacts) + 1000,
                'name': title,
                'expired': False,
                'created_at': f'2026-12-22T00:00:{len(self.artifacts):02d}Z',
                'workflow_run': {'id': QUALIFYING, 'repository_id': 1, 'head_repository_id': 1},
            }
            self.artifacts.append(artifact)
            self.logs[job['id']][artifact['id']] = title

    def compile(self, compiler, attempt, conclusion='success', records=()):
        platform = {'Clang': 'Linux', 'MSVC': 'Windows'}[compiler]
        self.job(f'crysta / compile · {platform}', attempt, conclusion, records)

    def qualify(self, attempt, conclusion='success', *, upload=True):
        title = f'crysta-qualification-linux-{OLD}'
        self.job(f'qualification · linux · {OLD}', attempt, conclusion, [title] if upload else [])

    def both(self, base, result='checked'):
        for compiler in ('Clang', 'MSVC'):
            self.compile(compiler, 1, records=[record(compiler, base, result)])


@pytest.fixture
def qualified(monkeypatch):
    """A qualified OLD whose run is a Run the test fills."""
    import crysta_pin  # noqa: PLC0415 - the module under test, patched below

    made = Run()
    made.qualify(1)
    monkeypatch.setenv('GITHUB_RUN_ID', '1')
    monkeypatch.setattr(crysta_pin, 'testing', lambda *_: None)
    monkeypatch.setattr(crysta_pin, 'recipe', lambda: 'r')
    monkeypatch.setattr(crysta_pin, 'trusted', lambda *_: ('7', 'p'))
    monkeypatch.setattr(
        crysta_pin,
        'artifacts',
        lambda _repo, name: [a for a in made.artifacts if a['name'] == name],
    )

    def api(path, key):
        assert f'/runs/{QUALIFYING}/' in path
        return made.jobs if key == 'jobs' else made.artifacts

    monkeypatch.setattr(crysta_pin, 'api', api)
    monkeypatch.setattr(crysta_pin, 'uploads', lambda _repo, job: made.logs[job['id']])
    return made


def run(*, changed=False, base=''):
    import crysta_pin  # noqa: PLC0415 - the module under test

    return crysta_pin.state('r', OLD, 'linux', again=False, changed=changed, base=base)


def record(compiler, base, result='checked'):
    return f'crysta-portable-{result}-{compiler}-{OLD}-from-{base}'


@pytest.mark.usefixtures('qualified')
def test_an_existing_pin_takes_any_qualification():
    assert run() == 'false'


def test_a_qualification_a_later_failed_attempt_superseded_does_not_count(qualified):
    qualified.both(NEW)
    qualified.qualify(2, 'failure', upload=False)
    assert run() == 'true'
    assert run(changed=True, base=NEW) == 'true'


def test_a_qualification_a_partial_rerun_carried_still_counts(qualified):
    # Attempt 2 reran only MSVC's compile job: the qualification's latest execution is attempt 1's.
    qualified.both(NEW)
    qualified.compile('MSVC', 2, records=[record('MSVC', NEW)])
    assert run(changed=True, base=NEW) == 'false'


def test_a_qualification_its_job_did_not_upload_does_not_count(qualified):
    qualified.jobs.clear()
    qualified.qualify(1, upload=False)
    qualified.artifacts.append({**qualified.artifacts[0], 'id': 9})
    qualified.artifacts.pop(0)
    assert run() == 'true'


def test_a_changed_pin_needs_both_compilers_on_its_change(qualified):
    qualified.compile('Clang', 1, records=[record('Clang', NEW)])
    assert run(changed=True, base=NEW) == 'true'
    qualified.compile('MSVC', 1, records=[record('MSVC', NEW)])
    assert run(changed=True, base=NEW) == 'false'


def test_a_record_a_later_failed_attempt_superseded_does_not_count(qualified):
    qualified.both(NEW)
    qualified.compile('MSVC', 2, conclusion='failure')
    assert run(changed=True, base=NEW) == 'true'


def test_a_job_a_partial_rerun_carried_still_counts(qualified):
    # Attempt 2 reran only MSVC: Clang's latest execution is still attempt 1's.
    qualified.both(NEW)
    qualified.compile('MSVC', 2, records=[record('MSVC', NEW)])
    assert run(changed=True, base=NEW) == 'false'


def test_a_record_the_job_did_not_upload_does_not_count(qualified):
    qualified.compile('Clang', 1, records=[record('Clang', NEW)])
    qualified.compile('MSVC', 1)
    qualified.artifacts.append({'id': 9, 'name': record('MSVC', NEW)})
    assert run(changed=True, base=NEW) == 'true'


def test_checks_of_another_change_do_not_count(qualified):
    qualified.both('c' * 40)
    assert run(changed=True, base=NEW) == 'true'


def test_a_skipped_record_counts_for_nothing(qualified):
    qualified.both(NEW, 'skipped')
    assert run(changed=True, base=NEW) == 'true'


def test_nothing_to_compile_counts_for_its_own_change_only(qualified):
    qualified.both(NEW, 'nothing')
    assert run(changed=True, base=NEW) == 'false'
    assert run(changed=True) == 'true'


def test_checks_of_the_whole_commit_count_for_any_change(qualified):
    qualified.compile('Clang', 1, records=[record('Clang', 'all')])
    qualified.compile('MSVC', 1, records=[record('MSVC', NEW)])
    assert run(changed=True, base=NEW) == 'false'
    # Without a base pin only the whole commit counts.
    assert run(changed=True) == 'true'


def test_the_base_pin_is_read_as_the_sdk_reads_it(base):
    from crysta_pin import base_pin  # noqa: PLC0415 - the module under test

    assert base_pin(base) == OLD
    assert not base_pin('')
