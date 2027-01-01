"""Every mark of the projects whose first save a pull request checks by their moved values only."""

import warnings

import pytest

from tests.system.py.test_catalogue_fixed_values import (
    MANY_MARKS,
    PROJECTS,
    check_fixed_values,
    held,
)

LONG = [path for path in PROJECTS if path.parent.name in MANY_MARKS]


def few_background_points(project):
    # The LaB6 pattern holds 3194 background points, ten minutes of marks that are all alike. A
    # pull request compares the value of each of them.
    parameters = held(project)
    points = [parameter for parameter in parameters if parameter.name == 'intensity']
    rest = [parameter for parameter in parameters if parameter.name != 'intensity']
    return rest + points[::1000]


def test_every_long_project_is_in_the_catalogue():
    assert {path.parent.name for path in LONG} == MANY_MARKS, (
        'Each project left to the nightly run is one of the shipped examples'
    )


@pytest.mark.parametrize('record', LONG, ids=lambda path: path.parent.name)
def test_every_fixed_value_survives_the_first_save(memory_path, record):
    with warnings.catch_warnings():
        # Notices about legacy input are tested by the import and save suites.
        warnings.simplefilter('ignore', UserWarning)
        many_points = record.parent.name == 'pd-neut-cwl_lab6-echidna_fcj-asymmetry'
        check_fixed_values(
            record, memory_path / 'saved', few_background_points if many_points else held
        )
