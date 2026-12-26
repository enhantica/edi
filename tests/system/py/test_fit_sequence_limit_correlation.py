"""Check which strong correlations undo a step of the sequence (ADR-0124).

Two parameters accepted before are not judged by their correlation while one limit of the model
that names both is held: the correlation then comes from the limit. The same holds for two
parameters freed together when their fit started at that limit. Every other pair is judged.
"""

import re

import edi
import pytest

from tests.fixtures.assistant_sequence.correlated_pairs import (
    APERTURE,
    APERTURE_START,
    CELL,
    WIDTHS,
    ZERO,
    correlated_pattern,
    smallest_variance,
)
from tests.fixtures.assistant_sequence.sequence_rule_projects import plain_fit

PATHS = [ZERO, CELL, *WIDTHS, APERTURE]
PATH_OF = {path.rsplit('.', 1)[-1]: path for path in PATHS}


@pytest.fixture
def named_by_limits(capfd):
    """Give the parameters that the engine's messages name for the limits its fits ended at."""
    level = edi.log_level()
    edi.set_log_level('info')

    def read():
        found = re.findall(
            r'ended at a limit: .*?free parameter\(s\) (.+?) cannot', capfd.readouterr().err
        )
        return [{PATH_OF[name] for name in names.split(', ')} for names in found]

    yield read
    edi.set_log_level(level)


def stage_of(report, name):
    return next(row for row in report['stages'] if row['name'] == name)


def strongest_pair(stage):
    return {stage['pair']['first'], stage['pair']['second']}, abs(stage['pair']['r'])


@pytest.mark.parametrize('name', ['data', 'data-at-limit'])
def test_a_pair_the_data_correlates_undoes_the_step(tmp_path, named_by_limits, name):
    project = edi.Project.load(correlated_pattern(tmp_path, name))
    profile = project.experiments[0].instrument_profile
    report = project.fit_sequence(givens={'subset': PATHS})
    assert report['status'] == 'completed', 'The sequence goes on after a step is undone'
    # The kept widths tell whether the fit ended at the limit.
    at_limit = smallest_variance(name, profile) < 1e-4
    assert at_limit == (name == 'data-at-limit'), (
        'Only the second pattern presses a Gaussian width against zero'
    )
    limits = named_by_limits()
    assert bool(limits) == at_limit and all(limit == set(WIDTHS) for limit in limits), (
        'The limit names U, V and W, and neither the zero shift nor the cell'
    )
    accepted = stage_of(report, 'scale')
    pair, before = strongest_pair(accepted)
    assert pair == {ZERO, CELL} and before < 0.98 and set(accepted['accepted']) == pair, (
        'The zero shift and the cell are accepted first, below the correlation that is refused'
    )
    assert set(stage_of(report, 'profile')['accepted']) == set(WIDTHS), (
        'The three Gaussian terms are accepted next'
    )
    aperture = stage_of(report, 'asymmetry')
    pair, correlation = strongest_pair(aperture)
    assert pair == {ZERO, CELL} and correlation > 0.99, (
        'With the aperture fitted as well, the data no longer separate the zero shift and the cell'
    )
    assert aperture['status'] == 'undone' and 'correlated_accepted' in aperture['reason'], (
        'A limit that names neither of the two does not excuse their correlation'
    )
    assert profile.asym_fcj_sl.value == APERTURE_START and not profile.asym_fcj_sl.free, (
        'The undone step leaves the aperture where the project had it'
    )


def test_a_limit_does_not_excuse_a_newly_freed_parameter(tmp_path, named_by_limits):
    project = edi.Project.load(correlated_pattern(tmp_path, 'new-at-limit'))
    report = project.fit_sequence(givens={'subset': WIDTHS})
    stage = stage_of(report, 'profile')
    limits = named_by_limits()
    assert limits and all(limit == set(WIDTHS) for limit in limits), (
        'Each limit names all three terms, so also the pair that is judged'
    )
    # Rounding may put the correlation a hair above 1. The sequence leaves such a value out of its
    # pairs, and the stage then ends without a judged pair, for want of a covariance.
    assert stage['pair'], 'A correlation of 1 is judged, also when rounding puts it above 1'
    pair, correlation = strongest_pair(stage)
    assert pair < set(WIDTHS) and correlation == pytest.approx(1, abs=1e-6), (
        'Two Gaussian widths held at zero leave U, V and W one common direction'
    )
    assert stage['status'] == 'reduced' and stage['retry_removed'], (
        'The step that frees the three terms gives up those it cannot separate'
    )
    held = {row['path']: row['rule'] for row in report['held']}
    assert {held.get(path) for path in stage['retry_removed']} == {'correlated'}, (
        'The terms given up are held because of their correlation'
    )


