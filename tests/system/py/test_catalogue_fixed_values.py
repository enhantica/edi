"""The first save of a shipped model preserves its independent fixed parameters."""

import warnings
from collections import Counter
from pathlib import Path

import edi
import numpy as np
import pytest

CATALOGUE = Path(__file__).resolve().parents[3] / 'docs/user/cli'
PROJECTS = sorted(path.parent for path in CATALOGUE.glob('*/project/project.edi'))


def fixed_values(project):
    return Counter(
        (parameter.name, parameter.value.hex())
        for parameter in project.parameters
        if not (parameter.free or parameter.user_constrained or parameter.symmetry_constrained)
    )


def free_values(project):
    return Counter(
        (parameter.name, parameter.value.hex(), parameter.uncertainty)
        for parameter in project.parameters
        if parameter.free
    )


def pattern(project):
    project.calculate()
    result = {}
    for experiment in project.experiments:
        for dataset in getattr(experiment, 'datasets', (experiment,)):
            for bank in getattr(dataset, 'banks', (dataset,)):
                data = bank.refln if bank.data is None else bank.data
                result[experiment.name, dataset.name, bank.name] = np.array(data.intensity_calc)
    return result


@pytest.mark.parametrize('record', PROJECTS, ids=lambda path: path.parent.name)
def test_shipped_fixed_values_survive_the_first_save(tmp_path, record):
    with warnings.catch_warnings():
        # Diagnostic notices about legacy input are tested by the import and save suites.
        warnings.simplefilter('ignore', UserWarning)
        source = edi.Project.load(record)
        expected = fixed_values(source)
        assert expected, 'The shipped example supplies independently fixed parameters'
        free_before = free_values(source)
        saved = tmp_path / 'saved'
        source.save_as(saved)
        reopened = edi.Project.load(saved)
        actual = fixed_values(reopened)
        assert actual == expected, (
            f'First Save changed fixed inputs: missing {expected - actual}, '
            f'added {actual - expected}'
        )
        # Legacy uncertainty spelling and undecided never-fitted free starts are independent
        # of authored fixed values. Compare patterns whenever those free inputs are unchanged.
        if free_values(reopened) != free_before:
            return
        before = pattern(edi.Project.load(record))
        after = pattern(reopened)
    assert before.keys() == after.keys(), (
        'The calculation covers the same named datasets and banks'
    )
    assert before and all(values.size for values in before.values()), (
        'The pattern comparison must reach a real calculated series for each bank'
    )
    for bank, values in before.items():
        np.testing.assert_array_equal(after[bank], values, err_msg=f'Saved calculation for {bank}')
