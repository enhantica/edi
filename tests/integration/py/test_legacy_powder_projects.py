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

from tests.fixtures.legacy_powder_projects.maud import joint_fit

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


def _edited_source(tmp_path, program, stem, edits):
    directory = tmp_path / program
    directory.mkdir(parents=True)
    shutil.copytree(FIXTURES / program, directory / program)
    source = _entry(program, stem, directory)
    _edit_records(source, edits)
    return source


def _edit_records(path, edits):
    source = path.read_text(encoding='ascii')
    for record, replacement in edits:
        assert source.count(record) == 1, f'The source fixture must contain one {record!r} record.'
        source = source.replace(record, replacement)
    path.write_text(source, encoding='ascii')


def _import_and_reopen(source, tmp_path):
    yield edi.Project.load(source)
    native = tmp_path / 'native'
    edi.Project.load(source).save_as(native)
    yield edi.Project.load(native)


def test_maud_dataset_range_and_region_limit_calculated_residuals(tmp_path):
    # Steel16CrNi4.par and alzrc.par place these records on the dataset and its Region.
    limits = (
        "_pd_meas_dataset_id 'lab'\n"
        '_pd_proc_2theta_range_min 18.375\n_pd_proc_2theta_range_max 19.875'
    )
    region = (
        '#subordinateObject_Region 1\n'
        "_pd_proc_info_excluded_regions 'Region 1'\n"
        '_riet_excl_2theta_range_min 19.375\n_riet_excl_2theta_range_max 19.8\n'
        '#end_subordinateObject_Region 1\n'
    )
    source = _edited_source(
        tmp_path,
        'maud',
        'one',
        [
            ("_pd_meas_dataset_id 'lab'", limits),
            ('#subordinateObject_observed.xye', region + '#subordinateObject_observed.xye'),
            ('_riet_par_phase_scale_factor 0.6', '_riet_par_phase_scale_factor 0'),
        ],
    )
    axis, counts, sigma = np.asarray(OBSERVATIONS).T
    # The last in-range row also lies in the Region, away from either Region boundary.
    included = (axis > 18.375) & (axis < 19.875) & ((axis < 19.375) | (axis > 19.8))
    # Zero phase scale leaves only the source's constant background in each residual.
    expected_residuals = (counts[included] - 10.1) / sigma[included]
    for project in _import_and_reopen(source, tmp_path):
        bank = project.experiments[0]
        np.testing.assert_allclose(
            bank.data.axis(), axis, err_msg='MAUD must keep the original observation grid.'
        )
        project.analysis.calculate()
        np.testing.assert_array_equal(
            np.asarray(bank.data.calc_status),
            np.where(included, 'incl', 'excl'),
            err_msg='Calculate must apply both MAUD masks.',
        )
        residuals = (
            np.asarray(bank.data.intensity_meas) - np.asarray(bank.data.intensity_calc)
        ) / np.asarray(bank.data.intensity_meas_su)
        np.testing.assert_array_equal(
            np.isfinite(residuals),
            included,
            err_msg='Only observations inside both MAUD masks may have a finite residual.',
        )
        np.testing.assert_allclose(
            residuals[included],
            expected_residuals,
            err_msg='The MAUD residual set must use the source counts and standard uncertainties.',
        )


@pytest.mark.parametrize(
    ('limits', 'region', 'indices'),
    [
        (None, (19, 19.5), (0, 1, 2, 3, 5, 6, 7)),
        ((18.5, 19.875), None, (1, 2, 3, 4, 5)),
    ],
    ids=['region-on-rows', 'range-on-lower-row'],
)
def test_maud_mask_preserves_source_index_boundaries(limits, region, indices, tmp_path):
    # MAUD DiffrDataFile uses strict Region bounds and an end-exclusive dataset index.
    edits = [('  -0.01233059 #min', '  0 #min')]
    if limits is not None:
        dataset = "_pd_meas_dataset_id 'lab'"
        lo, hi = limits
        edits.append((
            dataset,
            f'{dataset}\n_pd_proc_2theta_range_min {lo}\n_pd_proc_2theta_range_max {hi}',
        ))
    if region is not None:
        observation = '#subordinateObject_observed.xye'
        lo, hi = region
        region_records = (
            '#subordinateObject_Region 1\n'
            "_pd_proc_info_excluded_regions 'Region 1'\n"
            f'_riet_excl_2theta_range_min {lo}\n_riet_excl_2theta_range_max {hi}\n'
            '#end_subordinateObject_Region 1\n'
        )
        edits.append((observation, region_records + observation))
    source = _edited_source(tmp_path, 'maud', 'one', edits)
    _assert_source_mask(source, tmp_path, OBSERVATIONS, indices)


def _assert_source_mask(source, tmp_path, rows, indices):
    for project in _import_and_reopen(source, tmp_path):
        data = project.experiments[0].data
        np.testing.assert_allclose(
            np.column_stack((data.axis(), data.intensity_meas, data.intensity_meas_su)),
            rows,
            rtol=2e-7,
            atol=1e-8,
            err_msg='A fit mask must preserve every original position, count and uncertainty.',
        )
        project.analysis.calculate()
        np.testing.assert_array_equal(
            np.flatnonzero(np.asarray(data.calc_status) == 'incl'),
            indices,
            err_msg='Calculated observations must follow the source row indices.',
        )
        np.testing.assert_array_equal(
            np.flatnonzero(np.isfinite(data.intensity_calc)),
            indices,
            err_msg='Only fitted source rows may contribute a finite calculated intensity.',
        )


