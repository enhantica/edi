# SPDX-License-Identifier: BSD-3-Clause
"""The narrow powder window with a negative scale for the earlier fit's note."""

from pathlib import Path

PROJECT_NAME = 'negative-scale-uncertainty'


def project_files(name):
    if name != PROJECT_NAME:
        return {}
    source = Path(__file__).with_name('uncertainty')
    files = {
        path.relative_to(source).as_posix(): path.read_bytes() for path in source.rglob('*.edi')
    }
    bank = 'experiments/bank.edi'
    files[bank] = files[bank].replace(b'phase 0\n', b'phase -2\n')
    return files
