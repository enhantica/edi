"""Which earlier results of a crysta commit a later run takes over (ADR-0147).

The script runs as the workflow calls it. Only the GitHub CLI and the clock are replaced: the
answers below have the form of GitHub's own lists, logs and archives.
"""

import io
import json
import re
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path
from urllib.parse import parse_qs, urlsplit

import pytest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'tools/ci'))

import crysta_archives  # noqa: E402 - tools/ci is no package
import crysta_pin  # noqa: E402

REPO = 'owner/edi'
SHA = 'a' * 40
OWN, EARLIER = 900, 700
PLATFORMS = {
    'linux': ('linux-64',),
    'full': ('linux-64', 'osx-arm64', 'win-64', 'wasm32', 'linux-64-tsan'),
}
# The parts tools/ci/ci-shards.json plans for crysta's Python tests on Linux.
SHARDS = json.loads((ROOT / 'tools/ci/ci-shards.json').read_text(encoding='utf-8'))
PARTS = SHARDS['crysta_python_full']['Linux']
DAY = 24 * 3600


def zipped(text):
    data = io.BytesIO()
    with zipfile.ZipFile(data, 'w') as archive:
        archive.writestr('file', text)
    return data.getvalue()


def ended(status=1, *, known_only=False):
    """The last line of a part whose test session ran to its end."""
    return {'session': 'coverage-saved', 'status': status, 'known_only': known_only}


class GitHub:
    """The runs, jobs, logs and artifacts of one repository, and a clock."""

    def __init__(self):
        self.runs, self.jobs, self.artifacts = {}, {}, {}
        self.now, self.tick = 0.0, lambda: None

    def run(self, number, status='completed'):
        repository = {'full_name': REPO}
        self.runs[number] = {
            'id': number,
            'status': status,
            'path': '.github/workflows/crysta-pin.yml',
            'repository': repository,
            'head_repository': repository,
        }
        self.jobs.setdefault(number, [])

    def job(self, run, name, conclusion='success', stores=None, attempt=1):
        """One execution of a job; `stores` maps each artifact it uploads to its text."""
        number = 1000 + sum(len(jobs) for jobs in self.jobs.values())
        job = {
            'id': number,
            'name': name,
            'run_attempt': attempt,
            'status': 'completed',
            'conclusion': conclusion,
            'html_url': f'https://github.com/{REPO}/actions/runs/{run}/job/{number}',
            'stored': [],
        }
        self.jobs[run].append(job)
        for title, text in (stores or {}).items():
            artifact = 5000 + len(self.artifacts)
            self.artifacts[artifact] = {
                'id': artifact,
                'name': title,
                'expired': False,
                'created_at': f'2026-12-24T00:{artifact % 3600 // 60:02d}:{artifact % 60:02d}Z',
                'workflow_run': {'id': run, 'repository_id': 1, 'head_repository_id': 1},
                'text': text,
            }
            job['stored'].append((artifact, title))
        return job

    def get(self, path, query):
        head = f'repos/{REPO}/actions'
        assert path.startswith(head), 'the script reads this repository only'
        parts = path.removeprefix(head).strip('/').split('/')
        match parts:
            case ['artifacts']:
                return {
                    'artifacts': [
                        a for a in self.artifacts.values() if a['name'] == query['name'][0]
                    ]
                }
            case ['artifacts', number, 'zip']:
                return zipped(self.artifacts[int(number)]['text'])
            case ['runs', number]:
                return self.runs[int(number)]
            case ['runs', number, 'jobs']:
                return {'jobs': self.jobs[int(number)]}
            case ['runs', number, 'artifacts']:
                return {
                    'artifacts': [
                        a
                        for a in self.artifacts.values()
                        if a['workflow_run']['id'] == int(number)
                    ]
                }
            case ['jobs', number, 'logs']:
                job = next(
                    j for jobs in self.jobs.values() for j in jobs if j['id'] == int(number)
                )
                return ''.join(
                    f'Artifact {title} has been successfully uploaded! Final size is 9 bytes. '
                    f'Artifact ID is {artifact}\n'
                    for artifact, title in job['stored']
                )
        raise AssertionError(f'the script asked GitHub for {path}')

    def answer(self, command, *, text=False, **_options):
        arguments = [a for a in command[1:] if not a.startswith('--') and a != 'api']
        url = urlsplit(arguments[0])
        found = self.get(url.path, parse_qs(url.query))
        if isinstance(found, dict):
            if '--jq' in command:
                key = re.match(r'\.(\w+)\[\]', command[command.index('--jq') + 1])[1]
                found = ''.join(json.dumps(item) + '\n' for item in found[key])
            else:
                found = json.dumps(found)
        if isinstance(found, str) and not text:
            found = found.encode()
        return subprocess.CompletedProcess(command, 0, found, '' if text else b'')

    def sleep(self, seconds):
        self.now += seconds
        self.tick()