def test_gsas_end_exclusion_keeps_last_fitted_source_index(tmp_path):
    # FAP.EXP has EXC 2 from 130 to 1000 and TRNGE ending at 129.98 degrees.
    exclusions = 'HST  1EXC  1     0.000     0.000\nHST  1EXC  2   130.000  1000.000\n'
    source = _edited_source(
        tmp_path,
        'gsas',
        'one',
        [
            (
                'HST  1 TRNGE  18.25000  20.00000',
                'HST  1 TRNGE 129.86000 129.98000',
            ),
            ('HST  1EXMNMX', exclusions + 'HST  1EXMNMX'),
        ],
    )
    rows = [
        (position / 100, y, su)
        for position, (_, y, su) in zip(range(12986, 13001, 2), OBSERVATIONS, strict=True)
    ]
    pattern = 'Fluoroapatite test\nBANK 1 8 8 CONST 12986 2 0 0 FXYE\n'
    pattern += ''.join(f'{x * 100:.2f} {y} {su}\n' for x, y, su in rows)
    source.with_name('observed.fxye').write_text(pattern, encoding='ascii')
    _assert_source_mask(source, tmp_path, rows, tuple(range(7)))


@pytest.mark.parametrize(
    ('controls', 'indices'),
    [
        ('    start_X 18.5\n    finish_X 19.75', (1, 2, 3, 4, 5, 6)),
        ('    exclude 20 20.125', (0, 1, 2, 3, 4, 5, 6)),
    ],
    ids=['limits-on-rows', 'single-row-end-exclusion'],
)
def test_topas_mask_preserves_source_index_boundaries(controls, indices, tmp_path):
    # TOPAS Technical Reference, xdd controls start_X, finish_X and exclude.
    record = 'xdd "observed.xye"'
    source = _edited_source(tmp_path, 'topas', 'one', [(record, f'{record}\n{controls}')])
    _assert_source_mask(source, tmp_path, OBSERVATIONS, indices)


def test_topas_refuses_one_name_for_a_size_and_a_strain(tmp_path):
    # A size width goes as 1/c and a strain width as c (TOPAS Technical Reference, CS_L and
    # Strain_L): one TOPAS value cannot be one edi value for both.
    record = '        scale 0.008\n        TCHZ_Peak_Type(!u_Si1'
    shared = (
        '        scale 0.008\n        CS_L(mix, 45)\n        Strain_L(mix, 0.1)\n'
        '        TCHZ_Peak_Type(!u_Si1'
    )
    source = _edited_source(tmp_path, 'topas', 'two', [(record, shared)])
    with pytest.raises(edi.IoError, match=r'mix is shared by values edi converts differently'):
        edi.Project.load(source)


def test_topas_refuses_limits_that_leave_no_point(tmp_path):
    # OBSERVATIONS end at 20.00; TOPAS fits from start_X on, so nothing is left.
    record = 'xdd "observed.xye"'
    source = _edited_source(tmp_path, 'topas', 'one', [(record, f'{record}\n    start_X 25')])
    with pytest.raises(edi.IoError, match=r'leave no point to fit'):
        edi.Project.load(source)


def test_topas_refuses_a_refined_monochromator_angle(tmp_path):
    # A name without ! refines the value (TOPAS Technical Reference); edi keeps the angle fixed.
    edits = [('LP_Factor(!mono, 26.6)', 'LP_Factor(mono, 26.6)')]
    source = _edited_source(tmp_path, 'topas', 'one', edits)
    with pytest.raises(edi.IoError, match=r'refined LP_Factor angle'):
        edi.Project.load(source)


def _maud_scales(bank, phases, incident=80.50761048226708):
    # S10 and the MAUD 3.06 calculation give 4 * intensity / V² for unit layer quantity.
    ca, cb, cg = np.cos(np.radians([86, 92, 95]))
    metric = 1 + 2 * ca * cb * cg - ca**2 - cb**2 - cg**2
    return [
        (
            bank.linked_structures[phase.name].scale,
            4 * incident / (phase.cell.length_a.value * 6.1 * 7.2 * np.sqrt(metric)) ** 2,
        )
        for phase in phases
    ]


def _source_values(parameters):
    return [parameter.value / factor for parameter, factor in parameters]


def _move_source_parameter(parameters, delta):
    free = [parameter.free for parameter, _ in parameters]
    index = free.index(True) if any(free) else 0
    parameter, factor = parameters[index]
    parameter.value += delta * factor
    return sum(free)


def _maud_scale_tie(source):
    text = source.read_text(encoding='ascii')
    scale_record = '_riet_par_phase_scale_factor 0.6\n'
    assert text.count(scale_record) == 2, 'The fixture must give both MAUD phases a scale.'
    first, second, tail = text.split(scale_record)
    source.write_text(
        first
        + '_riet_par_phase_scale_factor 0.6(1) #ref2\n'
        + second
        + '_riet_par_phase_scale_factor 0.8 #equalTo 0.2 + 1 * #ref2\n'
        + tail,
        encoding='ascii',
    )


def test_maud_ties_preserve_chemical_occupancy_and_phase_scale(tmp_path):
    source = _edited_source(
        tmp_path,
        'maud',
        'two',
        [
            ('_cell_length_a 5.4(1)', '_cell_length_a 5.4'),
            ('_atom_site_occupancy .71', '_atom_site_occupancy .71(1) #ref1'),
            ('_atom_site_occupancy .85', '_atom_site_occupancy .526 #equalTo 0.1 + 0.6 * #ref1'),
            (
                "_atom_type_symbol 'Si'\n_atom_site_occupancy 1",
                "_atom_type_symbol 'Si'\n_atom_site_occupancy .8",
            ),
            (
                "_atom_type_symbol 'Ge'\n_atom_site_occupancy 1",
                "_atom_type_symbol 'Ge'\n_atom_site_occupancy .5",
            ),
        ],
    )
    _maud_scale_tie(source)
    for project in _import_and_reopen(source, tmp_path):
        phases = _phases(project, 2)
        silicon, germanium = phases[0].atom_sites['Si1'], phases[1].atom_sites['Ge1']
        occupancies = [(silicon.occupancy, 0.8), (germanium.occupancy, 0.5)]
        scales = _maud_scales(project.experiments[0], phases)
        before = _source_values(occupancies + scales)
        free = [sum(parameter.free for parameter, _ in pair) for pair in (occupancies, scales)]
        assert free == [1, 1], 'Each MAUD tie must keep one independent source variable.'
        silicon.occupancy.value += 0.8 * 0.04
        scales[0][0].value += scales[0][1] * 0.05
        project.analysis.calculate()
        # The native CIF rounds scale coefficients before conversion back to source units.
        np.testing.assert_allclose(
            [before, _source_values(occupancies + scales)],
            [[0.71, 0.526, 0.6, 0.8], [0.75, 0.55, 0.65, 0.85]],
            atol=3e-6,
            err_msg='Both MAUD affine ties must hold before and after the unit conversions.',
        )


