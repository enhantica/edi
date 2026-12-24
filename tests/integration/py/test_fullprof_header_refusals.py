# SPDX-License-Identifier: BSD-3-Clause
"""What the FullProf import reads from the rows before the first phase, and what it refuses there.

Each case takes a shipped control file that imports as it is and changes the named fields by hand.
An expected value is one of the numbers typed in here. What is refused follows from the meaning of
the changed field in FullProf's manual (a pattern flag is 0 or 1, Uni=1 is a time-of-flight axis).
The wording of a refusal and its line are a pin of today's output.

A refused control is copied without its data, so an import that passed the header would report
something else.
"""

from pathlib import Path
from re import escape
from shutil import copyfile

import edi
import pytest

ROOT = Path(__file__).resolve().parents[3]
REFERENCES = ROOT / 'knowledge/verification/fullprof'

# A neutron and an X-ray pattern of one phase; one neutron pattern with two excluded regions; and
# one with a scattering length of its own.
TWO_PATTERNS = REFERENCES / 'pd-neut-xray-cwl_pbso4-d1a-lab/fixed.pcr'
ONE_PATTERN = REFERENCES / 'pd-neut-cwl_pbso4_basic/pbso4.pcr'
ISOTOPE = REFERENCES / 'pd-neut-cwl_lab6-11b-echidna_tch-fcj/ECH0030684_LaB6_1p622A.pcr'

BAD_FLAGS = 'Invalid FullProf pattern flags or weights'
BAD_WEIGHT = 'A FullProf weight must be positive for an active pattern'
BAD_IWG = 'FullProf refinement weighting (Iwg) needs an equivalent residual'
BAD_SCATTERING = 'Unsupported FullProf tabulated scattering factors'
BAD_JOB = 'Unsupported FullProf Job or axis Uni, or invalid point count'
MIXED = 'FullProf joint powder and integrated-intensity refinement needs a mixed residual'
BAD_LENGTH = 'FullProf neutron overrides must be real constant scattering lengths'
BAD_EXCLUSION = 'FullProf exclusion ends before it starts'

# Name, control, {line: new text, or {field from 0: new value}}, line of the refusal, its text.
# Lines are those of the shipped file, counted from 1.
ONE_FAULT = [
    # The number of patterns, their flags and their weights. These refusals name no line.
    (
        'no-npatt',
        TWO_PATTERNS,
        {3: 'PATTERNS 2 1 1'},
        None,
        'Missing FullProf NPATT declaration',
    ),
    ('no-patterns', TWO_PATTERNS, {3: 'NPATT 0'}, None, 'Invalid FullProf pattern count'),
    ('one-flag-of-two', TWO_PATTERNS, {3: 'NPATT 2 1'}, None, BAD_FLAGS),
    ('one-weight-of-two', TWO_PATTERNS, {4: 'W_PAT 1.0'}, None, BAD_FLAGS),
    ('flag-2', TWO_PATTERNS, {3: 'NPATT 2 1 2'}, None, 'Invalid FullProf pattern flag'),
    ('zero-weight', TWO_PATTERNS, {4: 'W_PAT 1.0 0.0'}, None, BAD_WEIGHT),
    # The job row of each pattern.
    (
        'weighting',
        TWO_PATTERNS,
        {9: {6: '1'}, 45: '1 !Number of refined parameters'},
        9,
        BAD_IWG,
    ),
    # X-ray factors are read: the job row announces one, and the control has no block with it.
    (
        'x-ray-factors',
        TWO_PATTERNS,
        {9: {4: '1'}},
        28,
        'Missing FullProf additional scattering factors block',
    ),
    ('negative-factors', TWO_PATTERNS, {8: {4: '-1'}}, 8, BAD_SCATTERING),
    ('job-4', TWO_PATTERNS, {8: {0: '4'}}, 8, BAD_JOB),
    ('time-of-flight-axis', TWO_PATTERNS, {8: {10: '1'}}, 8, BAD_JOB),
    ('negative-exclusions', TWO_PATTERNS, {8: {3: '-1'}}, 8, BAD_JOB),
    ('single-job-4', ONE_PATTERN, {5: {0: '4'}}, 5, BAD_JOB),
    ('integrated', TWO_PATTERNS, {9: {13: '1'}}, 9, MIXED),
    (
        'anomalous',
        TWO_PATTERNS,
        {9: {12: '1'}},
        9,
        'Unsupported FullProf anomalous-scattering input',
    ),
    # The files a header names.
    (
        'no-file-names',
        TWO_PATTERNS,
        {11: '!Files'},
        9,
        'Missing FullProf file names of data block',
    ),
    (
        'reflection-model',
        ONE_PATTERN,
        {41: {7: '3'}},
        40,
        'Unsupported FullProf external reflection model (Irf)',
    ),
    (
        'no-resolution-file',
        ONE_PATTERN,
        {5: {11: '1'}},
        7,
        'Missing FullProf resolution file block',
    ),
    # Res=5 is a time-of-flight table, and this pattern has one wavelength.
    (
        'resolution-5',
        ONE_PATTERN,
        {5: {11: '5'}, 6: '! Resolution file for Pattern# 1\nother.irf'},
        6,
        'Unsupported FullProf resolution model Res=5',
    ),
    # The scattering lengths, the range and the excluded regions.
    (
        'no-scattering-block',
        ISOTOPE,
        {20: '! Other'},
        14,
        'Missing FullProf additional scattering factors block',
    ),
    ('complex-length', ISOTOPE, {21: 'B11 0.665 0.1 0'}, 21, BAD_LENGTH),
    ('short-length', ISOTOPE, {21: 'B11 0.665 0'}, 21, BAD_LENGTH),
    (
        'length-twice',
        ISOTOPE,
        {5: {5: '2'}, 21: 'B11 0.665 0 0\nB11 0.665 0 0'},
        22,
        'Duplicate FullProf neutron scattering length for 11B',
    ),
    ('no-range', TWO_PATTERNS, {31: '! Range'}, 27, 'Missing FullProf calculation range'),
    ('reversed-exclusion', ONE_PATTERN, {27: '5.00 2.00'}, 27, BAD_EXCLUSION),
]

