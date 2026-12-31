# SPDX-License-Identifier: BSD-3-Clause
"""Small faults of loading: alike block names, remarks, title bytes and packed counts."""

from __future__ import annotations

import warnings
from math import cos, radians, sin
from pathlib import Path

import edi
import pytest
from tests.fixtures.powder_reader_weights import TOF, fullprof

CIF = """data_same
_space_group_name_H-M_alt 'F m -3 m'
_cell_length_a {a}
_cell_length_b {a}
_cell_length_c {a}
_cell_angle_alpha 90
_cell_angle_beta 90
_cell_angle_gamma 90
loop_
_atom_site_label
_atom_site_type_symbol
_atom_site_fract_x
_atom_site_fract_y
_atom_site_fract_z
_atom_site_occupancy
_atom_site_B_iso_or_equiv
A1 {element} 0 0 0 1 0.5
"""

# The columns of the ILL's LaSrFeO4 list: h k l F2 su, the dataset code and five numbers not read.
INT = """LaSrFeO4 nuclear
(3i4,2F14.4,i5,4f8.2)
  0.83000   1   0
   1   0   1        2.2486        0.1761    1   12.81    0.00    0.00    0.00
  -1  -1  -8        0.9327        0.2404    1   34.98    0.00    0.00    0.00{remark}
   2   0   0        3.1000        0.3000{code}
"""

# Counts and uncertainties of 2theta 10 to 10.5 in 0.1 degree steps, in the manual's ESD fields.
GSAS = (
    '{title}\nBANK 1 6 2 CONST 1000.0 10.0 0 0 ESD\n'
    + ''.join(f'{100 + i:8d}{10 + i:8d}' for i in range(5))
    + '\n'
    + f'{105:8d}{15:8d}'
    + '\n'
)


def _write(path: Path, text: str) -> Path:
    path.write_bytes(text.encode('latin-1'))
    return path


def test_a_loaded_structure_that_replaces_another_is_said(tmp_path: Path) -> None:
    nickel = _write(tmp_path / 'ni.cif', CIF.format(a=3.52, element='Ni'))
    copper = _write(tmp_path / 'cu.cif', CIF.format(a=3.61, element='Cu'))
    project = edi.Project()
    with warnings.catch_warnings():
        warnings.simplefilter('error')
        project.structures.add_from_cif_path(nickel)
        project.structures.add_from_cif_path(nickel)
    with pytest.warns(match="another structure named 'same', and the loaded one replaces it"):
        project.structures.add_from_cif_path(copper)
    assert project.structures['same'].cell.length_a.value == 3.61


@pytest.mark.parametrize('lost', ['free', 'uncertainty', 'start_value', 'bond cutoff'])
def test_a_reloaded_structure_says_what_goes_with_the_old_one(tmp_path: Path, lost: str) -> None:
    nickel = _write(tmp_path / 'ni.cif', CIF.format(a=3.52, element='Ni'))
    project = edi.Project()
    project.structures.add_from_cif_path(nickel)
    count = len(project.structures)
    held = project.structures['same']
    length = held.cell.length_a
    if lost == 'free':
        length.free = True
    elif lost == 'uncertainty':
        length.uncertainty = 0.002
    elif lost == 'start_value':
        length.start_value = 3.5
    else:
        held.geom.bond_distance_inc = 0.3
    # Raised as an error, the warning comes before anything is replaced.
    with warnings.catch_warnings():
        warnings.simplefilter('error')
        with pytest.raises(UserWarning, match="another structure named 'same'"):
            project.structures.add_from_cif_path(nickel)
    kept = project.structures['same'].cell.length_a
    assert (kept.free, kept.uncertainty, kept.start_value) == (
        length.free,
        length.uncertainty,
        length.start_value,
    )
    assert project.structures['same'].geom.bond_distance_inc == held.geom.bond_distance_inc
    with pytest.warns(match='Free marks and settings'):
        project.structures.add_from_cif_path(nickel)
    assert project.structures['same'].cell.length_a.free is False
    assert len(project.structures) == count


