"""Compare the normalized offline provider captures in canonical units."""

import hashlib
import json
import math
import re

import pytest

from tests.fixtures.assistant_sequence.archived_inputs import (
    CAPTURES,
    input_digest,
    project_files,
    project_inventory,
)
from tests.fixtures.assistant_sequence.oracles import (
    BEER_CASE,
    CASES,
    FAMILIES,
    ROOT,
    beer_reference_banks,
)
from tests.fixtures.rank_deficiency.fit_bound import (
    STOP_RULE,
    UNCERTAINTY_CHANGE,
    VALUE_MOVE,
)
from tools.assistant_matrix import runtime_pin

CAPTURE_MANIFEST = CAPTURES / 'capture-manifest.json'
PROVIDERS = ('chatgpt', 'claude', 'copilot')
ADR = ROOT / 'docs/dev/adrs/0124-assistant-fitting-sequence-research-and-instructions.md'
ADR_TITLE = "# 0124. The assistant's fitting sequence, research and instructions"
INPUT_FIELDS = {'case', 'fixture_digest', 'scope', 'givens', 'anchors', 'sequence_version'}
# Measured from the verified Linux 0.172.0 package's bin/codex-app-server.
# Its input.json archive SHA-256 matches tools/deps/assistant-runtime/recipe.yaml.
CAPTURE_RUNTIME_SHA256 = '655bd2929df7731b065db1b9c2e6ecbf9acff22fac882f4239fab303757ac8c7'
# ADR-0171 replaced the former descent and its terminal searches. The kept
# result still has the same scientific quantities and authored parameters.
ARCHIVE_ONLY_REPORT_FIELDS = {'one_fit', 'terminal_trials'}
CURRENT_ONLY_REPORT_FIELDS = {
    'fits',
    'fits_indexed',
    'fitting_mode',
    'notes',
    'reduced_chi_square_start',
    'steps',
    'trial',
    'undetermined',
    'warnings',
}
CURRENT_OPTIONAL_REPORT_FIELDS = {'blurred_cell', 'hints'}
# The recordings come from a program that fitted in stages and then once more from that end. A fit
# stops once its sum of squares changes by less than STOP_RULE, so the same minimum is met at other
# digits. The largest differences are 2.8e-5 of the sum and 0.052 s.u., both of 5C2, where the
# old program's own single fit, kept in its recording, ends at today's sum to the last digit.
# A tenth of an s.u. is at most three units of a value's last printed digit.
SUMS = {'reduced_chi_square', 'weighted_sum_of_squares'}
# The sum of one bank and the factors are not what the fit makes smallest, so a small step moves
# them more: by 2.7e-4 at most here. The bound is half a unit of the last digit of 5.00 %.
SHARES = {'chi_square', 'rp', 'rwp', 'rf_squared', 'wrf_squared'}
SHARE_CHANGE = 1e-3


def peak_members(peak, path):
    positions, phases = peak['positions'], peak['phase_ids']
    assert (
        isinstance(positions, list) and isinstance(phases, list) and len(positions) == len(phases)
    ), f'Every reflection in a combined peak must have a matching phase at {path}'
    assert all(
        type(position) in {int, float} and math.isfinite(position) for position in positions
    ), f'Combined peak members must have finite numeric positions at {path}'
    assert all(isinstance(phase, str) for phase in phases), (
        f'Combined peak members must identify their phases at {path}'
    )
    # Overlapping reflections with equal support can arrive in either order.
    return [
        {'phase_id': phase, 'position': position}
        for phase, position in sorted(zip(phases, positions, strict=True))
    ]


def compare(expected, received, path='report'):
    if isinstance(expected, dict):
        assert isinstance(received, dict) and expected.keys() == received.keys(), (
            f'Each provider must return the same complete structured report at {path}'
        )
        member_fields = {'positions', 'phase_ids'}
        fields = list(expected)
        if expected.get('combined') is True and member_fields <= expected.keys():
            compare(peak_members(expected, path), peak_members(received, path), f'{path}.members')
            fields = [field for field in fields if field not in member_fields]
        for field in fields:
            compare(expected[field], received[field], f'{path}.{field}')
    elif isinstance(expected, list):
        assert isinstance(received, list) and len(expected) == len(received), (
            f'A provider must preserve the order and number of report rows at {path}'
        )
        for index, (left, right) in enumerate(zip(expected, received, strict=True)):
            compare(left, right, f'{path}[{index}]')
    elif type(expected) in {float, int}:
        assert (
            type(received) in {float, int}
            and math.isfinite(expected)
            and math.isfinite(received)
            and abs(expected - received) <= 1e-10 + 1e-8 * max(abs(expected), abs(received))
        ), (
            f'Provider results must agree within the parity bound in canonical units at {path}: '
            f'{expected!r} versus {received!r}'
        )
    else:
        assert type(expected) is type(received) and expected == received, (
            f'Provider results must preserve each unit, status, reason and identity at {path}'
        )


