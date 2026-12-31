# SPDX-License-Identifier: BSD-3-Clause
"""Undo of a fit gives a dependent value its earlier uncertainty, also in a reopened project.

The example ties Ba's displacement to La's (`biso_Ba = biso_La`), so the two always share value and
uncertainty. Its files start both at 0.5; the test gives both the uncertainty 0.59 before the fit,
which finds a far smaller one. Undo must give 0.5 and 0.59 back to both.
"""

import shutil
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[3]
EXAMPLE = ROOT / 'tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project'
VALUE, UNCERTAINTY = 0.5, 0.59


def displacement(project, name):
    return project.structures['lbco'].atom_sites[name].adp_iso


def fitted_project(folder: Path):
    shutil.copytree(EXAMPLE, folder)
    project = edi.Project.load(folder)
    for name in ('La', 'Ba'):
        displacement(project, name).uncertainty = UNCERTAINTY
    project.analysis.fit(verbosity='off')
    return project


@pytest.fixture(scope='module')
def fitted(tmp_path_factory):
    """The folder of the fitted and saved project."""
    folder = tmp_path_factory.mktemp('fitted') / 'project'
    project = fitted_project(folder)
    for name in ('La', 'Ba'):
        assert 0.0 < displacement(project, name).uncertainty < UNCERTAINTY / 3, (
            'the fit gives an uncertainty far from the one before it'
        )
    project._save_silent()
    return folder


@pytest.fixture
def folder(fitted, tmp_path):
    return shutil.copytree(fitted, tmp_path / 'project')


def require_undone(project):
    restored, was_no_op = project._undo_fit()
    assert not was_no_op and restored, 'the opened project still has a fit to undo'
    for name in ('La', 'Ba'):
        shown = displacement(project, name)
        assert shown.value == pytest.approx(VALUE), 'Undo gives the value before the fit'
        assert shown.uncertainty == pytest.approx(UNCERTAINTY), (
            'Undo gives the uncertainty before the fit, to a tied value as to the one it follows'
        )


def test_undo_in_the_same_session(tmp_path):
    require_undone(fitted_project(tmp_path / 'project'))


def test_undo_after_the_project_was_opened_again(folder):
    require_undone(edi.Project.load(folder))


def test_undo_after_the_project_was_opened_and_saved_again(folder):
    edi.Project.load(folder)._save_silent()
    require_undone(edi.Project.load(folder))
