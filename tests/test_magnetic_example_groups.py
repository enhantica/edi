# SPDX-License-Identifier: BSD-3-Clause
"""The bundled magnetic examples name their space group (ADR-0078)."""

from __future__ import annotations

import re
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[1]


def _compared(text: str) -> bool:
    """Whether a file is magnetic and its group is the table's own, at the table's origin."""
    origin = re.search(r'^\d+ \S+;(\S+) BNS$', text, flags=re.MULTILINE)
    magnetic = '_space_group_symop_magn_operation.xyz' in text
    return magnetic and (origin is None or origin.group(1) == '0,0,0')


EXAMPLES = sorted(
    path
    for path in (ROOT / 'tests/fixtures/projects').glob('*/project/structures/*.edi')
    if _compared(path.read_text(encoding='utf-8'))
)


@pytest.mark.parametrize('path', EXAMPLES, ids=lambda path: path.parents[2].name)
def test_a_magnetic_example_names_the_group_edi_gives_it(path: Path) -> None:
    # crysta reads the group from the file and does not look for it in the table, so an example
    # without one would have other sites there than in edi.
    # A parent structure held inside the file names its own group.
    text = re.sub(r'^;.*?^;', '', path.read_text(encoding='utf-8'), flags=re.MULTILINE | re.DOTALL)
    named = re.search(r'^_space_group\.name_h_m\s+"?([^"\n]+)"?', text, flags=re.MULTILINE)
    group = edi.Project.load(str(path.parents[1])).structures[path.stem].space_group
    assert group.name_h_m == (named.group(1).strip() if named else 'P 1')
