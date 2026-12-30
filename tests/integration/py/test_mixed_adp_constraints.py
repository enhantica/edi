"""Different displacement conventions require an explicit choice of type."""

import re
import warnings

import edi
import pytest

from tests.fixtures.constraint_expressions.mixed_adp import mixed_project


def assert_adp_message(message):
    message = message.casefold()
    assert all(name in message for name in ('left', 'right', 'biso', 'uiso')), (
        'The refusal names both atoms and their Biso and Uiso conventions'
    )
    assert re.search(r'\b(?:same|match|convert|chang|select)', message), (
        'The message tells the user to give both displacements the same type first'
    )


def pair(project):
    return tuple(
        project.structures['phase'].atom_sites[name].adp_iso.value for name in ('Left', 'Right')
    )


@pytest.mark.parametrize('expression', ['right_adp = left_adp', 'left_adp = right_adp'])
def test_python_refuses_a_mixed_displacement_tie(tmp_path, expression):
    project = edi.Project.load(mixed_project(tmp_path))
    initial = pair(project)
    with pytest.raises(edi.ValidationError) as failure:
        project.analysis.constraints.create(expression=expression)
    assert_adp_message(str(failure.value))
    assert len(project.analysis.constraints) == 0 and pair(project) == initial, (
        'Refusing either direction leaves the constraint table and both values unchanged'
    )


def test_python_allows_a_tie_in_the_same_displacement_convention(tmp_path):
    project = edi.Project.load(mixed_project(tmp_path, mixed=False))
    project.analysis.constraints.create(expression='right_adp = left_adp')
    project.analysis.calculate()
    assert pair(project) == (0.3, 0.3), (
        'An equality in one convention still copies its authored Biso'
    )


def test_legacy_mixed_tie_opens_but_cannot_be_used(tmp_path):
    directory = mixed_project(tmp_path / 'legacy-mixed-adp', ['right_adp = left_adp'])
    with warnings.catch_warnings(record=True) as seen:
        warnings.simplefilter('always')
        project = edi.Project.load(directory)
    with pytest.raises(edi.ValidationError) as calculation:
        project.analysis.calculate()
    assert_adp_message(str(calculation.value))
    with pytest.raises(edi.ValidationError) as fit:
        project.analysis.fit()
    assert_adp_message(str(fit.value))
    assert_adp_message('\n'.join(str(item.message) for item in seen))
    assert pair(project) == (0.3, 0.01), (
        'Opening an older file keeps the authored B and U numbers while the tie is unresolved'
    )
