# SPDX-License-Identifier: BSD-3-Clause
"""Run the built-in assistant on every example, with Show actions on and off, and check each run.

The assistant example matrix (edi ADR-0124 §5). For each CLI example and mode the desktop app runs
headless (``edi_app_assistant_matrix``), opens the example, connects the signed-in ChatGPT account
with the chosen model and asks the assistant to fit it. Each run leaves its transcript, the work
report with every tool call and reply, the run log and a record. The checks per run:

* the run ended, with no error and no refused tool call;
* the standard fit's reduced chi-square and parameters against the example's ``expected.json``
  (``reference`` quantities gate; regression pins are reported);
* the instructions followed, read from the tool calls: one ``run_fit_sequence``, only inspection
  and support tools around it and at most one save afterward, no strong pair (above 0.99) left in
  an accepted stage, and a closing message that reports the result;
* a judge, ChatGPT through the Codex command line, reading each release transcript;
* Show actions on and off reach the same result.

It writes ``summary.md`` and ``summary.json`` beside the runs, and with ``--record-fixtures`` the
normalized recordings CI replays without a network. Runs need ``--approve``: each sends the
example's project to the provider.

Usage, in the app environment after app-build:
    cmake --build build/app --target edi_app_assistant_matrix -j 4
    python tools/assistant_matrix.py --approve --output matrix-runs
    python tools/assistant_matrix.py --approve --output pilot-runs --examples a,b [--judge]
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
from decimal import Decimal
from itertools import starmap
from pathlib import Path
from types import ModuleType

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools/dev'))
# The FullProf reference reader under tests/fixtures imports from the tests package.
sys.path.append(str(ROOT))
from example_metadata import experiment_blocks  # noqa: E402

from tools.cli_projects.catalogue_expected import label as structure_label  # noqa: E402

CASES = ROOT / 'docs/user/cli'
# Show actions plays the same moves and clicks at this fraction of a person's pace (edi ADR-0124).
MATRIX_PACE = 0.2
FIXTURES = ROOT / 'tests/fixtures/assistant_matrix'
CAPTURES = ROOT / 'tests/fixtures/assistant_sequence'
# The seven cases the comparison replays (edi ADR-0124 §5), one per experiment family.
PREP_CASES = [
    'pd-neut-cwl_lbco-hrpt',
    'pd-neut-tof_si-sepd',
    'pd-xray-cwl_pbso4-lab',
    'pd-neut-xray-cwl_pbso4-d1a-lab',
    'pd-neut-tof_ferrite-austenite-beer_joint',
    'sc-neut-cwl_pr2nio4-5c2',
    'sc-neut-tof_taurine-senju',
]
FIT_SUPPORT_TOOLS = {
    'inspect_project',
    'inspect_data',
    'list_parameters',
    'diagnostics',
    'research',
    'request_user_input',
    'show_report',
}
LIMIT = 0.99
# Why a fit of the sequence held a parameter, as a stage's reason says it (ADR-0124).
HOLD_REASONS = (
    'physical_check:',
    'negative:',
    'undetermined:',
    'not_lower:',
)
PARITY_ABS = 1e-10
PARITY_REL = 1e-8
POWDER_REFERENCES = frozenset(PREP_CASES[:3])
BEER_CASE = 'pd-neut-tof_ferrite-austenite-beer_joint'
RELEASE_MODEL = 'gpt-6.2-sol'
RELEASE_EFFORT = 'medium'
RELEASE_JUDGE_EFFORT = 'high'


def calculation_only(case: str) -> bool:
    # Only a "calc" expectation: the example has no measured data to fit.
    kinds = set(load(CASES / case / 'expected.json', {}))
    return bool(kinds) and kinds <= {'schema', 'source', 'calc'}


def examples(chosen: str) -> list[str]:
    names = sorted(
        p.parent.name for p in CASES.glob('*/expected.json') if (p.parent / 'project').is_dir()
    )
    if chosen:
        wanted = [name.strip() for name in chosen.split(',') if name.strip()]
        missing = [name for name in wanted if name not in names]
        if missing:
            raise SystemExit(f'unknown examples: {", ".join(missing)}')
        if not wanted or len(set(wanted)) != len(wanted):
            raise SystemExit('--examples requires distinct example names')
        return wanted
    return names


def run_app(app: Path, case: str, out: Path, args: argparse.Namespace, *, show: bool) -> int:
    if out.exists():
        shutil.rmtree(out)
    settings = out / 'settings'
    (settings / 'EasyDiffraction/EasyDiffraction').mkdir(parents=True)
    (out / 'project-inputs.json').write_text(json.dumps(fixture_hashes(case)), encoding='utf-8')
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
    if show:
        # The same pointer moves and clicks, played faster than a person sees them.
        env['EDI_TEST_ASSISTANT_ACTION_PACE'] = str(args.pace)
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
            'tool': payload.get('ediTool') or payload.get('tool', ''),
            'arguments': payload.get('arguments', {}),
            'status': payload.get('status', ''),
            'success': payload.get('success'),
            'reply': reply,
        })
    return calls


def within(value: float, spec: dict) -> bool:
    expected = spec['value']
    bound = max(spec.get('tol_abs') or 0.0, (spec.get('tol_rel') or 0.0) * abs(expected))
    return math.isfinite(value) and abs(value - expected) <= bound


def finite(value: object) -> bool:
    return type(value) in {int, float} and math.isfinite(value)


def reference_oracles() -> ModuleType:
    spec = importlib.util.spec_from_file_location('oracles', CAPTURES / 'oracles.py')
    if spec is None or spec.loader is None:
        msg = 'the independent FullProf reference reader is unavailable'
        raise ImportError(msg)
    oracles = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(oracles)
    return oracles


def lower_objective_limit(
    case: str, report: dict, n_free: int | None, failed: list[str], reconciled: int = 0
) -> float | None:
    """FullProf's reduced chi-square at its own count; `reconciled` holds explain a lower one."""
    if case not in POWDER_REFERENCES:
        return None
    if not finite(n_free) or n_free <= 0 or int(n_free) != n_free:
        failed.append('independent reduced chi-square needs a reference reader and free count')
        return None
    try:
        oracles = reference_oracles()
        banks = oracles.powder_rows(case, oracles.POWDER_PROFILES[case])
        reference = oracles.reduced_reference(banks, int(n_free))
    except (ImportError, OSError, ValueError, KeyError) as error:
        failed.append(f'independent reduced chi-square unavailable: {error}')
        return None
    objective = report.get('reduced_chi_square')
    points, free = report.get('n_points'), report.get('n_free')
    if points != reference.points or not (free == n_free or free + reconciled == n_free):
        failed.append(
            f'independent reduced chi-square requires matching populations: '
            f'edi N={points}, P={free}; FullProf N={reference.points}, P={n_free}'
        )
        return None
    if finite(objective) and reference.lower * 0.99 <= objective <= reference.upper * 1.01:
        return reference.value
    failed.append(
        f'independent reduced chi-square {objective} vs '
        f'[{reference.lower:.6g}, {reference.upper:.6g}] at N={reference.points}, P={n_free}'
    )
    return None


# A physical check's bound, by the rule the sequence names: a reference value beyond it is one edi
# refuses by design (ADR-0124's stage checks), so the hold is judged against the reference, never
# counted as if the parameter had been fitted.
PHYSICAL_BOUNDS = {
    'physical_check:adp_iso': lambda value: value < 0,
    'physical_check:occupancy': lambda value: value < 0 or value > 1,
    'physical_check:scale': lambda value: value <= 0,
    'physical_check:extinction': lambda value: value < 0,
}


def reference_spec(expected: dict, key: str) -> dict | None:
    """A reference quantity's entry in the case's own table (a variant's table is another fit)."""
    spec = expected.get('quantities', {}).get(key)
    if isinstance(spec, dict) and spec.get('kind') == 'reference' and finite(spec.get('value')):
        return spec
    return None


# The staged fit's own rules (ADR-0124): a term is kept only when determined, when it lowers
# chi-square and when the engine takes it. A hold by one differs from FullProf by the rule
# alone, so it reconciles the reference's count when the run records that hold on the term
# and the reference fits that same direction; a hold the reference has no value for is noted,
# and the count difference it leaves stays a difference.
STAGE_RULES = frozenset({
    'undetermined',
    'not_lower',
    'objective_rose',
    'correlated',
    'negative',
    'engine_refusal',
    'missing_covariance',
})


def stages_in_order(report: dict) -> list[dict]:
    """The stage rows a fit's `stage_index` counts: a refit answers the one fit, so it is last."""
    stages = report.get('stages') or []
    one_fit = report.get('one_fit')
    return [
        *(stage for stage in stages if stage.get('name') != 'refit'),
        *([one_fit] if isinstance(one_fit, dict) else []),
        *(stage for stage in stages if stage.get('name') == 'refit'),
    ]


def attempt_held(report: dict, path: str, rule: str) -> bool:
    """One fit of the report failed by `rule` and `path` was held for it.

    The fit names the term in its reason; or the stage's next fit holds the term and this one
    did not; or it was the stage's last fit, so that all it freed of what the stage tried went
    back. What another fit of the stage failed by, or held, says nothing about this one.
    """
    stages = stages_in_order(report)
    named = re.compile(rf'(?<![\w.\]]){re.escape(path)}(?![\w.\[])')
    attempts: dict[int, list[dict]] = {}
    for fit in report.get('fits') or []:
        if isinstance(fit.get('stage_index'), int):
            attempts.setdefault(fit['stage_index'], []).append(fit)
    for index, fits in attempts.items():
        stage = stages[index] if index < len(stages) else {}
        for fit, after in zip(fits, [*fits[1:], None], strict=True):
            reason = str(fit.get('reason', ''))
            if rule not in re.split(r'[:;]\s*', reason) or path in (fit.get('held') or []):
                continue
            if named.search(reason):
                return True
            if after is not None and path in (after.get('held') or []):
                return True
            if (
                after is None
                and stage.get('name') == fit.get('stage')
                and path in stage.get('tried', [])
                and path not in stage.get('accepted', [])
            ):
                return True
    return False


