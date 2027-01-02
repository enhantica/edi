# SPDX-License-Identifier: BSD-3-Clause
"""One table of every job and step of this CI run, and whether any of them failed.

    python3 tools/ci/run_report.py [--run ID] [--attempt N] [--summary FILE] [--advisory JOB ...]
                                   [--platform NAME] [--mode full|core]
                                   [--ran STEP [--app]] [--test-shards JSON]
                                   [--require-step STEP ...] [--require-step-on STEP JSON ...]
                                   [--outcomes DIR [--one-platform] [--previous F] [--save F]]

Reads the run's jobs from GitHub (GITHUB_TOKEN, GITHUB_REPOSITORY, GITHUB_RUN_ID and
GITHUB_RUN_ATTEMPT by default), writes a Markdown table to the job summary and prints the failures.
It exits 1 when any other job of the run failed, timed out or was cancelled, so the run's last job
names every red at once. An advisory job's red is listed but fails nothing. The report job itself
is still running and is left out by its name. The platform report reads its build, test and static
jobs (ADR-0121). The platform summary requires each planned stage and accepts skipped static
jobs in core-only mode. With --ran the script checks that a test step ran green in at least
one of the platform's jobs and red in none. A shard runs the step only when ci_shard.py gives
it the step. An --app step may be skipped everywhere when the build job says no app input
changed. --test-shards names every planned test shard that must be present in a platform
summary, or pass the named step with --ran.
Repeat --require-step to require successful test-shard steps in the platform summary.
Repeat --require-step-on to require each step on its named test shards.
--outcomes compares the tests each build job listed with what the parts recorded (ADR-0147).
--one-platform leaves out the rule for skipped tests, which needs the other platforms.
"""

from __future__ import annotations

import argparse
import json
import os
import sys
import urllib.request
from collections import Counter
from collections.abc import Callable
from datetime import UTC, datetime
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import ci_shard
import known_reds
import matrix_jobs
import outcomes
import selector_files

RED = {'failure', 'timed_out', 'cancelled', 'startup_failure', 'action_required'}
SELF = 'Report'
UNCHANGED = 'App inputs unchanged, so the app is not built or tested'
STAGES = ('build', 'test', 'static')
# A platform job that only the full run has; its own `--ran` check misses it when it is gone.
FULL_ONLY = 'two threads'
FINAL = ('passed', 'failed', 'skipped')
COUNTED = (*FINAL, 'not run')
# GitHub takes one megabyte of summary. The log has every name.
NAMED = 2000
# The step that keeps a job's outcomes: a job with it is there to run tests.
KEEPS = "Keep every test's outcome"
CIF_PARTS = {'Linux': 20, 'macOS': 36}


def on_platform(name: str, platform: str) -> bool:
    """Whether a job builds or checks the named platform."""
    parts = name.split(' · ')
    return len(parts) >= 2 and parts[0] in {*STAGES, FULL_ONLY} and parts[1] == platform


def on(found: list[dict], platform: str) -> list[dict]:
    """The jobs of one platform, or all of them when none is named."""
    if not platform:
        return found
    return [job for job in found if on_platform(job.get('name', ''), platform)]


def jobs(repo: str, run: str, attempt: str, token: str) -> list[dict]:
    """Each job's latest execution up to this attempt, called workflows' jobs included.

    When only some jobs run again, GitHub lists the others in the new attempt too, as copies.
    Each copy is replaced by the execution it repeats, whose attempt its records name.
    """
    found = every_job(repo, run, token)
    found = [job for job in found if int(job.get('run_attempt') or 1) <= int(attempt)]
    found = matrix_jobs.without_replaced(found)
    top: dict[str, int] = {}
    for job in found:
        top[job.get('name', '')] = max(
            top.get(job.get('name', ''), 0), int(job.get('run_attempt') or 1)
        )
    last = [job for job in found if int(job.get('run_attempt') or 1) == top[job.get('name', '')]]
    return [executed(job, found) for job in last]


def kept_jobs(path: Path, run: str, attempt: str) -> list[dict] | None:
    """The jobs an earlier step kept for this attempt, or None."""
    try:
        kept = json.loads(path.read_text(encoding='utf-8'))
    except (OSError, ValueError):
        return None
    same = isinstance(kept, dict) and [kept.get('run'), kept.get('attempt')] == [run, attempt]
    return kept.get('jobs') if same else None


