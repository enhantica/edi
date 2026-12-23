"""An atom that a file gives on any image of its special position keeps its place in the crystal.

The expected places come from the space group's operations as gemmi lists them, and the expected
patterns from the same crystal written with another, equivalent, point.
"""

import json
import re
import shutil
from pathlib import Path

import edi
import gemmi
import numpy as np
import pytest

FIXTURES = Path(__file__).resolve().parents[2] / 'fixtures'
LEGACY = FIXTURES / 'legacy_powder_projects'
# Position 4c of Pnma lies on the mirror planes y = 1/4 and y = 3/4. International Tables list it
# first as (x, 1/4, z), so this point is another of its images.
IMAGE = (0.0654, 0.75, 0.6834)
OTHER = (0.1875, 0.25, 0.1672)
# The first site's x is the second's, for the files that tie the two.
SAME_X = (0.0654, 0.25, 0.1672)
CELL = (6.6, 5.4, 6.4)  # its 101 reflection is at 19.3 degrees for Cu K-alpha
# The mirror plane leaves U13 free, and half of the operations of the group change its sign.
TENSOR = (0.012, 0.010, 0.015, 0, 0.004, 0)


def _images(group, point):
    operations = gemmi.SpaceGroup(group).operations()
    return [np.array(operation.apply_to_xyz(list(point))) for operation in operations]


def _assert_same_place(site, point, group='P n m a'):
    held = np.array([site.fract_x.value, site.fract_y.value, site.fract_z.value])
    shifts = [held - image for image in _images(group, point)]
    distance = min(np.abs(shift - np.round(shift)).max() for shift in shifts)
    assert distance < 1e-5, f'{held} is no image of {point}: the atom has left its place'


def _edited(source, edits):
    text = source.read_text(encoding='utf-8')
    for record, replacement in edits:
        assert text.count(record) == 1, f'The source must contain one {record!r} record.'
        text = text.replace(record, replacement)
    source.write_text(text, encoding='utf-8')
    return source


def _numbers(values, width, places):
    return ''.join(f'{value:{width}.{places}f}' for value in values)


def _cryspy(directory, first, second, tied):
    assert not tied, 'cryspy projects tie no coordinates here'
    source = directory / 'image.rcif'
    shutil.copy(FIXTURES / 'project_imports/cryspy-pbso4.rcif', source)
    rows = [
        ('0.187490   0.250000   0.167190', '   '.join(f'{value:.6f}' for value in first)),
        ('0.065410   0.250000   0.683400', '   '.join(f'{value:.6f}' for value in second)),
    ]
    return _edited(source, rows)


def _topas(directory, first, second, tied):
    shutil.copytree(LEGACY / 'topas', directory, dirs_exist_ok=True)
    x = 'x shared_x' if tied else 'x'
    sites = [
        f'site {label} {x} {point[0]} y {point[1]} z {point[2]} occ {kind} 1 beq 0.4'
        for label, kind, point in (('Si1', 'Si', first), ('Ge1', 'Ge', second))
    ]
    return _edited(
        directory / 'one.inp',
        [
            ('"P 1"', '"P n m a"'),
            ('a @ 5.4', f'a {CELL[0]}'),
            ('b 6.1', f'b {CELL[1]}'),
            ('c 7.2', f'c {CELL[2]}'),
            ('al 86', 'al 90'),
            ('be 92', 'be 90'),
            ('ga 95', 'ga 90'),
            (
                'site Si1 x shared_x 0.19 y 0.27 z 0.31 occ Si .71 beq 0.24',
                '\n        '.join(sites),
            ),
        ],
    )


def _maud_atom(label, kind, point, note):
    free = '(1) #ref7' if note == 'leads' else ' #equalTo 1 * #ref7' if note == 'follows' else ''
    return f"""#subordinateObject_{label}
_atom_site_label '{label}'
_atom_site_type_symbol dummy
_atom_site_fract_x {point[0]}{free}
_atom_site_fract_y {point[1]}
_atom_site_fract_z {point[2]}
_atom_site_occupancy 1
_atom_site_B_iso_or_equiv 0.4
#subordinateObject_{kind}
_rg_site_scatterer '{kind}'
_atom_type_symbol '{kind}'
_atom_site_occupancy 1
#end_subordinateObject_{kind}
#end_subordinateObject_{label}
"""


