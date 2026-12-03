#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Replay the app's walkthroughs and lessons fast and print each one's estimated learner time.

    pixi run -e app python tools/docs/replay_plans.py OUTPUT [PLAN.js ...]

Without plans, the app's own walkthroughs in `app/docs`, then every lesson whose record gives App
steps (edi ADR-0119), its plan written from the record. Each runs through
`tools/docs/capture-gui.sh OUTPUT/<plan> --docs-script PLAN --docs-replay` (edi ADR-0060), its
receipts in OUTPUT/<plan>/replay.json; the run fails on the first one that does not finish. The
estimate is tools/docs/lesson_timing.py's; a lesson's includes reading its App page.
"""

from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/docs'))

import lesson_pages  # noqa: E402
import lesson_timing  # noqa: E402

PLANS = (ROOT / 'app/docs/y2o3-spodi.js', ROOT / 'app/docs/workflow-reference.js')
TUTORIALS = ROOT / 'app/tutorials'
RESULT_CHECKS = {'expectPattern': 'pattern', 'expectChi2': 'fit'}


def replay(plan: Path, folder: Path) -> bool:
    # The capture tool refuses a folder holding an earlier run.
    shutil.rmtree(folder, ignore_errors=True)
    command = ['bash', str(ROOT / 'tools/docs/capture-gui.sh'), str(folder)]
    result = subprocess.run(
        [*command, '--docs-script', str(plan), '--docs-replay'], cwd=ROOT, check=False
    )
    if result.returncode != 0:
        print(f'replay_plans: {plan.name} failed ({result.returncode})', file=sys.stderr)
    return result.returncode == 0


def lesson_plans(output: Path) -> list[tuple[Path, int]]:
    """Each lesson with App steps: its plan, written from its record, and its App page's words."""
    sections, records = lesson_pages.load()
    plans = []
    for section in sections:
        for lesson in map(str, section['lessons']):
            record = records[lesson]
            if has_result_checks(lesson_cards(record)) or record['start'].get('prepared'):
                continue  # These checks must run in the actual App walkthrough.
            if not any(step.get('app') for step in record['steps']):
                continue
            # The fast replay opens the lesson's start example; a lesson that starts from an empty
            # project has none, and its built-in tutorial's walk replays it instead.
            if not record['start'].get('cases'):
                continue
            plan = output / 'plans' / f'lesson-{lesson}.js'
            plan.parent.mkdir(parents=True, exist_ok=True)
            prepared = lesson_pages.prepare_start(
                record, (plan.parent / f'inputs-{lesson}').resolve()
            )
            plan.write_text(lesson_pages.app_plan(record, prepared), encoding='utf-8')
            plans.append((plan, lesson_pages.words(lesson_pages.page(record, 'app', records))))
    return plans


def lesson_cards(record: dict) -> list[dict]:
    """The authored App cards and their independent expected results."""
    return [card for step in record['steps'] for card in step.get('callouts', [])]


def has_result_checks(cards: list[dict]) -> bool:
    return any(RESULT_CHECKS.keys() & card.keys() for card in cards)


def result_receipt(
    log: str, tutorial: str, cards: list[dict], prepared: str | None = None
) -> None:
    """Require the full card sequence and every authored result and folder choice once."""
    lesson = re.escape(tutorial)
    visited = re.findall(
        rf'^edi_app --demo: tutorial {lesson} at step (\d+) of (\d+)$', log, re.MULTILINE
    )
    count = len(cards)
    if [(int(num), int(total)) for num, total in visited] != [
        (num, count) for num in range(1, count + 1)
    ]:
        raise ValueError(f'{tutorial}: the App walkthrough did not visit every card in order')
    finished = re.findall(r'^edi_app --demo: tutorial-complete (\S+) (\d+)$', log, re.MULTILINE)
    if finished != [(tutorial, str(count))]:
        raise ValueError(f'{tutorial}: the App walkthrough did not report completion')
    expected = [
        (kind, str(step), card['title'])
        for step, card in enumerate(cards, 1)
        for key, kind in RESULT_CHECKS.items()
        if key in card
    ]
    got = re.findall(
        r'^edi_app --demo: (pattern|fit) result verified at step (\d+): (.+)$', log, re.MULTILINE
    )
    if got != expected or (not expected and prepared is None):
        raise ValueError(f'{tutorial}: result receipts differ: expected {expected}, got {got}')
    selections = re.findall(
        r'^edi_app --demo: prepared project opened at step (\d+): (.+)$', log, re.MULTILINE
    )
    if prepared is not None:
        expected_selections = [
            (str(step), prepared)
            for step, card in enumerate(cards, 1)
            if card.get('check') == f'opened-local:{prepared}'
        ]
        if len(expected_selections) != 1 or selections != expected_selections:
            raise ValueError(f'{tutorial}: the saved project was not opened at its authored card')
    elif selections:
        raise ValueError(f'{tutorial}: the App walkthrough opened an unexpected prepared project')


