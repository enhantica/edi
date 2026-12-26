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


BANK = 'data_bank\n_instrument.setup_wavelength 1.5\n'
FRAME = BANK + 'save_note\n'
CALIBRATION = 'data_bank\nloop_\n_pd_calib_d_to_tof.power\n_pd_calib_d_to_tof.coeff\n'
# The error names the line of the token that breaks the CIF syntax, counted from 1.
FRAMING_ERRORS = {
    'name-without-value': (BANK + '_a.b\n_a.c 1\n', 3, '_a.b has no value'),
    'value-without-name': (BANK + '7\n', 3, 'a value stands without a name'),
    'stop': (BANK + 'stop_\n', 3, 'stop_ is not read in a data block'),
    'loop-without-columns': (BANK + 'loop_\n', 3, 'a loop names no columns'),
    'loop-value-first': (BANK + 'loop_\n1\n', 4, 'a loop has values and no column names'),
    'loop-without-values': (BANK + 'loop_\n_a.b\n', 3, 'a loop has no values'),
    'loop-short-row': (
        BANK + 'loop_\n_a.b\n_a.c\n1 2 3\n',
        3,
        "a loop's values do not fill its rows",
    ),
    'loop-before-block': ('loop_\n_a.b\n1\n' + BANK, 1, 'a loop outside a data block'),
    'frame-before-block': ('save_note\nsave_\n' + BANK, 1, 'a save frame outside a data block'),
    'frame-end-alone': (BANK + 'save_\n', 3, 'save_ closes no save frame'),
    'frame-in-frame': (FRAME + '_a.b 1\nsave_other\n', 5, 'a save frame inside another'),
    'frame-open-at-end': (FRAME + '_a.b 1\n', 3, 'a save frame does not close'),
    'frame-open-at-block': (
        FRAME + '_a.b 1\ndata_next\n',
        3,
        'a save frame does not close before the next data block',
    ),
    'frame-given-twice': (
        FRAME + 'save_\nsave_NOTE\nsave_\n',
        5,
        'the save frame save_NOTE is given twice',
    ),
    'frame-name-twice': (
        FRAME + '_a.b 1\n_A.B 2\nsave_\n',
        5,
        '_a.b is given twice in its save frame',
    ),
    'frame-name-without-value': (FRAME + '_a.b\nsave_\n', 4, '_a.b has no value'),
    'frame-value-without-name': (
        FRAME + '7\nsave_\n',
        4,
        'a value stands without a name in a save frame',
    ),
    'frame-global': (FRAME + 'global_\nsave_\n', 4, 'global_ cannot stand in a save frame'),
    'frame-loop-without-columns': (FRAME + 'loop_\nsave_\n', 4, 'a loop names no columns'),
    'frame-loop-value-first': (
        FRAME + 'loop_\n1\nsave_\n',
        5,
        'a loop has values and no column names',
    ),
    'frame-loop-without-values': (FRAME + 'loop_\n_a.b\nsave_\n', 4, 'a loop has no values'),
    'frame-loop-short-row': (
        FRAME + 'loop_\n_a.b\n_a.c\n1 2 3\nsave_\n',
        4,
        "a loop's values do not fill its rows",
    ),
}
# The powder CIF dictionary keys a coefficient by its diffractogram and term id.
# The d-to-TOF law of edi has the powers -1, 0, 1 and 2.
CALIBRATION_ERRORS = {
    'item-outside-loop': (
        BANK + '_pd_calib_d_to_tof.coeff 7\n',
        '_pd_calib_d_to_tof.coeff belongs in the _pd_calib_d_to_tof loop',
    ),
    'diffractogram-before-block': (
        '_pd_diffractogram.id one\n' + BANK,
        'the diffractogram id belongs in a data block',
    ),
    'two-loops': (
        CALIBRATION + '1 7\nloop_\n_pd_calib_d_to_tof.coeff_su\n1\n',
        '_pd_calib_d_to_tof.power and _pd_calib_d_to_tof.coeff_su belong in the same',
    ),
    'no-power': (
        'data_bank\nloop_\n_pd_calib_d_to_tof.coeff\n7\n',
        'needs its power and coeff columns',
    ),
    'unknown-column': (
        CALIBRATION + '_pd_calib_d_to_tof.note\n1 7 a\n',
        '_pd_calib_d_to_tof.note is no column of the _pd_calib_d_to_tof loop',
    ),
    'text-uncertainty': (
        CALIBRATION + '_pd_calib_d_to_tof.coeff_su\n1 7 invalid\n',
        '_pd_calib_d_to_tof.coeff_su invalid is not a number',
    ),
    'unstated-term': (CALIBRATION + '_pd_calib_d_to_tof.id\n1 7 ?\n', 'key must be stated'),
    'two-word-term': (
        CALIBRATION + "_pd_calib_d_to_tof.id\n1 7 'a b'\n",
        "term 'a b' is no Code",
    ),
    'repeated-term': (
        CALIBRATION + '_pd_calib_d_to_tof.id\n1 7 a\n2 8 A\n',
        'term A is given twice',
    ),
    'two-diffractograms': (
        CALIBRATION + '_pd_calib_d_to_tof.diffractogram_id\n1 7 a\n2 8 b\n',
        'holds the calibrations of 2 diffractograms',
    ),
    'missing-diffractogram': (
        CALIBRATION + '_pd_calib_d_to_tof.diffractogram_id\n1 7 a\n',
        '_pd_calib_d_to_tof.diffractogram_id a links to a diffractogram the file does not declare',
    ),
    'text-coefficient': (CALIBRATION + '1 invalid\n', 'coefficient invalid is not a number'),
    'quoted-coefficient': (CALIBRATION + "1 '7'\n", "coefficient '7' is not a number"),
    'power-out-of-range': (CALIBRATION + '3 7\n', 'power 3 is not one of -1, 0, 1, 2'),
    'repeated-power': (
        CALIBRATION + '1 7\n1.0 8\n',
        '_instrument.calib_d_to_tof_linear is given twice',
    ),
}


