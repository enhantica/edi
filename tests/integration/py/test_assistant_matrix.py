# SPDX-License-Identifier: BSD-3-Clause
"""Offline tests for the assistant matrix runner."""

import argparse
import json
import shutil
import subprocess
import sys

import pytest

from tests.fixtures import experiment_blocks
from tools import assistant_matrix as matrix


@pytest.fixture(autouse=True)
def fixed_examples(monkeypatch):
    monkeypatch.setattr(matrix, 'CASES', matrix.ROOT / 'tests/fixtures/projects')


CASE = 'pd-xray-cwl_pbso4-lab'
CELL = 'structures[pbso4].cell.length_a'
OFFSET = 'experiment.instrument.calib_twotheta_offset'
WIDTH = 'experiment.instrument_profile.broad_gauss_w'
LORENTZ_X = 'experiment.instrument_profile.broad_lorentz_x'
LORENTZ_Y = 'experiment.instrument_profile.broad_lorentz_y'
SCALE = 'experiment.linked_structures[pbso4].scale'


def group(name, *tried, held=(), **changes):
    """Return the row of a group that kept what it tried, but for what it held."""
    row = {
        'name': name,
        'scope': '',
        'status': 'reduced' if held else 'accepted',
        'reason': f'negative:{held[0]}' if held else '',
        'tried': list(tried),
        'accepted': [path for path in tried if path not in held],
        'retry_removed': list(held),
        'pair': None,
        'iterations': 3,
        'stopping_rule': 'chi_square_change',
        'chi_square_after': 2.97257,
    }
    if name.startswith('profile.'):
        row['intensities'] = 'structure'
    return row | changes


def undone(name, *tried, reason='objective_rose', **changes):
    return group(name, *tried, status='undone', accepted=[], reason=reason, **changes)


def report_of(*rows, reason='everything', held=(), free=None):
    """Return the report of a run with these rows; `free` are the parameters of its result."""
    kept = {path for row in rows for path in row['accepted']} - set(held)
    return {
        'family': 'powder_cw',
        'mode': 'single',
        'status': 'completed',
        'reason': reason,
        'project_restored': False,
        'reduced_chi_square': 2.97257,
        'stages': list(rows),
        'fits': [
            {
                'stage': row['name'],
                'stage_index': place,
                'scope': '',
                'kind': 'first',
                'reason': row['reason'],
                'iterations': row['iterations'],
                'held': row['retry_removed'],
            }
            for place, row in enumerate(rows)
        ],
        'parameters': [{'path': path} for path in (sorted(kept) if free is None else free)],
        'held': [{'path': path, 'rule': 'negative', 'value': 0.0} for path in held],
        'warnings': [],
    }


def groups_and_everything():
    """Return the rows of a run without ticked boxes that held one width below zero."""
    return [
        group('profile.cell', CELL, OFFSET, WIDTH, SCALE),
        group('profile.shape', LORENTZ_X, LORENTZ_Y, SCALE, held=[LORENTZ_X]),
        group('structure.scale', SCALE),
        group('everything', CELL, OFFSET, WIDTH, LORENTZ_Y, SCALE),
    ]


@pytest.fixture
def fit():
    return report_of(*groups_and_everything(), held=[LORENTZ_X])


def problems_with(report):
    return matrix.sequence_problems(CASE, report)


def test_a_run_through_the_groups_passes_and_their_order_counts(fit):
    assert problems_with(fit) == [], 'The groups in their order and the fit of everything pass'
    first, second, *rest = groups_and_everything()
    turned = report_of(rest[0], second, first, rest[0], second, first, rest[1], held=[LORENTZ_X])
    assert any('the groups came twice' in problem for problem in problems_with(turned)), (
        'The groups must come in their order'
    )


def test_a_run_that_kept_nothing_does_not_pass():
    report = report_of(undone('first_fit', CELL, WIDTH, reason='missing_covariance'))
    report |= {'status': 'handed_back', 'reason': 'missing_covariance', 'project_restored': True}
    assert problems_with(report), 'An example that Auto fit cannot fit is a problem'


@pytest.mark.parametrize('free', [LORENTZ_X, 'experiment.absorption.mu_r'])
def test_a_free_term_of_the_result_was_kept_by_a_row(fit, free):
    # One was only held, the other is in no row at all.
    fit['parameters'].append({'path': free})
    assert any(free in problem for problem in problems_with(fit)), (
        'The report names the term that no fit gave'
    )


