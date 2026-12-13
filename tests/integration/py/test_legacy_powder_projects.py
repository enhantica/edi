"""Model and measured-data contracts for powder projects from other programs."""

from __future__ import annotations

import csv
import math
import re
import shutil
from pathlib import Path

import edi
import numpy as np
import pytest

FIXTURES = Path(__file__).resolve().parents[2] / 'fixtures' / 'legacy_powder_projects'
SUFFIXES = {'maud': 'par', 'topas': 'inp', 'gsas': 'exp', 'jana': 'm50'}
OBSERVATIONS = (
    (18.25, 121, 3.5),
    (18.50, 90, 6),
    (18.75, 104, 8),
    (19.00, 110, 5),
    (19.25, 144, 9),
    (19.50, 100, 4),
    (19.75, 101, 2),
    (20.00, 85, 7),
)
INSTRUMENTS = {
    'maud': (1.5405981, 1.544497, 0.5),
    'topas': (1.5405981, 1.544497, 0.5),
    'gsas': (1.5405, 1.5443, 0.5),
    'jana': (1.54051, 1.54433, 0.497),
}


def _entry(program, stem='one', directory=FIXTURES):
    return directory / program / f'{stem}.{SUFFIXES[program]}'


def _normalized_group(value):
    return ''.join(value.split()).lower()


def _uiso(atom):
    return atom.adp_iso.value / (8 * math.pi**2) if atom.adp_type == 'Biso' else atom.adp_iso.value


def _phases(project, expected):
    assert len(project.experiments) == 1, 'Import must retain one powder experiment.'
    assert len(project.structures) == expected, 'Import must retain every declared structure.'
    bank = project.experiments[0]
    assert len(bank.linked_structures) == expected, (
        'The experiment must link each phase in the source model.'
    )
    keys = [link.structure_id for link in bank.linked_structures]
    assert len(set(keys)) == expected, 'Each phase must have its own experiment link.'
    return sorted(
        (project.structures[key] for key in keys),
        key=lambda structure: structure.cell.length_a.value,
    )


def _maud_rows(stem, kind):
    with (FIXTURES / 'maud' / f'{stem}.txt').open(encoding='ascii') as listing:
        return [row[1:] for row in csv.reader(listing, delimiter='|') if row[0] == kind]


def _assert_maud_listing(project, stem, count):
    phases = _phases(project, count)
    for phase, (_, group, *cell) in zip(phases, _maud_rows(stem, 'phase'), strict=True):
        names = ('length_a', 'length_b', 'length_c', 'angle_alpha', 'angle_beta', 'angle_gamma')
        assert [getattr(phase.cell, name).value for name in names] == pytest.approx(
            list(map(float, cell))
        ), 'Each MAUD phase must retain the cell read by MAUD.'
        assert _normalized_group(phase.space_group.name_h_m) == _normalized_group(group), (
            'Each imported phase must retain its MAUD space-group setting.'
        )
    for phase, (_, label, *values) in zip(phases, _maud_rows(stem, 'atom'), strict=True):
        assert len(phase.atom_sites) == 1, (
            'Each MAUD test phase has one site in the program listing.'
        )
        site = phase.atom_sites[label]
        x, y, z, occ, uiso_b = map(float, values[:5])
        assert (site.fract_x.value, site.fract_y.value, site.fract_z.value) == pytest.approx((
            x,
            y,
            z,
        )), 'A MAUD site must preserve the coordinates reported by the program.'
        assert site.occupancy.value == pytest.approx(occ), (
            'A MAUD site must retain its listed chemical occupancy.'
        )
        assert _uiso(site) == pytest.approx(uiso_b / (8 * math.pi**2)), (
            'A MAUD site must retain its listed isotropic displacement in equivalent units.'
        )
        assert (site.fract_x.free, site.fract_y.free, site.fract_z.free) == tuple(
            flag == 'true' for flag in values[5:8]
        ), 'A MAUD site must retain the coordinate flags reported by the program.'