def ran_step(args: argparse.Namespace, read: Callable[[], list[dict]], shards: tuple) -> int:
    """Check one test step, from the kept job list when there is one.

    A platform's report checks about twenty steps, and a full run has more than a hundred jobs, so
    EDI_REPORT_JOBS names a file that keeps the list between the steps. A step that is not green
    in the kept list is looked up again: GitHub may have been late with a job's last steps.
    """
    path = os.environ.get('EDI_REPORT_JOBS', '')
    found = kept_jobs(Path(path), args.run, args.attempt) if path else None
    why = 'no kept list'
    if found is not None:
        why = ran(on(found, args.platform), args.ran, app=args.app, test_shards=shards)
    if why:
        found = read()
        if path:
            Path(path).parent.mkdir(parents=True, exist_ok=True)
            kept = {'run': args.run, 'attempt': args.attempt, 'jobs': found}
            Path(path).write_text(json.dumps(kept), encoding='utf-8')
        why = ran(on(found, args.platform), args.ran, app=args.app, test_shards=shards)
    print(f'run-report: {why}' if why else f'run-report: {args.ran!r} ran green')
    return 1 if why else 0


def copied(old: dict, new: dict) -> bool:
    """Whether `new` is only GitHub's copy of `old` in the next attempt, not another execution.

    A copy has another id and a record made after the job had ended. What the execution wrote is
    the same: its runner, its result, its times and those of its steps.
    """
    same = ('name', 'conclusion', 'started_at', 'completed_at', 'runner_id', 'runner_name')
    return (
        all(old.get(key) and old[key] == new.get(key) for key in same)
        and old.get('steps') == new.get('steps')
        and int(new.get('run_attempt') or 1) == int(old.get('run_attempt') or 1) + 1
        and (stamp(new.get('created_at')) or 0) > (stamp(new['completed_at']) or 0)
    )


def executed(job: dict, every: list[dict]) -> dict:
    """The execution a job's row stands for: itself, or the earlier one it is a copy of."""
    while True:
        before = [old for old in every if copied(old, job)]
        if len(before) != 1:
            return job
        job = before[0]


def every_job(repo: str, run: str, token: str) -> list[dict]:
    """Every execution of every job of a run, all attempts."""
    found: list[dict] = []
    page = 1
    while True:
        url = (
            f'https://api.github.com/repos/{repo}/actions/runs/{run}/jobs'
            f'?filter=all&per_page=100&page={page}'
        )
        request = urllib.request.Request(
            url,
            headers={
                'Accept': 'application/vnd.github+json',
                'Authorization': f'Bearer {token}',
                'X-GitHub-Api-Version': '2022-11-28',
            },
        )
        with urllib.request.urlopen(request, timeout=60) as response:  # noqa: S310
            body = json.load(response)
        found.extend(body.get('jobs', []))
        if len(found) >= body.get('total_count', 0) or not body.get('jobs'):
            return found
        page += 1


def result(item: dict) -> str:
    """A job's or step's conclusion, or its status while it has none."""
    return item.get('conclusion') or item.get('status') or 'unknown'


def cell(text: str) -> str:
    """Text safe inside a Markdown table cell."""
    return text.replace('|', '\\|').replace('\n', ' ')


def report(
    found: list[dict], advisory: set[str], *, allowed_skips: set[str] | None = None
) -> tuple[list[str], list[str], list[str]]:
    """The table's lines, the red jobs and steps and the advisory reds, in the run's order."""
    lines = ['| Job | Step | Result |', '|---|---|---|']
    reds: list[str] = []
    advised: list[str] = []
    stages = set()
    for job in found:
        name = job.get('name', '?')
        if name == SELF:
            continue
        stage = name.partition(' · ')[0]
        stages.add(stage)
        outcome = result(job)
        unexpected_skip = (
            outcome == 'skipped' and allowed_skips is not None and stage not in allowed_skips
        )
        red = outcome in RED or unexpected_skip
        mark = ' ❌' if red else ''
        lines.append(f'| **{cell(name)}** | | {outcome}{mark} |')
        red_steps = []
        for step in job.get('steps') or []:
            step_outcome = result(step)
            step_mark = ' ❌' if step_outcome in RED else ''
            lines.append(f'| | {cell(step.get("name", "?"))} | {step_outcome}{step_mark} |')
            if step_outcome in RED:
                red_steps.append(step.get('name', '?'))
        if red:
            detail = ' (required by the plan)' if unexpected_skip else ''
            if red_steps:
                detail += f' ({"; ".join(red_steps)})'
            line = f'{name}: {outcome}{detail}'
            (advised if name in advisory else reds).append(line)
    if allowed_skips is not None:
        reds.extend(
            f'{stage}: no job found for the planned stage'
            for stage in STAGES
            if stage not in stages | allowed_skips
        )
    return lines, reds, advised


