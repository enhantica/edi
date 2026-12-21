#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Prove the lesson checklist for the exact release candidate (ADR-0120)."""

from __future__ import annotations

import argparse
import hashlib
import io
import json
import math
import os
import re
import subprocess
import sys
import zipfile
from functools import cache, partial
from pathlib import Path, PurePosixPath
from urllib.parse import urlsplit

import app_builtin_tutorials
import lesson_execution
import lesson_pages

SHA = re.compile(r'[0-9a-f]{40}')
DIGEST = re.compile(r'[0-9a-f]{64}')
APP_SIZES = {'app-1440x900': '1440x900', 'app-1024x700': '1024x700'}
REPORTS = {'application': 3, 'notebook': 3, 'cli': 3, 'consistency': 2}
HOSTED_STEPS = {
    'cli': (
        r'test · Linux · [1-9][0-9]*/[1-9][0-9]*',
        'Run all CLI lessons and their declared result checks',
    ),
    'notebook': ('docs', 'Run the lessons with the installed candidate wheel'),
}
LOG_TIME = re.compile(r'^\d{4}-\d{2}-\d{2}T[^ ]+Z ')
LOG_CONTROL = re.compile(r'\x1b\[[0-?]*[ -/]*[@-~]')
WHEEL_SUMMARY_LIMIT = 128 * 1024


class ReceiptError(ValueError):
    """The candidate lacks valid release evidence."""


def unique_pairs(items: list) -> dict:
    entries = {}
    for key, value in items:
        if key in entries:
            raise ReceiptError(f'duplicate key {key!r}')
        entries[key] = value
    return entries


def inventory() -> dict[str, set[str]]:
    """Get independent lesson and tour inventories from the authored records."""
    sections, records = lesson_pages.load()
    ordered = [str(lesson) for section in sections for lesson in section['lessons']]
    if not ordered or len(set(ordered)) != len(ordered) or set(ordered) != records.keys():
        raise ReceiptError('lesson records and sections disagree')
    expected_app = [f'lesson-{name}' for name in ordered if 'app' in records[name]['interfaces']]
    expected_tours = [entry[0] for entry in app_builtin_tutorials.BUILT_INS]
    manifest = json.loads(app_builtin_tutorials.MANIFEST.read_text(encoding='utf-8'))
    if [entry['id'] for entry in manifest['tutorials']] != expected_tours + expected_app:
        raise ReceiptError('App manifest and independent lesson and tour rosters disagree')
    lessons = {f'lesson-{name}' for name in ordered}
    assistant = {
        f'lesson-{name}'
        for name in ordered
        if 'assistant' in records[name].get('tags', {}).get('interface', [])
    }
    if not assistant:
        raise ReceiptError('the connected assistant lesson inventory is empty')
    return {
        'app-1440x900': set(expected_tours + expected_app),
        'app-1024x700': set(expected_tours + expected_app),
        'app-connected': assistant,
        'notebook': {
            f'lesson-{name}' for name in ordered if 'python' in records[name]['interfaces']
        },
        'cli': {f'lesson-{name}' for name in ordered if 'cli' in records[name]['interfaces']},
        'live-claude': lessons,
        'live-outside-assistant': lessons,
    }


def app_card_counts() -> dict[str, int]:
    """Get the full per-entry capture denominators from the checked out App cards."""
    manifest = json.loads(app_builtin_tutorials.MANIFEST.read_text(encoding='utf-8'))
    return {
        item['id']: sum(
            len(page['steps'])
            for page in json.loads(
                (app_builtin_tutorials.MANIFEST.parent / item['tour']).read_text(encoding='utf-8')
            )['pages']
        )
        for item in manifest['tutorials']
    }


def evidence_path(value, suffix: str) -> bool:
    if not isinstance(value, str) or not re.fullmatch(r'[a-zA-Z0-9_/.-]+', value):
        return False
    path = PurePosixPath(value)
    return (
        path.as_posix() == value
        and not path.is_absolute()
        and all(not part.startswith('.') for part in path.parts)
        and path.suffix == suffix
    )