MAGNET = """data_magnet
_space_group.name_h_m "P 1"
_space_group.it_number 1
_parent_space_group.name_H-M_alt "P 1"
_parent_space_group.IT_number 1
_parent_space_group.transform_Pp_abc a,b,c;0,0,0
_parent_space_group.child_transform_Pp_abc 1a,b,c;0,0,0
_parent_space_group.reference_setting standard
_parent_space_group.derived false
loop_
_parent_propagation_vector.id
_parent_propagation_vector.kxkykz
1 0,0,0
_cell.length_a 5
_cell.length_b 6
_cell.length_c 7
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
{extra}loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.wyckoff_letter
_atom_site.multiplicity
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
{column}A Co 0 0 0 a 1 1 0 Biso{cell}
loop_
_scattering_length.type_symbol
_scattering_length.length_fm
Co 0
loop_
_atom_site_moment.label
_atom_site_moment.crystalaxis_x
_atom_site_moment.crystalaxis_y
_atom_site_moment.crystalaxis_z
_atom_site_moment.symmform
{moment}
loop_
_magnetic_form_factor.type_symbol
_magnetic_form_factor.ion
_magnetic_form_factor.approximation
_magnetic_form_factor.j2_coefficient
Co Co2+ dipole 0
_edi.schema_version 4
"""
SPHERICAL = """_atom_site_moment.spherical_modulus
_atom_site_moment.spherical_polar
_atom_site_moment.spherical_azimuthal
A . . . Mx,My,Mz 1.2 50 33"""


def _magnet(path: Path, moment: str = SPHERICAL, **parts: str) -> Path:
    given = {'extra': '', 'column': '', 'cell': ''} | parts
    return _write(path, MAGNET.format(moment=moment, **given))


@pytest.mark.parametrize('first', ['spherical', 'along the axes'])
def test_the_same_moment_in_the_other_form_is_another_structure(
    tmp_path: Path, first: str
) -> None:
    spherical = _magnet(tmp_path / 'spherical.edi')
    project = edi.Project()
    project.structures.add_from_edi_path(spherical)
    moment = project.structures['magnet'].atom_site_moment['A']
    vector = [getattr(moment, f'crystalaxis_{axis}').value for axis in 'xyz']
    # Right angles, so 1.2 at 50 degrees from c and 33 from a has these components.
    polar, azimuthal = radians(50), radians(33)
    direction = [sin(polar) * cos(azimuthal), sin(polar) * sin(azimuthal), cos(polar)]
    assert vector == pytest.approx([1.2 * part for part in direction], abs=1e-12)
    axes = _magnet(tmp_path / 'axes.edi', 'A {!r} {!r} {!r} Mx,My,Mz'.format(*vector))
    one, other = (spherical, axes) if first == 'spherical' else (axes, spherical)
    project = edi.Project()
    with warnings.catch_warnings():
        warnings.simplefilter('error')
        project.structures.add_from_edi_path(one)
        project.structures.add_from_edi_path(one)
        held = project.structures['magnet']
        with pytest.raises(UserWarning, match="another structure named 'magnet'"):
            project.structures.add_from_edi_path(other)
    assert project.structures['magnet'] is held


@pytest.mark.parametrize(
    'parts',
    [
        {'extra': '_edi_crystal_identity.preserve yes\n'},
        {'column': '_edi_atom_site.fract_x_uncertainty\n', 'cell': ' .'},
    ],
    ids=['crystal identity', 'declared uncertainty'],
)
def test_a_saved_mark_that_goes_is_said(tmp_path: Path, parts: dict[str, str]) -> None:
    plain = _magnet(tmp_path / 'plain.edi')
    marked = _magnet(tmp_path / 'marked.edi', **parts)
    for one, other in ((plain, marked), (marked, plain)):
        project = edi.Project()
        with warnings.catch_warnings():
            warnings.simplefilter('error')
            project.structures.add_from_edi_path(one)
            project.structures.add_from_edi_path(one)
            with pytest.raises(UserWarning, match="another structure named 'magnet'"):
                project.structures.add_from_edi_path(other)


def test_an_empty_name_is_the_default_name(tmp_path: Path) -> None:
    copper = CIF.format(a=3.61, element='Cu').replace('data_same', 'data_structure')
    path = _write(tmp_path / 'cu.cif', copper)
    project = edi.Project()
    # Nothing goes with the empty structure of a new project.
    with warnings.catch_warnings():
        warnings.simplefilter('error')
        project.structures.add_from_cif_path(path)
    assert project.structures.names == ['structure']
    project = edi.Project()
    project.structures[''].cell.length_a = 3.52
    with pytest.warns(match="another structure named 'structure'"):
        project.structures.add_from_cif_path(path)
    assert project.structures.names == ['structure']


