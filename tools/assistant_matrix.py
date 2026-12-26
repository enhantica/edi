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
# What holding one term may cost, in units of the reduced chi-square, before it stays free.
TOLD = 4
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
    case: str, report: dict, n_free: int | None, failed: list[str]
) -> float | None:
    """FullProf's reduced chi-square at its own count."""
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
    if points != reference.points or not finite(free):
        failed.append(
            f'independent reduced chi-square requires matching populations: '
            f'edi N={points}, P={free}; FullProf N={reference.points}, P={n_free}'
        )
        return None
    if free != n_free:
        # Said once: the count is a reference quantity of its own. The objectives still compare.
        difference = f'n_free {free} vs {n_free}'
        if difference not in failed:
            failed.append(difference)
    if finite(objective) and reference.lower * 0.99 <= objective <= reference.upper * 1.01:
        return reference.value
    failed.append(
        f'independent reduced chi-square {objective} vs '
        f'[{reference.lower:.6g}, {reference.upper:.6g}] at N={reference.points}, P={n_free}'
    )
    return None


def reference_spec(expected: dict, key: str) -> dict | None:
    """A reference quantity's entry in the case's own table (a variant's table is another fit)."""
    spec = expected.get('quantities', {}).get(key)
    if isinstance(spec, dict) and spec.get('kind') == 'reference' and finite(spec.get('value')):
        return spec
    return None


# The staged fit's own rules (ADR-0124): a term is kept only when determined, when it lowers
# chi-square and when the engine takes it. A hold by one is listed and changes no verdict: the
# value it was held at is compared as any other, and the count it leaves is a difference.
STAGE_RULES = frozenset({
    'undetermined',
    'not_lower',
    'objective_rose',
    'correlated',
    'negative',
    'engine_refusal',
    'missing_covariance',
})


