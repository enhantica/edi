# SPDX-License-Identifier: BSD-3-Clause
"""Another background type chosen in Python leaves a project that calculates, fits and saves.

As in the app, the old type's points or terms go and the new type gets its constants from the
measured range. The pattern here runs from 20 to 60 degrees, so a Chebyshev background starts with
the domain 20 to 60 and a polynomial with the origin 40.
"""

import shutil

import edi
import numpy as np
import pytest

from tests.conftest import corpus_case_dir

# Its wording has a test of its own.
pytestmark = pytest.mark.filterwarnings('ignore:the background type changed:UserWarning')

CIF = """data_cubic
_cell.length_a 4.0
_cell.length_b 4.0
_cell.length_c 4.0
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
_space_group.name_H-M_alt 'P m -3 m'
loop_
_atom_site.label
_atom_site.type_symbol
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.B_iso_or_equiv
Si Si 0 0 0 1 0.5
"""

# Per type: number of points, number of terms, x_min, x_max, origin after the switch to it.
EMPTY = {
    'line-segment': (0, 0, None, None, None),
    'chebyshev': (0, 0, 20.0, 60.0, None),
    'polynomial': (0, 0, None, None, 40.0),
}


def _by_background(experiment, token):
    experiment.background.type = token


def _by_experiment(experiment, token):
    experiment.background_type = token


def _fill(experiment, level):
    """A flat background of the experiment's present type."""
    if experiment.background_type == 'line-segment':
        for position in (20.0, 60.0):
            experiment.background.create(position=position, intensity=level)
        return
    term = edi.PolynomialTerm()
    term.order = 0
    term.coef = level
    experiment.background_terms = [term]


def _state(experiment):
    return (
        len(experiment.background),
        len(experiment.background_terms),
        experiment.background_x_min,
        experiment.background_x_max,
        experiment.background_origin,
    )


@pytest.fixture
def project(tmp_path):
    rows = tmp_path / 'flat.xye'
    rows.write_text(''.join(f'{20 + 0.5 * i} 100 10\n' for i in range(81)), encoding='utf-8')
    project = edi.Project(name='switch')
    project.structures.add_from_cif_str(CIF)
    project.experiments.add_from_data_path(
        name='lab',
        data_path=str(rows),
        sample_form='powder',
        beam_mode='constant wavelength',
        radiation_probe='neutron',
        scattering_type='bragg',
    )
    experiment = project.experiments['lab']
    experiment.instrument.setup_wavelength = 1.5
    experiment.instrument_profile.broad_gauss_w = 0.1
    # A scale of zero leaves the background alone in the calculated pattern.
    experiment.linked_structures.create(structure_id=project.structures.names[0], scale=0.0)
    return project


@pytest.mark.parametrize('switch', [_by_background, _by_experiment])
@pytest.mark.parametrize(
    ('old', 'new'),
    [(old, new) for old in EMPTY for new in EMPTY if old != new],
)
def test_an_experiment_takes_another_background_type(project, switch, old, new):
    experiment = project.experiments['lab']
    experiment.background_type = old
    if old == 'chebyshev':
        experiment.background_x_min, experiment.background_x_max = 10.0, 70.0
    elif old == 'polynomial':
        experiment.background_origin = 30.0
    _fill(experiment, 80.0)

    switch(experiment, new)

    assert experiment.background_type == new, 'the experiment takes the type chosen'
    assert _state(experiment) == EMPTY[new], (
        'the old rows go and the new type starts from the measured range'
    )
    _fill(experiment, 90.0)
    project.calculate()
    assert list(experiment.data.intensity_calc) == pytest.approx([90.0] * 81), (
        'the pattern is the flat background of the new type'
    )


def test_a_project_fits_after_the_switch(tmp_path):
    # A small measured pattern with one uncertainty for every point, its background a polynomial.
    # A fit saves its results, so it works on a copy.
    copy = shutil.copytree(corpus_case_dir('background-lab6') / 'project', tmp_path / 'project')
    project = edi.Project.load(str(copy))
    experiment = project.experiments[0]
    experiment.background.type = 'chebyshev'
    _fill(experiment, 0.0)
    project.calculate()
    rest = np.subtract(experiment.data.intensity_meas, experiment.data.intensity_calc)
    _fill(experiment, 90.0)
    for parameter in project.free_parameters:
        parameter.free = False
    experiment.background_terms[0].coef.free = True
    project.fit()
    # Least squares with equal weights puts a constant at the mean of what is left to describe.
    assert experiment.background_terms[0].coef.value == pytest.approx(rest.mean(), rel=1e-6), (
        'the constant of the new type fits the measured pattern'
    )


def test_a_project_saves_after_the_switch(project, tmp_path):
    experiment = project.experiments['lab']
    _fill(experiment, 80.0)
    experiment.background.type = 'chebyshev'
    _fill(experiment, 90.0)
    project.save_as(str(tmp_path / 'switch'))
    saved = edi.Project.load(str(tmp_path / 'switch')).experiments['lab']
    assert saved.background_type == 'chebyshev', 'the new type is saved'
    assert _state(saved) == (0, 1, 20.0, 60.0, None), 'the new term and its domain are saved'


@pytest.mark.parametrize('switch', [_by_background, _by_experiment])
def test_the_same_or_an_unknown_type_changes_nothing(project, switch):
    experiment = project.experiments['lab']
    _fill(experiment, 80.0)
    switch(experiment, 'line-segment')
    with pytest.raises(ValueError, match=r"unknown _background\.type 'spline'"):
        switch(experiment, 'spline')
    assert experiment.background_type == 'line-segment', 'a refused type leaves the present one'
    assert [point.intensity.value for point in experiment.background] == [80.0, 80.0], (
        'a refused type leaves the background points'
    )
