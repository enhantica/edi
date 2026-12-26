# SPDX-License-Identifier: BSD-3-Clause
"""Ownership and refinement checks for FullProf calibration records."""

import re
import subprocess
from importlib.util import find_spec
from pathlib import Path

import edi
import numpy as np
import pytest
from fixtures import instrument_cif_source as native

_TABLE = '2\n10 0.25 0.05\n170 0.47 0.13\n'
_LAW = 'PROF 7 0 0 0\n0.012 0.001 0.028 0.02 0.014 0.031\n'
_WAVE_TAG = '_instrument.setup_wavelength'
_DOUBLETS = {
    native.SECOND,
    native.RATIO,
    '_instrument.setup_polarization_coefficient',
    '_instrument.setup_monochromator_twotheta',
}


def _initial_project(text, *, tof):
    project = edi.Project(name='instrument_source')
    project.structures.add_from_cif_str(native.PHASE)
    bank = edi.ExperimentFactory.from_cif_str(text)
    bank.linked_structures.create(structure_id='phase', scale=1)
    project.experiments.add(bank)
    if tof:
        bank.data = edi.PdTofData(
            time_of_flight=np.arange(1840.0, 3060.0, 4), intensity_meas=[], intensity_meas_su=[]
        )
    else:
        bank.data = edi.PdCwlData(
            two_theta=np.arange(54.0, 105.0, 0.125), intensity_meas=[], intensity_meas_su=[]
        )
    return project


def _cw_project(probe='xray'):
    fields = native.CW_LAW | {
        '_experiment_type.radiation_probe': probe,
        '_scattering_source.xray_form_factor': 'it1992',
        '_scattering_source.xray_dispersion': 'sasaki1989',
        '_instrument.setup_polarization_coefficient': 0,
        native.RATIO: 0,
        native.SECOND: 0,
    }
    if probe == 'neutron':
        fields = {
            key: value
            for key, value in fields.items()
            if key not in _DOUBLETS and not key.startswith('_scattering_source.xray_')
        }
    return _initial_project(native.cif_text(fields, {}), tof=False)


def _source(path, res, extra=''):
    path.write_text(f'! IRESO={res}\n' + (_TABLE if res == 4 else _LAW) + extra, encoding='utf-8')
    return path


_TOF_LAW = (
    'NPROF 9\n'
    'TOFRG 1000 5 20000\n'
    'D2TOF 2950 1.5\n'
    'TWOTH 91\n'
    'SIGMA 5 3.5 26\n'
    'GAMMA 0.13 0.37 2.1\n'
    'ALFBE 0.31 0.23 0.16 0.1\n'
    'END\n'
)
_TOF_ROWS = '0.5 60 1 0.3 0.2 0\n1.5 80 2 0.3 0.2 0\n'


def _tof_project():
    return _initial_project(
        native.cif_text(native.TOF_LAW | native.sample_terms(True), {}), tof=True
    )


def _cli():
    extension = find_spec('edi._edi')
    assert extension is not None and extension.origin is not None
    cli = Path(extension.origin).resolve().parents[2] / 'cli' / 'easydiffraction'
    return cli if cli.is_file() else cli.with_suffix('.exe')


def _export(project_path, output, *, fixed=False):
    args = [_cli(), 'export-fullprof', project_path, output]
    if fixed:
        args.append('--fixed')
    return subprocess.run(args, check=False, capture_output=True, text=True, timeout=20)


def _wave_records(path):
    (irf,) = path.glob('*.irf')
    return [
        line for line in irf.read_text(encoding='utf-8').splitlines() if line.startswith('WAVE')
    ]


@pytest.mark.parametrize('res', [1, 2, 3, 4])
@pytest.mark.parametrize('from_wave', [False, True])
def test_paired_neutron_wavelength_refinement_stays_pcr_owned(tmp_path, res, from_wave):
    project = _cw_project('neutron')
    wave = 'WAVE 1.24\n' if from_wave else ''
    source = _source(tmp_path / 'bank.irf', res, wave)
    project.experiment.load_instrument_file(str(source))
    project.experiment.instrument.setup_wavelength.free = True
    start = tmp_path / 'start'
    output = tmp_path / 'output'
    wanted = project.experiment.instrument.setup_wavelength.value
    project.save_as(str(start))
    result = _export(start, output)
    assert result.returncode == 0, result.stderr
    assert not _wave_records(output)
    reread = edi.Project.load(str(output / 'project.pcr'))
    assert reread.experiment.instrument.setup_wavelength.free
    assert reread.experiment.instrument.setup_wavelength.value == pytest.approx(wanted)


@pytest.mark.parametrize('res', [1, 2, 3, 4])
@pytest.mark.parametrize('ratio', [0, 0.35])
def test_paired_fixed_spectrum_keeps_its_values(tmp_path, res, ratio):
    project = _cw_project()
    source = _source(tmp_path / 'bank.irf', res, f'WAVE 1.04 1.12 {ratio}\n')
    project.experiment.load_instrument_file(str(source))
    start = tmp_path / 'start'
    project.save_as(str(start))
    output = tmp_path / 'output'
    result = _export(start, output)
    assert result.returncode == 0, result.stderr
    assert bool(_wave_records(output)) == (res < 4)
    reread = edi.Project.load(str(output / 'project.pcr'))
    instrument = reread.experiment.instrument
    assert instrument.setup_wavelength.value == pytest.approx(1.04)
    assert instrument.setup_wavelength_2_to_1_ratio.value == pytest.approx(ratio)
    if ratio:
        assert instrument.setup_wavelength_2.value == pytest.approx(1.12)


@pytest.mark.parametrize('res', [1, 2, 3, 4])
@pytest.mark.parametrize('probe', ['xray', 'neutron'])
def test_standalone_irf_restores_wavelength_and_probe(tmp_path, res, probe):
    project = _cw_project(probe)
    source = _source(tmp_path / 'bank.irf', res, f'WAVE 1.24\nJOBT {probe}\n')
    project.experiment.load_instrument_file(str(source))
    output = tmp_path / 'out.irf'
    project.experiment.save_instrument_file(str(output))
    receiver = _cw_project(probe)
    receiver.experiment.load_instrument_file(str(output))
    assert receiver.experiment.instrument.setup_wavelength.value == pytest.approx(1.24)
    other_probe = _cw_project('neutron' if probe == 'xray' else 'xray')
    with pytest.raises(native.ERRORS, match='another radiation probe'):
        other_probe.experiment.load_instrument_file(str(output))


@pytest.mark.parametrize('res', [1, 2, 3, 4])
def test_standalone_irf_doublet_has_an_explicit_disposition(tmp_path, res):
    project = _cw_project()
    source = _source(tmp_path / 'bank.irf', res, 'WAVE 1.04 1.12 0.35\n')
    project.experiment.load_instrument_file(str(source))
    output = tmp_path / 'out.irf'
    if res == 4:
        with pytest.raises(native.ERRORS, match='doublet'):
            project.experiment.save_instrument_file(str(output))
        assert not output.exists()
        return
    project.experiment.save_instrument_file(str(output))
    receiver = _cw_project()
    receiver.experiment.load_instrument_file(str(output))
    assert receiver.experiment.instrument.setup_wavelength.value == pytest.approx(1.04)
    assert receiver.experiment.instrument.setup_wavelength_2.value == pytest.approx(1.12)
    assert receiver.experiment.instrument.setup_wavelength_2_to_1_ratio.value == pytest.approx(
        0.35
    )