def _maud(directory, first, second, tied):
    shutil.copytree(LEGACY / 'maud', directory, dirs_exist_ok=True)
    source = directory / 'one.par'
    text = source.read_text(encoding='ascii')
    start = text.index('#subordinateObject_Si1\n')
    end = text.index('#end_subordinateObject_Atomic Structure')
    atoms = _maud_atom('Si1', 'Si', first, 'leads' if tied else '')
    atoms += _maud_atom('Ge1', 'Ge', second, 'follows' if tied else '')
    source.write_text(text[:start] + atoms + text[end:], encoding='ascii')
    return _edited(
        source,
        [
            ("'P1'", "'P n m a'"),
            ('_cell_length_a 5.4(1)', f'_cell_length_a {CELL[0]}'),
            ('_cell_length_b 6.1', f'_cell_length_b {CELL[1]}'),
            ('_cell_length_c 7.2', f'_cell_length_c {CELL[2]}'),
            ('_cell_angle_alpha 86', '_cell_angle_alpha 90'),
            ('_cell_angle_beta 92', '_cell_angle_beta 90'),
            ('_cell_angle_gamma 95', '_cell_angle_gamma 90'),
        ],
    )


def _gsas(directory, first, second, tied):
    shutil.copytree(LEGACY / 'gsas', directory, dirs_exist_ok=True)
    source = directory / 'one.exp'
    kept = [
        line
        for line in source.read_text(encoding='ascii').splitlines()
        if not re.match(r'CRS1  (AT|ABC   |ANGLES|SG SYM)|CRS1   NATOM', line)
    ]
    flags = ' XU' if tied else '   '
    records = [
        'CRS1   NATOM    2',
        'CRS1  SG SYM  P n m a',
        'CRS1  ABC   ' + _numbers(CELL, 10, 6) + '    N    0',
        'CRS1  ANGLES' + _numbers((90, 90, 90), 10, 4),
        'CRS1  AT  1A  CA      ' + _numbers((*first, 1), 10, 6) + 'CA1        4 000',
        'CRS1  AT  1B' + f'{0.006:10.6f}'.ljust(62) + 'I' + flags,
        'CRS1  AT  2A  O       ' + _numbers((*second, 1), 10, 6) + 'O2         4 000',
        'CRS1  AT  2B' + _numbers(TENSOR, 10, 6).ljust(62) + 'A' + flags,
    ]
    if tied:
        records.append('LNCN   1   1  1  1X     1.00001  2X     1.0000')
    last = next(i for i, line in enumerate(kept) if line.startswith('ZZZZ'))
    source.write_text('\n'.join(kept[:last] + records + kept[last:]) + '\n', encoding='ascii')
    return source


def _gsas_ii_bundle(first, second):
    source = FIXTURES / 'project_imports/metadata.gsas.json'
    bundle = json.loads(source.read_text(encoding='utf-8'))
    phase, histogram = bundle.pop('phase'), bundle.pop('histogram')
    phase['atoms'] = [
        ['Fe1', 'Fe', *first, 1, 0.006, *TENSOR],
        ['O2', 'O', *second, 1, 0.006, *TENSOR],
    ]
    phase['atom_flags'] = ['X', 'X']
    histogram['sample'] = {'scale': [10000, True]}
    histogram['links'] = [
        {'phase_index': 0, 'phase_scale': [1, False], 'size_um': 1, 'microstrain_ppm': 1000}
    ]
    histogram['observations'] = [[10 + 0.25 * i, 4, 0.25] for i in range(200)]
    return {**bundle, 'format': 'gsas-ii-powder-v2', 'phases': [phase], 'histograms': [histogram]}


def _gsas_ii_tie(variable):
    terms = [
        [1, {'name': variable, 'phase': 0, 'histogram': None, 'atom': atom}]
        for atom in ('Fe1', 'O2')
    ]
    return [{'terms': terms}]


def _gsas_ii_file(directory, bundle):
    source = directory / 'image.gsas.json'
    source.write_text(json.dumps(bundle), encoding='ascii')
    return source


