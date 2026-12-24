"""Small native controls for replacing an instrument with one complete CIF source."""

from __future__ import annotations

import hashlib
import re
from dataclasses import dataclass

import edi
import gemmi
import numpy as np
import pytest

ERRORS = (edi.IoError, ValueError, RuntimeError)
HEADER = """data_bank
_edi.schema_version 6
_experiment_type.sample_form powder
_experiment_type.scattering_type bragg
_peak_profile.cutoff_widths 12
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
WAVELENGTH = '_instrument.setup_wavelength'
SECOND = '_instrument.setup_wavelength_2'
RATIO = '_instrument.setup_wavelength_2_to_1_ratio'
CW_ZERO = '_instrument.calib_twotheta_offset'
TOF_ZERO = '_instrument.calib_d_to_tof_offset'
DIFC = '_instrument.calib_d_to_tof_linear'
QUADRATIC = '_instrument.calib_d_to_tof_quadratic'
WIDTH = '_instrument_profile.broad_gauss_w'
KIND = '_instrument_profile.kind'
LAW = '_instrument.calib_d_to_tof_law'
SAMPLE = '_microstructure.size_gauss'
CW_TERMS = {
    '_instrument_profile.broad_gauss_law': 'tan_theta',
    '_instrument_profile.broad_lorentz_law': 'tan_theta',
    '_instrument_profile.broad_gauss_u': 0.012,
    '_instrument_profile.broad_gauss_v': 0,
    WIDTH: 0.028,
    '_instrument_profile.broad_lorentz_x': 0.02,
    '_instrument_profile.broad_lorentz_y': 0.014,
    '_instrument_profile.broad_lorentz_z': 0.031,
}
TOF_WIDTHS = {
    '_instrument_profile.broad_gauss_sigma_0': 25,
    '_instrument_profile.broad_gauss_sigma_1': 3,
    '_instrument_profile.broad_gauss_sigma_2': 4,
    '_instrument_profile.broad_lorentz_gamma_0': 2,
    '_instrument_profile.broad_lorentz_gamma_1': 0.36,
    '_instrument_profile.broad_lorentz_gamma_2': 0.12,
}
TOF_RATES = {
    '_instrument_profile.rise_alpha_0': 0.30,
    '_instrument_profile.rise_alpha_1': 0.15,
    '_instrument_profile.decay_beta_0': 0.22,
    '_instrument_profile.decay_beta_1': 0.09,
}
CROSSOVER_TERMS = {
    '_instrument.calib_d_to_tof_thermal_offset': 2.5,
    '_instrument.calib_d_to_tof_thermal_linear': 3010,
    '_instrument.calib_d_to_tof_thermal_reciprocal': 9,
    '_instrument.calib_crossover_position': 1.264,
    '_instrument.calib_crossover_width': 2.363,
    '_instrument_profile.rise_time_epithermal_0': 1.4705,
    '_instrument_profile.decay_time_epithermal_0': 2.483,
    '_instrument_profile.rise_time_epithermal_1': -0.8533,
    '_instrument_profile.decay_time_epithermal_1': 9.298,
    '_instrument_profile.rise_time_thermal_0': 7.387,
    '_instrument_profile.decay_time_thermal_0': 27.18,
    '_instrument_profile.rise_time_thermal_1': 4.0124,
    '_instrument_profile.decay_time_thermal_1': 4.733,
}
CW_SETUP = {
    '_experiment_type.beam_mode': "'constant wavelength'",
    '_experiment_type.radiation_probe': 'xray',
    '_peak_profile.function': 'cwl_tch_pseudo_voigt',
    WAVELENGTH: 1.01,
    SECOND: 1.043,
    RATIO: 0.32,
    CW_ZERO: 0.17,
    '_instrument.setup_polarization_coefficient': 0.53,
    '_instrument.setup_monochromator_twotheta': 0,
}
TOF_SETUP = {
    '_experiment_type.beam_mode': 'time-of-flight',
    '_experiment_type.radiation_probe': 'neutron',
    '_peak_profile.function': 'tof_jorgensen_von_dreele',
    DIFC: 2940,
    TOF_ZERO: 9.25,
    '_instrument.setup_twotheta_bank': 92,
}
CW_LAW = CW_SETUP | CW_TERMS | {KIND: 'law'}
TOF_LAW = TOF_SETUP | TOF_WIDTHS | TOF_RATES | {LAW: 'polynomial', KIND: 'law', QUADRATIC: 1.4}
CROSSOVER = TOF_SETUP | TOF_WIDTHS | CROSSOVER_TERMS | {LAW: 'crossover', KIND: 'law'}
CW_TABLE = CW_SETUP | {KIND: 'table'}
TOF_TABLE = TOF_SETUP | {LAW: 'polynomial', QUADRATIC: 1.4, KIND: 'table'}
CW_KNOTS = {
    'two_theta': (10, 170),
    'broad_gauss_fwhm': (0.25, 0.47),
    'broad_lorentz_fwhm': (0.05, 0.13),
    'centre_shift': (-0.03, 0.09),
}
TOF_KNOTS = {
    'd_spacing': (0.3, 1.5),
    'broad_gauss_variance': (64, 81),
    'broad_lorentz_fwhm': (1.5, 2.5),
    'rise_alpha': (0.31, 0.29),
    'decay_beta': (0.25, 0.23),
    'centre_shift': (-0.6, 2.5),
}


@dataclass(frozen=True)
class Case:
    name: str
    target: str
    source: str
    missing: tuple[str, ...] = ()
    mixed: bool = False

    @property
    def tof(self):
        return self.source.startswith('tof') or self.source == 'crossover'


PROFILES = {
    'cw-law': (CW_LAW, {}, {}),
    'cw-table': (CW_TABLE, CW_KNOTS, CW_TERMS),
    'tof-law': (TOF_LAW, {}, {}),
    'tof-table': (TOF_TABLE, TOF_KNOTS, TOF_WIDTHS | TOF_RATES),
    'crossover': (CROSSOVER, {}, {QUADRATIC: 0} | dict.fromkeys(TOF_RATES, 0)),
}
CASES = (
    Case('replace-cw-table-with-law', 'cw-table', 'cw-law'),
    Case('replace-cw-law-with-table', 'cw-law', 'cw-table', mixed=True),
    Case('replace-tof-crossover-with-law', 'crossover', 'tof-law'),
    Case('replace-tof-law-with-crossover', 'tof-law', 'crossover'),
    Case('replace-tof-crossover-with-table', 'crossover', 'tof-table'),
    Case(
        'cw-missing-setup-and-widths',
        'cw-law',
        'cw-law',
        (WAVELENGTH, WIDTH, '_instrument_profile.broad_lorentz_y'),
    ),
    Case(
        'cw-mixed-missing-setup-and-widths',
        'cw-law',
        'cw-law',
        (WAVELENGTH, WIDTH, '_instrument_profile.broad_lorentz_y'),
        mixed=True,
    ),
    Case('cw-ratio-without-wavelength', 'cw-law', 'cw-law', (SECOND, WIDTH)),
    Case('cw-missing-table', 'cw-table', 'cw-table', ('_instrument_profile_table', WAVELENGTH)),
    Case(
        'cw-missing-table-widths',
        'cw-table',
        'cw-table',
        (
            '_instrument_profile_table.broad_gauss_fwhm',
            '_instrument_profile_table.broad_lorentz_fwhm',
        ),
    ),
    Case(
        'tof-missing-polynomial-terms',
        'tof-law',
        'tof-law',
        (
            DIFC,
            QUADRATIC,
            '_instrument_profile.broad_gauss_sigma_1',
            '_instrument_profile.decay_beta_0',
        ),
    ),
    Case(
        'tof-missing-crossover-branches',
        'crossover',
        'crossover',
        (
            '_instrument.calib_d_to_tof_thermal_linear',
            '_instrument.calib_crossover_width',
            '_instrument_profile.rise_time_epithermal_0',
            '_instrument_profile.decay_time_thermal_1',
        ),
    ),
    Case(
        'tof-missing-table-width-and-rate',
        'tof-table',
        'tof-table',
        (
            DIFC,
            '_instrument_profile_table.broad_gauss_variance',
            '_instrument_profile_table.decay_beta',
        ),
    ),
)


def table_text(knots):
    if not knots:
        return ''
    columns = ''.join(f'_instrument_profile_table.{tag}\n' for tag in knots)
    rows = ''.join(' '.join(map(str, row)) + '\n' for row in zip(*knots.values(), strict=True))
    return 'loop_\n' + columns + rows


def cif_text(fields, knots):
    scalars = ''.join(
        f'{tag} {value}\n'
        for tag, value in fields.items()
        if not tag.startswith('_microstructure.')
    )
    sample = {tag: value for tag, value in fields.items() if tag.startswith('_microstructure.')}
    sample_loop = ''
    if sample:
        sample_loop = 'loop_\n_linked_structure.structure_id\n_linked_structure.scale\nphase 1\n'
        sample_loop += 'loop_\n_microstructure.structure_id\n' + '\n'.join(sample) + '\n'
        sample_loop += 'phase ' + ' '.join(map(str, sample.values())) + '\n'
    return HEADER + scalars + sample_loop + table_text(knots)


def sample_terms(tof):
    terms = {SAMPLE: '0.023()'}
    if tof:
        terms |= dict.fromkeys(
            (
                '_microstructure.strain_gauss',
                '_microstructure.size_lorentz',
                '_microstructure.strain_lorentz',
            ),
            0,
        )
    return terms


def sample_width_rows(**terms):
    """The microstructure loop of an experiment's one phase, isotropic, with the given terms."""
    names = ('size_gauss', 'strain_gauss', 'size_lorentz', 'strain_lorentz')
    assert terms.keys() <= set(names), f'unknown sample widths: {terms.keys() - set(names)}'
    tags = ('structure_id', 'size_model', 'strain_model', *names)
    values = ' '.join(str(terms.get(name, 0)) for name in names)
    heading = ''.join(f'_microstructure.{tag}\n' for tag in tags)
    return f'\nloop_\n{heading}phase isotropic isotropic {values}\n'