@pytest.mark.parametrize('res', [1, 2, 3, 4])
@pytest.mark.parametrize(
    ('first', 'second', 'ratio'),
    [
        (1.24, 1.24, -0.5),
        (1.24, 1.35, -0.5),
        (1.24, 1.24, 1.1),
        (-1, 1.35, 0),
        (1.24, -1, 0),
        (1.24, 0, 0.5),
    ],
)
def test_invalid_wave_triplet_is_refused_before_application(tmp_path, res, first, second, ratio):
    project = _cw_project()
    old = project.experiment.instrument.setup_wavelength.value
    source = _source(tmp_path / 'bank.irf', res, f'WAVE {first} {second} {ratio}\n')
    with pytest.raises(native.ERRORS, match=r'WAVE: .*wavelength'):
        project.experiment.load_instrument_file(str(source))
    assert project.experiment.instrument.setup_wavelength.value == old
    assert project.experiment.instrument_file is None


@pytest.mark.parametrize(
    ('second', 'ratio', 'effective_ratio'), [(1.24, 0.4, 0), (1.36, 0.4, 0.4), (0, 0, 0)]
)
def test_valid_wave_triplets_preserve_the_effective_spectrum(
    tmp_path, second, ratio, effective_ratio
):
    project = _cw_project()
    source = _source(tmp_path / 'bank.irf', 1, f'WAVE 1.24 {second} {ratio}\n')
    project.experiment.load_instrument_file(str(source))
    assert project.experiment.instrument.setup_wavelength.value == pytest.approx(1.24)
    assert project.experiment.instrument.setup_wavelength_2_to_1_ratio.value == pytest.approx(
        effective_ratio
    )


@pytest.mark.parametrize('field', ['ratio', 'calibration'])
def test_pcr_checks_wavelength_values_before_file_overrides(tmp_path, field):
    project = _cw_project()
    source = _source(tmp_path / 'bank.irf', 1, 'WAVE 1.24 1.24 0\n')
    project.experiment.load_instrument_file(str(source))
    start = tmp_path / 'start'
    output = tmp_path / 'output'
    project.save_as(str(start))
    result = _export(start, output, fixed=True)
    assert result.returncode == 0, result.stderr
    pcr = output / 'project.pcr'
    records = pcr.read_text(encoding='utf-8').splitlines()
    heading, index = ('! Lambda1', 2) if field == 'ratio' else ('! Zero Code SyCos', 6)
    i = next(i for i, line in enumerate(records) if line.startswith(heading))
    values = records[i + 1].split()
    values[index] = '-0.5'
    records[i + 1] = ' '.join(values)
    pcr.write_text('\n'.join(records) + '\n', encoding='utf-8')
    with pytest.raises(native.ERRORS, match=r'(intensity ratio|PCR Lambda)'):
        edi.Project.load(str(pcr))


@pytest.mark.parametrize(
    ('index', 'width', 'sample'),
    [
        (0, 'broad_gauss_u', 'strain_gauss'),
        (3, 'broad_lorentz_x', 'strain_lorentz'),
        (4, 'broad_lorentz_y', 'size_lorentz'),
    ],
)
@pytest.mark.parametrize('paired', [False, True])
@pytest.mark.parametrize('mode', ['adds', 'cancels', 'survives_elsewhere'])
def test_pcr_refinement_count_uses_emitted_ordinals(tmp_path, paired, mode, index, width, sample):
    start = _linked_width_project(tmp_path, paired=paired, mode=mode, width=width, sample=sample)
    output = tmp_path / 'output'
    result = _export(start, output)
    if mode == 'cancels':
        assert result.returncode != 0
        assert 'has no emitted FullProf code' in result.stderr
        assert not output.exists()
        assert _export(start, output, fixed=True).returncode == 0
        return
    assert result.returncode == 0, result.stderr
    assert len(edi.Project.load(str(output / 'project.pcr')).free_parameters) == 1
    records = (output / 'project.pcr').read_text(encoding='utf-8').splitlines()
    assert (
        next(line for line in records if '!Number of refined parameters' in line).split()[0] == '1'
    )
    i = next(i for i, line in enumerate(records) if line.startswith('! U V W X Y GauSiz'))
    codes = list(map(float, records[i + 2].split()[:7]))
    assert (codes[index] != 0) == (mode == 'adds')
    assert (codes[5] != 0) == (mode == 'survives_elsewhere')


def _linked_width_project(tmp_path, *, paired, mode, width, sample):
    project = _cw_project()
    if paired:
        source = _source(tmp_path / 'bank.irf', 4)
        project.experiment.load_instrument_file(str(source))
    start = tmp_path / 'start'
    project.save_as(str(start))
    bank = start / 'experiments/bank.edi'
    tag = f'_peak_correction.{width}' if paired else f'_instrument_profile.{width}'
    key = tag.lstrip('_')
    text = re.sub(rf'(?m)^{re.escape(tag)} .*\n', '', bank.read_text())
    values = dict.fromkeys(['size_gauss', 'size_lorentz', 'strain_gauss', 'strain_lorentz'], 0)
    values[sample] = 0.01
    items = {'structure_id': 'phase', 'size_model': 'isotropic', 'strain_model': 'isotropic'}
    items |= values
    row = 'loop_\n' + ''.join(f'_microstructure.{item}\n' for item in items)
    row += ' '.join(map(str, items.values())) + '\n'
    bank.write_text(f'{text}\n{tag} 0.02()\n{row}', encoding='utf-8')
    expression = '0.005 + 0.25*u' if mode == 'adds' else '0.03 - u'
    aliases = f'u bank.{key}\nstrain bank.microstructure.phase.{sample}\n'
    relations = f'combine "strain = {expression}" true\n'
    if mode == 'survives_elsewhere':
        aliases += 'size bank.microstructure.phase.size_gauss\n'
        relations += 'keep "size = u" true\n'
    analysis = start / 'analysis/analysis.edi'
    analysis.write_text(
        analysis.read_text()
        + '\nloop_\n_alias.id\n_alias.parameter_unique_name\n'
        + aliases
        + '\nloop_\n_constraint.id\n_constraint.expression\n_constraint.enabled\n'
        + relations,
        encoding='utf-8',
    )
    return start


