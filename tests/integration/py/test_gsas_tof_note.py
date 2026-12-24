# SPDX-License-Identifier: BSD-3-Clause
"""Opening a time-of-flight GSAS-II project says that the peaks differ from GSAS-II's."""

import gzip
from pathlib import Path

import edi
import numpy as np
import pytest

CASE = 'tof-isotropic-isotropic-1'


def folder():
    for parent in (Path.cwd(), *Path(__file__).resolve().parents):
        path = parent / 'tests/fixtures/sample_broadening/gsas'
        if (path / f'{CASE}.gpx.gz').is_file():
            return path
    raise FileNotFoundError(CASE)


def load(tmp_path, case, capfd):
    path = tmp_path / f'{case}.gpx'
    path.write_bytes(gzip.decompress((folder() / f'{case}.gpx.gz').read_bytes()))
    capfd.readouterr()
    project = edi.Project.load(str(path))
    return project, capfd.readouterr().err.splitlines()  # the import's notes, a line each


def test_a_time_of_flight_project_names_the_other_peak_shape(tmp_path, capfd):
    _, notes = load(tmp_path, CASE, capfd)
    assert len(notes) == 1
    assert 'time-of-flight peaks' in notes[0]
    assert '2 d/alpha microseconds earlier' in notes[0]

    _, notes = load(tmp_path, 'cw-isotropic-isotropic-1', capfd)
    assert not any('time-of-flight' in note for note in notes)


def test_the_peaks_lie_earlier_by_less_than_the_note_says(tmp_path, capfd):
    # The stored calculation of the unmodified GSAS-II, and its alpha 0.09 and difC 16000.
    project, _ = load(tmp_path, CASE, capfd)
    project.calculate()
    x, stock = np.loadtxt(folder() / f'stock-tof/{CASE}.tsv.gz', unpack=True)
    data = project.experiments[0].data
    np.testing.assert_allclose(np.asarray(data.time_of_flight), x)
    ours = np.asarray(data.intensity_calc)
    assert ours.sum() == pytest.approx(stock.sum(), rel=0.01)
    # One strong reflection: its centroid above half height.
    near = np.abs(x - 37753) < 300
    middle = []
    for y in (ours, stock):
        above = np.clip(y - 0.5 * y[near].max(), 0, None) * near
        middle.append(np.average(x, weights=above))
    assert 0 < middle[1] - middle[0] < 2 * (37753 / 16000) / 0.09
    assert 0.5 < ours[near].max() / stock[near].max() < 1