REASONS = {
    'first_fit': [group('first_fit', CELL, WIDTH)],
    'everything': [group('profile.cell', CELL, WIDTH), group('everything', CELL, WIDTH)],
    'groups': [group('profile.cell', CELL, WIDTH), undone('everything', CELL, WIDTH)],
    'ticked_groups': [undone('first_fit', CELL, WIDTH), group('profile.cell', CELL, WIDTH)],
}


@pytest.mark.parametrize('said', REASONS)
@pytest.mark.parametrize('ran', REASONS)
def test_the_reason_of_a_run_agrees_with_its_rows(ran, said):
    problems = problems_with(report_of(*REASONS[ran], reason=said))
    if said == ran:
        assert problems == [], 'The reason says what the rows show'
    else:
        assert any('reason' in problem and said in problem for problem in problems), (
            'A reason that the rows do not show is a problem'
        )


WHOLE = ('profile.cell', CELL, WIDTH)
FIRST = group('profile.cell', CELL, part=1)
SECOND = group('profile.cell', WIDTH, part=2)
HALVES = {
    'both': ([undone(*WHOLE, reason='group_split; objective_rose'), FIRST, SECOND], True),
    'second-undone': (
        [
            undone(*WHOLE, reason='group_split; objective_rose'),
            FIRST,
            undone('profile.cell', WIDTH, part=2),
        ],
        True,
    ),
    'only-one': ([undone(*WHOLE, reason='group_split; objective_rose'), FIRST], False),
    'no-whole': ([FIRST, SECOND], False),
    'whole-kept': ([group(*WHOLE), FIRST, SECOND], False),
}


@pytest.mark.parametrize('name', HALVES)
def test_the_halves_of_a_group_follow_its_undone_whole(name):
    rows, right = HALVES[name]
    kept = [path for row in rows for path in row['accepted']]
    problems = problems_with(report_of(*rows, group('everything', *dict.fromkeys(kept))))
    if right:
        assert problems == [], 'A group that failed is fitted again in its two halves'
    else:
        assert any('profile.cell' in problem and 'hal' in problem for problem in problems), (
            'The report names the group whose halves are wrong'
        )


def test_a_hold_names_a_term_that_was_free_in_its_fit(fit):
    row = fit['stages'][1]
    row.update(retry_removed=[LORENTZ_X, 'experiment.absorption.mu_r'])
    fit['held'].append({'path': 'experiment.absorption.mu_r', 'rule': 'negative', 'value': 0.0})
    assert any('absorption.mu_r' in problem for problem in problems_with(fit)), (
        'A fit cannot hold what it did not have free'
    )


def test_a_group_may_hold_what_an_earlier_group_kept():
    # The later groups of the profile keep the terms of the earlier ones free.
    rows = [
        group('profile.cell', CELL, WIDTH, SCALE),
        group('profile.shape', LORENTZ_Y, SCALE, held=[WIDTH]),
        group('everything', CELL, LORENTZ_Y, SCALE),
    ]
    assert problems_with(report_of(*rows, held=[WIDTH])) == [], 'It was free in that fit'


def test_closing_message_must_give_the_result_and_tools_must_complete(fit):
    call = {
        'tool': 'run_fit_sequence',
        'status': 'completed',
        'success': True,
        'arguments': {},
        'reply': {'status': 'done', 'adopted': True},
    }
    transcript = [{'kind': 'assistant', 'text': 'Reduced chi-square was **2.973**.'}]
    assert matrix.compliance(CASE, [call], transcript, fit) == [], (
        'One completed fit and a closing message with its objective satisfy the policy'
    )
    assert matrix.compliance(CASE, [call, call], transcript, fit), (
        'A duplicate standard-fit call must fail the one-sequence requirement'
    )
    transcript[-1]['text'] = 'Reduced chi-square was 1.16.'
    assert matrix.compliance(CASE, [call], transcript, fit), (
        'The closing message must quote the objective that the fit reached'
    )
    transcript[-1]['text'] = 'Reduced chi-square was 2.973.'
    failed_call = {**call, 'tool': 'inspect_data', 'reply': {'status': 'unavailable'}}
    assert matrix.compliance(CASE, [call, failed_call], transcript, fit), (
        'An unavailable tool reply must fail the completed-tools requirement'
    )
    assert matrix.compliance(
        CASE, [call, {**failed_call, 'reply': {}, 'success': False}], transcript, fit
    ), 'An explicitly unsuccessful tool call must fail even with an empty reply'
    for tool in ('set_parameters', 'edit_relation', 'estimate_background'):
        assert any(
            tool in problem
            for problem in matrix.compliance(CASE, [{**call, 'tool': tool}, call], transcript, fit)
        ), 'A manual fit action must be identified as a policy violation'
    save = {**call, 'tool': 'save_project'}
    assert matrix.compliance(CASE, [call, save], transcript, fit) == [], (
        'One explicit project save after the completed fit is admissible'
    )
    assert matrix.compliance(CASE, [save, call], transcript, fit), (
        'A save issued before the completed fit must fail the ordering rule'
    )
    assert matrix.compliance(CASE, [call, save, save], transcript, fit), (
        'A repeated save must fail the one-save rule'
    )