def locator(value) -> bool:
    """Accept durable HTTPS or an absolute path in the reviewers' approved storage."""
    if not isinstance(value, str) or re.search(r'[\s\\%]', value):
        return False
    try:
        location = urlsplit(value)
        path = PurePosixPath(location.path)
        return (
            not location.query
            and not location.username
            and not location.password
            and path.is_absolute()
            and len(path.parts) > 2
            and '..' not in path.parts
            and (
                (location.scheme == 'https' and location.hostname and '.' in location.hostname)
                or (location.scheme == 'file' and not location.netloc and not location.fragment)
            )
        )
    except ValueError:
        return False


def result_check(check) -> bool:
    """Check a concrete observation against its expected value or tolerance."""
    if not isinstance(check, dict) or set(check) - {'observed', 'expected', 'tolerance'}:
        return False
    observed, expected = check.get('observed'), check.get('expected')
    if 'tolerance' in check:
        tolerance = check['tolerance']
        if not all(
            type(value) is int or (type(value) is float and math.isfinite(value))
            for value in (observed, expected, tolerance)
        ):
            return False
        try:
            return abs(observed - expected) <= tolerance
        except OverflowError:
            return False
    return (
        type(observed) is type(expected)
        and type(expected) in {str, int, float, bool}
        and (not isinstance(expected, str) or bool(expected.strip()))
        and (not isinstance(expected, float) or math.isfinite(expected))
        and observed == expected
    )


def has_digest(value) -> bool:
    return isinstance(value, str) and DIGEST.fullmatch(value) is not None


def candidate_wheel(wheel: dict | None, head: str, names: set[str]) -> None:
    """Bind the witness to the installed-kernel run produced by this release job."""
    if not isinstance(wheel, dict):
        raise ReceiptError('notebook: missing installed candidate wheel run')
    if (wheel.get('mode'), wheel.get('commit'), wheel.get('lesson_commit')) != (
        'candidate-wheel',
        head,
        head,
    ):
        raise ReceiptError('notebook: installed wheel and lessons are from a different candidate')
    lessons = wheel.get('lessons')
    if (
        not isinstance(lessons, list)
        or not all(isinstance(lesson, str) for lesson in lessons)
        or len(lessons) != len(names)
        or set(lessons) != names
    ):
        raise ReceiptError('notebook: installed wheel run lacks the complete lesson roster')
    version, name, wheels = (wheel.get(key) for key in ('version', 'wheel', 'wheels'))
    if (
        not isinstance(version, str)
        or name != f'easydiffraction-{version}-cp312-abi3-linux_x86_64.whl'
        or not isinstance(wheels, dict)
        or not has_digest(wheels.get(name))
    ):
        raise ReceiptError('notebook: installed wheel lacks its Linux archive digest')
    installer = wheel.get('installer')
    if not isinstance(installer, dict) or any(
        type(installer.get(key)) is not int or installer[key] < 1
        for key in ('run', 'attempt', 'artifact')
    ):
        raise ReceiptError('notebook: installed wheel lacks an installer qualification run')
    location = (
        f'https://github.com/enhantica/edi/actions/runs/{installer["run"]}'
        f'/artifacts/{installer["artifact"]}'
    )
    if installer.get('location') != location or not has_digest(installer.get('sha256')):
        raise ReceiptError('notebook: installed wheel lacks a reviewable installer artifact')


ACTIONS_SOURCE = re.compile(
    r'https://github\.com/enhantica/edi/actions/runs/([1-9][0-9]*)'
    r'(?:/attempts/([1-9][0-9]*)|/artifacts/([1-9][0-9]*))'
)


def github_source(api, endpoint: str, kind: str) -> dict | bytes:
    try:
        return api(endpoint)
    except (OSError, KeyError, subprocess.SubprocessError) as error:
        raise ReceiptError(f'could not read the GitHub source-run {kind}') from error


