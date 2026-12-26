# SPDX-License-Identifier: BSD-3-Clause
"""Auto fit of two shipped examples in which a B fits below zero.

Al1 of the Al2O3 impurity beside YAlO3 fits below zero within two uncertainties: it is not
determined, and held at 0. The CeO2 round robin sample without its surface roughness fits both of
its atoms clearly below zero: the values stay, with a warning each. The reference is a plain fit
of the same project, never Auto fit.
"""

from __future__ import annotations

import re
import shutil
from pathlib import Path

import edi
import pytest

EXAMPLES = Path(__file__).resolve().parents[3] / 'docs/user/cli'
MIXED = 'pd-neut-cwl_yalo3-al2o3-spodi'
ROUGH = 'pd-xray-cwl_ceo2-round-robin_sample'
WEAK = 'structures[Al2O3].atom_sites[Al1].adp_iso'
AS_GOOD = 4
REPEAT = 1e-4


def opened(folder, case):
    shutil.copytree(EXAMPLES / case / 'project', folder)
    return edi.Project.load(str(folder))


def displacements(project):
    """Return value and uncertainty of every isotropic displacement by structure and atom."""
    return {
        (structure.name, atom.id): (atom.adp_iso.value, atom.adp_iso.uncertainty)
        for structure in project.structures
        for atom in structure.atom_sites
    }


def plain_fit(folder, case, *, rough=True):
    """Return the displacements and the reduced chi-square of a plain fit."""
    project = opened(folder, case)
    if not rough:
        project.experiments[0].surface_roughness_type = 'none'
    result = project.analysis.fit(verbosity='off')
    assert result.success, 'The plain fit runs to its end'
    return displacements(project), result.reduced_chi_square


def test_a_b_of_the_impurity_that_is_not_determined_is_held_at_zero(tmp_path):
    values, chi_square = plain_fit(tmp_path / 'plain', MIXED)
    value, uncertainty = values['Al2O3', 'Al1']
    assert -2 < value / uncertainty < 0, 'A plain fit gives Al1 below zero, within two s.u.'
    project = opened(tmp_path / 'auto', MIXED)
    report = project.fit_sequence()
    assert displacements(project)['Al2O3', 'Al1'][0] == 0, 'The undetermined B is 0'
    assert [row for row in report['held'] if row['path'] == WEAK] == [
        {'path': WEAK, 'rule': 'undetermined', 'value': 0}
    ], 'The report lists the B as not determined'
    fewer = 1 + AS_GOOD / (report['n_points'] - report['n_free'])
    assert report['reduced_chi_square'] <= chi_square * fewer * (1 + REPEAT), (
        'The run ends as good as the plain fit'
    )
    assert report['warnings'] == [], 'A B that is not determined is not warned about'
    assert report['status'] == 'completed', 'The run is a good one'


def test_without_its_roughness_the_oxide_keeps_its_negative_b_with_a_warning(tmp_path):
    values, chi_square = plain_fit(tmp_path / 'plain', ROUGH, rough=False)
    assert all(value < -10 * uncertainty for value, uncertainty in values.values()), (
        'A plain fit gives both atoms clearly below zero'
    )
    project = opened(tmp_path / 'auto', ROUGH)
    project.experiments[0].surface_roughness_type = 'none'
    report = project.fit_sequence()
    assert report['reduced_chi_square'] <= chi_square * (1 + REPEAT), (
        'The run ends as good as the plain fit'
    )
    rows = report['warnings']
    assert {tuple(row['atoms']) for row in rows} == {('Ce',), ('O',)}, (
        'Each atom with a negative B is warned about'
    )
    assert len(rows) == 2, 'Each atom is warned about once'
    ended = displacements(project)
    for row in rows:
        atom = row['atoms'][0]
        assert row['kind'] == 'negative_adp_iso', 'The warning says what it is about'
        assert row['value'] == ended['broadened', atom][0] < 0, 'The fitted value stays'
        assert re.match(rf'{atom} in broadened: B = -[0-9.]+\([0-9]+\)\. ', row['message']), (
            'The sentence names atom, structure and value'
        )
        assert 'surface roughness' in ' '.join(row['look_at']), 'It says to look at roughness'
    assert (report['status'], report['reason']) == ('not_physical', 'negative_adp_iso'), (
        'The outcome says that the values describe no specimen'
    )


def test_with_its_roughness_the_oxide_has_positive_b_and_no_warning(tmp_path):
    values, chi_square = plain_fit(tmp_path / 'plain', ROUGH)
    project = opened(tmp_path / 'auto', ROUGH)
    report = project.fit_sequence()
    for atom, (value, _) in displacements(project).items():
        reference, uncertainty = values[atom]
        assert value > 0, 'With the roughness in the model, B is positive'
        assert value == pytest.approx(reference, abs=uncertainty), 'It agrees with a plain fit'
    assert report['reduced_chi_square'] <= chi_square * (1 + REPEAT), (
        'The run ends as good as the plain fit'
    )
    assert report['warnings'] == [], 'A positive B is not warned about'
    assert report['status'] == 'completed', 'The run is a good one'