def load_error(folder, text):
    source = folder / 'source.cif'
    source.write_text(text, encoding='ascii', newline='\n')
    bank = edi.ExperimentFactory.from_scratch(
        name='bank', beam_mode='constant wavelength', radiation_probe='xray'
    )
    with pytest.raises(edi.IoError) as error:
        bank.load_instrument_file(str(source))
    return str(error.value)


@pytest.mark.parametrize(('text', 'line', 'reason'), FRAMING_ERRORS.values(), ids=FRAMING_ERRORS)
def test_broken_cif_names_the_line_and_the_reason(tmp_path, text, line, reason):
    message = load_error(tmp_path, text)
    assert f'source.cif:{line}: {reason}' in message, (
        f'The error must name line {line} and say {reason!r}, received {message!r}.'
    )


@pytest.mark.parametrize(('text', 'reason'), CALIBRATION_ERRORS.values(), ids=CALIBRATION_ERRORS)
def test_broken_calibration_loop_names_the_reason(tmp_path, text, reason):
    message = load_error(tmp_path, text)
    assert 'source.cif (block bank): ' in message and reason in message, (
        f'The error must name the block and say {reason!r}, received {message!r}.'
    )


def test_items_of_a_save_frame_leave_the_bank_unchanged(tmp_path):
    # CIF 2.0 section 3.4 scopes a save frame's names to the frame.
    frame = (
        f'save_note\nloop_\n_a.b\n_a.c\n1 2\n3 4\n{witness.WIDTH} 9\nsave_\n'
        'save_other\n_a.b 5\nsave_\n'
    )
    text = witness.cif_text(witness.CW_LAW, {})
    source = tmp_path / 'source.cif'
    source.write_text(text.replace('data_bank\n', 'data_bank\n' + frame, 1), encoding='ascii')
    bank = edi.ExperimentFactory.from_cif_str(
        witness.cif_text(witness.CW_LAW | {witness.WIDTH: 0.5}, {})
    )
    bank.load_instrument_file(str(source))
    assert bank.instrument_profile.broad_gauss_w.value == witness.CW_LAW[witness.WIDTH], (
        "The bank must take the block's own width, not the one inside the save frame."
    )


@pytest.mark.parametrize('declared', ['same-block', 'shared-dataset'])
def test_calibration_loop_follows_its_diffractogram_link(tmp_path, declared):
    terms = {witness.TOF_ZERO: 17.25, witness.DIFC: 31654.25, witness.QUADRATIC: -0.75}
    fields = {tag: value for tag, value in witness.TOF_LAW.items() if tag not in terms}
    text = (
        witness.cif_text(fields, {})
        + 'loop_\n_pd_calib_d_to_tof.power\n_pd_calib_d_to_tof.coeff\n'
        '_pd_calib_d_to_tof.id\n_pd_calib_d_to_tof.diffractogram_id\n'
        '0 17.25 zero one\n1 31654.25 difc one\n2 -0.75 difa one\n'
    )
    if declared == 'same-block':
        text += '_pd_diffractogram.id one\n'
    else:
        text += (
            '_audit_dataset.id set\ndata_pattern\n_audit_dataset.id set\n'
            '_pd_diffractogram.id one\n'
        )
    source = tmp_path / 'source.cif'
    source.write_text(text, encoding='ascii')
    bank = edi.ExperimentFactory.from_cif_str(witness.cif_text(witness.TOF_LAW, {}))
    bank.load_instrument_file(str(source))
    instrument = bank.instrument
    loaded = (
        instrument.calib_d_to_tof_offset.value,
        instrument.calib_d_to_tof_linear.value,
        instrument.calib_d_to_tof_quadratic.value,
    )
    assert loaded == tuple(terms.values()), (
        'Each coefficient of the linked diffractogram must supply the term of its power.'
    )