def hosted_job(api, run: str, attempt: int, route: str, head: str) -> int:
    """Find the job that executed the route on this attempt."""
    path = f'actions/runs/{run}/attempts/{attempt}/jobs?per_page=100'
    listing = github_source(api, path, 'jobs')
    jobs = listing['jobs']
    job_pattern, step_name = HOSTED_STEPS[route]
    matches = [
        job
        for job in jobs
        if re.fullmatch(job_pattern, job['name'])
        and [step.get('conclusion') for step in job['steps'] if step.get('name') == step_name]
        == ['success']
    ]
    if listing['total_count'] != len(jobs) or len(matches) != 1:
        raise ReceiptError(f'{route}: the attempt lacks a unique successful lesson step')
    job = matches[0]
    expected = {
        'run_id': int(run),
        'run_attempt': attempt,
        'head_sha': head,
        'status': 'completed',
        'conclusion': 'success',
    }
    if (
        any(job.get(key) != value for key, value in expected.items())
        or type(job.get('id')) is not int
        or job['id'] < 1
    ):
        raise ReceiptError(f'{route}: the lesson job did not succeed on the exact candidate')
    return job['id']


def trusted_wheel_summary(api, source: dict, run: str, attempt: int, artifact: str) -> dict:
    item = github_source(api, f'actions/artifacts/{artifact}', 'artifact')
    if (
        item.get('id') != int(artifact)
        or item.get('expired') is not False
        or (item.get('workflow_run') or {}).get('id') != int(run)
        or item.get('name') != f'lesson-candidate-wheel-{run}-{attempt}'
        or item.get('digest') != f'sha256:{source["sha256"]}'
    ):
        raise ReceiptError('notebook: source artifact has the wrong run, attempt or digest')
    size = item.get('size_in_bytes')
    if type(size) is not int or not 1 <= size <= WHEEL_SUMMARY_LIMIT:
        raise ReceiptError('notebook: the hosted wheel summary archive is too large')
    archive = github_source(api, f'actions/artifacts/{artifact}/zip', 'artifact bytes')
    if (
        len(archive) > WHEEL_SUMMARY_LIMIT
        or hashlib.sha256(archive).hexdigest() != source['sha256']
    ):
        raise ReceiptError('notebook: hosted wheel summary archive digest differs')
    try:
        wheel = read_wheel_summary(archive)
    except zipfile.BadZipFile as error:
        raise ReceiptError('notebook: invalid hosted wheel summary archive') from error
    if not isinstance(wheel, dict):
        raise ReceiptError('notebook: hosted wheel summary must be an object')
    return wheel


def read_wheel_summary(archive: bytes) -> dict:
    with zipfile.ZipFile(io.BytesIO(archive)) as source_zip:
        if source_zip.namelist() != ['wheel-run.json']:
            raise ReceiptError('notebook: expected exactly the retained wheel-run.json')
        if source_zip.getinfo('wheel-run.json').file_size > WHEEL_SUMMARY_LIMIT:
            raise ReceiptError('notebook: the hosted wheel summary is too large')
        return json.loads(source_zip.read('wheel-run.json'), object_pairs_hook=unique_pairs)


