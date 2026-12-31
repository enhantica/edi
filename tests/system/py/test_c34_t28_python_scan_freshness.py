"""I23: the declared three-frame scan retains pre-move freshness."""

import json
from pathlib import Path

import edi

from tests.fixtures.c34_t28_baseline import generate_freshness as reference

ROOT = Path(__file__).resolve().parents[3]


def test_scan_keeps_the_pre_move_freshness_regression_pin(tmp_path):
    baseline = json.loads((reference.HERE / 'freshness.json').read_text())
    frozen = baseline['routes']['sequential']
    assert frozen['after']['held_window_current'] is False, (
        'The frozen sequential route records an out-of-date held window after fitting'
    )
    # ADR-0116 §12 (f73b79e76b): frame results leave the template untouched.
    expected = {**frozen, 'after': {**frozen['after'], 'held_window_current': True}}

    directory = tmp_path / 'scan'
    project, window = reference.prepared(edi, directory, 'sequential', ROOT)
    before = reference.state(project, window, directory / 'before')
    reference.mutate(project, 'sequential')
    after = reference.state(project, window, directory / 'after')
    observed = {'before': before, 'after': after, 'refused': None}
    assert observed == expected, (
        f'I23 sequential freshness expected {expected!r}, observed {observed!r}'
    )

    held_bonds = tuple(window.geom_bond.distance)
    fresh_bonds = tuple(project.structure.geometry().geom_bond.distance)
    assert held_bonds and held_bonds == fresh_bonds, (
        'Sequential fit preserves the held geom_bond.distance values exactly'
    )

    project.structure.cell.length_a.value += 1.0
    assert not window.is_current(), (
        'Sequential held_window_current must be false after editing the template cell.length_a'
    )
