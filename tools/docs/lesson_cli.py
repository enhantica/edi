#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Run each lesson's command-line version and write what every command printed (edi ADR-0119).

    python tools/docs/lesson_cli.py OUT [ID ...]   # OUT/lesson-<id>/: index.md, commands.sh, work/
    python tools/docs/lesson_cli.py OUT --checked-results  # lessons with saved-result checks

A lesson's CLI steps are its record's `cli` commands, the ones its Command line page shows. Each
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
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/docs'))

import lesson_pages  # noqa: E402 - beside this script

# A step's output past this many lines is cut in index.md; work/ keeps the files themselves.
SHOWN_LINES = 300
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


def run_lesson(record: dict, folder: Path, env: dict[str, str]) -> tuple[bool, int, int]:
    """Verify the lesson's commands and the saved result, with step counts."""
    steps = record['steps']
    with_cli = {
        number
        for number, step in enumerate(steps, start=1)
        if 'cli' in step.get('interfaces', record['interfaces']) and step.get('cli', '').strip()
    }
    if not with_cli:
        raise ValueError(f'{record["id"]}: no commands for the Command line lesson')
    if folder.exists():
        shutil.rmtree(folder)
    work = folder / 'work'
    work.mkdir(parents=True)
    lesson_pages.prepare_start(record, work)
    title = lesson_pages.lesson_title(record)
    lines = [f'# {title}: command line', '']
    script = ['#!/bin/bash', f'# {title}', 'set -e -o pipefail', '']
    ok, ran = True, 0
    for number, step in enumerate(steps, start=1):
        lines += [f'## {number}. {lesson_pages.step_text(step)}', '']
        if 'cli' not in step.get('interfaces', record['interfaces']):
            lines += ['*Not available in the Command line version.*', '']
            continue
        if number not in with_cli:
            lines += ['*No commands in the record.*', '']
            continue
        script += [f'# {number}. {step["action"]}', step['cli'].rstrip(), '']
        if not ok:
            lines += ['```bash', step['cli'].rstrip(), '```', '']
            lines += ['*Not run: an earlier step failed.*', '']
            continue
        code, out, seconds = run_step(step['cli'], work, env)
        ran += 1
        lines += ['```bash', step['cli'].rstrip(), '```', '']
        lines += [f'Output (exit {code}, {seconds:.1f} s):', '', '```text', *shown(out), '```', '']
        if code:
            ok = False
    if verifier := record.get('cli_verify'):
        lines += ['## Verify the saved result', '', '```bash', verifier.rstrip(), '```', '']
        script += ['# Verify the saved result', verifier.rstrip(), '']
        if ok:
            code, out, seconds = run_step(verifier, work, env)
            ok = code == 0
            lines += [
                f'Result check (exit {code}, {seconds:.1f} s)',
                '',
                '```text',
                *shown(out),
                '```',
                '',
            ]
        else:
            lines += ['The result check waits for the lesson steps to pass.', '']
    status = 'all checks passed' if ok else 'a command or result check failed'
    when = time.strftime('%Y-%m-%d %H:%M UTC', time.gmtime())
    counts = f'{ran} of {len(with_cli)} steps with commands run, {len(steps)} steps in all'
    head = [f'Run {when}: {status}; {counts}.', '']
    lines[2:2] = head
    (folder / 'index.md').write_text('\n'.join(lines) + '\n', encoding='utf-8')
    (folder / 'commands.sh').write_text('\n'.join(script) + '\n', encoding='utf-8')
    return ok, ran, len(with_cli)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('out', type=Path)
    parser.add_argument('ids', nargs='*')
    parser.add_argument(
        '--checked-results', action='store_true', help='require an authored saved-result check'
    )
    args = parser.parse_args(argv)
    _, records = lesson_pages.load()
    eligible = [
        lesson
        for lesson, record in records.items()
        if 'cli' in record['interfaces'] and (not args.checked_results or record.get('cli_verify'))
    ]
    ids = args.ids or eligible
    if not ids:
        parser.error('no lessons with saved-result checks')
    for lesson in ids:
        if lesson not in eligible:
            parser.error(f'{lesson} has no eligible Command line lesson')
    env = dict(os.environ)
    # `python` in the commands is this interpreter, the one with edi installed.
    env['PATH'] = f'{Path(sys.executable).parent}{os.pathsep}{env.get("PATH", "")}'
    failed = []
    for lesson in ids:
        try:
            ok, ran, total = run_lesson(records[lesson], args.out / f'lesson-{lesson}', env)
        except ValueError as error:
            print(f'lesson_cli: {error}', file=sys.stderr)
            failed.append(lesson)
            continue
        print(f'lesson_cli: {lesson} {"ok" if ok else "FAILED"} ({ran}/{total} steps)', flush=True)
        if not ok:
            failed.append(lesson)
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