@pytest.fixture
def github(monkeypatch):
    made, real = GitHub(), subprocess.run

    def run(command, **options):
        return made.answer(command, **options) if command[0] == 'gh' else real(command, **options)

    monkeypatch.setattr(subprocess, 'run', run)
    monkeypatch.setattr('time.sleep', made.sleep)
    monkeypatch.setattr('time.monotonic', lambda: made.now)
    monkeypatch.setenv('GITHUB_REPOSITORY', REPO)
    monkeypatch.setenv('GITHUB_RUN_ID', str(OWN))
    made.run(OWN, 'in_progress')
    return made


@pytest.fixture
def script(monkeypatch, capsys):
    """The script's exit status, what it hands to the workflow, and its log."""

    def call(*arguments):
        monkeypatch.setattr(sys, 'argv', ['crysta_pin.py', *arguments])
        capsys.readouterr()
        status = crysta_pin.main()
        said = capsys.readouterr()
        return status, said.out, said.err

    return call


@pytest.fixture
def side(script):
    return script('side')[1].strip()


def archives(github, run, asked):
    """The jobs that built the commit's archives, each with its index record."""
    for platform in PLATFORMS[asked]:
        index = f'edi-crysta-sdk-index-{platform}-{SHA}-{crysta_archives.recipe()}'
        name = f'crysta-sdk / crysta SDK · {platform}'
        github.job(run, name, stores={index: json.dumps({'run': run})})


class Earlier:
    """A run that built and tested the commit and ended red; each test changes what it needs."""

    def __init__(self, github, side, asked='full', number=EARLIER):
        self.github, self.asked, self.number = github, asked, number
        github.run(number)
        testing = f'crysta-testing-{asked}-{SHA}'
        self.pin = github.job(number, 'pin', stores={testing: f'{SHA}\n{side}\n'})
        archives(github, number, asked)
        for group, count in PARTS.items():
            for k in range(1, count + 1):
                self.part(group, k, ended(0))
        self.verdict = github.job(number, self.judge, 'failure')

    @property
    def judge(self):
        return f'qualification · {self.asked} · {SHA}'

    @staticmethod
    def name(group, k):
        return f'crysta / python full · Linux · {group} {k}/{PARTS[group]}'

    def part(self, group, k, last, conclusion='success', attempt=1):
        """A part's execution; without its last line the test process crashed."""
        lines = [{'session': 'collected', 'kept': 2}, *([last] if last else [])]
        record = f'crysta-python-outcomes-{group}-{k}-{PARTS[group]}'
        text = ''.join(json.dumps(line) + '\n' for line in lines)
        return self.github.job(
            self.number, self.name(group, k), conclusion, {record: text}, attempt
        )

    def red(self, group='others', k=1, last=None):
        return self.part(group, k, last or ended(), 'failure', 2)

    def artifact(self, prefix):
        return next(
            a
            for a in self.github.artifacts.values()
            if a['name'].startswith(prefix) and a['workflow_run']['id'] == self.number
        )

    def drop(self, name):
        jobs = self.github.jobs[self.number]
        jobs[:] = [job for job in jobs if job['name'] != name]


@pytest.fixture
def earlier(github, side):
    return Earlier(github, side)


def ask(script, asked='full', *options):
    """What the workflow gets: tested again (`true`), passed (`false`) or a red pin job."""
    status, out, log = script('state', '--sha', SHA, '--set', asked, *options)
    if status:
        assert not out, 'a red pin job hands no answer to the jobs behind it'
        return 'red', log
    answers = re.findall(r'^run=(true|false)$', out, re.MULTILINE)
    assert len(answers) == 1, 'a pin job that passes gives the workflow exactly one answer'
    return answers[0], log


@pytest.mark.parametrize('group', ['nightly', 'others'])
def test_a_red_for_good_is_taken_over_with_its_run_and_failed_jobs(earlier, script, group):
    failed = [earlier.red(group), earlier.red(group, 2)]
    answer, log = ask(script)
    assert answer == 'red', 'a red that no repeat can change makes the later pin job red'
    assert f'https://github.com/{REPO}/actions/runs/{EARLIER} ' in log, (
        'the log links the run that tested the commit'
    )
    for job in failed:
        assert job['name'] in log, 'the log names each failed job'
        assert job['html_url'] in log, 'the log links each failed job'
    passed = 'others' if group == 'nightly' else 'nightly'
    assert Earlier.name(passed, 1) not in log, 'the log names no job that passed'
    assert 'crysta-ci qualified' not in log, 'the line that hands on a passed result is absent'


