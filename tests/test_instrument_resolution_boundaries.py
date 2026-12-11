# SPDX-License-Identifier: BSD-3-Clause
"""Resolution tables at the project, instrument import, and FullProf boundaries."""

import re
import subprocess
from importlib.util import find_spec
from pathlib import Path

import edi
import numpy as np
import pytest
from fixtures import instrument_cif_source as native


@pytest.mark.parametrize(
    ('tof', 'overrides', 'changed_knots', 'diagnostic'),
    [
        (False, {}, {'two_theta': (10, 10)}, 'ascend strictly'),
        (False, {}, {'broad_gauss_fwhm': (0, 0.47)}, 'broad_gauss_fwhm'),
        (False, {}, {'broad_lorentz_fwhm': (-0.05, 0.13)}, 'broad_lorentz_fwhm'),
        (True, {native.LAW: 'crossover'}, {}, 'no crossover form'),
    ],
)
def test_invalid_resolution_table_is_refused_at_load(
    tmp_path, tof, overrides, changed_knots, diagnostic
):
    if tof:
        fields = native.TOF_TABLE | native.TOF_WIDTHS | native.CROSSOVER_TERMS
        fields |= dict.fromkeys([*native.TOF_RATES, native.QUADRATIC], 0)
        knots = native.TOF_KNOTS
    else:
        fields = native.CW_TABLE | native.CW_TERMS
        knots = native.CW_KNOTS
    text = native.cif_text(fields | overrides | native.sample_terms(tof), knots | changed_knots)
    with pytest.raises(native.ERRORS, match=diagnostic):
        edi.ExperimentFactory.from_cif_str(text)

    law = native.TOF_LAW if tof else native.CW_LAW
    receiver = edi.ExperimentFactory.from_cif_str(
        native.cif_text(law | native.sample_terms(tof), {})
    )
    source = tmp_path / 'instrument.cif'
    source.write_text(text, encoding='utf-8')
    with pytest.raises(native.ERRORS, match=diagnostic):
        receiver.load_instrument_file(str(source))


@pytest.mark.parametrize('item', ['diffractogram_id', 'id', 'coeff_su'])
@pytest.mark.parametrize('separate_loop', [False, True])
def test_pdcif_calibration_items_belong_to_the_coefficient_rows(tmp_path, item, separate_loop):
    key = f'_pd_calib_d_to_tof.{item}'
    source = tmp_path / 'calibration.cif'
    source.write_text(
        native.cif_text(native.TOF_SETUP, {})
        + '_pd_diffractogram.id bank\n'
        + 'loop_\n_pd_calib_d_to_tof.power\n_pd_calib_d_to_tof.coeff\n0 0\n1 3000\n'
        + ('loop_\n' if separate_loop else '')
        + f'{key} bank\n',
        encoding='utf-8',
    )
    bank = edi.ExperimentFactory.from_cif_str(
        native.cif_text(native.TOF_LAW | native.sample_terms(True), {})
    )
    before = bank.instrument.calib_d_to_tof_linear.value
    with pytest.raises(native.ERRORS, match=re.escape(key)):
        bank.load_instrument_file(str(source))
    assert bank.instrument.calib_d_to_tof_linear.value == before


@pytest.mark.parametrize('family', ['cw', 'cw-fcj', 'tof', 'tof-gaussian'])
def test_fullprof_export_pairs_native_table_and_pcr(tmp_path, family):
    tof = family.startswith('tof')
    if tof:
        fields = native.TOF_TABLE | native.TOF_RATES | native.TOF_WIDTHS
        knots = native.TOF_KNOTS
    else:
        fields = (
            native.CW_TERMS
            | native.CW_TABLE
            | {
                '_scattering_source.xray_form_factor': 'it1992',
                '_scattering_source.xray_dispersion': 'sasaki1989',
                native.RATIO: 0,
                '_instrument.setup_polarization_coefficient': 0,
            }
        )
        if family == 'cw-fcj':
            fields |= {
                '_peak_profile.function': 'cwl_tch_pseudo_voigt_fcj',
                '_instrument_profile.asym_fcj_sl': 0.02,
                '_instrument_profile.asym_fcj_dl': 0.03,
            }
        knots = native.CW_KNOTS | {'centre_shift': (0, 0)}
    fields |= native.sample_terms(tof)
    if family == 'tof-gaussian':
        fields['_peak_profile.function'] = 'tof_jorgensen'
        fields = {
            tag: value
            for tag, value in fields.items()
            if not tag.startswith('_instrument_profile.broad_lorentz_')
        }
    project = native.make_project(native.cif_text(fields, knots), tof=tof)
    native_path = tmp_path / 'native'
    project.save_as(str(native_path))

    extension = find_spec('edi._edi')
    assert extension is not None and extension.origin is not None
    cli_dir = Path(extension.origin).resolve().parents[2] / 'cli'
    cli = cli_dir / 'easydiffraction'
    if not cli.is_file():
        cli = cli.with_suffix('.exe')
    output = tmp_path / 'fullprof'
    subprocess.run(
        [cli, 'export-fullprof', native_path, output, '--fixed'],
        check=True,
        capture_output=True,
        text=True,
        timeout=20,
    )
    (irf,) = output.glob('*.irf')
    pcr = output / 'project.pcr'
    assert irf.name in pcr.read_text(encoding='utf-8').splitlines()
    emitted = knots | {'broad_lorentz_fwhm': (0, 0)} if family == 'tof-gaussian' else knots
    _assert_resolution_rows(irf, emitted, tof=tof)

    readback = edi.Project.load(str(pcr))
    assert len(readback.experiments) == 1
    _assert_same_profile(project, readback, tof=tof)
    saved = tmp_path / 'saved'
    readback.save_as(str(saved))
    readback = edi.Project.load(str(saved))
    _assert_same_profile(project, readback, tof=tof)
    if family == 'cw-fcj':
        peak = readback.experiment.instrument_profile
        assert peak.asym_fcj_sl.value == pytest.approx(0.02)
        assert peak.asym_fcj_dl.value == pytest.approx(0.03)


def _assert_resolution_rows(irf, knots, *, tof):
    records = irf.read_text(encoding='utf-8').splitlines()
    if tof:
        heading = next(
            i for i, line in enumerate(records) if line.startswith('LIST_SIG_GAM_ALF_BET_SHIFT')
        )
        assert records[heading].split()[-1] == '2'
        written = records[heading + 1 : heading + 3]
        expected = list(zip(*knots.values(), strict=True))
    else:
        count, *written = [line for line in records if not line.startswith('!')]
        assert count == '2'
        expected = list(
            zip(
                knots['two_theta'],
                knots['broad_gauss_fwhm'],
                knots['broad_lorentz_fwhm'],
                strict=True,
            )
        )
    assert len(written) == len(expected)
    for record, row in zip(written, expected, strict=True):
        assert tuple(map(float, record.split())) == pytest.approx(row)


def _assert_same_profile(project, readback, *, tof):
    project.calculate()
    readback.calculate()
    original = project.experiment.data
    restored = readback.experiment.data
    axis = 'time_of_flight' if tof else 'two_theta'
    expected = np.asarray(original.intensity_calc)
    calculated = np.interp(
        getattr(original, axis), getattr(restored, axis), restored.intensity_calc
    )
    assert np.linalg.norm(calculated - expected) < 0.01 * np.linalg.norm(expected)
