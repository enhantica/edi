# SPDX-License-Identifier: BSD-3-Clause
"""Every example we ship opens without a word, in edi and in crysta alone."""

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


# One calculation fills these together. crysta does not open a file with only some of them, nor one
# with a list of calculated reflections and none of them.
CALCULATED = {
    f'_data.{name}' for name in ('d_spacing', 'intensity_calc', 'intensity_bkg', 'calc_status')
}


def _blocks(text: str) -> list[list[set[str]]]:
    """The column names of every loop, for every experiment in a file."""
    blocks: list[list[set[str]]] = []
    heading = False
    for line in map(str.strip, text.splitlines()):
        if line.startswith('data_'):
            blocks.append([])
        elif line == 'loop_':
            blocks[-1].append(set())
        elif heading and line.startswith('_'):
            blocks[-1][-1].add(line)
        heading = line == 'loop_' or (heading and line.startswith('_'))
    return blocks


def test_no_shipped_pattern_holds_only_a_part_of_its_calculation() -> None:
    patterns = 0
    partial = {}
    for file in sorted((ROOT / 'docs/user/cli').glob('*/project/experiments/*.edi')):
        for loops in _blocks(file.read_text(encoding='utf-8')):
            data = [names for names in loops if '_data.intensity_meas' in names]
            patterns += len(data)
            reflections = any('_refln.id' in names for names in loops)
            for names in data:
                held = sorted(names & CALCULATED)
                if 0 < len(held) < len(CALCULATED) or (reflections and not held):
                    partial[f'{file.parents[2].name}/{file.name}'] = (held, reflections)
    assert patterns, 'The check reads the patterns of the published project catalogue'
    assert not partial, (
        'A published pattern has all four calculated columns, or none of them and no calculated '
        f'reflections: (columns held, has reflections) {partial}'
    )