def ran(found: list[dict], step: str, *, app: bool, test_shards: tuple[str, ...] = ()) -> str:
    """Why a planned step did not run green on the platform, or '' when it did."""
    seen = [result(s) for job in found for s in job.get('steps') or [] if s.get('name') == step]
    unchanged = any(
        s.get('name') == UNCHANGED and result(s) == 'success'
        for job in found
        for s in job.get('steps') or []
    )
    if any(r in RED for r in seen):
        return f'{step!r} failed on a shard'
    if app and unchanged:
        return ''
    if test_shards:
        passed = {
            job['name']
            for job in found
            if any(
                s.get('name') == step and result(s) == 'success' for s in job.get('steps') or []
            )
        }
        missing = [shard for shard in test_shards if shard not in passed]
        return f'{step!r} did not pass on {", ".join(missing)}' if missing else ''
    if 'success' in seen:
        return ''
    return f'{step!r} ran green on no shard ({", ".join(seen) or "absent"})'


def stamp(text: str | None) -> float | None:
    """Seconds since the epoch of a UTC time as GitHub and the records write it."""
    try:
        return datetime.strptime(str(text), '%Y-%m-%dT%H:%M:%SZ').replace(tzinfo=UTC).timestamp()
    except ValueError:
        return None


def writers(part: dict, executions: list[dict]) -> list[dict]:
    """The job executions of a record's attempt and runner whose span holds its time."""
    now, at = datetime.now(UTC).timestamp(), stamp(part.get('written'))
    return [
        job
        for job in executions
        if part.get('runner')
        and at is not None
        and job.get('runner_name') == part['runner']
        and int(job.get('run_attempt') or 1) == part['attempt']
        and (stamp(job.get('started_at')) or now) - 5 <= at
        and at <= (stamp(job.get('completed_at')) or now) + 5
    ]


def silent_jobs(parts: list[dict], executions: list[dict], latest: list[dict]) -> list[str]:
    """Each job that is there to run tests and kept no record of any."""
    wrote = {job['id'] for part in parts for job in writers(part, executions)}
    return [
        f'{job["name"]}: {result(job)}, and kept no test outcomes: none of its tests is known '
        'to have run'
        for job in latest
        if result(job) != 'skipped'
        and any(step.get('name') == KEEPS for step in job.get('steps') or [])
        and job['id'] not in wrote
    ]


def bind(
    parts: list[dict], executions: list[dict], latest: list[dict]
) -> tuple[list[dict], list[str]]:
    """The records written by each job's latest execution, and what keeps a record from counting.

    A record names its runner and when it was written; the one execution of that attempt on that
    runner whose span holds the time wrote it. A job that ran again and kept no new record has no
    outcomes: its earlier attempt's records are not its latest execution's.
    """
    current = {job['id'] for job in latest}
    kept, problems, wrote = [], [], {}
    for part in parts:
        name = f'{part["platform"]} {part["part"]} attempt {part["attempt"]}'
        mine = writers(part, executions)
        if len(mine) != 1:
            problems.append(
                f'{name}: the record names no single job execution ({len(mine)} match)'
            )
            continue
        wrote.setdefault(mine[0].get('name', ''), set()).add(mine[0]['id'])
        if mine[0]['id'] in current:
            kept.append(part)
    problems += [
        f"{job}: its latest execution kept no outcomes; an earlier attempt's are not its"
        for job, ids in sorted(wrote.items())
        if not ids & current
    ]
    return kept, problems


def lists_problems(folder: Path, latest: list[dict]) -> list[str]:
    """Each platform's newest test list is the one its build job's latest execution kept."""
    attempts = {
        job['name'].removeprefix('build · '): int(job.get('run_attempt') or 1)
        for job in latest
        if job.get('name', '').startswith('build · ')
    }
    newest_list: dict[str, int] = {}
    for path in folder.glob('tests-*/*.jsonl'):
        attempt = int(path.parent.name.rpartition('-')[2])
        newest_list[path.stem] = max(newest_list.get(path.stem, 0), attempt)
    return [
        f'{platform}: its build ran attempt {attempts[platform]}, its newest list is of {got}'
        for platform, got in sorted(newest_list.items())
        if platform in attempts and attempts[platform] != got
    ]


