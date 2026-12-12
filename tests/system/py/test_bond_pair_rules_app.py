"""Per-pair bond settings through the Structure controls, with Undo and Info > Bonds."""

import os
from pathlib import Path

import pytest

from tests.fixtures.fast_chart_redraws.rendering import capture

ROOT = Path(__file__).resolve().parents[3]
CASES = [
    'test_margin_is_named_bond_length_margin',
    'test_project_without_rows_opens_on_the_automatic_rule',
    'test_wider_row_lists_equatorial_bonds_and_undoes',
    'test_raised_minimum_drops_apical_bonds_and_undoes',
    'test_switching_a_pair_off_and_undo',
    'test_reset_to_automatic_and_its_undo',
    'test_edited_row_saves_and_reopens',
]


@pytest.mark.parametrize('case', CASES)
def test_bond_pair_rules_in_the_app(case):
    binary = Path(os.environ.get('EDI_APP_TEST_RUNNER', ROOT / 'build/app/app/edi_app_tests'))
    assert binary.is_file(), 'Bond settings acceptance requires the actual Qt host'
    status, output = capture(
        [
            binary,
            '-input',
            ROOT / 'tests/unit/app/tst_bond_pair_rules.qml',
            'BondPairRules::' + case,
        ],
        env={**os.environ, 'OMP_NUM_THREADS': '1', 'OPENBLAS_NUM_THREADS': '1'},
    )
    assert 'Could not find the following test functions' not in output, (
        'The requested bond settings function resolves before behaviour is judged'
    )
    assert status == 0, 'The bond settings controls meet the bond rule contract: ' + output
    assert f'PASS   : edi_app::BondPairRules::{case}()' in output.splitlines(), (
        'The requested bond settings function reaches its assertions'
    )
    assert 'SKIP' not in output, 'Each bond settings contract executes'
