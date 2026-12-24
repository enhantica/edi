# SPDX-License-Identifier: BSD-3-Clause
"""A project saved over an earlier one keeps the permissions of the folder it replaces."""

import os
import stat
import sys
from pathlib import Path

import edi
import pytest

PROJECT = Path(__file__).resolve().parents[3] / 'docs/user/cli/pd-neut-cwl_lbco-hrpt/project'


@pytest.mark.skipif(sys.platform == 'win32', reason='folders have no mode there')
@pytest.mark.parametrize('kept', [0o700, 0o750])
def test_a_replaced_project_keeps_its_permissions(tmp_path, kept):
    earlier = tmp_path / 'earlier'
    before = os.umask(0o022)
    try:
        edi.Project.load(PROJECT).save_as(earlier)
        earlier.chmod(kept)
        project = edi.Project.load(PROJECT)
        project.metadata.title = 'second'
        project.save_as(earlier, overwrite=True)
    finally:
        os.umask(before)
    assert stat.S_IMODE(earlier.stat().st_mode) == kept, (
        'A replaced project must stay as private as its folder was.'
    )
    assert edi.Project.load(earlier).metadata.title == 'second', (
        'The folder must hold the project saved last.'
    )