def newest(parts: list[dict]) -> tuple[list[dict], list[str]]:
    """The newest execution of each platform's part, and what is wrong with the records."""
    latest: dict[tuple[str, str], dict] = {}
    problems = []
    for part in parts:
        key = part['platform'], part['part']
        held = latest.get(key)
        if held is not None and held['attempt'] == part['attempt']:
            problems.append(f'{key[0]} {key[1]}: two records of attempt {part["attempt"]}')
        if held is None or part['attempt'] > held['attempt']:
            latest[key] = part
    return list(latest.values()), problems


def final_problem(row: dict) -> str:
    """Why an outcome cannot be a test's last word, or ''."""
    outcome, seconds = row.get('outcome'), row.get('duration')
    if outcome not in FINAL:
        return f'has no final outcome ({outcome or "none"})'
    if isinstance(seconds, bool) or not isinstance(seconds, (int, float)) or seconds < 0:
        return 'has no duration'
    if outcome == 'failed' and not str(row.get('message') or '').strip():
        return 'failed without its failure text'
    if outcome == 'failed' and row['message'].rstrip().endswith(known_reds.CUT_QML_FAILURE):
        return 'failed and was cut before its last data row'
    return ''


def with_not_run(expected: list[dict], parts: list[dict]) -> list[dict]:
    """The newest records, with the outcome `not run` for every listed test that has none.

    The list is the one the part wrote before it ran anything. A part that wrote none, such as a
    step that never started, is covered by the build job's list. No known red excuses it.
    """
    latest = {(part['platform'], part['part']): part for part in newest(parts)[0]}
    plans = {key: dict.fromkeys(part.get('plan', ())) for key, part in latest.items()}
    held = {(name, row['id']) for (name, _), part in latest.items() for row in part['outcomes']}
    held |= {(name, test) for (name, _), tests in plans.items() for test in tests}
    for want in expected:
        if want['applicable'] and (want['platform'], want['id']) not in held:
            plans.setdefault((want['platform'], want['part']), {})[want['id']] = None
    found = []
    for (name, part), tests in plans.items():
        record = latest.get((name, part), {'platform': name, 'part': part, 'attempt': 0})
        ended = record.get('outcomes', [])
        ids = {row['id'] for row in ended}
        rows = [
            {'id': test, 'outcome': 'not run', 'duration': None, 'message': 'not run'}
            for test in tests
            if test not in ids
        ]
        found.append({**record, 'outcomes': [*ended, *rows]})
    return found


def cut_failures(part: dict) -> list[str]:
    """The failures a part recorded before it was cut short, which its own log never sums up."""
    if all(row['outcome'] in FINAL for row in part['outcomes']):
        return []
    return [
        f'{part["platform"]}: {row["id"]}: failed before {part["part"]} was cut: {row["message"]}'
        for row in part['outcomes']
        if row['outcome'] == 'failed'
    ]


def in_part(expected: str, actual: str) -> bool:
    """Whether a test that ran in `core 3/4` was expected there, or anywhere in `core`."""
    return actual == expected or actual.startswith(f'{expected} ')


def passes(parts: list[dict], witnesses: list[dict], head: str) -> dict[str, set[str]]:
    """The platforms each test passed on at this commit, in this run or in a witness."""
    found: dict[str, set[str]] = {}
    for part in newest(parts)[0]:
        for row in part['outcomes']:
            if row['outcome'] == 'passed':
                found.setdefault(row['id'], set()).add(part['platform'])
    for row in witnesses:
        if row.get('head') == head and row['outcome'] == 'passed' and not final_problem(row):
            found.setdefault(row['id'], set()).add(row['platform'])
    return found


def qt_plan_problems(parts: list[dict]) -> list[str]:
    """The native start lists must partition each planned program's whole inventory."""
    data = ci_shard.table()
    have = {(part['platform'], part['part']): part['qt'] for part in parts if 'qt' in part}
    required = set()
    for platform, key in (('Linux', 'EDI_NATIVE_LINUX'), ('macOS', 'EDI_NATIVE_MACOS')):
        if not (cadence := os.environ.get(key)):
            continue
        plan = ci_shard.plan(data, platform, cadence, qt=False)
        for slot, shard in enumerate(plan, 1):
            for unit in shard['units']:
                if not (group := data['qt_programs'].get(unit)):
                    continue
                label = group['part']
                starts = group.get(platform, group.get(cadence, group['starts']))
                for program, count in starts.items():
                    prefix = f'{label} {slot}/{len(plan)} {program}'
                    required.update((platform, f'{prefix} start {n}') for n in range(1, count + 1))
    problems = [
        f'{platform} {part}: no native outcome record'
        for platform, part in sorted(required - have.keys())
    ]
    programs = {(platform, part.rsplit(' ', 3)[1]) for platform, part in required}
    for platform, program in sorted(programs):
        starts = [
            qt
            for (os_name, name), qt in have.items()
            if os_name == platform and name.rsplit(' ', 3)[1:3] == [program, 'start']
        ]
        if not starts:
            continue
        inventories = [qt['qt_inventory'] for qt in starts if qt.get('qt_inventory')]
        if len(inventories) != 1:
            problems.append(f'{platform} {program}: expected one whole-program inventory')
            continue
        whole = Counter(inventories[0])
        assigned = Counter(case for qt in starts for case in qt.get('qt_list', ()))
        for case in sorted(whole.keys() | assigned.keys()):
            if whole[case] != 1:
                problems.append(f'{platform} {program}: {case} is {whole[case]} times in its list')
            if assigned[case] != 1:
                count = assigned[case] or 'no'
                problems.append(f'{platform} {program}: {case} is in {count} starts')
    return problems