def test_two_structures_of_one_name_stay_after_a_rename(tmp_path: Path) -> None:
    project = edi.Project()
    project.structures.add_from_cif_path(
        _write(tmp_path / 'ni.cif', CIF.format(a=3.52, element='Ni'))
    )
    project.structures['same'].name = 'nickel'
    project.structures.add_from_cif_path(
        _write(tmp_path / 'cu.cif', CIF.format(a=3.61, element='Cu'))
    )
    assert {'nickel', 'same'} <= set(project.structures.names)


def _crystal(path: Path, beam_mode: str = 'constant wavelength') -> edi.BraggPdExperiment:
    return edi.ExperimentFactory.from_data_path(
        name='x',
        data_path=path,
        sample_form='single crystal',
        beam_mode=beam_mode,
        radiation_probe='neutron',
    )


@pytest.mark.parametrize('remark', ['', ' <- Dubious reflection', ' ! weak', '  # 3 weak'])
def test_a_remark_after_a_reflections_numbers_is_passed_over(tmp_path: Path, remark: str) -> None:
    path = _write(tmp_path / 'list.int', INT.format(remark=remark, code='    1'))
    assert list(_crystal(path).refln.intensity_meas) == [2.2486, 0.9327, 3.1]


@pytest.mark.parametrize('remark', ['', ' # 3 weak'])
def test_touching_columns_stay_apart_before_a_remark(tmp_path: Path, remark: str) -> None:
    row = f'{-10:4d}{-12:4d}{14:4d}{123456789.1234:14.4f}{12345678.1234:14.4f}{1:5d}'
    row += f'{12.81:8.2f}{0:8.2f}{0:8.2f}{0:8.2f}{remark}\n'
    path = _write(tmp_path / 'list.int', INT.format(remark='', code='') + row)
    refln = _crystal(path).refln
    at = list(refln.intensity_meas).index(123456789.1234)
    assert (refln.index_h[at], refln.index_k[at], refln.index_l[at]) == (-10, -12, 14)
    assert refln.intensity_meas_su[at] == 12345678.1234


def test_a_full_code_column_stays_apart_before_a_remark(tmp_path: Path) -> None:
    row = f'{1:4d}{0:4d}{1:4d}{2.2486:14.4f}{123456789.1234:14.4f}{12345:5d}'
    row += f'{12.0:8.2f}{0:8.2f}{0:8.2f}{0:8.2f} weak\n'
    header = ''.join(INT.splitlines(keepends=True)[:3])
    path = _write(tmp_path / 'list.int', header + row)
    assert list(_crystal(path).refln.intensity_meas_su) == [123456789.1234]


@pytest.mark.parametrize('tail', ['   12.81    0.0x    0.00    0.00', '   12.81 weak'])
def test_a_damaged_number_in_a_declared_column_is_refused(tmp_path: Path, tail: str) -> None:
    path = _write(tmp_path / 'list.int', INT.format(remark='', code='    1' + tail))
    with pytest.raises(edi.IoError, match=r'line 6: .* is not a valid number'):
        _crystal(path)


@pytest.mark.parametrize('beam_mode', ['constant wavelength', 'time-of-flight'])
@pytest.mark.parametrize('remark', [' # weak', ' weak'])
def test_a_number_before_a_remark_is_kept(tmp_path: Path, remark: str, beam_mode: str) -> None:
    wavelength = '  1.2500' if beam_mode == 'time-of-flight' else ''
    text = (
        'title\n(3i4,2f8.2)\n1.5 0 0\n'
        f'   1   0   2  523.12    4.23   2{wavelength}{remark}\n'
        f'  -3   4   0   71.50    1.75   3{wavelength}{remark}\n'
    )
    # Two dataset codes are two datasets, and the first is loaded.
    refln = _crystal(_write(tmp_path / 'list.int', text), beam_mode).refln
    assert (list(refln.intensity_meas), list(refln.intensity_meas_su)) == ([523.12], [4.23])


@pytest.mark.parametrize('beam_mode', ['constant wavelength', 'time-of-flight'])
@pytest.mark.parametrize('codes', [(2, 3), (1, 1)])
def test_a_number_that_stands_alone_is_never_parted(
    tmp_path: Path, codes: tuple[int, int], beam_mode: str
) -> None:
    flight = beam_mode == 'time-of-flight'
    rows = [('   1   0   2  523.12', '4.231024'), ('  -3   4   0   88.10', '12.341567')]
    text = 'title\n(3i4,2f8.2,i4)\n1.5 0 0\n'
    for (start, sigma), code, wavelength in zip(rows, codes, ('1.2500', '1.3750'), strict=True):
        text += f'{start}{sigma:>12}   {code}{"  " + wavelength if flight else ""} # weak\n'
    refln = _crystal(_write(tmp_path / 'list.int', text), beam_mode).refln
    # Two dataset codes are two datasets, and the first is loaded.
    count = len(set(codes))
    assert list(refln.intensity_meas_su) == [4.231024, 12.341567][: 3 - count]
    if flight:
        assert list(refln.wavelength) == [1.25, 1.375][: 3 - count]