def _assert_gsas_listing(project, stem, count):
    phases = _phases(project, count)
    listing = (FIXTURES / 'gsas' / f'{stem}.txt').read_text(encoding='ascii').splitlines()
    atom_header = next(i for i, line in enumerate(listing) if line.startswith('phase|atom|'))
    constraints = next(i for i, line in enumerate(listing) if line.startswith('atom constraints:'))
    cells = csv.DictReader(listing[:atom_header], delimiter='|')
    atoms = list(csv.DictReader(listing[atom_header:constraints], delimiter='|'))
    axes = ('length_a', 'length_b', 'length_c', 'angle_alpha', 'angle_beta', 'angle_gamma')
    for phase, cell in zip(phases, cells, strict=True):
        expected = [float(cell[tag]) for tag in ('a', 'b', 'c', 'alpha', 'beta', 'gamma')]
        values = [getattr(phase.cell, axis).value for axis in axes]
        assert values == pytest.approx(expected, abs=1e-6), (
            'The imported cell must agree with the EXPGUI phase listing.'
        )
        assert phase.cell.length_a.free == bool(int(cell['cellFree'])), (
            'The imported cell must retain the cell flag listed by EXPGUI.'
        )
        assert _normalized_group(phase.space_group.name_h_m) == _normalized_group(cell['group']), (
            'The imported setting must agree with the EXPGUI phase listing.'
        )
        reported = {row['label'].upper(): row for row in atoms if row['phase'] == cell['phase']}
        assert len(phase.atom_sites) == len(reported), (
            'The imported structure must preserve every atom listed by EXPGUI.'
        )
        for atom in phase.atom_sites:
            row = reported[atom.id.upper()]
            xy = (atom.fract_x.value, atom.fract_y.value)
            if row['label'] == 'CA1':
                assert tuple(f'{value:.6f}' for value in xy) == (row['x'], row['y']), (
                    'The first calcium site must match the six-place EXPGUI listing.'
                )
            else:
                assert xy == pytest.approx((float(row['x']), float(row['y']))), (
                    'Each other GSAS atom must keep its listed x and y coordinates.'
                )
            assert (atom.fract_z.value, atom.occupancy.value) == pytest.approx((
                float(row['z']),
                float(row['occupancy']),
            )), 'Each GSAS atom must keep its listed z coordinate and chemical occupancy.'
            assert atom.type_symbol.upper() == row['type'].upper(), (
                'Each GSAS atom must keep its listed scattering element.'
            )
            assert atom.adp_iso.free == bool(int(row['uFree'])), (
                'Each GSAS atom must keep its listed isotropic displacement flag.'
            )
            assert _uiso(atom) == pytest.approx(float(row['Uiso'])), (
                'Each GSAS atom must keep its listed isotropic displacement in equivalent units.'
            )
            assert atom.occupancy.free == bool(int(row['occFree'])), (
                'Each GSAS atom must keep its listed occupancy flag.'
            )


@pytest.mark.parametrize('program', SUFFIXES)
def test_legacy_powder_project_values_and_measured_rows(program, tmp_path):
    source_dir = tmp_path / 'sources'
    shutil.copytree(FIXTURES / program, source_dir / program)
    source = _entry(program, directory=source_dir)
    project = edi.Project.load(source)
    (phase,) = _phases(project, 1)
    if program == 'gsas':
        _assert_gsas_listing(project, 'one', 1)
    elif program == 'maud':
        _assert_maud_listing(project, 'one', 1)
        assert phase.cell.length_a.free and not phase.cell.length_b.free, (
            'The MAUD cell must retain its explicitly free and fixed lengths.'
        )
    else:
        assert phase.cell.length_a.value == pytest.approx(5.4) and phase.cell.length_a.free, (
            'Import must keep the free lattice length given for the powder structure.'
        )
        assert phase.cell.length_b.value == pytest.approx(6.1) and not phase.cell.length_b.free, (
            'Import must keep the fixed lattice length fixed.'
        )
        assert phase.space_group.name_h_m == 'P 1', 'Import must preserve the stated space group.'
        silicon = phase.atom_sites['Si1']
        actual = (silicon.fract_x.value, silicon.fract_y.value, silicon.fract_z.value)
        assert actual == pytest.approx((0.19, 0.27, 0.31)), (
            'Import must preserve the position of the silicon site.'
        )
        assert silicon.occupancy.value == pytest.approx(0.71) and not silicon.occupancy.free, (
            'Import must preserve the partial chemical occupancy and its fixed state.'
        )
        if program != 'jana':
            assert silicon.fract_x.free and not silicon.fract_y.free, (
                'Import must distinguish free and fixed coordinates of the same atom.'
            )
    saved = tmp_path / 'native'
    project.save_as(saved)
    shutil.rmtree(source_dir)
    reopened = edi.Project.load(saved)
    data = reopened.experiments[0].data
    actual = np.column_stack((data.axis(), data.intensity_meas, data.intensity_meas_su))
    observations = OBSERVATIONS
    if program == 'maud':
        observations = [
            (float(position), float(count), 1 / float(weight))
            for position, count, weight in _maud_rows('one', 'point')
        ]
    np.testing.assert_allclose(
        actual,
        observations,
        rtol=2e-7,
        atol=1e-8,
        err_msg='Native reopen must keep the measured positions, counts and uncertainties.',
    )


