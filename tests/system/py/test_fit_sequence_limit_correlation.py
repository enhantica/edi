"""Check how Auto fit treats terms that a limit of the model or the data correlate (ADR-0171).

Above a correlation of 0.99 one of a pair is held, but only where a model may do without it and the
fit stays as good: F of the fit without it is at most 4. A correlation that a limit of the model
makes is not counted.

A fit of the terms alone may end where a peak has no Gaussian width. Auto fit then goes on until
each width is above zero, whatever that costs, so the end is compared with a fit without the held
terms.
"""

import edi
import pytest

from tests.fixtures.assistant_sequence.correlated_pairs import (
    APERTURE,
    CELL,
    WIDTHS,
    ZERO,
    correlated_pattern,
    smallest_variance,
)
from tests.fixtures.assistant_sequence.sequence_rule_projects import plain_fit

PATHS = [ZERO, CELL, *WIDTHS, APERTURE]
AS_GOOD = 4  # the largest F for which a term may be held


def check_as_good(report, plain):
    """The end is as good as a plain fit of the same terms, but for 4 per term held."""
    assert report['status'] == 'completed', 'The run ends with a result'
    free = report['n_points'] - len(plain.values)
    allowed = AS_GOOD * len(report['held']) * plain.reduced_chi_square
    total = report['weighted_sum_of_squares']
    assert total <= plain.reduced_chi_square * free * (1 + 1e-6) + allowed, (
        'The end is as good as a plain fit of the same terms'
    )


def check_ends_above_zero(tmp_path, name, report, plain):
    """All terms together fit as in a plain fit, and the end is the best without the held ones."""
    assert report['status'] == 'completed', 'The run ends with a result'
    assert report['fits'][0]['chi_square'] <= plain.reduced_chi_square * (1 + 1e-6), (
        'With every term fitted, the fit is as good as a plain fit of the same terms'
    )
    held = [row['path'] for row in report['held']]
    assert held and set(held) < set(WIDTHS), 'Some of the three terms are held, never all'
    assert WIDTHS[2] not in held, 'The constant term is never the one held'
    assert all(
        (row['rule'], row['value']) == ('physical_check:width_gauss', 0) for row in report['held']
    ), 'Each is held at 0 because a peak would have no width, not for its correlation'
    folder = correlated_pattern(tmp_path / 'above-zero', name)
    other = edi.Project.load(folder)
    for path in held:
        parameter_at(other, path).value = 0
    free_only(other, [path for path in WIDTHS if path not in held])
    best = plain_fit(other, folder)
    assert smallest_variance(name, other.experiments[0].instrument_profile) > 0, (
        'Without the held terms each peak has a width'
    )
    assert report['reduced_chi_square'] == pytest.approx(best.reduced_chi_square, rel=1e-4), (
        'The end is the best fit without the held terms'
    )


def free_only(project, paths):
    for parameter in project.parameters:
        parameter.free = False
    for path in paths:
        parameter_at(project, path).free = True


def parameter_at(project, path):
    name = path.rpartition('.')[2]
    bank = project.experiments[0]
    for owner in (bank.instrument_profile, bank.instrument, project.structures[0].cell):
        if hasattr(owner, name):
            return getattr(owner, name)
    raise LookupError(path)


def strongest_pair(stage):
    return {stage['pair']['first'], stage['pair']['second']}, abs(stage['pair']['r'])


@pytest.mark.parametrize('name', ['data', 'data-at-limit'])
def test_a_pair_the_data_correlates_costs_no_quality(tmp_path, name):
    folder = correlated_pattern(tmp_path / 'plain', name)
    other = edi.Project.load(folder)
    free_only(other, PATHS)
    plain = plain_fit(other, folder)
    project = edi.Project.load(correlated_pattern(tmp_path / 'auto', name))
    report = project.fit_sequence(givens={'subset': PATHS})
    check_as_good(report, plain)
    pairs = [strongest_pair(row) for row in report['stages'] if row['pair']]
    assert any(correlation > 0.99 for _, correlation in pairs), 'The report names a strong pair'
    # The kept widths tell whether the fit ended at the limit.
    profile = project.experiments[0].instrument_profile
    assert (smallest_variance(name, profile) < 1e-4) == (name == 'data-at-limit'), (
        'Only the second pattern presses a Gaussian width against zero'
    )


def test_a_correlation_that_only_a_limit_makes_holds_nothing(tmp_path):
    name = 'new-at-limit'
    folder = correlated_pattern(tmp_path / 'plain', name)
    other = edi.Project.load(folder)
    free_only(other, WIDTHS)
    plain = plain_fit(other, folder)
    project = edi.Project.load(correlated_pattern(tmp_path / 'auto', name))
    report = project.fit_sequence(givens={'subset': WIDTHS})
    check_ends_above_zero(tmp_path, name, report, plain)
    pair, correlation = strongest_pair(report['stages'][0])
    assert pair < set(WIDTHS) and correlation > 0.99, 'The limit correlates two of the terms'


@pytest.mark.parametrize('start', ['away', 'at-the-limit'])
def test_a_fit_that_ends_at_a_limit_goes_on_to_a_width_above_zero(tmp_path, start):
    name = 'again-at-limit'
    folder = correlated_pattern(tmp_path / 'plain', name)
    other = edi.Project.load(folder)
    plain = plain_fit(other, folder)
    assert smallest_variance(name, other.experiments[0].instrument_profile) < 1e-6, (
        'A plain fit ends at the limit'
    )
    project = other
    if start == 'away':
        project = edi.Project.load(correlated_pattern(tmp_path / 'auto', name))
    report = project.fit_sequence(givens={'subset': WIDTHS})
    check_ends_above_zero(tmp_path, name, report, plain)
    pair, correlation = strongest_pair(report['stages'][0])
    assert pair < set(WIDTHS) and correlation > 0.99, 'The limit correlates two of the terms'


def test_uncertain_terms_at_a_limit_end_with_a_width_above_zero(tmp_path):
    # The fit moves each term by less than three of its uncertainties (0.12, 0.26 and 0.14).
    name = 'loose-at-limit'
    folder = correlated_pattern(tmp_path / 'plain', name)
    other = edi.Project.load(folder)
    free_only(other, WIDTHS)
    plain = plain_fit(other, folder)
    assert smallest_variance(name, other.experiments[0].instrument_profile) < 1e-6, (
        'The fit of the three terms ends at the limit'
    )
    project = edi.Project.load(correlated_pattern(tmp_path / 'auto', name))
    report = project.fit_sequence(givens={'subset': WIDTHS})
    check_ends_above_zero(tmp_path, name, report, plain)
    pair, correlation = strongest_pair(report['stages'][0])
    assert pair < set(WIDTHS) and correlation > 0.99, 'The limit correlates two of the terms'
