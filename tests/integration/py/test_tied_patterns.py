# SPDX-License-Identifier: BSD-3-Clause
"""Patterns with tied scales or backgrounds: a joint fit gives the least-squares answer.

The model is linear in these parameters, so numpy's solution of the same
equations is the reference. Only the shape of one calculated peak is taken from the program.
"""

import edi
import numpy as np
import pytest

from tests.fixtures.tied_patterns import ANGLES, FIRST, SECOND, TIES, project_files


def load(folder, name):
    for relative, data in project_files(name).items():
        path = folder / name / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
    return edi.Project.load(str(folder / name))


@pytest.fixture(scope='module')
def columns(tmp_path_factory):
    """One peak at scale 1, and the two background points' shares of each angle."""
    project = load(tmp_path_factory.mktemp('columns'), 'unit')
    project.analysis.calculate()
    peak = np.asarray(project.experiments['a'].data.intensity_calc, dtype=float)
    return np.column_stack([peak, (30 - ANGLES) / 2, (ANGLES - 28) / 2])


@pytest.mark.parametrize('case', TIES)
def test_joint_fit_of_tied_patterns_is_the_least_squares_solution(tmp_path, columns, case):
    tied = TIES[case][1]
    project = load(tmp_path, case)
    project.analysis.fit()
    fitted = [
        [e.linked_structures[0].scale.value, *(point.intensity.value for point in e.background)]
        for e in (project.experiments['a'], project.experiments['b'])
    ]
    own = [k for k in range(3) if k not in tied]
    zero = np.zeros((len(ANGLES), len(own)))
    design = np.block([
        [columns[:, tied], columns[:, own], zero],
        [columns[:, tied], zero, columns[:, own]],
    ])
    solved = np.linalg.lstsq(design, np.r_[FIRST, SECOND], rcond=None)[0]
    n, m = len(tied), len(own)
    for values, own_values in zip(fitted, (solved[n : n + m], solved[n + m :]), strict=True):
        assert np.take(values, tied) == pytest.approx(solved[:n], rel=1e-4)
        assert np.take(values, own) == pytest.approx(own_values, rel=1e-4)