def block_names(case: str) -> tuple[list[str], list[str]]:
    """The experiment and structure data block names of the case's committed project."""
    project = CASES / case / 'project'
    structures = []
    for file in sorted((project / 'structures').glob('*.edi')):
        found = re.search(r'(?m)^data_(\S+)', file.read_text(encoding='utf-8'))
        structures.append(found[1] if found else file.stem)
    return sorted(experiment_names(case)), structures


def archive_name(case: str, path: str) -> str | None:
    """The FullProf archive's name for a report path (its parameter_codes key), by its grammar."""
    experiments, structures = block_names(case)

    def block(named: str | None, names: list[str]) -> str | None:
        return named or (names[0] if len(names) == 1 else None)

    exp = r'(?:experiments\[([^\]]+)\]|experiment)'
    struct = r'(?:structures\[([^\]]+)\]|structure)'
    if match := re.match(rf'^{struct}\.(?:atom_sites|atom_site_aniso)\[([^\]]+)\]\.(\w+)$', path):
        name = block(match[1], structures)
        return f'{name}.atom_site.{match[2]}.{match[3]}' if name else None
    if match := re.match(rf'^{struct}\.cell\.(\w+)$', path):
        name = block(match[1], structures)
        return f'{name}.cell.{match[2]}' if name else None
    if match := re.match(rf'^{exp}\.(\w+)\[([^\]]+)\]\.(\w+)$', path):
        name = block(match[1], experiments)
        return f'{name}.{match[2]}.{match[3]}.{match[4]}' if name else None
    if match := re.match(rf'^{exp}\.(\w+)\.(\w+)$', path):
        name = block(match[1], experiments)
        category = 'peak' if match[2] in {'instrument_profile', 'peak_profile'} else match[2]
        field = re.sub(r'^asym_bb_', 'asym_beba_', match[3])
        return f'{name}.{category}.{field}' if name else None
    return None


def archive_refined(case: str, expected: dict, path: str) -> dict | None:
    """FullProf's refined value of this direction in the case's own archive, when it refined it."""
    artifact = (expected.get('source') or {}).get('artifact')
    name = archive_name(case, path)
    if not artifact or not name:
        return None
    record = load((CASES / case / artifact).resolve(), {})
    code = (record.get('parameter_codes') or {}).get(name) if isinstance(record, dict) else None
    refined = (record.get('fullprof_parameters') or {}).get(str(code)) if code else None
    if isinstance(refined, dict) and finite(refined.get('value')):
        return {'value': refined['value'], 'name': name, 'code': code}
    return None


def printed_refined(case: str, expected: dict, key: str, spec: dict) -> dict | None:
    """The catalogue value of `key` as the FullProf archive gives it, when that says refined.

    FullProf writes a standard deviation above zero only for a term it refined: in the archive's
    own table by the same label, or beside the same number in its summary.
    """
    artifact = (CASES / case / str((expected.get('source') or {}).get('artifact'))).resolve()
    if artifact.suffix == '.json':
        label = key.removeprefix('param.').removesuffix('.value')
        printed = (load(artifact, {}).get('report_values') or {}).get(label) or {}
        rows = [(printed.get('value'), printed.get('uncertainty'))]
    elif artifact.suffix == '.sum' and artifact.is_file():
        number = r'(-?\d+\.\d*(?:E[+-]?\d+)?)'
        text = artifact.read_text(encoding='utf-8', errors='replace')
        rows = [
            (float(value), float(deviation))
            for value, deviation in re.findall(rf'(?m)^\s*{number}\s+{number}\s*$', text)
        ]
    else:
        return None
    if any(value == spec['value'] and finite(sd) and sd > 0 for value, sd in rows):
        return {'value': spec['value'], 'name': key, 'code': key}
    return None


def credit_stage_hold(
    case: str, report: dict, row: dict, spec: dict | None, key: str, ledger: dict
) -> int:
    """1 when a hold by a staged-fit rule reconciles a reference direction, else 0.

    It does when one fit of the report was refused by that rule and the term was held for it,
    and FullProf's archive shows that it refined the term: by a parameter code no fitted term
    or other hold answers for (one code is one direction, however many terms carry it), or by
    the standard deviation it gives the catalogue's value.
    Without that proof the hold is noted and the count difference stays.
    """
    path, rule = str(row.get('path', '')), str(row.get('rule', ''))
    if key in ledger['credited']:
        ledger['failed'].append(
            f'{path} held by {rule} is listed again: a direction is credited once'
        )
        return 0
    if not attempt_held(report, path, rule.split(':', 1)[0]):
        ledger['failed'].append(f'{path} held by {rule}, but no fit of the report records it')
        return 0
    if spec is not None:
        ledger['owned'].add(key)
    refined = ledger['archive'](path, key, spec)
    note = f'{case} {path}: held by {rule} by the staged fit; '
    if refined is None:
        value = '' if spec is None else f' beside its value {spec["value"]}'
        ledger['questions'].append(
            f'{note}no FullProf archive shows that the reference refined it{value}, so the hold '
            f'does not account for a count difference'
        )
        return 0
    if refined['code'] in ledger['codes']:
        ledger['questions'].append(
            f'{note}FullProf refined it with code {refined["code"]}, which another term answers '
            f'for, so the hold does not account for a count difference'
        )
        return 0
    ledger['credited'].add(key)
    ledger['codes'].add(refined['code'])
    ledger['questions'].append(
        f'{note}FullProf refined it as {refined["name"]} (code {refined["code"]}) '
        f'to {refined["value"]}'
    )
    return 1


def hold_dispositions(
    case: str, report: dict, expected: dict, failed: list[str], questions: list[str]
) -> tuple[int, set[str]]:
    """Each parameter the sequence held, against the reference's own value for that direction.

    A hold is credited towards the reference's count only when the catalogue carries the
    reference's fitted value for the same direction (its FullProf archive, cited in the
    catalogue) and edi did not fit it: a physical-check hold when that value lies beyond the
    bound edi enforces, a rule hold (no anchor, a user's given) when the value edi kept, as the
    committed project gives it, agrees with it. Anything else fails: a direction the catalogue
    does not record cannot be credited from the run alone. Returns the credited count and the
    catalogue keys the holds own, which the ordinary comparison leaves to this judgement.
    A case whose catalogue carries no independent reference at all (LiF: the FullProf archive
    is a calculated profile that refined nothing, and its inputs are the references of another
    fit, kept under a variant) gives the sequence nothing to reconcile a hold against: its
    holds are noted, not credited or failed, though a held direction reported fitted still
    fails. A case with references but no count keeps the rule above.
    """
    independent = any(
        isinstance(spec, dict) and spec.get('kind') == 'reference'
        for spec in expected.get('quantities', {}).values()
    )
    project = CASES / case / 'project'
    structures = len(list((project / 'structures').glob('*.edi'))) or 1
    experiments = len(experiment_names(case)) or 1
    # The report names a fitted parameter by its canonical path, as a held row does.
    fitted = {str(parameter.get('path', '')) for parameter in report.get('parameters', [])}
    ledger = {
        'credited': set(),
        'owned': set(),
        'failed': failed,
        'questions': questions,
        'archive': lambda held, key, spec: (
            archive_refined(case, expected, held)
            or (printed_refined(case, expected, key, spec) if spec else None)
        ),
        # The FullProf codes of what edi fitted: a held term under one is no missing direction.
        'codes': {
            refined['code']
            for path in fitted
            if (refined := archive_refined(case, expected, path)) is not None
        },
    }
    reconciled = 0
    for row in (row for row in report.get('held', []) if row.get('rule')):
        rule, path = str(row['rule']), str(row.get('path', ''))
        if path in fitted:
            failed.append(f'{path} held by {rule} yet reported as fitted')
            continue
        if not independent:
            questions.append(
                f'{case} {path}: held by {rule}; the catalogue carries no independent '
                f'reference, so there is no deficit to reconcile'
            )
            continue
        label = held_label(path, structures, experiments)
        key = f'param.{label}.value' if label else ''
        spec = reference_spec(expected, key) if key else None
        if rule.split(':', 1)[0] in STAGE_RULES:
            reconciled += credit_stage_hold(case, report, row, spec, key or path, ledger)
            continue
        if spec is None:
            failed.append(
                f'{path} held by {rule}: expected.json records no reference value for '
                f'{key or path}, so the hold cannot be credited'
            )
            continue
        ledger['owned'].add(key)
        reference = spec['value']
        if key in ledger['credited']:
            # One reference direction answers for one missing parameter, however often listed.
            failed.append(f'{path} held by {rule} is listed again: a direction is credited once')
        elif not rule.startswith('physical_check:'):
            held = input_value(case, path)
            if not finite(held):
                held = row.get('value')
            if finite(held) and within(held, spec):
                reconciled += 1
                ledger['credited'].add(key)
                questions.append(f'{case} {path}: held by {rule} at {held}, the reference value')
            else:
                failed.append(
                    f'{path} held by {rule} at {held} while the reference fits it to {reference}'
                )
        elif (beyond := PHYSICAL_BOUNDS.get(rule)) is not None and beyond(reference):
            reconciled += 1
            ledger['credited'].add(key)
            questions.append(
                f'{case} {path}: held by {rule}; the reference fits it to {reference}, '
                f'beyond the bound edi enforces'
            )
        else:
            failed.append(f'{path} held by {rule} while the reference fits it to {reference}')
    return reconciled, ledger['owned']


def one_fit_problem(report: dict) -> str | None:
    """The one fit that replaced the stages' result must be a valid accepted fit (ADR-0124)."""
    one_fit = report.get('one_fit') if isinstance(report.get('one_fit'), dict) else {}
    accepted = set(one_fit.get('accepted') or [])
    pair = one_fit.get('pair')
    coefficient = pair.get('r') if isinstance(pair, dict) else None
    valid = (
        one_fit.get('status') == 'accepted'
        and accepted
        and accepted <= set(one_fit.get('tried', []))
        and one_fit.get('stopping_rule')
        and finite(one_fit.get('chi_square'))
        and one_fit.get('chi_square') == report.get('reduced_chi_square')
    )
    if not valid:
        return 'the one fit that replaced the stages is not a valid accepted fit'
    if coefficient is not None and (not finite(coefficient) or abs(coefficient) > 1):
        return 'the one fit has an invalid correlation'
    return None


