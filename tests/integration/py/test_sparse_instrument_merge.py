"""Sparse CIF input and direct Python edits share the effective instrument rules."""

from __future__ import annotations

import edi
import pytest

from tests.fixtures import sparse_instrument as witness


@pytest.mark.parametrize('case', witness.CASES, ids=lambda case: case.name)
def test_python_sparse_cif_admission_is_atomic(tmp_path, case):
    witness.stage(tmp_path, case)
    project = edi.Project.load(tmp_path / 'before')
    bank = project.experiments['bank']
    witness.assert_profile(project, case)
    accepted, error = True, ''
    try:
        bank.load_instrument_file(str(tmp_path / 'update.cif'))
    except witness.ERRORS as refusal:
        accepted, error = False, str(refusal)
    # Assert on the live acceptance decision before a later save or calculate can refuse it.
    assert not (accepted and case.refusal), (
        f'{case.name} must refuse the invalid effective calibration at the Python apply boundary.'
    )
    project.save_as(tmp_path / 'after')
    witness.assert_outcome(tmp_path, case, accepted, error, tmp_path / 'after')


@pytest.mark.parametrize('setting', ['wavelength', 'ratio'])
def test_direct_python_doublet_edits_use_the_held_partner(tmp_path, setting):
    case = next(
        row
        for row in witness.CASES
        if row.name
        == {
            'wavelength': 'drop-secondary',
            'ratio': 'activate-without-secondary',
        }[setting]
    )
    project = witness.stage(tmp_path, case)
    bank = project.experiments['bank']
    wave = bank.instrument.setup_wavelength_2
    ratio = bank.instrument.setup_wavelength_2_to_1_ratio
    before = wave.value, ratio.value
    parameter, requested = (wave, 0) if setting == 'wavelength' else (ratio, 0.4)
    with pytest.raises(witness.ERRORS, match=witness.DOUBLET_DIAGNOSTIC):
        parameter.value = requested
    assert (wave.value, ratio.value) == before, 'A refused single edit keeps both doublet values.'
    if setting == 'wavelength':
        ratio.value = 0
        wave.value = 0
        expected = 0, 0
    else:
        wave.value = 1.06
        ratio.value = 0.4
        expected = 1.06, 0.4
    assert (wave.value, ratio.value) == expected, 'Editing the pair in valid order must succeed.'
