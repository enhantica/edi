# SPDX-License-Identifier: BSD-3-Clause
"""A single crystal whose reflections all have the same F²: one nickel atom at the origin."""

from pathlib import Path

PROJECT_NAME = 'equal-reflections'
SOURCE = Path(__file__).with_name('single_crystal')
# Intensity and uncertainty as the experiment file lists them: 1000, 10, 7 and -0.67 su.
MEASURED = ((1000, 1), (10, 1), (14, 2), (-2, 3))


def project_files(case_id):
    """The project's files by their path."""
    if case_id != PROJECT_NAME:
        return {}
    return {
        path.relative_to(SOURCE).as_posix(): path.read_bytes()
        for path in SOURCE.rglob('*')
        if path.is_file()
    }


def write(folder):
    """Write the project into a new folder inside `folder`."""
    root = folder / PROJECT_NAME
    for name, data in project_files(PROJECT_NAME).items():
        (root / name).parent.mkdir(parents=True, exist_ok=True)
        (root / name).write_bytes(data)
    return root