def hold_dispositions(
    case: str, report: dict, expected: dict, failed: list[str], questions: list[str]
) -> None:
    """Each parameter the sequence held, listed beside the reference's own value.

    No hold, whatever its rule, counts towards the reference's free terms or replaces a
    comparison: the count stays a difference, and the value the parameter was held at is compared
    as any other. A held parameter also reported as fitted fails. So does one held by a rule that
    is not the staged fit's own (no anchor, a physical check, a user's given) when the catalogue
    has references but none for it, as nothing then judges it. A case with no independent
    reference at all (LiF: the FullProf archive is a calculated profile that refined nothing, and
    its inputs are the references of another fit, kept under a variant) has its holds noted only.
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
    for row in (row for row in report.get('held', []) if row.get('rule')):
        rule, path = str(row['rule']), str(row.get('path', ''))
        if path in fitted:
            failed.append(f'{path} held by {rule} yet reported as fitted')
            continue
        if not independent:
            questions.append(
                f'{case} {path}: held by {rule}; the catalogue carries no independent '
                f'reference to compare it with'
            )
            continue
        label = held_label(path, structures, experiments)
        key = f'param.{label}.value' if label else ''
        spec = reference_spec(expected, key) if key else None
        if rule.split(':', 1)[0] in STAGE_RULES:
            reference = 'none' if spec is None else spec['value']
            questions.append(
                f'{case} {path}: held by {rule} at {row.get("value")}, '
                f'reference {reference}; information only'
            )
            continue
        if spec is None:
            failed.append(
                f'{path} held by {rule}: expected.json records no reference value for '
                f'{key or path}, so nothing judges the hold'
            )
            continue
        questions.append(
            f'{case} {path}: held by {rule} at {row.get("value")}, reference {spec["value"]}'
        )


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


def beer_unfitted(oracles: object, report: dict) -> tuple[list[str], list[str]]:
    """FullProf's refined terms that this fit did not fit, each with its value compared.

    They come from FullProf's own list, so no rule the report gives for a hold decides anything.
    A term's value is the one the report holds it at, within FullProf's own deviation.
    """
    catalogue = load(ROOT / 'tests/fixtures/cwl_family/beer-fullprof.json', {})
    expected = oracles.current_beer_names(catalogue['parameters'])
    fitted = {row['name'] for row in report.get('parameters', [])}
    # The two phases share one displacement parameter, reported under either name.
    tied = {'ferrite.atom_site.Fe.adp_iso', 'austenite.atom_site.Fe.adp_iso'}
    held = {}
    for row in report.get('held', []):
        path = re.sub(r'^experiments\[([^\]]+)\]', r'\1', str(row.get('path', '')))
        held[re.sub(r'\[([^\]]+)\]', r'.\1', path)] = row.get('value')
    missing, failed = [name for name in expected if name not in fitted | tied], []
    for name in missing:
        value, (target, deviation) = held.get(name), expected[name]
        if not finite(value) or abs(value - target) > deviation:
            failed.append(
                f'BEER {name}: not fitted, at {value}; FullProf {target} +/- {deviation}'
            )
    return missing, failed


def beer_comparison(case: str, report: dict) -> tuple[list[str], list[str], dict]:
    evidence: dict = {'banks': {}}
    try:
        oracles = reference_oracles()
        reference = oracles.beer_reference_banks()
        problems = oracles.beer_project_problems(
            CASES / case / 'project', reference, evidence=evidence['banks']
        )
        missing, differ = beer_unfitted(oracles, report)
        failed, questions = oracles.compare_beer_report(
            report,
            reference,
            comparable_inputs=not problems,
            evidence=evidence,
            archived_holds=missing,
        )
    except (ImportError, OSError, ValueError, KeyError, TypeError, StopIteration) as error:
        return [f'independent BEER comparison unavailable: {error}'], [], {}
    return problems + differ + failed, questions, evidence if 'parameters' in evidence else {}


# A verification case whose project frees only the scale: the free flags are the user's choice,
# so every later stage has nothing to fit and the fit must land on the pinned scale-only result.
SCALE_ONLY_CASES = {'pd-neut-cwl_lab6-echidna_fcj-asymmetry'}
SCALE_ONLY_TOLERANCE = 0.02


def scale_only_problems(case: str, report: dict) -> list[str]:
    """Only the scale freed, by the first fit; chi-square and Rwp within 2 % of their pins."""
    problems = []
    stages = report.get('stages', [])
    if [stage.get('name') for stage in stages] != ['first_fit']:
        problems.append('scale-only case: more than the one fit of the scale ran')
    if any(not str(path).endswith('.scale') for row in stages for path in row.get('tried', [])):
        problems.append('scale-only case: a parameter other than the scale was fitted')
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
    hold_dispositions(case, report, expected, failed, questions)
    failed[:0], questions[:0], evidence = (
        beer_comparison(case, report) if case == BEER_CASE else ([], [], {})
    )
    if case in SCALE_ONLY_CASES:
        failed.extend(scale_only_problems(case, report))
    pins, unmatched = [], []
    if expected.get('schema') != 1:
        failed.append('missing or invalid example expectations')
    limit = lower_objective_limit(case, report, quantities.get('n_free', {}).get('value'), failed)
    for key, spec in quantities.items():
        if f'{key} {values.get(key)} vs {spec.get("value")}' in failed:
            continue  # judged above
        required = spec.get('kind') == 'reference'
        value = values.get(key)
        if not finite(value):
            unmatched.append(key)
            if required:
                failed.append(f'{key}: missing reference quantity')
            continue
        if within(value, spec):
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


# The groups of the standard fit in their order (ADR-0124), and the rows that are no group.
GROUPS = (
    'profile.cell',
    'profile.widths',
    'profile.shape',
    'profile.pulse',
    'structure.scale',
    'structure.coordinates',
    'structure.effects',
    'structure.displacements',
    'structure.moments',
)
KEPT = frozenset({'accepted', 'reduced'})
STATES = KEPT | {'undone', 'skipped', 'handed_back'}


def took_place(row: dict) -> bool:
    """Whether another end took the place of this row's; what the row held for is said before."""
    return row.get('status') == 'undone' and str(row.get('reason')).endswith('higher_end')


def stopped_attempt(row: dict) -> bool:
    """A second attempt stopped at its limit; one that was lower by then goes on in another row."""
    return bool(
        row.get('part')
        and row.get('status') == 'undone'
        and 'too_many_iterations' in str(row.get('reason'))
    )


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