@pytest.fixture(scope='module')
def beer_report():
    return matrix.load(matrix.CAPTURES / matrix.BEER_CASE / 'chatgpt.json', {})['report']


@pytest.fixture(scope='module')
def beer_parameter_catalogue():
    return matrix.load(matrix.ROOT / 'tests/fixtures/cwl_family/beer-fullprof.json', {})


@pytest.fixture(scope='module')
def beer_objective(beer_parameter_catalogue):
    oracles = matrix.reference_oracles()
    # FullProf's full-fit.out gives unweighted Chi2 for each bank; W_PAT checks the inputs.
    banks = [(1.0, print_half_step, rows) for _, print_half_step, rows in oracles.beer_banks()]
    return oracles.reduced_reference(banks, beer_parameter_catalogue['n_free'])


def beer_report_at(report, objective):
    ratio = objective / report['reduced_chi_square']
    return {
        **report,
        'weighted_sum_of_squares': ratio * report['weighted_sum_of_squares'],
        'reduced_chi_square': objective,
        'banks': [{**bank, 'chi_square': ratio * bank['chi_square']} for bank in report['banks']],
    }


def test_beer_requires_the_unweighted_fullprof_objective(beer_report, beer_parameter_catalogue):
    numbers = matrix.compare(matrix.BEER_CASE, beer_report)
    assert not numbers['failed'], (
        'The recorded lower BEER fit must pass on the matched observations and weights'
    )
    evidence = numbers['below_reference']
    assert evidence['observation_count'] == dict.fromkeys(
        ('edi', 'fullprof'), beer_report['n_points']
    ), 'The comparison must disclose the same total observation count for both programs'
    assert evidence['free_parameter_count'] == {
        'edi': beer_report['n_free'],
        'fullprof': beer_parameter_catalogue['n_free'],
    }, 'The receipt must disclose the independently sourced FullProf free-parameter count'
    assert (
        evidence['reduced_chi_square']['edi']
        < evidence['reduced_chi_square']['accepted_interval'][0]
    ), 'The lower-objective receipt must place the fit below the comparison interval'
    for row in beer_report['banks']:
        bank = evidence['banks'][row['name']]
        assert bank['fullprof'] == bank['edi'], (
            'Each bank must disclose identical observations and weights in both programs'
        )
        assert bank['edi']['count'] == row['n_points'], (
            'Each bank receipt must account for the observations declared in the fit report'
        )
        assert len(bank['edi']['mask_sha256']) == 64, (
            'Each bank receipt must include a SHA-256 identity for the observation mask'
        )
        assert bank['observations_and_uncertainties_match'], (
            'The selected observations and uncertainties must match the independent reference'
        )
    assert set(evidence['parameters']) == {row['name'] for row in beer_report['parameters']}, (
        'The lower-objective receipt must include every fitted parameter'
    )
    for changed in (
        {'n_points': beer_report['n_points'] + 1},
        {'n_free': beer_parameter_catalogue['n_free'] - 1},
        {
            'banks': [
                {**bank, 'n_points': bank['n_points'] + shift}
                for bank, shift in zip(beer_report['banks'], (-1, 1), strict=True)
            ],
        },
        {'weighted_sum_of_squares': 2 * beer_report['weighted_sum_of_squares']},
        {
            'weighted_sum_of_squares': 0.5 * beer_report['weighted_sum_of_squares'],
            'reduced_chi_square': 0.5 * beer_report['reduced_chi_square'],
        },
        {'reduced_chi_square': 0},
        {'reduced_chi_square': float('nan')},
    ):
        assert matrix.compare(matrix.BEER_CASE, {**beer_report, **changed})['failed'], (
            'Population drift or an objective inconsistent with the bank sums must fail'
        )


