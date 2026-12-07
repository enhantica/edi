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
        '_peak.gauss_law': 'tan',
        '_peak.lorentz_law': 'tan',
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
    peak = standard.experiment.peak
    standard._aliases.create(id='calib_v', param=peak.broad_gauss_v)
    standard._aliases.create(id='calib_w', param=peak.broad_gauss_w)
    standard._constraints.create(expression='calib_w = calib_v + 0.006')
    standard.save_as(folder)
