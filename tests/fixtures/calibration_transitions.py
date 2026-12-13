# SPDX-License-Identifier: BSD-3-Clause
"""Shared helpers for instrument exchange and initial setup."""

import subprocess
from importlib.util import find_spec
from pathlib import Path

import gemmi
import pytest

from tests.fixtures import instrument_cif_source as native
from tests.fixtures import instrument_source_banks as banks

THERMAL = '_instrument.calib_d_to_tof_thermal_offset'
CW_REPLACEMENT = {native.WAVELENGTH: 1.017, native.WIDTH: 0.046}
CW_OBSERVATIONS = {
    'two_theta': [58.0, 61.0, 63.0],
    'intensity_meas': [70.0, 72.0, 69.0],
    'intensity_meas_su': [1.0, 3.0, 2.0],
}


def write_cw_irf(path, *, replacement=False):
    source = next(case for case in banks.CASES if case.name == 'irf-cw-preserves-receiver-shifts')
    text = source.text
    if replacement:
        text = text.replace('WAVE 1.01 ', f'WAVE {CW_REPLACEMENT[native.WAVELENGTH]} ')
        text = text.replace('0.001 0.028 ', f'0.001 {CW_REPLACEMENT[native.WIDTH]} ')
    path.write_text(text, encoding='utf-8')
    return path


def assert_cw_observations(bank):
    for column, expected in CW_OBSERVATIONS.items():
        assert list(getattr(bank.data, column)) == expected, (
            f'Instrument replacement must preserve measured {column}'
        )


def assert_replacement_instrument(bank, source):
    assert bank.instrument_file == source.name, 'The replacement must record the new source file'
    assert not bank.instrument.setup_wavelength.free, 'The new instrument values must arrive fixed'
    assert bank.instrument.setup_wavelength.value == pytest.approx(
        CW_REPLACEMENT[native.WAVELENGTH]
    ), 'The instrument wavelength must come from the incoming IRF'
    assert bank.instrument_profile.broad_gauss_w.value == pytest.approx(
        CW_REPLACEMENT[native.WIDTH]
    ), 'The Gaussian width must come from the incoming IRF'


def native_block(folder, name):
    return gemmi.cif.read_file(str(folder / 'experiments' / f'{name}.edi')).sole_block()


def cli(*args):
    extension = find_spec('edi._edi')
    assert extension is not None and extension.origin, (
        'The workflow requires the native extension.'
    )
    binary = Path(extension.origin).resolve().parents[2] / 'cli' / 'easydiffraction'
    if not binary.is_file():
        binary = binary.with_suffix('.exe')
    return subprocess.run([binary, *args], capture_output=True, text=True, timeout=15, check=False)


def assert_values(block, fields):
    defaults = {
        native.KIND: 'law',
        native.LAW: 'polynomial',
        '_instrument_profile.broad_gauss_law': 'tan_theta',
        '_instrument_profile.broad_lorentz_law': 'tan_theta',
    }
    for tag, value in fields.items():
        actual = banks.token(block, tag)
        wanted = banks.numeric(value)
        if wanted is not None:
            assert banks.numeric(actual or 0) == pytest.approx(wanted, abs=1e-8, rel=5e-6), (
                f'{tag} must retain its authored calibration value, got {actual!r}.'
            )
        else:
            assert (actual or defaults.get(tag)) == str(value).strip("'"), (
                f'{tag} must retain its authored calibration law, got {actual!r}.'
            )


def save_linked_standard(folder):
    standard = native.make_project(
        native.cif_text(native.CW_LAW, {}), tof=False, grid=native.default_grid(tof=False)
    )
    peak = standard.experiment.instrument_profile
    standard._aliases.create(id='calib_v', param=peak.broad_gauss_v)
    standard._aliases.create(id='calib_w', param=peak.broad_gauss_w)
    standard._constraints.create(expression='calib_w = calib_v + 0.006')
    standard.save_as(folder)
