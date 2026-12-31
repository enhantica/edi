"""Loading keeps the observations and names conflicts instead of hiding them."""

from __future__ import annotations

import re
import shutil
import warnings
from pathlib import Path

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


def test_fxye_scan_keeps_the_points_or_explains_how_to_convert(tmp_path):
    # ADR-0136 sections 10 and 11 put GSAS in native scan copies. The desktop can make those
    # copies. A Python refusal must identify the file and give an available way forward.
    fixture = Path(__file__).resolve().parents[2] / 'fixtures/scan_template/project'
    directory = tmp_path / 'project'
    shutil.copytree(fixture, directory)
    declaration = directory / 'analysis/analysis.edi'
    text = declaration.read_text()
    assert '_sequential_fit.file_pattern *.dat' in text
    declaration.write_text(text.replace('*.dat', '*.fxye'))
    files = {}
    for scan_index in (1, 2):
        name = f'point-{scan_index}.fxye'
        expected = [(12.5 + i / 4, 100 * scan_index + i, 2 + i / 8) for i in range(24)]
        rows = [f'{round(x * 100)} {y} {su}' for x, y, su in expected]
        (directory / 'experiments/d20_scan' / name).write_text(
            f'TEMP {300 + scan_index}\nBANK 1 24 24 CONS 1250 25 0 0 FXYE\n'
            + '\n'.join(rows)
            + '\n'
        )
        files[name] = expected

    project = edi.Project.load(directory)
    prior = project.analysis.template_file
    for index, (name, expected) in enumerate(files.items()):
        refusal = None
        try:
            project.analysis.template_file = name
        except (ValueError, RuntimeError) as error:
            refusal = str(error)
        if refusal is not None:
            assert index == 0 and project.analysis.template_file == prior, (
                'A refused scan neither selects a partial scan nor changes the selected dataset'
            )
            message = refusal.lower()
            assert name in message and 'gsas' in message
            desktop_copy = 'copy data into the project' in message and re.search(
                r'\b(?:desktop|app|gui)\b', message
            )
            text_conversion = '.xye' in message and re.search(r'\b(?:convert|export)\b', message)
            assert desktop_copy or text_conversion, (
                f'Python must name a way to load the scan that the caller can use: {refusal}'
            )
            return
        data = project.experiments[0].data
        actual = list(
            zip(data.two_theta, data.intensity_meas, data.intensity_meas_su, strict=True)
        )
        assert actual == expected, (
            f'{name} keeps every authored bin in degrees with its counts and s.u.'
        )