def qt_problem(part: dict) -> str:
    """One line for an incomplete native invocation."""
    label = f'{part["platform"]} {part["part"]}'
    qt = part['qt']
    if not (planned := set(qt.get('qt_list', ()))):
        return f'{label}: the program kept no test list'
    counted = {row['id'] for row in part['outcomes'] if not final_problem(row)}
    issues = []
    if 'qt_begin' not in qt:
        issues.append('did not start')
    elif 'qt_end' not in qt or qt['qt_status'] < 0:
        issues.append('did not finish')
    elif qt['qt_status']:
        issues.append(f'exited {qt["qt_status"]}')
    if missing := sorted(planned - counted):
        issues.append(f'these rows have no result: {", ".join(missing)}')
    if unexpected := sorted(counted - planned):
        issues.append(f'outcomes outside its list: {", ".join(unexpected)}')
    if duplicate := qt.get('duplicate'):
        issues.append(f'repeated outcome: {duplicate}')
    return f'{label}: {". ".join(issues)}' if issues else ''


def account(expected: list[dict], parts: list[dict]) -> tuple[list[str], list[tuple[str, str]]]:
    """Tests without one final outcome, and the (platform, test) pairs that did not run there."""
    latest, problems = newest(parts)
    problems.extend(qt_plan_problems(latest))
    ran: dict[tuple[str, str], list[tuple[str, dict]]] = {}
    skipped = []
    for part in latest:
        if 'qt' in part:
            if problem := qt_problem(part):
                problems.append(problem)
            skipped.extend(
                (part['platform'], row['id'])
                for row in part['outcomes']
                if row['outcome'] == 'skipped'
            )
            continue
        problems.extend(cut_failures(part))
        for row in part['outcomes']:
            ran.setdefault((part['platform'], row['id']), []).append((part['part'], row))
    listed = set()
    for want in expected:
        key = platform, test = want['platform'], want['id']
        name = f'{platform}: {test}'
        if key in listed:
            problems.append(f'{name}: listed twice by the build')
            continue
        listed.add(key)
        rows = ran.get(key, [])
        if len(rows) > 1:
            problems.append(f'{name}: ran in {", ".join(part for part, _ in rows)}')
            continue
        if rows and not in_part(want['part'], rows[0][0]):
            problems.append(f'{name}: expected in {want["part"]}, ran in {rows[0][0]}')
        if rows and (why := final_problem(rows[0][1])):
            problems.append(f'{name}: {why}')
            continue
        if not rows and want['applicable']:
            problems.append(f'{name}: no outcome from {want["part"]}')
            continue
        if not rows or rows[0][1]['outcome'] == 'skipped':
            skipped.append(key)
    problems.extend(
        f'{platform}: {test}: '
        f'{"planned" if ran[platform, test][0][1]["outcome"] == "not run" else "ran"}'
        ', and the build did not list it'
        for platform, test in sorted(ran.keys() - listed)
    )
    return problems, skipped


def reconcile(
    *,
    head: str,
    expected: list[dict],
    parts: list[dict],
    witnesses: list[dict],
    previous: list[dict],
) -> list[str]:
    """What is missing, unfinished or newly skipped between the build's test list and the parts.

    A test that does not apply to its platform, or that skipped there, needs a pass on another
    platform: in this run, or in a witness taken at the same commit. One that passed on its own
    platform in the last accepted run cannot skip there now, whatever its declaration says.
    """
    problems, skipped = account(expected, parts)
    passed = passes(parts, witnesses, head)
    before = {(row['platform'], row['id']) for row in previous if row['outcome'] == 'passed'}
    for platform, test in skipped:
        if (platform, test) in before:
            problems.append(f'{platform}: {test}: skipped here, and passed here in the last run')
        elif not passed.get(test, set()) - {platform}:
            problems.append(f'{platform}: {test}: skipped here, and no other platform passed it')
    return problems


