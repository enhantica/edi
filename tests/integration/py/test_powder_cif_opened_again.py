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


def opened_again(tmp_path, count):
    """The CIF loaded into the example, saved and opened, before any calculation."""
    rows = zip((LINE - 1, LINE, LINE + 1, LINE + 2), ('100', count, '144', '169'), strict=True)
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
def test_a_cif_with_an_unknown_count_is_opened_and_calculated_on_a_grid(tmp_path):
    with pytest.warns(UserWarning, match='_pd_meas_counts_total not read'):
        project = opened_again(tmp_path, '?')
    experiment = project.experiments['e']
    assert len(experiment.data.intensity_meas) == 0, 'No measured point is made up'
    assert not list(experiment.linked_structures), 'The CIF names no phase, so none is linked'
    project.calculate()
    angles, calculated = experiment.data.two_theta, experiment.data.intensity_calc
    assert len(calculated) == len(angles) > 1000, 'The pattern is calculated on a grid of its own'
    assert max(calculated) == 0, 'Without a structure nothing is calculated'
    experiment.linked_structures.create(structure_id='lbco', scale=1.0)
    project.calculate()
    near = {
        angle: value
        for angle, value in zip(angles, experiment.data.intensity_calc, strict=True)
        if abs(angle - LINE) < 2
    }
    assert max(near.values()) > 0, 'With a structure linked, the pattern is not empty'
    assert max(near, key=near.get) == pytest.approx(LINE, abs=0.05), (
        'The first line stands at the angle of its lattice spacing'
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
