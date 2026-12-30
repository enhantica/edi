# SPDX-License-Identifier: BSD-3-Clause
"""A CIF list of weights gives the uncertainties 1/sqrt(weight) (ADR-0141).

cif_pow.dic on _pd_proc.ls_weight: "Weight applied to each profile point", 1/u^2 for an s.u. u, and
"A weight value of zero is used to indicate a data point not used for refinement". The weights are
chosen so that each uncertainty is worked out by hand.
"""

from __future__ import annotations

import warnings
from pathlib import Path

import edi
import pytest

HEAD = '#\ndata_sample\n_pd_block_id one\nloop_\n _first\n _second\n 1 2\n'
NAMES = ('_pd_proc_2theta_corrected', '_pd_proc_intensity_total', '_pd_proc_ls_weight')
# x, intensity, weight, uncertainty
ROWS = [
    ('20.300', '19.00', '0.25', 2.0),
    ('20.310', '10.50', '0.0625', 4.0),
    ('20.320', '12.00', '1.0e-02', 10.0),
    ('20.330', '18.50', '4', 0.5),
]


def _cif(rows: list[tuple[str, ...]], names: tuple[str, ...] = NAMES) -> str:
    return (
        'loop_\n' + ''.join(f'  {n}\n' for n in names) + ''.join('  '.join(r) + '\n' for r in rows)
    )


def _load(path: Path, beam_mode: str = 'constant wavelength') -> tuple[edi.BraggPdExperiment, str]:
    with warnings.catch_warnings(record=True) as said:
        warnings.simplefilter('always')
        experiment = edi.ExperimentFactory.from_data_path(
            name='lab', data_path=path, beam_mode=beam_mode, radiation_probe='neutron'
        )
    return experiment, ' '.join(str(w.message) for w in said)


def _file(tmp_path: Path, text: str, name: str = 'sample.cif') -> Path:
    path = tmp_path / name
    path.write_text(text)
    return path


@pytest.mark.parametrize('tag', ['_pd_proc_ls_weight', '_pd_proc.ls_weight', '_PD_proc_LS_weight'])
def test_each_uncertainty_is_one_over_the_root_of_its_weight(tmp_path: Path, tag: str) -> None:
    text = HEAD + _cif([r[:3] for r in ROWS], (*NAMES[:2], tag)) + 'data_next\n_pd_block_id two\n'
    experiment, said = _load(_file(tmp_path, text))
    data = experiment.data
    assert list(data.two_theta) == [float(r[0]) for r in ROWS]
    assert list(data.intensity_meas) == [float(r[1]) for r in ROWS]
    assert list(data.intensity_meas_su) == pytest.approx([r[3] for r in ROWS], rel=1e-15)
    assert tag in said
    assert 'weights' in said


def test_the_weight_is_found_by_its_name_and_not_its_place(tmp_path: Path) -> None:
    text = HEAD + _cif([(r[0], r[2], r[1]) for r in ROWS], (NAMES[0], NAMES[2], NAMES[1]))
    data = _load(_file(tmp_path, text))[0].data
    assert list(data.intensity_meas) == [float(r[1]) for r in ROWS]
    assert list(data.intensity_meas_su) == pytest.approx([r[3] for r in ROWS], rel=1e-15)


def test_a_weight_of_zero_leaves_its_point_out(tmp_path: Path) -> None:
    rows = [r[:3] for r in ROWS]
    rows[2] = (*rows[2][:2], '0.0')
    experiment, said = _load(_file(tmp_path, HEAD + _cif(rows)))
    assert list(experiment.data.intensity_meas_su) == [2.0, 4.0, 0.0, 0.5]
    assert experiment.unmeasured_points == 1
    assert '1 of 4 points' in said


@pytest.mark.parametrize('weight', ['-0.5', 'nan', 'inf', 'none'])
def test_a_weight_that_is_none_is_refused_with_its_line_and_column(
    tmp_path: Path, weight: str
) -> None:
    rows = [r[:3] for r in ROWS]
    rows[1] = (*rows[1][:2], weight)
    line = (HEAD + _cif(rows)).splitlines().index('  '.join(rows[1])) + 1
    with pytest.raises(Exception, match=f'line {line}.*_pd_proc_ls_weight'):
        _load(_file(tmp_path, HEAD + _cif(rows)))


def test_only_the_first_of_two_lists_is_read_and_said(tmp_path: Path) -> None:
    calculated = [(r[0], '11.0', '0.1') for r in ROWS] + [('99.0', '11.0', '0.1')]
    text = HEAD + _cif([r[:3] for r in ROWS]) + 'data_calculated\n' + _cif(calculated)
    experiment, said = _load(_file(tmp_path, text))
    assert list(experiment.data.intensity_meas) == [float(r[1]) for r in ROWS]
    assert "first of the file's 2 such lists" in said


def test_a_time_of_flight_pattern_is_read_too(tmp_path: Path) -> None:
    names = ('_pd_meas_time_of_flight', *NAMES[1:])
    data = _load(_file(tmp_path, HEAD + _cif([r[:3] for r in ROWS], names)), 'time-of-flight')[
        0
    ].data
    assert list(data.time_of_flight) == [float(r[0]) for r in ROWS]
    assert list(data.intensity_meas_su) == pytest.approx([r[3] for r in ROWS], rel=1e-15)


def test_a_third_column_of_uncertainties_stays_one(tmp_path: Path) -> None:
    names = (*NAMES[:2], '_pd_proc_intensity_total_su')
    text = 'data_sample\n' + _cif([r[:3] for r in ROWS], names)
    data = _load(_file(tmp_path, text))[0].data
    assert list(data.intensity_meas_su) == [float(r[2]) for r in ROWS]