def expand_files(expected: list[dict]) -> list[dict]:
    """A file that skips itself stands for the tests that another platform lists in it."""
    tests: dict[str, set[str]] = {}
    for row in expected:
        path, _, test = row['id'].partition('::')
        if test:
            tests.setdefault(path, set()).add(row['id'])
    rows = []
    for row in expected:
        ids = sorted(tests.get(row['id'], ())) if '::' not in row['id'] else []
        rows.extend([{**row, 'id': test} for test in ids] or [row])
    return rows


def lines_of(path: Path) -> tuple[list[dict], bool]:
    """A list's rows, and whether it is whole: neither empty nor cut in a line."""
    rows = []
    for line in path.read_text(encoding='utf-8', errors='replace').splitlines():
        try:
            rows.append(json.loads(line))
        except ValueError:
            return rows, False
    return rows, bool(rows)


def newest_lists(folder: Path) -> list[Path]:
    """The newest test list of each platform."""
    lists: dict[str, tuple[int, Path]] = {}
    for path in folder.glob('tests-*/*.jsonl'):
        attempt = int(path.parent.name.rpartition('-')[2])
        if attempt > lists.get(path.stem, (0, path))[0]:
            lists[path.stem] = attempt, path
    return [path for _, path in lists.values()]


def newest_records(folder: Path) -> list[Path]:
    """The record each part's newest attempt kept; the artifact's name ends with the attempt."""
    records: dict[tuple[str, str], tuple[int, Path]] = {}
    for path in sorted(folder.glob('outcomes-*/**/*.jsonl')):
        artifact, _, file = path.relative_to(folder).as_posix().partition('/')
        job, _, attempt = artifact.rpartition('-')
        if not attempt.isdecimal():
            job, attempt = artifact, '0'
        if int(attempt) >= records.get((job, file), (0, path))[0]:
            records[job, file] = int(attempt), path
    return [path for _, path in records.values()]


def torn(folder: Path) -> list[str]:
    """The lists that are empty or cut, and the records whose first line names no part."""
    lists = [path for path in newest_lists(folder) if not lines_of(path)[1]]
    records = [path for path in newest_records(folder) if not lines_of(path)[0]]
    return [
        f'{path.relative_to(folder).as_posix()}: empty or cut short' for path in lists + records
    ]


def gather(folder: Path) -> tuple[list[dict], list[dict]]:
    """The newest list of each platform and record of each part, from the run's artifacts.

    A record without its first line belongs to no part; `torn` names it.
    """
    rows = [row for path in newest_lists(folder) for row in lines_of(path)[0]]
    # A route without tests says so in one line, so its list is not taken for a lost one.
    expected = [row for row in rows if 'none' not in row]
    parts = [outcomes.read(path) for path in newest_records(folder) if lines_of(path)[0]]
    return expand_files(expected), parts


def missing_cif_jobs(expected: list[dict], found: list[dict]) -> list[str]:
    """Require every planned part on platforms whose build listed CIF cases."""
    platforms = {row['platform'] for row in expected if row['part'] == 'cif'}
    present = {job['name'] for job in found if result(job) != 'skipped'}
    missing = []
    for platform in sorted(platforms):
        total = CIF_PARTS[platform]
        for part in range(1, total + 1):
            name = f'CIF · {platform} · {part}/{total}'
            if name not in present:
                missing.append(f'{name}: planned job is missing or skipped')
    return missing


def outside_list() -> list[str]:
    """The summary's lines for the tests that no CI job can run, with their reasons."""
    lines = ['', '### Tests that no CI job runs', '']
    for lot in selector_files.outside():
        lines += [f'- {lot["reason"]}', *(f'  - {cell(name)}' for name in lot['names'])]
    return lines


def not_run_list(rows: list[dict]) -> list[str]:
    """The summary's lines for the tests that were planned and not run, by part."""
    missed: dict[tuple[str, str], list[str]] = {}
    for row in rows:
        if row['outcome'] == 'not run':
            missed.setdefault((row['platform'], row['part']), []).append(row['id'])
    total = sum(map(len, missed.values()))
    if not total:
        return []
    lines = ['', f'### {total} tests not run', '']
    for (name, part), tests in sorted(missed.items()):
        lines += [f'- {name} {part}: {len(tests)}', *(f'  - {cell(test)}' for test in tests)]
    return [*lines[:NAMED], '- more in the log'] if len(lines) > NAMED else lines


