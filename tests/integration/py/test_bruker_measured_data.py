"""Bruker RAW (versions 1 to 4) and BRML observations through the public Python load routes.

Every expected value is worked out by hand from the numbers typed into the made-up files
(tests/fixtures/bruker_measured/files.py) and the format rules of xylib, GSAS-II, geddes and
openreadout: RAW holds counts, so the uncertainty is the square root of the count; BRML holds
counts times the absorber factor f, so it is the square root of y times f, and a scan whose
counting time changes from point to point is divided by that time.
"""

import math
import re
from pathlib import Path

import edi
import pytest

from tests.fixtures.bruker_measured.files import brml, raw_v1, raw_v2, raw_v3, raw_v4, write

# A saved project opens only with a structure; any committed one serves.
STRUCTURE = (
    Path(__file__).resolve().parents[3]
    / 'tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project/structures/lbco.edi'
)

XRAY = {
    'sample_form': 'powder',
    'beam_mode': 'constant wavelength',
    'radiation_probe': 'xray',
    'scattering_type': 'bragg',
}


def experiment(file):
    return edi.ExperimentFactory.from_data_path(name='powder', data_path=file, **XRAY)


def datasets(file):
    options = {key: value for key, value in XRAY.items() if key != 'sample_form'}
    return edi.ExperimentFactory.banks_from_data_path(name='powder', data_path=file, **options)


def rows(loaded):
    data = loaded.data
    return tuple(zip(data.axis(), data.intensity_meas, data.intensity_meas_su, strict=True))


def assert_rows(actual, expected):
    assert len(actual) == len(expected), 'Every measured step is present exactly once'
    for observed, reference in zip(actual, expected, strict=True):
        assert observed == pytest.approx(reference, rel=1e-9, abs=1e-12), (
            'The 2theta, intensity and uncertainty agree with the values typed into the file'
        )


def counted(start, step, counts):
    """Rows of a constant-step range of raw counts: sigma is the square root of the count."""
    return tuple((start + i * step, y, math.sqrt(y)) for i, y in enumerate(counts))


def wavelengths(loaded):
    instrument = loaded.instrument
    second = getattr(instrument, 'setup_wavelength_2', None)
    ratio = getattr(instrument, 'setup_wavelength_2_to_1_ratio', None)
    return (
        instrument.setup_wavelength.value,
        None if second is None else second.value,
        0 if ratio is None or ratio.value is None else ratio.value,
    )


def assert_doublet(loaded, alpha1, alpha2, ratio, rel=1e-9):
    first, second, share = wavelengths(loaded)
    assert first == pytest.approx(alpha1, rel=rel), 'Kalpha1 from the file is the wavelength'
    assert second == pytest.approx(alpha2, rel=rel), 'Kalpha2 from the file is the second line'
    assert share == pytest.approx(ratio, rel=rel), 'The Kalpha2/Kalpha1 ratio comes from the file'


def assert_single_line(loaded, alpha1):
    first, _, share = wavelengths(loaded)
    assert first == pytest.approx(alpha1, rel=1e-12), 'The one tube line is the wavelength'
    assert share == 0, 'A file with no second line gives no Kalpha2 contribution'


def refused(file, *patterns):
    """The load refuses, names the file and the Bruker format, and gives each reason."""
    with pytest.raises((ValueError, RuntimeError)) as caught:
        experiment(file)
    message = str(caught.value)
    assert file.name in message, f'The refusal names the file: {message}'
    reason = message.replace(str(file), '').replace(file.name, '')
    assert re.search(r'Bruker|BRML|RAW ?\d', reason), (
        f'The refusal names the Bruker format: {message}'
    )
    for pattern in patterns:
        assert re.search(pattern, reason, re.IGNORECASE), (
            f'The refusal gives its reason ({pattern}): {message}'
        )


# Version 1 holds f32 values: 10, 0.25, the counts and 2 s are exact in f32.
V1 = {'start': 10.0, 'step': 0.25, 'counts': [100, 81, 64, 49], 'time': 2.0}