def test_maud_phase_scale_tie_has_one_fit_variable_across_datasets(tmp_path):
    source = _edited_source(
        tmp_path, 'maud', 'two', [('_cell_length_a 5.4(1)', '_cell_length_a 5.4')]
    )
    dataset, repeat = joint_fit.repeated_dataset(source.read_text(encoding='ascii'))
    repeat = repeat.replace('80.50761048226708', '161.01522096453416')
    _edit_records(source, [(dataset, dataset + repeat)])
    _maud_scale_tie(source)

    for project in _import_and_reopen(source, tmp_path):
        assert len(project.experiments) == 2, 'Import must preserve both computed MAUD datasets.'
        phases = sorted(project.structures, key=lambda phase: phase.cell.length_a.value)
        assert len(phases) == 2, 'Both datasets must use the two source phases.'
        scales = _maud_scales(project.experiments['lab'], phases)
        scales += _maud_scales(project.experiments['repeat'], phases, 161.01522096453416)
        before = _source_values(scales)
        _move_source_parameter(scales, 0.1)
        project.analysis.calculate()
        scale_name = scales[0][0].name
        assert sum(parameter.name == scale_name for parameter in project.free_parameters) == 1, (
            'The same source scale must supply one independent fit variable.'
        )
        np.testing.assert_allclose(
            [before, _source_values(scales)],
            [[0.6, 0.8, 0.6, 0.8], [0.7, 0.9, 0.7, 0.9]],
            atol=3e-6,
            err_msg='One source-scale move must reach all phase links in both MAUD datasets.',
        )


@pytest.mark.parametrize(
    'geometry', ['Debye-Scherrer', 'Transmission', ''], ids=['capillary', 'plate', 'missing']
)
def test_maud_refuses_a_second_dataset_without_bragg_brentano(tmp_path, geometry):
    source = _edited_source(
        tmp_path, 'maud', 'two', [('_cell_length_a 5.4(1)', '_cell_length_a 5.4')]
    )
    dataset, repeat = joint_fit.repeated_dataset(source.read_text(encoding='ascii'))
    record = "_pd_instr_geometry 'Bragg-Brentano'\n"
    assert repeat.count(record) == 1, 'The geometry case changes only the second instrument.'
    replacement = f"_pd_instr_geometry '{geometry}'\n" if geometry else ''
    _edit_records(source, [(dataset, dataset + repeat.replace(record, replacement))])
    _maud_scale_tie(source)

    reason = re.escape(geometry) if geometry else 'no instrument geometry'
    with pytest.raises(edi.IoError, match=rf'(?i)repeat.*{reason}.*Bragg-Brentano'):
        edi.Project.load(source)


def test_maud_scale_tie_names_or_preserves_a_moving_cell_factor(tmp_path):
    source = _edited_source(
        tmp_path,
        'maud',
        'two',
        [
            ('_cell_length_a 5.4(1)', '_cell_length_a 5.4 #equalTo 5.21 + 1 * #ref3'),
            ('_atom_site_fract_x 0.19(1)', '_atom_site_fract_x 0.19(1) #ref3'),
        ],
    )
    _maud_scale_tie(source)
    try:
        project = edi.Project.load(source)
    except edi.IoError as error:
        diagnostic = str(error).lower()
        assert 'cell' in diagnostic and 'scale' in diagnostic, (
            'The import refusal must name the moving cell factor of the phase scale.'
        )
        return

    native = tmp_path / 'native'
    project.save_as(native)
    for imported in (project, edi.Project.load(native)):
        phases = _phases(imported, 2)
        first = phases[0]
        x = first.atom_sites['Si1'].fract_x
        assert x.free, 'The leader of the MAUD cell relation must remain free.'
        x.value += 0.02
        imported.analysis.calculate()
        assert first.cell.length_a.value == pytest.approx(5.42), (
            'The fitted source coordinate must move the dependent cell length.'
        )
        bank = imported.experiments[0]
        scales = _maud_scales(bank, phases)
        np.testing.assert_allclose(
            _source_values(scales),
            [0.6, 0.8],
            atol=3e-6,
            err_msg='A cell-only move must preserve the tied scales in MAUD units.',
        )
        free = _move_source_parameter(scales, 0.1)
        imported.analysis.calculate()
        np.testing.assert_allclose(
            _source_values(_maud_scales(bank, phases)),
            [0.7, 0.9],
            atol=3e-6,
            err_msg='The scale tie must still hold after moving the cell and then the scale.',
        )
        assert free == 1, 'Moving the cell must preserve a single independent source scale.'


