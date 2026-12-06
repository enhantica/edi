"""Small coupled-value fixtures shared by the sparse instrument entry points."""

from __future__ import annotations

import re
from dataclasses import dataclass, field
from pathlib import Path

import edi
import gemmi
import numpy as np
import pytest

FIXTURES = Path(__file__).resolve().parent
ERRORS = (edi.IoError, ValueError, RuntimeError)
HEADER = """data_bank
_edi.schema_version 3
_experiment_type.sample_form powder
_experiment_type.scattering_type bragg
"""
CW = """_experiment_type.beam_mode 'constant wavelength'
_experiment_type.radiation_probe xray
"""
TOF = """_experiment_type.beam_mode time-of-flight
_experiment_type.radiation_probe neutron
"""
CW_BASE = """_peak.type cwl-tch-pseudo-voigt
_peak.cutoff_fwhm 12
_instrument.setup_wavelength 1
_instrument.calib_twotheta_offset 0.125()
_peak.broad_gauss_u 0
_peak.broad_gauss_v 0
_peak.broad_gauss_w 0.04
_peak.broad_lorentz_x 0
_peak.broad_lorentz_y 0.01
"""
TOF_BASE = """_peak.type tof-jorgensen
_peak.cutoff_fwhm 12
_instrument.calib_d_to_tof_linear 3000
_instrument.calib_d_to_tof_offset 8()
_instrument.setup_twotheta_bank 90
_peak.broad_gauss_sigma_0 25
_peak.broad_gauss_sigma_1 0
_peak.broad_gauss_sigma_2 0
_peak.broad_gauss_size 0
_peak.broad_gauss_strain 0
"""
PHASE = """data_phase
_edi.schema_version 3
_space_group.name_h_m 'P 1'
_cell.length_a 1
_cell.length_b 0.8
_cell.length_c 0.7
_cell.angle_alpha 90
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
Si Si a Biso 0 0 0 1 0
"""
QUADRATIC = '_instrument.calib_d_to_tof_quadratic'
ALPHA0, ALPHA1 = '_peak.rise_alpha_0', '_peak.rise_alpha_1'
BETA0, BETA1 = '_peak.decay_beta_0', '_peak.decay_beta_1'
POLYNOMIAL = {QUADRATIC: 0, ALPHA0: 0.3, ALPHA1: 0.2, BETA0: 0.25, BETA1: 0.08}
ZERO_POLYNOMIAL = dict.fromkeys(POLYNOMIAL, 0)
WAVELENGTH = '_instrument.setup_wavelength'
SECOND = '_instrument.setup_wavelength_2'
RATIO = '_instrument.setup_wavelength_2_to_1_ratio'
WIDTH = '_peak.broad_gauss_w'
CW_ZERO = '_instrument.calib_twotheta_offset'
TOF_ZERO = '_instrument.calib_d_to_tof_offset'
DIFC = '_instrument.calib_d_to_tof_linear'
LAW = '_instrument.calib_d_to_tof_law'
KIND = '_peak.resolution_kind'
CROSSOVER = f"""{LAW} crossover
_instrument.calib_d_to_tof_thermal_offset 2.5
_instrument.calib_d_to_tof_thermal_linear 3010
_instrument.calib_d_to_tof_thermal_reciprocal 9
_instrument.calib_crossover_position 1.264
_instrument.calib_crossover_width 2.363
_peak.rise_epithermal_0 1.4705
_peak.decay_epithermal_0 2.483
_peak.rise_epithermal_1 -0.8533
_peak.decay_epithermal_1 9.298
_peak.rise_thermal_0 7.387
_peak.decay_thermal_0 27.18
_peak.rise_thermal_1 4.0124
_peak.decay_thermal_1 4.733
"""
TOF_KNOTS = """loop_
_peak_table.d_spacing
_peak_table.broad_gauss_variance
_peak_table.broad_lorentz_fwhm
_peak_table.rise_alpha
_peak_table.decay_beta
0.5 64 1.5 0.31 0.25
1.2 81 2.5 0.29 0.23
"""
TOF_TABLE = f'{KIND} table\n' + TOF_KNOTS
CW_KNOTS = """loop_
_peak_table.two_theta
_peak_table.broad_gauss_fwhm
_peak_table.broad_lorentz_fwhm
20 0.1 0.01
140 0.2 0.02
"""
CW_TABLE = f'{KIND} table\n' + CW_KNOTS
DOUBLET_DIAGNOSTIC = r'(?i)doublet|second (?:component|wavelength)|setup_wavelength_2'
POLY_DIAGNOSTIC = r'(?i)quadratic|polynomial|rise_alpha|decay_beta'
TABLE_DIAGNOSTIC = r'(?i)table|knots'
MIXED_DIAGNOSTIC = (
    r'(?i)(?:mix|multiple|different).{0,30}(?:source|provenance)|'
    r'(?:source|provenance).{0,30}(?:conflict|retained|several|multiple|cannot)'
)


