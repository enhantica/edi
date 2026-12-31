"""gate 2: calculator declarations are read from CIF, never engine output pins."""

from __future__ import annotations

from pathlib import Path

import gemmi
import pytest

ROOT = Path(__file__).resolve().parents[3]
PACKAGE = 'edi'
SEEDS = {
    'cosio-d20-s1': 'pd-neut-cwl_cosio-d20_start-1',
    'cosio-d20-s4': 'pd-neut-cwl_cosio-d20_start-4',
    'ncaf-wish-2bank-s3': 'pd-neut-tof_ncaf-wish-2bank_start-3',
    'si-sepd-s2': 'pd-neut-tof_si-sepd_start-2',
    'si-sepd-s5': 'pd-neut-tof_si-sepd_start-5',
}


def project_path(seed):
    if PACKAGE == 'crysta':
        return ROOT / 'tests/fitting' / seed / 'project'
    return ROOT / 'tests/fixtures/projects' / SEEDS[seed] / 'project'


@pytest.mark.parametrize('seed', sorted(SEEDS))
def test_e04_t5_seed_declares_supported_calculator(seed):
    files = sorted((project_path(seed) / 'experiments').glob('*.edi'))
    assert files, ' gate 2 each switched seed contains experiment files'
    for path in files:
        blocks = gemmi.cif.read_file(str(path))
        assert len(blocks) > 0, f'Gate 2: {path.name} has at least one experiment block'
        for block in blocks:
            assert list(block.find_values('_calculator.type')) == ['crysta'], (
                f'Gate 2: {path.name} block {block.name} declares exactly one crysta calculator'
            )