def test_beer_enforces_the_unweighted_fullprof_upper_bound(beer_report, beer_objective):
    upper = 1.01 * beer_objective.upper
    boundary = beer_report_at(beer_report, upper)
    boundary_numbers = matrix.compare(matrix.BEER_CASE, boundary)
    assert not boundary_numbers['failed'], (
        'The widened FullProf upper bound is included in the comparison'
    )
    assert 'below_reference' not in boundary_numbers, (
        'A fit at the upper boundary must not be labelled below the interval'
    )
    high = beer_report_at(beer_report, upper + 0.0001)
    assert any(
        'above' in problem for problem in matrix.compare(matrix.BEER_CASE, high)['failed']
    ), 'A comparable objective above the widened FullProf interval must fail'


def change_beer_input(target, original, replacement, reason):
    text = target.read_text(encoding='utf-8')
    assert text.count(original) == 1, 'The published input has one target mask row or weight'
    changed = text.replace(original, replacement, 1)
    if reason == 'observations':
        before = experiment_blocks.unpack(text.encode())
        after = experiment_blocks.unpack(changed.encode())
        assert before.keys() == after.keys(), 'The changed mask retains the original BEER bank IDs'
        assert before['expt_s2'] == after['expt_s2'], (
            'The negative control leaves the S2 bank bytes intact'
        )
        assert before['expt_n2'] != after['expt_n2'], 'The negative control changes the N2 mask'
    target.write_text(changed, encoding='utf-8')


@pytest.mark.parametrize(
    ('relative', 'original', 'replacement', 'reason'),
    [
        (
            'experiments/beer.edi',
            '3 40221.938961890162 40221.938961890162',
            '3 40253.792848282996 40253.792848282996',
            'observations',
        ),
        ('analysis/analysis.edi', 'expt_n2 0.5', 'expt_n2 0.75', 'weights'),
    ],
    ids=['different-mask-same-count', 'different-weight'],
)
def test_beer_rejects_a_lower_objective_on_different_inputs(
    tmp_path, monkeypatch, beer_report, relative, original, replacement, reason
):
    checkout_cases = matrix.CASES
    expected_inputs = matrix.fixture_hashes(matrix.BEER_CASE)
    example = tmp_path / matrix.BEER_CASE
    shutil.copytree(matrix.CASES / matrix.BEER_CASE, example)
    change_beer_input(example / 'project' / relative, original, replacement, reason)
    monkeypatch.setattr(matrix, 'CASES', tmp_path)
    numbers = matrix.compare(matrix.BEER_CASE, beer_report)
    assert any(reason in problem for problem in numbers['failed']), (
        'An equal count or lower objective must never hide a changed BEER input'
    )
    assert 'below_reference' not in numbers, (
        'A change in the reference inputs must suppress lower-objective admission'
    )

    oracles = matrix.reference_oracles()
    alternate_banks = {}
    oracles.beer_project_problems(
        example / 'project', oracles.beer_reference_banks(), evidence=alternate_banks
    )
    assert all(
        bank['edi']['count'] == bank['fullprof']['count'] for bank in alternate_banks.values()
    ), 'The negative control must preserve the observation count while changing the inputs'
    alternate_inputs = {
        name: matrix.hashlib.sha256((example / 'project' / name).read_bytes()).hexdigest()
        for name in expected_inputs
    }
    monkeypatch.setattr(matrix, 'CASES', checkout_cases)
    monkeypatch.setattr(matrix, 'provenance_problems', lambda *_args: [])
    monkeypatch.setattr(matrix, 'compliance', lambda *_args: [])
    call = {'tool': 'run_fit_sequence', 'arguments': {}, 'reply': {'report': beer_report}}
    monkeypatch.setattr(matrix, 'tool_calls', lambda *_args: [call])
    (tmp_path / 'project-inputs.json').write_text(json.dumps(expected_inputs))
    record = tmp_path / 'record.json'
    args = argparse.Namespace(judge=False)
    record.write_text(json.dumps({'outcome': 'ended', 'project_inputs': expected_inputs}))
    assert matrix.check_run(matrix.BEER_CASE, tmp_path, 0, args, show=False)['green'], (
        'The exact copied project input set must admit the recorded lower fit'
    )
    record.write_text(json.dumps({'outcome': 'ended', 'project_inputs': alternate_inputs}))
    row = matrix.check_run(matrix.BEER_CASE, tmp_path, 0, args, show=False)
    assert not row['green'] and not row['numbers']['failed'], (
        'A copy with different inputs must fail despite otherwise acceptable fit values'
    )
    assert 'below_reference' not in row['numbers'], (
        'A copy with different inputs must not receive the lower-objective receipt'
    )
    assert 'copied project inputs differ from the matrix checkout' in row['compliance'], (
        'The row must identify the copied-input mismatch as the compliance failure'
    )


