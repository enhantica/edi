# SPDX-License-Identifier: BSD-3-Clause
"""No example we ship holds something a save would drop."""

from __future__ import annotations

from pathlib import Path

import edi
import pytest

pytestmark = pytest.mark.live_examples(
    'Opening diagnostics are checked on every project in the published CLI catalogue.'
)

ROOT = Path(__file__).parents[1]


def test_no_shipped_example_warns_about_what_a_save_does_not_keep(
    capfd: pytest.CaptureFixture[str],
) -> None:
    said = {}
    projects = sorted((ROOT / 'docs/user/cli').glob('*/project'))
    assert projects, 'The release opening check reaches the published project catalogue'
    for project in projects:
        edi.Project.load(str(project))
        lines = [x for x in capfd.readouterr().err.splitlines() if 'does not keep' in x]
        if lines:
            said[project.parent.name] = lines
    assert not said, f'No published project warns about data a save would drop: {said}'
