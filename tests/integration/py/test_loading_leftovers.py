"""Loading keeps the observations and names conflicts instead of hiding them."""

from __future__ import annotations

import math
import re
import shutil
import warnings
from pathlib import Path

import edi
import pytest

CW = {
    'sample_form': 'powder',
    'beam_mode': 'constant wavelength',
    'radiation_probe': 'neutron',
    'scattering_type': 'bragg',
}


CIF_REPLACEMENT = r'(?is)(?=.*collision)(?=.*replac)'


def write_cif(path, length=3.4, block='collision'):
    path.write_text(
        f'data_{block}\n_cell_length_a {length}\n_cell_length_b 5\n'
        '_cell_length_c 6\n_cell_angle_alpha 90\n_cell_angle_beta 90\n'
        "_cell_angle_gamma 90\n_space_group_name_H-M_alt 'P 1'\n"
        'loop_\n_atom_site_label\n_atom_site_type_symbol\n'
        '_atom_site_fract_x\n_atom_site_fract_y\n_atom_site_fract_z\n'
        '_atom_site_occupancy\n_atom_site_U_iso_or_equiv\nSi1 Si 0 0 0 1 0.01\n'
    )


def test_different_structures_with_the_same_cif_block_name_are_disclosed(tmp_path):
    # ADR-0025 §3 and ADR-0012: the keyed collection discloses a differing replacement.
    project = edi.Project(name='structure-collision')
    first = tmp_path / 'first.cif'
    second = tmp_path / 'second.cif'
    write_cif(first)
    write_cif(second, length=4.7)
    project.structures.add_from_cif_path(first)
    with pytest.warns(UserWarning, match=CIF_REPLACEMENT):
        project.structures.add_from_cif_path(second)
    assert list(project.structures.names) == ['collision'], 'The replacement keeps one keyed block'
    assert project.structures['collision'].cell.length_a.value == 4.7, (
        'The replacement is the independently authored second structure'
    )


@pytest.mark.parametrize(('field', 'edited'), [('free', True), ('uncertainty', 0.07)])
def test_same_cif_discloses_replacing_the_existing_fit_state(tmp_path, field, edited):
    file = tmp_path / 'same.cif'
    write_cif(file)
    project = edi.Project(name='fit-state-collision')
    project.structures.add_from_cif_path(file)
    pattern = tmp_path / 'powder.xye'
    pattern.write_text('20 36 6\n27 49 7\n35 64 8\n47 81 9\n')
    project.experiments.add_from_data_path(name='powder', data_path=pattern, **CW)
    project.experiments['powder'].linked_structures.create(structure_id='collision', scale=1)

    def state():
        item = project.structures['collision'].cell.length_a
        return float(item.value), item.free, item.uncertainty

    initial = (3.4, False, None)
    assert state() == initial, 'The same authored CIF starts with the unedited length'
    setattr(project.structures['collision'].cell.length_a, field, edited)
    expected = (3.4, True, None) if field == 'free' else (3.4, False, 0.07)
    assert state() == expected, 'Only the targeted fit metadata changes before the collision'

    with warnings.catch_warnings():
        warnings.simplefilter('error', UserWarning)
        with pytest.raises(UserWarning, match=CIF_REPLACEMENT):
            project.structures.add_from_cif_path(file)
    assert list(project.structures.names) == ['collision'] and state() == expected, (
        'A replacement warning raised as an error leaves the original keyed fit state intact'
    )

    with pytest.warns(UserWarning, match=CIF_REPLACEMENT):
        project.structures.add_from_cif_path(file)
    assert list(project.structures.names) == ['collision'] and state() == initial, (
        'With the warning delivered, the keyed replacement has the original files fit state'
    )


def test_identical_cif_reload_is_quiet_and_renamed_block_coexists(tmp_path):
    file = tmp_path / 'first.cif'
    renamed = tmp_path / 'renamed.cif'
    write_cif(file)
    write_cif(renamed, length=4.7, block='another')
    project = edi.Project(name='independent-structures')
    with warnings.catch_warnings():
        warnings.simplefilter('error', UserWarning)
        project.structures.add_from_cif_path(file)
        project.structures.add_from_cif_path(file)
        project.structures.add_from_cif_path(renamed)
    assert {item.name: item.cell.length_a.value for item in project.structures.values()} == {
        'collision': 3.4,
        'another': 4.7,
    }, 'An exact repeat is silent and a different key preserves both authored structures'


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