def without_second_scales(rows: list[dict]) -> list[dict]:
    """The rows without the scales a second attempt begins with: these are no group."""
    at = next((at for at, row in enumerate(rows) if row.get('name') == 'structure.scale'), 0)
    second = next((row for row in rows[at + 1 :] if row.get('name') != 'weak_terms'), {})
    alone = second.get('name') == 'first_fit' and second.get('part')
    # Scales that could not be fitted have no second attempt after them.
    if (
        at
        and (alone or rows[at].get('status') == 'undone')
        and all(row.get('name') in {'first_fit', 'weak_terms'} for row in rows[:at])
    ):
        return rows[:at] + rows[at + 1 :]
    return rows


def second_attempt_problem(report: dict) -> str | None:
    """The second fit of everything selected follows one of the scales alone."""
    rows = report.get('stages', [])
    if (
        report.get('fitting_mode') == 'independent'
    ):  # each dataset has its own, from its own scales
        return None
    for at, row in enumerate(rows):
        if row.get('name') == 'first_fit' and row.get('part'):
            before = [
                other.get('name')
                for other in rows[:at]
                if other.get('name') != 'weak_terms'
                and not (other.get('name') == 'first_fit' and stopped_attempt(other))
            ]
            if before[:1] != ['first_fit'] or before[-1] != 'structure.scale':
                return 'the second attempt does not follow the scales'
    first = [at for at, row in enumerate(rows) if row.get('name') == 'first_fit']
    again = next((at for at in first if rows[at].get('part')), len(rows))
    if len([at for at in first if at < again]) > 1:
        return 'the first fit was made twice'
    return None


def passes_problem(names: list[str]) -> str | None:
    """The groups run once in their order, and once more when everything was undone."""
    passes, last, together = 0, len(GROUPS), 'first_fit' in names
    for name in names:
        if name in GROUPS:
            place = GROUPS.index(name)
            passes += place < last
            # Without a selection the groups come back only after the fit of everything.
            if passes == 2 and not together:
                return 'the groups came twice without a fit of everything between'
            last = place
        elif name == 'everything':
            last, together = len(GROUPS), True
    # The groups, and the groups given back one by one.
    if passes > 2 or names.count('everything') > 1:
        return 'the standard fit did not follow the order of its groups'
    return None


def group_order_problem(rows: list[dict], mode: str = '') -> str | None:
    """The problem with the order of the rows, or None.

    The first fit of everything selected comes first, then the second attempt: the selected scales
    alone and everything again (part 2). The groups follow in their order, then the
    fit of everything; when that one is undone they come once more, one by one. Effects are tried
    after the last group. A row of weak terms can follow any fit that kept one. Of datasets fitted
    one by one a fit may have a row for each.
    """
    rows = [row for row in without_second_scales(rows) if row not in rows_again(rows)]
    listed = [str(row.get('name')) for row in rows]
    names = listed
    if mode == 'independent':  # a row for each dataset
        names = [name for at, name in enumerate(listed) if at == 0 or name != listed[at - 1]]
    known = {*GROUPS, 'first_fit', 'everything', 'weak_terms'}
    if unknown := [name for name in names if name not in known and not name.startswith('effect.')]:
        return f'the standard fit lists an unknown group {unknown[0]}'
    before = names[: len(names) - names[::-1].index('first_fit')] if 'first_fit' in names else []
    if not set(before) <= {'first_fit', 'weak_terms'}:
        return 'the first fit is not the first row'
    if problem := passes_problem(names):
        return problem
    groups = [at for at, name in enumerate(names) if name in GROUPS]
    first = [row for row in rows if row.get('name') == 'first_fit']
    # Of datasets fitted one by one every one has to be kept.
    kept = {path for row in first if row.get('status') in KEPT for path in row.get('tried', [])}
    if first and kept >= set(first[0].get('tried', [])) and groups:
        return 'groups follow a first fit that was kept'
    if any(name.startswith('effect.') for name in names[: max(groups, default=-1) + 1]):
        return 'an effect was tried before the last group'
    return None