@pytest.mark.parametrize('origin', ['native', 'cif'])
def test_standalone_cw_table_carries_a_wavelength_without_irf_provenance(tmp_path, origin):
    fields = (
        native.CW_TABLE
        | native.CW_TERMS
        | {
            native.WAVELENGTH: 1.24,
            native.RATIO: 0,
            '_instrument.setup_polarization_coefficient': 0,
        }
    )
    knots = native.CW_KNOTS | {'centre_shift': (0, 0)}
    project = native.make_project(native.cif_text(fields, knots), tof=False)
    if origin == 'cif':
        project = _cw_project()
        source = tmp_path / 'bank.cif'
        source.write_text(native.cif_text(fields, knots), encoding='utf-8')
        project.experiment.load_instrument_file(str(source))
    output = tmp_path / 'out.irf'
    project.experiment.save_instrument_file(str(output))
    receiver = _cw_project()
    receiver.experiment.load_instrument_file(str(output))
    assert receiver.experiment.instrument.setup_wavelength.value == pytest.approx(1.24)


def test_fullprof_refuses_equal_active_wavelengths_on_export(tmp_path):
    project = _cw_project()
    instrument = project.experiment.instrument
    instrument.setup_wavelength_2.value = instrument.setup_wavelength.value
    instrument.setup_wavelength_2_to_1_ratio.value = 0.25
    with pytest.raises(native.ERRORS, match='the second line is active'):
        project.experiment.save_instrument_file(str(tmp_path / 'out.irf'))
    start = tmp_path / 'start'
    output = tmp_path / 'output'
    project.save_as(str(start))
    result = _export(start, output, fixed=True)
    assert result.returncode != 0
    assert 'the second line is active' in result.stderr
    assert not output.exists()


def test_paired_law_refuses_partial_file_ownership_of_an_active_doublet(tmp_path):
    project = _cw_project()
    source = _source(tmp_path / 'bank.irf', 1, 'WAVE 1.24\n')
    project.experiment.load_instrument_file(str(source))
    instrument = project.experiment.instrument
    instrument.setup_wavelength_2.value = 1.358
    instrument.setup_wavelength_2_to_1_ratio.value = 0.25
    start = tmp_path / 'start'
    output = tmp_path / 'output'
    project.save_as(str(start))
    result = _export(start, output, fixed=True)
    assert result.returncode != 0
    assert 'requires one owner for both wavelengths' in result.stderr
    assert not output.exists()


@pytest.mark.parametrize(
    ('gauss_law', 'lorentz_law', 'z', 'res'),
    [
        ('tan_theta', 'tan_theta', 0, 0),
        ('tan_theta', 'tan_theta', 0.1, 1),
        ('tan_theta', 'two_theta', 0, 2),
        ('two_theta', 'two_theta', 0, 3),
    ],
)
@pytest.mark.parametrize('fixed', [False, True])
def test_native_cw_fullprof_export_preserves_active_width_law(
    tmp_path, gauss_law, lorentz_law, z, res, fixed
):
    fields = {
        key: value
        for key, value in native.CW_LAW.items()
        if key not in _DOUBLETS and not key.startswith('_scattering_source.xray_')
    } | {
        '_experiment_type.radiation_probe': 'neutron',
        '_instrument_profile.broad_gauss_law': gauss_law,
        '_instrument_profile.broad_lorentz_law': lorentz_law,
        '_instrument_profile.broad_lorentz_z': z,
    }
    project = native.make_project(native.cif_text(fields, {}), tof=False)
    start, output = tmp_path / 'start', tmp_path / 'output'
    project.save_as(str(start))
    result = _export(start, output, fixed=fixed)
    assert result.returncode == 0, result.stderr
    reread = edi.Project.load(str(output / 'project.pcr'))
    companions = list(output.glob('*.irf'))
    assert len(companions) == int(res != 0)
    if companions:
        assert f'IRESO={res}' in companions[0].read_text()
    assert reread.experiment.instrument_profile.broad_lorentz_z.value == pytest.approx(z)
    # A pcr's own X is read as the phase's strain, an instrument file's as the instrument's
    # (ADR-0129).
    (phase,) = reread.experiment.microstructure if res == 0 else (None,)
    read = phase.strain_lorentz if phase else reread.experiment.instrument_profile.broad_lorentz_x
    assert read.value == pytest.approx(
        project.experiment.instrument_profile.broad_lorentz_x.value
    ), 'The exported X comes back in the place its file belongs to'
    project.calculate()
    reread.calculate()
    original, restored = project.experiment.data, reread.experiment.data
    calculated = np.interp(original.two_theta, restored.two_theta, restored.intensity_calc)
    assert np.linalg.norm(calculated - original.intensity_calc) < 0.01 * np.linalg.norm(
        original.intensity_calc
    )


@pytest.mark.parametrize(
    ('token', 'valid'),
    [
        ('+1.24D+0', True),
        ('+.124e1', True),
        ('0x1.4p0', False),
        ('1.24Q0', False),
        ('1.24-0', True),  # Fortran reads an exponent without its letter
    ],
)
def test_fullprof_pcr_and_irf_use_the_same_decimal_notation(tmp_path, token, valid):
    project = _cw_project('neutron')
    project.experiment.instrument_profile.broad_lorentz_z.value = 0
    start, output = tmp_path / 'start', tmp_path / 'output'
    project.save_as(str(start))
    result = _export(start, output)
    assert result.returncode == 0, result.stderr
    pcr = output / 'project.pcr'
    lines = pcr.read_text().splitlines()
    setup = next(i for i, line in enumerate(lines) if line.startswith('! Lambda1'))
    values = lines[setup + 1].split()
    values[0:2] = [token, token]
    lines[setup + 1] = ' '.join(values)
    calibration = next(i for i, line in enumerate(lines) if line.startswith('! Zero Code SyCos'))
    values = lines[calibration + 1].split()
    values[6] = token
    lines[calibration + 1] = ' '.join(values)
    pcr.write_text('\n'.join(lines) + '\n')
    irf = _source(tmp_path / 'bank.irf', 1, f'WAVE {token}\n')

    if valid:
        loaded = edi.Project.load(str(pcr))
        assert loaded.experiment.instrument.setup_wavelength.value == pytest.approx(1.24)
        project.experiment.load_instrument_file(str(irf))
        assert project.experiment.instrument.setup_wavelength.value == pytest.approx(1.24)
    else:
        with pytest.raises(native.ERRORS, match='FullProf number'):
            edi.Project.load(str(pcr))
        with pytest.raises(native.ERRORS, match='not a number'):
            project.experiment.load_instrument_file(str(irf))