def test_a_red_part_that_decides_the_linux_set_is_taken_over(github, side, script):
    earlier = Earlier(github, side, 'linux')
    failed = earlier.red('others')
    answer, log = ask(script, 'linux')
    assert answer == 'red', 'a red part outside the long tests decides the Linux set too'
    assert failed['html_url'] in log, 'the log links the job that decided it'
    earlier.red('nightly')
    assert ask(script, 'linux')[0] == 'red', 'a red long test beside it changes nothing'


def test_a_long_test_red_does_not_decide_the_linux_set(github, side, script):
    # The Linux set sets a red nightly part aside, so its qualification failed for another reason.
    Earlier(github, side, 'linux').red('nightly')
    assert ask(script, 'linux')[0] == 'true', (
        'a red part the Linux set does not count leaves the commit to be tested again'
    )


@pytest.mark.parametrize('last', [ended(0), ended(1, known_only=True)], ids=['passed', 'known'])
def test_a_part_red_after_good_tests_is_tested_again(earlier, script, last):
    # The tests passed, or failed only where they may; the job then failed in another step.
    earlier.red(last=last)
    assert ask(script)[0] == 'true', 'only a part whose own tests failed is red for good'


def run_cancelled(earlier):
    earlier.verdict['conclusion'] = 'cancelled'


def run_cancelled_midway(earlier):
    earlier.part('nightly', 2, None, 'cancelled', 2)
    earlier.verdict['conclusion'] = 'cancelled'


def part_cancelled(earlier):
    earlier.part('nightly', 2, None, 'cancelled', 2)


def part_out_of_time(earlier):
    earlier.part('nightly', 2, None, 'timed_out', 2)


def part_lost(earlier):
    earlier.drop(earlier.name('nightly', 2))


def record_lost(earlier):
    earlier.github.job(earlier.number, earlier.name('nightly', 2), 'failure', attempt=2)


def record_of_an_earlier_attempt(earlier):
    earlier.github.job(earlier.number, earlier.name('nightly', 2), attempt=2)


def another_job_red(earlier):
    earlier.github.job(earlier.number, 'crysta / compile · Linux', 'failure')


def archive_red(earlier):
    earlier.github.job(earlier.number, 'crysta-sdk / crysta SDK · win-64', 'failure', attempt=2)


def archive_gone(earlier):
    earlier.artifact('edi-crysta-sdk-index-osx-arm64')['expired'] = True


def stored_record_gone(earlier):
    earlier.artifact('crysta-testing-')['expired'] = True


def stored_record_of_a_fork(earlier):
    earlier.artifact('crysta-testing-')['workflow_run']['head_repository_id'] = 2


def stored_record_without_the_files(earlier):
    earlier.artifact('crysta-testing-')['text'] = f'{SHA}\n'


@pytest.mark.parametrize(
    'change',
    [
        run_cancelled,
        run_cancelled_midway,
        part_cancelled,
        part_out_of_time,
        part_lost,
        record_lost,
        record_of_an_earlier_attempt,
        another_job_red,
        archive_red,
        archive_gone,
        stored_record_gone,
        stored_record_of_a_fork,
        stored_record_without_the_files,
    ],
)
def test_a_red_that_may_change_is_tested_again(earlier, script, change):
    earlier.red()
    assert ask(script)[0] == 'red', 'without the change the red is taken over'
    change(earlier)
    answer, log = ask(script)
    assert answer == 'true', 'a result that is not whole, or not from these files, is made again'
    assert 'crysta-ci qualified' not in log, 'a commit to be tested has no passed result'


def test_only_crashed_parts_are_tested_again(earlier, script):
    earlier.part('nightly', 1, None, 'failure', 2)
    assert ask(script)[0] == 'true', 'a crash hides the tests behind it, so it decides nothing'
    earlier.red('nightly', 2)
    assert ask(script)[0] == 'red', 'a part red to its end decides, whatever crashed beside it'


def test_the_option_again_tests_a_red_commit(earlier, script):
    earlier.red()
    assert ask(script, 'full', '--again')[0] == 'true', '--again tests whatever is found'


def test_the_red_of_one_set_is_not_taken_for_the_other(earlier, script):
    earlier.red()
    assert ask(script, 'linux')[0] == 'true', 'the full set also failed on what Linux lacks'


