# SPDX-License-Identifier: BSD-3-Clause
"""Calibration, aperture and refinement records that live outside a width table."""

import re
import subprocess
from importlib.util import find_spec
from pathlib import Path

import edi
import pytest
from fixtures import instrument_cif_source as native

_FCJ = {
    '_peak_profile.function': 'cwl_tch_pseudo_voigt_fcj',
    '_instrument_profile.asym_fcj_sl': 0.02,
    '_instrument_profile.asym_fcj_dl': 0.03,
}
_KNOTS = native.CW_KNOTS | {'centre_shift': (0, 0)}


@pytest.fixture
def fullprof_cli():
    extension = find_spec('edi._edi')
    assert extension is not None and extension.origin is not None
    cli = Path(extension.origin).resolve().parents[2] / 'cli' / 'easydiffraction'
    return cli if cli.is_file() else cli.with_suffix('.exe')


def _cw_project(fields=None, knots=None):
    setup = (
        native.CW_TERMS
        | native.CW_TABLE
        | {
            '_scattering_source.xray_form_factor': 'it1992',
            '_scattering_source.xray_dispersion': 'sasaki1989',
            native.RATIO: 0,
            '_instrument.setup_polarization_coefficient': 0,
        }
    )
    return native.make_project(native.cif_text(setup | (fields or {}), knots or _KNOTS), tof=False)


def _assert_fitted_instrument(project, width, ratio):
    assert project.experiment.instrument.setup_wavelength_2.value == pytest.approx(width)
    assert project.experiment.instrument.setup_wavelength_2_to_1_ratio.value == pytest.approx(
        ratio
    )
    assert project.experiment.instrument_profile.asym_fcj_sl.value == pytest.approx(0.02)
    assert project.experiment.instrument_profile.asym_fcj_dl.value == pytest.approx(0.03)


@pytest.mark.parametrize('source', ['native', 'cif', 'irf'])
@pytest.mark.parametrize('ratio', [0, 0.35])
def test_fullprof_fcj_table_saves_as_native(tmp_path, fullprof_cli, source, ratio):
    wavelength = 1.014 if ratio else 0
    pair = {native.SECOND: wavelength, native.RATIO: ratio}
    project = _cw_project(_FCJ | pair)
    if source == 'cif':
        instrument = tmp_path / 'bank.cif'
        fields = native.CW_TABLE | _FCJ | pair | {'_instrument.setup_polarization_coefficient': 0}
        instrument.write_text(native.cif_text(fields, _KNOTS), encoding='utf-8')
        project.experiment.load_instrument_file(str(instrument))
    if source == 'irf':
        instrument = tmp_path / 'bank.irf'
        instrument.write_text(
            '! IRESO=4\nASYM 0.02 0.03\n2\n10 0.25 0.05\n170 0.47 0.13\n', encoding='utf-8'
        )
        project.experiment.load_instrument_file(str(instrument))
    start = tmp_path / 'start'
    output = tmp_path / 'fullprof'
    project.save_as(str(start))
    subprocess.run(
        [fullprof_cli, 'export-fullprof', start, output, '--fixed'],
        check=True,
        capture_output=True,
        text=True,
        timeout=20,
    )
    readback = edi.Project.load(str(output / 'project.pcr'))
    readback.calculate()
    saved = tmp_path / 'saved'
    readback.save_as(str(saved))
    reopened = edi.Project.load(str(saved))
    _assert_fitted_instrument(reopened, wavelength, ratio)
    (bank_file,) = (saved / 'experiments').glob('*.edi')
    assert '_instrument_profile.kind table' in bank_file.read_text(encoding='utf-8')


@pytest.mark.parametrize(
    ('column', 'correction', 'sample', 'index'),
    [
        ('U', 'broad_gauss_u', 'strain_gauss', 0),
        ('X', 'broad_lorentz_x', 'strain_lorentz', 3),
        ('Y', 'broad_lorentz_y', 'size_lorentz', 4),
    ],
)
@pytest.mark.parametrize('refine', ['correction', 'sample', 'both'])
def test_fullprof_table_shared_column_keeps_refinement(
    tmp_path, fullprof_cli, column, correction, sample, index, refine
):
    instrument = tmp_path / 'bank.cif'
    fields = native.CW_TABLE | {native.RATIO: 0, '_instrument.setup_polarization_coefficient': 0}
    instrument.write_text(native.cif_text(fields, _KNOTS), encoding='utf-8')
    law = _cw_project()
    law.experiment.load_instrument_file(str(instrument))
    start = tmp_path / 'start'
    law.save_as(str(start))
    (bank,) = (start / 'experiments').glob('*.edi')
    text = bank.read_text(encoding='utf-8')
    kind = sample.partition('_')[0]
    corr_code = '()' if refine in {'correction', 'both'} else ''
    sample_code = '()' if refine in {'sample', 'both'} else ''
    bank.write_text(
        f'{text}\n_peak_correction.{correction} 0.02{corr_code}\n'
        f'loop_\n_microstructure.structure_id\n_microstructure.{kind}_model\n'
        f'_microstructure.{sample}\nphase isotropic 0.01{sample_code}\n',
        encoding='utf-8',
    )
    output = tmp_path / 'fullprof'
    result = subprocess.run(
        [fullprof_cli, 'export-fullprof', start, output],
        check=False,
        capture_output=True,
        text=True,
        timeout=20,
    )
    if refine == 'both':
        assert result.returncode != 0
        assert f'FullProf {column} (' in result.stderr
        assert 'two independent refinement directions' in result.stderr
        assert not output.exists()
        return
    assert result.returncode == 0, result.stderr
    records = (output / 'project.pcr').read_text(encoding='utf-8').splitlines()
    heading = next(i for i, line in enumerate(records) if line.startswith('! U V W X Y GauSiz'))
    assert float(records[heading + 1].split()[index]) == pytest.approx(0.03)
    assert float(records[heading + 2].split()[index]) != 0
    reread = edi.Project.load(str(output / 'project.pcr'))
    assert [(field.name, field.value) for field in reread.free_parameters] == [
        (sample, pytest.approx(0.03))
    ]