def same_end(expected, received, path):
    """Compare two reports of one minimum: the numbers within a fit's bound, the rest exactly."""
    if isinstance(expected, dict):
        assert isinstance(received, dict) and expected.keys() == received.keys(), (
            f'Both programs must return the same fields of the fit at {path}'
        )
        for field, number in expected.items():
            at, now = f'{path}.{field}', received[field]
            if type(number) is not float or field not in SUMS | SHARES | {'value', 'su'}:
                same_end(number, now, at)
                continue
            if field == 'value' and expected.get('su'):
                limit, unit = VALUE_MOVE * expected['su'], f'{VALUE_MOVE} of its s.u.'
            elif field == 'su':
                limit, unit = UNCERTAINTY_CHANGE * number, f'{UNCERTAINTY_CHANGE:.0%}'
            else:
                share = STOP_RULE if field in SUMS else SHARE_CHANGE
                limit, unit = share * abs(number), f'{share} relative'
            assert type(now) is float and math.isfinite(now) and abs(now - number) <= limit, (
                f'The same fit must end at the same place, within {unit}, at {at}: '
                f'{number!r} recorded, {now!r} now'
            )
    elif isinstance(expected, list):
        assert isinstance(received, list) and len(expected) == len(received), (
            f'Both programs must return the same rows of the fit at {path}'
        )
        for index, (left, right) in enumerate(zip(expected, received, strict=True)):
            same_end(left, right, f'{path}[{index}]')
    else:
        compare(expected, received, path)


def fixture_digest(project):
    return input_digest(project_inventory(project))


def test_capture_binding_ignores_fit_output_but_binds_analysis_inputs(tmp_path):
    analysis = tmp_path / 'analysis'
    analysis.mkdir()
    recipe = analysis / 'analysis.edi'
    recipe.write_text('_fitting_mode.type joint\n', encoding='utf-8')
    original = fixture_digest(tmp_path)
    for name in ('results.csv', 'results_experiments.csv'):
        (analysis / name).write_text('dataset,chi_square\nfit,7.2\n', encoding='utf-8')
    assert fixture_digest(tmp_path) == original, (
        'Generated fit CSVs must leave the capture input digest unchanged'
    )
    recipe.write_text('_fitting_mode.type single\n', encoding='utf-8')
    assert fixture_digest(tmp_path) != original, (
        'The capture digest must still bind changes to the analysis input'
    )


def assert_canonical_call(call, case, digest):
    assert set(call) == INPUT_FIELDS and call['case'] == case, (
        'The capture must retain all canonical inputs for the recorded project'
    )
    assert call['fixture_digest'] == digest, (
        'All captured requests must be bound to the exact project files under test'
    )
    assert call['scope'] is None and not call['givens'] and not call['anchors'], (
        'The provider matrix must use the approved default start and the complete case'
    )
    assert type(call['sequence_version']) is int and call['sequence_version'] > 0, (
        'The captured canonical inputs must carry the standard sequence version'
    )


