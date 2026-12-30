"""The first native save distinguishes a copied fixed input from a conversion."""

import math
import shutil

import edi
import gemmi
import pytest

from tests.integration.py import test_imported_site_images as sites

CELL = '_cell.length_a'
ANGLE = '_instrument.setup_monochromator_twotheta'
FIXTURES = sites.FIXTURES


def topas(directory):
    shutil.copytree(sites.LEGACY / 'topas', directory)
    source = sites._edited(
        directory / 'one.inp',
        [
            ('a @ 5.4', 'a 5.412345678'),
            ('site Si1 x shared_x 0.19', 'site Si1 x 0.123456789'),
            ('scale 0.008', 'scale 0.008\n        CS_L(123.456789)'),
        ],
    )
    # TOPAS CS_L is nm; the size width in degrees is lambda/D times 180/pi.
    expected = 1.5405981 / (10 * 123.456789) * 180 / math.pi
    return source, 5.412345678, ('_microstructure.size_lorentz', expected)


def fullprof(directory):
    shutil.copytree(FIXTURES / 'instrument_resolution/fullprof/cw-1', directory)
    source = sites._edited(
        directory / 'case.pcr',
        [
            ('5.411880   5.411880   5.411880', '5.412345678   5.412345678   5.412345678'),
            ('55.500 0.7899', '55.500 0.87654321'),
        ],
    )
    (directory / 'case.dat').write_text(
        '! Synthetic observations\n' * 6 + ''.join(f'{x} 12 1\n' for x in range(20, 81))
    )
    return source, 5.412345678, (ANGLE, math.degrees(math.acos(math.sqrt(0.87654321))))


def gsas_ii(directory):
    directory.mkdir()
    crystal = sites.PNMA._replace(cell=(6.612345678, 5.4, 6.4))
    bundle = sites._gsas_ii_bundle(sites.OTHER, sites.SAME_X, crystal)
    bundle['histograms'][0]['sample'].update(
        radius_mm=200, displace_x=[17.123456789, False], displace_y=[0, False]
    )
    coefficient = -0.18 * 17.123456789 / (math.pi * 200)
    return (
        sites._gsas_ii_file(directory, bundle),
        6.612345678,
        ('_instrument.calib_sample_displacement', coefficient),
    )


def jana(directory):
    crystal = sites.PNMA._replace(cell=(6.612346, 5.4, 6.4))
    source = sites._jana(directory, sites.OTHER, sites.SAME_X, False, crystal)
    sites._edited(
        directory / 'one.m40', [('Si1       1  1   1 0.500000', 'Si1       1  1   10.4321098')]
    )
    # Jana ai is scaled by the multiplicity ratio 8/4 of this Pnma mirror site.
    return source, 6.612346, ('_atom_site.occupancy:Si1', 0.4321098 * 2)


def maud(directory):
    source = sites._maud(directory, sites.OTHER, sites.SAME_X, False)
    sites._edited(
        source,
        [
            ('_cell_length_a 6.6', '_cell_length_a 6.612345678'),
            (
                "_atom_type_symbol 'Si'\n_atom_site_occupancy 1",
                "_atom_type_symbol 'Si'\n_atom_site_occupancy 0.87654321",
            ),
        ],
    )
    # MAUD multiplies the scatterer's share by the site's unit occupancy.
    return source, 6.612345678, ('_atom_site.occupancy:Si1', 0.87654321)


def cryspy(directory):
    directory.mkdir()
    source = directory / 'source.rcif'
    shutil.copyfile(FIXTURES / 'project_imports/cryspy-pbso4.rcif', source)
    sites._edited(
        source,
        [
            ('_cell_length_a 8.479343(100)', '_cell_length_a 8.47934331'),
            ('0.187490   0.250000   0.167190', '0.187490   0.750000   0.167190123'),
        ],
    )
    # The inversion sends the other mirror plane back to the representative.
    return source, 8.47934331, ('_atom_site.fract_z:Pb', -0.167190123)


