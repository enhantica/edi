"""Materialize the registered fit with an explicit general-site powder reference."""

from functools import cache
from pathlib import Path
from tempfile import TemporaryDirectory

import edi
import numpy as np

from tests.fixtures.project_exports.powder import (
    experiment_text,
    phase_text,
    snapshot,
    write_project,
)

START = 0.004
TARGET = 0.0013
PROJECT_NAME = 'mirror-orbit-fit'


def materialize(directory):
    grid, measured = explicit_general_pattern()
    return write_project(
        directory,
        structure=structure_at(START),
        experiment=bank_with_observations(grid, measured),
    )


def project_files(case_id):
    if case_id != PROJECT_NAME:
        return {}
    with TemporaryDirectory() as scratch:
        files = snapshot(materialize(Path(scratch) / case_id))
        return {relative.as_posix(): data for relative, data in files.items()}


def structure_at(y):
    header, _ = phase_text(group='P 1 m 1').split('\nNa1 ', 1)
    return (
        header + f'\nA Si 0.279 {y} 0.315 c 1 0.013 Uiso\n' + 'B Co 0.411 0 0.283 a 1 0.009 Uiso\n'
    )


@cache
def explicit_general_pattern():
    with TemporaryDirectory() as scratch:
        reference = write_project(
            Path(scratch) / 'reference',
            structure=structure_at(TARGET),
            experiment=experiment_text('neutron', links='salt 1', background='1 0 0'),
        )
        model = edi.Project.load(reference)
        model.analysis.calculate()
        data = model.experiments[0].data
        grid = np.asarray(data.axis()).copy()
        calculated = np.asarray(data.intensity_calc).copy()
    assert np.max(calculated) > 0, 'The explicit general-site reference contributes measured peaks'
    return grid, calculated


def bank_with_observations(grid, measured):
    text = experiment_text('neutron', links='salt 1', background='1 0 0')
    prefix = text.split('loop_\n_data.two_theta', 1)[0]
    rows = ''.join(f'{x:g} {value:.16g} 1\n' for x, value in zip(grid, measured, strict=True))
    return (
        prefix + 'loop_\n_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n' + rows
    )
