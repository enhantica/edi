# SPDX-License-Identifier: BSD-3-Clause
"""Run the assistant on a person's own files, with no project open, and check its order of work.

The intake cases of the assistant matrix (edi ADR-0124 §5): the desktop app starts empty, the
files are attached to the request, and each question card gets the answer the person gave. Each
run is checked for:

* no failed or refused tool call and no error dialog;
* questions asked before anything is created;
* the structure, then the experiment, then its data;
* the background estimated before the fit, the standard fit's stages in order;
* the project saved last, and a closing message that reports the fit's reduced chi-square.

Usage, in the app environment after app-build:
    cmake --build build/app --target edi_app_assistant_matrix -j 4
    python tools/assistant_intake.py --approve --output intake-runs [--cases lbco-hrpt]
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import assistant_matrix as matrix

ROOT = matrix.ROOT
# Each case: the files the person attached, what they asked and how they answered the cards.
# Co2SiO4 as published: the D20 points from edi-data (--files-dir), the models from this checkout.
COSIO_300K = [
    'data/pd-neut-cwl_cosio-d20-d20.xye',
    'docs/user/cli/pd-neut-cwl_cosio-d20/project/structures/cosio.edi',
]
COSIO_2K = [
    'data/pd-neut-cwl_cosio-d20_2k-d20.xye',
    'data/collection/structures/cosio-magnetic.cif',
]
D20 = 'Powder;Neutron;Constant wavelength;text:1.87'
CASES = {
    'lbco-hrpt': {
        'files': ['app/tutorials/files/hrpt.xye', 'app/tutorials/files/lbco.cif'],
        'prompt': 'Refine structure',
        'answers': 'Powder;Neutron;Constant wavelength;text:1.49',
    },
    'cosio-d20': {'files': COSIO_300K, 'prompt': 'Refine structure', 'answers': D20},
    'cosio-d20-2k': {
        'files': COSIO_2K,
        'prompt': 'Refine magnetic structure',
        'answers': D20,
        'magnetic': True,
    },
    # The 300 K fit, then the 2 K magnetic structure in a new project the person asks for.
    'cosio-300k-then-2k': {
        'files': COSIO_300K,
        'prompt': 'Refine structure',
        'answers': D20,
        'steps': [
            {
                'attach': COSIO_2K,
                'prompt': 'Refine magnetic structure',
                'answers': 'new project;' + D20,
            }
        ],
        'magnetic': True,
        'new_project': True,
    },
    # Reset project keeps the conversation: the next message carries on from it.
    'reset-continue': {
        'files': ['app/tutorials/files/hrpt.xye', 'app/tutorials/files/lbco.cif'],
        'prompt': 'Refine structure',
        'answers': 'Powder;Neutron;Constant wavelength;text:1.49',
        'steps': [{'reset': True, 'prompt': 'continue'}],
    },
}
CREATES = [
    'create_project',
    'load_structure',
    'create_structure',
    'create_experiment',
    'load_data',
]
STAGE_ORDER = [
    'scale',
    'background',
    'calibration',
    'profile',
    'asymmetry',
    'asymmetry_release',
    'wavelength_ratio',
    'absorption',
    'extinction',
    'adp',
    'coordinates',
    'magnetic',
]


def files(names: list[str], extra: Path) -> list[Path]:
    found = []
    for name in names:
        path = ROOT / name
        found.append(path if path.is_file() else extra / name)
    missing = [str(path) for path in found if not path.is_file()]
    if missing:
        raise SystemExit(f'missing {", ".join(missing)} (pass --files-dir)')
    return found


def steps(case: str, extra: Path) -> list[dict]:
    """The later turns, with their files found."""
    later = []
    for step in CASES[case].get('steps', []):
        found = dict(step)
        found['attach'] = [str(path) for path in files(step.get('attach', []), extra)]
        later.append(found)
    return later


def run(
    app: Path,
    case: str,
    out: Path,
    attached: list[Path],
    later: list[dict],
    args: argparse.Namespace,
    *,
    show: bool,
) -> int:
    if out.exists():
        shutil.rmtree(out)
    settings = out / 'settings'
    (settings / 'EasyDiffraction/EasyDiffraction').mkdir(parents=True)
    hashes = {path.name: hashlib.sha256(path.read_bytes()).hexdigest() for path in attached}
    for turn, step in enumerate(later, start=1):
        for name in step['attach']:
            path = Path(name)
            hashes[f'turn-{turn}/{path.name}'] = hashlib.sha256(path.read_bytes()).hexdigest()
    (out / 'project-inputs.json').write_text(json.dumps(hashes), encoding='utf-8')
    env = dict(os.environ)
    if later:
        (out / 'steps.json').write_text(json.dumps(later), encoding='utf-8')
        env['EDI_MATRIX_STEPS'] = str(out / 'steps.json')
    env.update({
        'EDI_MATRIX_DIR': str(out),
        'EDI_MATRIX_PROJECT': 'intake-' + case,
        'EDI_MATRIX_ATTACH': ';'.join(str(path) for path in attached),
        'EDI_MATRIX_ANSWERS': CASES[case]['answers'],
        'EDI_MATRIX_PROMPT': CASES[case]['prompt'],
        'EDI_MATRIX_SHOW': '1' if show else '0',
        'EDI_MATRIX_MODEL': args.model,
        'EDI_MATRIX_EFFORT': args.effort,
        'EDI_MATRIX_APPROVE': '1',
        'EDI_MATRIX_LIMIT': str(args.limit),
        'XDG_CONFIG_HOME': str(settings),
        'XDG_DATA_HOME': str(settings),
    })
    script = (
        'source tools/ci/app-platform.sh && app_capture_platform assistant-matrix && exec "$@"'
    )
    with (out / 'app.log').open('w', encoding='utf-8') as log:
        try:
            done = subprocess.run(
                ['bash', '-c', script, 'assistant-intake', str(app)],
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


def first(tools: list[str], names: set[str]) -> int | None:
    return next((index for index, tool in enumerate(tools) if tool in names), None)


def answered_after(work: dict) -> int | None:
    """How many edi tool calls ran before the person's first answer.

    Read from the work report, the same rows tool_calls lists: a transcript steps row also counts
    web searches, which made a project created after the answer look created before it.
    """
    done, users = 0, 0
    for entry in work.get('history_evidence', []):
        row = entry.get('row', {})
        if (row.get('payload') or {}).get('type') == 'dynamicToolCall':
            done += 1
        elif row.get('kind') == 'user':
            users += 1
            if users == 2:
                return done
    return None


def order_problems(calls: list[dict], record: dict, work: dict) -> list[str]:
    """The order of the run's work, read from its tool calls and the conversation."""
    problems = []
    tools = [call['tool'] for call in calls]
    created = first(tools, set(CREATES))
    asked = answered_after(work)
    if not record.get('questions'):
        problems.append('no question asked')
    elif created is not None and (asked is None or asked > created):
        problems.append('something was created before the questions were answered')
    places = [
        first(tools, names)
        for names in ({'load_structure', 'create_structure'}, {'create_experiment'}, {'load_data'})
    ]
    if None in places:
        problems.append('missing structure, experiment or data step')
    elif places != sorted(places):
        problems.append('not structure, then experiment, then data')
    fit = first(tools, {'run_fit_sequence', 'run_fit'})
    # Loading the data estimates its starting background; an explicit estimate counts too.
    background = first(tools, {'estimate_background', 'load_data'})
    if fit is None:
        problems.append('no fit')
    elif background is None or background > fit:
        problems.append('the background was not estimated before the fit')
    for call in calls:
        if call['tool'] != 'run_fit_sequence':
            continue
        stages = [
            stage.get('name', '')
            for stage in (call['reply'].get('report') or {}).get('stages', [])
        ]
        ranks = [STAGE_ORDER.index(name) for name in stages if name in STAGE_ORDER]
        if ranks != sorted(ranks):
            problems.append('fit stages out of order: ' + ', '.join(stages))
    saves = [index for index, tool in enumerate(tools) if tool == 'save_project']
    edits = [index for index, tool in enumerate(tools) if tool not in matrix.FIT_SUPPORT_TOOLS]
    if not saves:
        problems.append('the project was not saved')
    elif edits and saves[-1] != edits[-1]:
        problems.append('the project was changed after its last save')
    return problems