def test_raw_v1_step_scan_keeps_counts(tmp_path):
    file = write(tmp_path, 'scan.raw', raw_v1([V1]))
    loaded = experiment(file)
    assert_rows(rows(loaded), ((10, 100, 10), (10.25, 81, 9), (10.5, 64, 8), (10.75, 49, 7)))
    first, _, _ = wavelengths(loaded)
    assert first == pytest.approx(1.5406, rel=1e-6), 'The f32 Kalpha1 of version 1 is read'


@pytest.mark.parametrize('repeat_magic', [True, False], ids=['repeated-magic', 'diffrac-at'])
def test_raw_v1_two_ranges_are_two_datasets_of_one_experiment(tmp_path, repeat_magic):
    second = {'start': 30.0, 'step': 0.5, 'counts': [400, 225, 144], 'time': 4.0}
    file = write(tmp_path, 'two.raw', raw_v1([V1, second], repeat_magic=repeat_magic))
    loaded = datasets(file)
    assert len(loaded) == 2, 'Each range of the file is one dataset, in file order'
    assert_rows(rows(loaded[0]), counted(10, 0.25, V1['counts']))
    assert_rows(rows(loaded[1]), ((30, 400, 20), (30.5, 225, 15), (31, 144, 12)))


def test_raw_v2_doublet_and_two_ranges(tmp_path):
    # 1.5 and 1.75 are exact in f32, so the doublet compares closely.
    ranges = [
        {'start': 20.0, 'step': 0.125, 'counts': [900, 784, 676], 'time': 1.5, 'kelvin': 298},
        {'start': 40.0, 'step': 0.0625, 'counts': [16, 25, 36, 49], 'time': 3.0},
    ]
    file = write(tmp_path, 'doublet.raw', raw_v2(ranges, alpha1=1.5, alpha2=1.75, ratio=0.5))
    loaded = datasets(file)
    assert len(loaded) == 2, 'The two ranges of a version 2 file are two datasets'
    assert_rows(rows(loaded[0]), ((20, 900, 30), (20.125, 784, 28), (20.25, 676, 26)))
    assert_rows(
        rows(loaded[1]), ((40, 16, 4), (40.0625, 25, 5), (40.125, 36, 6), (40.1875, 49, 7))
    )
    for dataset in loaded:
        assert_doublet(dataset, 1.5, 1.75, 0.5)


def test_raw_v3_constant_step_doublet(tmp_path):
    ranges = [{'start': 20.125, 'step': 0.0625, 'counts': [400, 361, 324], 'time': 0.5}]
    file = write(tmp_path, 'v3.raw', raw_v3(ranges, alpha1=1.78897, alpha2=1.79285, ratio=0.5))
    loaded = experiment(file)
    assert_rows(rows(loaded), ((20.125, 400, 20), (20.1875, 361, 19), (20.25, 324, 18)))
    assert_doublet(loaded, 1.78897, 1.79285, 0.5)


def test_raw_v3_variable_step_takes_each_measured_position(tmp_path):
    # Start and step would give 30, 30.5, 31, 31.5; the records hold other positions.
    ranges = [
        {
            'start': 30.0,
            'step': 0.5,
            'counts': [100, 121, 144, 169],
            'positions': [30.0, 30.5, 31.25, 32.0],
        }
    ]
    file = write(tmp_path, 'variable.raw', raw_v3(ranges))
    assert_rows(
        rows(experiment(file)),
        ((30, 100, 10), (30.5, 121, 11), (31.25, 144, 12), (32, 169, 13)),
    )


