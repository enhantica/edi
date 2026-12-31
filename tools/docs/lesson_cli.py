#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Run each lesson's command-line version and write what every command printed (edi ADR-0119).

    python tools/docs/lesson_cli.py OUT [ID ...]   # OUT/lesson-<id>/: index.md, commands.sh, work/
    python tools/docs/lesson_cli.py OUT --checked-results  # lessons with saved-result checks
    python tools/docs/lesson_cli.py OUT --list FILE  # add the lessons to CI's list of tests

The execution inventory names each Command line step with shell commands. Each
lesson runs in a fresh OUT/lesson-<id>/work folder, step by step, with this interpreter as
`python`. The first command that fails stops that lesson, since the later steps need its result.
index.md holds every step with its commands and their real output; work/ keeps the case files
and what the commands wrote.
"""

from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / 'tools/docs'), str(ROOT / 'tools/ci')]

import lesson_execution  # noqa: E402 - beside this script
import lesson_pages  # noqa: E402 - beside this script
import outcomes  # noqa: E402 - how CI records each lesson

# A step's output past this many lines is cut in index.md; work/ keeps the files themselves.
SHOWN_LINES = 300
# How many last lines of a failed command's output the log repeats.
REASON_LINES = 15
TIMEOUT = 1800


def run_step(commands: str, work: Path, env: dict[str, str]) -> tuple[int, str, float]:
    start = time.monotonic()
    try:
        done = subprocess.run(
            ['bash', '-e', '-o', 'pipefail', '-c', commands],
            cwd=work,
            env=env,
            capture_output=True,
            text=True,
            timeout=TIMEOUT,
            check=False,
        )
        code, out = done.returncode, done.stdout + done.stderr
    except subprocess.TimeoutExpired as error:
        code, out = 124, f'{error.stdout or ""}{error.stderr or ""}\n(stopped after {TIMEOUT} s)'
    return code, out, time.monotonic() - start


def shown(out: str) -> list[str]:
    lines = out.rstrip().splitlines()
    if len(lines) > SHOWN_LINES:
        cut = len(lines) - SHOWN_LINES
        lines = [*lines[:SHOWN_LINES], f'... ({cut} more lines)']
    return lines


def reason(what: str, code: int, out: str) -> str:
    """Say which command failed, with its exit code and the end of what it printed."""
    return '\n'.join([f'{what}: exit {code}', *out.rstrip().splitlines()[-REASON_LINES:]])


def run_verifier(
    record: dict,
    work: Path,
    env: dict[str, str],
    lines: list[str],
    script: list[str],
    *,
    passed: bool,
    reasons: list[str],
) -> bool:
    lesson, verifier = record['id'], record['cli_verify']
    lines += ['## Verify the saved result', '', '```bash', verifier.rstrip(), '```', '']
    script += ['# Verify the saved result', verifier.rstrip(), '']
    if not passed:
        lines += ['The result check waits for the lesson steps to pass.', '']
        return False
    code, out, seconds = run_step(verifier, work, env)
    lines += [
        f'Result check (exit {code}, {seconds:.1f} s)',
        '',
        '```text',
        *shown(out),
        '```',
        '',
    ]
    if code != 0:
        reasons.append(reason('result check', code, out))
        return False
    try:
        lesson_execution.check_saved_result(lesson, out)
    except ValueError as error:
        lines += [str(error), '']
        reasons.append(f'result check: {error}')
        return False
    with tempfile.TemporaryDirectory(prefix='missing-result-', dir=work.parent) as empty:
        missing_code, _, _ = run_step(verifier, Path(empty), env)
    if missing_code in {0, 124}:
        lines += ['Result check failed to reject a missing saved project.', '']
        reasons.append(f'result check without the saved project: exit {missing_code}')
        return False
    lines += ['The verifier also rejected a missing saved project.', '']
    return True


def verify_displayed_result(
    lesson: str, outputs: dict[str, str], lines: list[str], reasons: list[str]
) -> bool:
    lines += ['## Verify the displayed result', '']
    try:
        lesson_execution.check_output(lesson, 'cli', outputs)
    except ValueError as error:
        lines += [str(error), '']
        reasons.append(f'displayed result: {error}')
        return False
    lines += ['Expected results matched at the declared steps.', '']
    return True


def run_lesson(
    record: dict, folder: Path, env: dict[str, str], reasons: list[str]
) -> tuple[bool, int, int]:
    """Verify the lesson's commands and the saved result.

    Returns whether all passed, how many steps passed and how many have commands. `reasons`
    takes what failed.
    """
    steps = record['steps']
    with_cli = lesson_execution.cli_commands(record)
    if folder.exists():
        shutil.rmtree(folder)
    work = folder / 'work'
    work.mkdir(parents=True)
    lesson_pages.prepare_start(record, work)
    title = lesson_pages.lesson_title(record)
    lines = [f'# {title}: command line', '']
    script = ['#!/bin/bash', f'# {title}', 'set -e -o pipefail', '']
    ok, passed = True, 0
    outputs = {}
    for number, step in enumerate(steps, start=1):
        lines += [f'## {number}. {lesson_pages.step_text(step)}', '']
        if 'cli' not in step.get('interfaces', record['interfaces']):
            lines += ['*Not available in the Command line version.*', '']
            continue
        if step['id'] not in with_cli:
            lines += ['*Reading step.*', '']
            continue
        script += [f'# {number}. {step["action"]}', step['cli'].rstrip(), '']
        if not ok:
            lines += ['```bash', step['cli'].rstrip(), '```', '']
            lines += ['*Not run: an earlier step failed.*', '']
            continue
        code, out, seconds = run_step(step['cli'], work, env)
        outputs[step['id']] = out
        lines += ['```bash', step['cli'].rstrip(), '```', '']
        lines += [f'Output (exit {code}, {seconds:.1f} s):', '', '```text', *shown(out), '```', '']
        if code:
            ok = False
            reasons.append(reason(f'step {number} ({step["id"]})', code, out))
        else:
            passed += 1
    if lesson_execution.saved_result_requirements(record['id']) is not None:
        ok = run_verifier(record, work, env, lines, script, passed=ok, reasons=reasons)
    elif ok:
        ok = verify_displayed_result(record['id'], outputs, lines, reasons)
    status = 'all checks passed' if ok else 'a command or result check failed'
    counts = f'{passed} of {len(with_cli)} steps with commands passed, {len(steps)} steps in all'
    lines[2:2] = [
        f'Run {time.strftime("%Y-%m-%d %H:%M UTC", time.gmtime())}: {status}; {counts}.',
        '',
    ]
    (folder / 'index.md').write_text('\n'.join(lines) + '\n', encoding='utf-8')
    (folder / 'commands.sh').write_text('\n'.join(script) + '\n', encoding='utf-8')
    return ok, passed, len(with_cli)


def run_recorded(record: dict, out: Path, env: dict[str, str], target) -> bool:
    """Run one lesson, print its result and keep it as an outcome when CI asks."""
    lesson, began = record['id'], time.monotonic()
    test = f'docs/lessons::{lesson}'
    if target:
        target.start(test)
    reasons = []
    try:
        ok, passed, total = run_lesson(record, out / f'lesson-{lesson}', env, reasons)
        why = '' if ok else '\n'.join([f'{passed} of {total} steps passed', *reasons])
        print(
            f'lesson_cli: {lesson} {"ok" if ok else "FAILED"} ({passed}/{total} steps)', flush=True
        )
        for text in reasons:
            print(f'lesson_cli: {lesson} {text}', flush=True)
    except ValueError as error:
        ok, why = False, str(error)
        print(f'lesson_cli: {error}', file=sys.stderr)
    if target:
        target.end(test, 'passed' if ok else 'failed', time.monotonic() - began, why)
    return ok


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('out', type=Path)
    parser.add_argument('ids', nargs='*')
    parser.add_argument(
        '--checked-results', action='store_true', help='require an authored saved-result check'
    )
    parser.add_argument('--list', dest='target', help=argparse.SUPPRESS)
    args = parser.parse_args(argv)
    _, records = lesson_pages.load()
    if problems := lesson_execution.check(records):
        for problem in problems:
            print(f'lesson_cli: {problem}', file=sys.stderr)
        return 1
    eligible = [
        lesson
        for lesson, record in records.items()
        if 'cli' in record['interfaces'] and (not args.checked_results or record.get('cli_verify'))
    ]
    if args.target:
        rows = [(f'docs/lessons::{lesson}', True) for lesson in eligible]
        outcomes.append_list(args.target, 'lessons', rows)
        return 0
    ids = args.ids or eligible
    if not ids:
        parser.error('no lessons with saved-result checks')
    for lesson in ids:
        if lesson not in eligible:
            parser.error(f'{lesson} has no eligible Command line lesson')
    env = dict(os.environ)
    # `python` in the commands is this interpreter, the one with edi installed.
    env['PATH'] = f'{Path(sys.executable).parent}{os.pathsep}{env.get("PATH", "")}'
    target = outcomes.writer('lessons')
    done = [run_recorded(records[lesson], args.out, env, target) for lesson in ids]
    return 0 if all(done) else 1


if __name__ == '__main__':
    sys.exit(main())
