# SPDX-License-Identifier: BSD-3-Clause
"""calc given a project's project.edi just after a folder save stopped part way.

The save had moved the old folder aside and not yet put the new one in place, so project.edi is
missing until the folder is recovered. calc names the same folder the loader does, recovers it
first and calculates the project as it was, with or without --output.
"""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
EXAMPLE = ROOT / 'docs/user/cli/pd-neut-cwl_lbco_simulation/project'


def stopped_save(parent: Path) -> Path:
    """A copy of the example, as a folder save leaves it when stopped between its two moves."""
    folder = parent / 'lbco'
    holder = parent / '.lbco.crysta-save-0001'
    holder.mkdir()
    shutil.copytree(EXAMPLE, holder / 'previous')
    # The journal crysta's folder swap writes before it moves anything (ADR-0137).
    (holder / 'journal').write_bytes(b'crysta-folder-swap\nswapping\nlbco\n')
    assert not folder.exists()
    return folder


def calc(*args: str) -> subprocess.CompletedProcess:
    return subprocess.run(
        [sys.executable, '-m', 'edi', 'calc', *args],
        capture_output=True,
        text=True,
        env=os.environ.copy(),
        check=False,
    )


@pytest.mark.parametrize('to_output', [False, True], ids=['in-place', 'output'])
def test_calc_recovers_the_folder_named_by_a_missing_project_edi(tmp_path, to_output):
    folder = stopped_save(tmp_path)
    args = [str(folder / 'project.edi')]
    if to_output:
        args += ['--output', str(tmp_path / 'calculated')]
    done = calc(*args)
    assert done.returncode == 0, done.stderr
    assert (folder / 'project.edi').is_file(), 'the earlier project is back in place'
    assert not list(tmp_path.glob('.lbco.crysta-save-*')), 'the stopped save is settled'
    if to_output:
        assert (tmp_path / 'calculated' / 'project.edi').is_file()