def _constraint_sites(project, program):
    if program == 'jana':
        (phase,) = _phases(project, 1)
        return phase.atom_sites['Si1'], phase.atom_sites['Ge1']
    primary, secondary = _phases(project, 2)
    assert secondary.cell.length_a.value == pytest.approx(9.47 if program == 'gsas' else 5.7), (
        'The second phase must retain its own cell beside the cross-phase relation.'
    )
    if program == 'gsas':
        return (
            next(atom for atom in primary.atom_sites if atom.id.upper() == 'CA1'),
            next(atom for atom in secondary.atom_sites if atom.id.upper() == 'CA1'),
        )
    return primary.atom_sites['Si1'], secondary.atom_sites['Ge1']


def _assert_shift(project, first, second, field, delta, ratio):
    a, b = getattr(first, field), getattr(second, field)
    assert a.free != b.free, 'A tied pair must expose exactly one independent free parameter.'
    master, follower = (a, b) if a.free else (b, a)
    gain = ratio if a.free else 1 / ratio
    follower_before = follower.value
    master.value += delta
    project.analysis.calculate()
    assert follower.value == pytest.approx(follower_before + gain * delta, abs=1e-8), (
        'The next calculation must propagate the signed, scaled source shift.'
    )


@pytest.mark.parametrize(
    ('program', 'stem', 'field', 'delta', 'ratio'),
    [
        ('maud', 'two', 'adp_iso', 0.02, 2),
        ('topas', 'two', 'fract_x', 0.02, 1),
        ('gsas', 'two', 'fract_z', 0.0002, -2),
        ('jana', 'one', 'adp_iso', 0.001, 1),
    ],
    ids=['maud', 'topas', 'gsas', 'jana'],
)
def test_legacy_powder_project_preserves_the_constraint(
    program, stem, field, delta, ratio, tmp_path
):
    source = _entry(program, stem)
    project = edi.Project.load(source)
    if program == 'gsas':
        _assert_gsas_listing(project, stem, 2)
    if program == 'maud':
        _assert_maud_listing(project, stem, 2)
        ((_, _, _, multiplier),) = _maud_rows(stem, 'Biso-tie')
        ratio = float(multiplier)
    first, second = _constraint_sites(project, program)
    if program in {'maud', 'jana'}:
        assert first.adp_type == second.adp_type, (
            'The linked isotropic displacement parameters must use the same representation.'
        )
        if program == 'jana':
            assert _uiso(first) == _uiso(second) == pytest.approx(0.013), (
                'The Jana restriction must preserve the listed shared Uiso.'
            )
    _assert_shift(project, first, second, field, delta, ratio)
    saved = tmp_path / 'native'
    project.save_as(saved)
    reopened = edi.Project.load(saved)
    _assert_shift(reopened, *_constraint_sites(reopened, program), field, delta, ratio)


@pytest.mark.parametrize('program', SUFFIXES)
def test_legacy_powder_project_keeps_instrument_values(program):
    project = edi.Project.load(_entry(program))
    bank = project.experiments[0]
    instrument = bank.instrument
    actual = (
        instrument.setup_wavelength.value,
        instrument.setup_wavelength_2.value,
        instrument.setup_wavelength_2_to_1_ratio.value,
    )
    expected = INSTRUMENTS[program]
    if program == 'maud':
        (w1, i1), (w2, i2) = [tuple(map(float, row)) for row in _maud_rows('one', 'line')]
        expected = (w1, w2, i2 / i1)
    assert actual == pytest.approx(expected), (
        'The imported experiment must retain both line wavelengths and their intensity ratio.'
    )
    if program == 'topas':
        assert instrument.calib_twotheta_offset.value == pytest.approx(-0.035), (
            'Zero_Error must set the imported angular zero, including its sign.'
        )
        assert instrument.calib_twotheta_offset.free, (
            'The named TOPAS zero parameter must be free.'
        )
        assert instrument.setup_monochromator_twotheta.value == pytest.approx(26.6), (
            'LP_Factor must keep the fixed monochromator angle.'
        )
    if program == 'gsas':
        assert instrument.calib_twotheta_offset.value == pytest.approx(-0.037), (
            'The EXPGUI zero of -3.7 centidegrees must become -0.037 degrees.'
        )


