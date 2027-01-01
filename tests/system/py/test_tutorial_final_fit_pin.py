"""Gate 3: each executed staged notebook ends at its labelled regression pin."""

import json
from pathlib import Path

import pytest

from tests.fixtures.tutorial_cases.contract import interfaces_for
from tests.fixtures.tutorial_cases.notebook_fit import execute, local_collection
from tests.fixtures.tutorial_cases.pins import compare_regression_pin, machine_values, pinned_start
from tests.integration.py.test_tutorial_fit_stages import FITTING

NOTEBOOK_FITS = Path(__file__).resolve().parents[2] / 'fixtures/tutorial_cases/notebook_fits.json'


@pytest.fixture(scope='module')
def collection_factory(tmp_path_factory):
    cached = []

    def get():
        if not cached:
            cached.append(local_collection(tmp_path_factory.mktemp('tutorial-collection')))
        return cached[0]

    return get


@pytest.mark.parametrize('case', [case for case in FITTING if 'python' in interfaces_for(case)])
def test_last_real_notebook_fit_equals_its_committed_regression_pin(
    case, tmp_path, collection_factory
):
    quantities = pinned_start(case)
    notebooks = json.loads(NOTEBOOK_FITS.read_text(encoding='utf-8'))
    own = notebooks['fits'].get(case)
    if own is not None:
        # The notebook fits in steps and ends elsewhere than the example fitted once. Its own
        # numbers take the place of the example's regression pins, never of a reference value.
        pinned = {name for name, row in quantities.items() if row['kind'] == 'regression-pin'}
        assert own.keys() == pinned, 'Gate 2: the notebook pins what the example pins, no more'
        quantities = {
            name: {**row, 'value': own.get(name, row['value'])} for name, row in quantities.items()
        }
        for name, bound in notebooks['tolerances'].get(case, {}).items():
            assert bound['reason'].strip(), 'Gate 2: a bound of its own says why'
            quantities[name]['tol_rel'] = bound['tol_rel']
    observations = execute(case, tmp_path / 'kernel', collection_factory())
    compare_regression_pin(machine_values(observations[-1]['machine']), quantities)
