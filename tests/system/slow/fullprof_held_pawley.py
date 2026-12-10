# SPDX-License-Identifier: BSD-3-Clause
"""A FullProf phase with constant relative intensities (Jbt=3) stays held through a fit.

The case is the high-temperature Ho2BaCuO5 control from FullProf's D1B Sequential-Modes
exercise. Its second phase, the vanadium screens, gives two reflections with fixed intensities
from `hkl2_1.hkl`, and FullProf refines only the phase scale. A fit in edi keeps both rows at
their imported values, because every row of that structure is held (edi ADR-0114, section 5).
"""

import shutil
from pathlib import Path

import edi

_D1B = Path(__file__).resolve().parents[2] / 'fixtures' / 'symmetry_mode_fitting' / 'd1b'


def _rows(project):
    experiment = next(iter(project.experiments))
    return {
        (row.structure_id, row.index_h, row.index_k, row.index_l): row.f_squared
        for row in experiment.extracted_intensities
    }


def test_held_pawley_rows_keep_their_values_through_a_fit(tmp_path):
    inputs = tmp_path / 'Sequential-Modes'
    inputs.mkdir()
    control = inputs / 'HoBaCuO-HT_y0modes.pcr'
    shutil.copyfile(_D1B / 'Sequential-Modes' / control.name, control)
    shutil.copyfile(_D1B / 'Sequential-Modes' / 'hkl2_1.hkl', inputs / 'hkl2_1.hkl')
    shutil.copyfile(_D1B / 'Data-D1B' / 'hog_62.dat', inputs / 'hog_62.dat')
    observed = tmp_path / 'Data-D1B'
    observed.mkdir()
    # The PCR's relative path must reach the same observed bytes the fit policy checks.
    (observed / 'hog_62.dat').symlink_to('../Sequential-Modes/hog_62.dat')
    project = edi.Project.load(str(control))
    before = _rows(project)
    assert len(before) == 2, 'the vanadium phase gives its two reflections'
    project.fit()
    assert _rows(project) == before, 'the held intensities keep their imported values'
