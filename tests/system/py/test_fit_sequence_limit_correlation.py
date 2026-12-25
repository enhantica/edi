"""Check which strong correlations undo a step of the sequence (ADR-0124).

Two parameters accepted before are not judged by their correlation while one limit of the model
that names both is held: the correlation then comes from the limit. Every other pair is judged.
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
