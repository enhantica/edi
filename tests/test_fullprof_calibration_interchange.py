# SPDX-License-Identifier: BSD-3-Clause
"""Ownership and refinement checks for FullProf calibration records."""

import re
import subprocess
from importlib.util import find_spec
from pathlib import Path

import edi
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
    return native.make_project(native.cif_text(fields, {}), tof=False)


def _source(path, res, extra=''):
    path.write_text(f'! IRESO={res}\n' + (_TABLE if res == 4 else _LAW) + extra, encoding='utf-8')
    return path


def _export(project_path, output, *, fixed=False):
    extension = find_spec('edi._edi')
    assert extension is not None and extension.origin is not None
    cli = Path(extension.origin).resolve().parents[2] / 'cli' / 'easydiffraction'
    if not cli.is_file():
        cli = cli.with_suffix('.exe')
    args = [cli, 'export-fullprof', project_path, output]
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
    if from_wave:
        project.experiment.instrument_locked = False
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
    for locked in [True, False]:
        project.experiment.instrument_locked = locked
        project.save_as(str(start))
        output = tmp_path / str(locked)
        result = _export(start, output)
        assert result.returncode == 0, result.stderr
        assert bool(_wave_records(output)) == (locked and res < 4)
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
        (0, 'broad_gauss_u', 'broad_gauss_strain'),
        (3, 'broad_lorentz_x', 'broad_lorentz_strain'),
        (4, 'broad_lorentz_y', 'broad_lorentz_size'),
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
    tag = f'_peak_correction.{width}' if paired else f'_peak.{width}'
    key = tag.lstrip('_')
    text = re.sub(rf'(?m)^({re.escape(tag)}|_peak\.{sample}) .*\n', '', bank.read_text())
    bank.write_text(text + f'\n{tag} 0.02()\n_peak.{sample} 0.01\n', encoding='utf-8')
    expression = '0.005 + 0.25*u' if mode == 'adds' else '0.03 - u'
    aliases = f'u bank.{key}\nstrain bank.peak.{sample}\n'
    relations = f'combine "strain = {expression}" true\n'
    if mode == 'survives_elsewhere':
        aliases += 'size bank.peak.broad_gauss_size\n'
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