@pytest.mark.parametrize('beam_mode', ['constant wavelength', 'time-of-flight'])
@pytest.mark.parametrize('tail', ['E-03', '5 weak', ' 5.5 weak', 'weak'])
def test_a_row_with_more_than_its_columns_is_refused(
    tmp_path: Path, tail: str, beam_mode: str
) -> None:
    text = f'title\n(3i4,2f8.2)\n1.5 0 0\n   1   0   212345.67    4.25{tail}\n'
    with pytest.raises(edi.IoError, match='line 4'):
        _crystal(_write(tmp_path / 'list.int', text), beam_mode)


@pytest.mark.parametrize('remark', ['-Dubious', ' 5.5weak'])
def test_text_that_touches_or_begins_as_a_number_is_refused(tmp_path: Path, remark: str) -> None:
    path = _write(tmp_path / 'list.int', INT.format(remark=remark, code='    1'))
    with pytest.raises(edi.IoError, match='line 5'):
        _crystal(path)


def test_a_word_in_place_of_the_dataset_code_is_refused(tmp_path: Path) -> None:
    path = _write(tmp_path / 'list.int', INT.format(remark='', code='    x'))
    with pytest.raises(edi.IoError, match="line 6: 'x' is not a valid number"):
        _crystal(path)


@pytest.mark.parametrize(
    'title',
    [
        'Sample at 50 K',
        'Sample\0\x01\x9b\0 at 50 K',
        'Sample\x1a at 50 K',
        'BANK\x011 6 2 CONST 0 0 0 0 ESD, 50 K',
    ],
)
def test_a_gsas_title_may_hold_any_byte(tmp_path: Path, title: str) -> None:
    path = _write(tmp_path / 'data.gsas', GSAS.format(title=title))
    kind = {'beam_mode': 'constant wavelength', 'radiation_probe': 'neutron'}
    data = edi.ExperimentFactory.from_data_path(name='x', data_path=path, **kind).data
    assert list(data.two_theta) == pytest.approx([10.0, 10.1, 10.2, 10.3, 10.4, 10.5])
    assert list(data.intensity_meas) == [100, 101, 102, 103, 104, 105]
    scan = tmp_path / 'scan'
    scan.mkdir()
    copy = scan / edi._edi._copy_scan_file(str(path), str(scan))
    assert b'\0' not in copy.read_bytes()
    again = edi.ExperimentFactory.from_data_path(name='x', data_path=copy, **kind).data
    assert list(again.intensity_meas_su) == [10, 11, 12, 13, 14, 15]


def test_packed_intensities_that_rise_keep_their_start_step_and_end(tmp_path: Path) -> None:
    rows = ''.join(' '.join(str(100 + 4 * i + j) for j in range(4)) + '\n' for i in range(20))
    path = _write(tmp_path / 'packed.xye', '0.5 0.01 1.29\n' + rows)
    with pytest.warns(match='read as start, step and end'):
        experiment = edi.ExperimentFactory.from_data_path(
            name='x', data_path=path, beam_mode='constant wavelength', radiation_probe='neutron'
        )
    assert list(experiment.data.intensity_meas) == list(range(100, 180))
    assert list(experiment.data.two_theta) == pytest.approx([0.5 + 0.01 * i for i in range(80)])


@pytest.mark.parametrize('remark', ['', ' weak'])
def test_a_row_one_place_off_its_columns_is_refused(tmp_path: Path, remark: str) -> None:
    row = f'{-10:4d}{-12:4d}{14:4d}{12345.67:8.2f}{1234.56:8.2f}{1:4d}{remark}\n'
    header = 'title\n(3i4,2f8.2,i4)\n1.5 0 0\n'
    path = _write(tmp_path / 'list.int', header + row)
    assert list(_crystal(path).refln.intensity_meas) == [12345.67]
    path = _write(tmp_path / 'moved.int', header + row + ' ' + row)
    with pytest.raises(edi.IoError, match=r'line [45]'):
        _crystal(path)