def report_outcomes(args: argparse.Namespace, found: list[dict], executions: list[dict]) -> int:
    """Compare the lists with the records, save every outcome, and show what does not add up."""
    folder, head = Path(args.outcomes), os.environ.get('GITHUB_SHA', '')
    expected, parts = gather(folder)
    parts, unbound = bind(parts, executions, found)
    unbound[:0] = silent_jobs(parts, executions, found)
    unbound += lists_problems(folder, found)
    unbound += missing_cif_jobs(expected, found)
    unbound += torn(folder) + newest(parts)[1]
    # What did not run is counted from the plans first; every check below sees it.
    parts = with_not_run(expected, parts)
    previous = json.loads(Path(args.previous).read_text(encoding='utf-8')) if args.previous else []
    if args.one_platform:
        problems = account(expected, parts)[0]
    else:
        problems = reconcile(
            head=head, expected=expected, parts=parts, witnesses=[], previous=previous
        )
    built = {
        job['name'].removeprefix('build · ')
        for job in found
        if job.get('name', '').startswith('build · ') and result(job) == 'success'
    }
    problems[:0] = [
        f'{name}: the build listed no tests'
        for name in sorted(built - {path.stem for path in folder.glob('tests-*/*.jsonl')})
    ]
    problems[:0] = unbound
    parts = newest(parts)[0]
    rows = [
        {**row, 'platform': part['platform'], 'part': part['part'], 'head': head}
        for part in parts
        for row in part['outcomes']
    ]
    if args.save:  # the release check tells a listed red from any other
        listed = known_reds.read()
        # A listed test's failure counts as its known red only when it failed as listed.
        saved = [
            {**row, 'outcome': 'known-red'}
            if row['platform'] in getattr(listed.get(row['id']), 'platforms', ())
            and known_reds.row_matches(listed.get(row['id']), row)
            else row
            for row in rows
        ]
        Path(args.save).write_text(json.dumps(saved, ensure_ascii=False), encoding='utf-8')
    counts: dict[tuple[str, str], dict] = {}
    for row in rows:
        held = counts.setdefault((row['platform'], row['part']), dict.fromkeys(COUNTED, 0))
        held[row['outcome']] = held.get(row['outcome'], 0) + 1
        held['minutes'] = held.get('minutes', 0) + (row['duration'] or 0) / 60
    lines = [
        '',
        f'## {len(problems)} test accounting problems' if problems else '## Every test counted',
        '',
        *(f'- {cell(problem)}' for problem in problems[:100]),
        '',
        '| Platform | Part | Passed | Failed | Skipped | Not run | Minutes |',
        '|---|---|---|---|---|---|---|',
    ]
    for (name, part), held in sorted(counts.items()):
        numbers = ' | '.join(str(held[key]) for key in COUNTED)
        lines.append(f'| {name} | {part} | {numbers} | {held["minutes"]:.0f} |')
    lines += not_run_list(rows)
    if not args.one_platform:
        lines += outside_list()
    if args.summary:
        with Path(args.summary).open('a', encoding='utf-8') as target:
            target.write('\n'.join(lines) + '\n')
    for problem in problems:
        print(f'no result: {problem}')
    listed_count = len(expected) + sum(
        len(part.get('qt', {}).get('qt_list', ())) for part in parts
    )
    print(f'run-report: {listed_count} tests listed, {len(rows)} outcomes, {len(problems)} wrong')
    return 1 if problems else 0


def summarize(
    found: list[dict],
    *,
    advisory: set[str],
    allowed_skips: set[str] | None,
    required_steps: list[str],
    summary: str,
    test_shards: tuple[str, ...] = (),
    steps_on: tuple[tuple[str, tuple[str, ...]], ...] = (),
) -> int:
    """Write the job summary and require the planned jobs and their steps."""
    lines, reds, advised = report(found, advisory, allowed_skips=allowed_skips)
    present = {job.get('name') for job in found}
    reds.extend(
        f'{name}: no job found for the planned part' for name in test_shards if name not in present
    )
    test_jobs = [job for job in found if job.get('name', '').startswith('test · ')]
    required_failures = []
    for step in required_steps:
        why = ran(test_jobs, step, app=False)
        if why:
            required_failures.append(why)
    for step, parts in steps_on:
        why = ran(test_jobs, step, app=False, test_shards=parts)
        if why:
            required_failures.append(why)
    heading = f'## {len(reds)} red jobs' if reds else '## Every job passed or was skipped'
    if required_failures:
        heading = f'## {len(reds)} red jobs and {len(required_failures)} failed or missing steps'
    notes = [
        *(f'- {red}' for red in reds),
        *(f'- Required step: {why}' for why in required_failures),
        *(f'- {red} (advisory)' for red in advised),
    ]
    text = '\n'.join([heading, '', *notes, '', *lines, ''])
    if summary:
        with Path(summary).open('a', encoding='utf-8') as target:
            target.write(text)
    for red in reds:
        print(f'red: {red}')
    for why in required_failures:
        print(f'required step: {why}')
    for red in advised:
        print(f'advisory red: {red}')
    print(f'run-report: {len(reds)} red jobs of {len(lines) - 2} table rows')
    return 1 if reds or required_failures else 0