@pytest.mark.parametrize(
    ('tof', 'header', 'row', 'valid'),
    [
        (False, '0x1.4p0 0 0', '1 0 0 100 1 1', False),
        (False, '+.124D1 0 0', '1 0 0 100 1 1', True),
        (True, '0 0 0', '1 0 0 100 1 1 0x1.4p0', False),
        (True, '0 0 0', '1 0 0 100 0 1 0x1.4p0', False),
        (True, '0 0 0', '+1 0 0 +1.D2 +1.d0 +1D0 +.124D1 2D1', True),
    ],
)
def test_fullprof_int_wavelength_uses_fortran_decimals(tmp_path, tof, header, row, valid):
    fixtures = Path(__file__).parent / 'fixtures/single_crystal/fullprof'
    source = (
        fixtures / 'sc-neut-tof_taurine_basic/taurine.pcr'
        if tof
        else fixtures / 'sc-neut-cwl_tbti_basic/tbti.pcr'
    )
    pcr = tmp_path / source.name
    pcr.write_bytes(source.read_bytes())
    tail = '2 0 0 100 1 1 1.24\n' if tof else ''
    pcr.with_suffix('.int').write_text(f'calibration\n(3i4,2f20.8,i4)\n{header}\n{row}\n{tail}')
    if valid:
        project = edi.Project.load(str(pcr))
        if not tof:
            assert project.experiment.instrument.setup_wavelength.value == pytest.approx(1.24)
    else:
        with pytest.raises(native.ERRORS, match='wavelength'):
            edi.Project.load(str(pcr))


def test_fullprof_refuses_a_free_z_without_publishing(tmp_path):
    project = _cw_project('neutron')
    project.experiment.instrument_profile.broad_lorentz_z.free = True
    start, output = tmp_path / 'start', tmp_path / 'output'
    project.save_as(str(start))
    result = _export(start, output)
    assert result.returncode != 0
    assert 'broad_lorentz_z' in result.stderr
    assert not output.exists()


@pytest.mark.parametrize('paired', [False, True])
def test_tof_fullprof_carries_calibration_and_profile_codes(tmp_path, paired):
    project = _initial_project(
        native.cif_text(native.TOF_LAW | native.sample_terms(True), {}), tof=True
    )
    bank = project.experiment
    if paired:
        source = tmp_path / 'bank.irf'
        bank.save_instrument_file(str(source))
        bank.load_instrument_file(str(source))
    bank.instrument.calib_d_to_tof_linear.free = True
    bank.instrument_profile.broad_gauss_sigma_1.free = True
    bank.microstructure[0].size_gauss.free = False
    start, output = tmp_path / 'start', tmp_path / 'output'
    project.save_as(str(start))

    result = _export(start, output)
    assert result.returncode == 0, result.stderr
    assert bool(list(output.glob('*.irf'))) is paired
    reread = edi.Project.load(str(output / 'project.pcr'))
    assert len(reread.free_parameters) == len(project.free_parameters) == 2
    assert reread.experiment.instrument.calib_d_to_tof_linear.value == pytest.approx(
        bank.instrument.calib_d_to_tof_linear.value
    )
    assert reread.experiment.instrument_profile.broad_gauss_sigma_1.value == pytest.approx(
        bank.instrument_profile.broad_gauss_sigma_1.value
    )


def _native_calibration(project, directory):
    project.save_as(str(directory))
    filename = directory / 'experiments' / f'{project.experiment.name}.edi'
    return dict(
        line.split(maxsplit=1)
        for line in filename.read_text().splitlines()
        if line.startswith((
            '_peak_profile.',
            '_instrument_profile.',
            '_peak_correction.',
            '_instrument.',
        ))
        and ' ' in line
    )


def _cw_widths(coefficient, laws, two_theta):
    u, v, w, x, y, z = coefficient
    theta = np.deg2rad(two_theta / 2)
    g = two_theta if laws[0] == 'two_theta' else np.tan(theta)
    lorentz = (
        (x * two_theta + y) * two_theta + z
        if laws[1] == 'two_theta'
        else x * np.tan(theta) + y / np.cos(theta) + z
    )
    return np.sqrt((u * g + v) * g + w), lorentz


@pytest.mark.parametrize(
    ('res', 'laws', 'coefficients'),
    [
        (2, ('tan_theta', 'two_theta'), (0.002, 0.0007, 0.014, 0.0000005, -0.00003, 0.009)),
        (3, ('two_theta', 'two_theta'), (0.0000007, -0.00004, 0.014, 0.0000005, -0.00003, 0.009)),
    ],
)
def test_standalone_fullprof_keeps_the_declared_width_laws(tmp_path, res, laws, coefficients):
    fixtures = Path(__file__).parent / 'fixtures/instrument_resolution/fullprof'
    source = fixtures / f'cw-{res}/lab6.irf'
    project = _cw_project()
    for stage in ('original', 'emitted'):
        project.experiment.load_instrument_file(str(source))
        values = _native_calibration(project, tmp_path / stage)
        actual_laws = tuple(
            values.get(f'_instrument_profile.broad_{kind}_law', 'tan_theta')
            for kind in ('gauss', 'lorentz')
        )
        assert actual_laws == laws
        slots = [('gauss', c) for c in 'uvw'] + [('lorentz', c) for c in 'xyz']
        decoded = tuple(
            float(values[f'_instrument_profile.broad_{kind}_{c}']) for kind, c in slots
        )
        for angle in (30.0, 110.0):
            assert _cw_widths(decoded, actual_laws, angle) == pytest.approx(
                _cw_widths(coefficients, laws, angle)
            )
        if stage == 'original':
            source = tmp_path / 'emitted.irf'
            project.experiment.save_instrument_file(str(source))
            project = _cw_project()


def _linked_pcr_calibration(tmp_path):
    project = _cw_project('neutron')
    project.experiment.load_instrument_file(str(_source(tmp_path / 'bank.irf', 1)))
    start, exported = tmp_path / 'source', tmp_path / 'exported'
    project.save_as(str(start))
    result = _export(start, exported)
    assert result.returncode == 0, result.stderr
    pcr = exported / 'project.pcr'
    lines = pcr.read_text().splitlines()
    n = next(i for i, line in enumerate(lines) if 'Number of refined parameters' in line)
    lines[n] = '1 !Number of refined parameters'
    n = next(i for i, line in enumerate(lines) if line.startswith('! U V W X Y GauSiz'))
    values, codes = lines[n + 1].split(), lines[n + 2].split()
    values[1:3], codes[1:3] = ['0.003', '0.007'], ['11.0', '11.0']
    lines[n + 1], lines[n + 2] = ' '.join(values), ' '.join(codes)
    pcr.write_text('\n'.join(lines) + '\n')
    return edi.Project.load(str(pcr))


def _sample_scale_measurement(project, factor):
    project.calculate()
    bank = project.experiment
    original = bank.data
    measured = np.asarray(original.intensity_calc) * factor
    bank.data = edi.PdCwlData(
        two_theta=original.two_theta,
        intensity_meas=measured,
        intensity_meas_su=np.sqrt(np.maximum(np.abs(measured), 1.0)),
    )
    return bank.linked_structures[0].scale