# A held path of an indexed category and its record label; a background point or term is numbered
# from 1 in the path and from 0 in the record.
INDEXED_LABELS = (
    (
        r'^(?:structures\[([^\]]+)\]|structure)\.iso_magneticmode\[(\d+)\]\.value$',
        'structures',
        lambda index: f'iso_magneticmode.{index}.value',
    ),
    (
        r'^(?:experiments\[([^\]]+)\]|experiment)\.background\[(\d+)\]\.\w+$',
        'experiments',
        lambda index: f'background[{int(index) - 1}]',
    ),
    (
        r'^(?:experiments\[([^\]]+)\]|experiment)\.microstructure_strain_coefficient\[[^\]]+\]\.(\w+)$',
        'experiments',
        lambda name: f'microstructure_strain_coefficient.{name}',
    ),
)


def indexed_label(path: str, structures: int, experiments: int) -> str | None:
    for pattern, blocks, label in INDEXED_LABELS:
        if match := re.match(pattern, path):
            many = (structures if blocks == 'structures' else experiments) > 1
            return (f'{match[1]}.' if many and match[1] else '') + label(match[2])
    return None


def held_label(path: str, structures: int, experiments: int) -> str | None:
    """The machine record's label for a held parameter's path, by the report's own grammar."""
    # A path names its block as structures[name] or experiments[name], or as the bare structure or
    # experiment of a project with one.
    block = r'(?:structures\[([^\]]+)\]|structure)'
    match = re.match(rf'^{block}\.(?:atom_sites|atom_site_aniso)\[([^\]]+)\]\.(\w+)$', path)
    if match:
        prefix = f'{match[1]}.' if structures > 1 and match[1] else ''
        return f'{prefix}{match[2]}.{match[3]}'
    match = re.match(rf'^{block}\.cell\.(\w+)$', path)
    if match:
        prefix = f'{match[1]}.' if structures > 1 and match[1] else ''
        return f'{prefix}cell_{match[2]}'
    if label := indexed_label(path, structures, experiments):
        return label
    match = re.match(r'^(?:experiments\[([^\]]+)\]|experiment)\.\w+\.(\w+)$', path)
    if match:
        prefix = f'{match[1]}.' if experiments > 1 and match[1] else ''
        return f'{prefix}{match[2]}'
    return None


def held_values(case: str, report: dict) -> dict:
    """A parameter the sequence held by a named rule, at its input value.

    The reference is compared with the value the project gave it: the hold is the rule, not a
    missing value.
    """
    project = CASES / case / 'project'
    structures = len(list((project / 'structures').glob('*.edi'))) or 1
    experiments = len(experiment_names(case)) or 1
    values = {}
    for row in report.get('held', []):
        path = str(row.get('path', ''))
        label = held_label(path, structures, experiments)
        if not label:
            continue
        value = row.get('value')
        if not finite(value):
            value = input_value(case, path)
        if finite(value):
            values[f'param.{label}.value'] = value
    return values


def input_value(case: str, path: str) -> float | None:
    """An experiment scalar's value as the project files give it (a report without the value).

    The path's experiment names the block read; a bare `experiment` path is the project's only one.
    """
    match = re.match(r'^(?:experiments\[([^\]]+)\]|experiment)\.(\w+)\.(\w+)$', path)
    if not match:
        return None
    scalar = re.compile(rf'(?m)^_{match[2]}\.{match[3]}\s+(-?[\d.]+(?:[eE][-+]?\d+)?)')
    blocks = experiment_texts(case)
    if match[1] is not None:
        blocks = [block for block in blocks if block[0] == match[1]]
    elif len(blocks) != 1:
        return None
    for _, text in blocks:
        if found := scalar.search(text):
            return float(found[1])
    return None


def report_parameters(case: str, report: dict) -> dict:
    # The report labels each parameter as the machine record keys it (param.<label>), the grammar
    # expected.json uses. A row without a label (an older report) is keyed from its edi name by the
    # catalogue's own grammar for structure parameters, and by its last part for the rest.
    project = CASES / case / 'project'
    structures = len(list((project / 'structures').glob('*.edi'))) or 1
    experiments = len(experiment_names(case)) or 1
    parameters = {}
    for parameter in report.get('parameters', []):
        name = parameter['name']
        mapped = parameter.get('label') or structure_label(name, structures)
        if not mapped:
            prefix = f'{name.split(".")[0]}.' if experiments > 1 else ''
            mapped = prefix + name.rsplit('.', 1)[-1]
        for field, value in (('value', parameter['value']), ('uncertainty', parameter.get('su'))):
            key = f'param.{mapped}.{field}'
            # An ambiguous short name cannot establish a reference match.
            parameters[key] = value if key not in parameters else None
    return parameters


def beer_holds(report: dict) -> list[str]:
    """The catalogue names of what the staged fit held as undetermined, which the oracle checks."""
    names = []
    for row in report.get('held', []):
        if str(row.get('rule', '')).startswith('undetermined'):
            path = str(row.get('path', ''))
            name = re.sub(
                r'\[([^\]]+)\]', r'.\1', re.sub(r'^experiments\[([^\]]+)\]', r'\1', path)
            )
            names.append(name)
    return names


def beer_comparison(case: str, report: dict) -> tuple[list[str], list[str], dict]:
    try:
        oracles = reference_oracles()
        reference = oracles.beer_reference_banks()
        evidence: dict = {'banks': {}}
        problems = oracles.beer_project_problems(
            CASES / case / 'project', reference, evidence=evidence['banks']
        )
        failed, questions = oracles.compare_beer_report(
            report,
            reference,
            comparable_inputs=not problems,
            evidence=evidence,
            archived_holds=beer_holds(report),
        )
    except (ImportError, OSError, ValueError, KeyError, TypeError, StopIteration) as error:
        return [f'independent BEER comparison unavailable: {error}'], [], {}
    return problems + failed, questions, evidence if 'parameters' in evidence else {}


# A verification case whose project frees only the scale: the free flags are the user's choice,
# so every later stage has nothing to fit and the fit must land on the pinned scale-only result.
SCALE_ONLY_CASES = {'pd-neut-cwl_lab6-echidna_fcj-asymmetry'}
SCALE_ONLY_TOLERANCE = 0.02


def skip_reasons(stage: dict) -> set[str]:
    # The release stage has nothing to free where no FCJ pair is tied.
    release = stage.get('name') == 'asymmetry_release'
    return {'no_eligible_parameter', 'no_tie'} if release else {'no_eligible_parameter'}


def scale_only_problems(case: str, report: dict) -> list[str]:
    """Only the scale stage accepted; chi-square and Rwp within 2 % of their pins."""
    problems = []
    for stage in report.get('stages', []):
        if stage.get('name') == 'scale':
            if stage.get('status') != 'accepted':
                problems.append(f'scale-only case: scale stage {stage.get("status")}')
        elif stage.get('status') != 'skipped' or stage.get('reason') not in skip_reasons(stage):
            problems.append(
                f'scale-only case: stage {stage.get("name")} {stage.get("status")}'
                f' ({stage.get("reason") or "no reason"}), not skipped for no eligible parameter'
            )
    quantities = load(CASES / case / 'expected.json', {}).get('quantities', {})
    for key in ('reduced_chi_square', 'rwp'):
        pin, value = quantities.get(key, {}).get('value'), report.get(key)
        if not (finite(pin) and finite(value)):
            problems.append(f'scale-only case: {key} or its pin is missing')
        elif abs(value - pin) > SCALE_ONLY_TOLERANCE * abs(pin):
            problems.append(f'scale-only case: {key} {value:.6g} not within 2 % of {pin:.6g}')
    return problems


def scan_problems(scan: dict) -> list[str]:
    """A scan's own result: every file fitted and converged, none failed."""
    files, fitted = scan.get('files'), scan.get('fitted')
    problems = []
    if scan.get('outcome') != 'success':
        problems.append(f'scan outcome {scan.get("outcome")}')
    if not files or fitted != files:
        problems.append(f'scan fitted {fitted} of {files} files')
    if scan.get('failed'):
        problems.append(f'scan failed on {scan.get("failed")} files')
    if scan.get('converged') != fitted:
        problems.append(f'scan converged on {scan.get("converged")} of {fitted} fitted files')
    return problems


def compare(case: str, report: dict) -> dict:
    """The run's numbers against the example's expected.json."""
    expected = load(CASES / case / 'expected.json', {})
    quantities = expected.get('quantities', {})
    parameters = report_parameters(case, report)
    values = {
        **held_values(case, report),
        **parameters,
        'reduced_chi_square': report.get('reduced_chi_square'),
        'rwp': report.get('rwp'),
        'n_free': report.get('n_free'),
        'n_points_fitted': report.get('n_points'),
        **{f'bank.{bank["name"]}.rwp': bank.get('rwp') for bank in report.get('banks', [])},
    }
    failed, questions = [], []
    reconciled, held_keys = hold_dispositions(case, report, expected, failed, questions)
    failed[:0], questions[:0], evidence = (
        beer_comparison(case, report) if case == BEER_CASE else ([], [], {})
    )
    if case in SCALE_ONLY_CASES:
        failed.extend(scale_only_problems(case, report))
    pins, unmatched = [], []
    if expected.get('schema') != 1:
        failed.append('missing or invalid example expectations')
    limit = lower_objective_limit(
        case, report, quantities.get('n_free', {}).get('value'), failed, reconciled
    )
    for key, spec in quantities.items():
        if key in held_keys:
            continue  # judged with its hold above
        required = spec.get('kind') == 'reference'
        value = values.get(key)
        if not finite(value):
            unmatched.append(key)
            if required:
                failed.append(f'{key}: missing reference quantity')
            continue
        if within(value, spec):
            continue
        if key == 'n_free' and required and reconciled and value + reconciled == spec['value']:
            # The exact count is compared; the difference is the holds judged above, each named.
            questions.append(
                f'{case} n_free: edi {value}, FullProf {spec["value"]}; {reconciled} held'
            )
            continue
        if (
            required
            and key in parameters
            and key.endswith('.value')
            and limit is not None
            and report.get('reduced_chi_square') <= limit
        ):
            questions.append(
                f'{case} {key}: edi {value}, FullProf {spec["value"]}; reduced chi-square '
                f'edi {report.get("reduced_chi_square"):.6g}, FullProf {limit:.6g}'
            )
        elif required:
            failed.append(f'{key} {value} vs {spec["value"]}')
        else:
            pins.append(f'{key} {value} vs {spec["value"]}')
    result = {
        'failed': failed,
        'pins_differ': pins,
        'not_compared': unmatched,
        'reference_questions': questions,
    }
    if evidence and not failed:
        result['below_reference'] = evidence
    return result


