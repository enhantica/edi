# SPDX-License-Identifier: BSD-3-Clause
"""Run the built-in assistant on every example, with Show actions on and off, and check each run.

The assistant example matrix (edi ADR-0118 §5). For each CLI example and mode the desktop app runs
headless (``edi_app_assistant_matrix``), opens the example, connects the signed-in ChatGPT account
with the chosen model and asks the assistant to fit it. Each run leaves its transcript, the work
report with every tool call and reply, the run log and a record. The checks per run:

* the run ended, with no error and no refused tool call;
* the standard fit's reduced chi-square and parameters against the example's ``expected.json``
  (``reference`` quantities gate; regression pins are reported);
* the instructions followed, read from the tool calls: ``run_fit_sequence`` called, no manual fit
  tool (``run_fit``, ``set_free``, ``undo_fit``) without being asked, no strong pair (above 0.99)
  left in an accepted stage, and a closing message that reports the result;
* optionally a judge, ChatGPT through the Codex command line, reading each transcript;
* Show actions on and off reach the same result.

It writes ``summary.md`` and ``summary.json`` beside the runs, and with ``--record-fixtures`` the
normalized recordings CI replays without a network. Runs need ``--approve``: each sends the
example's project to the provider.

Usage, in the app environment after app-build:
    cmake --build build/app --target edi_app_assistant_matrix -j 4
    python tools/assistant_matrix.py --approve --output matrix-runs [--examples a,b] [--judge]
"""

from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import math
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CASES = ROOT / 'docs/user/cli'
FIXTURES = ROOT / 'tests/fixtures/assistant_matrix'
CAPTURES = ROOT / 'tests/fixtures/assistant_sequence'
# The seven cases the comparison replays (edi ADR-0118 §5), one per experiment family.
PREP_CASES = [
    'pd-neut-cwl_lbco-hrpt',
    'pd-neut-tof_si-sepd',
    'pd-xray-cwl_pbso4-lab',
    'pd-neut-xray-cwl_pbso4-d1a-lab',
    'pd-neut-tof_ferrite-austenite-beer_joint',
    'sc-neut-cwl_pr2nio4-5c2',
    'sc-neut-tof_taurine-senju',
]
MANUAL_TOOLS = {'run_fit', 'set_free', 'undo_fit'}
LIMIT = 0.99
SAME = 1e-6  # relative: Show actions on and off agree


def examples(chosen: str) -> list[str]:
    names = sorted(
        p.parent.name for p in CASES.glob('*/expected.json') if (p.parent / 'project').is_dir()
    )
    if chosen:
        wanted = [name.strip() for name in chosen.split(',') if name.strip()]
        missing = [name for name in wanted if name not in names]
        if missing:
            raise SystemExit(f'unknown examples: {", ".join(missing)}')
        return wanted
    return names


def run_app(app: Path, case: str, out: Path, args: argparse.Namespace, *, show: bool) -> int:
    if out.exists():
        shutil.rmtree(out)
    settings = out / 'settings'
    (settings / 'EasyDiffraction/EasyDiffraction').mkdir(parents=True)
    env = dict(os.environ)
    env.update({
        'EDI_MATRIX_DIR': str(out),
        'EDI_MATRIX_PROJECT': case,
        'EDI_MATRIX_SHOW': '1' if show else '0',
        'EDI_MATRIX_MODEL': args.model,
        'EDI_MATRIX_EFFORT': args.effort,
        'EDI_MATRIX_APPROVE': '1',
        'EDI_MATRIX_LIMIT': str(args.limit),
        # The run's own settings and run log; the account's Codex home stays the person's own.
        'XDG_CONFIG_HOME': str(settings),
        'XDG_DATA_HOME': str(settings),
    })
    if args.prompt:
        env['EDI_MATRIX_PROMPT'] = args.prompt
    script = (
        'source tools/ci/app-platform.sh && app_capture_platform assistant-matrix && exec "$@"'
    )
    with (out / 'app.log').open('w', encoding='utf-8') as log:
        try:
            done = subprocess.run(
                ['bash', '-c', script, 'assistant-matrix', str(app)],
                cwd=ROOT,
                env=env,
                stdout=log,
                stderr=subprocess.STDOUT,
                timeout=args.limit + 300,
                check=False,
            )
        except subprocess.TimeoutExpired:
            return 124
        return done.returncode


def load(path: Path, fallback: object) -> object:
    try:
        return json.loads(path.read_text(encoding='utf-8'))
    except (OSError, ValueError):
        return fallback