def test_pcr_linked_v_and_w_are_saved_and_used_for_a_sample_fit(tmp_path):
    project = _linked_pcr_calibration(tmp_path)
    assert len(project._constraints) == 1
    assert len(project.free_parameters) == 1
    declared = next(iter(project._constraints)).expression
    project.free_parameters[0].free = False
    scale = _sample_scale_measurement(project, 1.12)
    target_scale = scale.value * 1.12
    scale.free = True
    sample = tmp_path / 'sample'
    project.save_as(str(sample))

    reopened = edi.Project.load(str(sample))
    reopened.calculate()
    assert next(iter(reopened._constraints)).enabled
    assert next(iter(reopened._constraints)).expression == declared
    assert len(reopened.free_parameters) == 1
    reopened.fit()
    assert reopened.experiment.linked_structures[0].scale.value == pytest.approx(
        target_scale, rel=0.005
    )

    values = _native_calibration(reopened, tmp_path / 'fitted')
    assert float(values['_peak_correction.broad_gauss_v'].split('(')[0]) == pytest.approx(0.003)
    assert float(values['_peak_correction.broad_gauss_w'].split('(')[0]) == pytest.approx(0.007)
    reread = edi.Project.load(str(tmp_path / 'fitted'))
    assert next(iter(reread._constraints)).enabled
    reread.calculate()


def _joint_width_project():
    project = _cw_project('neutron')
    leader = project.experiment
    fields = {
        key: value
        for key, value in native.CW_LAW.items()
        if key not in _DOUBLETS and not key.startswith('_scattering_source.xray_')
    } | {'_experiment_type.radiation_probe': 'neutron'}
    follower = edi.ExperimentFactory.from_cif_str(native.cif_text(fields, {}))
    follower.name = 'follower'
    follower.linked_structures.create(structure_id='phase', scale=1)
    follower.data = edi.PdCwlData(
        two_theta=leader.data.two_theta,
        intensity_meas=leader.data.intensity_meas,
        intensity_meas_su=leader.data.intensity_meas_su,
    )
    project.experiments.add(follower)
    project.fitting_mode = 'joint'
    return project


def test_joint_fit_keeps_the_shared_follower_and_its_group(tmp_path):
    project = _joint_width_project()
    leader, follower = list(project.experiments)
    leader.instrument_profile.broad_gauss_w.shared = True
    held = leader.instrument_profile.broad_gauss_w.value + 0.02
    leader.instrument_profile.broad_gauss_w.value = held
    assert follower.instrument_profile.broad_gauss_w.value == pytest.approx(held)
    start = tmp_path / 'shared'
    project.save_as(str(start))

    project = edi.Project.load(str(start))
    leader, follower = list(project.experiments)
    assert leader.instrument_profile.broad_gauss_w.value == pytest.approx(held)
    assert follower.instrument_profile.broad_gauss_w.value == pytest.approx(held)
    assert leader.instrument_profile.broad_gauss_w.shared
    assert follower.instrument_profile.broad_gauss_w.shared
    project.calculate()
    for bank, factor in ((leader, 1.0), (follower, 1.1)):
        data = bank.data
        measured = np.asarray(data.intensity_calc) * factor
        bank.data = edi.PdCwlData(
            two_theta=data.two_theta,
            intensity_meas=measured,
            intensity_meas_su=np.sqrt(np.maximum(np.abs(measured), 1.0)),
        )
    scale = follower.linked_structures[0].scale
    target_scale = scale.value * 1.1
    scale.free = True
    project.fit_joint()
    assert scale.value == pytest.approx(target_scale, rel=0.005)
    assert follower.instrument_profile.broad_gauss_w.value == pytest.approx(held)
    leader.instrument_profile.broad_gauss_w.value = held + 0.01
    assert follower.instrument_profile.broad_gauss_w.value == pytest.approx(held + 0.01)


def _cw_source(tmp_path, kind):
    fixtures = Path(__file__).parent / 'fixtures'
    instrument = fixtures / 'instrument_resolution'
    if kind == 'irf':
        return instrument / 'fullprof/cw-2/lab6.irf', 'xray', ('tan_theta', 'two_theta')
    if kind == 'prm':
        source = tmp_path / 'bank.prm'
        source.write_text(
            'INS   BANK  1\n'
            'INS   HTYPE   PNCR\n'
            f'INS  1 ICONS{1.01:10.4f}{0.0:10.4f}{0.0:10.4f}\n'
            'INS  1PRCF      2    5   0.001000\n'
            'INS  1PRCF 1   120.0   10.0   280.0    1.4\n'
            'INS  1PRCF 2     2.0\n'
        )
        return source, 'neutron', ('tan_theta', 'tan_theta')
    if kind == 'instprm':
        return (
            instrument / 'gsas2_written/no-section-item-3.instprm',
            'neutron',
            ('tan_theta', 'tan_theta'),
        )
    if kind == 'maud':
        return fixtures / 'maud_asymmetry/default.par', 'xray', ('tan_theta', 'tan_theta')
    source = tmp_path / 'bank.cif'
    fields = native.CW_LAW | {
        '_instrument_profile.broad_gauss_law': 'two_theta',
        '_instrument_profile.broad_lorentz_law': 'two_theta',
        '_instrument_profile.broad_gauss_u': 0.0000007,
        '_instrument_profile.broad_gauss_v': -0.00004,
        '_instrument_profile.broad_lorentz_x': 0.0000005,
        '_instrument_profile.broad_lorentz_y': -0.00003,
    }
    source.write_text(native.cif_text(fields, {}))
    return source, 'xray', ('two_theta', 'two_theta')


@pytest.mark.parametrize('kind', ['irf', 'prm', 'instprm', 'maud', 'cif'])
def test_sources_keep_angular_widths_and_take_relations(tmp_path, kind):
    source, probe, laws = _cw_source(tmp_path, kind)
    project = _cw_project(probe)
    bank = project.experiment
    bank.load_instrument_file(str(source))
    before = _native_calibration(project, tmp_path / 'imported')
    angular_laws = tuple(
        before.get(f'_instrument_profile.broad_{item}_law', 'tan_theta')
        for item in ('gauss', 'lorentz')
    )
    assert angular_laws == laws

    # A sample parameter drives a calibration width, and a measurement zero reads it.
    width = bank.instrument_profile.broad_gauss_w
    width.uncertainty = 0.0001
    held = width.value
    scale = bank.linked_structures[0].scale
    offset = bank.instrument.calib_twotheta_offset
    for name, parameter in [('width', width), ('scale', scale), ('offset', offset)]:
        project._aliases.create(id=name, param=parameter)
    project._constraints.create(expression=f'width = {held:.17g} + 0.001 * (scale - 1)')
    project._constraints.create(expression=f'offset = 0.5 * (width - {held:.17g})')

    scale.value = 1.2
    project.calculate()
    assert width.value == pytest.approx(held + 0.0002)
    assert offset.value == pytest.approx(0.0001)
    saved = _native_calibration(project, tmp_path / 'related')
    assert (
        tuple(
            saved.get(f'_instrument_profile.broad_{item}_law', 'tan_theta')
            for item in ('gauss', 'lorentz')
        )
        == laws
    )
    reopened = edi.Project.load(str(tmp_path / 'related'))
    bank = reopened.experiment
    assert bank.instrument_file == source.name
    assert len(reopened._constraints) == 2
    assert not bank.instrument_profile.broad_gauss_w.free
    reopened.calculate()
    assert bank.instrument_profile.broad_gauss_w.value == pytest.approx(held + 0.0002)
    assert bank.instrument.calib_twotheta_offset.value == pytest.approx(0.0001)