def test_topas_repeated_names_keep_one_parameter_in_source_units(tmp_path):
    shared_size = '        CS_L(shared_size, 45)\n'
    source = _edited_source(
        tmp_path,
        'topas',
        'two',
        [
            (
                'Zero_Error(zero, -0.035)',
                'Zero_Error(shared_zero, 0.035)',
            ),
            (
                '        scale 0.008\n        TCHZ_Peak_Type(!u_Si1',
                '        scale shared_x 0.19\n' + shared_size + '        TCHZ_Peak_Type(!u_Si1',
            ),
            (
                '        scale 0.008\n        TCHZ_Peak_Type(!u_Ge1',
                '        scale 0.008\n' + shared_size + '        TCHZ_Peak_Type(!u_Ge1',
            ),
        ],
    )
    for project in _import_and_reopen(source, tmp_path):
        first, second = _phases(project, 2)
        bank = project.experiments[0]
        instrument = bank.instrument
        # Coelho §19.2 gives 0.1λ/(size cos θ) in radians. A width linear in 1/size
        # lets both size parameters be compared without depending on which name leads.
        size_factor = 0.1 * 1.5405981 * 180 / math.pi
        sizes = [(bank.microstructure[p.name].size_lorentz, size_factor) for p in (first, second)]
        shifts = [(instrument.calib_twotheta_offset, 1)]
        x_and_scale = [
            (first.atom_sites['Si1'].fract_x, 1),
            (second.atom_sites['Ge1'].fract_x, 1),
            (bank.linked_structures[first.name].scale, 4),
        ]
        parameters = sizes + shifts + x_and_scale
        before = _source_values(parameters)
        free = [
            _move_source_parameter(sizes, 1 / 40 - 1 / 45),
            _move_source_parameter(shifts, 0.01),
            _move_source_parameter(x_and_scale, 0.02),
        ]
        project.analysis.calculate()
        np.testing.assert_allclose(
            [before, _source_values(parameters)],
            [
                [1 / 45, 1 / 45, 0.035, 0.19, 0.19, 0.19],
                [1 / 40, 1 / 40, 0.045, 0.21, 0.21, 0.21],
            ],
            atol=1e-6,
            err_msg='Shared TOPAS sizes, coordinates and scale must move together.',
        )
        assert free == [1, 1, 1], 'Each shared TOPAS name must keep one independent variable.'


def _equal_width_source(tmp_path, program, second_free):
    if program == 'gsas':
        edits = [
            ('HAP1 1PRCF      3    8   0.01000    0NN', 'HAP1 1PRCF      3    8   0.01000    0YN'),
            ('LNCN   1   1  1  1Z     1.00002  1Z    -2.0000', ''),
        ]
        if second_free:
            edits.append((
                'HAP2 1PRCF      3    8   0.01000    0NN',
                'HAP2 1PRCF      3    8   0.01000    0YN',
            ))
    else:
        edits = [
            ('!u_Si1, 0.012', 'u_Si1, 0.012'),
            ('site Ge1 x shared_x 0.19', 'site Ge1 x 0.19'),
        ]
        if second_free:
            edits.append(('!u_Ge1, 0.012', 'u_Ge1, 0.012'))
    return _edited_source(tmp_path, program, 'two', edits)


@pytest.mark.parametrize('program', ['gsas', 'topas'])
def test_equal_phase_widths_do_not_share_independent_fit_variables(program, tmp_path):
    control_source = _equal_width_source(tmp_path / 'control', program, second_free=False)
    source = _equal_width_source(tmp_path / 'independent', program, second_free=True)
    diagnostic = None
    try:
        project = edi.Project.load(source)
    except edi.IoError as error:
        diagnostic = str(error)
    if diagnostic is not None:
        # A reader without independent per-phase widths can explicitly refuse that model.
        term = r'GU' if program == 'gsas' else r'TCHZ'
        assert re.search(rf'(?i)phase.+\b{term}\b', diagnostic), (
            'Only an explicit diagnostic for the independently free phase width is valid.'
        )
        return
    control = edi.Project.load(control_source)
    control.analysis.calculate()
    project.analysis.calculate()
    assert len(project.free_parameters) == len(control.free_parameters) + 1, (
        'Fit must expose one additional variable for the separately free second-phase width.'
    )


@pytest.mark.parametrize('program', ['gsas', 'topas'])
def test_equal_fixed_second_phase_width_does_not_follow_first_phase(program, tmp_path):
    source = _equal_width_source(tmp_path, program, second_free=False)
    project = edi.Project.load(source)
    bank = project.experiments[0]
    width = bank.instrument_profile.broad_gauss_u
    assert width.free, 'The first phase must expose its explicitly free Gaussian width.'
    project.analysis.calculate()
    initial = np.asarray(bank.data.intensity_calc).copy()
    width.value *= 4
    project.analysis.calculate()
    actual = np.asarray(bank.data.intensity_calc).copy()
    if program == 'gsas':
        edit = ('HAP1 1PRCF 1   2.000000E+00', 'HAP1 1PRCF 1   8.000000E+00')
    else:
        edit = ('u_Si1, 0.012', 'u_Si1, 0.048')
    _edit_records(source, [edit])
    control = edi.Project.load(source)
    control.analysis.calculate()
    expected = control.experiments[0].data.intensity_calc
    assert not np.allclose(initial, expected, rtol=1e-7, atol=1e-9), (
        'The source change to the first width must affect the calculated pattern.'
    )
    np.testing.assert_allclose(
        actual,
        expected,
        rtol=1e-7,
        atol=1e-9,
        err_msg='Changing the first phase width must give the curve with the second width fixed.',
    )


def test_jana_nonconstant_legendre_background_after_import_and_reopen(tmp_path):
    directory = tmp_path / 'sources'
    shutil.copytree(FIXTURES / 'jana', directory / 'jana')
    _edit_records(
        directory / 'jana' / 'one.m41',
        [
            ('bckgnum 1', 'bckgnum 4'),
            (
                ' 12.50000                                                   0',
                ' 12.50000 -2.25000 1.75000 -0.50000                         0000',
            ),
        ],
    )
    # Dušek, Powder Examples p. 14: map measured 2θ to [-1, 1] with unit weight.
    axis = np.asarray(OBSERVATIONS)[:, 0]
    x = 2 * (axis - axis[0]) / (axis[-1] - axis[0]) - 1
    expected = (
        12.5 / math.sqrt(2)
        - 2.25 * math.sqrt(3 / 2) * x
        + 1.75 * math.sqrt(5 / 2) * (3 * x**2 - 1) / 2
        - 0.5 * math.sqrt(7 / 2) * (5 * x**3 - 3 * x) / 2
    )
    for project in _import_and_reopen(_entry('jana', directory=directory), tmp_path):
        project.analysis.calculate()
        np.testing.assert_allclose(
            project.experiments[0].data.intensity_bkg,
            expected,
            atol=2e-5,
            err_msg='The powder background must follow the orthonormal Jana Legendre series.',
        )