def verify_source(source: dict, head: str, route: str, api) -> str | dict | None:
    """Verify the hosted producer or name the custodian of restricted source records."""
    location = source['location']
    match = ACTIONS_SOURCE.fullmatch(location)
    if not match:
        if urlsplit(location).hostname == 'github.com':
            raise ReceiptError('source run on GitHub must identify an edi attempt or artifact')
        if route in HOSTED_STEPS:
            raise ReceiptError(
                f'{route}: the release requires a hosted Tests source for this route'
            )
        custodian = source.get('custodian')
        if not isinstance(custodian, str) or not custodian.strip():
            raise ReceiptError('private source run needs an approved evidence custodian')
        return None
    if route not in HOSTED_STEPS:
        raise ReceiptError(f'{route}: use the approved storage for source evidence on this route')
    run, linked_attempt, artifact = match.groups()
    if artifact is not None and route != 'notebook':
        raise ReceiptError(f'{route}: cite the Tests attempt that ran the lesson step')
    attempt = source.get('attempt')
    if (
        type(attempt) is not int
        or attempt < 1
        or (linked_attempt is not None and int(linked_attempt) != attempt)
    ):
        raise ReceiptError('GitHub source run lacks the exact attempt')
    if api is None:
        raise ReceiptError('GitHub source run cannot be verified without the API')
    endpoint = f'actions/runs/{run}/attempts/{attempt}'
    proof = github_source(api, endpoint, 'attempt')
    expected = {
        'id': int(run),
        'run_attempt': attempt,
        'head_sha': head,
        'status': 'completed',
        'conclusion': 'success',
    }
    if any(proof.get(key) != value for key, value in expected.items()) or (
        (proof.get('head_repository') or {}).get('full_name') != 'enhantica/edi'
    ):
        raise ReceiptError('GitHub source run did not succeed on the exact candidate')
    if proof.get('path') != '.github/workflows/ci.yml':
        raise ReceiptError(f'{route}: source must be from the Tests workflow')
    job = hosted_job(api, run, attempt, route, head)
    if artifact is not None:
        return trusted_wheel_summary(api, source, run, attempt, artifact)
    logs = github_source(api, f'actions/jobs/{job}/logs', 'job log')
    if hashlib.sha256(logs).hexdigest() != source['sha256']:
        raise ReceiptError(f'{route}: hosted lesson log digest differs')
    return logs.decode('utf-8')


@cache
def authored_records() -> dict:
    return lesson_pages.load()[1]


def app_checkpoint_lines(lesson: str, anchors: list[str]) -> dict[str, list[str]]:
    """Identify the App's result markers from its authored cards and their ordinal positions."""
    markers = {anchor: [] for anchor in anchors}
    number = 0
    for step in authored_records()[lesson]['steps']:
        for card in step.get('callouts', []):
            number += 1
            if step['id'] not in markers:
                continue
            for key, kind in (('expectPattern', 'pattern'), ('expectChi2', 'fit')):
                if key in card:
                    markers[step['id']].append(
                        f'edi_app --demo: {kind} result verified at step {number}: {card["title"]}'
                    )
    return markers


def declared_result(route: str, name: str, entry: dict) -> int:
    """Require the evidence set declared for this candidate's lesson and interface."""
    if not name.startswith('lesson-'):
        return 0
    lesson = name.removeprefix('lesson-')
    declared = lesson_execution.declarations()[lesson]
    if route.startswith('live-'):
        interface = entry.get('result_interface')
    else:
        interface = {'notebook': 'python', 'cli': 'cli'}.get(route, 'app')
    if not isinstance(interface, str) or interface not in declared:
        raise ReceiptError(f'{route}/{name}: no declared Result for the witnessed interface')
    requirement = declared[interface]
    commands = requirement.get('commands', [])
    if commands and entry.get('commands_run') != commands:
        raise ReceiptError(
            f'{route}/{name}: witnessed CLI commands differ from the lesson inventory'
        )
    if requirement.get('saved_result'):
        saved_result(lesson, entry)
    if result := requirement.get('result'):
        outputs = entry.get('outputs')
        if (
            not isinstance(outputs, dict)
            or outputs.keys() != result.keys()
            or not all(isinstance(text, str) and text.strip() for text in outputs.values())
        ):
            raise ReceiptError(f'{route}/{name}: missing authored Result step output')
        lesson_execution.check_output(lesson, interface, outputs)
    if checkpoints := requirement.get('checkpoints'):
        markers = app_checkpoint_lines(lesson, checkpoints)
        if not all(markers.values()) or entry.get('checkpoints') != markers:
            raise ReceiptError(f'{route}/{name}: missing authored App Result checkpoints')
    if manual := requirement.get('manual'):
        note = entry.get('manual_result')
        if (
            not isinstance(note, dict)
            or note.get('criterion') != manual
            or (not isinstance(note.get('observation'), str) or not note['observation'].strip())
        ):
            raise ReceiptError(
                f'{route}/{name}: missing reviewable observation for the manual Result'
            )
    return len(commands)