def assert_capture_exchange(record):
    capture = json.loads(CAPTURE_MANIFEST.read_text(encoding='utf-8'))['chatgpt']
    revision = capture['edi_revision']
    assert re.fullmatch(r'[0-9a-f]{40}', revision) and record.get('edi_revision') == revision, (
        'The capture must retain the running app revision named by the capture manifest'
    )
    sdk = capture['crysta_revision']
    assert re.fullmatch(r'[0-9a-f]{40}', sdk) and record.get('crysta_revision') == sdk, (
        'The capture must identify the crysta source used by the recorded build'
    )
    assert record.get('sdk_source_kind') in {'manifest', 'local_without_manifest'}, (
        'The capture must record how the SDK source was identified'
    )
    pin = runtime_pin()
    assert record.get('runtime_pin') == pin and record.get('runtime') == {
        'version': pin.replace('codex ', 'codex-app-server ', 1),
        'sha256': CAPTURE_RUNTIME_SHA256,
    }, 'The capture must retain the verified VM Codex executable and version'
    # Shallow CI retains the exact capture-revision bytes alongside the recordings.
    instructions = (CAPTURES / 'instructions' / f'{revision}.txt').read_bytes()
    assert record.get('instruction_digest') == hashlib.sha256(instructions).hexdigest(), (
        'The capture must bind the canonical instruction bytes'
    )
    rendered = instructions.replace(b'{{build_commit}}', revision.encode())
    assert record.get('instructions_sha256') == hashlib.sha256(rendered).hexdigest(), (
        'The capture must bind the instructions rendered for the recorded app revision'
    )
    prompt = record.get('submitted_prompt')
    assert isinstance(prompt, str) and prompt.strip(), (
        'The capture must retain the submitted prompt'
    )
    terminal = record.get('assistant_terminal')
    assert (
        isinstance(terminal, dict)
        and terminal.get('status') == 'completed'
        and terminal.get('native_settlement') == 'settled'
        and terminal.get('message_status') == 'completed'
        and isinstance(terminal.get('text'), str)
        and terminal['text'].strip()
    ), 'The capture must retain the completed assistant message and native terminal'


def prepare_chatgpt_project(case, destination):
    files = project_files(case)
    assert files, f'{case}: the archived project must match the capture input digest'
    for name, payload in files.items():
        path = destination / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(payload)
    return destination


def load_chatgpt_recording(case, source):
    path = CAPTURES / case / 'chatgpt.json'
    assert path.is_file(), f'{case} requires its VM-recorded ChatGPT capture'
    record = json.loads(path.read_text(encoding='utf-8'))
    assert record.get('schema') == 'edi.assistant-matrix-recording/1', (
        'The prep capture must use the normalized matrix recording format'
    )
    assert (record.get('provider'), record.get('case')) == ('chatgpt', case), (
        'Each capture must name the provider and project that produced it'
    )
    assert (record.get('model'), record.get('effort')) == ('gpt-6.2-sol', 'medium'), (
        'The VM recording must use GPT-6.2 Sol at medium effort'
    )
    assert_capture_exchange(record)
    calls = [
        call for call in record['tool_calls'] if call['tool'] in {'run_fit_sequence', 'run_fit'}
    ]
    assert [call['tool'] for call in calls] == ['run_fit_sequence'], (
        'Each conversation must run one standard sequence without separate per-stage fits'
    )
    (call,) = calls
    arguments = call['arguments']
    assert arguments.keys() <= {'scope', 'givens'}, (
        'The captured standard fit must use the canonical tool argument fields'
    )
    assert_canonical_call(
        {
            'case': record['case'],
            'fixture_digest': record.get('fixture_digest'),
            'scope': arguments.get('scope'),
            'givens': arguments.get('givens'),
            'anchors': (arguments.get('givens') or {}).get('anchors'),
            'sequence_version': record.get('sequence_version'),
        },
        case,
        fixture_digest(source),
    )
    report = record['report']
    compare(call['reply']['report'], report)
    assert report['stages'] and report['parameters'], (
        'Each capture must include actual stages and fitted parameters'
    )
    table = call['reply'].get('report_table')
    assert isinstance(table, str) and table.strip(), (
        'The capture must retain the complete native report table for the panel replay'
    )
    return record, arguments, table


def test_capture_manifest_accounts_for_every_prep_case_and_provider():
    manifest = json.loads(CAPTURE_MANIFEST.read_text(encoding='utf-8'))
    chatgpt = manifest['chatgpt']
    assert re.fullmatch(r'[0-9a-f]{40}', chatgpt.get('crysta_revision', '')), (
        'The manifest must record the crysta source used by the recorded build'
    )
    assert re.fullmatch(r'[0-9a-f]{40}', chatgpt.get('edi_revision', '')), (
        'The manifest must record the app revision used by the recorded build'
    )
    assert {
        key: value
        for key, value in chatgpt.items()
        if key not in {'edi_revision', 'crysta_revision'}
    } == {
        'model': 'gpt-6.2-sol',
        'effort': 'medium',
        'capture_site': 'task VM',
    }, 'The manifest must record the approved ChatGPT model, effort and capture site'
    assert len(manifest['cases']) == 7 and set(manifest['cases']) == set(FAMILIES), (
        'The manifest must cover all seven prep cases'
    )
    for case, providers in manifest['cases'].items():
        assert providers == {
            'chatgpt': 'required',
            'claude': 'not yet captured',
            'copilot': 'not yet captured',
        }, f'{case} must explicitly account for each provider and its current capture status'