def test_maud_no_ang_masks_on_instrument_corrected_axis(tmp_path):
    # MAUD 3.09 Calibration.calibrateX calls Instrument.getCorrectedCoordinate for no ang.
    angular = (
        '#subordinateObject_Instrument disalignment\n\n'
        "_inst_angular_calibration 'Instrument disalignment'\n\n\n"
        'loop_\n_riet_par_2-theta_offset\n  -0.01233059 #min -5.679102 #max 0.1\n\n\n'
        '#end_subordinateObject_Instrument disalignment'
    )
    corrected = (
        'loop_\n_riet_par_2-theta_offset\n  0.01233059\n'
        "#subordinateObject_no ang\n_inst_angular_calibration 'no ang'\n"
        '#end_subordinateObject_no ang'
    )
    dataset = "_pd_meas_dataset_id 'lab'"
    limits = f'{dataset}\n_pd_proc_2theta_range_min 18.5\n_pd_proc_2theta_range_max 19.875'
    observation = '#subordinateObject_observed.xye'
    region = (
        "#subordinateObject_Region 1\n_pd_proc_info_excluded_regions 'Region 1'\n"
        '_riet_excl_2theta_range_min 19.125\n_riet_excl_2theta_range_max 19.25\n'
        '#end_subordinateObject_Region 1\n'
    )
    source = _edited_source(
        tmp_path,
        'maud',
        'one',
        [(angular, corrected), (dataset, limits), (observation, region + observation)],
    )
    _assert_source_mask(source, tmp_path, OBSERVATIONS, (2, 3, 5))


MAUD_ANGLES = {
    # Both make MAUD's angle the measured one less 0.1: AngularDisalignment adds its offset and
    # Instrument.getCorrectedCoordinate, which 'no ang' calls, subtracts the Instrument's.
    'disalignment': (
        '  -0.01233059 #min -5.679102 #max 0.1\n',
        '  -0.1\n',
    ),
    'no-ang': (
        (
            '#subordinateObject_Instrument disalignment\n\n'
            "_inst_angular_calibration 'Instrument disalignment'\n\n\n"
            'loop_\n_riet_par_2-theta_offset\n  -0.01233059 #min -5.679102 #max 0.1\n\n\n'
            '#end_subordinateObject_Instrument disalignment'
        ),
        (
            'loop_\n_riet_par_2-theta_offset\n  0.1\n'
            "#subordinateObject_no ang\n_inst_angular_calibration 'no ang'\n"
            '#end_subordinateObject_no ang'
        ),
    ),
}


@pytest.mark.parametrize('angle', MAUD_ANGLES)
def test_maud_background_follows_the_corrected_angle(tmp_path, angle):
    # MAUD 3.06 DataFileSet.computeBackground: the sum of c_k u^k at the corrected angle u.
    # With u = x - 0.1 these terms are 100 + 2 x - 0.01 x^2 at the measured angle x.
    path = _entry('maud')
    text = path.read_text(encoding='ascii')
    start, end = text.index('18.25 121 '), text.index('#end_custom_object_intensity_data')
    rows = ''.join(f'{x} 150 0.1\n' for x in range(20, 101, 10))
    source = _edited_source(
        tmp_path,
        'maud',
        'one',
        [
            (text[start:end], rows),
            ('_pd_meas_number_of_points 8', '_pd_meas_number_of_points 9'),
            (
                '_riet_par_background_pol\n  10.1',
                '_riet_par_background_pol\n  100.1999\n  1.998\n  -0.01',
            ),
            MAUD_ANGLES[angle],
        ],
    )
    for project in _import_and_reopen(source, tmp_path):
        bank = project.experiments[0]
        assert bank.instrument.calib_twotheta_offset.value == pytest.approx(0.1), (
            'Either calibration lowers the measured angle by 0.1 degrees'
        )
        project.analysis.calculate()
        drawn = dict(zip(bank.data.axis(), bank.data.intensity_bkg, strict=True))
        assert [drawn[x] for x in (20, 60, 100)] == pytest.approx([136, 184, 200], abs=2e-4), (
            'The background is the one MAUD draws at the measured angles'
        )


def _maud_layer(thickness):
    # MAUD 3.06 writes the layer of a sample with its thickness in angstroms.
    return (
        '_pd_spec_phase_number 1\n',
        (
            '_pd_spec_phase_number 1\n#subordinateObject_layer1\n_riet_spec_layer_id layer1\n'
            f'_riet_par_spec_layer_thickness {thickness}\nloop_\n_pd_phase_atom_%\n  1.0\n'
            '#end_subordinateObject_layer1\n'
        ),
    )


def _warnings_of(source, capfd):
    # The program writes the notes of an import to the standard error stream.
    capfd.readouterr()
    edi.Project.load(source)
    return capfd.readouterr().err.splitlines()