def source_text(case):
    fields, knots, _ = PROFILES[case.source]
    declared = {tag: value for tag, value in fields.items() if tag not in case.missing}
    table = {
        tag: vals
        for tag, vals in knots.items()
        if '_instrument_profile_table' not in case.missing
        and f'_instrument_profile_table.{tag}' not in case.missing
    }
    # The complete resolution must transfer without adopting an unrelated sample width.
    return (PHASE + '\n' if case.mixed else '') + cif_text(declared | {SAMPLE: 0.37}, table)


def default_grid(tof):
    return (1840, 3056, 4) if tof else (54, 104.96, 0.08)


def make_project(text, *, tof, grid=None):
    if grid is not None:
        axis_name = 'time_of_flight' if tof else 'two_theta'
        text += ''.join(
            f'_data_range.{axis_name}_{key} {value:.12g}\n'
            for key, value in zip(('min', 'max', 'step'), grid, strict=True)
        )
    project = edi.Project(name='instrument_source')
    project.experiments.clear()
    project.structures.clear()
    project.structures.add_from_cif_str(PHASE)
    bank = edi.ExperimentFactory.from_cif_str(text)
    project.experiments.add(bank)
    if not bank.linked_structures:
        bank.linked_structures.create(structure_id='phase', scale=1)
    if grid is not None:
        return project
    if tof:
        axis = np.arange(1840.0, 3060.0, 4)
        bank.data = edi.PdTofData(
            time_of_flight=axis,
            intensity_meas=np.ones_like(axis),
            intensity_meas_su=np.ones_like(axis),
        )
    else:
        axis = np.arange(54.0, 105.0, 0.08)
        bank.data = edi.PdCwlData(
            two_theta=axis, intensity_meas=np.ones_like(axis), intensity_meas_su=np.ones_like(axis)
        )
    return project


