# SPDX-License-Identifier: BSD-3-Clause
"""A tied value shows the uncertainty of the value it follows after Undo, across save and open.

The project has a cubic cell (b and c follow a), and Ba's displacement is tied to La's here
(`biso_Ba = biso_La`). A tied value has no uncertainty of its own: it follows from the value it
is tied to. Before the fit the free values get the uncertainty 0.59 by hand; the fit gives far
smaller ones. Undo must give 0.59 back to the free values and with them to the tied ones: in the
same session, after the project was opened again, and after the undone project was saved and
opened.
"""

import re
import shutil
from pathlib import Path

import edi
import pytest
from edi.__main__ import main

from tests.conftest import corpus_case_dir

EXAMPLE = (
    Path(__file__).resolve().parents[3] / 'tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project'
)
BEFORE = 0.59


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


EVERY = {name: pytest.approx(BEFORE) for name in ('a', 'b', 'c', 'La', 'Ba')}


TIE = """

loop_
_alias.id
_alias.parameter_unique_name
biso_La lbco.atom_site.La.adp_iso
biso_Ba lbco.atom_site.Ba.adp_iso

loop_
_constraint.id
_constraint.expression
biso_Ba "biso_Ba = biso_La"
"""


def fit_twice(folder):
    # The first fit saves the project, so the second starts from a changed copy of the case.
    shutil.copytree(corpus_case_dir('lbco-hrpt-s2') / 'project', folder)
    sites = folder / 'structures/lbco.edi'
    free = 'Ba Ba 0. 0. 0. a 1 0.5 0.5() Biso'
    text = sites.read_text('utf-8')
    assert text.count(free) == 1, 'the case fits the displacement of Ba by itself'
    sites.write_text(text.replace(free, free.replace('()', '')), 'utf-8')
    with (folder / 'analysis/analysis.edi').open('a', encoding='utf-8') as analysis:
        analysis.write(TIE)
    project = edi.Project.load(folder)
    project.analysis.fit()
    structure = project.structures['lbco']
    for value in (structure.cell.length_a, structure.atom_sites['La'].adp_iso):
        value.uncertainty = BEFORE
    for value in (
        structure.cell.length_b,
        structure.cell.length_c,
        structure.atom_sites['Ba'].adp_iso,
    ):
        value.uncertainty = BEFORE
    project.analysis.fit()
    after = shown(project)
    assert 0.0 < after['a'] < BEFORE / 3 and 0.0 < after['La'] < BEFORE / 3, (
        'the fit gives uncertainties far from 0.59'
    )
    return project


@pytest.fixture(scope='module')
def fitted(tmp_path_factory):
    folder = tmp_path_factory.mktemp('fitted') / 'project'
    fit_twice(folder)._save_silent()
    return folder


def copy_of(fitted, tmp_path):
    folder = tmp_path / 'project'
    shutil.copytree(fitted, folder)
    return folder


def test_undo_in_the_same_session(tmp_path):
    project = fit_twice(tmp_path / 'project')
    project._undo_fit()
    assert shown(project) == EVERY


def test_undo_after_the_project_was_opened_again(fitted, tmp_path):
    opened = edi.Project.load(copy_of(fitted, tmp_path))
    _, was_no_op = opened._undo_fit()
    assert not was_no_op
    assert shown(opened) == EVERY


def test_a_save_keeps_what_undo_gave(fitted, tmp_path):
    opened = edi.Project.load(copy_of(fitted, tmp_path))
    opened._undo_fit()
    opened._save_silent()
    assert shown(opened) == EVERY


def test_the_undone_project_opens_with_the_same_uncertainties(fitted, tmp_path):
    folder = copy_of(fitted, tmp_path)
    opened = edi.Project.load(folder)
    opened._undo_fit()
    opened._save_silent()
    assert shown(edi.Project.load(folder)) == EVERY


def test_undo_in_the_same_session_then_save_and_open(tmp_path):
    folder = tmp_path / 'project'
    project = fit_twice(folder)
    project._undo_fit()
    project._save_silent()
    assert shown(project) == EVERY
    assert shown(edi.Project.load(folder)) == EVERY


def test_undo_on_the_command_line(fitted, tmp_path):
    folder = copy_of(fitted, tmp_path)
    assert main(['undo', str(folder), '--verbosity', 'off']) == 0
    assert shown(edi.Project.load(folder)) == EVERY


def test_a_start_row_saved_again_by_an_earlier_version(fitted, tmp_path):
    # Version 26.20, saving an opened fit once more, wrote 0 as the start uncertainty of a
    # constrained value.
    folder = copy_of(fitted, tmp_path)
    analysis = folder / 'analysis/analysis.edi'
    row = re.compile(r'^(structure\.Ba\.adp_iso \S+) \S+ ', re.MULTILINE)
    text, count = row.subn(r'\1 0 ', analysis.read_text('utf-8'))
    assert count == 1
    analysis.write_text(text, 'utf-8')
    opened = edi.Project.load(folder)
    opened._undo_fit()
    assert shown(opened) == EVERY


def test_a_fit_saved_without_rows_for_the_cell_lengths_by_symmetry(fitted, tmp_path):
    # Version 26.20 wrote no start row for them.
    folder = copy_of(fitted, tmp_path)
    analysis = folder / 'analysis/analysis.edi'
    row = re.compile(r'^structure\.cell\.length_[bc] .*\n', re.MULTILINE)
    text, count = row.subn('', analysis.read_text('utf-8'))
    assert count == 2
    analysis.write_text(text, 'utf-8')
    opened = edi.Project.load(folder)
    opened._undo_fit()
    assert shown(opened) == EVERY


def test_a_given_uncertainty_reaches_the_tied_values_when_the_project_opens(tmp_path):
    folder = tmp_path / 'project'
    shutil.copytree(EXAMPLE, folder)
    project = edi.Project.load(folder)
    structure = project.structures['lbco']
    structure.cell.length_a.uncertainty = BEFORE
    structure.atom_sites['La'].adp_iso.uncertainty = BEFORE
    project._save_silent()
    assert shown(project) == EVERY
    assert shown(edi.Project.load(folder)) == EVERY


def test_an_uncertainty_given_later_replaces_the_one_of_the_tied_values(tmp_path):
    folder = tmp_path / 'project'
    shutil.copytree(EXAMPLE, folder)
    project = edi.Project.load(folder)
    structure = project.structures['lbco']
    for given in (BEFORE, 0.21):
        structure.cell.length_a.uncertainty = given
        structure.atom_sites['La'].adp_iso.uncertainty = given
        project._save_silent()
        assert shown(project) == {name: pytest.approx(given) for name in EVERY}
        assert shown(edi.Project.load(folder)) == {name: pytest.approx(given) for name in EVERY}


def test_a_project_never_fitted_keeps_values_without_uncertainty(tmp_path):
    folder = tmp_path / 'project'
    shutil.copytree(EXAMPLE, folder)
    project = edi.Project.load(folder)
    assert shown(project) == dict.fromkeys(EVERY)