def kept_without_fit(row: dict) -> bool:
    """Whether the row is that of a term which stays fitted, with no fit of its own.

    It says how much a hold would cost, or why there is no fit with it held.
    """
    refused = str(row.get('reason') or '').startswith((
        'engine_refusal',
        'too_many_fits',
        'no_remaining_subset',
        'too_many_iterations',
        'not_converged:max_iterations',
    ))
    # The attempt that ended higher takes such a row back with its fits.
    taken_back = took_place(row)
    kept = (row.get('status') == 'accepted' or taken_back) and not row.get('stopping_rule')
    return kept and ('gain' in row or refused)


def row_problem(row: dict) -> str | None:
    """The first problem with one row on its own, or None."""
    name, status, pair = row.get('name'), row.get('status'), row.get('pair')
    tried, accepted = set(row.get('tried', [])), set(row.get('accepted', []))
    kept, gain = status in KEPT, row.get('gain')
    # A term a fit kept because holding it costs too much, or cannot run, made no fit of its own.
    told = kept_without_fit(row)
    fitted = row.get('stopping_rule') and finite(row.get('chi_square_after'))
    problems = {
        f'has an invalid outcome {status}': status not in STATES,
        'kept a parameter it did not try': not accepted <= tried or (accepted and not kept),
        'kept a parameter it held': accepted & set(row.get('retry_removed', [])),
        'has an invalid correlation': isinstance(pair, dict)
        and not (finite(pair.get('r')) and abs(pair['r']) <= 1),
        'kept a parameter without its reason': told
        and (not tried or (gain is not None and not gain > TOLD * max(len(tried), 1))),
        'has no valid accepted fit': kept and not told and not fitted,
        'is reduced and holds nothing': status == 'reduced' and not row.get('retry_removed'),
        f'is {status} without a reason': status in {'undone', 'skipped'} and not row.get('reason'),
        'does not say whose intensities it used': str(name).startswith('profile.')
        and row.get('intensities') not in {None, 'free', 'structure'},
    }
    found = next((words for words, wrong in problems.items() if wrong), None)
    return f'group {name} {found}' if found else None


def held_problem(case: str, report: dict) -> str | None:
    """A parameter a kept fit held must be listed as held, or freed again by a later one."""
    held = {str(row.get('path', '')) for row in report.get('held', [])}
    rows = report.get('stages', [])
    for at, row in enumerate(rows):
        if row.get('status') not in KEPT:
            continue
        later = {path for after in rows[at + 1 :] for path in after.get('accepted', [])}
        shared = {copy_name(path) for path in held | later} & shared_names(case)
        for path in row.get('retry_removed', []):
            if path not in held | later and copy_name(path) not in shared:
                return f'{path} was held and is listed neither as held nor as freed again'
    return None


def rows_again(rows: list[dict]) -> list[dict]:
    """Everything fitted from the start once more, as the groups left something held."""
    return [row for row in rows if row.get('name') == 'everything' and row.get('part')]


def reason_problem(report: dict) -> str | None:
    """How the run says it ended has to agree with its rows."""
    reason, rows = report.get('reason'), report.get('stages', [])
    if report.get('status') != 'completed':
        return None

    def outcomes(name: str) -> list[bool]:
        return [row.get('status') in KEPT for row in rows if row.get('name') == name]

    first, everything = outcomes('first_fit'), outcomes('everything')
    # Everything from the start again (part 2) that was not kept leaves the reason as it was.
    if len(everything) > 1 and not everything[-1] and rows_again(rows):
        everything.pop()
    agrees = {
        'first_fit': any(first),
        # With nothing left to free there is no such fit; with ticked boxes it is the first one.
        'everything': not first and (not everything or everything[-1]),
        'groups': not first and bool(everything) and not all(everything),
        'ticked_groups': bool(first) and not all(first) and not everything,
    }
    if reason not in agrees:
        return f'the run completed with an unknown reason {reason}'
    return None if agrees[reason] else f'the rows do not agree with the reason {reason}'


def halves_problem(report: dict) -> str | None:
    """A half comes after its whole group failed, and both halves follow it."""
    rows, waiting = report.get('stages', []), {}
    for row in rows:
        name, part = row.get('name'), row.get('part')
        if name in {'first_fit', 'everything'}:
            continue  # part 2 is the second attempt
        split = row.get('status') == 'undone' and 'group_split' in str(row.get('reason'))
        if part and part not in waiting.get(name, set()):
            return f'half {part} of group {name} does not follow the failed group'
        if part:
            waiting[name].remove(part)
        elif split:
            waiting[name] = {1, 2}
    # Of datasets fitted one by one the whole group may have kept all that one half has.
    missing = [name for name, parts in waiting.items() if parts]
    if missing and report.get('fitting_mode') != 'independent':
        return f'group {missing[0]} failed and its two halves did not both follow'
    return None


