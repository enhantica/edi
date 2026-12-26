"""A project whose space group is unknown opens, and works once the group is corrected."""

from __future__ import annotations

from pathlib import Path

import edi
import pytest

from tests.model_calculation import calculate_on_grid
from tests.unit.py import test_c12_t3_space_group_code_wiring as wiring


@pytest.mark.parametrize(
    ('old', 'new'),
    [
        ('_space_group.coord_system_code 2', '_space_group.coord_system_code 3'),
        ('_space_group.name_h_m "F d -3 m"', '_space_group.name_h_m "not a real space group"'),
    ],
    ids=['unknown-code', 'unknown-name'],
)
def test_group_corrected_after_the_load_calculates_and_places_the_site(
    tmp_path: Path, old: str, new: str
) -> None:
    grid = [18000.0, 30000.0]
    reference = calculate_on_grid(edi, wiring._silicon_project(tmp_path / 'reference'), grid)
    source = wiring._owner_shape_project(tmp_path / 'source')
    structure = source / 'structures/si.edi'
    wiring._replace_once(structure, old, new)
    # 7/8, 7/8, 7/8 is another atom of position 8a, 1/8, 1/8, 1/8 (International Tables A, 227).
    wiring._replace_once(structure, 'Si1 Si 0.125 0.125 0.125 a', 'Si1 Si 0.875 0.875 0.875 a')
    project = edi.Project.load(source)
    site = project.structure.atom_sites['Si1']
    assert [site.fract_x.value, site.fract_y.value, site.fract_z.value] == [0.875] * 3, (
        'a site stays as written while its space group is unknown'
    )
    project.structure.scattering_lengths_fm = {
        'Si': float(wiring._oracle()['silicon']['neutron_b_c_fm'])
    }
    with pytest.raises(ValueError, match=r'(?i)(space group|contradictory)'):
        calculate_on_grid(edi, project, grid)
    project.structure.space_group.name_h_m = 'F d -3 m'
    project.structure.space_group.coord_system_code = '2'
    assert calculate_on_grid(edi, project, grid) == pytest.approx(reference, rel=1e-12), (
        'the corrected project calculates the pattern of a project read with the right group'
    )
    project.save_as(tmp_path / 'saved')
    site = edi.Project.load(tmp_path / 'saved').structure.atom_sites['Si1']
    assert [site.fract_x.value, site.fract_y.value, site.fract_z.value] == [0.125] * 3, (
        'the saved project opens with the site on the representative of its position'
    )
