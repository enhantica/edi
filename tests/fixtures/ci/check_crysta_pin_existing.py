# SPDX-License-Identifier: BSD-3-Clause
"""What crysta-pin.yml tests: which commits predate a check, and which results are taken over."""

from __future__ import annotations

import json
import re
import subprocess
import sys
from pathlib import Path

import pytest
import yaml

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


FULL = 'full'
NIGHTLY = 'crysta / python full · Linux · nightly {}'


class RedRun(Run):
    """A run whose tests failed, as the next one finds it; the test changes what it needs."""

    def __init__(self, sha, side, counts) -> None:
        super().__init__()
        self.files = {}  # each artifact's lines
        self.job('crysta-sdk / crysta SDK · linux-64', 1)
        self.store('pin', f'crysta-testing-{FULL}-{sha}', [sha, side])
        for group, n in counts.items():
            for k in range(1, n + 1):
                self.part(group, k, n)
        self.verdict = self.job(f'qualification · {FULL} · {sha}', 1, 'failure')

    def job(self, *args, **kwargs):
        super().job(*args, **kwargs)
        return self.jobs[-1]

    def store(self, name, title, lines, attempt=1, conclusion='success'):
        job = self.job(name, attempt, conclusion, [title])
        self.files[self.artifacts[-1]['id']] = lines
        return job

    def part(self, group, k, n, conclusion='success', attempt=1, *, whole=True, **end):
        lines = [json.dumps({'session': 'collected', 'kept': 2})]
        lines += [json.dumps({'session': 'coverage-saved', 'status': 1, **end})] if whole else []
        name = f'crysta / python full · Linux · {group} {k}/{n}'
        title = f'crysta-python-outcomes-{group}-{k}-{n}'
        return self.store(name, title, lines, attempt, conclusion)


@pytest.fixture
def tested(monkeypatch):
    """OLD tested for every platform, with nothing red yet but the qualification."""
    import crysta_pin  # noqa: PLC0415 - the module under test, patched below

    counts = json.loads((ROOT / 'tools/ci/ci-shards.json').read_text())['crysta_python_full']
    made = RedRun(OLD, crysta_pin.side(), counts['Linux'])
    made.parts, made.others = counts['Linux']['nightly'], counts['Linux']['others']

    def unpack(_repo, artifact, into):
        (into / 'file').write_text(''.join(f'{line}\n' for line in made.files[artifact['id']]))

    monkeypatch.setenv('GITHUB_RUN_ID', '1')
    monkeypatch.setenv('GITHUB_REPOSITORY', 'r')
    for name, fake in {
        'testing': lambda *_: None,
        'recipe': lambda: 'r',
        'trusted': lambda *_: ('7', 'p'),
        'artifacts': lambda _repo, name: [a for a in made.artifacts if a['name'] == name],
        'api': lambda _path, key: made.jobs if key == 'jobs' else made.artifacts,
        'uploads': lambda _repo, job: made.logs[job['id']],
        'unpack': unpack,
    }.items():
        monkeypatch.setattr(crysta_pin, name, fake)
    return made


def again(asked=FULL, **options):
    import crysta_pin  # noqa: PLC0415 - the module under test

    return crysta_pin.state('r', OLD, asked, **{'again': False, **options})


def test_a_red_result_is_taken_over_with_its_run_and_failed_jobs(tested, monkeypatch, capsys):
    import crysta_pin  # noqa: PLC0415 - the module under test

    tested.part('nightly', 1, tested.parts, 'failure', 2)
    assert again() == 'red'
    said = capsys.readouterr().err
    assert f'https://github.com/r/actions/runs/{QUALIFYING}' in said
    assert NIGHTLY.format(f'1/{tested.parts} failed') in said
    assert 'crysta-ci qualified' not in said  # the line that hands a passed result on
    monkeypatch.setattr(sys, 'argv', ['', 'state', '--sha', OLD, '--set', FULL])
    assert crysta_pin.main() == 1
    assert not capsys.readouterr().out


