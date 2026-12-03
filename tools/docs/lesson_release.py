#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Prove the lesson checklist for the exact release candidate (ADR-0120)."""

from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
from functools import cache
from pathlib import PurePosixPath

import app_builtin_tutorials
import lesson_pages

SHA = re.compile(r'[0-9a-f]{40}')
REPORTS = {'application': 3, 'notebook': 3, 'cli': 3, 'consistency': 2}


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


def evidence(read, head: str, mark: dict, route: str, name: str) -> str:
    """Load a candidate-bearing evidence report in the same commit as the receipt."""
    label = f'{route}/{name}'
    path = mark.get('evidence')
    result = mark.get('result')
    if not isinstance(result, str) or not result.strip():
        raise ReceiptError(f'{label}: result is missing')
    if not isinstance(path, str) or not re.fullmatch(r'[a-zA-Z0-9_/.-]+\.md', path):
        raise ReceiptError(f'{label}: evidence must name a Markdown report')
    if PurePosixPath(path).is_absolute() or '..' in PurePosixPath(path).parts:
        raise ReceiptError(f'{label}: invalid report path {path!r}')
    lines = set(read(path).splitlines())
    required = {f'Candidate: {head}', f'Route: {route}', f'Result for {name}: {result}'}
    if route.startswith('live-'):
        required.add('Mode: live')
    if route in {'app-1440x900', 'app-1024x700'}:
        required.add('Theme: light')
    if not required <= lines:
        raise ReceiptError(f'{label}: {path} lacks candidate, route or result evidence')
    return path


def coverage(read, head: str, rows, expected: set[str], label: str) -> None:
    """Require one passing result with a same-candidate report for every entry."""
    found = set(rows) if isinstance(rows, dict) else set()
    if found != expected:
        why = f'missing {sorted(expected - found)}, extra {sorted(found - expected)}'
        raise ReceiptError(f'{label}: {why}')
    for name in sorted(expected):
        mark = rows[name]
        if not isinstance(mark, dict) or mark.get('status') != 'pass':
            raise ReceiptError(f'{label}/{name}: a passing result is required')
        evidence(read, head, mark, label, name)


def inspections(read, head: str, rows) -> None:
    """Check all four reports and the written disposition of remaining findings."""
    if not isinstance(rows, dict) or set(rows) != set(REPORTS):
        raise ReceiptError('missing a required interface or fresh consistency inspection report')
    reports = set()
    for name, limit in REPORTS.items():
        mark = rows[name]
        round_no = mark.get('round') if isinstance(mark, dict) else None
        if type(round_no) is not int or not 1 <= round_no <= limit:
            raise ReceiptError(f'inspection/{name}: invalid inspection round')
        path = evidence(read, head, mark, f'inspection-{name}', name)
        if path in reports:
            raise ReceiptError(f'inspection/{name}: each inspection needs a separate report')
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
                or f'Filed finding: {issue}' not in read(path).splitlines()
            ):
                raise ReceiptError(f'inspection/{name}: invalid filed issue {issue!r}')


def validate(read, head: str, tree: str, expected: dict[str, set[str]]) -> dict[str, int]:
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
    for label, names in expected.items():
        coverage(read, head, replays[label], names, label)
    inspections(read, head, receipt.get('inspection'))
    return {label: len(names) for label, names in expected.items()}


def capture(args: list[str]) -> str:
    """Read an immutable Git object or an authenticated GitHub response."""
    return subprocess.check_output(args, cwd=lesson_pages.ROOT, text=True, timeout=30).strip()


def check_commit(revision: str) -> dict:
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

    counts = validate(read, head, tree, inventory())
    return {'candidate': head, 'tree': tree, 'receipt_commit': revision, 'passes': counts}


def main() -> int:
    """Validate a receipt commit provided to the full release workflow."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('receipt_commit', help='full SHA of the committed release evidence')
    args = parser.parse_args()
    revision = args.receipt_commit
    if not SHA.fullmatch(revision):
        parser.error('receipt commit must be a full lower-case Git SHA')
    try:
        proof = check_commit(revision)
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
        print(f'Lesson release refused: {error}')
        return 1
    print(json.dumps(proof))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