@pytest.mark.parametrize(
    ('relative', 'heading', 'crossover'),
    [
        ('res5/PEARL_ISIS.irf', 'ireso: 5', False),
        ('res6-file/jason_gppd.irf', 'ireso: 6', True),
    ],
)
def test_standalone_tof_accepts_ireso_colon_heading(tmp_path, relative, heading, crossover):
    source = Path(__file__).parent / 'fixtures/instrument_resolution/fullprof' / relative
    assert heading in source.read_text().splitlines()[0]
    project = _initial_project(
        native.cif_text(native.TOF_LAW | native.sample_terms(True), {}), tof=True
    )
    project.experiment.load_instrument_file(str(source))
    directory = tmp_path / 'project'
    project.save_as(str(directory))
    text = (directory / 'experiments/bank.edi').read_text()
    assert ('_instrument.calib_d_to_tof_law crossover' in text) is crossover


def _corrections(project, directory):
    values = _native_calibration(project, directory)
    return tuple(
        float(values[f'_peak_correction.broad_gauss_{term}'].split('(')[0]) for term in ('v', 'w')
    )


def _cli_run(*args):
    result = subprocess.run(
        [_cli(), *args], capture_output=True, text=True, timeout=30, check=False
    )
    assert result.returncode == 0, result.stderr


def _measured(grid, intensity):
    return edi.PdCwlData(
        two_theta=grid,
        intensity_meas=intensity,
        intensity_meas_su=np.sqrt(np.maximum(np.abs(intensity), 1.0)),
    )


def _native_file(project, folder):
    project.save_as(str(folder))
    return folder / 'experiments' / f'{project.experiment.name}.edi'


@pytest.mark.parametrize('suffix', ['irf', 'instprm'])
def test_standalone_export_includes_paired_calibration_corrections(tmp_path, suffix):
    project = _linked_pcr_calibration(tmp_path)
    output = tmp_path / f'instrument.{suffix}'
    project.experiment.save_instrument_file(str(output))
    receiver = _cw_project('neutron')
    receiver.experiment.load_instrument_file(str(output))
    assert receiver.experiment.instrument_profile.broad_gauss_v.value == pytest.approx(0.004)
    assert receiver.experiment.instrument_profile.broad_gauss_w.value == pytest.approx(0.035)


def test_calculated_shared_group_saves_one_calibration(tmp_path):
    project = _joint_width_project()
    leader = next(iter(project.experiments))
    leader.instrument_profile.broad_gauss_w.shared = True
    leader.instrument_profile.broad_gauss_w.free = True
    leader.instrument_profile.broad_gauss_w.value = 0.048
    project.calculate()
    folder = tmp_path / 'calculated'
    project.save_as(str(folder))
    project = edi.Project.load(str(folder))
    for bank in project.experiments:
        assert bank.instrument_profile.broad_gauss_w.value == pytest.approx(0.048)
        assert bank.instrument_profile.broad_gauss_w.free


def _tof_calibration_with_corrections(tmp_path, *, table, width):
    fields = native.TOF_LAW | native.sample_terms(True) | {'_instrument_profile.rise_alpha_0': 0}
    knots = native.TOF_KNOTS if table else {}
    if table:
        fields[native.KIND] = 'table'
    project = native.make_project(native.cif_text(fields, knots), tof=True)
    file = _native_file(project, tmp_path / 'native')
    text = file.read_text() + '\n_instrument_correction.calib_d_to_tof_linear 17\n'
    if width:
        text += '_peak_correction.broad_gauss_sigma_1 1.25\n'
    file.write_text(text)
    return edi.Project.load(str(tmp_path / 'native')), fields, knots


@pytest.mark.parametrize('suffix', ['irf', 'instprm', 'cif'])
def test_tof_standalone_law_exports_width_and_calibration_corrections(tmp_path, suffix):
    project, fields, knots = _tof_calibration_with_corrections(tmp_path, table=False, width=True)
    file = tmp_path / f'instrument.{suffix}'
    project.experiment.save_instrument_file(str(file))
    receiver = _initial_project(native.cif_text(fields, knots), tof=True)
    receiver.experiment.load_instrument_file(str(file))
    assert receiver.experiment.instrument.calib_d_to_tof_linear.value == pytest.approx(
        fields[native.DIFC] + 17
    )
    assert receiver.experiment.instrument_profile.broad_gauss_sigma_1.value == pytest.approx(
        fields['_instrument_profile.broad_gauss_sigma_1'] + 1.25
    )


@pytest.mark.parametrize('suffix', ['irf', 'cif'])
def test_tof_table_exports_calibration_and_names_unrepresentable_width(tmp_path, suffix):
    project, fields, _ = _tof_calibration_with_corrections(tmp_path, table=True, width=False)
    file = tmp_path / f'instrument.{suffix}'
    project.experiment.save_instrument_file(str(file))
    receiver = _initial_project(
        native.cif_text(native.TOF_LAW | native.sample_terms(True), {}), tof=True
    )
    receiver.experiment.load_instrument_file(str(file))
    assert receiver.experiment.instrument.calib_d_to_tof_linear.value == pytest.approx(
        fields[native.DIFC] + 17
    )
    # A width on the law basis cannot in general be represented by the same table's knots.
    edited = tmp_path / 'edited'
    model_file = _native_file(project, edited)
    model_file.write_text(model_file.read_text() + '\n_peak_correction.broad_gauss_sigma_1 1.25\n')
    project = edi.Project.load(str(edited))
    bad = tmp_path / f'unrepresentable.{suffix}'
    with pytest.raises(native.ERRORS, match=r'_peak_correction\.broad_gauss_sigma_1'):
        project.experiment.save_instrument_file(str(bad))
    assert not bad.exists()


@pytest.mark.parametrize('resolution', ['table', 'two-theta'])
def test_cw_standalone_names_a_correction_on_a_different_basis(tmp_path, resolution):
    fields = native.CW_LAW | {
        native.SECOND: 0,
        native.RATIO: 0,
        '_instrument.setup_polarization_coefficient': 0,
    }
    knots = {}
    if resolution == 'table':
        fields[native.KIND] = 'table'
        knots = {key: value for key, value in native.CW_KNOTS.items() if key != 'centre_shift'}
    else:
        fields['_instrument_profile.broad_gauss_law'] = 'two_theta'
        fields['_instrument_profile.broad_lorentz_law'] = 'two_theta'
    project = native.make_project(native.cif_text(fields, knots), tof=False)
    native_file = _native_file(project, tmp_path / 'native')
    native_file.write_text(native_file.read_text() + '\n_peak_correction.broad_gauss_w 0.01\n')
    project = edi.Project.load(str(tmp_path / 'native'))
    for suffix in ('irf', 'cif', 'instprm'):
        file = tmp_path / f'instrument.{suffix}'
        with pytest.raises(native.ERRORS, match=r'_peak_correction\.broad_gauss_w'):
            project.experiment.save_instrument_file(str(file))
        assert not file.exists()