@pytest.mark.parametrize(
    'prepare',
    [topas, fullprof, gsas_ii, jana, maud, cryspy],
    ids=['TOPAS', 'FullProf', 'GSAS-II', 'Jana', 'MAUD', 'CrysPy'],
)
def test_foreign_fixed_inputs_and_conversions_keep_their_own_precision(tmp_path, prepare):
    source, given, (converted_tag, converted) = prepare(tmp_path / 'foreign')
    project = edi.Project.load(source)
    length = project.structures[0].cell.length_a
    assert (length.value, length.free, length.uncertainty) == (given, False, None), (
        'The foreign reader must pass the independently authored fixed cell value into the model'
    )
    target = tmp_path / 'native'
    project.save_as(target)
    structures = [
        gemmi.cif.read_file(str(path)).sole_block()
        for path in (target / 'structures').glob('*.edi')
    ]
    assert len(structures) == 1, (
        'The independently authored input has exactly one native structure'
    )
    tag, _, atom = converted_tag.partition(':')
    if atom:
        converted_values = [
            row[1] for row in structures[0].find(['_atom_site.id', tag]) if row[0] == atom
        ]
    else:
        converted_values = [
            row[0]
            for path in (target / 'experiments').glob('*.edi')
            for record in gemmi.cif.read_file(str(path))
            for row in record.find([tag])
        ]
    assert (structures[0].find_value(CELL), converted_values) == (
        repr(given),
        [f'{converted:.6g}'],
    ), f'The given cell keeps its exact digits and the converted {converted_tag} uses six digits'
    if prepare is topas:
        coordinate = [
            row[1]
            for row in structures[0].find(['_atom_site.id', '_atom_site.fract_x'])
            if row[0] == 'Si1'
        ]
        assert coordinate == ['0.123456789'], (
            'The TOPAS atom writer preserves the independent fixed fractional-coordinate token'
        )
    reopened = edi.Project.load(target).structures[0].cell.length_a
    assert (reopened.value, reopened.free) == (given, False), (
        'The first native save gives back the full fixed cell value after reopen'
    )


def saved_bank(project, destination):
    project.save_as(destination)
    banks = list((destination / 'experiments').glob('*.edi'))
    assert len(banks) == 1, 'The independently authored input writes one native bank'
    return gemmi.cif.read_file(str(banks[0])).sole_block()


def test_fullprof_fortran_wavelength_is_exact_and_coinciding_derived_angle_is_rounded(tmp_path):
    source, _, _ = fullprof(tmp_path / 'foreign')
    # FullProf converts Cthm to a monochromator angle. Put that identical
    # number into the unrelated fixed atomic displacement.
    angle = math.acos(math.sqrt(0.87654321)) * 180 / math.pi
    sites._edited(
        source,
        [
            (
                '0 7 1 0 0 0 1 0 0 0 0 1 0 0 0 0 0 0 0',
                '0 7 1 0 0 0 1 0 0 0 0 0 0 0 0 0 0 0 0',
            ),
            ('!  Resolution file for Pattern#   1\nlab6.irf\n', ''),
            ('1.540560 1.540560', '1.5405987D+00 1.540560'),
            ('0.36186', repr(angle)),
        ],
    )
    project = edi.Project.load(source)
    instrument = project.experiments[0].instrument
    wavelength = instrument.setup_wavelength
    assert (wavelength.value, wavelength.free) == (1.5405987, False), (
        'FullProf reads the independently written Fortran wavelength at full precision'
    )
    displacement = project.structures[0].atom_sites[0].adp_iso
    assert (displacement.value, displacement.free) == (angle, False), (
        'The unrelated authored number enters the model as a fixed atomic displacement'
    )
    assert instrument.setup_monochromator_twotheta.value == angle, (
        'The Cthm conversion and the unrelated authored token have identical binary values'
    )
    target = tmp_path / 'native'
    saved = saved_bank(project, target)
    structure = gemmi.cif.read_file(str(target / 'structures' / 'CeO2.edi')).sole_block()
    (displacement_text,) = (
        row[1] for row in structure.find(['_atom_site.id', '_atom_site.adp_iso']) if row[0] == 'CE'
    )
    actual = (saved.find_value('_instrument.setup_wavelength'), saved.find_value(ANGLE))
    assert (*actual, displacement_text) == ('1.5405987', '20.5708', repr(angle)), (
        'The direct wavelength and displacement retain their digits; the numerically equal '
        'converted angle uses six significant digits'
    )


def test_topas_calculated_line_area_ratio_uses_six_digits(tmp_path):
    source, _, _ = topas(tmp_path / 'foreign')
    sites._edited(
        source,
        [('la 1 lo 1.5405981', 'la 3 lo 1.5405981'), ('la 0.5 lo 1.544497', 'la 1 lo 1.544497')],
    )
    project = edi.Project.load(source)
    assert project.experiments[0].instrument.setup_wavelength_2_to_1_ratio.value == 1 / 3, (
        'The TOPAS reader computes the ratio from the two independently authored line areas'
    )
    saved = saved_bank(project, tmp_path / 'native')
    assert saved.find_value('_instrument.setup_wavelength_2_to_1_ratio') == '0.333333', (
        'The computed quotient stays at six significant digits through the first native save'
    )
