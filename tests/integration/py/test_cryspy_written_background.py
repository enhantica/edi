"""cryspy draws the background of an exported project over the whole measured range."""

from pathlib import Path

import edi
import gemmi
import numpy as np
import pytest

from tests.fixtures.project_exports.powder import experiment_text, observations, write_project

# The measured range is 10 to 110 degrees. Outside its points edi keeps the value of the end.
POINTS = {
    'both-ends-open': ((20, 400), (60, 530), (90, 350)),
    'open-below': ((25, 200), (70, 500), (110, 450)),
    'open-above': ((10, 600), (50, 420), (95, 480)),
    'last-point-beyond': ((30, 300), (70, 500), (115, 450)),
    'covering': ((5, 300), (60, 500), (120, 450)),
    'one-point': ((60, 530),),
}


def bank(points):
    text = experiment_text(
        'neutron',
        overrides={
            '_background.type': 'line-segment',
            '_background.x_min': None,
            '_background.x_max': None,
        },
    )
    rows = '\n'.join(f'{i} {x} {y}' for i, (x, y) in enumerate(points, 1))
    return text.replace(
        '_background.order\n_background.coef\n1 0 10',
        '_background.position\n_background.intensity\n' + rows,
    )


def cryspy_background(x, points, heights):
    """The rule of calc_background (cryspy 0.12.1 and 0.21.0, rhochi_pd.py).

    Straight lines between the points; the first and the last line go on beyond their ends.
    """
    assert len(points) > 1, 'cryspy needs two background points to draw a line'
    assert np.all(np.diff(points) > 0), 'cryspy looks for the points in ascending order'
    slopes = np.diff(heights) / np.diff(points)
    line = np.clip(np.searchsorted(points, x, side='right') - 1, 0, len(slopes) - 1)
    return heights[line] + slopes[line] * (x - points[line])


@pytest.mark.parametrize('points', POINTS.values(), ids=POINTS)
def test_cryspy_draws_the_background_edi_calculates(tmp_path, points):
    source = write_project(tmp_path / 'native', experiment=bank(points))
    project = edi.Project.load(source)
    project.analysis.calculate()
    x = np.asarray(observations('neutron'))[:, 0]
    own = np.asarray(project.experiments['bank'].data.intensity_bkg)
    np.testing.assert_allclose(
        own,
        np.interp(x, *np.transpose(points)),
        rtol=1e-9,
        err_msg='edi keeps the value of the end point outside the points',
    )
    job = Path(project.export('cryspy', tmp_path / 'cryspy'))
    if job.is_dir():
        job /= 'project.rcif'
    text = job.read_text()
    # The file starts with items outside any block, which gemmi does not read.
    document = gemmi.cif.read_string(text[text.index('data_') :])
    rows = [
        [gemmi.cif.as_number(value) for value in row]
        for block in document
        for row in block.find('_pd_background_', ['2theta', 'intensity'])
    ]
    written, heights = np.transpose(rows)
    np.testing.assert_allclose(
        cryspy_background(x, written, heights),
        own,
        rtol=1e-9,
        err_msg='cryspy draws the same background as edi at every measured angle',
    )


@pytest.mark.parametrize('free', [False, True], ids=['fixed', 'free'])
def test_cryspy_notes_say_that_an_added_point_is_fixed(tmp_path, free):
    text = bank(POINTS['both-ends-open'])
    if free:
        text = text.replace('1 20 400', '1 20 400()')
    source = write_project(tmp_path / 'native', experiment=text)
    job = Path(edi.Project.load(source).export('cryspy', tmp_path / 'cryspy'))
    folder = job if job.is_dir() else job.parent
    notes = ' '.join((folder / 'export_notes.txt').read_text(encoding='utf-8').split())
    assert 'at 10 with 400 and at 110 with 350' in notes, 'The notes name the two added points'
    assert ('added point is fixed' in notes) == free, (
        'The notes say that an added point does not follow a free height beside it'
    )