@pytest.mark.parametrize('provider', ['Claude', 'GitHub Copilot'])
def test_adr_records_provider_as_not_yet_captured(provider):
    adr = ADR.read_text(encoding='utf-8')
    assert adr.partition('\n')[0] == ADR_TITLE, (
        f'The provider capture status must be checked in {ADR_TITLE.removeprefix("# ")}'
    )
    comparison = adr.partition('### 5. Comparison across providers')[2].partition('\n### ')[0]
    comparison = comparison.replace('*', '').replace('`', '')
    display = 'Claude' if provider == 'Claude' else r'(?:GitHub )?Copilot'
    table_row = rf'^\s*\|\s*{display}\s*\|\s*not yet captured\b'
    prose = (
        rf'\b(?:Claude and )?{display}(?: and (?:GitHub )?Copilot)?(?: recordings)?'
        r'\s*(?:are|is|:|—)\s*not yet captured\b'
    )
    assert re.search(rf'{table_row}|{prose}', comparison, re.IGNORECASE | re.MULTILINE), (
        f'ADR-0124 must record {provider} as not yet captured in the provider comparison'
    )


def fit_capture_directly(source, arguments):
    import edi  # noqa: PLC0415 - The provenance checks run without the native engine.

    report = edi.Project.load(source).fit_sequence(**arguments)
    table = report.pop('table')
    assert report['stages'] and report['parameters'], (
        'The fresh engine witness must execute and return a scientific fit'
    )
    assert isinstance(table, str) and table.strip(), 'The current engine produces its report table'
    return report, table


def compare_archived_report(archived, current):
    assert archived.keys() - current.keys() == ARCHIVE_ONLY_REPORT_FIELDS, (
        'The only archived-only report fields are the former fit and terminal trials'
    )
    assert (current.keys() - archived.keys()) - CURRENT_OPTIONAL_REPORT_FIELDS == (
        CURRENT_ONLY_REPORT_FIELDS
    ), 'Every field added to the current report must be identified explicitly'

    def kept_result(report):
        result = {
            key: report[key]
            for key in archived.keys() & current.keys()
            if key not in {'reason', 'stages', 'parameters'}
        }
        result['parameters'] = [
            {key: value for key, value in row.items() if key != 'stage'}
            for row in report['parameters']
        ]
        return result

    # Step attribution and the completion reason describe the current recipe.
    same_end(kept_result(archived), kept_result(current), 'archived kept result')


def kept_summary_row(line):
    if line.startswith('Fit: '):
        return ('summary', 'Fit'), line.partition(' (')[0]
    if line.startswith('Datasets '):
        return ('summary', 'Datasets'), line.removesuffix(' (fitted jointly)')
    if line.startswith(('Reduced chi-square:', 'Weighted sum of squares ')):
        label = 'Reduced chi-square' if line.startswith('Reduced') else 'Weighted sum of squares'
        return ('summary', label), line
    if line.startswith(('Rp ', 'R(F²) ')):
        return ('summary', 'agreement factors'), line
    if line.startswith('  ') and '  WSS ' in line and '  N ' in line:
        return ('bank', line.strip().split()[0]), line.strip()
    assert line.startswith((
        'Reduced chi-square at the start ',
        'Last trial, not kept ',
        'The last trial was not kept: ',
        'Warning: ',
        'The cell is uncertain: ',
        'Held at 0, as the data hardly tell ',
    )), f'The table must account for each row in the kept result or current recipe: {line}'
    return None


