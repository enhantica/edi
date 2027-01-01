"""The rule for a fit that ends elsewhere in a flat valley on another machine."""

import json
import re
from pathlib import Path

import pytest

from tests.fixtures.flat_ends import chi_square_limit, flat_end
from tests.fixtures.tutorial_cases.pins import compare_regression_pin

ROOT = Path(__file__).resolve().parents[3]
PROJECTS = ROOT / 'tests/fixtures/projects'
CASES = sorted(path.stem for path in (ROOT / 'tests/fixtures/flat_ends').glob('*.json'))


def pinned(case):
    return json.loads((PROJECTS / case / 'expected.json').read_text(encoding='utf-8'))[
        'quantities'
    ]


def recorded(case):
    path = ROOT / 'tests/fixtures/flat_ends' / f'{case}.json'
    return json.loads(path.read_text(encoding='utf-8'))


def result(case):
    """What the fit of the pins reported, as a machine report gives it."""
    values = {f'param.{name}.value': row[0] for name, row in recorded(case)['values'].items()}
    return {**{name: row['value'] for name, row in pinned(case).items()}, **values}


@pytest.mark.parametrize('case', CASES)
@pytest.mark.parametrize('sign', [-1, 1])
def test_another_end_of_the_valley_is_accepted(case, sign):
    limits, actual = flat_end(case, pinned(case)), result(case)
    compare_regression_pin(actual, limits)
    actual['iterations'] = 2 * recorded(case)['most_iterations']
    actual['reduced_chi_square'] *= 1 + sign * 0.9 * chi_square_limit(recorded(case))
    for name, (value, uncertainty) in recorded(case)['values'].items():
        moved = 0.9 if abs(value) >= 2 * uncertainty else 3
        actual[f'param.{name}.value'] += sign * moved * uncertainty
    compare_regression_pin(actual, limits)


@pytest.mark.parametrize('case', CASES)
@pytest.mark.parametrize('sign', [-1, 1])
def test_a_wrong_result_is_still_refused(case, sign):
    limits = flat_end(case, pinned(case))
    determined = [
        (name, uncertainty)
        for name, (value, uncertainty) in recorded(case)['values'].items()
        if abs(value) >= 2 * uncertainty
    ]
    assert len(determined) > pinned(case)['n_free']['value'] / 2, (
        'The data determine most of the values, and each of them is compared'
    )
    chi_square = pinned(case)['reduced_chi_square']['value']
    planted = [(f'param.{name}.value', 1.1 * uncertainty) for name, uncertainty in determined]
    planted += [
        ('reduced_chi_square', 1.1 * chi_square_limit(recorded(case)) * chi_square),
        ('n_free', 1),
    ]
    for name, shift in planted:
        actual = result(case)
        actual[name] += sign * shift
        with pytest.raises(AssertionError, match='agrees with its labelled regression pin'):
            compare_regression_pin(actual, limits)


@pytest.mark.parametrize('case', CASES)
def test_more_than_twice_the_iterations_seen_are_refused(case):
    actual = result(case)
    actual['iterations'] = 2 * recorded(case)['most_iterations'] + 1
    with pytest.raises(AssertionError, match='agrees with its labelled regression pin'):
        compare_regression_pin(actual, flat_end(case, pinned(case)))


@pytest.mark.parametrize('case', CASES)
def test_the_stopping_rule_is_the_one_of_the_project(case):
    text = (PROJECTS / case / 'project/analysis/analysis.edi').read_text(encoding='utf-8')
    for name, usual in (('chi_square_tolerance', 1e-4), ('max_iterations', 50)):
        own = re.search(rf'(?m)^_minimizer\.{name} (\S+)$', text)
        assert recorded(case)[name] == (float(own[1]) if own else usual), (
            f'The limit on the chi-square follows from the {name} the fit has'
        )


def planted(folder, **changes):
    """A flat end of a made-up project with one value, changed as the case needs."""
    record = {
        'reason': 'Six starts were fitted.',
        'chi_square_tolerance': 1e-4,
        'max_iterations': 50,
        'starts': 6,
        'spread': 0.0004,
        'largest_move_su': 0.3,
        'most_iterations': 9,
        'values': {'cell.length_a': [5.0, 0.001]},
        **changes,
    }
    record = {name: value for name, value in record.items() if value is not None}
    (folder / 'planted.json').write_text(json.dumps(record), encoding='utf-8')
    return record


def pin(value, kind='regression-pin'):
    return {'value': value, 'kind': kind, 'tol_abs': 1e-6, 'tol_rel': None}


@pytest.mark.parametrize(
    ('changes', 'limit'),
    [
        ({'max_iterations': 10}, 0.001),
        ({}, 0.002),
        ({'max_iterations': 200, 'spread': 0.01}, 0.005),
    ],
    ids=['stopping-rule', 'measured-spread', 'widest'],
)
def test_the_smallest_limit_on_the_chi_square_holds(tmp_path, changes, limit):
    record = planted(tmp_path, **changes)
    assert chi_square_limit(record) == pytest.approx(limit), 'The smallest of the three is used'
    limits = flat_end('planted', {'reduced_chi_square': pin(2.0)}, tmp_path)
    actual = {'reduced_chi_square': 2.0 * (1 + 0.9 * limit), 'param.cell.length_a.value': 5.0}
    compare_regression_pin(actual, limits)
    actual['reduced_chi_square'] = 2.0 * (1 + 1.1 * limit)
    with pytest.raises(AssertionError, match='agrees with its labelled regression pin'):
        compare_regression_pin(actual, limits)


@pytest.mark.parametrize(
    ('quantities', 'sentence'),
    [
        ({'reduced_chi_square': pin(2.0, 'reference')}, 'value of another program: reduced_chi'),
        ({'iterations': pin(4, 'reference')}, 'value of another program: iterations'),
        ({'param.cell.length_a.value': pin(5.0, 'reference')}, 'already pinned: param.cell'),
        ({'param.cell.length_a.value': pin(5.0)}, 'already pinned: param.cell'),
    ],
    ids=['their-chi-square', 'their-iterations', 'their-value', 'own-value'],
)
def test_a_value_with_its_own_limits_is_not_replaced(tmp_path, quantities, sentence):
    planted(tmp_path)
    with pytest.raises(AssertionError, match=f'does not replace .*{sentence}'):
        flat_end('planted', {'reduced_chi_square': pin(2.0), **quantities}, tmp_path)


@pytest.mark.parametrize(
    ('changes', 'sentence'),
    [
        ({'reason': ' '}, 'says how it was measured'),
        ({'starts': None}, 'no number for starts'),
        ({'spread': None}, 'no number for spread'),
        ({'largest_move_su': None}, 'no number for largest_move_su'),
        ({'most_iterations': None}, 'no number for most_iterations'),
        ({'starts': 1}, 'at least two starts'),
        ({'spread': 0}, 'different chi-squares'),
        ({'largest_move_su': 1.2}, 'no flat end'),
    ],
    ids=[
        'reason',
        'starts',
        'spread',
        'move',
        'iterations',
        'one-start',
        'no-spread',
        'large-move',
    ],
)
def test_a_record_without_its_measurement_is_refused(tmp_path, changes, sentence):
    planted(tmp_path, **changes)
    with pytest.raises(AssertionError, match=sentence):
        flat_end('planted', {'reduced_chi_square': pin(2.0)}, tmp_path)


def test_a_case_without_a_record_keeps_its_limits():
    case = 'pd-neut-cwl_lbco-hrpt'
    assert case not in CASES, 'This example ends in one place'
    assert flat_end(case, pinned(case)) == pinned(case), 'Its pins stay as they are written'