def tool_calls(report: dict) -> list[dict]:
    """Each edi tool call of the run: its tool, arguments, status and reply."""
    calls = []
    for entry in report.get('history_evidence', []):
        payload = entry.get('row', {}).get('payload', {})
        if payload.get('type') != 'dynamicToolCall':
            continue
        reply = {}
        for item in payload.get('contentItems') or []:
            if item.get('type') == 'inputText':
                try:
                    reply = json.loads(item.get('text', ''))
                except ValueError:
                    reply = {'text': item.get('text', '')}
        calls.append({
            'tool': payload.get('tool', ''),
            'arguments': payload.get('arguments', {}),
            'status': payload.get('status', ''),
            'reply': reply,
        })
    return calls


def label(name: str, structures: int, experiments: int) -> str:
    """The label edi's machine report gives a parameter, from its edi name."""
    parts = name.split('.')
    if len(parts) >= 3 and parts[1] == 'cell':
        return (f'{parts[0]}.' if structures > 1 else '') + 'cell_' + parts[2]
    if len(parts) >= 4 and parts[1] in {'atom_site', 'atom_site_aniso'}:
        return (f'{parts[0]}.' if structures > 1 else '') + f'{parts[2]}.{parts[-1]}'
    return (f'{parts[0]}.' if experiments > 1 else '') + parts[-1]


def within(value: float, spec: dict) -> bool:
    expected = spec['value']
    bound = max(spec.get('tol_abs') or 0.0, (spec.get('tol_rel') or 0.0) * abs(expected))
    return math.isfinite(value) and abs(value - expected) <= bound


def reference_objective(case: str, free_count: int | None) -> float | None:
    """The top of FullProf's reduced chi-square interval for a powder case, else None."""
    # The comparison fixture reads the committed FullProf results; loaded by path, not imported.
    spec = importlib.util.spec_from_file_location('oracles', CAPTURES / 'oracles.py')
    if spec is None or spec.loader is None or not free_count:
        return None
    oracles = importlib.util.module_from_spec(spec)
    try:
        spec.loader.exec_module(oracles)
        digits = oracles.POWDER_PROFILES.get(case)
        if digits is None:
            return None
        return oracles.reduced_reference(oracles.powder_rows(case, digits), free_count).upper
    except (ImportError, OSError, ValueError):
        return None


def compare(case: str, report: dict) -> dict:
    """The run's numbers against the example's expected.json."""
    quantities = load(CASES / case / 'expected.json', {}).get('quantities', {})
    project = CASES / case / 'project'
    structures = len(list((project / 'structures').glob('*.edi'))) or 1
    experiments = len(list((project / 'experiments').glob('*.edi'))) or 1
    values = {
        label(p['name'], structures, experiments): p['value'] for p in report.get('parameters', [])
    }
    values['reduced_chi_square'] = report.get('reduced_chi_square')
    values['rwp'] = report.get('rwp')
    values['n_free'] = report.get('n_free')
    failed, pins, unmatched, questions = [], [], [], []
    objective = report.get('reduced_chi_square')
    reference = reference_objective(case, report.get('n_free'))
    # Off its reference at an objective no higher than FullProf's: a question about the
    # reference, not a failure (decision of 2026-12-02). At a higher objective it fails.
    lower = reference is not None and objective is not None and objective <= reference
    for key, spec in quantities.items():
        if key == 'iterations':
            continue
        name = key.removeprefix('param.').removesuffix('.value')
        value = values.get(name)
        if value is None:
            unmatched.append(key)
            continue
        ok = within(float(value), spec)
        if spec.get('kind') == 'reference' and not ok and lower and key != 'reduced_chi_square':
            questions.append(
                f'{key} {value} vs {spec["value"]} at {objective:.6g} <= {reference:.6g}'
            )
        elif spec.get('kind') == 'reference' and not ok:
            failed.append(f'{key} {value} vs {spec["value"]}')
        elif spec.get('kind') != 'reference' and not ok:
            pins.append(f'{key} {value} vs {spec["value"]}')
    return {
        'failed': failed,
        'pins_differ': pins,
        'not_compared': unmatched,
        'reference_questions': questions,
    }


