"""Compare the normalized offline provider captures in canonical units."""

import hashlib
import json
import math
import re
import shutil

import edi
import pytest

from tests.fixtures.assistant_sequence.oracles import CASES, FAMILIES, ROOT

CAPTURES = ROOT / 'tests/fixtures/assistant_sequence'
PROVIDERS = ('chatgpt', 'claude', 'copilot')
ADR = ROOT / 'docs/dev/adrs/0118-assistant-fitting-sequence-research-and-instructions.md'
INPUT_FIELDS = {'case', 'fixture_digest', 'scope', 'givens', 'anchors', 'sequence_version'}
FIT_OUTPUTS = {'analysis/results.csv', 'analysis/results_experiments.csv'}


def compare(expected, received):
    if isinstance(expected, dict):
        assert isinstance(received, dict) and expected.keys() == received.keys(), (
            'Each provider must return the same complete structured report'
        )
        for field in expected:
            compare(expected[field], received[field])
    elif isinstance(expected, list):
        assert isinstance(received, list) and len(expected) == len(received), (
            'A provider must preserve the order and number of report rows'
        )
        for left, right in zip(expected, received, strict=True):
            compare(left, right)
    elif type(expected) in {float, int}:
        assert (
            type(received) in {float, int}
            and math.isfinite(expected)
            and math.isfinite(received)
            and abs(expected - received) <= 1e-10 + 1e-8 * max(abs(expected), abs(received))
        ), 'Provider results must agree within the parity bound in canonical units'
    else:
        assert type(expected) is type(received) and expected == received, (
            'Provider results must preserve each unit, status, reason and identity'
        )


def fixture_digest(project):
    inventory = {}
    for file in project.rglob('*'):
        relative = file.relative_to(project).as_posix()
        if file.is_file() and relative not in FIT_OUTPUTS:
            inventory[relative] = hashlib.sha256(file.read_bytes()).hexdigest()
    encoded = json.dumps(inventory, separators=(',', ':'), sort_keys=True).encode()
    return hashlib.sha256(encoded).hexdigest()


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


def load_chatgpt_recording(case):
    source = CASES / case / 'project'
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
    assert all(
        isinstance(record.get(name), str) and record[name].strip()
        for name in ('edi_revision', 'crysta_revision', 'runtime_pin', 'instruction_digest')
    ), 'The capture must retain both revisions, the runtime pin and the instruction digest'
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
    return arguments, report, table


def test_capture_manifest_accounts_for_every_prep_case_and_provider():
    manifest = json.loads((CAPTURES / 'capture-manifest.json').read_text(encoding='utf-8'))
    assert manifest.get('chatgpt') == {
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
    comparison = adr.partition('### 5. Comparison across providers')[2].partition('\n### ')[0]
    comparison = comparison.replace('*', '').replace('`', '')
    display = 'Claude' if provider == 'Claude' else r'(?:GitHub )?Copilot'
    table_row = rf'^\s*\|\s*{display}\s*\|\s*not yet captured\b'
    prose = (
        rf'\b(?:Claude and )?{display}(?: and (?:GitHub )?Copilot)?(?: recordings)?'
        r'\s*(?:are|is|:|—)\s*not yet captured\b'
    )
    assert re.search(rf'{table_row}|{prose}', comparison, re.IGNORECASE | re.MULTILINE), (
        f'ADR-0118 must record {provider} as not yet captured in the provider comparison'
    )


@pytest.mark.parametrize('case', tuple(FAMILIES))
def test_chatgpt_recording_matches_inputs_and_engine_report(case, tmp_path):
    _, report, table = load_chatgpt_recording(case)
    source = CASES / case / 'project'
    target = tmp_path / 'project'
    shutil.copytree(source, target)
    observed = edi.Project.load(target).fit_sequence()
    assert observed['stages'] and observed['parameters'], (
        'The fresh engine witness must execute and return a scientific fit for this case'
    )
    assert observed.pop('table') == table, 'The captured table must match the fresh engine table'
    compare(observed, report)


@pytest.mark.parametrize('wrong', [2.4, '2.0', float('nan')], ids=['value', 'unit-type', 'nan'])
def test_report_comparison_refuses_a_bad_numeric_result(wrong):
    with pytest.raises(AssertionError, match='parity bound'):
        compare(
            {'parameter': {'value': 2.0, 'unit': 'angstrom'}},
            {'parameter': {'value': wrong, 'unit': 'angstrom'}},
        )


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