def reason(reply: dict) -> object:
    return reply.get('message') or reply.get('error') or reply.get('status')


# FullProf's own 2 K moments, j0 form factor (knowledge/fitting/fullprof/pd-neut-cwl_cosio-d20_2k/
# cosio.sum), each component within 0.35 muB.
MOMENTS = {
    ('Co1', 'x'): 0.98,
    ('Co1', 'y'): 3.07,
    ('Co1', 'z'): -0.05,
    ('Co2', 'y'): 2.75,
}
MOMENT_BAR = 0.35
# The magnetic model (data/collection/structures/cosio-magnetic.cif) fits mode amplitudes instead:
# each mode's norm times its cell length is 0.5, so a moment is half its amplitude.
MODES = {'1': ('Co1', 'x'), '2': ('Co1', 'y'), '3': ('Co1', 'z'), '4': ('Co2', 'y')}


def moment_rows(values: dict) -> list[dict]:
    """Each fitted moment component beside FullProf's, when the report names it."""
    found = {}
    for path, value in values.items():
        hit = re.search(r'atom_site_moment\[(\w+)\]\.crystalaxis_([xyz])', str(path))
        if hit and matrix.finite(value):
            found[hit[1], hit[2]] = value
        mode = re.search(r'iso_magneticmode\[(\d)\]\.value', str(path))
        if mode and mode[1] in MODES and matrix.finite(value):
            found[MODES[mode[1]]] = round(0.5 * value, 4)
    return [
        {
            'moment': f'{site} M{axis}',
            'edi': found.get((site, axis)),
            'fullprof': reference,
            'deviation': (
                round(found[site, axis] - reference, 3) if (site, axis) in found else None
            ),
        }
        for (site, axis), reference in MOMENTS.items()
    ]