def saved_result(lesson: str, entry: dict) -> None:
    if type(entry.get('saved_result_exit')) is not int or entry['saved_result_exit'] != 0:
        raise ReceiptError(f'cli/lesson-{lesson}: missing successful saved Result verifier')
    output = entry.get('saved_result_output', '')
    if not isinstance(output, str):
        raise ReceiptError(f'cli/lesson-{lesson}: saved Result output must be a string')
    lesson_execution.check_saved_result(lesson, output)


def hosted_result(
    result: str | dict, route: str, name: str, commands: int, wheel: dict | None
) -> None:
    if isinstance(result, dict):
        if route != 'notebook' or result != wheel or name not in result['lessons']:
            raise ReceiptError(
                f'{route}/{name}: hosted wheel summary differs from executed lessons'
            )
        return
    lines = [LOG_CONTROL.sub('', LOG_TIME.sub('', line)) for line in result.splitlines()]
    if route == 'cli':
        marker = f'lesson_cli: {name.removeprefix("lesson-")} ok ({commands}/{commands} steps)'
        if lines.count(marker) != 1:
            raise ReceiptError(f'{route}/{name}: hosted job did not report this lesson passing')
    else:
        marker = f'Lesson notebooks: candidate-wheel {wheel["version"]} at {wheel["commit"]}'
        notebook = re.compile(rf'ran (?:.*/)?{re.escape(name)}\.ipynb')
        if lines.count(marker) != 1 or not any(notebook.fullmatch(line) for line in lines):
            raise ReceiptError(f'{route}/{name}: hosted job lacks installed notebook completion')


def provider_evidence(value, route: str, name: str) -> bool:
    if not isinstance(value, dict):
        return False
    outside = route == 'live-outside-assistant' or (
        route == 'app-connected' and name == 'lesson-7.3'
    )
    provider = value.get('name')
    return (
        isinstance(provider, str)
        and bool(provider.strip())
        and (route != 'live-claude' or provider.casefold() == 'claude')
        and value.get('kind') == ('outside' if outside else 'built-in')
        and locator(value.get('receipt'))
    )


def evidence(
    read, verify, identity: tuple[str, str], mark: dict, route: str, name: str
) -> tuple[str, dict, str | dict | None]:
    """Read the report and its separate sanitized source-run summary."""
    label = f'{route}/{name}'
    head, tree = identity
    path, witness, result = (mark.get(key) for key in ('evidence', 'witness', 'result'))
    if not isinstance(result, str) or not result.strip() or len(result.splitlines()) != 1:
        raise ReceiptError(f'{label}: result is missing or spans multiple lines')
    if not evidence_path(path, '.md') or not evidence_path(witness, '.json'):
        raise ReceiptError(f'{label}: evidence needs a report and a separate JSON witness')
    if witness == 'receipt.json':
        raise ReceiptError(f'{label}: the release receipt cannot witness itself')

    summary = json.loads(read(witness), object_pairs_hook=unique_pairs)
    if not isinstance(summary, dict) or (
        summary.get('candidate'),
        summary.get('tree'),
        summary.get('route'),
    ) != (head, tree, route):
        raise ReceiptError(f'{label}: witness has the wrong candidate, tree or route')
    source = summary.get('source')
    if (
        not isinstance(source, dict)
        or not locator(source.get('location'))
        or not has_digest(source.get('sha256'))
    ):
        raise ReceiptError(f'{label}: witness lacks a reviewable source-run location and digest')
    hosted = verify(source, route)
    entries = summary.get('entries')
    entry = entries.get(name) if isinstance(entries, dict) else None
    if not isinstance(entry, dict) or (entry.get('status'), entry.get('result')) != (
        mark.get('status'),
        result,
    ):
        raise ReceiptError(f'{label}: result differs from the source-run witness')
    checks = entry.get('checks')
    if (
        not isinstance(checks, dict)
        or not checks
        or not all(
            check.strip() and result_check(observation) for check, observation in checks.items()
        )
    ):
        raise ReceiptError(f'{label}: missing or failed observed Result checks')
    lines = read(path).splitlines()
    required = {
        f'Candidate: {head}',
        f'Route: {route}',
        f'Source run: {source["location"]}',
        f'Witness: {witness}',
        f'Result for {name}: {result}',
    }
    if route.startswith('live-'):
        required.add('Mode: live')
    if route in APP_SIZES:
        required.add('Theme: light')
    if not required <= set(lines):
        raise ReceiptError(f'{label}: {path} lacks candidate, route, source or result evidence')
    return path, summary, hosted