def fixed_reflection(h, k, ell, intensity, su, code, angle):
    return f'{h:4d}{k:4d}{ell:4d}{intensity:8.2f}{su:8.2f}{code:>4}{angle:8.2f}'


@pytest.mark.parametrize('remark', ['', '  <- inspect this reflection'], ids=['plain', 'remark'])
def test_fullprof_fixed_columns_keep_touching_sigma_and_dataset_code(tmp_path, remark):
    # Crysta ADR-0101 §7. Positive indices and numbers use the written Fortran field widths.
    path = tmp_path / 'quartz.int'
    row = fixed_reflection(1, -2, 3, 12345.67, 23456.78, 4321, 12345.67)
    other = fixed_reflection(0, 1, 1, 88.10, 4.25, 9876, 24.50)
    assert '23456.78432112345.67' in row, 'The sigma, dataset code and auxiliary field touch'
    path.write_text(
        'Quartz\n(3I4,2F8.2,I4,F8.2)\n0.71073 0 0\n' + row + remark + '\n' + other + '\n'
    )
    seed = edi.ExperimentFactory.from_scratch(name='quartz', sample_form='single crystal')
    experiments = edi._experiments_with_data_file(seed, str(path))

    def reflections(dataset):
        r = dataset.refln
        return list(
            zip(
                r.index_h, r.index_k, r.index_l, r.intensity_meas, r.intensity_meas_su, strict=True
            )
        )

    assert {dataset.name: reflections(dataset) for dataset in experiments} == {
        'quartz_4321': [(1, -2, 3, 12345.67, 23456.78)],
        'quartz_9876': [(0, 1, 1, 88.10, 4.25)],
    }, 'The two authored codes retain their own reflections and exact uncertainties'


def test_fullprof_fixed_columns_refuse_a_word_in_the_dataset_code(tmp_path):
    path = tmp_path / 'quartz.int'
    row = fixed_reflection(1, -2, 3, 12345.67, 23456.78, 'BAD!', 12345.67)
    path.write_text('Quartz\n(3I4,2F8.2,I4,F8.2)\n0.71073 0 0\n' + row + ' <- a real remark\n')
    seed = edi.ExperimentFactory.from_scratch(name='quartz', sample_form='single crystal')
    with pytest.raises(
        (ValueError, RuntimeError), match=r'(?is)(?=.*quartz[.]int)(?=.*(?:BAD!|dataset|number))'
    ):
        edi._experiments_with_data_file(seed, str(path))


@pytest.mark.parametrize('beam_mode', ['constant wavelength', 'time-of-flight'], ids=['cw', 'tof'])
def test_fullprof_refuses_damage_in_the_last_declared_field(tmp_path, beam_mode):
    # Crysta ADR-0101 §7 puts column boundaries before blank separation.
    path = tmp_path / 'quartz.int'
    row = fixed_reflection(1, -2, 3, 154.25, 4.25, 12, 2.50)
    # Replace only the declared final F8.2 field, then put the actual remark beyond it.
    row = row[:-8] + '  BADEND'
    path.write_text('Quartz\n(3I4,2F8.2,I4,F8.2)\n0.71073 0 0\n' + row + ' <- keep this remark\n')
    seed = edi.ExperimentFactory.from_scratch(
        name='quartz', sample_form='single crystal', beam_mode=beam_mode
    )
    field = 'wavelength' if beam_mode == 'time-of-flight' else '(?:number|auxiliary field)'
    with pytest.raises(
        (ValueError, RuntimeError),
        match=(
            r'(?is)(?=.*quartz[.]int)(?=.*line 4)'
            rf'(?=.*BADEND.*(?:is not a valid {field}|field 7))'
        ),
    ):
        edi._experiments_with_data_file(seed, str(path))