def test_raw_v3_three_ranges_with_their_own_times(tmp_path):
    ranges = [
        {'start': 10.0, 'step': 0.5, 'counts': [4, 9], 'time': 0.1},
        {'start': 20.0, 'step': 0.25, 'counts': [16, 25], 'time': 0.2},
        {'start': 30.0, 'step': 0.125, 'counts': [36, 49], 'time': 0.1},
    ]
    loaded = datasets(write(tmp_path, 'three.raw', raw_v3(ranges)))
    assert len(loaded) == 3, 'Each of the three ranges is one dataset'
    expected = (
        ((10, 4, 2), (10.5, 9, 3)),
        ((20, 16, 4), (20.25, 25, 5)),
        ((30, 36, 6), (30.125, 49, 7)),
    )
    for dataset, reference in zip(loaded, expected, strict=True):
        assert_rows(rows(dataset), reference)


def test_raw_v4_single_wavelength(tmp_path):
    ranges = [{'start': 5.0, 'step': 0.03125, 'counts': [256, 289, 324], 'time': 96.0}]
    file = write(tmp_path, 'mo.raw', raw_v4(ranges, alpha1=0.70932, alpha2=0, ratio=0, anode='Mo'))
    loaded = experiment(file)
    assert_rows(rows(loaded), ((5, 256, 16), (5.03125, 289, 17), (5.0625, 324, 18)))
    assert_single_line(loaded, 0.70932)


def test_raw_v4_doublet_and_two_ranges(tmp_path):
    ranges = [
        {'start': 15.0, 'step': 0.25, 'counts': [1, 4, 9]},
        {'start': 60.0, 'step': 0.5, 'counts': [10000, 9801], 'scan': 'Unlocked Coupled'},
    ]
    file = write(tmp_path, 'pair.raw', raw_v4(ranges, alpha1=1.540598, alpha2=1.544426, ratio=0.5))
    loaded = datasets(file)
    assert len(loaded) == 2, 'The two ranges of a version 4 file are two datasets'
    assert_rows(rows(loaded[0]), ((15, 1, 1), (15.25, 4, 2), (15.5, 9, 3)))
    assert_rows(rows(loaded[1]), ((60, 10000, 100), (60.5, 9801, 99)))
    for dataset in loaded:
        assert_doublet(dataset, 1.540598, 1.544426, 0.5)


def test_bruker_raw_is_recognised_by_its_contents_not_its_name(tmp_path):
    ranges = [{'start': 20.125, 'step': 0.0625, 'counts': [400, 361, 324]}]
    file = write(tmp_path, 'measured.any', raw_v3(ranges))
    assert_rows(rows(experiment(file)), ((20.125, 400, 20), (20.1875, 361, 19), (20.25, 324, 18)))


@pytest.mark.parametrize(
    ('name', 'contents'),
    [
        ('v1.raw', raw_v1([{**V1, 'points': 7}])),
        ('v2.raw', raw_v2([{'start': 20.0, 'step': 0.125, 'counts': [9, 16], 'points': 7}])),
        ('v3.raw', raw_v3([{'start': 20.0, 'step': 0.125, 'counts': [9, 16], 'points': 7}])),
        ('v4.raw', raw_v4([{'start': 20.0, 'step': 0.125, 'counts': [9, 16], 'points': 7}])),
    ],
    ids=['v1', 'v2', 'v3', 'v4'],
)
def test_truncated_raw_is_refused(tmp_path, name, contents):
    refused(write(tmp_path, name, contents), r'truncat|\b7\b')


def test_raw_with_an_unknown_version_names_it(tmp_path):
    contents = raw_v3([{'start': 20.0, 'step': 0.125, 'counts': [9, 16]}], magic='RAW5.00')
    refused(write(tmp_path, 'future.raw', contents), r'5\.00|RAW5')


@pytest.mark.parametrize(
    'contents',
    [
        b'RAW_1.06Powder\x00\x00' + bytes(range(256)) * 4,
        bytes(range(256)) * 8,
    ],
    ids=['another-vendor', 'binary'],
)
def test_raw_that_no_known_reader_recognises_stays_refused(tmp_path, contents):
    file = write(tmp_path, 'instrument.raw', contents)
    with pytest.raises((ValueError, RuntimeError)) as caught:
        experiment(file)
    assert file.name in str(caught.value), 'An unrecognised .raw file is refused by name'