def _gsas_ii(directory, first, second, tied):
    bundle = _gsas_ii_bundle(first, second)
    if tied:
        bundle['relations'] = _gsas_ii_tie('dAx')
    return _gsas_ii_file(directory, bundle)


def _jana(directory, first, second, tied):
    assert not tied, 'the Jana import reads no coordinate ties'
    shutil.copytree(LEGACY / 'jana', directory, dirs_exist_ok=True)
    source = _edited(
        directory / 'one.m50',
        [
            ('cell 5.4 6.1 7.2 86 92 95', 'cell {} {} {} 90 90 90'.format(*CELL)),
            ('spgroup P1 1 3', 'spgroup Pnma 62 3'),
            ('  restric Si1 12 Ge1\n', ''),
        ],
    )
    _edited(
        directory / 'one.m41',
        [
            (
                ' 5.400000 6.100000 7.200000 86.00000 92.00000 95.00000      100000',
                _numbers(CELL, 9, 6) + _numbers((90, 90, 90), 9, 5) + '      000000',
            )
        ],
    )
    model = directory / 'one.m40'
    text = model.read_text(encoding='ascii')
    # `ai` is the occupancy over the site's share of the general position: 4c of 8d gives 1/2.
    atoms = [
        'Si1       1  1   1' + _numbers((0.5, *first), 9, 6),
        f'{0.006:9.6f}'.ljust(60) + '0',
        'Ge1       2  2   1' + _numbers((0.5, *second), 9, 6),
        _numbers(TENSOR, 9, 6).ljust(60) + '000000',
    ]
    start, end = text.index('Si1'), text.index('-----')
    model.write_text(text[:start] + '\n'.join(atoms) + '\n' + text[end:], encoding='ascii')
    return source


EDI_EXPERIMENT = """data_powder
_edi.schema_version 3
_experiment_type.sample_form powder
_experiment_type.radiation_probe neutron
_experiment_type.scattering_type bragg
_experiment_type.beam_mode "constant wavelength"
_scattering_source.neutron_scattering_length sears1992
_peak_profile.function cwl_tch_pseudo_voigt
_instrument_profile.broad_gauss_u 0.036631
_instrument_profile.broad_gauss_v -0.068345
_instrument_profile.broad_gauss_w 0.131426
_instrument_profile.broad_lorentz_x 0
_instrument_profile.broad_lorentz_y 0
_peak_profile.cutoff_widths 20
_instrument.setup_wavelength 1.54822
_instrument.calib_twotheta_offset 0
loop_
_linked_structure.structure_id
_linked_structure.scale
image 1
loop_
_data.two_theta
_data.intensity_meas
_data.intensity_meas_su
"""


def _edi_project(directory, group, cell, atoms, tensors=''):
    lengths = ''.join(
        f'_cell.length_{axis} {value}\n' for axis, value in zip('abc', cell, strict=True)
    )
    structure = f"""data_image
_edi.schema_version 3
_space_group.name_h_m "{group}"
{lengths}_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.wyckoff_letter
_atom_site.adp_type
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
{atoms}{tensors}"""
    for folder, name, text in (
        ('structures', 'image', structure),
        (
            'experiments',
            'powder',
            EDI_EXPERIMENT + ''.join(f'{10 + 0.25 * i} 0 1\n' for i in range(200)),
        ),
    ):
        (directory / folder).mkdir(parents=True)
        (directory / folder / f'{name}.edi').write_text(text, encoding='utf-8')
    return directory


def _edi(directory, first, second, tied):
    assert not tied, 'a project file holds its ties outside the structure'
    atoms = 'Ca1 Ca c Biso {} {} {} 1 0.4\n'.format(*first)
    atoms += 'O2 O . Uani {} {} {} 1 0\n'.format(*second)
    tensors = 'loop_\n_atom_site_aniso.id\n'
    tensors += ''.join(
        f'_atom_site_aniso.adp_{suffix}\n' for suffix in ('11', '22', '33', '12', '13', '23')
    )
    tensors += 'O2 ' + ' '.join(map(str, TENSOR)) + '\n'
    return _edi_project(directory / 'project', 'P n m a', CELL, atoms, tensors)


WRITERS = {
    'cryspy': _cryspy,
    'topas': _topas,
    'maud': _maud,
    'gsas': _gsas,
    'gsas-ii': _gsas_ii,
    'jana': _jana,
    'edi': _edi,
}