@pytest.mark.parametrize('remark', ['', ' <- real remark'], ids=['plain', 'remark'])
def test_fullprof_tof_does_not_shift_two_touching_fields_into_one_number(tmp_path, remark):
    path = tmp_path / 'quartz.int'
    row = fixed_reflection(1, -2, 3, 1234.56, 3456.78, 4321, 2.00) + f'{3.40:8.2f}'
    other = fixed_reflection(0, 1, 1, 88.10, 4.25, 987, 1.50) + f'{1.80:8.2f}'
    assert row.split() == ['1', '-2', '3', '1234.56', '3456.784321', '2.00', '3.40'], (
        'Reading at blanks would accept a combined sigma and code as one legal number'
    )
    path.write_text('Quartz\n(3I4,2F8.2,I4,2F8.2)\n0 0 0\n' + row + remark + '\n' + other + '\n')
    seed = edi.ExperimentFactory.from_scratch(
        name='quartz', sample_form='single crystal', beam_mode='time-of-flight'
    )
    experiments = edi._experiments_with_data_file(seed, str(path))
    assert {
        dataset.name: (dataset.refln.intensity_meas_su[0], dataset.refln.wavelength[0])
        for dataset in experiments
    } == {
        'quartz_4321': (3456.78, 2.00),
        'quartz_987': (4.25, 1.50),
    }, 'The declared fields keep each dataset code, exact uncertainty and required wavelength'


GSAS_BANK = b'BANK 1 3 3 CONS 1250 25 0 0 FXYE\n1250 100 4.25\n1275 81 3.75\n1300 64 2.25\n'
GSAS_POINTS = [(12.5, 100, 4.25), (12.75, 81, 3.75), (13, 64, 2.25)]


def powder_rows(path):
    data = edi.ExperimentFactory.from_data_path(name='powder', data_path=path, **CW).data
    return list(zip(data.two_theta, data.intensity_meas, data.intensity_meas_su, strict=True))


@pytest.mark.parametrize(
    'title',
    [b'Run 112 800 K', b'Run 112\x00 800 K', b'Run 112\x1a 800 K', b'BANK\x011 3 3 CONS'],
    ids=['ordinary', 'nul', 'dos-eof', 'looks-like-bank-after-normalization'],
)
def test_gsas_title_bytes_keep_every_bin(tmp_path, title):
    # ADR-0136 §1: the title may contain any byte. GSAS CW FXYE uses centidegrees.
    path = tmp_path / 'powder.gsas'
    path.write_bytes(title + b'\n' + GSAS_BANK)
    assert powder_rows(path) == GSAS_POINTS, (
        'The title byte cannot change any axis position, count or uncertainty'
    )


def test_dos_end_of_file_still_stops_the_gsas_data_body(tmp_path):
    path = tmp_path / 'powder.gsas'
    path.write_bytes(b'Powder scan\n' + GSAS_BANK + b'\x1a\n1325 121 11\n')
    assert powder_rows(path) == GSAS_POINTS, 'No observation is read after the body end mark'


def test_gsas_refuses_an_actual_bank_record_in_the_title_position(tmp_path):
    path = tmp_path / 'powder.gsas'
    path.write_bytes(b'BANK 2 3 3 CONS 1250 25 0 0 FXYE\n' + GSAS_BANK)
    with pytest.raises((ValueError, RuntimeError), match=r'(?is)(?=.*title)(?=.*BANK)'):
        powder_rows(path)