def test_a_crashed_part_beside_a_finished_red_one_changes_nothing(tested):
    tested.part('nightly', 1, tested.parts, 'failure', 2)
    tested.part('nightly', 2, tested.parts, 'failure', 2, whole=False)
    assert again() == 'red'


def test_only_crashed_parts_are_tested_again(tested):
    tested.part('nightly', 2, tested.parts, 'failure', 2, whole=False)
    assert again() == 'true'


@pytest.mark.parametrize('end', [{'status': 0}, {'known_only': True}])
def test_a_part_whose_job_failed_after_good_tests_is_tested_again(tested, end):
    tested.part('nightly', 1, tested.parts, 'failure', 2, **end)
    assert again() == 'true'


@pytest.mark.parametrize('line', ['', '{"session": "coverage-', '3'])
def test_a_record_with_a_cut_line_is_not_finished(tested, line):
    tested.part('nightly', 1, tested.parts, 'failure', 2, whole=False)
    tested.files[tested.artifacts[-1]['id']].append(line)
    assert again() == 'true'


def linux(made):
    """The same results for the Linux set."""
    made.verdict['name'] = f'qualification · linux · {OLD}'
    for artifact in made.artifacts:
        artifact['name'] = artifact['name'].replace(f'-{FULL}-', '-linux-')
    for logged in made.logs.values():
        for i, name in logged.items():
            logged[i] = name.replace(f'-{FULL}-', '-linux-')


def test_a_red_nightly_part_does_not_decide_the_linux_set(tested):
    tested.part('nightly', 1, tested.parts, 'failure', 2)
    linux(tested)
    assert again('linux') == 'true'


def test_another_red_part_decides_the_linux_set(tested, capsys):
    tested.part('nightly', 1, tested.parts, 'failure', 2)
    tested.part('others', 1, tested.others, 'failure', 2)
    linux(tested)
    assert again('linux') == 'red'
    assert NIGHTLY.format('1') not in capsys.readouterr().err


@pytest.mark.parametrize(('own', 'waits'), [(4, None), (6, 5)])
def test_of_two_runs_started_again_only_the_later_one_waits(monkeypatch, own, waits):
    import crysta_pin  # noqa: PLC0415 - the module under test

    kept = [{'workflow_run': {'id': run}} for run in (own, 5)]
    monkeypatch.setattr(crysta_pin, 'artifacts', lambda *_: kept)
    monkeypatch.setattr(crysta_pin, 'gh', lambda *_: '{"status": "in_progress"}')
    assert crysta_pin.testing('r', OLD, 'linux', own) == waits


def cancelled(made):
    made.verdict['conclusion'] = 'cancelled'


def part_cancelled(made):
    made.part('nightly', 2, made.parts, 'cancelled', 2)


def part_lost(made):
    made.jobs = [j for j in made.jobs if j['name'] != NIGHTLY.format(f'2/{made.parts}')]


def record_lost(made):
    made.job(NIGHTLY.format(f'2/{made.parts}'), 2)


def other_job_red(made):
    made.job('crysta / cppcheck · Linux', 1, 'failure')


def archives_red(made):
    made.job('crysta-sdk / crysta SDK · osx-arm64', 1, 'failure')


def edi_changed(made):
    made.files[made.artifacts[0]['id']] = [OLD, 'another digest']


def older_record(made):
    made.files[made.artifacts[0]['id']] = [OLD]


@pytest.mark.parametrize(
    'change',
    [
        cancelled,
        part_cancelled,
        part_lost,
        record_lost,
        other_job_red,
        archives_red,
        edi_changed,
        older_record,
    ],
)
def test_a_red_result_that_may_change_is_tested_again(tested, change):
    tested.part('nightly', 1, tested.parts, 'failure', 2)
    assert again() == 'red'
    change(tested)
    assert again() == 'true'


def test_asked_again_or_for_other_platforms_it_is_tested(tested):
    tested.part('nightly', 1, tested.parts, 'failure', 2)
    assert again(again=True) == 'true'
    assert again('linux') == 'true'