def test_beer_lower_objective_still_checks_every_parameter(
    beer_report, beer_objective, beer_parameter_catalogue
):
    first, *rest = beer_report['parameters']
    changed = {**first, 'value': 2 * first['value']}
    numbers = matrix.compare(matrix.BEER_CASE, {**beer_report, 'parameters': [changed, *rest]})
    assert not numbers['failed'], 'A finite difference at the lower comparable fit is a question'
    (question,) = numbers['reference_questions']
    expected, tolerance = beer_parameter_catalogue['parameters'][first['name']]
    assert numbers['below_reference']['parameters'][first['name']] == {
        'edi': changed['value'],
        'fullprof': expected,
        'absolute_limit': tolerance,
        'reference_question': question,
    }, 'The lower-fit receipt must retain both reference and fitted parameter values'
    observed_objective = beer_report['reduced_chi_square']
    reference_objective = beer_objective.value
    assert all(
        value in question
        for value in (
            matrix.BEER_CASE,
            first['name'],
            f'edi {changed["value"]}, FullProf {expected}',
            f'reduced chi-square edi {observed_objective:.6g}, FullProf {reference_objective:.6g}',
        )
    ), 'The reference question must identify the case, parameter, values and objectives'
    numbers = matrix.compare(matrix.BEER_CASE, {**beer_report, 'parameters': rest})
    assert numbers['failed'] and not numbers['reference_questions'], (
        'A missing reference direction must fail even at a lower objective'
    )
    higher = beer_report_at(beer_report, reference_objective + 0.0001)
    assert not matrix.compare(matrix.BEER_CASE, higher)['failed'], (
        'A comparable objective within the widened FullProf interval must pass'
    )
    numbers = matrix.compare(matrix.BEER_CASE, {**higher, 'parameters': [changed, *rest]})
    assert any(first['name'] in problem for problem in numbers['failed']), (
        'An out-of-limit parameter must fail at a higher objective within the interval'
    )
    assert not numbers['reference_questions'], (
        'The higher comparable objective must not turn a parameter failure into a question'
    )


def test_lower_comparable_objective_waives_only_present_fitted_values(monkeypatch, tmp_path):
    monkeypatch.setattr(matrix, 'CASES', tmp_path)
    example = tmp_path / CASE
    example.mkdir()

    def spec(value, tolerance):
        return {'kind': 'reference', 'value': value, 'tol_abs': tolerance}

    expected = {
        'schema': 1,
        'quantities': {
            'n_free': spec(33, 0),
            'rwp': spec(0.084, 0.001),
            'param.cell_length_c.value': spec(6.96026, 0.00015),
        },
    }
    (example / 'expected.json').write_text(json.dumps(expected), encoding='utf-8')
    report = {
        'n_free': 33,
        'n_points': 5799,
        'rwp': 0.084,
        'reduced_chi_square': 2.97257,
        'parameters': [{'name': 'pbso4.cell.length_c', 'value': 6.96050}],
    }
    numbers = matrix.compare(CASE, report)
    assert not numbers['failed'], (
        'The lower comparable PbSO4 fit must admit a finite parameter reference question'
    )
    (question,) = numbers['reference_questions']
    assert all(
        field in question for field in (CASE, 'param.cell_length_c.value', '6.9605', '6.96026')
    ), 'An out-of-limit fitted value must identify its case, parameter and both values'
    reference = matrix.lower_objective_limit(CASE, report, 33, [])
    assert reference is not None, 'The PbSO4 run must have a comparable FullProf objective'
    assert f'reduced chi-square edi 2.97257, FullProf {reference:.6g}' in question, (
        'The reference question must include both objectives'
    )
    higher = matrix.compare(CASE, {**report, 'reduced_chi_square': reference + 0.0001})
    assert higher['failed'] == ['param.cell_length_c.value 6.9605 vs 6.96026'], (
        'An out-of-limit parameter must fail at a higher objective within the interval'
    )
    assert matrix.compare(CASE, {**report, 'parameters': []})['failed'] == [
        'param.cell_length_c.value: missing reference quantity',
    ], 'An absent reference-mapped parameter must fail even at a lower objective'
    for changed in ({'n_free': 32}, {'n_points': 5800}, {'reduced_chi_square': 2.5}, {'rwp': 0.1}):
        assert matrix.compare(CASE, {**report, **changed})['failed'], (
            'The PbSO4 exception must preserve the independent population and residual checks'
        )