def coverage(
    observe,
    rows,
    expected: set[str],
    route: str,
    app_counts: dict[str, int],
    wheel: dict | None,
) -> None:
    """Require one passing observed result for every entry on this route."""
    found = set(rows) if isinstance(rows, dict) else set()
    if found != expected:
        why = f'missing {sorted(expected - found)}, extra {sorted(found - expected)}'
        raise ReceiptError(f'{route}: {why}')
    for name in sorted(expected):
        label = f'{route}/{name}'
        mark = rows[name]
        if not isinstance(mark, dict) or mark.get('status') != 'pass':
            raise ReceiptError(f'{label}: a passing result is required')
        _, summary, hosted = observe(mark, route, name)
        entry = summary['entries'][name]
        if route in APP_SIZES and (
            (summary.get('viewport'), summary.get('theme')) != (APP_SIZES[route], 'light')
            or type(entry.get('captured_cards')) is not int
            or entry['captured_cards'] != app_counts.get(name)
            or entry.get('completed') is not True
        ):
            raise ReceiptError(f'{label}: missing the completed light-theme card capture')
        if route == 'app-connected' or route.startswith('live-'):
            mode = 'connected' if route == 'app-connected' else 'live'
            if summary.get('mode') != mode or not provider_evidence(
                entry.get('provider'), route, name
            ):
                raise ReceiptError(f'{label}: missing the {mode} provider receipt')
        if route == 'notebook' and summary.get('wheel_run') != wheel:
            raise ReceiptError(f'{label}: witness differs from the installed candidate wheel run')
        commands = declared_result(route, name, entry)
        if hosted is not None:
            hosted_result(hosted, route, name, commands, wheel)


def inspections(read, observe, rows) -> None:
    """Check all four reports and the written disposition of remaining findings."""
    if not isinstance(rows, dict) or set(rows) != set(REPORTS):
        raise ReceiptError('missing a required interface or fresh consistency inspection report')
    reports = set()
    for name, limit in REPORTS.items():
        mark = rows[name]
        round_no = mark.get('round') if isinstance(mark, dict) else None
        if type(round_no) is not int or not 1 <= round_no <= limit:
            raise ReceiptError(f'inspection/{name}: invalid inspection round')
        path, summary, _ = observe(mark, f'inspection-{name}', name)
        if path in reports:
            raise ReceiptError(f'inspection/{name}: each inspection needs a separate report')
        if type(summary.get('round')) is not int or summary['round'] != round_no:
            raise ReceiptError(f'inspection/{name}: witness has a different inspection round')
        if summary.get('release_blockers') != [] or summary.get('unverified') != []:
            raise ReceiptError(f'inspection/{name}: close all blocking and unverified findings')
        lines = read(path).splitlines()
        if not {'Release blockers: none', 'Unverified steps: none'} <= set(lines):
            raise ReceiptError(
                f'inspection/{name}: report must state the blocking and unverified results'
            )
        reports.add(path)
        status, issues = mark.get('status'), mark.get('issues', [])
        if status == 'pass' and issues == []:
            continue
        if status != 'filed' or round_no != limit or not isinstance(issues, list) or not issues:
            raise ReceiptError(f'inspection/{name}: file remaining findings at the round limit')
        for issue in issues:
            if (
                not isinstance(issue, str)
                or not issue.strip()
                or f'Nonblocking follow-up: {issue}' not in lines
            ):
                raise ReceiptError(f'inspection/{name}: invalid filed issue {issue!r}')


