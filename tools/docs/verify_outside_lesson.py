#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Run the outside-assistant lesson's published check on a saved project."""

from __future__ import annotations

import argparse
import os
import subprocess
import sys
import tempfile
from pathlib import Path

from lesson_pages import load


def verify_outside_project(project: Path) -> None:
    """Check the exact folder replay opened using the lesson's Python result step."""
    project = project.resolve()
    if not (project / 'project.edi').is_file():
        raise ValueError(f'{project} does not contain project.edi')
    _, records = load()
    step = next(step for step in records['7.3']['steps'] if step['id'] == 'step-07')
    with tempfile.TemporaryDirectory(prefix='edi-verify-lbco-') as work:
        subprocess.run(
            [sys.executable, '-c', 'import easydiffraction as edi\n' + step['python']],
            cwd=work,
            env={**os.environ, 'EDI_LESSON_PROJECT': str(project)},
            check=True,
        )


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('project', type=Path)
    verify_outside_project(parser.parse_args().project)