def kept_table_rows(table):
    rows = {}
    section = 'summary'
    for line in table.splitlines():
        if line.startswith(('Stage | Status |', 'Step | Status |')):
            break  # ADR-0171 runs different steps, so these rows describe different fits.
        if line == 'Relations':
            section = 'relations'
            continue
        if line.startswith('Parameter | Start | Value | Unit | '):
            section = 'parameters'
            continue
        if line.startswith('Held by a rule | Rule'):
            section = 'held'
            continue
        if not line.strip():
            continue
        if section == 'parameters':
            name, start, value, unit, _step = (cell.strip() for cell in line.split('|'))
            key = section, name
            data = (start, value.removesuffix(' (—)'), unit)
        elif section in {'relations', 'held'}:
            name, *data = (cell.strip() for cell in line.split('|'))
            key = section, name
            data = tuple(data)
        else:
            row = kept_summary_row(line)
            if row is None:
                continue
            key, data = row
        assert key not in rows, f'The fit table must identify its kept row uniquely: {key}'
        rows[key] = data
    assert any(section == 'parameters' for section, _ in rows), (
        'The archived and current tables must both expose the fitted parameter rows'
    )
    return rows


def compare_archived_table(archived, current):
    expected, observed = kept_table_rows(archived), kept_table_rows(current)
    assert expected.keys() == observed.keys(), (
        'The current table must preserve all archived kept-result rows, including banks '
        f'and parameters. Missing: {expected.keys() - observed.keys()}. '
        f'Added: {observed.keys() - expected.keys()}.'
    )
    differences = [
        f'{section}/{name}: {expected[section, name]!r} → {observed[section, name]!r}'
        for section, name in expected
        if without_digits(expected[section, name]) != without_digits(observed[section, name])
    ]
    assert not differences, (
        'Every common row must read as in the independent archived table, apart from its digits:\n'
        + '\n'.join(differences)
    )


def without_digits(row):
    """The text of a table row with each number, its sign and its s.u. replaced by one mark."""
    cells = (row,) if isinstance(row, str) else row
    return tuple(
        re.sub(r'[-+]?\d+(?:\.\d+)?(?:e[-+]?\d+)?(?:\([\d.]+\))?', '#', cell) for cell in cells
    )


def check_printed_numbers(table, report):
    """The table prints the numbers of its own report, each to its last printed digit."""
    numbers = {row['name']: row['value'] for row in report['parameters']}
    printed = {
        name: cells[1]
        for (section, name), cells in kept_table_rows(table).items()
        if section == 'parameters'
    }
    assert printed.keys() == numbers.keys(), 'The table lists the fitted parameters of its report'
    for name, text in printed.items():
        value = re.fullmatch(r'(-?\d+(\.\d+)?)(?:\((\d+)\))?', text)
        assert value, f'The table prints a number for {name}: {text}'
        # 910(60) rounds to the tens, as its s.u. does.
        unit = 10.0 ** -(len(value[2]) - 1) if value[2] else 1.0
        if not value[2] and value[3]:
            unit = 10.0 ** (len(value[3]) - len(value[3].rstrip('0')))
        assert abs(float(value[1]) - numbers[name]) <= 0.5 * unit * (1 + 1e-9), (
            f'The table prints {name} as the report has it: {text} for {numbers[name]!r}'
        )


@pytest.fixture(scope='module', params=tuple(FAMILIES))
def captured_engine_fit(request, tmp_path_factory):
    case = request.param
    folder = tmp_path_factory.mktemp(case)
    source = prepare_chatgpt_project(case, folder / case)
    record, arguments, archived_table = load_chatgpt_recording(case, source)
    direct, table = fit_capture_directly(source, arguments)
    return case, record['report'], archived_table, table, direct


def test_chatgpt_recording_matches_inputs_and_engine_report(captured_engine_fit):
    case, expected, _, _, observed = captured_engine_fit
    assert observed['stages'] and observed['parameters'], (
        'The fresh engine witness must execute and return a scientific fit for this case'
    )
    if case == BEER_CASE:
        reference = beer_reference_banks()
        banks = {row['name']: row for row in observed['banks']}
        assert banks.keys() == reference.keys(), 'Both FullProf banks contribute to the joint fit'
        assert all(
            banks[name]['n_points'] == len(bank.observations) for name, bank in reference.items()
        ), 'Each joint-fit residual uses the same measured points as the archived FullProf input'
        dof = observed['n_points'] - observed['n_free']
        reported = math.fsum(row['chi_square'] for row in banks.values()) / dof
        absolute = (
            math.fsum(reference[name].weight * row['chi_square'] for name, row in banks.items())
            / dof
        )
        assert observed['reduced_chi_square'] == pytest.approx(reported, rel=1e-10), (
            'The reported reduced chi-square pools the bank sums with unit-mean weights'
        )
        assert round(absolute, 2) == 6.93, (
            'The same residuals with archived absolute weights reproduce the earlier result'
        )
    compare_archived_report(expected, observed)