def validate(
    read,
    head: str,
    tree: str,
    expected: dict[str, set[str]],
    *,
    wheel: dict | None = None,
    app_counts: dict[str, int] | None = None,
    source_api=None,
) -> dict[str, int]:
    """Check the exact candidate and every required replay and inspection receipt."""
    receipt = json.loads(read('receipt.json'), object_pairs_hook=unique_pairs)
    if (
        not isinstance(receipt, dict)
        or type(receipt.get('schema')) is not int
        or receipt['schema'] != 1
        or receipt.get('head') != head
        or receipt.get('tree') != tree
    ):
        raise ReceiptError('lesson receipt must name the exact candidate commit and tree')
    replays = receipt.get('replays')
    if not isinstance(replays, dict) or set(replays) != set(expected):
        raise ReceiptError('lesson receipt does not contain every replay and live assistant route')
    if 'notebook' in expected:
        candidate_wheel(wheel, head, expected['notebook'])
    if app_counts is None:
        app_counts = app_card_counts()

    def verify(source, route):
        return verify_source(source, head, route, source_api)

    observe = partial(evidence, read, verify, (head, tree))
    for route, names in expected.items():
        coverage(observe, replays[route], names, route, app_counts, wheel)
    inspections(read, observe, receipt.get('inspection'))
    return {route: len(names) for route, names in expected.items()}


def assistant_inventory() -> dict[str, list[dict]]:
    """The examples and intake cases of this checkout, each run with Show actions on and off."""
    sys.path.insert(0, str(lesson_pages.ROOT / 'tools'))
    import assistant_intake  # noqa: PLC0415 - beside the tools it drives, not in this folder
    import assistant_matrix  # noqa: PLC0415

    names = assistant_matrix.examples('')
    return {
        'examples': [{'case': name, 'project': name} for name in names],
        'intake': [{'case': name, 'project': f'intake-{name}'} for name in assistant_intake.CASES],
    }


def assistant_receipt_problems(head: str, expected: dict, witnesses: list) -> list[str]:
    """Why the live assistant runs do not cover every case in both modes at this commit."""
    rows = [*expected['examples'], *expected['intake']]
    projects = {row['case']: row['project'] for row in rows}
    wanted = {(case, shown) for case in projects for shown in (True, False)}
    if not rows or len(projects) != len(rows):
        return ['the list of assistant cases is empty or names a case twice']
    problems, seen = [], set()
    for witness in witnesses:
        row = witness if isinstance(witness, dict) else {}
        case, shown = row.get('case'), row.get('show_actions')
        mode = {True: 'on', False: 'off'}.get(shown) if isinstance(shown, bool) else None
        label = f'{case} with Show actions {mode}'
        if not isinstance(case, str) or mode is None or (case, shown) not in wanted:
            problems.append(f'{label}: not a case of this commit')
            continue
        if (case, shown) in seen:
            problems.append(f'{label}: reported twice')
        seen.add((case, shown))
        if row.get('result') != 'pass':
            problems.append(f'{label}: {row.get("result") or "no result"}, not pass')
        record = row.get('record')
        record = record if isinstance(record, dict) else {}
        if record.get('edi_revision') != head:
            problems.append(f'{label}: its app is {record.get("edi_revision")}, not {head}')
        if (record.get('project'), record.get('show_actions')) != (projects[case], shown):
            problems.append(f'{label}: its record is of another run')
        if record.get('outcome', 'ended') != 'ended':
            problems.append(f'{label}: the run {record["outcome"]}')
        if not has_digest(row.get('log_sha256')):
            problems.append(f'{label}: no digest of its log')
    for case, shown in sorted(wanted - seen):
        problems.append(f'{case} with Show actions {"on" if shown else "off"}: missing')
    return problems