def test_a_remark_after_numbers_written_free_of_their_columns(tmp_path: Path) -> None:
    text = 'title\n(3i4,2f8.2,i4)\n1.5 0 0\n1 0 0 523.1 4.2 1 seen twice\n'
    refln = _crystal(_write(tmp_path / 'list.int', text)).refln
    assert (list(refln.intensity_meas), list(refln.intensity_meas_su)) == ([523.1], [4.2])


@pytest.mark.parametrize('first', ['0.5 0.01 0.89', '10 0.1 12.9'])
def test_a_table_of_four_columns_is_no_packed_stream(tmp_path: Path, first: str) -> None:
    rows = ''.join(f'{11.5 + i} {100 + i} 1.25 {7 + i}\n' for i in range(30))
    path = _write(tmp_path / 'table.xye', f'{first}\n{rows}')
    with pytest.raises(
        edi.IoError, match=r'30 lines of more than three numbers\. The file is ambiguous'
    ):
        edi.ExperimentFactory.from_data_path(
            name='x', data_path=path, beam_mode='constant wavelength', radiation_probe='neutron'
        )


@pytest.mark.parametrize('written', ['in columns', 'free'])
@pytest.mark.parametrize('beam_mode', ['constant wavelength', 'time-of-flight'])
@pytest.mark.parametrize('count', [5, 6, 7, 8, 11])
def test_a_remark_changes_no_number_whatever_the_format_declares(
    tmp_path: Path, count: int, beam_mode: str, written: str
) -> None:
    flight = beam_mode == 'time-of-flight'
    declared = [(4, 0), (4, 0), (4, 0), (10, 2), (8, 2), (4, 0)] + [(8, 4)] * 5
    rows = [
        [1, 0, 2, 523.12, 4.25, 2, 1.1234, 12.5, 0.5, 0.25, 0.125],
        [-3, 4, 0, 71.5, 1.75, 3, 0.9876, 13.5, 0.5, 0.25, 0.125],
    ]
    header = 'title\n(3i4,f10.2,f8.2' + ',i4' * (count > 5)
    header += f',{count - 6}f8.4' * (count > 6) + ')\n1.5 0 0\n'
    # With their codes the rows are two datasets, and the first is loaded; without, both are one.
    kept = rows[:1] if count > 5 else rows
    expected = [[row[column] for row in kept] for column in range(7)]
    for remark in ('', ' weak', ' ! weak', '  # seen 2 times'):
        text = header
        for row in rows:
            cells = [
                f'{value:{width if written == "in columns" else 0}.{places}f}'
                for value, (width, places) in zip(row[:count], declared, strict=False)
            ]
            text += ('' if written == 'in columns' else ' ').join(cells) + remark + '\n'
        path = _write(tmp_path / 'list.int', text)
        if flight and count < 7:
            with pytest.raises(edi.IoError, match='line 4'):
                _crystal(path, beam_mode)
            continue
        refln = _crystal(path, beam_mode).refln
        assert [list(refln.index_h), list(refln.index_k), list(refln.index_l)] == expected[:3]
        assert [list(refln.intensity_meas), list(refln.intensity_meas_su)] == expected[3:5]
        if flight:
            assert list(refln.wavelength) == expected[6]


@pytest.mark.parametrize('count', [5, 6, 7, 8])
def test_a_damaged_declared_number_is_refused_whatever_the_format(
    tmp_path: Path, count: int
) -> None:
    header = 'title\n(3i4,2f8.2' + ',i4' * (count > 5) + f',{count - 6}f8.4' * (count > 6)
    good = ['1', '0', '0', '523.1', '4.2', '1', '1.5', '2.5'][:count]
    for at in range(count):
        row = [*good[:at], good[at] + 'x', *good[at + 1 :], 'weak']
        path = _write(tmp_path / 'list.int', header + ')\n1.5 0 0\n' + ' '.join(row) + '\n')
        with pytest.raises(edi.IoError, match='line 4'):
            _crystal(path)