def fitted_problem(case: str, report: dict) -> str | None:
    """What the result has fitted was kept by a row, and what a row holds was free in its fit."""
    shared, seen = shared_names(case), set()
    # Rows that a later fit from the start took the place of do not say what they had kept.
    replaced = set()
    for row in report.get('stages', []):
        if took_place(row):
            replaced |= set(row.get('tried', []))
        name, held = row.get('name'), row.get('retry_removed', [])
        free = seen | replaced | set(row.get('tried', []))
        for path in held:
            if path not in free and copy_name(path) not in shared:
                return f'group {name} holds {path}, which it had not free'
        if held and row.get('status') == 'accepted' and name in GROUPS:
            return f'group {name} holds a parameter and is not reduced'
        # A tensor is named without its terms.
        said = str(row.get('reason'))
        if row.get('status') == 'reduced' and not any(
            path in said or ('.atom_site_aniso[' in path and path.rpartition('.')[0] in said)
            for path in held
        ):
            return f'group {name} is reduced and does not say for what'
        if row.get('status') in KEPT:
            seen |= set(row.get('accepted', []))
    for row in report.get('parameters', []):
        path = str(row.get('path', ''))
        if path not in seen and copy_name(path) not in shared:
            return f'{path} is in the result and no group kept it'
    return None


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
    'too_many_fits',
    'no_remaining_subset',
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
        # A skipped row pressed no Fit.
        if row.get('status') == 'skipped' and own:
            return 'a skipped stage lists a fit'
        if any(
            fit.get('kind') not in {'first', 'retry'} or fit.get('scope') != row.get('scope', '')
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
        if not own and not before_any and not kept_without_fit(row):
            return 'a stage that ran has no fit listed'
    return None


def sequence_problems(case: str, report: dict) -> list[str]:
    """The problems of a report of the standard fit, whatever its numbers are (ADR-0124)."""
    rows, problems = report.get('stages', []), []
    status, warnings = report.get('status'), report.get('warnings') or []
    if report.get('project_restored') is not False or status not in {'completed', 'not_physical'}:
        problems.append('no completed fit')
    mixing = report.get('reason') == 'mixing_outside'
    if (status == 'not_physical') != (bool(warnings) or mixing):
        problems.append('a run that is not physical does not say which value')
    if any(
        row.get('kind') not in {'negative_adp_iso', 'mixing_outside'}
        or not row.get('message')
        or not finite(row.get('value'))
        or (row.get('kind') == 'negative_adp_iso' and not (row.get('atoms') and row['value'] < 0))
        for row in warnings
    ):
        problems.append('a warning does not name its atoms and their value')
    kept = [row for row in rows if row.get('status') in KEPT and row.get('stopping_rule')]
    if not kept:
        problems.append('the standard fit has no accepted group')
    elif not finite(report.get('reduced_chi_square')):
        problems.append('the standard fit has no finite reduced chi-square')
    problems += [
        problem
        for problem in (
            group_order_problem(rows, str(report.get('fitting_mode') or '')),
            *(row_problem(row) for row in rows),
            reason_problem(report),
            halves_problem(report),
            second_attempt_problem(report),
            fitted_problem(case, report),
            held_problem(case, report),
            indexed_fits_problem(rows, report.get('fits', [])),
        )
        if problem
    ]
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
        "report a group's Tried and Accepted lines name the parameters that group adds to "
        'the fit; the parameters accepted before it stay free in it without being listed '
        'again, except one that group held (retry_removed names it). The groups come in a fixed '
        'order, then the row everything lists every freed parameter at once, as a first row named '
        'first_fit does. When a scale is selected it is made twice, the second time (part 2) '
        'after the scales alone, and the higher end is undone. Rows named weak_terms ask about '
        'single terms at the end, so a short group beside a long fit of everything is the '
        'expected shape, not a contradiction. '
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