def test_maud_import_names_a_thin_layer_of_a_weak_absorber(tmp_path, capfd):
    # Carbon absorbs 4.2 cm2/g at 1.54 angstroms (NIST). With 1.0E5 angstroms MAUD's factor
    # 1 - exp(-2 t m / sin(theta)), t in units of 1e7 angstroms, is 0.39 at 20 degrees 2-theta.
    carbon = [
        ("_rg_site_scatterer 'Si'", "_rg_site_scatterer 'C'"),
        ("_atom_type_symbol 'Si'", "_atom_type_symbol 'C'"),
    ]
    source = _edited_source(tmp_path, 'maud', 'one', [_maud_layer('1.0E5'), *carbon])
    named = [message for message in _warnings_of(source, capfd) if 'layer' in message.lower()]
    assert len(named) == 1, 'A layer that lowers the intensities in MAUD is named in one warning'
    assert re.search(r'\b1\.0E5 angstrom', named[0]), (
        'The warning gives the thickness of the layer'
    )
    # At 20 degrees, the last point, the total attenuation 4.58 cm2/g (NIST, 8 keV) loses 59 %
    # and the photoabsorption alone, 3.96 cm2/g from f'' = 0.0091, loses 63.4 %.
    percent = re.search(r'(\d+(?:\.\d+)?) ?%', named[0])
    assert percent, 'The warning says how much the layer takes from the intensities'
    assert 59 <= float(percent[1]) <= 64, 'The loss is that of MAUD at the highest angle'


@pytest.mark.parametrize(('thickness', 'warned'), [('1.3E6', True), ('1.6E6', False)])
def test_maud_import_warns_of_a_layer_from_a_loss_of_a_thousandth(
    tmp_path, capfd, thickness, warned
):
    # With the total attenuation of carbon, 4.58 cm2/g, MAUD loses 0.105 % at 20 degrees for
    # 1.3E6 angstroms; with the photoabsorption alone, 3.96 cm2/g, 0.068 % for 1.6E6.
    carbon = [
        ("_rg_site_scatterer 'Si'", "_rg_site_scatterer 'C'"),
        ("_atom_type_symbol 'Si'", "_atom_type_symbol 'C'"),
    ]
    source = _edited_source(tmp_path, 'maud', 'one', [_maud_layer(thickness), *carbon])
    named = [message for message in _warnings_of(source, capfd) if 'layer' in message.lower()]
    assert bool(named) == warned, 'A layer is named when it takes more than 0.1 % of a line'


@pytest.mark.parametrize('layer', ['1.0E7', None], ids=['default', 'absent'])
def test_maud_import_is_silent_about_a_layer_that_changes_nothing(tmp_path, capfd, layer):
    # Silicon absorbs 60 cm2/g at 1.54 angstroms (NIST): with MAUD's default thickness the
    # exponent is over 120 at every angle and the factor is 1.
    source = _edited_source(tmp_path, 'maud', 'one', [_maud_layer(layer)] if layer else [])
    named = [message for message in _warnings_of(source, capfd) if 'layer' in message.lower()]
    assert not named, 'A layer without effect on the intensities needs no warning'


@pytest.mark.parametrize('terms', ['0', '1.5', '0\n  0.02'], ids=['zero', 'level', 'sloped'])
def test_maud_background_terms_of_the_data_file(tmp_path, terms):
    # MAUD adds the data file's own polynomial (DiffrDataFile.computeBackground) to the data set's.
    datafile = '_riet_meas_datafile_save_custom true'
    own = f'{datafile}\nloop_\n_riet_par_background_pol\n  {terms}'
    source = _edited_source(tmp_path, 'maud', 'one', [(datafile, own)])
    if terms != '0':
        with pytest.raises(edi.IoError, match=r'(?i)background') as refused:
            edi.Project.load(source)
        assert re.search(r'(?i)data[ -]?file|observed\.xye', str(refused.value)), (
            'The refusal says that the background terms are those of the data file'
        )
        return
    for project in _import_and_reopen(source, tmp_path):
        project.analysis.calculate()
        np.testing.assert_allclose(
            project.experiments[0].data.intensity_bkg,
            10.1,
            rtol=1e-6,
            err_msg='Terms of zero in the data file leave the background of the data set',
        )


def _maud_background_peak(height):
    # The peak of MAUD's own example y2o3.par: an object of its own inside the data set.
    observation = '#subordinateObject_observed.xye'
    return (
        observation,
        "#subordinateObject_gaussian\n\n_riet_par_background_peak_id 'gaussian'\n\n"
        '_riet_par_background_peak_id Background_peak\n_riet_par_background_peak_exponent 0.0\n'
        f'_riet_par_background_peak_height {height} #min 0.0 #max 1000000.0\n'
        '_riet_par_background_peak_2th -0.42661965(23.298424) #min -11.0 #max 9.0\n'
        '_riet_par_background_peak_hwhm 10.337423(6.764382) #min -12.6 #max 15.4\n'
        '_riet_par_background_peak_gaussian 0 #min -16.852491 #max 20.597488\n'
        '#end_subordinateObject_gaussian\n\n' + observation,
    )


@pytest.mark.parametrize('height', ['5134.944(18160.842)', '120', '0(1.0)'])
def test_maud_background_peak_of_the_data_set_is_refused(tmp_path, height):
    # DataFileSet.computeBackground adds the data set's peaks to its polynomial.
    source = _edited_source(tmp_path, 'maud', 'one', [_maud_background_peak(height)])
    with pytest.raises(edi.IoError, match=r'(?i)background peak'):
        edi.Project.load(source)


def test_maud_background_peak_fixed_at_zero_is_read(tmp_path):
    source = _edited_source(tmp_path, 'maud', 'one', [_maud_background_peak('0')])
    for project in _import_and_reopen(source, tmp_path):
        project.analysis.calculate()
        np.testing.assert_allclose(
            project.experiments[0].data.intensity_bkg,
            10.1,
            rtol=1e-6,
            err_msg='A peak of no height leaves the background of the data set',
        )


@pytest.mark.parametrize('calibration', ['disalignment', 'no-ang'])
@pytest.mark.parametrize(
    ('terms', 'warned'),
    [('10.1\n  0.02', True), ('10.1', False), ('10.1(0.2)\n  0.02(0.001)', False)],
    ids=['fixed-slope', 'level', 'free'],
)
def test_maud_background_that_moves_with_a_free_zero_is_named(
    tmp_path, capfd, calibration, terms, warned
):
    # MAUD writes a free value with its error in brackets (Parameter.writeParameter).
    old, new = MAUD_ANGLES[calibration]
    value = {'disalignment': '-0.1\n', 'no-ang': ' 0.1\n'}[calibration]
    angle = (old, new.replace(value, value.rstrip('\n') + '(0.01)\n'))
    background = (
        '_riet_par_background_pol\n  10.1',
        f'_riet_par_background_pol\n  {terms}',
    )
    source = _edited_source(tmp_path, 'maud', 'one', [angle, background])
    named = [message for message in _warnings_of(source, capfd) if 'background' in message.lower()]
    assert bool(named) == warned, (
        'Only a fixed background with a slope moves with the zero in MAUD and not in edi'
    )