def moment_problems(rows: list[dict]) -> list[str]:
    if any(row['edi'] is None for row in rows):
        return ['the report gives no moment components: compare them with FullProf by hand']
    return [
        f'{row["moment"]} {row["edi"]:.3f} muB, FullProf {row["fullprof"]} (bar {MOMENT_BAR})'
        for row in rows
        if abs(row['deviation']) > MOMENT_BAR
    ]


def two_theta_range(path: Path) -> tuple[float, float] | None:
    """The first column's span in a two-theta data file."""
    xs = []
    for line in path.read_text(encoding='utf-8', errors='replace').splitlines():
        field = line.split()[:1]
        try:
            xs.append(float(field[0]))
        except (IndexError, ValueError):
            continue
    return (min(xs), max(xs)) if xs else None


def width_problems(values: dict, span: tuple[float, float] | None) -> list[str]:
    """A peak with no width: U tan^2 + V tan + W or X tan + Y / cos not positive in the span."""
    if span is None:
        return []
    profiles = {}
    for path, value in values.items():
        hit = re.fullmatch(r'(.*instrument_profile)\.broad_(gauss_[uvw]|lorentz_[xy])', str(path))
        if hit and matrix.finite(value):
            profiles.setdefault(hit[1], {})[hit[2]] = value
    problems = []
    for name, terms in profiles.items():
        for index in range(1001):
            two_theta = span[0] + (span[1] - span[0]) * index / 1000
            theta = math.radians(two_theta / 2)
            tan, cos = math.tan(theta), math.cos(theta)
            gauss = (
                terms.get('gauss_u', 0) * tan * tan
                + terms.get('gauss_v', 0) * tan
                + terms.get('gauss_w', 0)
            )
            lorentz = terms.get('lorentz_x', 0) * tan + terms.get('lorentz_y', 0) / cos
            if gauss <= 0 or lorentz < 0:
                problems.append(
                    f'{name}: negative peak width at 2theta {two_theta:.2f} '
                    f'(Gaussian H^2 {gauss:.4g}, Lorentzian H {lorentz:.4g})'
                )
                break
    return problems


def case_problems(case: str, calls: list[dict], record: dict, closing: list[dict]) -> list[str]:
    """What a case asks beyond the order: a moved magnetic stage, a new project, a kept thread."""
    problems = []
    spec = CASES[case]
    # Nobody here asks to hold or anchor anything, so the standard fit takes no givens.
    problems += [
        'run_fit_sequence given what nobody asked for: ' + json.dumps(call['arguments'])[:200]
        for call in calls
        if call['tool'] == 'run_fit_sequence' and call['arguments'].get('givens')
    ]
    if spec.get('magnetic'):
        moved, values = False, {}
        for call in calls:
            report = (
                (call['reply'].get('report') or {}) if call['tool'] == 'run_fit_sequence' else {}
            )
            if report:
                values = {p.get('path'): p.get('value') for p in report.get('parameters', [])}
            for stage in report.get('stages', []):
                if stage.get('name') == 'magnetic' and stage.get('accepted'):
                    moved = moved or any(
                        matrix.finite(values.get(path)) and values.get(path) != 0
                        for path in stage['accepted']
                    )
        if not moved:
            problems.append('no accepted magnetic stage with amplitudes moved off 0')
    if spec.get('new_project') and not any(
        'new project' in str(question.get('answer', '')).lower()
        for question in record.get('questions', [])
    ):
        problems.append('continue-or-new project was not asked')
    if any(step.get('reset') for step in spec.get('steps', [])):
        text = str(closing[-1].get('text', '')) if closing else ''
        lost = (
            r'no (?:open )?project|what would you like me to continue'
            r'|start(?:ing)? (?:over|from scratch)'
        )
        if re.search(lost, text, re.IGNORECASE):
            problems.append('after Reset project the thread was not continued: ' + text[:200])
    return problems