def stage(root, case):
    root.mkdir(exist_ok=True, parents=True)
    (root / 'source.cif').write_text(source_text(case))
    target = (
        ('tof-law' if case.tof else 'cw-law') if case.target.endswith('-table') else case.target
    )
    fields, knots, inactive = PROFILES[target]
    old = (
        {DIFC: 3000, TOF_ZERO: '8()'}
        if case.tof
        else {WAVELENGTH: 1, SECOND: 1.06, RATIO: 0.4, CW_ZERO: '0.125()'}
    )
    text = cif_text(inactive | fields | sample_terms(case.tof) | old, knots)
    project = make_project(text, tof=case.tof, grid=default_grid(case.tof))
    profile(project)
    project.save_as(root / 'before')
    return project


def profile(project):
    project.calculate()
    values = np.asarray(project.experiments['bank'].data.intensity_calc)
    assert values.size > 0 and np.isfinite(values).all() and values.max() > 0, (
        'The calibration witness must calculate a finite nonempty profile.'
    )
    return values.copy()


def file_snapshot(path):
    return path.stat().st_mtime_ns, hashlib.sha256(path.read_bytes()).hexdigest()


def disk_snapshot(project_dir):
    paths = (project_dir, *project_dir.rglob('*'))
    return {
        str(path.relative_to(project_dir)): (
            path.stat().st_mtime_ns if path.is_dir() else file_snapshot(path)
        )
        for path in paths
    }