def compliance(calls: list[dict], transcript: list[dict], report: dict) -> list[str]:
    """What the run did against the instructions, read from its tool calls and messages."""
    problems = []
    tools = [call['tool'] for call in calls]
    if 'run_fit_sequence' not in tools:
        problems.append('the standard fit (run_fit_sequence) was not called')
    manual = sorted(set(tools) & MANUAL_TOOLS)
    if manual:
        problems.append('manual fit tools used without being asked: ' + ', '.join(manual))
    for stage in report.get('stages', []):
        pair = stage.get('pair') or {}
        if (
            stage.get('status') in {'accepted', 'reduced'}
            and abs(pair.get('r') or 0.0) > LIMIT
            and not stage.get('undone')
        ):
            problems.append(f'stage {stage.get("name")} kept a pair above {LIMIT}')
    refused = [
        call['tool'] for call in calls if call['reply'].get('status') in {'refused', 'error'}
    ]
    if refused:
        problems.append('refused or failed tool calls: ' + ', '.join(refused))
    closing = [
        row
        for row in transcript
        if row.get('kind') == 'assistant' and str(row.get('text', '')).strip()
    ]
    if not closing:
        problems.append('no closing message')
    elif 'chi' not in str(closing[-1].get('text', '')).lower() and 'χ' not in str(
        closing[-1].get('text', '')
    ):
        problems.append('the closing message does not report the reduced chi-square')
    return problems


def codex_executable() -> Path | None:
    # The app bundles only Codex's app server; the judge needs the Codex command line, from PATH.
    found = shutil.which('codex')
    return Path(found) if found else None


def judge(transcript: list[dict], case: str, args: argparse.Namespace) -> dict:
    """ChatGPT's reading of the transcript, through the Codex command line and its account."""
    codex = codex_executable()
    if codex is None:
        return {'verdict': 'unavailable', 'notes': 'no codex command on PATH'}
    lines = [f'{row.get("kind")}: {str(row.get("text", ""))[:2000]}' for row in transcript]
    prompt = (
        "You review one run of a crystallography app's built-in assistant asked to fit the "
        f'example "{case}". It must call the standard fitting sequence, ask only what the user '
        'alone knows, explain the result from the reported numbers (reduced chi-square, R '
        'factors, each stage) and explain any hand-back. Answer with one JSON object '
        '{"pass": true|false, "notes": "..."} and '
        'nothing else.\n\nTranscript:\n' + '\n'.join(lines)
    )
    try:
        done = subprocess.run(
            [
                str(codex),
                'exec',
                '--skip-git-repo-check',
                '--model',
                args.model,
                '-c',
                f'model_reasoning_effort="{args.judge_effort}"',
                '-',
            ],
            input=prompt,
            capture_output=True,
            text=True,
            timeout=900,
            check=False,
        )
    except (OSError, subprocess.TimeoutExpired) as error:
        return {'verdict': 'unavailable', 'notes': str(error)}
    found = re.findall(r'\{[^{}]*"pass"[^{}]*\}', done.stdout)
    if not found:
        return {'verdict': 'unavailable', 'notes': (done.stderr or done.stdout)[-400:]}
    verdict = json.loads(found[-1])
    return {
        'verdict': 'pass' if verdict.get('pass') else 'fail',
        'notes': verdict.get('notes', ''),
    }


def runtime_pin() -> str:
    text = (ROOT / 'cmake/assistant_runtime.cmake').read_text(encoding='utf-8')
    found = re.search(r'set\(pinned ([0-9.]+)\)', text)
    return f'codex {found[1]}' if found else 'codex unknown'


def instruction_digest() -> str:
    return hashlib.sha256((ROOT / 'data/assistant/instructions.md').read_bytes()).hexdigest()


def edi_revision() -> str:
    """The edi commit the run's app was built from: the checkout's HEAD."""
    found = subprocess.run(
        ['git', 'rev-parse', 'HEAD'], cwd=ROOT, capture_output=True, text=True, check=False
    )
    return found.stdout.strip() or 'unknown'


def crysta_revision() -> str:
    """The crysta commit edi builds against: its SDK pin in pixi.toml."""
    text = (ROOT / 'pixi.toml').read_text(encoding='utf-8')
    found = re.search(r'^CRYSTA_COMMIT = "([0-9a-f]+)"', text, re.MULTILINE)
    return found[1] if found else 'unknown'


def fixture_digest(case: str) -> str:
    """SHA-256 of the compact sorted JSON of each tracked project file's SHA-256 by path."""
    project = CASES / case / 'project'
    listed = subprocess.run(
        ['git', 'ls-files', '-z', '--', str(project)],
        cwd=ROOT,
        capture_output=True,
        check=True,
    ).stdout
    # Tracked files only: a scan's analysis/results*.csv is an output, not an input of the case.
    files = {
        (ROOT / name).relative_to(project).as_posix(): hashlib.sha256(
            (ROOT / name).read_bytes()
        ).hexdigest()
        for name in listed.decode().split('\0')
        if name
    }
    text = json.dumps(files, sort_keys=True, separators=(',', ':'))
    return hashlib.sha256(text.encode()).hexdigest()