MAUD_DISALIGNMENT = (
    '#subordinateObject_Instrument disalignment\n\n'
    "_inst_angular_calibration 'Instrument disalignment'\n\n\n"
    'loop_\n_riet_par_2-theta_offset\n  -0.01233059 #min -5.679102 #max 0.1\n\n\n'
    '#end_subordinateObject_Instrument disalignment'
)


def _maud_polynomial(rows):
    return (
        '#subordinateObject_Polynomial Angular\n'
        "_inst_angular_calibration 'Polynomial Angular'\n"
        f'loop_\n_inst_ang_calibration_coeff\n{rows}'
        '#end_subordinateObject_Polynomial Angular'
    )


def test_maud_disalignment_offset_becomes_the_zero_with_its_sign_turned():
    # MAUD AngularDisalignment adds c0 to the measured angle, so a peak stands at its Bragg
    # angle minus c0; the fixture gives c0 = -0.01233059.
    project = edi.Project.load(_entry('maud'))
    zero = project.experiments[0].instrument.calib_twotheta_offset.value
    assert zero == pytest.approx(0.01233059), 'The zero must be minus the MAUD offset.'


def test_maud_polynomial_angular_constant_becomes_the_zero(tmp_path):
    # MAUD AngularPolCalibration maps the angle x to c0 + c1 x + c2 x^2; with c1 = 1 and c2 = 0
    # a peak stands at its Bragg angle minus c0.
    polynomial = _maud_polynomial('  -0.02\n  1\n  0\n')
    source = _edited_source(tmp_path, 'maud', 'one', [(MAUD_DISALIGNMENT, polynomial)])
    project = edi.Project.load(source)
    zero = project.experiments[0].instrument.calib_twotheta_offset.value
    assert zero == pytest.approx(0.02), 'The zero must be minus the constant of the polynomial.'


@pytest.mark.parametrize(
    'rows', ['  -0.02\n  0.999\n  0\n', '  -0.02\n  1\n  0.001\n'], ids=['slope', 'square']
)
def test_maud_refuses_a_polynomial_angular_calibration_that_is_not_a_shift(rows, tmp_path):
    # edi holds one constant zero; a slope or a square term is more than it can hold.
    source = _edited_source(tmp_path, 'maud', 'one', [(MAUD_DISALIGNMENT, _maud_polynomial(rows))])
    with pytest.raises(edi.IoError, match=r'polynomial angular calibration is read only as'):
        edi.Project.load(source)


def test_maud_refuses_a_disalignment_that_changes_with_the_angle(tmp_path):
    # A second coefficient makes the offset depend on the angle; edi holds a constant only.
    record = '  -0.01233059 #min -5.679102 #max 0.1\n'
    source = _edited_source(tmp_path, 'maud', 'one', [(record, record + '  0.001\n')])
    with pytest.raises(edi.IoError, match=r'dependent MAUD offset is not read'):
        edi.Project.load(source)


def test_maud_datafile_shift_is_applied_to_mask_or_named(tmp_path):
    # DiffrDataFile.getXDataForCalibration adds its own polynomial before instrument calibration.
    datafile = "_riet_meas_datafile_name 'observed.xye'"
    dataset = "_pd_meas_dataset_id 'lab'"
    source = _edited_source(
        tmp_path,
        'maud',
        'one',
        [
            ('  -0.01233059 #min', '  0 #min'),
            (datafile, f'{datafile}\nloop_\n_riet_par_2-theta_offset\n  0.125'),
            (
                dataset,
                f'{dataset}\n_pd_proc_2theta_range_min 18.625\n_pd_proc_2theta_range_max 20.25',
            ),
        ],
    )
    try:
        edi.Project.load(source)
    except edi.IoError as error:
        diagnostic = str(error).lower()
        assert re.search(r'data[ -]?file|per[ -]?file|observed\.xye', diagnostic) and re.search(
            r'shift|offset|displacement|_riet_par_2-theta_offset', diagnostic
        ), 'The import refusal must identify the per-file 2θ shift.'
        return
    _assert_source_mask(source, tmp_path, OBSERVATIONS, (1, 2, 3, 4, 5, 6))


@pytest.mark.parametrize(
    ('size', 'strain', 'field', 'diagnostic_pattern'),
    [
        ('600(10)', '0.001', 'size_lorentz', r'delft|crystallite|\bsize\b'),
        ('600', '0.001(1)', 'strain_gauss', r'delft|strain'),
    ],
    ids=['size', 'strain'],
)
def test_maud_delft_term_is_one_variable_for_one_phase(
    size, strain, field, diagnostic_pattern, tmp_path
):
    # SizeStrainSymIso stores one pair of parameters beneath the phase.
    end = '#end_subordinateObject_Silicon'
    contents = (
        '#subordinateObject_Delft\n_riet_size_strain_model Delft\n#end_subordinateObject_Delft\n'
        '#subordinateObject_Isotropic\n_riet_sizestrain_sym_model Isotropic\n'
        f'_riet_par_cryst_size {size}\n_riet_par_rs_microstrain {strain}\n'
        '#end_subordinateObject_Isotropic\n'
    )
    source = _edited_source(tmp_path, 'maud', 'one', [(end, contents + end)])
    dataset, repeat = joint_fit.repeated_dataset(source.read_text(encoding='ascii'))
    _edit_records(source, [(dataset, dataset + repeat)])
    try:
        edi.Project.load(source)
    except edi.IoError as error:
        diagnostic = str(error).lower()
        assert re.search(diagnostic_pattern, diagnostic), (
            'The import refusal must identify the shared Delft parameter.'
        )
        return

    for project in _import_and_reopen(source, tmp_path):
        terms = [
            getattr(project.experiments[name].microstructure['Silicon'], field)
            for name in ('lab', 'repeat')
        ]
        free = [term for term in terms if term.free]
        assert len(free) == 1, 'A Delft term in one MAUD phase must supply one free variable.'
        free[0].value *= 1.25
        project.analysis.calculate()
        assert [term.value for term in terms] == pytest.approx([free[0].value] * 2), (
            'Editing that variable must change the Delft term in both datasets.'
        )