def _calculated(program, directory, first, second):
    directory.mkdir()
    project = edi.Project.load(WRITERS[program](directory, first, second, tied=False))
    project.analysis.calculate()
    pattern = np.array(project.experiments[0].data.intensity_calc, dtype=float)
    return project.structures[0].atom_sites, pattern


@pytest.mark.parametrize('program', WRITERS)
def test_atom_on_another_image_keeps_its_place_and_the_pattern(program, tmp_path):
    sites, pattern = _calculated(program, tmp_path / 'image', OTHER, IMAGE)
    _assert_same_place(sites[0], OTHER)
    _assert_same_place(sites[1], IMAGE)
    # The inversion centre at the origin takes the point to y = 1/4 and leaves a tensor as it is,
    # so a file with that point describes the same crystal.
    inverted = tuple(round(1 - value, 4) for value in IMAGE)
    _, expected = _calculated(program, tmp_path / 'inverted', OTHER, inverted)
    assert np.ptp(expected) > 0, 'The scan must cover a reflection of the crystal.'
    np.testing.assert_allclose(
        pattern,
        expected,
        rtol=0,
        atol=1e-6 * np.ptp(expected),
        err_msg='One crystal must give one pattern whichever image of an atom its file lists.',
    )


@pytest.mark.parametrize('program', ['topas', 'maud', 'gsas', 'gsas-ii'])
def test_tied_coordinate_of_another_image_moves_as_in_its_file(program, tmp_path):
    project = edi.Project.load(WRITERS[program](tmp_path, SAME_X, IMAGE, tied=True))
    first, second = project.structures[0].atom_sites
    assert first.fract_x.free and not second.fract_x.free, (
        'The tied pair must keep one independent coordinate.'
    )
    step = 0.01
    first.fract_x.value += step
    project.analysis.calculate()
    # The file ties the two x values, so both atoms move by the same step along its x axis.
    _assert_same_place(first, (SAME_X[0] + step, *SAME_X[1:]))
    _assert_same_place(second, (IMAGE[0] + step, *IMAGE[1:]))


def test_refined_coordinate_keeps_its_flag_and_uncertainty_on_another_axis(tmp_path):
    # Position 4l of P4/mmm is (x, 0, 0) first; the fourfold axis also puts it on (0, x, 0).
    point = (0, 0.3, 0)
    source = _edi_project(
        tmp_path / 'project',
        'P 4/m m m',
        (6.6, 6.6, 6.4),
        'Ca1 Ca a Biso 0 0 0 1 0.4\nO2 O . Biso 0 0.300(2) 0 1 0.4\n',
    )
    project = edi.Project.load(source)
    site = project.structures[0].atom_sites[1]
    _assert_same_place(site, point, 'P 4/m m m')
    assert site.fract_x.free and not site.fract_y.free, (
        'The refined coordinate of the file must be the refined coordinate of the site.'
    )
    assert site.fract_x.uncertainty == pytest.approx(0.002), (
        'A rotation of the crystal must not change the uncertainty of a coordinate.'
    )
    project.analysis.calculate()
    _assert_same_place(site, point, 'P 4/m m m')


def test_gsas_ii_names_a_moment_given_on_a_turned_image(tmp_path):
    bundle = _gsas_ii_bundle(IMAGE, OTHER)
    operations = gemmi.SpaceGroup('P n m a').operations()
    bundle['phases'][0]['magnetic'] = {
        'group': 'P n m a',
        'operations': [operation.triplet() + ',+1' for operation in operations],
        'moments': [['Fe1', 'Fe', 0, 1, 0, [False, True, False]]],
    }
    with pytest.raises(edi.IoError, match=r"Fe1.*moment's axes"):
        edi.Project.load(_gsas_ii_file(tmp_path, bundle))


def test_gsas_ii_names_a_displacement_tie_on_a_turned_image(tmp_path):
    bundle = _gsas_ii_bundle(OTHER, IMAGE)
    bundle['relations'] = _gsas_ii_tie('AU11')
    with pytest.raises(edi.IoError, match=r'AU11 of O2.*another image'):
        edi.Project.load(_gsas_ii_file(tmp_path, bundle))
