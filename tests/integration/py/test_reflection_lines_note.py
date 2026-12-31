"""Python names the lines of a plain reflection file that hold no reflection, as the app does."""

from __future__ import annotations

import warnings

import edi
import pytest


def load(path):
    return edi.ExperimentFactory.from_data_path(
        name='sc', data_path=str(path), sample_form='single crystal'
    )


def test_the_skipped_lines_are_named(tmp_path):
    path = tmp_path / 'header.hkl'
    path.write_text('h k l F2 su\n' + '1 0 0 523.1 4.2\n' * 2 + '0 2 0 ***** 4.2\n' * 6)
    with pytest.warns(UserWarning, match=r'7 lines skipped .*\(lines 1, 4, 5, 6, 7, \.\.\.\)'):
        experiment = load(path)
    assert list(experiment.refln.intensity_meas) == [523.1, 523.1]


def test_a_file_of_reflections_alone_says_nothing(tmp_path):
    path = tmp_path / 'plain.hkl'
    path.write_text('1 0 0 523.1 4.2\n0 1 0 88.1 1.1\n')
    with warnings.catch_warnings():
        warnings.simplefilter('error')
        load(path)