def main() -> int:
    """Write the table and fail on any red job."""
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--run', default=os.environ.get('GITHUB_RUN_ID', ''))
    parser.add_argument('--attempt', default=os.environ.get('GITHUB_RUN_ATTEMPT', '1'))
    parser.add_argument('--summary', default=os.environ.get('GITHUB_STEP_SUMMARY', ''))
    parser.add_argument('--advisory', nargs='*', default=[], help='jobs whose red fails nothing')
    parser.add_argument('--platform', default='', help="only this platform's jobs")
    parser.add_argument('--mode', choices=('full', 'core'), help='platform plan (default: full)')
    parser.add_argument('--ran', default='', help='check that this test step ran green')
    parser.add_argument(
        '--require-step', action='append', default=[], help='require on a test shard'
    )
    parser.add_argument(
        '--require-step-on',
        nargs=2,
        action='append',
        default=[],
        metavar=('STEP', 'JSON'),
        help='require on these test shards',
    )
    parser.add_argument('--app', action='store_true', help='--ran: an app step')
    parser.add_argument('--outcomes', default='', help="folder of the run's lists and records")
    parser.add_argument('--one-platform', action='store_true', help='--outcomes: no skip rule')
    parser.add_argument(
        '--previous', default='', help="--outcomes: the last accepted run's --save"
    )
    parser.add_argument('--save', default='', help='--outcomes: write every outcome to this file')
    parser.add_argument('--test-shards', type=json.loads, help='--ran: the required matrix names')
    args = parser.parse_args()
    if args.mode is not None and (not args.platform or args.ran):
        parser.error('--mode requires a platform summary')
    if args.require_step and (not args.platform or args.ran):
        parser.error('--require-step requires a platform summary')
    if args.test_shards is not None and not (
        args.platform
        and isinstance(args.test_shards, list)
        and args.test_shards
        and all(isinstance(name, str) for name in args.test_shards)
    ):
        parser.error('--test-shards requires --platform and a nonempty JSON string list')
    steps_on = []
    for step, encoded in args.require_step_on:
        parts = json.loads(encoded)
        if not (
            args.platform
            and not args.ran
            and isinstance(parts, list)
            and parts
            and all(isinstance(name, str) for name in parts)
        ):
            parser.error(
                '--require-step-on requires a platform summary and a nonempty JSON string list'
            )
        steps_on.append((step, tuple(f'test · {args.platform} · {name}' for name in parts)))
    repo = os.environ.get('GITHUB_REPOSITORY', '')
    token = os.environ.get('GITHUB_TOKEN', '')
    if not (repo and args.run and token):
        print('run-report: needs GITHUB_REPOSITORY, a run id and GITHUB_TOKEN', file=sys.stderr)
        return 2
    shards = tuple(f'test · {args.platform} · {name}' for name in args.test_shards or [])
    if args.ran and not args.outcomes:
        return ran_step(args, lambda: jobs(repo, args.run, args.attempt, token), shards)
    found = jobs(repo, args.run, args.attempt, token)
    if args.outcomes:
        return report_outcomes(args, found, every_job(repo, args.run, token))
    found = on(found, args.platform)
    allowed_skips = None
    if args.platform:
        # A platform with no static parts (Windows, macOS) always skips its static job.
        no_static = not ci_shard.static_count(ci_shard.table(), args.platform)
        allowed_skips = {'static'} if args.mode == 'core' or no_static else set()
        if args.mode == 'core':
            allowed_skips.add(FULL_ONLY)
    return summarize(
        found,
        advisory=set(args.advisory),
        allowed_skips=allowed_skips,
        required_steps=args.require_step,
        summary=args.summary,
        test_shards=shards,
        steps_on=tuple(steps_on),
    )


if __name__ == '__main__':
    sys.exit(main())
