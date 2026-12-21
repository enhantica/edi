"""Linear polynomial witnesses with an analytic null direction."""

from pathlib import Path
from tempfile import TemporaryDirectory

import numpy as np

from tests.fixtures.c13_t6_background.project import materialize as background_project


def materialize(root, case):
    if case not in {'determined', 'zero', 'exact', 'near'}:
        raise ValueError('Unknown analytic rank fixture: ' + case)
    # For columns (1, 1 + epsilon*t), sum(t)=0 and sum(t*t)=60.
    # At epsilon=0 the null vector is (1,-1)/sqrt(2). At 1e-9,
    # kappa(J) is approximately 2*sqrt(9/60)/epsilon = 7.746e8.
    # The implementation ADR owns the numerical cutoff and participation threshold.
    t = np.arange(-4, 5, dtype=float)
    if case == 'determined':
        u = t / 8
    elif case == 'zero':
        u = np.zeros_like(t)
    else:
        u = 1 + (1e-9 if case == 'near' else 0) * t
    noise = np.array([1, -2, 1, 0, 0, 0, 1, -2, 1], dtype=float)
    row = {
        'project': 'pd-neut-cwl-linear',
        'type': 'polynomial',
        'origin': 40.0,
        'coefficients': [4.0, 1.0],
    }
    return Path(
        background_project(
            root,
            row,
            40 * (1 + u),
            5 + 2 * u + noise,
            free=[1] if case == 'zero' else [0, 1],
        )
    )


def project_files(case):
    if case not in {'determined', 'zero', 'exact', 'near'}:
        return {}
    with TemporaryDirectory() as scratch:
        source = materialize(Path(scratch) / case, case)
        return {
            path.relative_to(source).as_posix(): path.read_bytes()
            for path in source.rglob('*')
            if path.is_file()
        }