def test_lab6_reference_accounts_for_the_held_wavelength(monkeypatch, tmp_path):
    case = 'pd-neut-cwl_lab6-11b-echidna_tch-fcj'
    original = matrix.CASES / case
    example = tmp_path / case
    shutil.copytree(original / 'project', example / 'project')
    # The FullProf ECH0030684 summary counts 17 fitted directions, including Lambda1.
    # This checker control models a report with an unanchored wavelength.
    reference = {
        'n_free': {'kind': 'reference', 'value': 17, 'tol_abs': 0},
        'param.setup_wavelength.value': {
            'kind': 'reference',
            'value': 1.622536,
            'tol_abs': 0.000044,
        },
    }
    (example / 'expected.json').write_text(
        json.dumps({'schema': 1, 'quantities': reference}), encoding='utf-8'
    )
    monkeypatch.setattr(matrix, 'CASES', tmp_path)
    held = {'path': 'experiment.instrument.setup_wavelength', 'rule': 'wavelength:no_anchor'}
    report = {'n_free': 16, 'held': [held]}
    count_difference = 'n_free 16 vs 17'
    assert matrix.compare(case, report)['failed'] == [count_difference], (
        'The fixed input wavelength agrees with FullProf and the original count difference remains'
    )
    assert matrix.compare(case, {**report, 'n_free': 15})['failed'] == ['n_free 15 vs 17'], (
        'A held wavelength leaves the full deficit visible when another direction is missing'
    )
    assert set(matrix.compare(case, {**report, 'held': []})['failed']) == {
        count_difference,
        'param.setup_wavelength.value: missing reference quantity',
    }, 'An absent hold leaves both the raw count difference and a missing wavelength value'
    assert matrix.compare(case, {**report, 'held': [held, held]})['failed'] == [
        count_difference
    ], 'Repeating a held wavelength leaves the same count discrepancy'

    (experiment,) = (example / 'project/experiments').glob('*.edi')
    text = experiment.read_text(encoding='utf-8')
    changed = text.replace(
        '_instrument.setup_wavelength 1.622536()', '_instrument.setup_wavelength 1.623'
    )
    assert changed != text, 'The fixture must change the fixed wavelength outside its tolerance'
    experiment.write_text(changed, encoding='utf-8')
    assert set(matrix.compare(case, report)['failed']) == {
        count_difference,
        'param.setup_wavelength.value 1.623 vs 1.622536',
    }, 'The checker compares the fixed input wavelength and preserves the raw count difference'


def row(case, mode, verdict='pass'):
    return {
        'case': case,
        'mode': mode,
        'green': True,
        'outcome': 'ended',
        'sequence': 'completed',
        'reduced_chi_square': 1.5,
        'fit_inputs': {},
        'fit_report': {'reduced_chi_square': 1.5},
        'numbers': {'failed': []},
        'compliance': [],
        'judge': {'verdict': verdict},
        'seconds': 1,
    }


def test_pair_requires_both_modes_and_canonical_parity():
    on, off = row(CASE, 'on'), row(CASE, 'off')
    off['fit_report']['values'] = {'path': 1e-9}
    on['fit_report']['values'] = {'path': 1.05e-9}
    assert matrix.agreement([on, off], [CASE], ['on', 'off'], release=True) == {CASE: 'yes'}, (
        'A release pair with matching fit evidence must pass mode agreement'
    )
    off['fit_report']['values'] = {'path': 2e-9}
    assert matrix.agreement([on, off], [CASE], ['on', 'off'], release=True) == {CASE: 'no'}, (
        'A release pair with different canonical results must fail agreement'
    )
    assert matrix.agreement([on], [CASE], ['on'], release=True) == {CASE: 'incomplete'}, (
        'A release without the opposite mode must remain incomplete'
    )


def test_scan_pair_compares_the_published_file_counts():
    case = 'pd-neut-cwl_cosio-d20_scan-3f'
    scan = {'outcome': 'success', 'files': 3, 'fitted': 3, 'converged': 3, 'failed': 0}
    on = {**row(case, 'on'), 'sequence': '—', 'fit_report': {}, 'scan': scan}
    off = {**on, 'mode': 'off', 'scan': dict(scan)}
    assert matrix.agreement([on, off], [case], ['on', 'off'], release=True) == {case: 'yes'}, (
        'ADR-0124: scan mode parity compares the reported counts without a staged fit report'
    )
    off['scan'].update(converged=2)
    assert matrix.agreement([on, off], [case], ['on', 'off'], release=True) == {case: 'no'}, (
        'ADR-0124: scan mode parity must reject different convergence counts'
    )
    del off['scan']
    assert matrix.agreement([on, off], [case], ['on', 'off'], release=True) == {case: 'no'}, (
        'ADR-0124: a missing scan report cannot count as a matching result'
    )


