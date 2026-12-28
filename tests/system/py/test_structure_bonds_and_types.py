"""Exercise bond cutoffs and probe-dependent atom types through actual Structure controls."""

import os
from pathlib import Path

import pytest

from tests.fixtures.fast_chart_redraws.rendering import capture

ROOT = Path(__file__).resolve().parents[3]
ISOTOPE_CASES = (
    'test_default_neutron_offers_both_spellings_with_one_3d_colour_and_bonds',
    'test_xray_text_apply_agrees_with_the_table_and_scene',
)
CASES = [
    'test_bond_cutoffs_change_displayed_cubic_distances_and_persist',
    *ISOTOPE_CASES,
    *[
        f'test_active_probe_types_and_element_colour_regression_pin:{probe}'
        for probe in ('neutron', 'neutron-sears', 'xray')
    ],
]


def _observe(cases):
    binary = Path(os.environ.get('EDI_APP_TEST_RUNNER', ROOT / 'build/app/app/edi_app_tests'))
    assert binary.is_file(), 'Structure bond and atom-type acceptance requires the actual Qt host'
    return capture(
        [
            binary,
            '-input',
            ROOT / 'tests/unit/app/tst_structure_bonds_and_types.qml',
            *('StructureBondsAndTypes::' + case for case in cases),
        ],
        env={**os.environ, 'OMP_NUM_THREADS': '1', 'OPENBLAS_NUM_THREADS': '1'},
    )


@pytest.fixture(scope='module')
def isotope_actors():
    """Share one headless display, app startup, and renderer for the two isotope cases."""
    return _observe(ISOTOPE_CASES)


@pytest.fixture
def shared_isotope_run(case, request):
    if case in ISOTOPE_CASES:
        return request.getfixturevalue('isotope_actors')
    return None


@pytest.mark.parametrize('case', CASES)
def test_real_structure_bonds_and_probe_types(case, shared_isotope_run):
    status, output = shared_isotope_run if shared_isotope_run is not None else _observe([case])
    assert 'Could not find the following test functions' not in output, (
        'The requested native Structure function resolves before product behavior is judged'
    )
    function, _, tag = case.partition(':')
    expected = f'{function}({tag})' if tag else f'{function}()'
    lines = output.splitlines()
    suite = 'edi_app::StructureBondsAndTypes::'
    passed = f'PASS   : {suite}{expected}'
    if shared_isotope_run is not None and status == 1:
        # A sibling assertion can fail in the shared Qt process after either row has executed.
        failures = [line for line in lines if line.startswith('FAIL!')]
        (sibling,) = (name for name in ISOTOPE_CASES if name != case)
        completed = (
            len(failures) == 1
            and failures[0].startswith(f'FAIL!  : {suite}{sibling}()')
            and f'PASS   : {suite}cleanupTestCase()' in lines
            and any(line.startswith('Totals:') and '1 failed, 0 skipped' in line for line in lines)
        )
    else:
        completed = status == 0 and '0 failed' in output
    assert completed and passed in lines, (
        'The requested Structure geometry or atom-type function passes its actual assertions: '
        + output
    )
    assert 'SKIP' not in output, (
        'Each independent Structure geometry and profile contract executes'
    )