@pytest.mark.parametrize('declared', [True, False], ids=['pcr', 'bare'])
def test_fullprof_packed_stream_keeps_eighty_points(tmp_path, declared):
    counts = list(range(100, 180))
    packed = [' '.join(map(str, counts[i : i + 4])) for i in range(0, len(counts), 4)]
    if declared:
        # FullProf Ins=0 expressly declares start, step, end and a packed intensity stream.
        fixture = (
            Path(__file__).resolve().parents[2] / 'fixtures/instrument_resolution/fullprof/cw-1'
        )
        directory = tmp_path / 'fullprof'
        shutil.copytree(fixture, directory)
        pcr = directory / 'case.pcr'
        lines = pcr.read_text().splitlines()
        for prefix, substitutions in [
            ('!Ipr Ppl', {'Ins': '0'}),
            ('!NCY  Eps', {'Thmin': '0.5', 'Step': '0.01', 'Thmax': '1.29'}),
        ]:
            number = next(i for i, line in enumerate(lines) if line.startswith(prefix))
            keys = lines[number][1:].split()
            values = lines[number + 1].split()
            for key, value in substitutions.items():
                values[keys.index(key)] = value
            lines[number + 1] = ' '.join(values)
        pcr.write_text('\n'.join(lines) + '\n')
        path = directory / 'case.dat'
    else:
        path = tmp_path / 'rising-counts.dat'
    path.write_text('0.5 0.01 1.29\n' + '\n'.join(packed) + '\n')

    if declared:
        data = edi.Project.load(pcr).experiments[0].data
        rows = list(zip(data.two_theta, data.intensity_meas, data.intensity_meas_su, strict=True))
    else:
        rows = powder_rows(path)
    expected = [((50 + i) / 100, y, math.sqrt(y)) for i, y in enumerate(counts)]
    assert len(rows) == len(expected), 'The complete packed grid has 80 observations'
    for actual_row, expected_row in zip(rows, expected, strict=True):
        assert actual_row == pytest.approx(expected_row), (
            'Every packed count and its counting uncertainty stay at the authored grid point'
        )


def test_xy_table_with_a_grid_like_first_point_keeps_its_measurements(tmp_path):
    path = tmp_path / 'ordinary-table.xye'
    rows = [(0.5, 0.01, 1.29)] + [(i + 0.5, 100 + i, 1.5) for i in range(1, 21)]
    path.write_text(''.join(f'{x} {y} {su}\n' for x, y, su in rows))
    assert powder_rows(path) == rows, (
        'An XYE observation stays a point even when its three numbers resemble a grid header'
    )


@pytest.mark.parametrize('ragged', [False, True], ids=['four-columns', 'ragged-tail'])
def test_grid_like_xye_with_four_columns_never_invents_grid_points(tmp_path, ragged):
    path = tmp_path / 'ambiguous-table.xye'
    first = (0.50, 0.01, 0.89)
    rows = [(1.5 + index, 100 + index, 1.25, 200 + index) for index in range(30)]
    if ragged:
        rows[-1] = rows[-1][:3]
    assert sum(map(len, rows)) > 40 and sum(len(row) == 3 for row in rows) <= 1, (
        'The ordinary three-column reader cannot recognize this as an ordinary complete XYE table'
    )
    path.write_text(''.join(' '.join(map(str, row)) + '\n' for row in [first, *rows]))
    actual, refusal = None, None
    try:
        actual = powder_rows(path)
    except (ValueError, RuntimeError) as error:
        refusal = str(error)
    if refusal is not None:
        # The pathname itself contains both "ambiguous" and "table".
        details = refusal.lower().replace(str(path).lower(), '').replace(path.name, '')
        names_both_layouts = re.search(
            r'\b(?:grid|packed|start[,\s/-]+step[,\s/-]+(?:and\s+)?end)\b', details
        ) and re.search(r'\b(?:xye|table|observations?)\b', details)
        names_unsupported_shape = re.search(
            r'\b(?:four|4|more than (?:three|3))[ -]+(?:numeric )?(?:columns?|fields?)\b',
            details,
        ) and re.search(
            r'\b(?:unsupported|not (?:support\w*|accepted)|cannot (?:read|handle|accept))\b',
            details,
        )
        states_three_column_limit = re.search(
            r'\b(?:only|at most|up to|expect\w*|maximum of) (?:three|3) (?:numeric )?columns?\b',
            details,
        )
        assert path.name in refusal and (
            names_both_layouts or names_unsupported_shape or states_three_column_limit
        ), (
            'The refusal names the file and distinguishes packed data from XYE observations '
            f'or states the unsupported column shape or three-column limit: {refusal}'
        )
    else:
        assert actual == [first, *(row[:3] for row in rows)], (
            'If read as observations, keep every authored row instead of guessing a packed grid'
        )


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