def test_chatgpt_recording_matches_engine_table(captured_engine_fit):
    _, _, captured, observed, direct = captured_engine_fit
    compare_archived_table(captured, observed)
    check_printed_numbers(observed, direct)


@pytest.mark.parametrize(
    ('field', 'value', 'requirement'),
    [
        ('edi_revision', '', 'running app revision'),
        ('crysta_revision', '0' * 40, 'crysta source used by the recorded build'),
        ('sdk_source_kind', '', 'how the SDK source was identified'),
        ('runtime_pin', 'codex 0.162.1', 'verified VM Codex executable and version'),
        ('runtime.sha256', '0' * 64, 'verified VM Codex executable and version'),
        ('instruction_digest', '0' * 64, 'canonical instruction bytes'),
        ('instructions_sha256', '0' * 64, 'instructions rendered for the recorded app revision'),
        ('submitted_prompt', '', 'submitted prompt'),
        ('assistant_terminal.status', 'interrupted', 'completed assistant message'),
        ('assistant_terminal.native_settlement', 'pending', 'completed assistant message'),
        ('assistant_terminal.message_status', 'in_progress', 'completed assistant message'),
        ('assistant_terminal.text', '', 'completed assistant message'),
    ],
    ids=[
        'app-revision',
        'crysta-revision',
        'sdk-source',
        'runtime-pin',
        'runtime-hash',
        'canonical-hash',
        'rendered-hash',
        'prompt',
        'turn-status',
        'settlement',
        'message-status',
        'terminal-text',
    ],
)
def test_capture_exchange_refuses_missing_or_changed_evidence(field, value, requirement):
    path = CAPTURES / 'pd-neut-cwl_lbco-hrpt' / 'chatgpt.json'
    record = json.loads(path.read_text(encoding='utf-8'))
    assert_capture_exchange(record)
    key, _, nested = field.partition('.')
    if nested:
        record[key][nested] = value
    else:
        record[key] = value
    with pytest.raises(AssertionError, match=requirement):
        assert_capture_exchange(record)


@pytest.mark.parametrize('wrong', [2.4, '2.0', float('nan')], ids=['value', 'unit-type', 'nan'])
def test_report_comparison_refuses_a_bad_numeric_result(wrong):
    with pytest.raises(AssertionError, match='parity bound'):
        compare(
            {'parameter': {'value': 2.0, 'unit': 'angstrom'}},
            {'parameter': {'value': wrong, 'unit': 'angstrom'}},
        )


@pytest.mark.parametrize(
    ('field', 'change', 'refused'),
    [
        # The moves of 5C2, whose fit ends at the same place, and of PbSO4, which ends elsewhere.
        ('value', 0.052, False),
        ('value', 0.79, True),
        ('weighted_sum_of_squares', 2.8e-5, False),
        ('weighted_sum_of_squares', 1.08e-3, True),
    ],
)
def test_the_bound_of_a_recording_refuses_a_fit_that_ends_elsewhere(field, change, refused):
    recorded = {'value': 8.4808, 'su': 8.8e-5, 'weighted_sum_of_squares': 17139.86}
    step = change * (recorded['su'] if field == 'value' else recorded[field])
    moved = {**recorded, field: recorded[field] + step}
    if refused:
        with pytest.raises(AssertionError, match='end at the same place'):
            same_end(recorded, moved, 'fit')
    else:
        same_end(recorded, moved, 'fit')


def test_capture_binding_refuses_a_common_wrong_scope():
    case = 'pd-neut-cwl_lbco-hrpt'
    digest = fixture_digest(CASES / case / 'project')
    wrong = {
        'case': case,
        'fixture_digest': digest,
        'scope': {'experiments': ['other']},
        'givens': None,
        'anchors': [],
        'sequence_version': 1,
    }
    with pytest.raises(AssertionError, match='default start'):
        assert_canonical_call(wrong, case, digest)