def test_raw_holding_processed_values_is_refused(tmp_path):
    # DIFFRAC.EVA writes background-subtracted values: not counts, so no sqrt rule applies.
    ranges = [{'start': 20.0, 'step': 0.125, 'counts': [12.5, 16]}]
    refused(write(tmp_path, 'bad.raw', raw_v3(ranges)), r'count|whole|integer|processed')


def test_raw_v3_record_size_disagreeing_with_its_mask_is_refused(tmp_path):
    ranges = [{'start': 20.0, 'step': 0.125, 'counts': [9, 16], 'record': 12}]
    refused(write(tmp_path, 'bad.raw', raw_v3(ranges)), r'record|size')


@pytest.mark.parametrize(
    ('name', 'contents'),
    [
        (
            'v3-scan.raw',
            raw_v3([{'start': 20.0, 'step': 0.125, 'counts': [9, 16], 'scan_type': 5}]),
        ),
        (
            'v4-scan.raw',
            raw_v4([{'start': 20.0, 'step': 0.125, 'counts': [9, 16], 'scan': 'Rocking Curve'}]),
        ),
    ],
    ids=['v3', 'v4'],
)
def test_scan_that_does_not_move_two_theta_is_refused(tmp_path, name, contents):
    refused(write(tmp_path, name, contents), r'scan')


# BRML: x from each Datum's TwoTheta column; values are counts times the absorber factor.
BRML_X = [40.0, 40.5, 41.25]


def test_brml_counts_with_absorber_and_constant_time(tmp_path):
    scan = {
        'two_theta': BRML_X,
        'times': [2.0, 2.0, 2.0],
        'factors': [1, 4, 1],
        'values': [100, 256, 36],
    }
    loaded = experiment(write(tmp_path, 'absorber.brml', brml([scan])))
    # sigma = sqrt(y * f): 10, sqrt(1024) = 32, 6.
    assert_rows(rows(loaded), ((40, 100, 10), (40.5, 256, 32), (41.25, 36, 6)))


def test_brml_counts_without_counting_time(tmp_path):
    scan = {'two_theta': BRML_X, 'values': [81, 64, 49]}
    loaded = experiment(write(tmp_path, 'plain.brml', brml([scan])))
    assert_rows(rows(loaded), ((40, 81, 9), (40.5, 64, 8), (41.25, 49, 7)))


def test_brml_counting_time_that_changes_gives_counts_per_second(tmp_path):
    scan = {'two_theta': BRML_X, 'times': [1.0, 2.0, 4.0], 'values': [100, 200, 400]}
    loaded = experiment(write(tmp_path, 'rate.brml', brml([scan])))
    # y/t = 100 each; sigma = sqrt(y)/t = 10, sqrt(200)/2, 20/4.
    assert_rows(rows(loaded), ((40, 100, 10), (40.5, 100, math.sqrt(200) / 2), (41.25, 100, 5)))


def test_brml_reads_only_the_measured_route_and_the_tube_doublet(tmp_path):
    decoy = {'two_theta': [1.0, 2.0, 3.0], 'values': [7, 7, 7]}
    scan = {'two_theta': BRML_X, 'values': [81, 64, 49], 'decoy': decoy}
    file = write(tmp_path, 'routes.brml', brml([scan], alpha1=1.78897, alpha2=1.79285, ratio=0.5))
    loaded = experiment(file)
    assert_rows(rows(loaded), ((40, 81, 9), (40.5, 64, 8), (41.25, 49, 7)))
    assert_doublet(loaded, 1.78897, 1.79285, 0.5)


