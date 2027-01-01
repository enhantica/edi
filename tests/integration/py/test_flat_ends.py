"""The rule for a fit that ends elsewhere in a flat valley on another machine."""

import json
import re
from pathlib import Path

import pytest

from tests.fixtures.flat_ends import flat_end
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
def test_another_end_of_the_valley_is_accepted(case):
    limits, actual = flat_end(case, pinned(case)), result(case)
    compare_regression_pin(actual, limits)
    actual['iterations'] += 9
    actual['reduced_chi_square'] *= 1.003
    for name, (value, uncertainty) in recorded(case)['values'].items():
        moved = 0.2 if abs(value) >= 2 * uncertainty else 3
        actual[f'param.{name}.value'] += moved * uncertainty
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
    planted = [(f'param.{name}.value', 1.5 * uncertainty) for name, uncertainty in determined]
    planted += [
        ('reduced_chi_square', 0.006 * pinned(case)['reduced_chi_square']['value']),
        ('n_free', 1),
    ]
    for name, shift in planted:
        actual = result(case)
        actual[name] += sign * shift
        with pytest.raises(AssertionError, match='agrees with its labelled regression pin'):
            compare_regression_pin(actual, limits)


@pytest.mark.parametrize('case', CASES)
def test_the_stopping_rule_is_the_one_of_the_project(case):
    text = (PROJECTS / case / 'project/analysis/analysis.edi').read_text(encoding='utf-8')
    for name, usual in (('chi_square_tolerance', 1e-4), ('max_iterations', 50)):
        own = re.search(rf'(?m)^_minimizer\.{name} (\S+)$', text)
        assert recorded(case)[name] == (float(own[1]) if own else usual), (
            f'The limit on the chi-square follows from the {name} the fit has'
        )


def test_a_case_without_a_record_keeps_its_limits():
    case = 'pd-neut-cwl_lbco-hrpt'
    assert case not in CASES, 'This example ends in one place'
    assert flat_end(case, pinned(case)) == pinned(case), 'Its pins stay as they are written'