def check(
    case: str, out: Path, code: int, *, show: bool, span: tuple[float, float] | None
) -> dict:
    record = matrix.load(out / 'record.json', {'outcome': 'missing'})
    transcript = matrix.load(out / 'transcript.json', [])
    work = matrix.load(out / 'work-report.json', {})
    calls = matrix.tool_calls(work)
    problems = [
        f'{call["tool"]} {call["status"]}: {json.dumps(call["arguments"])[:200]} -> '
        f'{str(reason(call["reply"]))[:200]}'
        for call in calls
        if call['status'] != 'completed'
        or call['success'] is not True
        or call['reply'].get('status') in {'refused', 'error', 'failed'}
        or call['reply'].get('error')
    ]
    problems += [
        f'error dialog: {dialog.get("title")}: {dialog.get("message")}'
        for dialog in record.get('error_dialogs', [])
    ]
    # After Reset project the work report holds only the later turn, so its order is not read.
    if not any(step.get('reset') for step in CASES[case].get('steps', [])):
        problems += order_problems(calls, record, work)
    fits = [call for call in calls if call['tool'] == 'run_fit_sequence']
    report = (fits[-1]['reply'].get('report') or {}) if fits else {}
    closing = [
        row
        for row in transcript
        if row.get('kind') == 'assistant' and str(row.get('text', '')).strip()
    ]
    problems += case_problems(case, calls, record, closing)
    values = {row.get('path'): row.get('value') for row in report.get('parameters', [])}
    problems += width_problems(values, span)
    moments = moment_rows(values) if CASES[case].get('magnetic') else []
    if moments:
        problems += moment_problems(moments)
    if report and not matrix.reports_objective(
        str(closing[-1]['text']) if closing else '', report.get('reduced_chi_square')
    ):
        problems.append("the closing message does not report the fit's reduced chi-square")
    return {
        'case': case,
        'mode': 'on' if show else 'off',
        'outcome': record.get('outcome', 'missing'),
        'exit': code,
        'seconds': round(record.get('seconds', 0.0)),
        'sequence': report.get('status', '—'),
        'reduced_chi_square': report.get('reduced_chi_square'),
        'tools': [call['tool'] for call in calls],
        'questions': record.get('questions', []),
        'moments': moments,
        'problems': problems,
        'green': code == 0 and record.get('outcome') == 'ended' and not problems,
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument(
        '--app', type=Path, default=ROOT / 'build/app/app/edi_app_assistant_matrix'
    )
    parser.add_argument('--cases', default=','.join(CASES))
    parser.add_argument('--modes', default='on,off')
    parser.add_argument(
        '--files-dir', type=Path, default=ROOT.parent / 'edi-data', help='an edi-data checkout'
    )
    parser.add_argument('--model', default=matrix.RELEASE_MODEL)
    parser.add_argument('--effort', default=matrix.RELEASE_EFFORT)
    parser.add_argument('--limit', type=int, default=1800, help='seconds a run may take')
    parser.add_argument('--approve', action='store_true', help='send the files to ChatGPT')
    args = parser.parse_args()
    if not args.approve:
        raise SystemExit('Each run sends the files to ChatGPT: pass --approve to run.')
    cases = [name.strip() for name in args.cases.split(',') if name.strip()]
    unknown = sorted(set(cases) - set(CASES))
    if unknown:
        raise SystemExit('unknown cases: ' + ', '.join(unknown))
    modes = [mode.strip() for mode in args.modes.split(',') if mode.strip()]
    if not modes or set(modes) - {'on', 'off'}:
        raise SystemExit('--modes must be on, off or both')
    matrix.require_current_app(args.app)
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    rows = []
    for case in cases:
        try:
            attached = files(CASES[case]['files'], args.files_dir)
            later = steps(case, args.files_dir)
        except SystemExit as missing:
            print(f'{case}: not run, {missing}', flush=True)
            rows.append({'case': case, 'green': False, 'problems': [str(missing)]})
            continue
        for mode in modes:
            started = time.time()
            out = output / case / mode
            code = run(args.app.resolve(), case, out, attached, later, args, show=mode == 'on')
            data = [Path(name) for name in (later[-1]['attach'] if later else []) + attached]
            data = [path for path in data if path.suffix in {'.xye', '.xy', '.dat'}]
            span = two_theta_range(data[0]) if data else None
            row = check(case, out, code, show=mode == 'on', span=span)
            rows.append(row)
            print(
                f'{case} {mode}: {row["outcome"]} in {round(time.time() - started)} s, '
                f'{"green" if row["green"] else "red: " + "; ".join(row["problems"])}'
                + ''.join(
                    f'; {moment["moment"]} {moment["edi"]} vs {moment["fullprof"]}'
                    f' (deviation {moment["deviation"]})'
                    for moment in row['moments']
                ),
                flush=True,
            )
    (output / 'summary.json').write_text(json.dumps(rows, indent=1) + '\n', encoding='utf-8')
    return 0 if rows and all(row['green'] for row in rows) else 1


if __name__ == '__main__':
    sys.exit(main())
