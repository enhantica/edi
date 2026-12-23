"""The spelling of a missing letter cannot change a fit's admitted orbit."""

import edi
import numpy as np
import pytest

from tests.fixtures.project_exports.mirror_fit import PROJECT_NAME, START, materialize
from tests.fixtures.project_exports.powder import CELL

MIRROR_TOLERANCE = 0.01 / CELL


@pytest.mark.parametrize(
    'letter',
    ['', '.', '?', 'c'],
    ids=['empty', 'dot', 'question-mark', 'explicit-general-control'],
)
def test_public_fit_publishes_admitted_orbit_for_each_missing_letter(tmp_path, letter):
    root = materialize(tmp_path / PROJECT_NAME)
    model = edi.Project.load(root)
    site = atom(model)
    site.wyckoff_letter = letter
    site.fract_y.free = True
    assert site.wyckoff_letter == letter, (
        'The public property supplied the selected Wyckoff spelling'
    )
    assert len(site_images(model)) == 2, (
        'The initial point is outside the mirror and has two images'
    )

    model.analysis.fit(verbosity='off')
    fitted_y = atom(model).fract_y.value
    assert MIRROR_TOLERANCE / 2 < fitted_y < MIRROR_TOLERANCE, (
        f'The free coordinate in this fit must enter the mirror tolerance: {fitted_y}'
    )
    states = [('fit', atom(model).wyckoff_letter, len(site_images(model)))]
    model.analysis.calculate()
    states.append(('calculate', atom(model).wyckoff_letter, len(site_images(model))))
    calculated = np.asarray(model.experiments[0].data.intensity_calc).copy()

    saved = tmp_path / 'saved-fit'
    model.save_as(saved)
    reopened = edi.Project.load(saved)
    reopened.analysis.calculate()
    states.append((
        'reopen fitted bytes',
        atom(reopened).wyckoff_letter,
        len(site_images(reopened)),
    ))
    reopened_plot = np.asarray(reopened.experiments[0].data.intensity_calc).copy()
    reopened._undo_fit()
    assert atom(reopened).fract_y.value == pytest.approx(START), (
        'Fit Undo restores the authored independent fractional coordinate'
    )
    states.append(('Fit Undo', atom(reopened).wyckoff_letter, len(site_images(reopened))))
    reopened.save_as(tmp_path / 'saved-undo')
    undone = edi.Project.load(tmp_path / 'saved-undo')
    states.append(('reopen undone bytes', atom(undone).wyckoff_letter, len(site_images(undone))))

    assert all(state[1:] == ('c', 2) for state in states), (
        f'The admitted general letter and its two images must survive every stage: {states}'
    )
    np.testing.assert_allclose(
        reopened_plot,
        calculated,
        rtol=2e-4,
        atol=1e-8,
        err_msg='Saving and reopening the fitted orbit preserves the calculated powder profile',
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