# Two faults in one header: the refusal is that of the check that comes first.
TWO_FAULTS = [
    ('weight-and-flag', TWO_PATTERNS, {3: 'NPATT 2 1 2', 4: 'W_PAT 0.0 1.0'}, None, BAD_WEIGHT),
    ('weight-and-job', TWO_PATTERNS, {4: 'W_PAT 1.0 0.0', 8: {0: '4'}}, None, BAD_WEIGHT),
    (
        'weighting-and-factors',
        TWO_PATTERNS,
        {9: {4: '1', 6: '1'}, 45: '1 !Number of refined parameters'},
        9,
        BAD_IWG,
    ),
    ('factors-and-job', TWO_PATTERNS, {8: {0: '4', 4: '-1'}}, 8, BAD_SCATTERING),
    ('axis-and-integrated', TWO_PATTERNS, {9: {10: '1', 13: '1'}}, 9, BAD_JOB),
    ('integrated-and-anomalous', TWO_PATTERNS, {9: {12: '1', 13: '1'}}, 9, MIXED),
    ('first-and-second-pattern', TWO_PATTERNS, {8: {0: '4'}, 9: {4: '1'}}, 8, BAD_JOB),
    ('integrated-and-file-names', TWO_PATTERNS, {9: {13: '1'}, 11: '!Files'}, 9, MIXED),
]


def _changed(folder, source, changes):
    lines = source.read_text(encoding='utf-8').splitlines()
    for line, change in changes.items():
        if isinstance(change, str):
            lines[line - 1] = change
            continue
        fields = lines[line - 1].split()
        for field, value in change.items():
            fields[field] = value
        lines[line - 1] = ' '.join(fields)
    control = folder / source.name
    control.write_text('\n'.join(lines) + '\n', encoding='utf-8')
    return control


def _refuses(folder, source, changes, line, message):
    control = _changed(folder, source, changes)
    place = control.name if line is None else f'{control.name}:{line}'
    with pytest.raises(edi.IoError, match=escape(f'{place}: {message}') + '$'):
        edi.Project.load(control)


@pytest.mark.parametrize(
    ('source', 'changes', 'line', 'message'),
    [case[1:] for case in ONE_FAULT],
    ids=[case[0] for case in ONE_FAULT],
)
def test_a_header_is_refused_at_its_line(tmp_path, source, changes, line, message):
    _refuses(tmp_path, source, changes, line, message)


@pytest.mark.parametrize(
    ('source', 'changes', 'line', 'message'),
    [case[1:] for case in TWO_FAULTS],
    ids=[case[0] for case in TWO_FAULTS],
)
def test_the_first_of_two_header_faults_is_reported(tmp_path, source, changes, line, message):
    _refuses(tmp_path, source, changes, line, message)


