"""The first save of a shipped model preserves its independent fixed parameters."""

import warnings
from collections import Counter

import edi
import numpy as np
import pytest

from tools.testing.project_fixtures import FIXTURES, ROOT

PROJECTS = sorted(path.parent for path in (ROOT / FIXTURES).glob('*/project/project.edi'))
# Each read of a constraint mark prepares the whole project again: 5 to 20 s for all the marks of
# one of these, and ten minutes for the 3200 of the LaB6 pattern. Here their marks are read only
# where a value moved. The nightly run reads them all:
# tests/system/slow/test_catalogue_every_fixed_value.py.
MANY_MARKS = {
    'pd-neut-cwl_ceb6-d20',
    'pd-neut-cwl_lab6-echidna_fcj-asymmetry',
    'pd-neut-tof_ho2bacuo5-wish',
    'pd-neut-tof_y2cugamn4o12-wish_scan-32p',
    'sc-neut-cwl_cosio-heidi',
    'sc-neut-tof_taurine-senju',
}


def independent(parameter):
    return not (parameter.symmetry_constrained or parameter.user_constrained)


def held(project):
    return [parameter for parameter in project.parameters if not parameter.free]


def given(project):
    return [(parameter.name, parameter.value.hex()) for parameter in held(project)]


def fixed_values(project, choose=held):
    return Counter(
        (parameter.name, parameter.value.hex())
        for parameter in choose(project)
        if independent(parameter)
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


def check_fixed_values(record, saved, choose=held):
    source = edi.Project.load(record)
    expected = fixed_values(source, choose)
    assert expected, 'The shipped example supplies independently fixed parameters'
    source.save_as(saved)
    reopened = edi.Project.load(saved)
    actual = fixed_values(reopened, choose)
    assert actual == expected, (
        f'First Save changed fixed inputs: missing {expected - actual}, added {actual - expected}'
    )
    return reopened


def check_moved_values(record, saved, original):
    source = edi.Project.load(record)
    assert any(map(independent, held(source))), (
        'The shipped example supplies independently fixed parameters'
    )
    before = given(source)
    source.save_as(saved)
    reopened = edi.Project.load(saved)
    after = given(reopened)
    assert [name for name, _ in after] == [name for name, _ in before], (
        'First Save keeps every parameter that is not free, in its place'
    )
    moved = [place for place, value in enumerate(before) if after[place] != value]
    parameters = held(original)
    changed = [before[place] for place in moved if independent(parameters[place])]
    assert not changed, f'First Save changed fixed inputs: {changed}'
    return reopened


@pytest.mark.parametrize('record', PROJECTS, ids=lambda path: path.parent.name)
def test_shipped_fixed_values_survive_the_first_save(memory_path, record):
    with warnings.catch_warnings():
        # Diagnostic notices about legacy input are tested by the import and save suites.
        warnings.simplefilter('ignore', UserWarning)
        original = edi.Project.load(record)
        saved = memory_path / 'saved'
        if record.parent.name in MANY_MARKS:
            reopened = check_moved_values(record, saved, original)
        else:
            reopened = check_fixed_values(record, saved)
        # Legacy uncertainty spelling and undecided never-fitted free starts are independent
        # of authored fixed values. Compare patterns whenever those free inputs are unchanged.
        if free_values(reopened) != free_values(original):
            return
        before = pattern(original)
        after = pattern(reopened)
    assert before.keys() == after.keys(), (
        'The calculation covers the same named datasets and banks'
    )
    assert before and all(values.size for values in before.values()), (
        'The pattern comparison must reach a real calculated series for each bank'
    )
    for bank, values in before.items():
        np.testing.assert_array_equal(after[bank], values, err_msg=f'Saved calculation for {bank}')
