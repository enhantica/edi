# SPDX-License-Identifier: BSD-3-Clause
"""An experiment says how many of its points were never measured (edi ADR-0126).

The load of a data file warns with the number, and the experiment holds it afterwards. The counts
are of the rows written below. The uncertainties of a single crystal's reflections are used as the
file gives them, and the load warns when they are all alike or practically zero.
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
    # 11 and 14. The experiment counts the empty bin at 13 too, which the load does not.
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


@pytest.mark.parametrize(
    ('uncertainties', 'message'),
    [
        ([2] * 10, 'crystal.hkl: every reflection has the same uncertainty'),
        (
            [10, 20, 1e-6, 40, 50],
            'crystal.hkl: 1 of 5 reflections has an uncertainty of practically',
        ),
        ([10, 21, 29, 41], None),
    ],
    ids=['alike', 'one practically zero', 'measured'],
)
def test_reflections_keep_odd_uncertainties_with_a_warning(tmp_path, uncertainties, message):
    path = tmp_path / 'crystal.hkl'
    path.write_text(
        ''.join(f'{h} 0 0 {100 * h * h} {su}\n' for h, su in enumerate(uncertainties, start=1)),
        encoding='utf-8',
    )
    with warnings.catch_warnings(record=True) as caught:
        warnings.simplefilter('always')
        crystal = edi.ExperimentFactory.from_data_path(
            name='x',
            data_path=str(path),
            sample_form='single crystal',
            beam_mode='constant wavelength',
        )
    said = [str(w.message) for w in caught if 'uncertaint' in str(w.message)]
    assert len(said) == (0 if message is None else 1)
    assert message is None or message in said[0]
    assert list(crystal.refln.intensity_meas_su) == uncertainties
