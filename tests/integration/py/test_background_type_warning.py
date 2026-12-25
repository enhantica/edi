# SPDX-License-Identifier: BSD-3-Clause
"""Another background type chosen in Python warns when it removes what was set before.

The old type's points and terms go with the type, as in the app. A script that wrote them, or the
constants of the new type, before the type would otherwise fit another background than it wrote.
"""

import warnings

import edi
import pytest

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


def _by_background(experiment, token):
    experiment.background.type = token


def _by_experiment(experiment, token):
    experiment.background_type = token


SWITCHES = [_by_background, _by_experiment]


def _terms(count):
    terms = []
    for order in range(count):
        term = edi.PolynomialTerm()
        term.order = order
        term.coef = 80.0
        terms.append(term)
    return terms


@pytest.fixture
def experiment(tmp_path):
    rows = tmp_path / 'flat.xye'
    rows.write_text(''.join(f'{20 + 0.5 * i} 100 10\n' for i in range(81)), encoding='utf-8')
    project = edi.Project(name='warned')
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
    experiment.background_type = 'line-segment'
    return experiment


def _silent(switch, experiment, token):
    """Switches the type; any warning fails the test."""
    with warnings.catch_warnings():
        warnings.simplefilter('error')
        switch(experiment, token)


@pytest.mark.parametrize('switch', SWITCHES)
def test_points_removed_by_another_type_are_named(experiment, switch):
    for position in (20.0, 40.0, 60.0):
        experiment.background.create(position=position, intensity=80.0)

    with pytest.warns(UserWarning, match='which removed') as caught:
        switch(experiment, 'chebyshev')

    assert [str(warning.message) for warning in caught] == [
        (
            'the background type changed from line-segment to chebyshev, which removed 3 points '
            'set before; set the type first, then its points, terms and constants'
        )
    ], 'one warning counts the points that went and says the order that keeps them'
    assert len(experiment.background) == 0, 'the points of the old type are gone, as in the app'


@pytest.mark.parametrize('switch', SWITCHES)
def test_terms_and_constants_set_before_the_type_are_named(experiment, switch):
    # A script that wrote terms and the Chebyshev domain first and names the Chebyshev type last.
    _silent(switch, experiment, 'polynomial')
    experiment.background_terms = _terms(1)
    experiment.background_x_min, experiment.background_x_max = 10.0, 70.0

    with pytest.warns(UserWarning, match='which removed') as caught:
        switch(experiment, 'chebyshev')

    assert [str(warning.message) for warning in caught] == [
        (
            'the background type changed from polynomial to chebyshev, which removed 1 term, '
            'background_x_min and background_x_max set before; set the type first, then its '
            'points, terms and constants'
        )
    ], 'one warning names the terms and the domain a script set too early'
    # The new type starts from the measured range, 20 to 60 degrees.
    assert len(experiment.background_terms) == 0, 'the terms of the old type are gone'
    assert (experiment.background_x_min, experiment.background_x_max) == (20.0, 60.0), (
        'the new type takes its domain from the pattern'
    )


@pytest.mark.parametrize('switch', SWITCHES)
def test_an_origin_set_before_the_polynomial_type_is_named(experiment, switch):
    experiment.background_origin = 30.0

    with pytest.warns(UserWarning, match='which removed background_origin set before'):
        switch(experiment, 'polynomial')

    assert experiment.background_origin == 40.0, (
        'the new type takes its origin from the middle of the pattern, 20 to 60 degrees'
    )


@pytest.mark.parametrize('switch', SWITCHES)
def test_nothing_is_said_when_nothing_was_set(experiment, switch):
    _silent(switch, experiment, 'line-segment')  # the same type again
    _silent(switch, experiment, 'chebyshev')
    # The domain the Chebyshev type gave itself goes without a word.
    _silent(switch, experiment, 'polynomial')
    _silent(switch, experiment, 'line-segment')


@pytest.mark.parametrize('switch', SWITCHES)
def test_the_type_first_keeps_what_follows(experiment, switch):
    _silent(switch, experiment, 'chebyshev')
    experiment.background_x_min, experiment.background_x_max = 10.0, 70.0
    experiment.background_terms = _terms(2)
    _silent(switch, experiment, 'chebyshev')

    assert len(experiment.background_terms) == 2, 'the same type again keeps the terms'
    assert (experiment.background_x_min, experiment.background_x_max) == (10.0, 70.0), (
        'the same type again keeps the domain the user set'
    )
