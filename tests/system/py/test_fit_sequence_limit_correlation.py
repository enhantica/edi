"""Check how Auto fit treats terms that a limit of the model or the data correlate (ADR-0171).

Above a correlation of 0.99 one of a pair is held, but only where a model may do without it and the
fit stays as good: F of the fit without it is at most 4. A correlation that a limit of the model
makes is not counted.

If a fitted Gaussian width reaches zero, Auto fit fits along that limit and then fixes the
related width terms at the kept values without another fit. The end is compared with an
independent fit at the same physical limit.
"""

import edi
import pytest

from tests.fixtures.assistant_sequence.correlated_pairs import (
    APERTURE,
    CELL,
    TIED_SUMS,
    WIDTHS,
    ZERO,
    correlated_pattern,
    smallest_variance,
)
from tests.fixtures.assistant_sequence.sequence_rule_projects import plain_fit

PATHS = [ZERO, CELL, *WIDTHS, APERTURE]
AS_GOOD = 4  # the largest F for which a term may be held
WIDTH_CHECK = 'physical_check:width_gauss'


def check_as_good(report, plain):
    """The end is as good as a plain fit of the same terms, but for 4 per term held."""
    assert report['status'] == 'completed', 'The run ends with a result'
    free = report['n_points'] - len(plain.values)
    allowed = AS_GOOD * len(report['held']) * plain.reduced_chi_square
    total = report['weighted_sum_of_squares']
    assert total <= plain.reduced_chi_square * free * (1 + 1e-6) + allowed, (
        'The end is as good as a plain fit of the same terms'
    )


def check_ends_above_zero(name, project, report, plain):
    """All terms fit as in a plain fit, and the end is as good as the best with every width."""
    assert (report['status'], report['project_restored']) == ('completed', False), (
        'The run ends with a result the project keeps'
    )
    assert report['fits'][0]['chi_square'] <= plain.reduced_chi_square * (1 + 1e-6), (
        'With every term fitted, the fit is as good as a plain fit of the same terms'
    )
    held = {row['path']: row for row in report['held']}
    assert set(held) == set(WIDTHS), 'The run names each of the three held Gaussian width terms'
    assert set(WIDTHS).isdisjoint(row['path'] for row in report['parameters']), (
        'The final fitted-parameter table excludes the fixed widths'
    )
    profile = project.experiments[0].instrument_profile
    for path, row in held.items():
        ended = getattr(profile, path.rpartition('.')[2])
        assert (ended.free, ended.uncertainty) == (False, None), (
            'Each width at the kept limit is now fixed without uncertainty'
        )
        assert (row['rule'], row['value']) == (
            WIDTH_CHECK,
            pytest.approx(ended.value, rel=1e-6),
        ), 'The report says why a term is held, and gives the value the project ends with'
    notices = [line for line in report['hints'] if line.startswith('Fixed to keep the peak shape')]
    assert len(notices) == 1 and 'broad_gauss_u' in notices[0], (
        'One message explains the terms fixed after the fit at the limit'
    )
    assert ' follows ' not in report['table'], 'The final report describes fixed values'
    assert 0 < smallest_variance(name, profile) < 0.01, (
        'The smallest peak width is above zero, and only just'
    )
    assert report['weighted_sum_of_squares'] <= TIED_SUMS[name] * 1.01, (
        'The end is no worse than the best fit whose smallest width is just above zero'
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
    if name == 'data':
        check_as_good(report, plain)
        assert WIDTH_CHECK not in {row['rule'] for row in report['held']}, (
            'No width is held where each peak has one'
        )
    else:
        check_ends_above_zero(name, project, report, plain)
    pairs = [strongest_pair(row) for row in report['stages'] if row['pair']]
    assert any(correlation > 0.99 for _, correlation in pairs), 'The report names a strong pair'
    # The kept widths tell whether the fit ended at the limit.
    profile = project.experiments[0].instrument_profile
    assert (smallest_variance(name, profile) < 0.01) == (name == 'data-at-limit'), (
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
    check_ends_above_zero(name, project, report, plain)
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
    check_ends_above_zero(name, project, report, plain)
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
    check_ends_above_zero(name, project, report, plain)
    pair, correlation = strongest_pair(report['stages'][0])
    assert pair < set(WIDTHS) and correlation > 0.99, 'The limit correlates two of the terms'
