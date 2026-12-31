# SPDX-License-Identifier: BSD-3-Clause
"""One bank that holds only a constant background, for the tests of the command line's `fit`."""

import runpy
from pathlib import Path
from tempfile import TemporaryDirectory

PROJECT_NAME = 'one'
TWO_BANKS = Path(__file__).with_name('joint_fit_record_repro.py')


def project_files(case_id):
    """The starting files by their path; the mean of the four observations is 10."""
    if case_id != PROJECT_NAME:
        return {}
    with TemporaryDirectory() as scratch:
        root = Path(scratch)
        runpy.run_path(str(TWO_BANKS))['_write_project'](root, {'east': (8, 8, 12, 12)})
        (root / 'analysis/analysis.edi').write_text(
            '_edi.schema_version 3\n_fitting_mode.type single\n'
        )
        return {
            path.relative_to(root).as_posix(): path.read_bytes()
            for path in root.rglob('*')
            if path.is_file()
        }


def write(folder):
    """Write the project into a new folder `one` inside `folder`."""
    root = folder / PROJECT_NAME
    for name, data in project_files(PROJECT_NAME).items():
        (root / name).parent.mkdir(parents=True, exist_ok=True)
        (root / name).write_bytes(data)
    return root
