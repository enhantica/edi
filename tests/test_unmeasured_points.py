# SPDX-License-Identifier: BSD-3-Clause
"""An experiment says how many of its points were never measured (edi ADR-0126).

The load of a data file warns with the number, and the experiment holds it afterwards. The counts
are of the rows written below.
"""

import warnings

import edi
import pytest

ROWS = '10 400 20\n11 900 0\n12 900 30\n13 0 0\n14 2500 1e-4\n15 1600 40\n16 400 21\n'


def loaded(folder, rows):
    path = folder / 'pattern.xye'
    path.write_text(rows, encoding='utf-8')
    return edi.ExperimentFactory.from_data_path(
        name='x', data_path=str(path), beam_mode='constant wavelength'
    )


def test_the_load_warns_and_the_experiment_keeps_the_number(tmp_path):
    with pytest.warns(UserWarning, match='pattern.xye: 2 of 7 points have an uncertainty of zero'):
        experiment = loaded(tmp_path, ROWS)
    # 11 and 14; the bin at 13 is empty, which the load does not count but the experiment does.
    assert experiment.unmeasured_points == 3
    assert experiment.unmeasured_regions == ((11, 11), (13, 14))
    # The user's own region over one of them changes nothing about what was measured.
    experiment.excluded_regions.create(id='cut', start=10.5, end=11.5)
    assert experiment.unmeasured_points == 3


def test_a_file_measured_everywhere_has_none(tmp_path):
    with warnings.catch_warnings():
        warnings.simplefilter('error')
        experiment = loaded(tmp_path, '10 400 20\n11 900 30\n12 400 21\n')
    assert experiment.unmeasured_points == 0