@pytest.mark.parametrize(
    ('extra', 'judge_verdict', 'disagree', 'exit_code'),
    [
        ([], 'pass', False, 0),
        ([], 'not run', False, 1),
        ([], 'pass', True, 1),
        (['--examples', CASE], 'not run', False, 0),
    ],
)
def test_main_enforces_release_pair_and_judge(
    monkeypatch, tmp_path, extra, judge_verdict, disagree, exit_code
):
    app = tmp_path / 'app'
    app.touch()
    monkeypatch.setattr(
        sys, 'argv', ['matrix', '--approve', '--app', str(app), '--output', str(tmp_path), *extra]
    )
    monkeypatch.setattr(matrix, 'examples', lambda chosen: [CASE] if chosen else [CASE, 'other'])
    monkeypatch.setattr(matrix, 'require_current_app', lambda _app: None)
    monkeypatch.setattr(matrix, 'run_app', lambda *_args, **_kwargs: 0)

    def checked(case, _out, _code, args, *, show):
        assert args.judge == (not extra), (
            'The default release requires judging and a scoped example uses the requested mode'
        )
        result = row(case, 'on' if show else 'off', judge_verdict)
        if disagree and show:
            result['fit_report']['reduced_chi_square'] = 1.6
        return result

    monkeypatch.setattr(matrix, 'check_run', checked)
    assert matrix.main() == exit_code, (
        'The matrix exit code must reflect release agreement and judge completion'
    )


def test_stale_app_is_refused_before_capture(monkeypatch, tmp_path):
    monkeypatch.setattr(matrix, 'edi_revision', lambda: 'a' * 40)
    monkeypatch.setattr(
        subprocess,
        'run',
        lambda *_args, **_kwargs: subprocess.CompletedProcess(
            'app', 0, stdout='b' * 40 + '\n', stderr=''
        ),
    )
    with pytest.raises(SystemExit, match='does not match this checkout'):
        matrix.require_current_app(tmp_path / 'app')


def test_release_cannot_request_only_one_mode(monkeypatch, tmp_path, capsys):
    app = tmp_path / 'app'
    app.touch()
    monkeypatch.setattr(
        sys,
        'argv',
        ['matrix', '--approve', '--app', str(app), '--output', str(tmp_path), '--modes', 'off'],
    )
    with pytest.raises(SystemExit) as stopped:
        matrix.matrix_options()
    assert stopped.value.code == 2, (
        'A release that omits one Show actions mode must refuse at argument parsing'
    )
    assert 'requires both Show actions modes' in capsys.readouterr().err, (
        'The release refusal must tell the operator that both modes are required'
    )


def test_recordings_require_the_approved_model(monkeypatch, tmp_path, capsys):
    app = tmp_path / 'app'
    app.touch()
    monkeypatch.setattr(
        sys,
        'argv',
        [
            'matrix',
            '--approve',
            '--capture',
            '--app',
            str(app),
            '--output',
            str(tmp_path),
            '--model',
            'gpt-6-luna',
        ],
    )
    with pytest.raises(SystemExit) as stopped:
        matrix.matrix_options()
    assert stopped.value.code == 2, (
        'A recording with an unapproved model must refuse at argument parsing'
    )
    assert 'recordings require GPT-6.2 Sol at medium effort' in capsys.readouterr().err, (
        'The recording refusal must identify the approved model and effort'
    )


@pytest.mark.parametrize(
    ('returncode', 'reply', 'verdict'),
    [
        (0, '{"pass": true}', 'pass'),
        (0, '{"pass": false}', 'fail'),
        (0, '{"pass": "false"}', 'unavailable'),
        (1, '{"pass": true}', 'unavailable'),
    ],
)
def test_judge_requires_a_successful_process_and_boolean(monkeypatch, returncode, reply, verdict):
    monkeypatch.setattr(matrix, 'codex_executable', lambda: 'codex')
    monkeypatch.setattr(
        subprocess,
        'run',
        lambda *_args, **_kwargs: subprocess.CompletedProcess(
            'codex',
            returncode,
            stdout=reply,
            stderr='',
        ),
    )
    args = argparse.Namespace(model='gpt-6.2-sol', judge_effort='high')
    assert matrix.judge([], CASE, '', args)['verdict'] == verdict, (
        'A judge verdict needs both a successful process and a well-typed decision'
    )


