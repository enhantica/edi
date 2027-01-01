# SPDX-License-Identifier: BSD-3-Clause
"""Python has no Undo, so a model that would drop Isotropic terms in use is refused."""

from __future__ import annotations

import edi
import pytest

from tools.testing.project_fixtures import fixture_project

PROJECT = fixture_project('pd-neut-cwl_lamn-3t2')


@pytest.mark.parametrize('kind', ['size', 'strain'])
@pytest.mark.parametrize('state', [(0.03, True), (0.03, False), (-0.002, False)])
def test_leaving_isotropic_terms_in_use_is_refused(kind: str, state: tuple[float, bool]) -> None:
    project = edi.Project.load(str(PROJECT))
    row = project.experiments['pattern'].microstructure['LaMnO3']
    setattr(row, f'{kind}_model', 'isotropic')
    term = getattr(row, f'{kind}_lorentz')
    term.value, term.free = state
    message = (
        f"^Structure 'LaMnO3' has isotropic {kind} broadening; set its terms to 0 and fixed "
        f'before choosing another {kind} model$'
    )
    with pytest.raises(ValueError, match=message):
        setattr(row, f'{kind}_model', 'none')
    assert getattr(row, f'{kind}_model') == 'isotropic'
    assert (term.value, term.free) == state