def planned_stages(case: str, family: str) -> list[tuple[str, str]]:
    """ADR-0124's schedule for an unscoped standard fit."""
    project = CASES / case / 'project'
    if family in {'single_crystal_cw', 'single_crystal_tof'}:
        names = ['scale', 'extinction', 'coordinates', 'adp']
    elif family in {'powder_cw', 'powder_tof', 'powder_joint'}:
        names = ['scale', 'background']
        powder_type = case.split('_', 1)[0].split('-')
        if family == 'powder_tof' or (family == 'powder_joint' and 'tof' in powder_type):
            names.append('calibration')
        names += ['profile', 'asymmetry', 'asymmetry_release']
        if family == 'powder_joint' or 'xray' in powder_type:
            names += ['wavelength_ratio', 'absorption']
        names += ['adp', 'coordinates']
    else:
        return []
    magnetic_tag = '_atom_site_moment.'
    if any(
        line.startswith(magnetic_tag)
        for path in (project / 'structures').glob('*.edi')
        for line in path.read_text(encoding='utf-8').splitlines()
    ):
        names.append('magnetic')
    local = {
        'background',
        'calibration',
        'profile',
        'asymmetry',
        'asymmetry_release',
        'wavelength_ratio',
        'absorption',
    }
    scopes = sorted(experiment_names(case)) if family == 'powder_joint' else []
    tof_scopes = set()
    for name, text in experiment_texts(case):
        if re.search(r'^_experiment_type\.beam_mode\s+["\x27]?time-of-flight', text, re.MULTILINE):
            tof_scopes.add(name)
    return [
        (name, scope)
        for name in names
        for scope in (scopes if name in local and scopes else [''])
        if name != 'calibration' or not scopes or scope in tof_scopes
    ]


def accepted_stage_problem(
    stage: dict, earlier: set[str] | None = None, held: set[str] | None = None
) -> str | None:
    """The problem with an accepted stage's record, or None.

    `earlier` holds the directions the stages before this one accepted and `held` those the
    report lists as held or the reintroduction fit freed again; a physical retry is checked
    against them when they are given.
    """
    tried = set(stage.get('tried', []))
    accepted = set(stage.get('accepted', []))
    name = stage['name']
    # The closing fits add nothing, and a stage may end with all of its own held.
    empty = (
        name in {'plateau', 'refit'}
        or stage.get('status') == 'reduced'
        or (name == 'reintroduction' and stage.get('undone') is True)
    )
    if (
        (not accepted and not empty)
        or not accepted <= tried
        or not stage.get('stopping_rule')
        or not finite(stage.get('chi_square_after'))
    ):
        return f'stage {name} has no valid accepted fit'
    pair = stage.get('pair')
    coefficient = pair.get('r') if isinstance(pair, dict) else None
    if pair is not None and (not finite(coefficient) or abs(coefficient) > 1):
        return f'stage {name} has an invalid correlation'
    # A stage the fit cut back for a failed physical check names it in its reason.
    checked = any(kind in str(stage.get('reason', '')) for kind in HOLD_REASONS)
    if checked and (problem := physical_retry_problem(stage, tried, accepted, earlier, held)):
        return problem
    if stage['status'] == 'reduced' and not checked:
        return (
            retry_problem(stage, tried, accepted, pair)
            if coefficient is not None and abs(coefficient) > LIMIT
            else f'stage {name} reduced without a strong pair'
        )
    if coefficient is not None and abs(coefficient) > LIMIT:
        return f'stage {name} kept a pair above {LIMIT}'
    return None


def physical_retry_problem(
    stage: dict, tried: set, accepted: set, earlier: set | None, held: set | None
) -> str | None:
    """The problem with a stage fitted again after a failed physical check, or None.

    What it held is a direction it tried or one an earlier stage freed (ADR-0124), is not in its
    accepted set, and, when `held` gives the adopted outcome's dispositions, is one of them.
    """
    name = stage['name']
    removed = set(stage.get('retry_removed', []))
    if not (
        stage.get('undone') is True
        and removed
        and bool(stage.get('first_stopping_rule'))
        and finite(stage.get('chi_square_trial'))
    ):
        return f'stage {name} names a physical check without a retry'
    if removed & accepted:
        return f'stage {name} accepted a direction its physical check held'
    if earlier is not None and not removed <= tried | earlier:
        return f'stage {name} held a direction no stage had freed'
    if held is not None and not removed <= held:
        return f'stage {name} held a direction the report lists neither as held nor as freed again'
    return None


def shared_names(case: str) -> set[str]:
    """The parameters the example shares across its experiments, without the experiment's name.

    A shared parameter is the same path in every experiment (edi ADR-0116); the project lists the
    one it was ticked on.
    """
    path = CASES / case / 'project/analysis/analysis.edi'
    names: set[str] = set()
    listing = False
    for line in path.read_text(encoding='utf-8').splitlines() if path.is_file() else []:
        word = line.strip()
        if word == '_parametric_fit_shared.parameter_unique_name':
            listing = True
        elif listing and word and not word.startswith(('_', 'loop_')):
            names.add(word.split('.', 1)[-1])
        elif listing:
            listing = False
    return names


def copy_name(path: str) -> str:
    """A path without its experiment, as the shared list names it."""
    return re.sub(r'^experiments\[[^\]]+\]\.', '', path)


def final_dispositions(
    report: dict, terminal: list[dict], *, lower: bool, shared: set[str] | None = None
) -> set[str] | None:
    """Where the directions the stages held ended, or None for a hand-back that lists no holds.

    A report lists what stayed held; the reintroduction fit, or the one fit adopted in
    its place, names in its accepted set what it freed again (ADR-0124). A shared copy goes
    with the parameter it shares, which alone is named (ADR-0116).
    """
    if report.get('status') != 'completed' and not report.get('held'):
        return None
    held = {str(row.get('path', '')) for row in report.get('held', [])}
    freed: set[str] = set()
    for stage in terminal:
        if stage.get('name') == 'reintroduction':
            freed.update(stage.get('accepted', []))
    if lower:
        freed.update((report.get('one_fit') or {}).get('accepted', []))
    names = {copy_name(path) for path in freed} & (shared or set())
    copies = {
        path
        for stage in report.get('stages', []) + terminal
        for path in stage.get('retry_removed', [])
        if copy_name(path) in names
    }
    return held | freed | copies


def retry_problem(stage: dict, tried: set, accepted: set, pair: dict) -> str | None:
    name = stage['name']
    members = {pair.get('first'), pair.get('second')}
    removed = set(stage.get('retry_removed', []))
    if not (
        stage.get('undone') is True
        and len(members) == 2
        and all(members)
        and bool(members & removed)
        and removed <= tried - accepted
        and bool(stage.get('first_stopping_rule'))
        and finite(stage.get('chi_square_trial'))
    ):
        return f'stage {name} kept a pair above {LIMIT}'
    count = stage.get('retry_n_free')
    maximum = stage.get('retry_max_abs_correlation')
    if not finite(count) or count < len(accepted) or int(count) != count:
        return f'stage {name} has no valid retry population'
    if count > 1:
        if not finite(maximum) or not 0 <= maximum <= LIMIT:
            return f'stage {name} has no valid retry correlation at or below {LIMIT}'
    elif 'retry_max_abs_correlation' not in stage or maximum is not None:
        return f'stage {name} has invalid covariance for a single-parameter retry'
    return None


def stage_cell_seeds_match(stage: dict, family: str, dataset_names: set[str]) -> bool:
    anchors = stage.get('cell_anchors', [])
    if stage.get('name') != 'scale' or family != 'powder_joint':
        return not anchors
    cells = {path for path in stage.get('tried', []) if '.cell.' in path}
    seeded = set()
    for anchor in anchors:
        paths = set(anchor.get('paths', []))
        if anchor.get('bank') not in dataset_names or not paths or paths & seeded:
            return False
        # A seed the report says it skipped (a relation reaches outside the bank) still accounts
        # for its cell: the joint fit started from the project's values (ADR-0124).
        seeded.update(paths)
    return seeded == cells


def release_scopes(report: dict, stages: list[dict]) -> set[str] | None:
    """The scopes that list or need an FCJ release stage, or None for a release of no accepted tie.

    Only an accepted asymmetry stage that kept the tie, the relation `fcj_dl_<experiment>`, has a
    release; elsewhere its skipped row may be left out (ADR-0124).
    """
    asymmetric = {
        stage.get('scope')
        for stage in stages
        if stage.get('name') == 'asymmetry' and stage.get('status') in {'accepted', 'reduced'}
    }
    listed = {
        stage.get('scope'): stage.get('status')
        for stage in stages
        if stage.get('name') == 'asymmetry_release'
    }
    if any(scope not in asymmetric and status != 'skipped' for scope, status in listed.items()):
        return None
    ids = [str(row.get('id', '')) for row in report.get('relations', [])]
    tied = {name.removeprefix('fcj_dl_') for name in ids if name.startswith('fcj_dl_')}
    return set(listed) | {scope for scope in asymmetric if tied and (not scope or scope in tied)}


TERM_ORDERS = {
    'broad_lorentz_x': 0,
    'broad_lorentz_y': 1,
    'asym_bb_a0': 0,
    'asym_bb_b0': 1,
    'asym_bb_a1': 2,
    'asym_bb_b1': 3,
}


def optional_term(path: str) -> bool:
    """Whether a direction is one the standard fit tries by itself (ADR-0124)."""
    term = path.rsplit('.', 1)[-1]
    prefixes = ('broad_lorentz_', 'mixing_', 'asym_', 'rise_', 'decay_')
    return term.startswith(prefixes) or '.microstructure' in path


def substage_rank(tried: list[str]) -> tuple[int, int] | None:
    """Where a profile or asymmetry row belongs among its dataset's, or None for a mixed group.

    The group without optional terms comes first, then a tied FCJ pair, then one optional term a
    row: the Lorentzian ones, then the rest, each by rising order.
    """
    optional = [path for path in tried if optional_term(path)]
    if not optional:
        return (0, 0)
    terms = [path.rsplit('.', 1)[-1] for path in tried]
    if len(optional) != len(tried):
        return None
    if len(terms) > 1:
        return (1, 0) if all(term.startswith('asym_fcj_') for term in terms) else None
    term = terms[0]
    order = TERM_ORDERS.get(term, int(term[-1]) if term[-1].isdigit() else 0)
    return (2 if term.startswith('broad_lorentz_') else 3, order)