def test_a_fit_that_starts_at_a_limit_keeps_the_terms_the_limit_names(tmp_path, named_by_limits):
    # From zero widths, the three terms are new and their fit moves to the limit.
    project = edi.Project.load(correlated_pattern(tmp_path / 'first', 'again-at-limit'))
    first = project.fit_sequence(givens={'subset': WIDTHS})
    stage = stage_of(first, 'profile')
    pair, correlation = strongest_pair(stage)
    assert pair < set(WIDTHS) and correlation > 0.99, 'The limit correlates two Gaussian terms'
    assert stage['status'] == 'reduced' and set(stage['retry_removed']) == pair, (
        'A fit that did not start at the limit still gives up the terms it cannot separate'
    )

    folder = correlated_pattern(tmp_path / 'again', 'again-at-limit')
    project = edi.Project.load(folder)
    profile = project.experiments[0].instrument_profile
    plain = plain_fit(project, folder)
    assert smallest_variance('again-at-limit', profile) < 1e-6, 'A plain fit ends at the limit'
    named_by_limits()
    report = project.fit_sequence(givens={'subset': WIDTHS})
    limits = named_by_limits()
    assert limits and all(limit == set(WIDTHS) for limit in limits), (
        'The sequence starts at that limit, which names all three terms, and stays there'
    )
    stage = stage_of(report, 'profile')
    pair, correlation = strongest_pair(stage)
    assert pair < set(WIDTHS) and correlation > 0.99, 'The limit still correlates two of the terms'
    assert stage['status'] == 'accepted' and set(stage['accepted']) == set(WIDTHS), (
        'Terms that were fitted at the limit before are not given up for what the limit causes'
    )
    assert report['status'] == 'completed' and not report['held'], (
        'The sequence runs to its end and holds none of the three'
    )
    assert report['rwp'] <= plain.rwp * (1 + 1e-6), (
        'The sequence ends no higher than the plain fit'
    )


def test_large_uncertainties_do_not_make_a_start_one_at_the_limit(tmp_path, named_by_limits):
    # The fit moves U by 0.24, V by 0.55 and W by 0.22: from a width far from zero to a width of
    # zero, yet each by less than three of its uncertainties (0.12, 0.26 and 0.14).
    name = 'loose-at-limit'
    folder = correlated_pattern(tmp_path / 'plain', name)
    project = edi.Project.load(folder)
    profile = project.experiments[0].instrument_profile
    terms = [getattr(profile, f'broad_gauss_{term}') for term in 'uvw']
    start = [term.value for term in terms]
    assert start == [0, 0, 0.1] and smallest_variance(name, profile) == 1, (
        'The project starts with one width for all reflections, away from the limit'
    )
    plain_fit(project, folder)
    assert smallest_variance(name, profile) < 1e-6, 'The fit of the three terms ends at the limit'
    assert all(
        abs(term.value - value) < 3 * term.uncertainty
        for term, value in zip(terms, start, strict=True)
    ), 'The terms are so uncertain that none moves by three uncertainties'

    named_by_limits()
    project = edi.Project.load(correlated_pattern(tmp_path / 'staged', name))
    report = project.fit_sequence(givens={'subset': WIDTHS})
    stage = stage_of(report, 'profile')
    assert named_by_limits()[0] == set(WIDTHS), 'The first fit of the stage ends at that limit'
    pair, correlation = strongest_pair(stage)
    assert pair < set(WIDTHS) and correlation > 0.99, 'The limit correlates two of the terms'
    held = {row['path']: row['rule'] for row in report['held']}
    assert not stage['accepted'] and pair <= set(stage['retry_removed']), (
        'The fit did not start at the limit, so the terms it cannot separate are given up'
    )
    assert {held.get(path) for path in pair} == {'correlated'}, (
        'They are held because of their correlation'
    )
