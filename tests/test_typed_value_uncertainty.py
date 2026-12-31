# SPDX-License-Identifier: BSD-3-Clause
"""A value typed after a fit has no uncertainty, nor has what is tied to it.

The example has a cubic cell (b and c follow a) and ties Ba's displacement to La's
(`biso_Ba = biso_La`). The rule is the owner's (edi ADR-0152 point 5): the uncertainty was the
fitted value's, so another number has none, in the open project and in its files. The fit's list of
what it varied stays. No expected number comes from the program.
"""

import shutil
from pathlib import Path

import edi
import pytest

EXAMPLE = (
    Path(__file__).resolve().parents[1] / 'tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project'
)


def shown(project):
    structure = project.structures['lbco']
    sites = structure.atom_sites
    return {
        'a': structure.cell.length_a.uncertainty,
        'b': structure.cell.length_b.uncertainty,
        'c': structure.cell.length_c.uncertainty,
        'La': sites['La'].adp_iso.uncertainty,
        'Ba': sites['Ba'].adp_iso.uncertainty,
    }


def same(values):
    return {name: None if su is None else pytest.approx(su) for name, su in values.items()}


def length_a(project):
    return project.structures['lbco'].cell.length_a


def displacement(project, name):
    return project.structures['lbco'].atom_sites[name].adp_iso


@pytest.fixture(scope='module')
def fitted(tmp_path_factory):
    folder = tmp_path_factory.mktemp('fitted') / 'project'
    shutil.copytree(EXAMPLE, folder)
    project = edi.Project.load(folder)
    project.analysis.fit()
    assert all(value is not None and value > 0.0 for value in shown(project).values())
    project._save_silent()
    return folder


@pytest.fixture
def folder(fitted, tmp_path):
    copy = tmp_path / 'project'
    shutil.copytree(fitted, copy)
    return copy


def test_a_typed_cell_length_ends_the_uncertainty_of_the_three(folder):
    project = edi.Project.load(folder)
    before = shown(project)
    record = project.fitted_parameters
    assert 'lbco.cell.length_a' in record
    length_a(project).value = 3.95
    expected = same(before | {'a': None, 'b': None, 'c': None})
    assert shown(project) == expected
    project._save_silent()
    assert shown(project) == expected
    opened = edi.Project.load(folder)
    assert shown(opened) == expected
    assert opened.structures['lbco'].cell.length_b.value == pytest.approx(3.95)
    assert opened.fitted_parameters == record, 'the record stays'


def test_a_typed_displacement_ends_the_one_a_constraint_sets(folder):
    project = edi.Project.load(folder)
    before = shown(project)
    displacement(project, 'La').value = 0.9
    expected = same(before | {'La': None, 'Ba': None})
    assert shown(project) == expected
    project._save_silent()
    assert shown(edi.Project.load(folder)) == expected


def test_of_two_sources_the_other_still_counts(folder):
    # Ba's displacement as the sum of two: after one is typed only the other's uncertainty is left.
    project = edi.Project.load(folder)
    project.analysis.constraints['biso_Ba'].enabled = False
    aliases, constraints = project.analysis.aliases, project.analysis.constraints
    aliases.create(id='biso_O', param=displacement(project, 'O'))
    constraints.create(id='sum', expression='biso_Ba = biso_La + biso_O')
    project.analysis.fit()
    other = displacement(project, 'O').uncertainty
    assert other is not None and other > 0.0
    displacement(project, 'La').value = 0.9
    assert displacement(project, 'La').uncertainty is None
    assert displacement(project, 'Ba').uncertainty == pytest.approx(other)
    project._save_silent()
    reopened = edi.Project.load(folder)
    assert displacement(reopened, 'Ba').uncertainty == pytest.approx(
        displacement(reopened, 'O').uncertainty
    )


def test_the_same_number_again_keeps_the_uncertainty(folder):
    project = edi.Project.load(folder)
    before = shown(project)
    length_a(project).value = length_a(project).value
    assert shown(project) == before


def test_the_fitted_number_typed_back_has_none_either(folder):
    # What follows takes what the typed value has, never what the fit's list says of it.
    project = edi.Project.load(folder)
    before = shown(project)
    fitted = length_a(project).value
    expected = same(before | {'a': None, 'b': None, 'c': None})
    for number in (3.95, fitted):
        length_a(project).value = number
        assert shown(project) == expected
        project._save_silent()
        assert shown(project) == expected
        project = edi.Project.load(folder)
        assert shown(project) == expected
        assert length_a(project).value == pytest.approx(number)


def test_a_fitted_value_saved_fixed_opens_without_uncertainty(folder):
    # A fixed value is written bare, so the reopened one has none, nor has what follows from it.
    project = edi.Project.load(folder)
    before = shown(project)
    length_a(project).free = False
    project._save_silent()
    assert shown(project) == same(before), 'the open project still knows it'
    assert shown(edi.Project.load(folder)) == same(before | {'a': None, 'b': None, 'c': None})


def test_the_fitted_number_typed_back_into_a_fixed_value_has_none(folder):
    project = edi.Project.load(folder)
    before = shown(project)
    fitted = length_a(project).value
    length_a(project).free = False
    expected = same(before | {'a': None, 'b': None, 'c': None})
    for number in (3.95, fitted):
        length_a(project).value = number
        assert shown(project) == expected
    project._save_silent()
    assert shown(project) == expected
    assert shown(edi.Project.load(folder)) == expected


def test_an_uncertainty_given_after_the_number_stays(folder):
    project = edi.Project.load(folder)
    length_a(project).value = 3.95
    length_a(project).uncertainty = 0.01
    project._save_silent()
    for held in (project, edi.Project.load(folder)):
        state = shown(held)
        assert [state[name] for name in 'abc'] == pytest.approx([0.01] * 3)


def test_undo_of_the_fit_after_a_typed_value(folder):
    # The fit started from values without an uncertainty, so its Undo leaves none.
    project = edi.Project.load(folder)
    length_a(project).value = 3.95
    project._undo_fit()
    assert shown(project) == dict.fromkeys(shown(project))
    assert length_a(project).value == pytest.approx(3.88)