def items(values):
    return ''.join(f'{tag} {value}\n' for tag, value in values.items())


@dataclass(frozen=True)
class Case:
    name: str
    beam: str
    base: str
    update: str
    expected: dict = field(default_factory=dict)
    refusal: str = ''
    source: str = ''


def doublet_cases():
    for name, old, patch, refusal in (
        ('drop-secondary', (1.06, 0.4), {SECOND: 0}, DOUBLET_DIAGNOSTIC),
        ('activate-without-secondary', (0, 0), {RATIO: 0.4}, DOUBLET_DIAGNOSTIC),
        ('activate-retaining-secondary', (1.06, 0), {RATIO: 0.4}, ''),
        ('disable-retaining-secondary', (1.06, 0.4), {RATIO: 0}, ''),
        ('add-secondary-inactive', (0, 0), {SECOND: 1.06}, ''),
        ('replace-both-enabled', (0, 0), {SECOND: 1.07, RATIO: 0.3}, ''),
        ('replace-both-disabled', (1.06, 0.4), {SECOND: 0, RATIO: 0}, ''),
        ('both-inconsistent', (1.06, 0), {SECOND: 0, RATIO: 0.4}, DOUBLET_DIAGNOSTIC),
    ):
        base = dict(zip((SECOND, RATIO), old, strict=True))
        yield Case(name, CW, CW_BASE + items(base), items(patch), base | patch, refusal)


def crossover_cases():
    for tag in POLYNOMIAL:
        short = tag.rsplit('.', 1)[-1]
        resets = items({key: value for key, value in ZERO_POLYNOMIAL.items() if key != tag})
        for name, held, refusal in (
            ('nonzero', 0.12, POLY_DIAGNOSTIC),
            ('free-zero', '0()', POLY_DIAGNOSTIC),
            ('fixed-zero', 0, ''),
        ):
            base = TOF_BASE + items(POLYNOMIAL | {tag: held})
            yield Case(
                f'to-crossover-{short}-{name}',
                TOF,
                base,
                CROSSOVER + resets,
                ZERO_POLYNOMIAL | {LAW: 'crossover'},
                refusal,
            )
        yield Case(
            f'into-crossover-{short}',
            TOF,
            TOF_BASE + items(ZERO_POLYNOMIAL) + CROSSOVER,
            items({tag: 0.12}),
            {},
            POLY_DIAGNOSTIC,
        )
    yield Case(
        'retire-crossover',
        TOF,
        TOF_BASE + items(ZERO_POLYNOMIAL) + CROSSOVER,
        items(POLYNOMIAL | {LAW: 'polynomial'}),
        POLYNOMIAL | {LAW: 'polynomial'},
    )


