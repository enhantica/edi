"""A powder CIF with an unknown count, or without a phase, is saved, opened and calculated.

The place of the first line comes from Bragg's law: 1.5 angstrom and a cubic cell of 3.88 angstrom.
"""

import math
from pathlib import Path

import edi
import pytest

LINE = 2 * math.degrees(math.asin(1.5 / (2 * 3.88)))
EXAMPLE = (
    Path(__file__).resolve().parents[3] / 'tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project'
)


def opened_again(tmp_path, count, offsets=(-1, 0, 1, 2)):
    """The CIF loaded into the example, saved and opened, before any calculation."""
    rows = zip((LINE + offset for offset in offsets), ('100', count, '144', '169'), strict=True)
    path = tmp_path / 'counts.cif'
    path.write_text(
        'data_e\n_diffrn_radiation_probe neutron\n_diffrn_radiation_wavelength 1.5\n'
        'loop_\n_pd_meas_2theta_scan\n_pd_meas_counts_total\n'
        + ''.join(f'{angle:.4f} {counted}\n' for angle, counted in rows)
    )
    project = edi.Project.load(EXAMPLE)
    project.experiments.add_from_cif_path(str(path))
    project.save_as(tmp_path / 'saved')
    return edi.Project.load(tmp_path / 'saved')


@pytest.mark.filterwarnings('ignore::UserWarning')
def test_a_cif_with_an_unknown_count_keeps_and_calculates_at_its_three_known_points(tmp_path):
    offsets = (-0.08, 0, 0.08, 2)
    with pytest.warns(UserWarning, match=r'\b1 of 4 points not read\b'):
        project = opened_again(tmp_path, '?', offsets)
    experiment = project.experiments['e']
    expected_angles = [round(LINE + offsets[index], 4) for index in (0, 2, 3)]
    assert list(experiment.data.two_theta) == expected_angles, (
        'The three known positions remain and the unknown point is absent after reopening'
    )
    assert list(experiment.data.intensity_meas) == [100, 144, 169]
    assert list(experiment.data.intensity_meas_su) == [10, 12, 13]
    assert not list(experiment.linked_structures), 'The CIF names no phase, so none is linked'
    project.calculate()
    assert list(experiment.data.intensity_calc) == [0] * 3, (
        'The calculation uses the three measured positions, with no phase to calculate'
    )
    experiment.linked_structures.create(structure_id='lbco', scale=1.0)
    project.calculate()
    assert list(experiment.data.two_theta) == expected_angles
    left, right, far = experiment.data.intensity_calc
    assert min(left, right) > max(0, far), (
        'The two known points that flank the Bragg angle show a peak above the far point'
    )


@pytest.mark.filterwarnings('ignore::UserWarning')
def test_a_cif_without_a_phase_is_opened_and_calculated_at_its_points(tmp_path):
    project = opened_again(tmp_path, '121')
    experiment = project.experiments['e']
    assert list(experiment.data.intensity_meas) == [100, 121, 144, 169], 'The counts are kept'
    assert not list(experiment.linked_structures), 'The CIF names no phase, so none is linked'
    project.calculate()
    assert list(experiment.data.intensity_calc) == [0] * 4, (
        'Without a structure nothing is calculated'
    )
    experiment.linked_structures.create(structure_id='lbco', scale=1.0)
    project.calculate()
    calculated = list(experiment.data.intensity_calc)
    assert len(calculated) == 4, 'The pattern is calculated at the measured points'
    assert calculated[1] == max(calculated) > 0, 'The point on the first line is the highest'
