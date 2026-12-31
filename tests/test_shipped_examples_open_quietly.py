# SPDX-License-Identifier: BSD-3-Clause
"""No example we ship holds something a save would drop."""

from __future__ import annotations

from pathlib import Path
from typing import TYPE_CHECKING

import edi

if TYPE_CHECKING:
    import pytest

ROOT = Path(__file__).parents[1]


def test_no_shipped_example_warns_about_what_a_save_does_not_keep(
    capfd: pytest.CaptureFixture[str],
) -> None:
    said = {}
    projects = sorted((ROOT / 'docs/user/cli').glob('*/project'))
    assert projects
    for project in projects:
        edi.Project.load(str(project))
        lines = [x for x in capfd.readouterr().err.splitlines() if 'does not keep' in x]
        if lines:
            said[project.parent.name] = lines
    assert said == {}