def test_a_run_does_not_take_over_its_own_red(tested, monkeypatch):
    tested.part('nightly', 1, tested.parts, 'failure', 2)
    monkeypatch.setenv('GITHUB_RUN_ID', str(QUALIFYING))
    assert again() == 'true'


def test_missing_archives_are_built_and_tested(tested, monkeypatch):
    import crysta_pin  # noqa: PLC0415 - the module under test

    tested.part('nightly', 1, tested.parts, 'failure', 2)
    monkeypatch.setattr(crysta_pin, 'trusted', lambda *_: ('', ''))
    assert again() == 'true'


def test_a_part_that_passes_when_run_again_qualifies_the_commit(tested):
    tested.part('nightly', 1, tested.parts, 'failure', 2)
    tested.part('nightly', 1, tested.parts, 'success', 3)
    title = f'crysta-qualification-{FULL}-{OLD}'
    tested.store(f'qualification · {FULL} · {OLD}', title, [], 3)
    assert again() == 'false'


def test_the_files_the_python_parts_run_are_all_watched():
    """The scripts that the Python parts' jobs and their actions name, and what those import."""
    import crysta_pin  # noqa: PLC0415 - the module under test

    watched = {p.relative_to(ROOT).as_posix() for g in crysta_pin.SIDE for p in ROOT.glob(g)}
    jobs = yaml.safe_load((ROOT / '.github/workflows/crysta.yml').read_text())['jobs']
    texts = [json.dumps(jobs[name]) for name in ('python-full', 'python-full-cache', 'plan')]
    used = {a for text in texts for a in re.findall(r'\./(\.github/actions/[\w-]+)', text)}
    texts += [(ROOT / action / 'action.yml').read_text() for action in used]
    todo = {n for text in texts for n in re.findall(r'tools/ci/[\w-]+\.(?:py|sh)', text)}
    todo.add('tools/ci/crysta_pytest.py')  # named by PYTEST_ADDOPTS
    seen = {'tools/ci/qt_tier.py'}  # ci_shard.py's list of app tests, no part of crysta's plan
    while todo:
        name = todo.pop()
        seen.add(name)
        code = (ROOT / name).read_text() if name.endswith('.py') else ''
        found = re.findall(r'^(?:from|import) (\w+)', code, re.MULTILINE)
        todo |= {f'tools/ci/{m}.py' for m in found if (ROOT / f'tools/ci/{m}.py').is_file()} - seen
    assert seen - watched == {'tools/ci/qt_tier.py'}


@pytest.mark.parametrize(
    ('status', 'conclusion', 'attempt', 'tests'),
    [
        ('completed', 'success', 1, False),
        ('completed', 'failure', 1, False),  # its red stands, another machine adds nothing
        ('in_progress', None, 2, True),  # the job itself, run again after it failed
    ],
)
def test_an_avx512_record_counts_by_its_jobs_latest_execution(
    monkeypatch, tmp_path, status, conclusion, attempt, tests
):
    import crysta_pin  # noqa: PLC0415 - the module under test

    name, job = f'crysta-avx512-{OLD}', 'crysta / avx512 · Linux · 1/6'
    first = {
        'name': job,
        'id': 1,
        'run_attempt': 1,
        'status': 'completed',
        'conclusion': 'failure',
    }
    now = first | {
        'id': attempt,
        'run_attempt': attempt,
        'status': status,
        'conclusion': conclusion,
    }
    record = {'id': 7, 'name': name, 'workflow_run': {'id': 1}}
    cpuinfo = tmp_path / 'cpuinfo'
    cpuinfo.write_text('flags : avx512f\n')
    monkeypatch.setenv('GITHUB_RUN_ID', '1')
    monkeypatch.setattr(crysta_pin, 'artifacts', lambda *_: [record])
    monkeypatch.setattr(crysta_pin, 'api', lambda *_: [first, now])
    monkeypatch.setattr(crysta_pin, 'uploads', lambda _repo, j: {7: name} if j['id'] == 1 else {})
    assert crysta_pin.machine('r', OLD, cpuinfo) is tests
