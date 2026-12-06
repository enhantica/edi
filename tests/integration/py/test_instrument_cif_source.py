"""Complete CIF instrument files on the public Python experiment API."""

from __future__ import annotations

import edi
import pytest

from tests.fixtures import instrument_cif_source as witness


@pytest.mark.parametrize('case', witness.CASES, ids=lambda case: case.name)
def test_python_complete_instrument_source(tmp_path, case):
    witness.stage(tmp_path, case)
    before = tmp_path / 'before'
    disk_before = witness.disk_snapshot(before)
    source = tmp_path / 'source.cif'
    source_before = witness.file_snapshot(source)
    project = edi.Project.load(before)
    bank = project.experiments['bank']
    profile_before = witness.profile(project)
    accepted, error = True, ''
    try:
        bank.load_instrument_file(str(source))
    except witness.ERRORS as refusal:
        accepted, error = False, str(refusal)
    assert (
        witness.disk_snapshot(before) == disk_before
        and witness.file_snapshot(source) == source_before
    ), 'The Python file apply boundary must leave the saved receiver and source untouched.'
    if case.missing:
        witness.assert_refused(case, accepted, error, tmp_path)
        assert (witness.profile(project) == profile_before).all(), (
            'A refused instrument source must leave the live calculated pattern unchanged.'
        )
    project.save_as(tmp_path / 'after')
    if case.missing:
        assert witness.experiment_bytes(tmp_path / 'after') == witness.experiment_bytes(before), (
            'Saving a refused live experiment must reproduce the unchanged native experiment.'
        )
    else:
        witness.assert_replaced(case, accepted, error, before, tmp_path / 'after')


@pytest.mark.parametrize('setting', ['wavelength', 'ratio'])
def test_direct_python_doublet_edits_use_the_held_partner(setting):
    pair = {witness.SECOND: 1.06, witness.RATIO: 0.4}
    if setting == 'ratio':
        pair = dict.fromkeys(pair, 0)
    text = witness.cif_text(witness.CW_LAW | pair, {})
    project = witness.make_project(text, tof=False)
    bank = project.experiments['bank']
    wave = bank.instrument.setup_wavelength_2
    ratio = bank.instrument.setup_wavelength_2_to_1_ratio
    before = wave.value, ratio.value
    parameter, requested = (wave, 0) if setting == 'wavelength' else (ratio, 0.4)
    with pytest.raises(witness.ERRORS, match=r'(?i)doublet|second (?:component|wavelength)'):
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