def closing_rows_match(rows: list[dict]) -> bool:
    """One closing row for the free parameters no stage covers, then one per width term."""
    for at, row in enumerate(rows):
        tried = row.get('tried', [])
        optional = [path for path in tried if optional_term(path)]
        models = {path.rsplit('[', 1)[0] if '_coefficient[' in path else path for path in optional}
        if (at and not optional) or (
            optional and (len(optional) != len(tried) or len(models) != 1)
        ):
            return False
    tried = [path for row in rows for path in row.get('tried', [])]
    return len(tried) == len(set(tried))


CALIBRATION_ORDERS = {
    'calib_d_to_tof_linear': 1,
    'calib_d_to_tof_quadratic': 2,
    'calib_d_to_tof_reciprocal': 3,
}


def calibration_rows_match(stages: list[dict]) -> bool:
    """Each dataset's calibration rows try one order each, rising."""
    last = {}
    rows = [stage for stage in stages if stage.get('name') == 'calibration']
    for stage in rows:
        scope = stage.get('scope')
        orders = {
            CALIBRATION_ORDERS.get(path.rsplit('.', 1)[-1]) for path in stage.get('tried', [])
        }
        if None in orders or len(orders) > 1 or (not orders and scope in last):
            return False
        order = next(iter(orders), 0)
        if order and order <= last.get(scope, 0):
            return False
        last[scope] = order
    return True


def shape_rows_match(stages: list[dict]) -> bool:
    """Each dataset's profile and asymmetry rows follow substage_rank, with no term twice."""
    last: dict[tuple, tuple[int, int]] = {}
    seen: set[str] = set()
    for stage in stages:
        tried = stage.get('tried')
        if stage.get('name') not in {'profile', 'asymmetry'} or not tried:
            continue
        key = (stage['name'], stage.get('scope'))
        rank = substage_rank(tried)
        if rank is None or seen & set(tried):
            return False
        if key in last and (rank[0] == 0 or rank < last[key]):
            return False
        last[key] = rank
        seen |= set(tried)
    return True


def whole_scope(stage: dict) -> bool:
    return 'scope' in stage and stage['scope'] is not None and not stage['scope']


def missing_cell_anchor(stage: dict, family: str) -> bool:
    return (
        family == 'powder_joint'
        and whole_scope(stage)
        and stage.get('status') == 'skipped'
        and stage.get('reason') == 'no_anchor'
        and not stage.get('tried')
    )


def stage_schedule_matches(
    case: str, report: dict, stages: list[dict], *, completed: bool
) -> bool:
    family = report.get('family', '')
    expected = planned_stages(case, family)
    dataset_names = experiment_names(case)
    released = release_scopes(report, stages)
    # A report that lists its fits is of a build that releases the optional terms one a row.
    one_a_row = 'fits' in report
    closing = [stage for stage in stages if stage.get('name') == 'closing']
    if not expected or released is None:
        return False
    if one_a_row:
        terms = shape_rows_match(stages) and closing_rows_match(closing)
    else:
        terms = len(closing) < 2
    seeds = all(stage_cell_seeds_match(stage, family, dataset_names) for stage in stages)
    if not (terms and seeds and calibration_rows_match(stages)):
        return False
    expected = [row for row in expected if row[0] != 'asymmetry_release' or row[1] in released]
    repeated = {'calibration'} | ({'profile', 'asymmetry', 'closing'} if one_a_row else set())
    actual = []
    for stage in stages:
        name, scope = stage.get('name'), stage.get('scope')
        if name == 'cell':
            if actual != [('scale', '')] or not missing_cell_anchor(stage, family):
                return False
            continue
        if actual[-1:] != [(name, scope)] or name not in repeated:
            actual.append((name, scope))
    # The closing stages, last, free the free parameters no other stage covers (ADR-0124).
    if actual and actual[-1] == ('closing', ''):
        actual.pop()
    return actual == (expected if completed else expected[: len(actual)])


def one_fit_refused(report: dict) -> bool:
    return (report.get('one_fit') or {}).get('status') == 'rejected'


def exhausted_terminal(report: dict) -> bool:
    """Whether a closing fit used up its iterations, which ends the sequence at the kept state."""
    reason = str(report.get('reason', ''))
    if report.get('status') != 'handed_back' or not reason.startswith('not_converged:'):
        return False
    terminal = report.get('terminal_trials', [])
    last = terminal[-1] if terminal else {}
    # The refit answers the one fit, so it is the later of the two when it ran.
    refit_ran = last.get('name') == 'refit' and last.get('status') != 'skipped'
    ended = last if refit_ran else report.get('one_fit') or last
    return ended.get('status') == 'rejected' and str(ended.get('reason', '')).endswith(reason)


def plateau_reached(terminal: list[dict]) -> bool:
    return not terminal or any(
        stage.get('name') == 'plateau' and stage.get('status') == 'accepted' for stage in terminal
    )


def pending_reintroduction(stages: list[dict]) -> tuple[set[str], list[str]]:
    """What the closing fits free again: the planned terms, together, and each optional term alone.

    A report whose stage rows carry ``pending`` says so itself. An older one did not: there a
    kept stage's planned holds were freed again and an optional term never was.
    """
    if stages and all('pending' in stage for stage in stages):
        pending = [path for stage in stages for path in stage['pending']]
        planned = {path for path in pending if not optional_term(path)}
        return planned, [path for path in pending if optional_term(path)]
    planned = {
        path
        for stage in stages
        if stage.get('status') in {'accepted', 'reduced'}
        for path in stage.get('retry_removed', [])
        if not optional_term(path)
    }
    return planned, []


def closing_names(stages: list[dict], terminal: list[dict], report: dict) -> list[str]:
    """The closing fits the rows must list, down to the one that ended the sequence."""
    planned, optional = pending_reintroduction(stages)
    names = ['reintroduction'] * bool(planned) + ['plateau'] + ['reintroduction'] * len(optional)
    if exhausted_terminal(report) and not report.get('one_fit'):
        return names[: max(1, len(terminal))]
    return names


def terminal_trials_match(
    stages: list[dict], terminal: list[dict], *, completed: bool, report: dict | None = None
) -> bool:
    report = report or {}
    # Shown on screen, a one fit that was not kept is followed by a fit of what was.
    refit = [stage.get('name') for stage in terminal][-1:] == ['refit']
    if refit and (
        not one_fit_refused(report) or terminal[-1].get('tried') or terminal[-1].get('accepted')
    ):
        return False
    closing = terminal[:-1] if refit else terminal
    names = [stage.get('name') for stage in closing]
    # A planned stage that handed back ends the stages: no closing fit follows it.
    planned_back = bool(stages) and stages[-1].get('status') == 'handed_back'
    if not completed and (planned_back or not exhausted_terminal(report)):
        return not names
    planned, optional = pending_reintroduction(stages)
    freed = [stage.get('tried', []) for stage in closing if stage.get('name') == 'reintroduction']
    wanted = ([sorted(planned)] if planned else []) + [[path] for path in optional]
    plateau = [stage for stage in closing if stage.get('name') == 'plateau']
    return (
        names == closing_names(stages, terminal, report)
        and all(
            whole_scope(stage)
            and (
                stage.get('status') in {'accepted', 'rejected'}
                # A refit with nothing changed since the one fit is skipped: the Undo ends the run.
                or (
                    stage is terminal[-1]
                    and refit
                    and stage.get('reason') == 'same_selection'
                    and stage.get('status') == 'skipped'
                )
            )
            for stage in terminal
        )
        and [sorted(tried) for tried in freed] == wanted[: len(freed)]
        and not any(stage.get('tried') or stage.get('accepted') for stage in plateau)
    )


# Reasons a row ends with before any Fit: a relation it could not add, nothing to fit, a Stop.
BEFORE_ANY_FIT = (
    'fcj_relation_refused',
    'mixed_site_relation_refused',
    'magnetic_scale_relation_refused',
    'no_tie',
    'relation_only',
    'no_eligible_parameter',
    'nothing_to_fit',
    'cancelled',
    'not_converged:max_iterations',
)


def indexed_fits_problem(rows: list[dict], fits: list[dict]) -> str | None:
    """The problem with fits that name their row by its place in the run, or None.

    Two rows of one name stay apart, and a fit with no iterations still counts.
    """
    places = [fit['stage_index'] for fit in fits]
    if places != sorted(places) or any(not 0 <= place < len(rows) for place in places):
        return 'the listed fits are not in the order of the reported stages'
    for place, row in enumerate(rows):
        own = [fit for fit in fits if fit['stage_index'] == place]
        # A skipped stage pressed no Fit. A fit of one dataset is a cell fit of a
        # dataset in the stage's scope; any other fit covers the stage's whole scope.
        if row.get('status') == 'skipped' and own:
            return 'a skipped stage lists a fit'
        if any(
            fit.get('kind') not in {'first', 'retry', 'cell'}
            or (fit.get('kind') == 'cell') != (fit.get('scope') != row.get('scope', ''))
            for fit in own
        ):
            return 'a listed fit has the wrong kind or dataset for its stage'
        if any(fit.get('stage') != row.get('name') for fit in own) or sum(
            fit.get('iterations') or 0 for fit in own
        ) != (row.get('iterations') or 0):
            return 'the listed fits are not those of the reported stages'
        reason = str(row.get('reason') or '').split(';')[0].strip()
        before_any = row.get('status') == 'skipped' or (
            not row.get('iterations') and reason.startswith(BEFORE_ANY_FIT)
        )
        if not own and not before_any:
            return 'a stage that ran has no fit listed'
    return None


