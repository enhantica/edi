# SPDX-License-Identifier: BSD-3-Clause
"""The last point of a calculation range.

A range from 20.3 to 21.2 in steps of 0.05 has 0.9 / 0.05 + 1 = 19 points, as in FullProf. In
binary the division gives 17.99999999999997, and rounding that down lost the last point.
"""

from decimal import Decimal

import edi
import pytest


def _experiment(low, high, step) -> edi.Project:
    project = edi.Project(name='range')
    project.structures.create(name='cube')  # a saved project needs one
    project.structures['cube'].space_group.name_h_m = 'P m -3 m'
    project.experiments.create(
        name='pattern',
        sample_form='powder',
        beam_mode='constant wavelength',
        radiation_probe='neutron',
        scattering_type='bragg',
    )
    experiment = project.experiments['pattern']
    experiment.instrument.setup_wavelength = 1.5
    experiment.data_range.two_theta_inc = 0.01
    experiment.data_range.two_theta_min = low
    experiment.data_range.two_theta_max = high
    experiment.data_range.two_theta_inc = step
    return project


def _points(project) -> list[float]:
    return list(project.experiments[0].data.two_theta)


@pytest.mark.parametrize(
    ('low', 'high', 'step'),
    [
        ('20.3', '21.2', '0.05'),
        ('8.1', '149.7', '0.1'),
        ('10', '160', '0.05'),
        ('10', '140.2', '0.07'),
        ('5', '5.05', '0.05'),  # one step: it was refused
    ],
)
def test_the_end_of_whole_steps_is_a_point(tmp_path, low, high, step) -> None:
    count = int((Decimal(high) - Decimal(low)) / Decimal(step)) + 1
    project = _experiment(float(low), float(high), float(step))
    points = _points(project)
    assert len(points) == count, 'the range has a point at its start and after every whole step'
    assert points[-1] == pytest.approx(float(high), abs=1e-9), (
        'the last point is the end of the range'
    )

    project.save_as(str(tmp_path / 'saved'))
    assert _points(edi.Project.load(str(tmp_path / 'saved'))) == points, (
        'a saved project has the same points'
    )


@pytest.mark.parametrize(('high', 'count'), [(21.19, 18), (21.2, 19), (21.24, 19), (21.25, 20)])
def test_a_range_ends_at_the_last_point_below_its_end(high, count) -> None:
    points = _points(_experiment(20.3, high, 0.05))
    assert len(points) == count, 'the range holds the points up to its end and no more'
    assert points[-1] == pytest.approx(20.3 + 0.05 * (count - 1), abs=1e-9), (
        'the last point is the last whole step not above the end'
    )