@pytest.mark.parametrize('left', ['', ' 180', ' 0 0 0', '\n0 0 0 0', ' 180\n0 0 0 0'])
@pytest.mark.parametrize('cut', [0, 1, 3])
def test_a_packed_file_with_values_after_its_grid_is_read(
    tmp_path: Path, left: str, cut: int
) -> None:
    counts = list(range(100, 180))
    rows = [' '.join(str(value) for value in counts[at : at + 4]) for at in range(0, 80, 4)]
    end = 0.5 + 0.01 * (79 - cut)
    path = _write(tmp_path / 'packed.xye', f'0.5 0.01 {end:.2f}\n' + '\n'.join(rows) + left + '\n')
    unread = cut + len(left.split())
    said = f'last {unread} value' if unread else 'read as start, step and end'
    with pytest.warns(match=said):
        experiment = edi.ExperimentFactory.from_data_path(
            name='x', data_path=path, beam_mode='constant wavelength', radiation_probe='neutron'
        )
    assert list(experiment.data.intensity_meas) == counts[: 80 - cut]


LIST = 'title\n{form}\n1.5 0 0\n{rows}'


def _codes_apart(path: Path, form: str, rows: list[str]) -> list[tuple[float, float]]:
    """Give F² and s.u. of the rows, which are all in one dataset."""
    text = LIST.format(form=form, rows=''.join(row + '\n' for row in rows))
    refln = _crystal(_write(path, text)).refln
    assert len(refln.index_h) == len(rows)
    return list(zip(refln.intensity_meas, refln.intensity_meas_su, strict=True))


@pytest.mark.parametrize('sigmas', [('4.231024', '12.340567'), ('12.340567', '4.231024')])
def test_a_format_line_of_another_list_changes_no_uncertainty(
    tmp_path: Path, sigmas: tuple[str, str]
) -> None:
    rows = [f'   1   0   2  523.12{sigmas[0]:>12}   1', f'   2   0   0 1234.50{sigmas[1]:>12}   1']
    for form in ('(3i4,2f8.2,i4)', '(3i4,f8.2,f12.6,i4)', '(3i4,2f8.2)'):
        assert _codes_apart(tmp_path / 'list.int', form, rows) == [
            (523.12, float(sigmas[0])),
            (1234.5, float(sigmas[1])),
        ]


@pytest.mark.parametrize('extra', ['', ',2f8.4', ',2i4,f8.4', ',f8.4,i4', ',i4,3f8.2'])
def test_a_field_too_many_in_the_format_changes_no_wavelength(tmp_path: Path, extra: str) -> None:
    rows = [
        '   1   0   2  523.12    4.231024       1  1.2500',
        '   2   0   0   88.10   12.341567       1  1.3750',
    ]
    for order in (rows, rows[::-1], rows[:1], rows[1:]):
        text = LIST.format(form=f'(3i4,2f8.2,i4{extra})', rows='\n'.join(order) + '\n')
        refln = _crystal(_write(tmp_path / 'list.int', text), 'time-of-flight').refln
        found = zip(refln.intensity_meas, refln.intensity_meas_su, refln.wavelength, strict=True)
        written = {523.12: (523.12, 4.231024, 1.25), 88.1: (88.1, 12.341567, 1.375)}
        assert list(found) == [written[float(row.split()[3])] for row in order]


def test_a_code_that_touches_the_uncertainty_stays_apart(tmp_path: Path) -> None:
    rows = ['   1   0   2  523.12    4.251024', '   2   0   0 1234.50   12.341024']
    assert _codes_apart(tmp_path / 'list.int', '(3i4,2f8.2,i4)', rows) == [
        (523.12, 4.25),
        (1234.5, 12.34),
    ]


def test_a_number_that_touches_the_code_leaves_the_columns(tmp_path: Path) -> None:
    rows = [  # the NiTe2O5 list of HB-3A: the direction cosines fill their columns
        '  -0  -9   0    8.31    4.28   1-0.07902 0.07822-0.57794',
        '   0  -6   0  154.24    8.23   1 0.08917 0.08864-0.38526',
    ]
    assert _codes_apart(tmp_path / 'list.int', '(3i4,2f8.2,i4,3f8.0)', rows) == [
        (8.31, 4.28),
        (154.24, 8.23),
    ]


@pytest.mark.parametrize('ins', [12, 14])
def test_a_gsas_file_beside_a_fullprof_project_may_have_any_title(
    tmp_path: Path, ins: int
) -> None:
    source = fullprof(tmp_path, ins)
    companion = tmp_path / 'fixed_1.dat'
    companion.write_bytes(b'Sample\x1a at 50 K, ' + companion.read_bytes())
    data = next(iter(edi.Project.load(source).experiments)).data
    assert list(data.time_of_flight) == [x for x, _, _ in TOF]