def table_cases():
    cw_knots = {'_peak_table.two_theta': (20.0, 140.0)}
    tof_knots = {'_peak_table.d_spacing': (0.5, 1.2)}
    for label, beam, base, knots, expected, replacement in (
        ('cw', CW, CW_BASE, CW_KNOTS, cw_knots, 25.0),
        ('tof', TOF, TOF_BASE + items(POLYNOMIAL), TOF_KNOTS, tof_knots, 0.6),
    ):
        table = f'{KIND} table\n' + knots
        held = base + table
        for name, target, patch, values, refusal in (
            ('kind-alone-unbacked', base, f'{KIND} table\n', {}, TABLE_DIAGNOSTIC),
            ('kind-alone-retains-knots', held, f'{KIND} table\n', expected, ''),
            ('knots-alone-under-law', base, knots, {}, TABLE_DIAGNOSTIC),
            (
                'knots-alone-with-kind',
                held,
                knots.replace(f'{next(iter(expected.values()))[0]:g} ', f'{replacement:g} ', 1),
                {key: (replacement, high) for key, (_, high) in expected.items()},
                '',
            ),
            ('both-enter-table', base, table, expected, ''),
            ('law-retires-knots', held, f'{KIND} law\n', dict.fromkeys(expected, ()), ''),
            ('law-with-supplied-knots', base, f'{KIND} law\n' + knots, {}, TABLE_DIAGNOSTIC),
        ):
            yield Case(f'{label}-{name}', beam, target, patch, values, refusal)
    neutral = TOF_BASE + items(ZERO_POLYNOMIAL)
    poly_table = TOF_BASE + items(POLYNOMIAL) + TOF_TABLE
    patch = CROSSOVER + items(ZERO_POLYNOMIAL)
    yield Case('crossover-retaining-table', TOF, poly_table, patch, {}, TABLE_DIAGNOSTIC)
    yield Case(
        'crossover-retiring-table',
        TOF,
        poly_table,
        patch + f'{KIND} law\n',
        {KIND: 'law', LAW: 'crossover', '_peak_table.d_spacing': ()},
    )
    yield Case(
        'table-retaining-crossover', TOF, neutral + CROSSOVER, TOF_TABLE, {}, TABLE_DIAGNOSTIC
    )
    yield Case(
        'table-replacing-crossover',
        TOF,
        neutral + CROSSOVER,
        items(POLYNOMIAL | {LAW: 'polynomial'}) + TOF_TABLE,
        {KIND: 'table', LAW: 'polynomial', **tof_knots},
    )


def provenance_cases():
    yield Case('cw-two-sources', CW, CW_BASE, items({WIDTH: 0.085}), {WIDTH: 0.085}, source='cw')
    yield Case(
        'tof-two-sources',
        TOF,
        TOF_BASE + items(POLYNOMIAL),
        items({'_peak.broad_gauss_sigma_0': 49}),
        {'_peak.broad_gauss_sigma_0': 49},
        source='tof',
    )
    yield Case(
        'maud-note-source', CW, CW_BASE, items({WIDTH: 0.085}), {WIDTH: 0.085}, source='maud'
    )


CASES = (*doublet_cases(), *crossover_cases(), *table_cases(), *provenance_cases())


def stage(root, case):
    root.mkdir(exist_ok=True, parents=True)
    peak_type = {'tof': 'tof-jorgensen', 'maud': 'cwl-pseudo-voigt-fcj'}
    profile = peak_type.get('tof' if case.beam == TOF else case.source, 'cwl-tch-pseudo-voigt')
    (root / 'update.cif').write_text(HEADER + case.beam + f'_peak.type {profile}\n' + case.update)
    bank = edi.ExperimentFactory.from_cif_str(HEADER + case.beam + case.base)
    project = edi.Project(name='sparse')
    project.experiments.clear()
    project.structures.clear()
    project.structures.add_from_cif_str(PHASE)
    project.experiments.add(bank)
    bank.linked_structures.create(structure_id='phase', scale=1)
    if case.beam == TOF:
        axis = np.arange(1800.0, 3100.0, 2.0)
        bank.data = edi.PdTofData(
            time_of_flight=axis,
            intensity_meas=np.ones_like(axis),
            intensity_meas_su=np.ones_like(axis),
        )
    else:
        axis = np.arange(35.0, 125.0, 0.2)
        bank.data = edi.PdCwlData(
            two_theta=axis, intensity_meas=np.ones_like(axis), intensity_meas_su=np.ones_like(axis)
        )
    if case.source:
        source = root / 'original.cif'
        if case.source == 'maud':
            source = root / 'original.par'
            source.write_bytes((FIXTURES / 'maud_asymmetry/shared.par').read_bytes())
        else:
            source.write_text(HEADER + case.beam + case.base)
        bank.load_instrument_file(str(source))
    assert_profile(project, case)
    project.save_as(root / 'before')
    return project


def experiment_text(root):
    return (root / 'experiments/bank.edi').read_text()


def assert_profile(project, case):
    bank = project.experiments['bank']
    project.calculate()
    values = np.asarray(bank.data.intensity_calc)
    assert values.size > 0 and np.isfinite(values).all() and values.max() > 0, (
        f'{case.name} must calculate a finite nonempty line from its admitted calibration.'
    )