def _instrument_control(program, suffix):
    project = edi.Project(name='instrument-control')
    bank = edi.ExperimentFactory.from_scratch(
        name='bank',
        beam_mode='constant wavelength',
        radiation_probe='xray',
        peak_type='cwl_tch_pseudo_voigt_fcj',
    )
    project.experiments.add(bank)
    control = project.experiments['bank']
    control.load_instrument_file(str(FIXTURES / program / f'lab.{suffix}'))
    return project, control


@pytest.mark.parametrize(('program', 'suffix'), [('maud', 'par'), ('gsas', 'prm')])
def test_legacy_powder_project_matches_paired_instrument_reader(program, suffix):
    project = edi.Project.load(_entry(program))
    imported = project.experiments[0]
    control_project, control = _instrument_control(program, suffix)
    for category, names in [
        ('instrument', ('setup_wavelength', 'setup_wavelength_2', 'calib_twotheta_offset')),
        ('instrument_profile', ('broad_gauss_u', 'broad_gauss_v', 'broad_gauss_w')),
    ]:
        actual = [getattr(getattr(imported, category), name).value for name in names]
        expected = [getattr(getattr(control, category), name).value for name in names]
        assert actual == pytest.approx(expected), (
            f'Project import must agree with the paired instrument reader for {category}.{names}.'
        )
    assert len(control_project.experiments) == 1, 'The control represents the same single bank.'


@pytest.mark.parametrize(
    ('program', 'suffix', 'expected_u'),
    [('maud', 'par', 0.002312246), ('gsas', 'prm', 2 * 8 * math.log(2) / 10_000)],
)
def test_legacy_instrument_controls_have_nonzero_gaussian_u(program, suffix, expected_u):
    project, control = _instrument_control(program, suffix)
    assert control.instrument_profile.broad_gauss_u.value == pytest.approx(expected_u), (
        'The instrument reference must exercise a nonzero Gaussian term in native units.'
    )
    assert len(project.experiments) == 1, 'Each reference must load as one instrument bank.'


@pytest.mark.parametrize(
    ('program', 'anchor', 'replacement', 'diagnostic'),
    [
        (
            'maud',
            '#end_subordinateObject_Silicon',
            (
                '#subordinateObject_Warren\n_riet_planar_defect Warren\n'
                '_riet_deformation_fault_intrinsic 0.0058(1)\n#end_subordinateObject_Warren\n'
                '#end_subordinateObject_Silicon'
            ),
            r'Warren|planar.defect|deformation.fault',
        ),
        ('topas', '    bkg', '    Divergence(0.5)\n    bkg', r'Divergence'),
        ('gsas', ' EXPR NPHAS     1', ' EXPR NPHAS     2', r'magnetic'),
        ('jana', 'unitsnumb 1', 'qi 0.125 0 0\nunitsnumb 1', r'\bqi\b|superspace|modulation'),
    ],
    ids=SUFFIXES,
)
def test_legacy_powder_project_names_unrepresentable_feature(
    program, anchor, replacement, diagnostic, tmp_path
):
    shutil.copytree(FIXTURES / program, tmp_path / program)
    path = _entry(program, directory=tmp_path)
    original = path.read_text(encoding='ascii')
    assert original.count(anchor) == 1, 'The refusal fixture must change exactly one feature.'
    path.write_text(original.replace(anchor, replacement), encoding='ascii')
    with pytest.raises(edi.IoError, match=rf'(?i){diagnostic}'):
        edi.Project.load(path)


@pytest.mark.parametrize(
    ('program', 'companion'),
    [('topas', 'observed.xye'), ('gsas', 'observed.fxye'), ('jana', 'one.m90')],
)
def test_legacy_powder_project_names_missing_observations(program, companion, tmp_path):
    shutil.copytree(FIXTURES / program, tmp_path / program)
    (tmp_path / program / companion).unlink()
    with pytest.raises(edi.IoError, match=rf'(?i){re.escape(companion)}'):
        edi.Project.load(_entry(program, directory=tmp_path))


def test_jana_project_names_unsupported_polarization_setting(tmp_path):
    shutil.copytree(FIXTURES / 'jana', tmp_path / 'jana')
    pattern = tmp_path / 'jana' / 'one.m90'
    original = pattern.read_text(encoding='ascii')
    wavelength = 'lambda 1.54178\n'
    assert original.count(wavelength) == 1, (
        'The polarization case must extend the sole wavelength record.'
    )
    polarized = 'lambda 1.54178 lpfactor 2 monangle 13.2881 perfmono 0.5\n'
    pattern.write_text(original.replace(wavelength, polarized), encoding='ascii')
    with pytest.raises(edi.IoError, match=r'(?i)\bone\.m90:4:.*\blpfactor\s+2\b'):
        edi.Project.load(_entry('jana', directory=tmp_path))