@pytest.mark.parametrize(
    ('path', 'answer'),
    [
        ('tools/ci/crysta-known-reds.toml', 'true'),
        ('.github/workflows/crysta.yml', 'true'),
        ('app/main.qml', 'red'),
    ],
)
def test_a_changed_list_of_known_reds_tests_again(
    github, script, tmp_path, monkeypatch, path, answer
):
    for folder in ('.github', 'tools/ci'):
        shutil.copytree(ROOT / folder, tmp_path / folder)
    monkeypatch.setattr(crysta_pin, 'ROOT', tmp_path)
    Earlier(github, script('side')[1].strip()).red()
    assert ask(script)[0] == 'red', 'with the same files of edi the red is taken over'
    changed = tmp_path / path
    changed.parent.mkdir(parents=True, exist_ok=True)
    before = changed.read_text(encoding='utf-8') if changed.is_file() else ''
    changed.write_text(before + '# another entry\n', encoding='utf-8')
    assert ask(script)[0] == answer, (
        'a file that can change the red tests the commit again, and no other file does'
    )


@pytest.mark.parametrize('judge', ['failure', 'cancelled', 'timed_out', 'skipped', None])
@pytest.mark.parametrize('part', ['success', 'failure', 'cancelled'])
@pytest.mark.parametrize('asked', ['linux', 'full'])
def test_a_red_never_becomes_green(github, side, script, asked, part, judge):
    """An earlier attempt qualified the commit; the job's latest execution did not."""
    earlier = Earlier(github, side, asked)
    title = f'crysta-qualification-{asked}-{SHA}'
    github.job(EARLIER, earlier.judge, stores={title: '{}'}, attempt=2)
    assert ask(script, asked)[0] == 'false', 'the attempt that passed qualifies the commit'
    earlier.part('others', 1, ended(int(part != 'success')), part, 3)
    # A job can store its record and still fail in a later step.
    stores = {title: '{}'} if judge in {'failure', 'cancelled'} else {}
    github.job(EARLIER, earlier.judge, judge, stores, attempt=3)
    answer, log = ask(script, asked)
    assert answer != 'false', 'a later execution that did not pass withdraws the qualification'
    assert 'crysta-ci qualified' not in log, 'no passed result is handed on'


def test_a_failed_part_that_passes_when_run_again_qualifies(earlier, github, script):
    earlier.red()
    earlier.part('others', 1, ended(0), attempt=3)
    title = f'crysta-qualification-full-{SHA}'
    github.job(EARLIER, earlier.judge, stores={title: '{}'}, attempt=3)
    answer, log = ask(script)
    assert answer == 'false', 'the qualification of the later attempt counts'
    assert f'run={EARLIER}/3' in log, 'the log names the attempt that qualified the commit'


def test_a_run_does_not_take_over_its_own_red(earlier, script, monkeypatch):
    earlier.red()
    monkeypatch.setenv('GITHUB_RUN_ID', str(EARLIER))
    assert ask(script)[0] == 'true', 'a rerun of the red run itself tests the commit'


def test_two_runs_that_start_together_both_test(github, script, monkeypatch):
    # Neither has stored its record yet, so neither sees the other.
    github.run(OWN + 1, 'in_progress')
    for own in (OWN, OWN + 1):
        monkeypatch.setenv('GITHUB_RUN_ID', str(own))
        assert ask(script)[0] == 'true', 'a run that sees no result and no test starts its own'
    assert not github.now, 'neither run waits for the other before it starts'


@pytest.fixture
def reruns(github, side):
    """Two runs that stored a record in their first attempt and are both running again."""
    for number in (OWN, OWN + 1):
        github.run(number, 'in_progress')
        github.job(number, 'pin', stores={f'crysta-testing-full-{SHA}': f'{SHA}\n{side}\n'})
    archives(github, OWN, 'full')
    return github


def test_of_two_reruns_the_one_with_the_lower_id_tests_at_once(reruns, script):
    assert ask(script)[0] == 'true', 'the run with the lower ID tests the commit'
    assert not reruns.now, 'it does not wait for the other, which waits for it'


@pytest.mark.parametrize('answer', ['false', 'true'])
def test_of_two_reruns_the_one_with_the_higher_id_waits_for_the_other(
    reruns, script, monkeypatch, answer
):
    def end():
        if reruns.runs[OWN]['status'] == 'completed':
            return
        reruns.runs[OWN]['status'] = 'completed'
        stores = {f'crysta-qualification-full-{SHA}': '{}'} if answer == 'false' else {}
        conclusion = 'success' if answer == 'false' else 'cancelled'
        reruns.job(OWN, f'qualification · full · {SHA}', conclusion, stores, 2)

    reruns.tick = end
    monkeypatch.setenv('GITHUB_RUN_ID', str(OWN + 1))
    assert ask(script)[0] == answer, 'it takes a pass and tests after a cancellation'
    assert 0 < reruns.now < 3600, 'it waits until the other run has ended, and no longer'