def test_standalone_crossover_exports_thermal_calibration_corrections(tmp_path):
    fields = (
        native.CROSSOVER
        | native.sample_terms(True)
        | dict.fromkeys([*native.TOF_RATES, native.QUADRATIC], 0)
        | {'_instrument.calib_d_to_tof_thermal_offset': 0}
    )
    project = native.make_project(native.cif_text(fields, {}), tof=True)
    file = _native_file(project, tmp_path / 'native')
    tag = '_instrument_correction.calib_d_to_tof_thermal_linear'
    file.write_text(file.read_text() + f'\n{tag} 13\n')
    project = edi.Project.load(str(tmp_path / 'native'))
    for suffix in ('irf', 'cif'):
        file = tmp_path / f'instrument.{suffix}'
        project.experiment.save_instrument_file(str(file))
        receiver = _initial_project(native.cif_text(fields, {}), tof=True)
        receiver.experiment.load_instrument_file(str(file))
        values = _native_calibration(receiver, tmp_path / f'reopened-{suffix}')
        tag = '_instrument.calib_d_to_tof_thermal_linear'
        assert float(values[tag]) == pytest.approx(fields[tag] + 13)


@pytest.mark.parametrize('irregular', [False, True])
def test_assigning_measured_data_replaces_a_calculation_range(tmp_path, irregular):
    project = _cw_project('neutron')
    file = _native_file(project, tmp_path / 'grid')
    assert '_data_range.' in file.read_text()
    project = edi.Project.load(str(tmp_path / 'grid'))
    project.calculate()
    data = project.experiment.data
    axis = np.array(data.two_theta)
    counts = np.asarray(data.intensity_calc) * 1.17
    errors = 4 + np.arange(len(axis)) / 100
    if irregular:
        axis[3] += 0.02
    experiment = project.experiment
    experiment.data = edi.PdCwlData(
        two_theta=axis, intensity_meas=counts, intensity_meas_su=errors
    )
    # Other data can take the place of measured data (ADR-0126).
    experiment.data = _measured(axis, counts + 1)
    np.testing.assert_allclose(experiment.data.intensity_meas, counts + 1)
    experiment.data = edi.PdCwlData(
        two_theta=axis, intensity_meas=counts, intensity_meas_su=errors
    )
    experiment.linked_structures[0].scale.free = True
    folder = tmp_path / 'sample'
    assert '_data_range.' not in _native_file(project, folder).read_text()
    reread = edi.Project.load(str(folder))
    np.testing.assert_allclose(reread.experiment.data.two_theta, axis)
    np.testing.assert_allclose(reread.experiment.data.intensity_meas, counts)
    np.testing.assert_allclose(reread.experiment.data.intensity_meas_su, errors)
    _cli_run('fit', folder, '--cores', '1')


def test_standalone_fullprof_refuses_the_thermal_offset_that_cif_keeps(tmp_path):
    fields = (
        native.CROSSOVER
        | native.sample_terms(True)
        | dict.fromkeys([*native.TOF_RATES, native.QUADRATIC], 0)
    )
    project = native.make_project(native.cif_text(fields, {}), tof=True)
    tag = '_instrument.calib_d_to_tof_thermal_offset'
    irf = tmp_path / 'calibrated.irf'
    with pytest.raises(native.ERRORS, match=tag):
        project.experiment.save_instrument_file(str(irf))
    assert not irf.exists()

    folder = tmp_path / 'standard'
    _native_file(project, folder)
    cli = subprocess.run(
        [_cli(), 'instrument', 'save', folder, project.experiment.name, irf],
        check=False,
        capture_output=True,
        text=True,
        timeout=20,
    )
    assert cli.returncode != 0 and tag in cli.stderr
    assert not irf.exists()

    paired = tmp_path / 'paired'
    result = _export(folder, paired)
    assert result.returncode == 0, result.stderr
    reread = edi.Project.load(str(paired / 'project.pcr'))
    assert float(_native_calibration(reread, tmp_path / 'reopened-pair')[tag]) == fields[tag]

    cif = tmp_path / 'calibrated.cif'
    project.experiment.save_instrument_file(str(cif))
    receiver = _initial_project(native.cif_text(fields | {tag: 0}, {}), tof=True)
    receiver.experiment.load_instrument_file(str(cif))
    assert float(_native_calibration(receiver, tmp_path / 'reopened')[tag]) == fields[tag]


# Each file below breaks one rule of FullProf's record format. The wording of the refusals is a pin
# of today's output.
@pytest.mark.parametrize(
    ('old', 'new', 'message'),
    [
        pytest.param(
            'SIGMA 5 3.5 26\n',
            'SIGMA 5 3.5 26 0.5\n',
            'a non-zero Sigma-Q is not read',
            id='sigma-q',
        ),
        pytest.param(
            'ALFBE 0.31 0.23 0.16 0.1\n',
            'ALFBE 0.31 0.23 0.16 0.1 0.2 0\n',
            'alph-Q, beta-Q are not read',
            id='alpha-q',
        ),
        pytest.param(
            'NPROF 9\n', 'NPROF 10\n', 'NPROF 10 is not read with Res=5', id='other-profile'
        ),
        pytest.param(
            'TOFRG 1000 5 20000\n',
            'TOFRG 20000 5 1000\n',
            'TOFRG is not a minimum',
            id='falling-range',
        ),
        pytest.param('TWOTH 91\n', '', 'it needs D2TOF and TWOTH', id='no-angle'),
        pytest.param(
            'GAMMA 0.13 0.37 2.1\n', '', 'it needs SIGMA, GAMMA and ALFBE', id='no-gamma'
        ),
        pytest.param(
            'END\n',
            'LIST_SIG_GAM_ALF_BET_SHIFT\nEND\n',
            'the look-up table holds no rows',
            id='empty-table',
        ),
        pytest.param(
            'END\n',
            'LIST_SIG_GAM_ALF_BET_SHIFT 3\n' + _TOF_ROWS + 'END\n',
            'holds 2 rows, not its stated 3',
            id='short-table',
        ),
        pytest.param(
            'TOFRG 1000 5 20000\n',
            'LIST_SIG_GAM_ALF_BET_SHIFT\n' + _TOF_ROWS,
            'no column heading or N_POINTS declares it',
            id='table-without-axis',
        ),
        pytest.param(
            'END\n',
            '! TOF Sigma^2 Gamma Alpha Beta Shift\nLIST_SIG_GAM_ALF_BET_SHIFT\n'
            + _TOF_ROWS
            + 'END\n',
            'knots are times of flight',
            id='table-by-time',
        ),
    ],
)
def test_tof_irf_refuses_what_its_records_do_not_state(tmp_path, old, new, message):
    assert old in _TOF_LAW
    source = tmp_path / 'bank.irf'
    source.write_text('! IRESO=5\n' + _TOF_LAW.replace(old, new), encoding='utf-8')
    with pytest.raises(native.ERRORS, match=message):
        _tof_project().experiment.load_instrument_file(str(source))