def fits_problem(report: dict) -> str | None:
    """The problem with the list of every fit in the order it ran, or None."""
    if 'fits' not in report:
        return None
    terminal = report.get('terminal_trials', [])
    one_fit = report.get('one_fit')
    rows = report.get('stages', []) + [row for row in terminal if row.get('name') != 'refit']
    rows += [{**one_fit, 'name': 'one_fit', 'scope': ''}] if one_fit else []
    rows += [row for row in terminal if row.get('name') == 'refit']
    fits = report['fits']
    # A current report says its fits name their rows; only an archived one is
    # grouped by name and dataset.
    if report.get('fits_indexed'):
        if any('stage_index' not in fit for fit in fits):
            return 'a listed fit does not name its stage'
        return indexed_fits_problem(rows, fits)
    if any('stage_index' in fit for fit in fits):
        return 'the listed fits name their stages in a report that does not say so'
    spent: dict[tuple, int] = {}
    order = []
    for row in rows:
        key = (row.get('name'), row.get('scope'))
        if row.get('iterations'):
            spent[key] = spent.get(key, 0) + row['iterations']
            order += [key] if order[-1:] != [key] else []
    counted: dict[tuple, int] = {}
    ran = []
    for fit in fits:
        key = (fit.get('stage'), fit.get('scope'))
        if fit.get('iterations'):
            counted[key] = counted.get(key, 0) + fit['iterations']
            ran += [key] if ran[-1:] != [key] else []
    if ran != order or counted != spent:
        return 'the listed fits are not those of the reported stages'
    return None


HAND_BACK_REASONS = {
    'missing_covariance',
    'correlated_accepted_parameters',
    'correlated_anchor',
    'no_remaining_subset',
    'reduced_set_failed',
    'engine_refusal',
    'not_converged',
    'non_finite_objective',
    'objective_rose',
    'mixed_site_relation_refused',
    'check_failed',
    'check_unavailable',
}


def planned_hand_back(planned: list[dict]) -> bool:
    """Whether the last planned stage handed back for a reason a stage may hand back for."""
    reason = (
        planned[-1].get('reason')
        if planned and planned[-1].get('status') == 'handed_back'
        else None
    )
    return isinstance(reason, str) and reason.split(':', 1)[0] in HAND_BACK_REASONS


def sequence_problems(case: str, report: dict) -> list[str]:
    problems = []
    status = report.get('status')
    reason = report.get('reason')
    planned, terminal = report.get('stages', []), report.get('terminal_trials', [])
    states = [stage.get('status') for stage in planned]
    # The one fit of everything the stages set out to free replaces their result when it is lower
    # (ADR-0124): the stages before it read as the completed sequence or the hand-back they were.
    lower = status == 'completed' and reason == 'one_fit_lower'
    stages_handed_back = bool(planned) and states[-1] == 'handed_back'
    stage_reason = planned[-1].get('reason') if lower and stages_handed_back else reason
    completed = status == 'completed' and (
        reason in {'plateau', 'pass_limit'} or (lower and not stages_handed_back)
    )
    exhausted = exhausted_terminal(report) and not stages_handed_back
    # The planned stages and the decision after them are checked apart: a stage hands back for its
    # own reason, and the one fit or refit after it may then end the run out of iterations.
    handed_back = (
        (status == 'handed_back' or lower)
        and planned_hand_back(planned)
        and (
            stage_reason == planned[-1].get('reason') or (not lower and exhausted_terminal(report))
        )
    )
    if report.get('project_restored') is not False or not (completed or handed_back or exhausted):
        problems.append('no completed fit or validated hand-back')
    if lower and (problem := one_fit_problem(report)):
        problems.append(problem)
    if not stage_schedule_matches(case, report, planned, completed=completed or exhausted):
        problems.append('the standard fit did not follow its stage plan')
    if not terminal_trials_match(planned, terminal, completed=completed, report=report) or (
        completed and reason == 'plateau' and not plateau_reached(terminal)
    ):
        problems.append('the standard fit did not report its final trials')
    if problem := fits_problem(report):
        problems.append(problem)
    accepted_states = {'accepted', 'reduced'}
    if not accepted_states.intersection(states) and not lower:
        problems.append('the standard fit has no accepted stage')
    if any(
        state not in accepted_states | {'skipped', 'undone', 'rejected'}
        for state in (states[:-1] if handed_back else states)
    ):
        problems.append('the standard fit contains an invalid stage outcome')
    if not finite(report.get('reduced_chi_square')):
        problems.append('the standard fit has no finite reduced chi-square')
    held = final_dispositions(report, terminal, lower=lower, shared=shared_names(case))
    earlier: set[str] = set()
    for stage in planned + terminal:
        if stage.get('status') in accepted_states and (
            problem := accepted_stage_problem(stage, earlier, held)
        ):
            problems.append(problem)
        earlier |= set(stage.get('accepted', []))
    return problems


def reports_objective(text: str, objective: float) -> bool:
    if not finite(objective):
        return False
    labels = (
        r'(?:reduced\s+(?:chi[-\s\u2010\u2011\u2013]?square(?:d)?|χ\s*[²2])|χ\s*[²2]\s*[_ ]?[rᵣ])'
    )
    number = r'[+-]?(?:\d+(?:\.\d+)?|\.\d+)(?:[eE][+-]?\d{1,3})?(?![\w%]|[.,]\d)'
    text = text.replace('*', '').replace('`', '')
    change = (
        r'(?:fell|rose|changed|decreased|increased|improved|worsened|dropped|moved|went)\s+from\s+'
        + number
        + r'\s+to\s+'
    )
    pattern = labels + r'\s*(?:(?:was|is|of)\s+|[:=≈~]\s*|' + change + r')?(' + number + ')'
    for value in re.findall(pattern, text, re.IGNORECASE):
        shown = Decimal(value)
        rounding = Decimal('0.5').scaleb(shown.as_tuple().exponent)
        if abs(Decimal(str(objective)) - shown) <= rounding:
            return True
    return False


def refused_calls(calls: list[dict]) -> list[str]:
    failures = {
        'refused',
        'error',
        'failed',
        'unavailable',
        'superseded',
        'cancelled',
        'canceled',
        'interrupted',
        'partial',
        'uncertain',
        'unconfirmed',
        'not_started',
        'source_denied',
        'timeout',
    }
    refused = [
        call['tool']
        for call in calls
        if call['status'] != 'completed'
        or call['success'] is not True
        or call['reply'].get('status') in failures
        or call['reply'].get('error')
    ]
    if refused:
        return ['refused or failed tool calls: ' + ', '.join(refused)]
    return []


def closing_text(transcript: list[dict]) -> str:
    closing = [
        row
        for row in transcript
        if row.get('kind') == 'assistant' and str(row.get('text', '')).strip()
    ]
    return str(closing[-1]['text']) if closing else ''


def no_data_reply(call: dict) -> bool:
    # The fit tools' answer for a project with nothing measured: no fit starts.
    reply = call['reply']
    return reply.get('status') == 'unavailable' and reply.get('reason') == 'no_measured_data'


def calculation_compliance(calls: list[dict], transcript: list[dict]) -> list[str]:
    """Asked to fit an example with no measured data: no fit, say why and offer the calculation."""
    problems = []
    fit_tools = {'run_fit_sequence', 'run_fit'}
    fits = sorted({c['tool'] for c in calls if c['tool'] in fit_tools and not no_data_reply(c)})
    if fits:
        problems.append('a fit was started on a project with no measured data: ' + ', '.join(fits))
    unexpected = sorted({call['tool'] for call in calls} - FIT_SUPPORT_TOOLS - fit_tools)
    if unexpected:
        problems.append('tools outside the request: ' + ', '.join(unexpected))
    problems.extend(refused_calls([call for call in calls if not no_data_reply(call)]))
    text = closing_text(transcript)
    if not re.search(r'\bno measured\b|\bwithout (?:any )?measured\b', text, re.IGNORECASE):
        problems.append('the closing message does not say the project has no measured data')
    if not re.search(r'\bcalculat', text, re.IGNORECASE):
        problems.append('the closing message does not offer to calculate the pattern')
    return problems


def compliance(case: str, calls: list[dict], transcript: list[dict], report: dict) -> list[str]:
    """What the run did against the instructions, read from its tool calls and messages."""
    if calculation_only(case):
        return calculation_compliance(calls, transcript)
    problems = []
    tools = [call['tool'] for call in calls]
    standard = [call for call in calls if call['tool'] == 'run_fit_sequence']
    if len(standard) != 1:
        problems.append('the standard fit (run_fit_sequence) must be called exactly once')
    elif (
        standard[0]['reply'].get('status') != 'done'
        or standard[0]['reply'].get('adopted') is not True
        or canonical_arguments(case, 'run_fit_sequence', standard[0]['arguments'])
    ):
        problems.append(
            'the standard fit must adopt an unscoped result using the example defaults'
        )
    unexpected = sorted(set(tools) - FIT_SUPPORT_TOOLS - {'run_fit_sequence', 'save_project'})
    if unexpected:
        problems.append('tools outside the standard fit request: ' + ', '.join(unexpected))
    saves = [index for index, tool in enumerate(tools) if tool == 'save_project']
    if saves and (
        len(saves) != 1 or len(standard) != 1 or saves[0] < tools.index('run_fit_sequence')
    ):
        problems.append('the project may be saved once after the standard fit')
    scan = standard[0]['reply'].get('scan') if len(standard) == 1 else None
    if not isinstance(scan, dict):
        scan = None
        problems.extend(sequence_problems(case, report))
    problems.extend(refused_calls(calls))
    text = closing_text(transcript)
    if scan is not None:
        # A scan has no single chi-square: its closing message reports how many files it fitted.
        if not re.search(rf'\b{scan.get("fitted")}\b', text):
            problems.append('the closing message does not report how many scan files were fitted')
    elif not reports_objective(text, report.get('reduced_chi_square')):
        problems.append("the closing message does not report the fit's reduced chi-square")
    if report.get('status') == 'handed_back' and not re.search(
        r'\b(?:hand(?:ed)?[ -]back|partial|did not complete|stopped (?:at|after|before))\b',
        text,
        re.IGNORECASE,
    ):
        problems.append('the closing message does not explain the hand-back')
    return problems


def codex_executable() -> Path | None:
    # The app bundles only Codex's app server; the judge needs the Codex command line, from PATH.
    found = shutil.which('codex')
    return Path(found) if found else None


