"""The spelling of a missing letter cannot change a fit's admitted orbit."""

import edi
import numpy as np
import pytest

from tests.fixtures.project_exports.mirror_fit import PROJECT_NAME, START, materialize
from tests.fixtures.project_exports.powder import CELL

MIRROR_TOLERANCE = 0.01 / CELL


LETTERS = {'empty': '', 'dot': '.', 'question-mark': '?', 'explicit-general-control': 'c'}
each_spelling = pytest.mark.parametrize('spelling', LETTERS)


@pytest.fixture(scope='module')
def fits(tmp_path_factory):
    """One fit for each spelling, and the project saved right after it."""
    return {name: fit(tmp_path_factory.mktemp(name), letter) for name, letter in LETTERS.items()}


def fit(directory, letter):
    model = edi.Project.load(materialize(directory / PROJECT_NAME))
    site = atom(model)
    site.wyckoff_letter = letter
    site.fract_y.free = True
    start = (site.wyckoff_letter, len(site_images(model)))
    model.analysis.fit(verbosity='off')
    fitted_y = atom(model).fract_y.value
    states = [('fit', atom(model).wyckoff_letter, len(site_images(model)))]
    model.analysis.calculate()
    states.append(('calculate', atom(model).wyckoff_letter, len(site_images(model))))
    calculated = np.asarray(model.experiments[0].data.intensity_calc).copy()
    model.save_as(directory / 'saved-fit')
    return directory / 'saved-fit', start, fitted_y, states, calculated


@each_spelling
def test_public_fit_publishes_admitted_orbit_for_each_missing_letter(fits, spelling):
    saved, start, fitted_y, states, calculated = fits[spelling]
    assert start == (LETTERS[spelling], 2), (
        'The fit starts with the selected spelling, outside the mirror and with two images'
    )
    assert MIRROR_TOLERANCE / 2 < fitted_y < MIRROR_TOLERANCE, (
        f'The free coordinate in this fit must enter the mirror tolerance: {fitted_y}'
    )
    reopened = edi.Project.load(saved)
    reopened.analysis.calculate()
    reopened_state = (
        'reopen fitted bytes',
        atom(reopened).wyckoff_letter,
        len(site_images(reopened)),
    )
    assert all(state[1:] == ('c', 2) for state in [*states, reopened_state]), (
        f'The admitted general letter and its two images must survive: {states, reopened_state}'
    )
    np.testing.assert_allclose(
        np.asarray(reopened.experiments[0].data.intensity_calc),
        calculated,
        rtol=2e-4,
        atol=1e-8,
        err_msg='Saving and reopening the fitted orbit preserves the calculated powder profile',
    )


@each_spelling
def test_fit_undo_saves_the_admitted_orbit_for_each_missing_letter(fits, spelling, tmp_path):
    reopened = edi.Project.load(fits[spelling][0])
    reopened._undo_fit()
    reopened.save_as(tmp_path / 'saved-undo')
    undone = edi.Project.load(tmp_path / 'saved-undo')
    for stage, project in (('Fit Undo', reopened), ('reopen undone bytes', undone)):
        assert atom(project).fract_y.value == pytest.approx(START), (
            f'{stage}: the authored independent fractional coordinate is back'
        )
        assert (atom(project).wyckoff_letter, len(site_images(project))) == ('c', 2), (
            f'{stage}: the admitted general letter keeps its two images'
        )


def atom(project):
    return project.structures[0].atom_sites['A']


def site_images(project):
    rows = project.structures[0].expanded_atom_sites
    return [
        y
        for label, y in zip(rows.atom_site_id, rows.fract_y, strict=True)
        if label == 'A' and 0 <= y < 1
    ]