def replay_results(output: Path, selected: list[str] | None = None) -> bool:
    """Run lessons with numerical App checks or a saved starting project in a fresh profile."""
    _, records = lesson_pages.load()
    manifest = json.loads((TUTORIALS / 'manifest.json').read_text(encoding='utf-8'))['tutorials']
    positions = {item['id']: index for index, item in enumerate(manifest, 1)}
    if len(positions) != len(manifest):
        raise ValueError('The App walkthrough manifest repeats an ID')
    for lesson in selected or records:
        record = records[lesson]
        cards = lesson_cards(record)
        if not has_result_checks(cards) and not record['start'].get('prepared'):
            if selected:
                raise ValueError(f'{lesson}: no App result check or saved project is recorded')
            continue
        tutorial = f'lesson-{lesson}'
        if not replay_lesson_results(output, tutorial, positions[tutorial], record, cards):
            return False
    return True


def replay_lesson_results(
    output: Path, tutorial: str, position: int, record: dict, cards: list[dict]
) -> bool:
    selector = f'tutorials-{position:02d}-'
    folder = output / f'{tutorial}-result-check'
    folder.mkdir(parents=True, exist_ok=True)
    executable = os.environ.get('EDI_DOCS_APP') or str(ROOT / 'build/app/app/edi_app')
    with tempfile.TemporaryDirectory(prefix='profile-', dir=folder) as temp:
        profile = Path(temp).resolve()
        runtime = profile / 'runtime'
        runtime.mkdir(mode=0o700)
        (profile / 'tmp').mkdir()
        env = {
            **os.environ,
            'XDG_CONFIG_HOME': str(profile / 'config'),
            'XDG_DATA_HOME': str(profile / 'data'),
            'XDG_CACHE_HOME': str(profile / 'cache'),
            'XDG_RUNTIME_DIR': str(runtime),
            'EDI_DEMO_THEME': 'light',
            'EDI_DEMO_TUTORIAL_SIZE': '1440x900',
            'EDI_CAPTURE_WIDTH': '1440',
            'EDI_CAPTURE_HEIGHT': '900',
            'EDI_DEMO_CHECK_LESSON_RESULTS': '1',
            'EDI_TUTORIALS_DIR': str(TUTORIALS),
        }
        # The display helper needs a short Unix socket path. Isolate the App's
        # temporary files after it starts the display.
        env.pop('TMPDIR', None)
        env.pop('EDI_DEMO_REPORT_ONLY', None)
        env.pop('EDI_DEMO_STEP_SHOTS', None)
        env.pop('EDI_DEMO_TUTORIAL_SHOTS', None)
        env.pop('EDI_DEMO_PREPARED_PROJECT', None)
        prepared = lesson_pages.prepare_start(record, profile / 'start')
        if prepared is not None:
            env['EDI_DEMO_PREPARED_PROJECT'] = str(prepared)
        log = folder / 'replay.log'
        with log.open('wb') as stream:
            proc = subprocess.Popen(
                [
                    'bash',
                    '-c',
                    (
                        'source tools/ci/app-platform.sh; app_capture_platform docs-lessons '
                        '|| exit; export TMPDIR="$4"; "$1" --demo "$2" --demo-only "$3"'
                    ),
                    '--',
                    executable,
                    str(profile / 'frames'),
                    selector,
                    str(profile / 'tmp'),
                ],
                cwd=ROOT,
                env=env,
                stdout=stream,
                stderr=subprocess.STDOUT,
                start_new_session=True,
            )
            try:
                code = proc.wait(timeout=240)
            except subprocess.TimeoutExpired:
                os.killpg(proc.pid, signal.SIGKILL)
                proc.wait()
                print(f'{tutorial}: App walkthrough timed out; see {log}', file=sys.stderr)
                return False
        if code:
            print(f'{tutorial}: App walkthrough failed ({code}); see {log}', file=sys.stderr)
            return False
        try:
            result_receipt(
                log.read_text(encoding='utf-8', errors='replace'),
                tutorial,
                cards,
                prepared.name if prepared is not None else None,
            )
        except ValueError as exc:
            print(f'{exc}; see {log}', file=sys.stderr)
            return False
    proof = 'results' if has_result_checks(cards) else 'saved project'
    print(f'replay_plans: {tutorial} completed {len(cards)} cards and verified its {proof}')
    return True


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('output', type=Path)
    parser.add_argument('plans', nargs='*', type=Path)
    parser.add_argument('--checked-lessons', nargs='+', metavar='LESSON')
    args = parser.parse_args(argv)
    if args.checked_lessons:
        if args.plans:
            parser.error('--checked-lessons and PLAN files cannot be combined')
        _, records = lesson_pages.load()
        invalid = set(args.checked_lessons) - records.keys()
        if invalid or len(args.checked_lessons) != len(set(args.checked_lessons)):
            parser.error(f'Expected unique lesson IDs, unknown IDs: {sorted(invalid)}')
        return int(not replay_results(args.output, args.checked_lessons))
    runs = [(plan, 0) for plan in args.plans] or [(plan, 0) for plan in PLANS]
    if not args.plans:
        runs += lesson_plans(args.output)
    for plan, words in runs:
        folder = args.output / plan.stem
        if not replay(plan, folder):
            return 1
        steps = lesson_timing.load_steps([folder / 'replay.json'], skip_setup=False)
        estimate = lesson_timing.estimate(steps, words, 0.0)
        print(
            f'replay_plans: {plan.name}: {len(steps)} steps, actions '
            f'{estimate["action_minutes"]:.1f} min, reading {estimate["reading_minutes"]:.1f} min'
        )
    return 0 if args.plans or replay_results(args.output) else 1


if __name__ == '__main__':
    sys.exit(main())
