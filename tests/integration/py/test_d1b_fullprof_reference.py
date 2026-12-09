"""Preserve the independent FullProf D1B inputs and fitted-value tables."""

import hashlib
import json

import pytest

from tests.fixtures.symmetry_mode_fitting import capture_d1b as ref


@pytest.mark.parametrize('case', ref.CASES, ids=['HT', 'LT'])
def test_frozen_d1b_targets_are_derived_from_the_captured_fullprof_summaries(case):
    manifest = json.loads((ref.ROOT / 'manifest.json').read_text())
    for name, digest in manifest['files'].items():
        assert hashlib.sha256((ref.ROOT / name).read_bytes()).hexdigest() == digest, (
            'The FullProf D1B inputs and outputs retain the captured bytes'
        )

    name = f'Sequential-Modes/{case}.pcr'
    control = (ref.ROOT / name).read_bytes()
    path = next(line for line in control.splitlines() if line.startswith(b'../Data-D1B/'))
    original = control.replace(path, path.replace(b'/', b'\\'), 1)
    assert hashlib.sha256(original).hexdigest() == manifest['original_control_sha256'][name], (
        'Undoing only the observation path correction recovers the FullProf archive control'
    )
    summary = (ref.ROOT / f'FullProf-8.50/{case}.sum').read_text()
    assert 'Version 8.50' in summary, 'The independent fitted values come from FullProf 8.50'
    assert ref.wanted_table(ref.ROOT, case) == (ref.ROOT / f'{case}.tsv').read_text(), (
        'Every native expected value and tolerance is reproducible from the independent artifacts'
    )