def test_process_exit_is_part_of_each_row_verdict(monkeypatch, tmp_path):
    inputs = {'project.edi': 'a' * 64}
    (tmp_path / 'project-inputs.json').write_text(json.dumps(inputs))
    (tmp_path / 'record.json').write_text(
        json.dumps({'outcome': 'ended', 'project_inputs': inputs})
    )
    monkeypatch.setattr(matrix, 'fixture_hashes', lambda *_args: inputs)
    monkeypatch.setattr(matrix, 'compliance', lambda *_args: [])
    monkeypatch.setattr(matrix, 'provenance_problems', lambda *_args: [])
    monkeypatch.setattr(matrix, 'recording', lambda *_args, **_kwargs: {})
    report = {
        'status': 'completed',
        'reduced_chi_square': 1.5,
        'parameters': [],
    }
    native_call = {
        'tool': 'run_fit_sequence',
        'arguments': {},
        'reply': {'report': report},
    }
    monkeypatch.setattr(matrix, 'tool_calls', lambda _data: [native_call])
    monkeypatch.setattr(matrix, 'compare', lambda *_args: {'failed': []})
    args = argparse.Namespace(judge=False)
    assert matrix.check_run(CASE, tmp_path, 0, args, show=True)['green'], (
        'A successful app process and compliant fit must pass the matrix row'
    )
    assert not matrix.check_run(CASE, tmp_path, 124, args, show=True)['green'], (
        'An app process timeout must fail the row despite otherwise good evidence'
    )


def test_capture_rejects_runtime_or_model_drift(monkeypatch):
    revision = 'a' * 40
    monkeypatch.setattr(matrix, 'edi_revision', lambda: revision)
    monkeypatch.setattr(matrix, 'runtime_pin', lambda: 'codex 0.172.0')
    record = {
        'edi_revision': revision,
        'model': 'gpt-6.2-sol',
        'effort': 'medium',
        'submitted_prompt': 'Fit this project.',
    }
    data = (matrix.ROOT / 'data/assistant/instructions.md').read_bytes()
    exchange = {
        'build': revision,
        'instructions_sha256': matrix.hashlib.sha256(
            data.replace(b'{{build_commit}}', revision.encode())
        ).hexdigest(),
        'runtime': {'version': 'codex-app-server 0.172.0', 'sha256': 'b' * 64},
        'model': record['model'],
        'effort': record['effort'],
        'submitted_prompt': record['submitted_prompt'],
        'assistant_terminal': {
            'status': 'completed',
            'native_settlement': 'settled',
            'message_status': 'completed',
            'text': 'The fit completed.',
        },
    }
    assert matrix.provenance_problems(record, exchange) == [], (
        'A capture bound to the approved model and runtime provenance must pass'
    )
    exchange['model'] = 'default-model'
    exchange['runtime']['version'] = 'codex-cli 0.1.0'
    assert len(matrix.provenance_problems(record, exchange)) == 2, (
        'The provenance gate must report both the model and runtime drift'
    )


def test_objective_change_uses_the_reported_destination():
    message = 'The reduced χ² fell from **241.50 to 1.958**.'
    assert matrix.reports_objective(message, 1.9578), (
        'The objective named as the destination must count as the reported result'
    )
    assert not matrix.reports_objective(message, 241.50), (
        'The starting objective must not count as the reported destination'
    )


def test_capture_checks_native_completion_of_the_current_projected_row():
    visible = {
        'id': 'message',
        'kind': 'assistant',
        'status': 'in_progress',
        'text': 'Fit finished.',
    }
    native = {**visible, 'status': 'completed'}
    work = {
        'scope_coverage': {
            'turns': [
                {
                    'attempt_id': 'current',
                    'terminal': {'state': 'observed', 'value': 'completed'},
                    'native_settlement': 'settled',
                }
            ]
        },
        'history_evidence': [
            {
                'row_id': 'message',
                'attempt_id': {'state': 'observed', 'value': 'current'},
                'row': native,
            }
        ],
    }
    assert (
        matrix.capture_exchange({}, work, [visible])['assistant_terminal']['message_status']
        == 'completed'
    ), 'The visible row must be marked complete when it matches the settled native row'
    native['text'] = 'Different text.'
    assert (
        matrix.capture_exchange({}, work, [visible])['assistant_terminal']['message_status']
        == 'in_progress'
    ), 'Native completion with different text must not complete the visible row'
    native['text'] = visible['text']
    work['history_evidence'][0]['attempt_id']['value'] = 'previous'
    assert (
        matrix.capture_exchange({}, work, [visible])['assistant_terminal']['message_status']
        == 'in_progress'
    ), 'A completed row from an older attempt must not complete the current row'
