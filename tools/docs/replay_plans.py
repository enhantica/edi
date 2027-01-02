#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Replay the app's walkthroughs and lessons fast and print each one's estimated learner time.

    pixi run -e app python tools/docs/replay_plans.py OUTPUT [PLAN.js ...]

Without plans, this runs the App's walkthroughs in `app/docs` and every ordinary built-in lesson
from its first card to its last (edi ADR-0119). Prepared projects and numerical results are
checked where the records declare them. Assistant lessons require their own recorded exchanges.
The lessons open the examples of this checkout (ADR-0068), not the published ones, so that a
card and the example it describes change together; EDI_ONLINE_SOURCES takes another collection.
Each explicit plan runs through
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
from concurrent.futures import ThreadPoolExecutor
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
    if not count or [(int(num), int(total)) for num, total in visited] != [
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
    if got != expected:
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


def checkout_sources() -> str:
    """The examples of the checkout, in place of the online collections, as for the app tests."""
    collection = ROOT / 'build/collection'
    subprocess.run(
        ['bash', str(ROOT / 'tools/dev/tree-collection.sh'), str(collection)], cwd=ROOT, check=True
    )
    return f'cod={collection.as_uri()};easydiffraction={collection.as_uri()}'


def lesson_part(lessons: list[str], part: str) -> list[str]:
    """Every N-th lesson from the K-th, so that N parts replay each lesson once."""
    k, _, n = part.partition('/')
    if not (k.isdigit() and n.isdigit() and 1 <= int(k) <= int(n)):
        raise ValueError(f'part {part!r} is not K/N')
    return lessons[int(k) - 1 :: int(n)]


def replay_results(
    output: Path,
    selected: list[str] | None = None,
    *,
    outside_project: Path | None = None,
    part: str = '1/1',
) -> bool:
    """Run the App lesson inventory with one fresh profile per lesson."""
    sections, records = lesson_pages.load()
    manifest = json.loads((TUTORIALS / 'manifest.json').read_text(encoding='utf-8'))['tutorials']
    positions = {item['id']: index for index, item in enumerate(manifest, 1)}
    if len(positions) != len(manifest):
        raise ValueError('The App walkthrough manifest repeats an ID')
    lessons = [
        lesson
        for section in sections
        for lesson in map(str, section['lessons'])
        if 'app' in records[lesson]['interfaces']
    ]
    assistants = [
        lesson
        for lesson in lessons
        if 'assistant' in records[lesson].get('tags', {}).get('interface', [])
    ]
    if selected is None and assistants:
        print(f'replay_plans: recorded assistant exchanges needed for {", ".join(assistants)}')
    chosen = selected if selected is not None else [x for x in lessons if x not in assistants]
    chosen = lesson_part(chosen, part)
    if not chosen:
        raise ValueError('No ordinary App lessons to replay')
    jobs = []
    for lesson in chosen:
        if lesson not in lessons or (
            lesson in assistants and (lesson != '7.3' or not outside_project)
        ):
            raise ValueError(f'{lesson}: use an ordinary App lesson for this replay')
        record = records[lesson]
        cards = lesson_cards(record)
        tutorial = f'lesson-{lesson}'
        if tutorial not in positions or not cards:
            raise ValueError(f'{tutorial}: no complete built-in App lesson is available')
        jobs.append((tutorial, positions[tutorial], record, cards))
    # Made once, before the lessons that share it start.
    if not os.environ.get('EDI_ONLINE_SOURCES'):
        os.environ['EDI_ONLINE_SOURCES'] = checkout_sources()
    with ThreadPoolExecutor(max_workers=4) as pool:
        results = pool.map(
            lambda job: replay_lesson_results(output, *job, outside_project=outside_project), jobs
        )
        return all(list(results))


def report_lesson_failure(log: Path, tutorial: str, reason: str) -> None:
    markers = (
        f'edi_app --demo: tutorial {tutorial} at ',
        f'edi_app --demo: tutorial-complete {tutorial} ',
    )
    lines = log.read_text(encoding='utf-8', errors='replace').splitlines()
    progress_index = next(
        (i for i in range(len(lines) - 1, -1, -1) if lines[i].startswith(markers)), -1
    )
    progress = lines[progress_index] if progress_index >= 0 else 'no walkthrough progress recorded'
    print(f'{tutorial}: App walkthrough {reason}; {progress}; see {log}', file=sys.stderr)
    # What the app itself said last, such as an address that did not answer.
    for line in reversed(lines[progress_index + 1 :]):
        if ' WARNING ' in line:
            print(f'{tutorial}: {line}', file=sys.stderr)
            break
    if reason.startswith('failed ('):
        for line in reversed(lines[progress_index + 1 :]):
            if line.startswith('edi_app --demo: '):
                print(f'{tutorial}: {line}', file=sys.stderr)
                break


def replay_lesson_results(
    output: Path,
    tutorial: str,
    position: int,
    record: dict,
    cards: list[dict],
    *,
    outside_project: Path | None = None,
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
        start = profile / 'start'
        if outside_project is None:
            prepared = lesson_pages.prepare_start(record, start)
        else:
            prepared = start / outside_project.name
            shutil.copytree(outside_project, prepared)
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
                report_lesson_failure(log, tutorial, 'timed out')
                return False
        if code:
            report_lesson_failure(log, tutorial, f'failed ({code})')
            return False
        try:
            result_receipt(
                log.read_text(encoding='utf-8', errors='replace'),
                tutorial,
                cards,
                prepared.name if prepared is not None else None,
            )
            if outside_project is not None:
                from verify_outside_lesson import verify_outside_project  # noqa: PLC0415

                verify_outside_project(prepared)
        except (ValueError, subprocess.CalledProcessError) as exc:
            print(f'{exc}; see {log}', file=sys.stderr)
            return False
    message = f'replay_plans: {tutorial} completed {len(cards)} cards'
    if has_result_checks(cards):
        message += ' and verified its results'
    elif prepared is not None:
        message += ' and verified its saved project'
    print(message, flush=True)
    return True


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('output', type=Path)
    parser.add_argument('plans', nargs='*', type=Path)
    selection = parser.add_mutually_exclusive_group()
    selection.add_argument('--checked-lessons', nargs='+', metavar='LESSON')
    selection.add_argument('--walkthroughs-only', action='store_true')
    selection.add_argument('--lesson-results-only', action='store_true')
    parser.add_argument(
        '--part',
        default='1/1',
        metavar='K/N',
        help='with --lesson-results-only, every N-th lesson from the K-th',
    )
    selection.add_argument(
        '--outside-assistant-project',
        type=Path,
        metavar='LBCO_AI',
        help='replay the App part of lesson 7.3 using the saved project from an outside assistant',
    )
    args = parser.parse_args(argv)
    if args.outside_assistant_project:
        if args.plans or args.checked_lessons:
            parser.error(
                '--outside-assistant-project cannot be combined with lessons or PLAN files'
            )
        project = args.outside_assistant_project.resolve()
        if project.name != 'lbco_ai' or not (project / 'project.edi').is_file():
            parser.error('--outside-assistant-project requires the saved lbco_ai project folder')
        return int(not replay_results(args.output, ['7.3'], outside_project=project))
    if args.lesson_results_only:
        if args.plans:
            parser.error('--lesson-results-only and PLAN files cannot be combined')
        return int(not replay_results(args.output, part=args.part))
    if args.part != '1/1':
        parser.error('--part goes with --lesson-results-only')
    if args.checked_lessons:
        if args.plans:
            parser.error('--checked-lessons and PLAN files cannot be combined')
        _, records = lesson_pages.load()
        invalid = set(args.checked_lessons) - records.keys()
        if invalid or len(args.checked_lessons) != len(set(args.checked_lessons)):
            parser.error(f'Expected unique lesson IDs, unknown IDs: {sorted(invalid)}')
        return int(not replay_results(args.output, args.checked_lessons))
    for plan in args.plans or PLANS:
        folder = args.output / plan.stem
        if not replay(plan, folder):
            return 1
        steps = lesson_timing.load_steps([folder / 'replay.json'], skip_setup=False)
        estimate = lesson_timing.estimate(steps, 0, 0.0)
        print(
            f'replay_plans: {plan.name}: {len(steps)} steps, actions '
            f'{estimate["action_minutes"]:.1f} min, reading {estimate["reading_minutes"]:.1f} min'
        )
    return 0 if args.plans or args.walkthroughs_only or replay_results(args.output) else 1


if __name__ == '__main__':
    sys.exit(main())