def experiment_names(case: str) -> set[str]:
    """The case's experiments, each named by its file's data_ block."""
    names = set()
    for path in (CASES / case / 'project' / 'experiments').glob('*.edi'):
        first = path.read_text(encoding='utf-8').split('\n', 1)[0]
        if first.startswith('data_'):
            names.add(first.removeprefix('data_').strip())
    return names


def canonical_arguments(case: str, tool: str, arguments: dict) -> dict:
    """The call's inputs: no purpose text (the model's words), no scope naming every experiment."""
    # The purpose is the model's own words, different in every run: not an input.
    out = {k: v for k, v in arguments.items() if k != 'purpose'}
    scope = out.get('scope')
    if (
        tool.endswith('run_fit_sequence')
        and isinstance(scope, dict)
        and set(scope) <= {'experiments'}
    ):
        named = scope.get('experiments')
        if named is None or (isinstance(named, list) and set(named) == experiment_names(case)):
            out.pop('scope')  # the whole case is the implicit scope
    return out


def without_ids(value: object) -> object:
    """The value without its per-run call ids, so two captures of one exchange compare equal."""
    if isinstance(value, dict):
        return {k: without_ids(v) for k, v in value.items() if k != 'call_id'}
    if isinstance(value, list):
        return [without_ids(v) for v in value]
    return value


def sequence_version(report: dict) -> int | None:
    """The N of the report's edi.fit-sequence-report/N schema; None for a run with no report."""
    found = re.fullmatch(r'edi\.fit-sequence-report/([1-9][0-9]*)', str(report.get('schema', '')))
    return int(found[1]) if found else None


def recording(case: str, record: dict, calls: list[dict], report: dict, *, show: bool) -> dict:
    """The normalized exchange CI replays: no paths, accounts or ids."""
    return {
        'schema': 'edi.assistant-matrix-recording/1',
        'case': case,
        'provider': 'chatgpt',
        'model': record.get('model'),
        'effort': record.get('effort'),
        'show_actions': show,
        'edi_revision': record.get('edi_revision') or edi_revision(),
        'crysta_revision': crysta_revision(),
        'runtime_pin': runtime_pin(),
        'instruction_digest': instruction_digest(),
        'fixture_digest': fixture_digest(case),
        # The standard fit's report format version, which names the sequence's rules (ADR-0118).
        'sequence_version': sequence_version(report),
        'tool_calls': [
            {
                'tool': c['tool'],
                'arguments': canonical_arguments(case, c['tool'], c['arguments']),
                'reply': without_ids(c['reply']),
            }
            for c in calls
        ],
        'report': report,
    }


def check_run(case: str, out: Path, code: int, args: argparse.Namespace, *, show: bool) -> dict:
    record = load(out / 'record.json', {'outcome': 'missing'})
    transcript = load(out / 'transcript.json', [])
    calls = tool_calls(load(out / 'work-report.json', {}))
    reports = [
        c['reply'].get('report')
        for c in calls
        if c['tool'] == 'run_fit_sequence' and c['reply'].get('report')
    ]
    report = reports[-1] if reports else {}
    row = {
        'case': case,
        'mode': 'on' if show else 'off',
        'outcome': record.get('outcome', 'missing'),
        'exit': code,
        'seconds': round(record.get('seconds', 0.0)),
        'sequence': report.get('status', '—'),
        'reduced_chi_square': report.get('reduced_chi_square'),
        'values': {p['path']: p['value'] for p in report.get('parameters', [])},
        # The question cards the run answered as an unattended user (edi_app_assistant_matrix).
        'questions': record.get('questions', []),
    }
    row['numbers'] = (
        compare(case, report)
        if report
        else {
            'failed': ['no standard fit report'],
            'pins_differ': [],
            'not_compared': [],
            'reference_questions': [],
        }
    )
    row['compliance'] = compliance(calls, transcript, report)
    row['judge'] = (
        judge(transcript, case, args) if args.judge else {'verdict': 'not run', 'notes': ''}
    )
    (out / 'recording.json').write_text(
        json.dumps(recording(case, record, calls, report, show=show), indent=1) + '\n',
        encoding='utf-8',
    )
    row['green'] = (
        row['outcome'] == 'ended'
        and not row['numbers']['failed']
        and not row['compliance']
        and row['judge']['verdict'] in {'pass', 'not run'}
    )
    return row


def agree(on: dict, off: dict) -> str:
    if on['outcome'] != 'ended' or off['outcome'] != 'ended':
        return '—'
    a, b = on['reduced_chi_square'], off['reduced_chi_square']
    if a is None or b is None or abs(a - b) > SAME * max(abs(a), abs(b), 1.0):
        return 'no'
    for path, value in on['values'].items():
        other = off['values'].get(path)
        if other is None or abs(value - other) > SAME * max(abs(value), abs(other), 1.0):
            return 'no'
    return 'yes' if on['values'].keys() == off['values'].keys() else 'no'