_WIDTHS = '0.012 0.001 0.028 0.02 0.014 0.031\n'


# As above: the rule is FullProf's, the wording a pin of today's output.
@pytest.mark.parametrize(
    ('res', 'text', 'message'),
    [
        pytest.param(1, 'PROF 5 0 0 0\n' + _WIDTHS, 'PROF 5: only PROF 7', id='other-profile'),
        pytest.param(1, 'CTHM 1.5\n' + _WIDTHS, 'unsupported directive CTHM', id='cthm-above-1'),
        pytest.param(
            1,
            'N_POINTS 2\n' + _WIDTHS,
            'N_POINTS starts a table, which only Res=4 reads',
            id='table-of-a-law',
        ),
        pytest.param(
            4,
            '61\n10 0.25 0.05\n',
            'a Res=4 table holds at most 60 points',
            id='too-many-points',
        ),
        pytest.param(
            4,
            '2\n170 0.47 0.13\n10 0.25 0.05\n',
            'the Res=4 table is not in',
            id='falling-angles',
        ),
        pytest.param(
            4,
            '2\n10 0.25 0.05 0\n170 0.47 0.13 0\n',
            'a Res=4 row is',
            id='fourth-column',
        ),
        pytest.param(
            4,
            '2\n10 0.25 0.05\n',
            'the Res=4 table holds 1 rows, not its stated 2',
            id='short-table',
        ),
        pytest.param(1, 'PROF 7 0 0 0\n', 'no U V W X Y Z row', id='no-widths'),
        pytest.param(
            1,
            _WIDTHS + '0.02 0.001 0.028 0.02 0.014 0.031\n',
            'a second wavelength with its own width law',
            id='second-widths',
        ),
        pytest.param(
            1,
            'JOBT NEUT\nWAVE 1.04 1.12 0.35\n' + _WIDTHS,
            'a neutron file has one wavelength',
            id='neutron-doublet',
        ),
        pytest.param(
            1,
            'IRFTYPE TCH_pV_IRF2\n' + _WIDTHS,
            'and the file is read as Res=1',
            id='law-of-another-res',
        ),
    ],
)
def test_cw_irf_refuses_what_its_records_do_not_state(tmp_path, res, text, message):
    source = tmp_path / 'bank.irf'
    source.write_text(f'! IRESO={res}\n' + text, encoding='utf-8')
    with pytest.raises(native.ERRORS, match=message):
        _cw_project().experiment.load_instrument_file(str(source))


def test_tof_irf_law_records_reach_their_items(tmp_path):
    # FullProf's column order: Dtt1 Dtt2; Sigma-2 -1 -0; Gamma-2 -1 -0; alph0 beta0 alph1 beta1.
    source = tmp_path / 'bank.irf'
    source.write_text('! IRESO=5\n' + _TOF_LAW, encoding='utf-8')
    bank = _tof_project().experiment
    bank.load_instrument_file(str(source))
    assert bank.instrument.setup_twotheta_bank.value == pytest.approx(91)
    assert bank.instrument.calib_d_to_tof_linear.value == pytest.approx(2950)
    assert bank.instrument.calib_d_to_tof_quadratic.value == pytest.approx(1.5)
    profile = bank.instrument_profile
    assert profile.broad_gauss_sigma_2.value == pytest.approx(5)
    assert profile.broad_gauss_sigma_1.value == pytest.approx(3.5)
    assert profile.broad_gauss_sigma_0.value == pytest.approx(26)
    assert profile.broad_lorentz_gamma_1.value == pytest.approx(0.37)
    assert profile.rise_alpha_0.value == pytest.approx(0.31)
    assert profile.decay_beta_0.value == pytest.approx(0.23)
    assert profile.rise_alpha_1.value == pytest.approx(0.16)
    assert profile.decay_beta_1.value == pytest.approx(0.1)


def test_cw_irf_keyed_row_of_res_2_is_scaled_to_degrees(tmp_path):
    # A keyed row is in powers of 2θ/100: X is divided by 100², Y by 100, the rest stays.
    source = tmp_path / 'bank.irf'
    records = 'IRFTYPE TCH_pV_IRF2\nUVWXYZ 0.012 0.001 0.028 200 1.4 0.031\n'
    source.write_text('! IRESO=2\n' + records, encoding='utf-8')
    bank = _cw_project().experiment
    bank.load_instrument_file(str(source))
    profile = bank.instrument_profile
    assert profile.broad_gauss_u.value == pytest.approx(0.012)
    assert profile.broad_gauss_w.value == pytest.approx(0.028)
    assert profile.broad_lorentz_x.value == pytest.approx(0.02)
    assert profile.broad_lorentz_y.value == pytest.approx(0.014)
    assert profile.broad_lorentz_z.value == pytest.approx(0.031)


# FullProf's Cthm stands for a monochromator on characteristic radiation, K = 0.5, so K = 0.53 has
# no place. With K = 0.5 it is cos^2 of the monochromator angle: 0 at 90 degrees, which FullProf
# reads as no polarization. The message texts are pins of today's output.
@pytest.mark.parametrize(
    ('coefficient', 'monochromator', 'message'),
    [
        (0.53, 0, 'only characteristic X-ray polarization is representable'),
        (0.5, 90, 'ambiguous zero Cthm polarization'),
    ],
)
def test_fullprof_export_refuses_a_polarization_it_cannot_write(
    tmp_path, coefficient, monochromator, message
):
    fields = native.CW_LAW | {
        '_scattering_source.xray_form_factor': 'it1992',
        '_scattering_source.xray_dispersion': 'sasaki1989',
        '_instrument.setup_polarization_coefficient': coefficient,
        '_instrument.setup_monochromator_twotheta': monochromator,
        native.RATIO: 0,
        native.SECOND: 0,
    }
    project = _initial_project(native.cif_text(fields, {}), tof=False)
    start, output = tmp_path / 'start', tmp_path / 'output'
    project.save_as(str(start))
    result = _export(start, output)
    assert result.returncode != 0
    assert message in result.stderr
    assert not output.exists()


# A .pcr names its resolution file as one unquoted word, so a name with a blank becomes a numbered
# one. Both names are pins of today's output.
@pytest.mark.parametrize(
    ('name', 'written'), [('bank.irf', 'bank.irf'), ('my bank.irf', 'pattern_1.irf')]
)
def test_paired_irf_keeps_a_portable_name_or_takes_a_numbered_one(tmp_path, name, written):
    project = _cw_project()
    source = _source(tmp_path / name, 1, 'WAVE 1.04 1.12 0\n')
    project.experiment.load_instrument_file(str(source))
    start, output = tmp_path / 'start', tmp_path / 'output'
    project.save_as(str(start))
    result = _export(start, output)
    assert result.returncode == 0, result.stderr
    assert [path.name for path in output.glob('*.irf')] == [written]