def test_two_patterns_keep_their_weights_and_files(tmp_path):
    # NPATT without flags: every pattern is active. A file name may stand in quotes.
    changes = {
        3: 'NPATT 2',
        4: 'W_PAT 0.7 0.3',
        12: '"fixed_1.dat"',
        13: "'fixed_2.dat'",
        28: {0: '25'},
    }
    control = _changed(tmp_path, TWO_PATTERNS, changes)
    for name in ('fixed_1.dat', 'fixed_2.dat'):
        copyfile(TWO_PATTERNS.with_name(name), tmp_path / name)
    project = edi.Project.load(control)
    experiments = list(project.experiments)
    assert [experiment.name for experiment in experiments] == ['pattern_1', 'pattern_2']
    assert [experiment.dataset_weight for experiment in experiments] == pytest.approx([0.7, 0.3])
    # The first points of the two data files.
    assert [experiment.data.axis()[0] for experiment in experiments] == pytest.approx([10, 15.025])
    assert project.fitting_mode == 'joint'
    assert project._minimizer_max_iterations == 25, 'NCY is the number of cycles.'


def test_the_second_pattern_is_read_when_the_first_is_off(tmp_path):
    regions = (
        '! Excluded regions (LowT  HighT) for Pattern#  1\n20.0 21.0\n'
        '! Excluded regions (LowT  HighT) for Pattern#  2\n30.0 31.0'
    )
    changes = {
        3: 'NPATT 2 0 1',
        4: 'W_PAT 0.0 0.4',
        8: {3: '1'},
        9: {3: '1'},
        44: regions,
    }
    control = _changed(tmp_path, TWO_PATTERNS, changes)
    # The data of the first pattern are missing: nothing of that pattern is read.
    copyfile(TWO_PATTERNS.with_name('fixed_2.dat'), tmp_path / 'fixed_2.dat')
    project = edi.Project.load(control)
    (experiment,) = project.experiments
    assert experiment.name == 'pattern_2'
    assert experiment.dataset_weight == pytest.approx(0.4)
    assert experiment.instrument.setup_wavelength.value == pytest.approx(1.54056)
    assert experiment.instrument.calib_twotheta_offset.value == pytest.approx(-0.03956)
    assert experiment.data.axis()[0] == pytest.approx(15.025)
    # An edge moves by at most one step of the data, 0.025 degrees.
    (region,) = experiment.excluded_regions
    assert region == pytest.approx((30, 31), abs=0.026)
    assert project.fitting_mode != 'joint', 'One active pattern is a single fit.'


def test_an_unused_exclusion_row_is_left_out(tmp_path):
    # The range starts at 10 degrees, so the empty row at 5 degrees excludes nothing.
    changes = {3: '! Files => DAT-file: measured.dat,  PCR-file: pbso4', 27: '5.00 5.00'}
    control = _changed(tmp_path, ONE_PATTERN, changes)
    copyfile(ONE_PATTERN.with_suffix('.dat'), tmp_path / 'measured.dat')
    # Of the two data files the control's own comment names one.
    (tmp_path / 'other.dat').write_text('not a pattern\n', encoding='utf-8')
    (experiment,) = edi.Project.load(control).experiments
    (region,) = experiment.excluded_regions
    assert region == pytest.approx((155.45, 180))
    assert experiment.data.axis()[0] == pytest.approx(10)


def test_an_exclusion_of_one_point_is_a_region(tmp_path):
    # FullProf excludes both ends of an interval, so equal ends exclude the point that is there.
    control = _changed(tmp_path, ONE_PATTERN, {28: '50.00 50.00'})
    copyfile(ONE_PATTERN.with_suffix('.dat'), tmp_path / ONE_PATTERN.with_suffix('.dat').name)
    (experiment,) = edi.Project.load(control).experiments
    covered = [
        x
        for x in experiment.data.axis()
        for start, end in experiment.excluded_regions
        if start <= x <= end and x > 11
    ]
    assert covered == pytest.approx([50.0]), 'The interval leaves out the one point at 50 degrees.'


def test_a_scattering_length_is_read_in_fullprof_units(tmp_path):
    # FullProf gives a length in 10^-12 cm, which is 10 fm.
    control = _changed(tmp_path, ISOTOPE, {21: 'B11 0.70000 0.00000 0'})
    copyfile(ISOTOPE.with_suffix('.dat'), tmp_path / ISOTOPE.with_suffix('.dat').name)
    project = edi.Project.load(control)
    assert project.structures[0].scattering_lengths_fm['11B'] == pytest.approx(7)