def test_brml_two_scans_are_two_datasets_of_one_experiment(tmp_path):
    first = {'two_theta': BRML_X, 'values': [81, 64, 49]}
    second = {'two_theta': [70.0, 70.25], 'values': [25, 16]}
    loaded = datasets(write(tmp_path, 'pair.brml', brml([first, second])))
    assert len(loaded) == 2, 'Each listed RawData member is one dataset, in listed order'
    assert_rows(rows(loaded[0]), ((40, 81, 9), (40.5, 64, 8), (41.25, 49, 7)))
    assert_rows(rows(loaded[1]), ((70, 25, 5), (70.25, 16, 4)))


@pytest.mark.parametrize(
    'archive',
    [
        brml(
            [
                {'two_theta': BRML_X, 'values': [1, 4, 9]},
                {'two_theta': BRML_X, 'values': [1, 4, 9]},
            ],
            members=['Experiment0/RawData0.xml'],
        ),
        brml([{'two_theta': BRML_X, 'values': [1, 4, 9]}], container=False),
    ],
    ids=['listed-member-missing', 'no-data-container'],
)
def test_brml_missing_its_data_part_is_refused(tmp_path, archive):
    refused(write(tmp_path, 'bad.brml', archive), r'RawData|DataContainer|missing')


@pytest.mark.parametrize(
    ('scan', 'reason'),
    [
        ({'two_theta': BRML_X, 'values': [1, 4, 9], 'points': 5}, r'truncat|\b5\b'),
        (
            {'two_theta': BRML_X, 'values': [1, 4, 9], 'size': (2, 1)},
            r'frame|detector|size',
        ),
        ({'two_theta': BRML_X, 'values': [1, 4, 9], 'axis': 'Chi'}, r'TwoTheta|2.?theta'),
        (
            {'two_theta': BRML_X, 'values': [1, 4.5, 9], 'factors': [1, 1, 1]},
            r'count|whole|integer',
        ),
    ],
    ids=['truncated', 'detector-frame', 'no-two-theta', 'not-whole-counts'],
)
def test_brml_scans_that_cannot_be_read_are_refused(tmp_path, scan, reason):
    refused(write(tmp_path, 'bad.brml', brml([scan])), reason)


@pytest.mark.parametrize('kind', ['raw', 'brml'])
def test_bruker_data_are_copied_into_the_project(tmp_path, kind):
    if kind == 'raw':
        contents = raw_v3([{'start': 20.125, 'step': 0.0625, 'counts': [400, 361, 324]}])
        expected = ((20.125, 400, 20), (20.1875, 361, 19), (20.25, 324, 18))
    else:
        contents = brml([{'two_theta': BRML_X, 'values': [81, 64, 49]}])
        expected = ((40, 81, 9), (40.5, 64, 8), (41.25, 49, 7))
    file = write(tmp_path, f'source.{kind}', contents)
    project = edi.Project(name='bruker')
    project.structures.add(edi.StructureFactory.from_cif_path(STRUCTURE))
    project.experiments.add_from_data_path(name='lab', data_path=file, **XRAY)
    folder = tmp_path / 'saved'
    project.save_as(folder)
    file.unlink()
    assert_rows(rows(edi.Project.load(folder).experiments['lab']), expected)


def test_refused_bruker_file_leaves_the_project_unchanged(tmp_path):
    project = edi.Project(name='bruker-refusal')
    original = tmp_path / 'original.xye'
    original.write_text('20 100 10\n20.25 81 9\n20.5 64 8\n', encoding='ascii')
    project.experiments.add_from_data_path(name='original', data_path=original, **XRAY)
    before = rows(project.experiments['original'])
    file = write(
        tmp_path,
        'future.raw',
        raw_v3([{'start': 1.0, 'step': 1.0, 'counts': [1]}], magic='RAW5.00'),
    )
    with pytest.raises((ValueError, RuntimeError)):
        project.experiments.add_from_data_path(name='rejected', data_path=file, **XRAY)
    assert list(project.experiments.names) == ['original'], (
        'A refused Bruker file adds no experiment'
    )
    assert rows(project.experiments['original']) == before, (
        'A refused Bruker file leaves the existing measurements as they were'
    )