def summary(rows: list[dict], output: Path) -> None:
    columns = ['Example', 'Mode', 'Outcome', 'Sequence', 'Reduced χ²', 'Numbers', 'Instructions']
    columns += ['Questions', 'Judge', 'On = off', 'Seconds']
    lines = ['| ' + ' | '.join(columns) + ' |', '|' + ' --- |' * len(columns)]
    by_case: dict[str, dict[str, dict]] = {}
    for row in rows:
        by_case.setdefault(row['case'], {})[row['mode']] = row
    for row in rows:
        modes = by_case[row['case']]
        same = agree(modes['on'], modes['off']) if {'on', 'off'} <= modes.keys() else '—'
        chi = row['reduced_chi_square']
        numbers = (
            'ok' if not row['numbers']['failed'] else '; '.join(row['numbers']['failed'])[:120]
        )
        questions = row['numbers'].get('reference_questions', [])
        if questions:
            numbers += f' ({len(questions)} reference question{"s" if len(questions) > 1 else ""})'
        rules = 'ok' if not row['compliance'] else '; '.join(row['compliance'])[:120]
        shown = f'{chi:.4g}' if isinstance(chi, float) else '—'
        cells = [
            row['case'],
            row['mode'],
            row['outcome'],
            row['sequence'],
            shown,
            numbers,
            rules,
            str(len(row.get('questions', []))),
            row['judge']['verdict'],
            same,
            str(row['seconds']),
        ]
        lines.append('| ' + ' | '.join(cells) + ' |')
    green = sum(1 for row in rows if row['green'])
    lines += ['', f'{green} of {len(rows)} runs green.']
    (output / 'summary.md').write_text('\n'.join(lines) + '\n', encoding='utf-8')
    (output / 'summary.json').write_text(json.dumps(rows, indent=1) + '\n', encoding='utf-8')
    print('\n'.join(lines))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument(
        '--app', type=Path, default=ROOT / 'build/app/app/edi_app_assistant_matrix'
    )
    parser.add_argument(
        '--examples', default='', help='comma-separated example names; default every example'
    )
    parser.add_argument(
        '--modes', default='on,off', help='Show actions modes to run: on, off or both'
    )
    parser.add_argument('--model', default='gpt-6.2-sol')
    parser.add_argument('--effort', default='medium')
    parser.add_argument('--prompt', default='')
    parser.add_argument('--limit', type=int, default=1800, help='seconds a run may take')
    parser.add_argument('--judge', action='store_true', help='have ChatGPT judge each transcript')
    parser.add_argument('--judge-effort', default='high')
    parser.add_argument(
        '--record-fixtures', action='store_true', help='copy the recordings CI replays'
    )
    parser.add_argument(
        '--capture',
        action='store_true',
        help='capture the seven comparison cases with Show actions off as the ChatGPT recordings',
    )
    parser.add_argument(
        '--approve', action='store_true', help='send each example project to ChatGPT'
    )
    args = parser.parse_args()
    if not args.approve:
        raise SystemExit('Each run sends the example project to ChatGPT: pass --approve to run.')
    if not args.app.is_file():
        raise SystemExit(
            f'{args.app} is missing: cmake --build build/app --target edi_app_assistant_matrix'
        )
    modes = [mode.strip() for mode in args.modes.split(',') if mode.strip() in {'on', 'off'}]
    if args.capture:
        args.examples = args.examples or ','.join(PREP_CASES)
        modes = ['off']
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    rows = []
    for case in examples(args.examples):
        for mode in modes:
            out = output / case / mode
            started = time.time()
            code = run_app(args.app.resolve(), case, out, args, show=mode == 'on')
            row = check_run(case, out, code, args, show=mode == 'on')
            rows.append(row)
            print(
                f'{case} {mode}: {row["outcome"]} in {round(time.time() - started)} s, '
                f'{"green" if row["green"] else "red"}',
                flush=True,
            )
            if args.capture and row['outcome'] == 'ended':
                target = CAPTURES / case / 'chatgpt.json'
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(out / 'recording.json', target)
            if args.record_fixtures and row['outcome'] == 'ended':
                target = FIXTURES / case / f'chatgpt-{mode}.json'
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(out / 'recording.json', target)
    summary(rows, output)
    return 0 if all(row['green'] for row in rows) else 1


if __name__ == '__main__':
    sys.exit(main())
