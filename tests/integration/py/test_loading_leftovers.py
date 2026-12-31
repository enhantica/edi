"""Loading keeps the observations and names conflicts instead of hiding them."""

from __future__ import annotations

import warnings

import edi

CW = {
    'sample_form': 'powder',
    'beam_mode': 'constant wavelength',
    'radiation_probe': 'neutron',
    'scattering_type': 'bragg',
}


def test_different_structures_with_the_same_cif_block_name_are_disclosed(tmp_path):
    # ADR-0025 §3: replacing a different structure of the same name is disclosed.
    project = edi.Project(name='structure-collision')
    with warnings.catch_warnings(record=True) as messages:
        warnings.simplefilter('always')
        for filename, length in [('first.cif', 3.4), ('second.cif', 4.7)]:
            path = tmp_path / filename
            path.write_text(
                f'data_collision\n_cell_length_a {length}\n_cell_length_b 5\n'
                '_cell_length_c 6\n_cell_angle_alpha 90\n_cell_angle_beta 90\n'
                "_cell_angle_gamma 90\n_space_group_name_H-M_alt 'P 1'\n"
                'loop_\n_atom_site_label\n_atom_site_type_symbol\n'
                '_atom_site_fract_x\n_atom_site_fract_y\n_atom_site_fract_z\nSi1 Si 0 0 0\n'
            )
            project.structures.add_from_cif_path(path)
    lengths = sorted(structure.cell.length_a.value for structure in project.structures.values())
    if lengths == [3.4, 4.7]:
        return
    assert lengths == [4.7], 'The replacement must be the second authored structure'
    observed = [str(item.message) for item in messages]
    assert any(
        'collision' in message.lower() and 'replac' in message.lower() for message in observed
    ), f'The second CIF replaced the first without a warning naming collision: {observed}'


def test_fullprof_reflection_row_keeps_its_observation_before_a_remark(tmp_path):
    # Crysta ADR-0101 §7: text following a complete FullProf observation is a remark.
    path = tmp_path / 'quartz.int'
    path.write_text(
        'Quartz observations\n(3I4,2F8.2,I4)\n0.71073 0 0\n'
        '1 0 0 523.1 4.2 1 accepted on the second exposure\n'
        '0 1 1 88.1 1.1 1\n'
    )
    experiment = edi.ExperimentFactory.from_data_path(
        name='quartz', data_path=path, sample_form='single crystal'
    )
    reflections = experiment.refln
    assert list(
        zip(
            reflections.index_h,
            reflections.index_k,
            reflections.index_l,
            reflections.intensity_meas,
            reflections.intensity_meas_su,
            strict=True,
        )
    ) == [(1, 0, 0, 523.1, 4.2), (0, 1, 1, 88.1, 1.1)]


def test_gsas_title_with_a_zero_byte_keeps_every_bin(tmp_path):
    # ADR-0136 §1: the title may contain any byte. GSAS CW FXYE uses centidegrees.
    path = tmp_path / 'powder.gsas'
    path.write_bytes(
        b'Run 112\x00 800 K\nBANK 1 3 3 CONS 1250 25 0 0 FXYE\n'
        b'1250 100 4.25\n1275 81 3.75\n1300 64 2.25\n'
    )
    data = edi.ExperimentFactory.from_data_path(name='powder', data_path=path, **CW).data
    actual = list(zip(data.two_theta, data.intensity_meas, data.intensity_meas_su, strict=True))
    assert actual == [(12.5, 100, 4.25), (12.75, 81, 3.75), (13, 64, 2.25)]