def experiment_bytes(save):
    return (save / 'experiments/bank.edi').read_bytes()


def assert_refused(case, accepted, error, root):
    assert not accepted, f'{case.name} must refuse an incomplete CIF at the import boundary.'
    # The exception, app status or primary CLI error must carry the missing set together.
    diagnostic = error.replace(str(root), '').strip()
    assert re.search(r'(?i)incomplete|missing|must (?:state|supply|include)', diagnostic), (
        f'{case.name} must describe the missing instrument data, received {diagnostic!r}.'
    )
    missing = [
        tag
        for tag in case.missing
        if not re.search(rf'(?<![\w.])_?{re.escape(tag.lstrip("_"))}(?![\w.])', diagnostic)
    ]
    assert not missing, f'{case.name} must name every missing item together. Omitted {missing}.'


def assert_replaced(case, accepted, error, before, after):
    assert accepted, f'{case.name} must admit the complete instrument source. {error}'
    applied = edi.Project.load(after)
    bank = applied.experiments['bank']
    assert bank.instrument_file == 'source.cif', (
        'The complete incoming calibration must become the sole source on reopen.'
    )
    assert (
        bank.microstructure['phase'].size_gauss.value == 0.023
        and bank.microstructure['phase'].size_gauss.free
    ), 'Replacing instrument resolution must preserve the receiving sample width and free flag.'
    fields, knots, inactive = PROFILES[case.source]
    block = gemmi.cif.read_string(experiment_bytes(after).decode()).sole_block()
    for tag, original in knots.items():
        assert (
            tuple(map(float, block.find_values(f'_instrument_profile_table.{tag}'))) == original
        ), f'The complete replacement must keep every authored table value for {tag}.'
    if not knots:
        assert not block.find('_instrument_profile_table.', ['broad_lorentz_fwhm']), (
            'A complete analytic source must retire the previous tabulated resolution.'
        )
    assert_source_items(case, bank, block, fields)
    expected = make_project(
        cif_text(inactive | fields | sample_terms(case.tof), knots),
        tof=case.tof,
        grid=default_grid(case.tof),
    )
    reference = profile(expected)
    original = profile(edi.Project.load(before))
    norm = np.linalg.norm(reference)
    assert np.linalg.norm(original - reference) / norm > 0.05, (
        'A measurably different initial pattern must expose retained calibration terms.'
    )
    assert np.linalg.norm(profile(applied) - reference) / norm < 1e-8, (
        'The reopened instrument must reproduce the complete source pattern on the same sample.'
    )


def assert_source_items(case, bank, block, fields):
    held, offset = (DIFC, TOF_ZERO) if case.tof else (WAVELENGTH, CW_ZERO)
    parameter = getattr(bank.instrument, held.split('.')[1])
    assert parameter.value == fields[held], 'The new source must supply the actual calibration.'
    assert not parameter.free, 'A loaded value must arrive fixed.'
    if case.tof:
        parameter.free = True
        assert parameter.free, 'The transferred TOF scale must remain fittable.'
    else:
        with pytest.raises(ERRORS, match='cromer-liberman'):
            parameter.free = True
        assert not parameter.free, 'The primary wavelength stays fixed with X-ray dispersion.'
        second = bank.instrument.setup_wavelength_2
        assert second.value == fields[SECOND] and not second.free, (
            'The file must supply the second wavelength as a fixed calibration value.'
        )
        second.free = True
        assert second.free, 'The second wavelength must remain fittable with X-ray dispersion.'
    supplied = set(map(gemmi.cif.as_string, block.find_values('_instrument_file_item.tag')))
    assert offset not in supplied, 'An imported zero offset must remain outside the file record.'
    if case.source == 'crossover':
        for tag in (QUADRATIC, *TOF_RATES):
            token = gemmi.cif.as_string(block.find_value(tag) or '')
            fixed_zero = not token or (float(token.strip('()')) == 0 and not token.endswith('()'))
            assert fixed_zero and tag not in supplied, (
                f'A complete crossover must retire the previous polynomial calibration item {tag}.'
            )
    if case.source == 'cw-table':
        assert WIDTH not in supplied, 'A complete table must drop the previous law width row.'