def test_a_run_that_waits_for_one_that_never_ends_tests_the_commit(reruns, script, monkeypatch):
    def tick():
        assert reruns.now < DAY, 'the wait for the other run has an end'

    reruns.tick = tick
    monkeypatch.setenv('GITHUB_RUN_ID', str(OWN + 1))
    assert ask(script)[0] == 'true', 'after its wait a run tests the commit itself'


@pytest.mark.parametrize('result', ['red', 'false', 'true'])
def test_a_waiting_run_takes_the_result_of_the_one_it_waited_for(github, side, script, result):
    earlier = Earlier(github, side)
    github.runs[EARLIER]['status'] = 'in_progress'
    earlier.verdict.update(status='in_progress', conclusion=None)

    def end():
        if github.runs[EARLIER]['status'] == 'completed':
            return
        github.runs[EARLIER]['status'] = 'completed'
        earlier.drop(earlier.judge)
        if result == 'red':
            earlier.red()
        stores = {f'crysta-qualification-full-{SHA}': '{}'} if result == 'false' else {}
        conclusion = {'red': 'failure', 'false': 'success', 'true': 'cancelled'}[result]
        github.job(EARLIER, earlier.judge, conclusion, stores)

    github.tick = end
    assert ask(script)[0] == result, 'the run ends as the one it waited for allows'
    assert github.now, 'it waited while the other run was testing'


class Avx512:
    """The jobs of one run that look, one after another, for a machine with AVX-512."""

    def __init__(self, github):
        self.github = github

    def job(self, conclusion, *, try_=1, attempt=1, record=True):
        """One execution of a job; its record is stored before its result is known."""
        stores = {f'crysta-avx512-{SHA}': '{}'} if record else {}
        name = f'crysta / avx512 · Linux · {try_}/6'
        job = self.github.job(OWN, name, conclusion, stores, attempt)
        if conclusion is None:
            job['status'] = 'in_progress'


@pytest.fixture
def runs_here(github, script, monkeypatch):  # noqa: ARG001 - its GitHub answers
    """Whether this machine, which has AVX-512 unless told otherwise, runs the tests."""
    real = Path.read_text

    def call(flags='fpu avx2 avx512f avx512dq'):
        def read(path, *arguments, **options):
            if str(path) == '/proc/cpuinfo':
                return f'processor : 0\nflags : {flags}\n'
            return real(path, *arguments, **options)

        monkeypatch.setattr(Path, 'read_text', read)
        status, out, _ = script('machine', '--sha', SHA)
        assert status == 0, 'a machine without a test to run is no failure'
        return re.fullmatch(r'run=(true|false)\n', out)[1] == 'true'

    return call


def test_a_failed_avx512_job_run_again_does_not_take_its_own_old_record(github, runs_here):
    jobs = Avx512(github)
    jobs.job('failure')
    jobs.job(None, attempt=2, record=False)
    assert runs_here(), 'the job that failed tests again instead of passing without a test'


@pytest.mark.parametrize('conclusion', ['failure', 'cancelled', 'timed_out'])
def test_an_avx512_job_carried_beside_the_rerun_keeps_its_own_word(github, runs_here, conclusion):
    jobs = Avx512(github)
    jobs.job(conclusion)
    jobs.job('success', try_=2, record=False)
    jobs.job(None, attempt=2, record=False)
    assert runs_here(), 'neither the superseded record nor a job without one is a result'


def test_an_avx512_record_of_a_finished_job_spares_the_later_ones(github, runs_here):
    jobs = Avx512(github)
    jobs.job('success')
    jobs.job(None, try_=2, record=False)
    assert not runs_here(), 'one machine with AVX-512 is enough for a run'


def test_an_avx512_record_of_another_run_does_not_count(github, runs_here):
    github.run(EARLIER)
    github.job(EARLIER, 'crysta / avx512 · Linux · 1/6', stores={f'crysta-avx512-{SHA}': '{}'})
    assert runs_here(), 'only a job of this run can have tested for it'


def test_a_machine_without_avx512_leaves_the_tests_to_the_next(runs_here):
    assert not runs_here('fpu avx2'), 'the tests need the instructions'