def assistant_witnesses(folders: list[Path]) -> list[dict]:
    """The rows for the receipt from the output of assistant_matrix.py and assistant_intake.py."""
    rows = []
    for folder in folders:
        for row in json.loads((folder / 'summary.json').read_text(encoding='utf-8')):
            out = folder / row['case'] / row.get('mode', '')
            passed = row['green'] and row.get('agreement', 'yes') == 'yes'
            if not (out / 'record.json').is_file():
                continue  # the check names it as missing
            rows.append({
                'case': row['case'],
                'show_actions': row['mode'] == 'on',
                'result': 'pass' if passed else 'fail',
                'record': json.loads((out / 'record.json').read_text(encoding='utf-8')),
                'log_sha256': hashlib.sha256((out / 'app.log').read_bytes()).hexdigest(),
            })
    return rows


def capture(args: list[str]) -> str:
    """Read an immutable Git object or an authenticated GitHub response."""
    return subprocess.check_output(args, cwd=lesson_pages.ROOT, text=True, timeout=30).strip()


def check_commit(revision: str, wheel: dict) -> dict:
    """Check the workflow candidate against an immutable commit in the same repository."""
    head = capture(['git', 'rev-parse', 'HEAD'])
    tree = capture(['git', 'rev-parse', 'HEAD^{tree}'])
    if head != os.environ.get('GITHUB_SHA'):
        raise ReceiptError('checked out candidate does not match the workflow head')
    slug = os.environ.get('GITHUB_REPOSITORY')
    if slug != 'enhantica/edi':
        raise ReceiptError('candidate receipts must be read from the edi repository')
    commit = json.loads(capture(['gh', 'api', f'repos/{slug}/git/commits/{revision}']))
    if commit.get('sha') != revision:
        raise ReceiptError('release evidence did not resolve to the requested commit')

    @cache
    def read(path: str) -> str:
        source = f'repos/{slug}/contents/release-evidence/{head}/{path}?ref={revision}'
        return capture(['gh', 'api', source, '-H', 'Accept: application/vnd.github.raw'])

    @cache
    def source_api(endpoint: str) -> dict | bytes:
        command = ['gh', 'api', f'repos/{slug}/{endpoint}']
        if endpoint.endswith(('/logs', '/zip')):
            # Keep raw bytes inside the parser so the digest covers the retained artifact or log.
            return subprocess.check_output(
                [*command, '--allow-escape-sequences'], cwd=lesson_pages.ROOT, timeout=30
            )
        return json.loads(capture(command))

    rows = json.loads(read('assistant.json'), object_pairs_hook=unique_pairs)
    cases = assistant_inventory()
    if problems := assistant_receipt_problems(head, cases, rows):
        raise ReceiptError('assistant: ' + '; '.join(problems[:20]))
    counts = validate(read, head, tree, inventory(), wheel=wheel, source_api=source_api)
    counts['assistant'] = len(rows)
    return {'candidate': head, 'tree': tree, 'receipt_commit': revision, 'passes': counts}


def main() -> int:
    """Validate a receipt commit provided to the full release workflow."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        'receipt_commit', nargs='?', default='', help='full SHA of the committed release evidence'
    )
    parser.add_argument('--wheel-run', type=Path, help='installed candidate notebook run summary')
    parser.add_argument(
        '--assistant',
        nargs='+',
        type=Path,
        metavar='OUTPUT',
        help='print assistant.json from the output folders of the matrix and the intake runs',
    )
    args = parser.parse_args()
    if args.assistant:
        rows = assistant_witnesses(args.assistant)
        print(json.dumps(rows, indent=1))
        head = capture(['git', 'rev-parse', 'HEAD'])
        problems = assistant_receipt_problems(head, assistant_inventory(), rows)
        print('\n'.join(problems), file=sys.stderr)
        return int(bool(problems))
    if args.wheel_run is None:
        parser.error('--wheel-run is required')
    revision = args.receipt_commit
    if not SHA.fullmatch(revision):
        parser.error('receipt commit must be a full lower-case Git SHA')
    try:
        wheel = json.loads(
            args.wheel_run.read_text(encoding='utf-8'), object_pairs_hook=unique_pairs
        )
        proof = check_commit(revision, wheel)
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
        print(f'Lesson release refused: {error}')
        return 1
    print(json.dumps(proof))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
