"""Check that the sequence keeps what an earlier fit found (ADR-0124).

A stage starts an optional width or asymmetry term at zero. After a fit it can only find the fitted
value again, so its chi-square is no lower than before.
"""

import csv

import edi
import pytest

from tests.fixtures.assistant_sequence.determined_terms import (
    DECAY,
    DECAY_1,
    GAUSS_W,
    LORENTZ_Y,
    RISE,
    RISE_1,
    RISE_SCALE,
    SCALE,
    X,
    Y,
    determined_pattern,
)
from tests.fixtures.assistant_sequence.sequence_rule_projects import plain_fit


def held_rows(report):
    return {row['path']: row for row in report['held']}


def fitted_pattern(folder, variant, names):
    """Fit the scale and the named terms of a pattern, and give the project and that fit."""
    folder = determined_pattern(folder, variant)
    project = edi.Project.load(folder)
    for parameter in project.free_parameters:
        parameter.free = False
    experiment = project.experiments[0]
    experiment.linked_structures[0].scale.free = True
    for name in names:
        getattr(experiment.instrument_profile, name).free = True
    return project, plain_fit(project, folder)


def test_a_fitted_width_that_a_stage_cannot_improve_keeps_its_value(tmp_path):
    names = ['broad_gauss_w', 'broad_lorentz_y']
    project, plain = fitted_pattern(tmp_path, 'fitted-width', names)
    profile = project.experiments[0].instrument_profile
    fitted = profile.broad_lorentz_y.value
    # The authored value lies within the uncertainty of the fit, 0.055.
    assert fitted == pytest.approx(LORENTZ_Y, abs=0.01) and profile.broad_lorentz_x.value == 0, (
        'The plain fit finds the width the pattern was calculated with, and X was never fitted'
    )
    report = project.fit_sequence(givens={'subset': [SCALE, GAUSS_W, X, Y]})
    (stage,) = [row for row in report['stages'] if row['tried'] == [Y]]
    assert 'not_lower' in stage['reason'] and held_rows(report)[Y]['rule'] == 'not_lower', (
        'The stage tries the width and finds no lower chi-square'
    )
    assert held_rows(report)[Y]['value'] == profile.broad_lorentz_y.value == fitted, (
        'The width stays where the plain fit put it, because the kept result has that value'
    )
    assert held_rows(report)[X]['value'] == profile.broad_lorentz_x.value == 0, (
        'A width term without a fitted value stays at zero'
    )
    assert report['status'] == 'completed', 'The sequence runs to its end'
    assert max(row['rwp'] for row in report['fits']) <= plain.rwp * (1 + 1e-6), (
        'No fit of the sequence ends higher than the plain fit'
    )


def saved_state(project, folder):
    """Save the project and read its files, without durations and dates."""
    project.save_as(folder)
    text = {
        str(path.relative_to(folder)): path.read_text(encoding='utf-8').splitlines()
        for path in folder.rglob('*')
        if path.is_file()
    }
    timed = ('_fit_result.fitting_time ', '_metadata.created ', '_metadata.last_modified ')
    state = {
        name: [line for line in lines if not line.startswith(timed)]
        for name, lines in text.items()
    }
    table = 'analysis/results_experiments.csv'
    state[table] = list(csv.DictReader(state[table]))
    for row in state[table]:
        del row['file_modified']
    return state


@pytest.mark.parametrize(
    ('variant', 'name', 'path', 'known', 'close'),
    [
        ('fitted-rise', 'rise_alpha_1', RISE, RISE_1, 0.01),
        ('fitted-decay', 'decay_beta_1', DECAY, DECAY_1, 0.001),
    ],
    ids=['a-little-over-the-limit', 'far-over-the-limit'],
)
def test_a_lost_higher_order_rate_gives_the_project_back(
    tmp_path, variant, name, path, known, close
):
    project, plain = fitted_pattern(tmp_path / 'staged', variant, [name])
    fitted = getattr(project.experiments[0].instrument_profile, name).value
    assert fitted == pytest.approx(known, abs=close), (
        'The plain fit finds the rate the pattern was calculated with'
    )
    report = project.fit_sequence(givens={'subset': [RISE_SCALE, path]})

    without, _ = fitted_pattern(tmp_path / 'without', variant, [])
    getattr(without.experiments[0].instrument_profile, name).value = 0
    lost = plain_fit(without, tmp_path / 'without' / variant)
    pattern = (tmp_path / 'staged' / variant / 'experiments/sepd.edi').read_text(encoding='utf-8')
    points = len(pattern.split('_data.intensity_meas_su\n')[1].splitlines())
    start = plain.reduced_chi_square * (points - 2)
    end = lost.reduced_chi_square * (points - 1)
    assert end > 1.02 * start, 'Without the rate the pattern fits more than 2 percent worse'

    assert (report['status'], report['reason'], report['project_restored']) == (
        'handed_back',
        'objective_rose',
        True,
    ), 'A sum more than 2 percent above the start gives the project back'
    rise = report['rise']
    assert rise['dataset'] is None and rise['held'] == [
        {'path': path, 'rule': 'not_lower', 'value': 0}
    ], 'The report names the rate that was held at zero'
    assert [rise['weighted_sum_of_squares_start'], rise['weighted_sum_of_squares']] == (
        pytest.approx([start, end], rel=1e-6)
    ), 'Both sums are those of a plain fit with the rate and of one without it'
    trial = report['trial']
    assert trial['scope'] == ['sepd'] and [trial['reduced_chi_square'], trial['rwp']] == (
        pytest.approx([lost.reduced_chi_square, lost.rwp], rel=1e-6)
    ), 'The agreement of the result given up is told as a trial'
    assert report['suggested_action'] == {
        'kind': 'inspect_model',
        'message': 'The result fits worse than the project did at the start; '
        'the project is unchanged.',
    }, 'The advice says that the project is unchanged'
    assert held_rows(report)[path]['value'] == fitted, 'The project keeps its own rate'

    untouched, _ = fitted_pattern(tmp_path / 'untouched', variant, [name])
    assert saved_state(project, tmp_path / 'saved-staged') == saved_state(
        untouched, tmp_path / 'saved-untouched'
    ), 'Values, uncertainties, free marks, relations and fit record are as before the staged fit'