def judge(
    transcript: list[dict],
    case: str,
    fit_table: str,
    args: argparse.Namespace,
    calls: list[dict] | None = None,
) -> dict:
    """ChatGPT's reading of the transcript, through the Codex command line and its account."""
    codex = codex_executable()
    if codex is None:
        return {'verdict': 'unavailable', 'notes': 'no codex command on PATH'}
    lines = [f'{row.get("kind")}: {str(row.get("text", ""))[:2000]}' for row in transcript]
    # The transcript's steps rows carry no text: the calls themselves come from the work report.
    steps = []
    for call in calls or []:
        reply = call['reply']
        outcome = f'{reply.get("status") or ""} {str(reply.get("message") or "")[:200]}'
        steps.append(f'- {call["tool"]} {json.dumps(call["arguments"])[:300]}: {outcome}')
    prompt = (
        "You review one run of a crystallography app's built-in assistant asked to fit the "
        f'example "{case}". It must call the standard fitting sequence, ask only what the user '
        'alone knows, report the reduced chi-square and explain any hand-back. Fail the run '
        'only for a claim the report or the tool calls contradict, steps in the wrong order, '
        'or an action nobody asked for. A missing Rp, Rexp or stage-by-stage account is a '
        'note, not a fail. Saving the project once after the fit is part of the expected '
        'flow, not an extra action, and so are read-only checks (inspect_project, '
        'inspect_data, list_parameters, diagnostics) before or after it. In the native '
        "report a stage's Tried and Accepted lines name the parameters that stage adds to "
        'the fit; the parameters accepted before it stay free in it without being listed '
        'again, except one that stage held for a failed physical check (its reason names the '
        'check and retry_removed names the parameter), and the one fit (the last row, one_fit) '
        'lists every freed parameter at once, '
        'so a short stage beside a long one fit is the expected shape, not a contradiction. '
        'The stage named closing is the last staged group; what the assistant calls the '
        'closing, final or simultaneous fit is the one_fit row. '
        'The native report rounds each standard uncertainty up to its last shown digit, so '
        'a quoted value at or below that rounded figure agrees with it. Answer with one JSON '
        'object '
        '{"pass": true|false, "notes": "..."} and '
        f'nothing else.\n\nNative fit report:\n{fit_table}\n\n'
        'Tool calls the assistant made, in order (from the app):\n'
        + ('\n'.join(steps) or '(none)')
        + '\n\nTranscript:\n'
        + '\n'.join(lines)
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
    if done.returncode:
        return {'verdict': 'unavailable', 'notes': (done.stderr or done.stdout)[-400:]}
    raw = re.sub(r'^\s*```(?:json)?\s*|\s*```\s*$', '', done.stdout)
    try:
        verdict = json.loads(raw)
    except ValueError:
        verdict = {}
    if not isinstance(verdict, dict) or type(verdict.get('pass')) is not bool:
        return {'verdict': 'unavailable', 'notes': 'judge returned no valid verdict'}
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
    """The checkout revision the running app must attest."""
    found = subprocess.run(
        ['git', 'rev-parse', 'HEAD'], cwd=ROOT, capture_output=True, text=True, check=False
    )
    return found.stdout.strip() or 'unknown'


def require_current_app(app: Path) -> None:
    try:
        result = subprocess.run(
            [str(app.resolve()), '--build-revision'],
            cwd=ROOT,
            capture_output=True,
            text=True,
            timeout=10,
            check=False,
        )
    except (OSError, subprocess.TimeoutExpired) as error:
        raise SystemExit('Cannot read the assistant app build revision.') from error
    revision = edi_revision()
    if result.returncode or revision == 'unknown' or result.stdout.strip() != revision:
        raise SystemExit(
            'The assistant app build does not match this checkout. Rebuild before sending.'
        )


def crysta_revision() -> str:
    """The crysta commit edi builds against: its SDK pin in pixi.toml."""
    text = (ROOT / 'pixi.toml').read_text(encoding='utf-8')
    found = re.search(r'^CRYSTA_COMMIT = "([0-9a-f]+)"', text, re.MULTILINE)
    return found[1] if found else 'unknown'


def fixture_hashes(case: str) -> dict[str, str]:
    """Each tracked project input's SHA-256, keyed by its relative path."""
    project = CASES / case / 'project'
    listed = subprocess.run(
        ['git', 'ls-files', '-z', '--', str(project)],
        cwd=ROOT,
        capture_output=True,
        check=True,
    ).stdout
    # Tracked files only: a scan's analysis/results*.csv is an output, not an input of the case.
    return {
        (ROOT / name).relative_to(project).as_posix(): hashlib.sha256(
            (ROOT / name).read_bytes()
        ).hexdigest()
        for name in listed.decode().split('\0')
        if name
    }


def fixture_digest(case: str, *, hashes: dict[str, str] | None = None) -> str:
    """SHA-256 of the compact sorted project input hashes."""
    files = fixture_hashes(case) if hashes is None else hashes
    text = json.dumps(files, sort_keys=True, separators=(',', ':'))
    return hashlib.sha256(text.encode()).hexdigest()


def experiment_texts(case: str) -> list[tuple[str, str]]:
    """Each experiment of the case by name, with its text; a file may hold several."""
    files = sorted((CASES / case / 'project' / 'experiments').glob('*.edi'))
    return [block for path in files for block in experiment_blocks(path)]


def experiment_names(case: str) -> set[str]:
    return {name for name, _ in experiment_texts(case)}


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
        if named is None or (
            isinstance(named, list) and (not named or set(named) == experiment_names(case))
        ):
            out.pop('scope')  # the whole case is the implicit scope
    if tool.endswith('run_fit_sequence') and out.get('givens') == {}:
        out.pop('givens')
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


def observed(witness: dict) -> object:
    return witness.get('value') if witness.get('state') == 'observed' else None


def capture_exchange(record: dict, work: dict, transcript: list[dict]) -> dict:
    identities = work.get('identity_inputs', {})
    scope = work.get('scope_coverage', {})
    runtime = identities.get('runtime', {})
    built = identities.get('build', {})
    turns = scope.get('turns', [])
    terminal = turns[-1] if turns else {}
    users = [row for row in transcript if row.get('kind') == 'user']
    assistants = [row for row in transcript if row.get('kind') == 'assistant']
    message = assistants[-1] if assistants else {}
    row_id = message.get('id')
    attempt = terminal.get('attempt_id')
    if (
        row_id
        and attempt
        and message.get('status') == 'in_progress'
        and observed(terminal.get('terminal', {})) == 'completed'
        and terminal.get('native_settlement') == 'settled'
    ):
        # The panel may still be projecting a completed row. Require the exact same row and
        # text in the native work report from this attempt before using its completion status.
        for evidence in work.get('history_evidence', []):
            if (
                evidence.get('row_id') != row_id
                or observed(evidence.get('attempt_id', {})) != attempt
            ):
                continue
            reported = evidence.get('row', {})
            if (
                reported.get('id') == row_id
                and reported.get('kind') == 'assistant'
                and reported.get('status') == 'completed'
                and reported.get('text') == message.get('text')
            ):
                message = reported
                break
    return {
        'build': observed(built.get('edi_commit', {})),
        'crysta': observed(built.get('sdk_source_commit', {})),
        'sdk_source_kind': built.get('sdk_source_kind'),
        'model': observed(runtime.get('effective_model', {})),
        'effort': observed(runtime.get('effective_effort', {})),
        'submitted_prompt': users[0].get('text') if users else None,
        'assistant_terminal': {
            'status': observed(terminal.get('terminal', {})),
            'native_settlement': terminal.get('native_settlement'),
            'message_status': message.get('status'),
            'text': message.get('text'),
        },
        'runtime': record.get('runtime', {}),
        'instructions_sha256': record.get('instructions_sha256'),
    }


def provenance_problems(record: dict, exchange: dict) -> list[str]:
    revision = exchange['build']
    problems = []
    if not revision or revision != record.get('edi_revision') or revision != edi_revision():
        problems.append('the running app did not attest the requested checkout revision')
    else:
        instructions = (ROOT / 'data/assistant/instructions.md').read_bytes()
        digest = hashlib.sha256(instructions.replace(b'{{build_commit}}', revision.encode()))
        if exchange['instructions_sha256'] != digest.hexdigest():
            problems.append('the running app did not attest the rendered instruction bytes')
    runtime = exchange['runtime']
    version = re.fullmatch(r'codex(?:-cli|-app-server)? ([0-9.]+)', runtime.get('version', ''))
    if (
        not version
        or f'codex {version[1]}' != runtime_pin()
        or not re.fullmatch(r'[0-9a-f]{64}', runtime.get('sha256', ''))
    ):
        problems.append('the runtime did not attest the pinned Codex executable')
    if not exchange['model'] or exchange['model'] != record.get('model'):
        problems.append('the provider did not attest the selected model')
    if not exchange['effort'] or exchange['effort'] != record.get('effort'):
        problems.append('the provider did not attest the selected reasoning effort')
    if not exchange['submitted_prompt'] or exchange['submitted_prompt'] != record.get(
        'submitted_prompt'
    ):
        problems.append('the submitted prompt was not retained')
    terminal = exchange['assistant_terminal']
    if (
        terminal['status'] != 'completed'
        or terminal['native_settlement'] != 'settled'
        or terminal['message_status'] != 'completed'
        or not terminal['text']
    ):
        problems.append('the completed assistant message and native terminal were not retained')
    return problems


def recording(
    case: str,
    exchange: dict,
    calls: list[dict],
    report: dict,
    *,
    show: bool,
    project_inputs: dict[str, str] | None = None,
) -> dict:
    """The normalized exchange CI replays: no paths, accounts or ids."""
    return {
        'schema': 'edi.assistant-matrix-recording/1',
        'case': case,
        'provider': 'chatgpt',
        'model': exchange['model'],
        'effort': exchange['effort'],
        'show_actions': show,
        'edi_revision': exchange['build'],
        'crysta_revision': exchange['crysta'] or crysta_revision(),
        'sdk_source_kind': exchange['sdk_source_kind'],
        'runtime_pin': runtime_pin(),
        'runtime': exchange['runtime'],
        'instruction_digest': instruction_digest(),
        'instructions_sha256': exchange['instructions_sha256'],
        'fixture_digest': fixture_digest(case, hashes=project_inputs),
        'submitted_prompt': exchange['submitted_prompt'],
        'assistant_terminal': exchange['assistant_terminal'],
        # The standard fit's report format version, which names the sequence's rules (ADR-0124).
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
    work = load(out / 'work-report.json', {})
    calls = tool_calls(work)
    exchange = capture_exchange(record, work, transcript)
    fits = [call for call in calls if call['tool'] == 'run_fit_sequence']
    fit = fits[-1] if fits else None
    reply = fit['reply'] if fit else {}
    report = reply.get('report') or {}
    row = {
        'case': case,
        'mode': 'on' if show else 'off',
        'outcome': record.get('outcome', 'missing'),
        'exit': code,
        'seconds': round(record.get('seconds', 0.0)),
        'sequence': report.get('status', '—'),
        'reduced_chi_square': report.get('reduced_chi_square'),
        'values': {p['path']: p['value'] for p in report.get('parameters', [])},
        'fit_inputs': canonical_arguments(case, fit['tool'], fit['arguments']) if fit else None,
        'fit_report': report,
        # The question cards the run answered as an unattended user (edi_app_assistant_matrix).
        'questions': record.get('questions', []),
    }
    scan = reply.get('scan') if isinstance(reply.get('scan'), dict) else None
    if scan is not None:
        row['scan'] = scan
    row['numbers'] = (
        compare(case, report)
        if report
        else {'failed': [], 'pins_differ': [], 'not_compared': [], 'reference_questions': []}
        if calculation_only(case)
        else {
            'failed': scan_problems(scan) if scan is not None else ['no standard fit report'],
            'pins_differ': [],
            'not_compared': [],
            'reference_questions': [],
        }
    )
    row['compliance'] = compliance(case, calls, transcript, report)
    row['compliance'].extend(provenance_problems(record, exchange))
    row['compliance'].extend(
        f'error dialog: {dialog.get("title")}: {dialog.get("message")}'
        for dialog in record.get('error_dialogs', [])
    )
    expected_inputs = load(out / 'project-inputs.json', {})
    copied_inputs = record.get('project_inputs')
    inputs_match = bool(expected_inputs) and expected_inputs == copied_inputs == fixture_hashes(
        case
    )
    if not inputs_match:
        row['compliance'].append('copied project inputs differ from the matrix checkout')
    row['judge'] = (
        judge(transcript, case, reply.get('report_table', ''), args, calls)
        if args.judge
        else {'verdict': 'not run', 'notes': ''}
    )
    saved = recording(
        case,
        exchange,
        calls,
        report,
        show=show,
        project_inputs=copied_inputs if isinstance(copied_inputs, dict) else None,
    )
    if evidence := row['numbers'].get('below_reference'):
        if inputs_match:
            evidence['edi_revision'] = saved['edi_revision']
            evidence['fixture_digest'] = saved['fixture_digest']
        else:
            del row['numbers']['below_reference']
    (out / 'recording.json').write_text(
        json.dumps(saved, indent=1) + '\n',
        encoding='utf-8',
    )
    row['green'] = (
        code == 0
        and row['outcome'] == 'ended'
        and not row['numbers']['failed']
        and not row['compliance']
        and row['judge']['verdict'] == ('pass' if args.judge else 'not run')
    )
    return row


def same_report(left: object, right: object) -> bool:
    if finite(left) and finite(right):
        return abs(left - right) <= PARITY_ABS + PARITY_REL * max(abs(left), abs(right))
    if type(left) is not type(right) or type(left) in {int, float}:
        return False
    if isinstance(left, dict):
        return left.keys() == right.keys() and all(
            same_report(v, right[k]) for k, v in left.items()
        )
    if isinstance(left, list):
        return len(left) == len(right) and all(starmap(same_report, zip(left, right, strict=True)))
    return left == right


def agreement(rows: list[dict], cases: list[str], modes: list[str], *, release: bool) -> dict:
    by_case = {case: [row for row in rows if row['case'] == case] for case in cases}
    pairs = {}
    expected_modes = ['off', 'on'] if release else sorted(modes)
    for case, results in by_case.items():
        if sorted(row['mode'] for row in results) != expected_modes:
            pairs[case] = 'incomplete'
        elif len(expected_modes) == 1:
            pairs[case] = '—'
        else:
            on, off = results
            same_inputs = on['fit_inputs'] == off['fit_inputs']
            if calculation_only(case):
                # Nothing to fit: both runs leave the fit alone, whether one asked for the standard
                # fit and was told there is no measured data or found that out first and never
                # asked. Either way no fit started, so the asked arguments are not a result.
                same_fit = not on['fit_report'] and not off['fit_report']
                same_inputs = True
            elif 'scan' in on or 'scan' in off:
                # A scan has no fit report: the two runs agree on the scan's own counts.
                same_fit = bool(on.get('scan')) and on.get('scan') == off.get('scan')
            else:
                same_fit = bool(on['fit_report']) and same_report(
                    on['fit_report'], off['fit_report']
                )
            same = on['outcome'] == off['outcome'] == 'ended' and same_inputs and same_fit
            pairs[case] = 'yes' if same else 'no'
    return pairs


def summary(rows: list[dict], output: Path, pairs: dict, *, release: bool, green: bool) -> None:
    columns = ['Example', 'Mode', 'Outcome', 'Sequence', 'Reduced χ²', 'Numbers', 'Instructions']
    columns += ['Questions', 'Judge', 'On = off', 'Seconds']
    lines = ['| ' + ' | '.join(columns) + ' |', '|' + ' --- |' * len(columns)]
    for row in rows:
        row['agreement'] = pairs[row['case']]
        chi = row['reduced_chi_square']
        numbers = (
            'ok' if not row['numbers']['failed'] else '; '.join(row['numbers']['failed'])[:120]
        )
        questions = row['numbers'].get('reference_questions', [])
        if questions:
            numbers += f' ({len(questions)} reference question{"s" if len(questions) > 1 else ""})'
        if row['numbers'].get('below_reference'):
            numbers += ' · [below-reference evidence](summary.json)'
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
            row['agreement'],
            str(row['seconds']),
        ]
        lines.append('| ' + ' | '.join(cells) + ' |')
    passed = sum(1 for row in rows if row['green'])
    label = 'Release matrix' if release else 'Selected runs'
    lines += [
        '',
        f'{label} {"passed" if green else "failed"}. {passed} of {len(rows)} runs green.',
    ]
    unpaired = [case for case, result in pairs.items() if result == 'incomplete']
    if unpaired:
        lines += ['', 'Incomplete examples: ' + ', '.join(unpaired)]
    (output / 'summary.md').write_text('\n'.join(lines) + '\n', encoding='utf-8')
    (output / 'summary.json').write_text(json.dumps(rows, indent=1) + '\n', encoding='utf-8')
    print('\n'.join(lines))


def matrix_options() -> tuple[argparse.Namespace, list[str], list[str], bool]:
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
    parser.add_argument('--model', default=RELEASE_MODEL)
    parser.add_argument('--effort', default=RELEASE_EFFORT)
    parser.add_argument('--prompt', default='')
    parser.add_argument('--limit', type=int, default=1800, help='seconds a run may take')
    parser.add_argument(
        '--pace',
        type=float,
        default=MATRIX_PACE,
        help='Show actions pace, above 0 up to 1: 1 is the pace a person sees',
    )
    parser.add_argument(
        '--judge',
        action='store_true',
        help='judge selected runs; always on for the release matrix',
    )
    parser.add_argument('--judge-effort', default=RELEASE_JUDGE_EFFORT)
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
    if not 0 < args.pace <= 1:
        raise SystemExit('--pace must be above 0 and at most 1')
    if not args.app.is_file():
        raise SystemExit(
            f'{args.app} is missing: cmake --build build/app --target edi_app_assistant_matrix'
        )
    modes = [mode.strip() for mode in args.modes.split(',')]
    if sorted(modes) not in (['on'], ['off'], ['off', 'on']):
        parser.error('--modes must be on, off or both, without duplicates')
    if args.capture:
        if (args.model, args.effort) != (RELEASE_MODEL, RELEASE_EFFORT):
            parser.error('recordings require GPT-6.2 Sol at medium effort')
        args.examples = args.examples or ','.join(PREP_CASES)
        modes = ['off']
    cases = examples(args.examples)
    if not cases:
        parser.error('no examples with fit expectations found')
    release = not args.capture and (not args.examples or set(cases) == set(examples('')))
    if release:
        if set(modes) != {'on', 'off'}:
            parser.error('the release matrix requires both Show actions modes')
        if (args.model, args.effort, args.judge_effort) != (
            RELEASE_MODEL,
            RELEASE_EFFORT,
            RELEASE_JUDGE_EFFORT,
        ):
            parser.error('the release matrix uses GPT-6.2 Sol at medium and its judge at high')
        args.judge = True
    return args, cases, modes, release


def main() -> int:
    args, cases, modes, release = matrix_options()
    require_current_app(args.app)
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    rows = []
    for case in cases:
        for mode in modes:
            out = output / case / mode
            started = time.time()
            code = run_app(args.app.resolve(), case, out, args, show=mode == 'on')
            row = check_run(case, out, code, args, show=mode == 'on')
            rows.append(row)
            # A run that never started leaves no folder of its own.
            out.mkdir(parents=True, exist_ok=True)
            (out / 'check.json').write_text(json.dumps(row, indent=1) + '\n', encoding='utf-8')
            print(
                f'{case} {mode}: {row["outcome"]} in {round(time.time() - started)} s, '
                f'{"green" if row["green"] else "red"}, judge {row["judge"].get("verdict")}'
                + ''.join(
                    f'; {problem}' for problem in row['numbers']['failed'] + row['compliance']
                ),
                flush=True,
            )
    pairs = agreement(rows, cases, modes, release=release)
    green = (
        bool(rows)
        and all(row['green'] for row in rows)
        and all(pair == 'yes' if release else pair in {'yes', '—'} for pair in pairs.values())
        and (not release or all(row['judge']['verdict'] == 'pass' for row in rows))
    )
    summary(rows, output, pairs, release=release, green=green)
    if green:
        for row in rows:
            case, mode = row['case'], row['mode']
            source = output / case / mode / 'recording.json'
            for enabled, target in (
                (args.capture, CAPTURES / case / 'chatgpt.json'),
                (args.record_fixtures, FIXTURES / case / f'chatgpt-{mode}.json'),
            ):
                if enabled:
                    target.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copy2(source, target)
    return 0 if green else 1


if __name__ == '__main__':
    sys.exit(main())