def assert_outcome(root, case, accepted, error, after):
    before_path = root / 'before'
    if not accepted:
        diagnostic = error.replace(str(root), '')
        named = case.refusal and re.search(case.refusal, diagnostic)
        if case.source:
            source = 'original.par' if case.source == 'maud' else 'original.cif'
            named = re.search(MIXED_DIAGNOSTIC, diagnostic) or (
                source in diagnostic
                and 'update.cif' in diagnostic
                and re.search(r'(?i)lock|provenance', diagnostic)
            )
        assert named, (
            f'{case.name} must name the coupled value or mixed-source provenance: {error}'
        )
        assert experiment_text(after) == experiment_text(before_path), (
            f'{case.name} refusal must preserve the complete saved experiment.'
        )
        assert_profile(edi.Project.load(after), case)
        return
    assert not case.refusal, (
        f'{case.name} must refuse the invalid effective calibration before applying the file.'
    )
    block = gemmi.cif.read_string(experiment_text(after)).sole_block()
    for tag, wanted in case.expected.items():
        if isinstance(wanted, tuple):
            actual = tuple(map(float, block.find_values(tag)))
        else:
            token = gemmi.cif.as_string(block.find_value(tag) or '')
            if isinstance(wanted, str):
                actual = token or {KIND: 'law', LAW: 'polynomial'}.get(tag, '')
            else:
                assert not token.endswith('()'), f'{case.name} must keep {tag} fixed.'
                actual = float(token or '0')
        assert actual == wanted, f'{case.name} effective result must preserve the specified {tag}.'
    reopened = edi.Project.load(after)
    if case.source:
        previous = gemmi.cif.read_string(experiment_text(before_path)).sole_block()
        assert_attribution(edi.Project.load(before_path), reopened, case, previous, block)
    assert_profile(reopened, case)


def lock_rows(block):
    rows = block.find('_instrument_file_item.', ['tag', 'value'])
    return {gemmi.cif.as_string(tag): gemmi.cif.as_string(value) for tag, value in rows}


def assert_attribution(before, after, case, previous, block):
    old, new = before.experiments['bank'], after.experiments['bank']
    group, retained, changed, source = {
        'cw': ('instrument', ('setup_wavelength',), 'broad_gauss_w', 'original.cif'),
        'tof': ('instrument', ('calib_d_to_tof_linear',), 'broad_gauss_sigma_0', 'original.cif'),
        'maud': ('peak', ('asym_fcj_1', 'asym_fcj_2'), 'broad_gauss_w', 'original.par'),
    }[case.source]
    before_rows, current_rows = lock_rows(previous), lock_rows(block)
    assert new.instrument_locked, f'{case.name} must keep the admitted instrument locked.'
    for name in retained:
        tag = f'_{group}.{name}'
        field = getattr(getattr(new, group), name)
        assert field.value == getattr(getattr(old, group), name).value, (
            f'{case.name} must retain the old locked calibration value for {tag}.'
        )
        assert tag in current_rows and current_rows[tag] == before_rows[tag], (
            f'{case.name} must keep the original file value in the lock row for {tag}.'
        )
        with pytest.raises(ERRORS, match=rf'(?i)locked.*{re.escape(source)}'):
            field.free = True
    tag = f'_peak.{changed}'
    assert tag in current_rows and float(current_rows[tag]) == case.expected[tag], (
        f'{case.name} must record the newly supplied value in the lock row for {tag}.'
    )
    with pytest.raises(ERRORS, match=r'(?i)locked.*update\.cif'):
        getattr(new.peak, changed).free = True
    zero = TOF_ZERO if case.beam == TOF else CW_ZERO
    assert zero not in current_rows, (
        f'{case.name} must keep the zero offset outside file-lock provenance.'
    )
    if case.source == 'maud':
        note_tag = '_instrument_file.note'
        original_note = gemmi.cif.as_string(previous.find_value(note_tag) or '')
        note = gemmi.cif.as_string(block.find_value(note_tag) or '')
        assert 'MAUD' in original_note and 'residual' in original_note and note == original_note, (
            'The retained MAUD apertures must keep their conversion note through native reload.'
        )