@pytest.mark.parametrize('aperture', ['asym_fcj_sl', 'asym_fcj_dl'])
@pytest.mark.parametrize('value', [None, '?', '.', 0, 0.035])
def test_cif_fcj_table_requires_both_apertures(tmp_path, aperture, value):
    project = _cw_project(_FCJ)
    instrument = tmp_path / 'bank.cif'
    tag = f'_instrument_profile.{aperture}'
    fields = native.CW_TABLE | _FCJ | {native.RATIO: 0}
    if value is None:
        del fields[tag]
    else:
        fields[tag] = value
    instrument.write_text(native.cif_text(fields, _KNOTS), encoding='utf-8')
    bank = project.experiment
    if isinstance(value, (int, float)):
        bank.load_instrument_file(str(instrument))
        assert getattr(bank.instrument_profile, aperture).value == pytest.approx(value)
        return
    before = tmp_path / 'before'
    after = tmp_path / 'after'
    project.save_as(str(before))
    diagnostic = re.escape(tag) if value is None else 'invalid number'
    with pytest.raises(native.ERRORS, match=diagnostic):
        bank.load_instrument_file(str(instrument))
    project.save_as(str(after))
    assert native.experiment_bytes(before) == native.experiment_bytes(after)


@pytest.mark.parametrize(
    'missing', ['asym_bb_a0', 'asym_bb_b0', 'asym_bb_a1', 'asym_bb_b1', 'asym_bb_limit']
)
def test_cif_table_requires_other_active_asymmetry_fields(tmp_path, missing):
    fields = native.CW_TABLE | {
        '_peak_profile.function': 'cwl_pseudo_voigt_berar_baldinozzi',
        '_instrument_profile.asym_bb_a0': 0.1,
        '_instrument_profile.asym_bb_b0': 0.1,
        '_instrument_profile.asym_bb_a1': 0,
        '_instrument_profile.asym_bb_b1': 0,
        '_instrument_profile.asym_bb_limit': 180,
    }
    source = tmp_path / 'bank.cif'
    key = f'_instrument_profile.{missing}'
    source.write_text(
        native.cif_text({k: v for k, v in fields.items() if k != key}, _KNOTS), encoding='utf-8'
    )
    project = _cw_project()
    with pytest.raises(native.ERRORS, match=re.escape(key)):
        project.experiment.load_instrument_file(str(source))
    source.write_text(native.cif_text(fields, _KNOTS), encoding='utf-8')
    project.experiment.load_instrument_file(str(source))


def test_fullprof_table_requires_both_apertures_and_has_no_standalone_export(tmp_path):
    project = _cw_project(_FCJ)
    source = tmp_path / 'bank.irf'
    source.write_text('! IRESO=4\nASYM 0.02\n2\n10 0.25 0.05\n170 0.47 0.13\n', encoding='utf-8')
    with pytest.raises(native.ERRORS, match=r'ASYM|asym'):
        project.experiment.load_instrument_file(str(source))
    for extension, diagnostic in [('irf', 'S/L, D/L'), ('instprm', 'no resolution table')]:
        target = tmp_path / f'out.{extension}'
        with pytest.raises(native.ERRORS, match=diagnostic):
            project.experiment.save_instrument_file(str(target))
        assert not target.exists()


@pytest.mark.parametrize('explicit_zero', [False, True])
def test_cif_fcj_table_distinguishes_omitted_apertures_from_zero(tmp_path, explicit_zero):
    fields = native.CW_TABLE | {'_peak_profile.function': _FCJ['_peak_profile.function']}
    tags = ('_instrument_profile.asym_fcj_sl', '_instrument_profile.asym_fcj_dl')
    if explicit_zero:
        fields.update(dict.fromkeys(tags, 0))
    source = tmp_path / 'bank.cif'
    source.write_text(native.cif_text(fields, _KNOTS), encoding='utf-8')
    bank = _cw_project(_FCJ).experiment
    if explicit_zero:
        bank.load_instrument_file(str(source))
        assert (
            bank.instrument_profile.asym_fcj_sl.value
            == bank.instrument_profile.asym_fcj_dl.value
            == 0
        )
    else:
        with pytest.raises(
            native.ERRORS,
            match=r'_instrument_profile\.asym_fcj_sl, _instrument_profile\.asym_fcj_dl',
        ):
            bank.load_instrument_file(str(source))
        assert bank.instrument_profile.asym_fcj_sl.value == pytest.approx(0.02)
        assert bank.instrument_profile.asym_fcj_dl.value == pytest.approx(0.03)