@pytest.mark.parametrize('factor', ['incident', 'quantity'])
def test_maud_scale_equality_tracks_bound_factor_or_names_it(tmp_path, factor):
    source = _edited_source(
        tmp_path,
        'maud',
        'two',
        [
            ('_cell_length_a 5.4(1)', '_cell_length_a 5.4'),
            ('_atom_site_fract_x 0.19(1)', '_atom_site_fract_x 0.19(1) #ref3'),
        ],
    )
    _maud_scale_tie(source)
    original, repeat = joint_fit.repeated_dataset(source.read_text(encoding='ascii'))
    second_incident = 160.0
    bound_incident = '_pd_proc_intensity_incident 160'
    if factor == 'incident':
        bound_incident += ' #equalTo 122 + 200 * #ref3'
    repeat = re.sub(r'_pd_proc_intensity_incident [^\n]+', bound_incident, repeat)
    edits = [(original, original + repeat)]
    if factor == 'quantity':
        # The bulk Layer.getPhaseScaleFactor reads the unnormalised quantity in phase order.
        layer = (
            '#subordinateObject_layer1\n_riet_spec_layer_id layer1\n'
            '_riet_par_spec_layer_thickness 1.0E7\nloop_\n_pd_phase_atom_%\n'
            '  0.6 #equalTo 0.22 + 2 * #ref3\n  0.4\n#end_subordinateObject_layer1\n'
        )
        edits.append(('_pd_spec_phase_number 2\n', '_pd_spec_phase_number 2\n' + layer))
    _edit_records(source, edits)

    diagnostic_pattern = r'incident|_pd_proc_intensity_incident'
    if factor == 'quantity':
        diagnostic_pattern = r'quantit|_pd_phase_atom_%'
    try:
        edi.Project.load(source)
    except edi.IoError as error:
        diagnostic = str(error).lower()
        assert re.search(diagnostic_pattern, diagnostic), (
            f'The import refusal must identify the bound MAUD {factor}.'
        )
        return

    for project in _import_and_reopen(source, tmp_path):
        phases = sorted(project.structures, key=lambda phase: phase.cell.length_a.value)
        leader = phases[0].atom_sites['Si1'].fract_x
        assert leader.free, 'The leader of the MAUD factor relation must remain free.'
        for x, scale in [(0.19, 0.6), (0.21, 0.6), (0.21, 0.7)]:
            leader.value = x
            quantities = [0.22 + 2 * x, 0.4] if factor == 'quantity' else [1.0, 1.0]
            if scale == 0.7:
                _move_source_parameter(
                    _maud_scales(project.experiments['lab'], phases), 0.1 * quantities[0]
                )
            project.analysis.calculate()
            repeat_incident = 122 + 200 * x if factor == 'incident' else second_incident
            for name, incident in [('lab', 80.50761048226708), ('repeat', repeat_incident)]:
                scales = _maud_scales(project.experiments[name], phases, incident)
                np.testing.assert_allclose(
                    np.asarray(_source_values(scales)) / quantities,
                    [scale, 0.2 + scale],
                    atol=3e-6,
                    err_msg=f'MAUD scales must stay tied with the moving {factor} in {name}.',
                )


SECOND_LINE = """#subordinateObject_2

_diffrn_radiation_wavelength_id '2'

_diffrn_radiation_wavelength 1.544497 #min 0.1 #max 10.0
_diffrn_radiation_wavelength_wt 0.5 #min 0.0 #max 1.01

#end_subordinateObject_2
"""


def test_maud_refuses_radiation_that_is_not_x_ray(tmp_path):
    # The project reader takes X-ray analyses only: electron data must be named, not converted.
    # One wavelength: a second one is refused before, as a tube's line on other radiation.
    source = _edited_source(
        tmp_path,
        'maud',
        'one',
        [
            ("_diffrn_radiation_type 'X-ray tube'", "_diffrn_radiation_type 'Electron'"),
            (SECOND_LINE, ''),
        ],
    )
    with pytest.raises(edi.IoError, match=r'(?i)electron'):
        edi.Project.load(source)


def test_maud_names_a_reference_that_no_value_carries(tmp_path):
    # MAUD Parameter: #equalTo follows the value marked #ref<n>; no value is marked #ref9 here.
    source = _edited_source(
        tmp_path,
        'maud',
        'two',
        [('_cell_length_a 5.4(1)', '_cell_length_a 5.4 #equalTo 0.1 + 0.6 * #ref9')],
    )
    with pytest.raises(edi.IoError, match=r'#ref9 names no value'):
        edi.Project.load(source)


def test_maud_names_a_relation_it_cannot_read(tmp_path):
    # edi holds c + r * #ref only: any other equation must be named.
    source = _edited_source(
        tmp_path,
        'maud',
        'two',
        [
            ('_cell_length_a 5.4(1)', '_cell_length_a 5.4 #equalTo sqrt(#ref3)'),
            ('_atom_site_fract_x 0.19(1)', '_atom_site_fract_x 0.19(1) #ref3'),
        ],
    )
    with pytest.raises(edi.IoError, match=r'#equalTo sqrt\(#ref3\)'):
        edi.Project.load(source)
