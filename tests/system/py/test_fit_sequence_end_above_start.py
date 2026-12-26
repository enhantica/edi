"""Check what a staged fit says when it ends above the fit it started from (ADR-0124)."""

import pytest

from tests.fixtures.assistant_sequence.determined_terms import GAUSS_W, SCALE, X, Y
from tests.fixtures.assistant_sequence.sequence_rule_projects import plain_fit
from tests.system.py.test_assistant_fit_sequence import load_case
from tests.system.py.test_fit_sequence_after_a_fit import fitted_pattern

COSIO = 'pd-neut-cwl_cosio-d20_2k'
WIDTH = 'experiment.instrument_profile.broad_lorentz_y'
MOMENT = 'structure.atom_site_moment[Co1].crystalaxis_z'


def test_a_small_rise_stands_and_is_reported(tmp_path):
    project = load_case(tmp_path, COSIO)
    fitted = plain_fit(project, tmp_path / 'project')
    report = project.fit_sequence()
    assert report['status'] == 'completed' and not report['project_restored'], (
        'A rise far below 2 percent does not cost the user the result'
    )
    start = fitted.reduced_chi_square * (report['n_points'] - len(fitted.values))
    rise = report['rise']
    assert rise['dataset'] is None and rise['weighted_sum_of_squares_start'] == pytest.approx(
        start, rel=1e-6
    ), 'The report compares with the fit the user had, over the whole project'
    assert rise['weighted_sum_of_squares'] == report['weighted_sum_of_squares'], (
        'The end it names is the sum of the kept result'
    )
    assert start < rise['weighted_sum_of_squares'] < 1.02 * start, (
        'The sum ends higher, by less than 2 percent'
    )
    held = {row['path']: row['value'] for row in rise['held']}
    values = {
        WIDTH: project.experiments[0].instrument_profile.broad_lorentz_y.value,
        MOMENT: project.structure.atom_site_moment['Co1'].crystalaxis_z.value,
    }
    assert held == values == {WIDTH: 0, MOMENT: 0}, (
        'The report names the two terms the data do not determine, held at zero'
    )


def test_a_fit_that_does_not_end_higher_has_no_rise(tmp_path):
    project, fitted = fitted_pattern(
        tmp_path, 'fitted-width', ['broad_gauss_w', 'broad_lorentz_y']
    )
    report = project.fit_sequence(givens={'subset': [SCALE, GAUSS_W, X, Y]})
    assert report['status'] == 'completed', 'The sequence runs to its end'
    assert report['rwp'] <= fitted.rwp * (1 + 1e-6), (
        'The kept result fits as well as the plain fit'
    )
    assert 'rise' not in report, 'Without a rise the report says nothing about one'


@pytest.fixture(scope='module')
def questions_before_the_end(tmp_path_factory):
    """Count how often a whole run asks whether to stop."""
    folder = tmp_path_factory.mktemp('whole')
    project = load_case(folder, COSIO)
    plain_fit(project, folder / 'project')
    asked = []
    report = project.fit_sequence(should_cancel=lambda: bool(asked.append(1)))
    assert 'rise' in report, 'The run that is not stopped ends above its start'
    return len(asked)


@pytest.mark.parametrize('left', [0, 1], ids=['last-question', 'one-before'])
def test_a_stopped_fit_has_no_rise(tmp_path, questions_before_the_end, left):
    project = load_case(tmp_path, COSIO)
    plain_fit(project, tmp_path / 'project')
    asked = []

    def stop():
        asked.append(1)
        return len(asked) >= questions_before_the_end - left

    report = project.fit_sequence(should_cancel=stop)
    assert report['status'] == 'cancelled' and report['project_restored'], (
        'A Stop at the end of the run still gives the project back'
    )
    assert 'rise' not in report, 'A stopped run kept no result, so it compares none with the start'
