"""The 2θ range and measured scan a MAUD instrument's asymmetry is converted over."""

from __future__ import annotations

import re

import edi
import gemmi
import pytest

from tests.fixtures import instrument_source_banks as banks

LOW = '_pd_proc_2theta_range_min'
HIGH = '_pd_proc_2theta_range_max'
POSITION = 'loop_\n_pd_meas_position\n'
UNEVEN = 'the measured 2θ positions are not evenly spaced: '


def _load(tmp_path, before):
    """Load a device with an active asymmetry, written after the lines `before`."""
    source = tmp_path / 'device.par'
    device = banks.maud_device('tube', wavelength=1.054, active=True)
    source.write_text('data_sample\n' + before + device)
    project = edi.Project(name='maud-range')
    project.experiments.clear()
    project.experiments.add(
        edi.ExperimentFactory.from_scratch(
            name='bank',
            beam_mode='constant wavelength',
            radiation_probe='xray',
            peak_type='cwl_tch_pseudo_voigt_fcj',
        )
    )
    project.experiments['bank'].load_instrument_file(str(source))
    return project


# A range bound is one number. The values of a CIF loop fill whole rows of its columns, each named
# once. A scan has one step in one direction. Each text breaks one of these rules on the given
# line, counted from 1 after the block's heading; the wording pins the present messages.
@pytest.mark.parametrize(
    ('before', 'line', 'message'),
    [
        (f'{LOW}\n{HIGH} 84\n', 1, f'{LOW} has no value'),
        (f'{LOW} 36\n{HIGH} 84 86\n', 2, f'{HIGH} is one value; the data set gives 2'),
        (f'{LOW} 36\n{HIGH} wide\n', 2, 'wide is not a number'),
        (f"{LOW} '36'\n{HIGH} 84\n", 1, "'36' is not a number"),
        (
            POSITION + '_pd_meas_position\n20 20\n21 21\n',
            2,
            'the measured loop names _pd_meas_position twice',
        ),
        (
            POSITION + '_pd_meas_intensity_total\n20 1\n21\n',
            1,
            "the measured loop's values do not fill its 2 columns",
        ),
        (POSITION + '20\n?\n22\n', 4, "'?' is not a measured 2θ position"),
        (POSITION + '20\n', 1, 'the measured loop needs two positions to give its 2θ step'),
        (POSITION + '20\n20\n21\n', 3, 'the first two measured 2θ positions are equal'),
        (
            POSITION + '20\n21\n23\n',
            5,
            UNEVEN + '21.000000° to 23.000000° after a step of 1.000000°',
        ),
        (
            POSITION + '20\n21\n20\n',
            5,
            UNEVEN + '21.000000° to 20.000000° after a step of 1.000000°',
        ),
    ],
    ids=[
        'bound-without-value',
        'bound-of-two-values',
        'bound-of-a-word',
        'bound-in-quotes',
        'position-column-twice',
        'scan-with-a-short-row',
        'position-unknown',
        'scan-of-one-point',
        'scan-that-stands-still',
        'scan-of-two-steps',
        'scan-that-turns-back',
    ],
)
def test_maud_names_the_broken_range_or_scan_and_its_line(tmp_path, before, line, message):
    with pytest.raises(edi.IoError, match=re.escape(f':{1 + line}: {message}')):
        _load(tmp_path, before)


# 1601 points of 0.04° reach from 24° to 88°. A stated range narrows the scan and keeps its step.
SCAN = [f'{24 + 0.04 * k:.2f}\n' for k in range(1601)]


@pytest.mark.parametrize(
    ('before', 'words'),
    [
        (f'{LOW} 36\n{HIGH} 84\n' + POSITION + ''.join(SCAN), '36.0\u201384.0° in steps of 0.04°'),
        (POSITION + ''.join(reversed(SCAN)), '24.0\u201388.0° in steps of 0.04°'),
        (f'{LOW} ?\n{HIGH} ?\n' + POSITION + ''.join(SCAN), '24.0\u201388.0° in steps of 0.04°'),
    ],
    ids=['range-within-scan', 'falling-scan', 'unknown-range'],
)
def test_maud_note_gives_the_range_and_step_of_the_data_set(tmp_path, before, words):
    saved = tmp_path / 'saved'
    _load(tmp_path, before).save_as(saved)
    block = gemmi.cif.read_file(str(saved / 'experiments/bank.edi')).sole_block()
    note = ' '.join(gemmi.cif.as_string(block.find_value('_instrument_file.note') or '').split())
    assert f'over 2θ {words}' in note, f'The note must name the data set it used, got {note!r}.'
