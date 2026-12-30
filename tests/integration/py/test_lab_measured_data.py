"""PANalytical, Rigaku, STOE and ILL powder files through the public Python load routes.

Every expected value is worked out by hand from the numbers typed into the made-up files
(tests/fixtures/lab_measured/files.py) and the format rules of the vendor schemas, GSAS-II,
xylib, Profex, openreadout and WinPLOTR's FullProf data formats:

- XRDML 1.x holds counts times the beam attenuation factor a, so sigma = sqrt(y a); 2.x holds
  the counts c as received, so y = c a and sigma = a sqrt(c). Counting times that differ from
  point to point divide y and sigma, giving counts per second.
- RAS and RASX in counts give sigma = sqrt(y); in cps, sigma = sqrt(y / t), with t the time per
  point from the scan step and speed.
- STOE RAW holds i32 counts, sigma = sqrt(y).
- ILL pairs of detector count w and intensity y give sigma = sqrt(y / w) (Ins=3, and Ins=6 with
  equal monitors); Ins=5 gives sigma = sqrt(y) with equal monitors, or the listed values.
"""

import math
import re
from pathlib import Path

import edi
import pytest
from edi.verification import restrict_to_included

from tests.fixtures.lab_measured.files import (
    ill_ins3,
    ill_ins5,
    ill_ins6,
    ras,
    rasx,
    stoe_raw,
    write,
    xrdml,
)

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
NEUTRON = {**XRAY, 'radiation_probe': 'neutron'}

FORMAT_NAMES = {
    'xrdml': r'PANalytical|XRDML',
    'rigaku': r'Rigaku|RASX?\b',
    'stoe': r'STOE',
    'ill': r'ILL|FullProf|Ins ?= ?[356]',
}


def experiment(file, kind=XRAY):
    return edi.ExperimentFactory.from_data_path(name='powder', data_path=file, **kind)


def datasets(file, kind=XRAY):
    options = {key: value for key, value in kind.items() if key != 'sample_form'}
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


def assert_lines(loaded, alpha1, alpha2, ratio=None):
    first, second, share = wavelengths(loaded)
    assert first == pytest.approx(alpha1, rel=1e-9), 'Kalpha1 from the file is the wavelength'
    assert second == pytest.approx(alpha2, rel=1e-9), 'Kalpha2 from the file is the second line'
    if ratio is not None:
        assert share == pytest.approx(ratio, rel=1e-9), (
            'The Kalpha2/Kalpha1 ratio comes from the file'
        )


def refused(file, maker, *patterns, kind=XRAY):
    """The load refuses, names the file and the format, and gives each reason."""
    with pytest.raises((ValueError, RuntimeError)) as caught:
        experiment(file, kind)
    message = str(caught.value)
    assert file.name in message, f'The refusal names the file: {message}'
    reason = message.replace(str(file), '').replace(file.name, '')
    assert re.search(FORMAT_NAMES[maker], reason), f'The refusal names the format: {message}'
    for pattern in patterns:
        assert re.search(pattern, reason, re.IGNORECASE), (
            f'The refusal gives its reason ({pattern}): {message}'
        )


# XRDML ---------------------------------------------------------------------------------------

STEP = {'start': 10.0, 'end': 10.75, 'values': [100, 81, 64, 49], 'time': 2.0}


@pytest.mark.parametrize('version', ['1.0', '1.5', '1.7'])
def test_xrdml_1x_step_scan_keeps_counts_and_reads_the_tube_lines(tmp_path, version):
    measurement = {'scans': [STEP], 'alpha1': 1.540598, 'alpha2': 1.544426, 'ratio': 0.48}
    loaded = experiment(write(tmp_path, 'scan.xrdml', xrdml([measurement], version=version)))
    # step = (10.75 - 10) / (4 - 1) = 0.25
    assert_rows(rows(loaded), counted(10, 0.25, STEP['values']))
    assert_lines(loaded, 1.540598, 1.544426, 0.48)


def test_only_supplied_zero_uncertainty_proposes_an_exclusion(tmp_path):
    scan = {**STEP, 'values': [100, 0, 64, 49]}
    derived = experiment(write(tmp_path, 'derived.xrdml', xrdml([{'scans': [scan]}])))
    supplied = experiment(
        write(tmp_path, 'supplied.xye', '10 100 10\n10.25 0 0\n10.5 64 8\n10.75 49 7\n')
    )
    assert_rows(
        [row for row in rows(derived) if row[0] != 10.25],
        [(10, 100, 10), (10.5, 64, 8), (10.75, 49, 7)],
    )
    assert tuple(supplied.unmeasured_regions) == ((10.25, 10.25),), (
        'The same zero count with a supplied zero uncertainty does propose a singleton'
    )
    assert tuple(derived.unmeasured_regions) == (), (
        'An uncertainty derived from that measured zero never proposes an unmeasured interval'
    )
    assert not supplied.excluded_regions and not derived.excluded_regions, (
        'A supplied zero creates a derived run without writing a user region'
    )
    assert restrict_to_included(supplied, supplied.data.axis()).tolist() == [10, 10.5, 10.75], (
        'Only the row with explicit zero uncertainty is omitted from the admitted fit population'
    )


@pytest.mark.parametrize('version', ['2.0', '2.1', '2.3'])
def test_xrdml_2x_counts_without_attenuation_are_the_intensities(tmp_path, version):
    loaded = experiment(write(tmp_path, 'scan.xrdml', xrdml([{'scans': [STEP]}], version=version)))
    assert_rows(rows(loaded), counted(10, 0.25, STEP['values']))


def test_xrdml_1x_common_attenuation_widens_the_uncertainty(tmp_path):
    scan = {'start': 20.0, 'end': 20.5, 'values': [400, 324], 'factor': 4}
    loaded = experiment(write(tmp_path, 'att.xrdml', xrdml([{'scans': [scan]}])))
    # y as stored; sigma = sqrt(400 * 4) = 40 and sqrt(324 * 4) = 36.
    assert_rows(rows(loaded), ((20, 400, 40), (20.5, 324, 36)))


def test_xrdml_1x_per_point_attenuation(tmp_path):
    scan = {'start': 20.0, 'end': 21.0, 'values': [100, 400, 900], 'factors': [1, 4, 9]}
    loaded = experiment(write(tmp_path, 'att.xrdml', xrdml([{'scans': [scan]}], version='1.6')))
    # sigma = sqrt(100), sqrt(1600), sqrt(8100)
    assert_rows(rows(loaded), ((20, 100, 10), (20.5, 400, 40), (21, 900, 90)))


@pytest.mark.parametrize(
    ('attenuation', 'expected'),
    [
        # y = c a, sigma = a sqrt(c): 100 * 1, 49 * 188 = 9212; 1 * 10, 188 * 7 = 1316.
        ({'factors': [1, 188], 'values': [100, 49]}, ((30, 100, 10), (30.5, 9212, 1316))),
        # 25 * 3 = 75, 36 * 3 = 108; 3 * 5 = 15, 3 * 6 = 18.
        ({'factor': 3, 'values': [25, 36]}, ((30, 75, 15), (30.5, 108, 18))),
    ],
    ids=['per-point', 'common'],
)
def test_xrdml_2x_counts_are_multiplied_by_the_attenuation(tmp_path, attenuation, expected):
    scan = {'start': 30.0, 'end': 30.5, **attenuation}
    loaded = experiment(write(tmp_path, 'att.xrdml', xrdml([{'scans': [scan]}], version='2.1')))
    assert_rows(rows(loaded), expected)


def test_xrdml_counting_times_that_change_give_counts_per_second(tmp_path):
    scan = {'start': 40.0, 'end': 41.0, 'values': [100, 400, 1600], 'times': [1, 2, 4]}
    loaded = experiment(write(tmp_path, 'rate.xrdml', xrdml([{'scans': [scan]}])))
    # y / t = 100, 200, 400; sigma = sqrt(y) / t = 10, 20 / 2, 40 / 4.
    assert_rows(rows(loaded), ((40, 100, 10), (40.5, 200, 10), (41, 400, 10)))


def test_xrdml_equal_per_point_times_keep_counts(tmp_path):
    scan = {'start': 40.0, 'end': 41.0, 'values': [100, 81, 64], 'times': [2, 2, 2]}
    loaded = experiment(write(tmp_path, 'same.xrdml', xrdml([{'scans': [scan]}])))
    assert_rows(rows(loaded), counted(40, 0.5, [100, 81, 64]))


def test_xrdml_listed_positions_give_a_variable_step(tmp_path):
    scan = {'positions': [10.0, 10.1, 10.3, 10.6], 'values': [1, 4, 9, 16]}
    loaded = experiment(write(tmp_path, 'list.xrdml', xrdml([{'scans': [scan]}])))
    assert_rows(rows(loaded), ((10, 1, 1), (10.1, 4, 2), (10.3, 9, 3), (10.6, 16, 4)))


def test_xrdml_every_scan_of_every_measurement_is_a_dataset(tmp_path):
    second = {'start': 50.0, 'end': 50.25, 'values': [25, 16]}
    cobalt = {'start': 60.0, 'end': 60.5, 'values': [9, 4]}
    measurements = [
        {'scans': [STEP, second]},
        {'scans': [cobalt], 'alpha1': 1.78897, 'alpha2': 1.79285, 'ratio': 0.5, 'anode': 'Co'},
    ]
    loaded = datasets(write(tmp_path, 'three.xrdml', xrdml(measurements, version='1.5')))
    assert len(loaded) == 3, 'Each scan of each measurement is one dataset, in file order'
    assert_rows(rows(loaded[0]), counted(10, 0.25, STEP['values']))
    assert_rows(rows(loaded[1]), ((50, 25, 5), (50.25, 16, 4)))
    assert_rows(rows(loaded[2]), ((60, 9, 3), (60.5, 4, 2)))
    assert_lines(loaded[0], 1.540598, 1.544426, 0.5)
    assert_lines(loaded[2], 1.78897, 1.79285, 0.5)


@pytest.mark.parametrize('axis', ['2Theta', 'Gonio', '2Theta-Omega', 'Omega-2Theta'])
def test_xrdml_scans_that_move_two_theta_load(tmp_path, axis):
    scan = {**STEP, 'axis': axis}
    loaded = experiment(write(tmp_path, 'axis.xrdml', xrdml([{'scans': [scan]}])))
    assert_rows(rows(loaded), counted(10, 0.25, STEP['values']))


@pytest.mark.parametrize('axis', ['Omega', 'Phi', 'Chi'])
def test_xrdml_scan_of_another_axis_is_refused_by_name(tmp_path, axis):
    file = write(tmp_path, 'rocking.xrdml', xrdml([{'scans': [{**STEP, 'axis': axis}]}]))
    refused(file, 'xrdml', rf'\b{axis}\b')


def test_xrdml_area_measurement_is_refused(tmp_path):
    measurement = {'scans': [STEP, STEP], 'measurement_type': 'Area measurement'}
    refused(write(tmp_path, 'mesh.xrdml', xrdml([measurement])), 'xrdml', r'Area')


def test_xrdml_2x_divergence_correction_is_refused(tmp_path):
    scan = {**STEP, 'divergence': 1.5}
    file = write(tmp_path, 'div.xrdml', xrdml([{'scans': [scan]}], version='2.1'))
    refused(file, 'xrdml', r'divergence')


def test_xrdml_unknown_version_names_it(tmp_path):
    file = write(tmp_path, 'future.xrdml', xrdml([{'scans': [STEP]}], version='3.0'))
    refused(file, 'xrdml', r'3\.0')


@pytest.mark.parametrize(
    ('scan', 'reason'),
    [
        ({'positions': [10.0, 10.1, 10.3], 'values': [1, 4, 9, 16]}, r'position|\b3\b|\b4\b'),
        ({**STEP, 'times': [1, 2]}, r'tim|\b2\b|\b4\b'),
        ({**STEP, 'factors': [1, 1, 1]}, r'attenuat|factor|\b3\b|\b4\b'),
    ],
    ids=['positions', 'times', 'factors'],
)
def test_xrdml_list_that_does_not_match_the_intensities_is_refused(tmp_path, scan, reason):
    refused(write(tmp_path, 'bad.xrdml', xrdml([{'scans': [scan]}])), 'xrdml', reason)


def test_damaged_xrdml_is_refused(tmp_path):
    contents = xrdml([{'scans': [STEP]}])
    refused(write(tmp_path, 'cut.xrdml', contents[: len(contents) // 2]), 'xrdml')


def test_xrdml_of_another_root_is_refused(tmp_path):
    contents = xrdml([{'scans': [STEP]}], root='xrdAreaMeasurements')
    refused(write(tmp_path, 'other.xrdml', contents), 'xrdml')


# Rigaku RAS and RASX -------------------------------------------------------------------------

RAS_COUNTS = [(20.0, 400), (20.02, 361), (20.04, 324)]


def test_ras_counts_and_tube_lines(tmp_path):
    loaded = experiment(write(tmp_path, 'scan.ras', ras([{'rows': RAS_COUNTS}])))
    assert_rows(rows(loaded), ((20, 400, 20), (20.02, 361, 19), (20.04, 324, 18)))
    assert_lines(loaded, 1.540593, 1.544414)


def test_ras_cps_of_a_continuous_scan_uses_the_time_per_step(tmp_path):
    # t = step * 60 / speed = 0.02 * 60 / 2 = 0.6 s; sigma = sqrt(y / t).
    scan = {'rows': [(20.0, 100), (20.02, 60)], 'header': {'MEAS_SCAN_UNIT_Y': 'cps'}}
    loaded = experiment(write(tmp_path, 'cps.ras', ras([scan])))
    assert_rows(rows(loaded), ((20, 100, math.sqrt(100 / 0.6)), (20.02, 60, 10)))


def test_ras_cps_of_a_step_scan_uses_the_dwell_time(tmp_path):
    header = {
        'MEAS_SCAN_UNIT_Y': 'cps',
        'MEAS_SCAN_SPEED': '4.0000',
        'MEAS_SCAN_SPEED_UNIT': 'sec',
    }
    header['MEAS_SCAN_MODE'] = 'STEP'
    scan = {'rows': [(20.0, 25), (20.02, 100)], 'header': header}
    loaded = experiment(write(tmp_path, 'step.ras', ras([scan])))
    # t = 4 s: sigma = sqrt(25 / 4) = 2.5 and sqrt(100 / 4) = 5.
    assert_rows(rows(loaded), ((20, 25, 2.5), (20.02, 100, 5)))


def test_ras_two_scans_are_two_datasets(tmp_path):
    second = {'rows': [(50.0, 49), (50.02, 36)]}
    loaded = datasets(write(tmp_path, 'two.ras', ras([{'rows': RAS_COUNTS}, second])))
    assert len(loaded) == 2, 'Each RAS header block is one dataset, in file order'
    assert_rows(rows(loaded[0]), ((20, 400, 20), (20.02, 361, 19), (20.04, 324, 18)))
    assert_rows(rows(loaded[1]), ((50, 49, 7), (50.02, 36, 6)))


@pytest.mark.parametrize(
    ('header', 'reason'),
    [
        ({'MEAS_SCAN_AXIS_X': 'Omega'}, r'\bOmega\b'),
        ({'MEAS_SCAN_UNIT_X': 'mm'}, r'\bmm\b|\bdeg'),
        ({'MEAS_DATA_COUNT': '5'}, r'truncat|\b5\b'),
    ],
    ids=['omega-axis', 'not-degrees', 'truncated'],
)
def test_ras_scans_that_cannot_be_read_are_refused(tmp_path, header, reason):
    file = write(tmp_path, 'bad.ras', ras([{'rows': RAS_COUNTS, 'header': header}]))
    refused(file, 'rigaku', reason)


def test_ras_attenuator_column_other_than_one_is_refused(tmp_path):
    scan = {'rows': [(20.0, 400, 1), (20.02, 361, 10)]}
    refused(write(tmp_path, 'att.ras', ras([scan])), 'rigaku', r'attenuat|factor|column')


def test_ras_without_its_first_line_is_refused(tmp_path):
    contents = ras([{'rows': RAS_COUNTS}]).replace(b'*RAS_DATA_START\r\n', b'', 1)
    refused(write(tmp_path, 'headless.ras', contents), 'rigaku')


def test_rasx_counts_and_tube_lines(tmp_path):
    loaded = experiment(write(tmp_path, 'scan.rasx', rasx([{'rows': RAS_COUNTS}])))
    assert_rows(rows(loaded), ((20, 400, 20), (20.02, 361, 19), (20.04, 324, 18)))
    assert_lines(loaded, 1.540593, 1.544414)


def test_rasx_cps_uses_the_time_per_step(tmp_path):
    scan = {'rows': [(20.0, 100), (20.02, 60)], 'scan': {'IntensityUnit': 'cps'}}
    loaded = experiment(write(tmp_path, 'cps.rasx', rasx([scan])))
    assert_rows(rows(loaded), ((20, 100, math.sqrt(100 / 0.6)), (20.02, 60, 10)))


def test_rasx_data_parts_are_datasets_in_numeric_order(tmp_path):
    scans = [{'rows': [(10.0, 1)]}, {'rows': [(30.0, 9)]}, {'rows': [(20.0, 4)]}]
    # Written as Data0, Data10, Data2: the text order; the numeric order is 0, 2, 10.
    loaded = datasets(write(tmp_path, 'many.rasx', rasx(scans, numbers=[0, 10, 2])))
    assert len(loaded) == 3, 'Each Data part is one dataset'
    # The Data parts are read in the numeric order of their number.
    for item, expected in zip(loaded, (((10, 1, 1),), ((20, 4, 2),), ((30, 9, 3),)), strict=True):
        assert_rows(rows(item), expected)


def test_rasx_missing_its_profile_is_refused(tmp_path):
    archive = rasx([{'rows': RAS_COUNTS}], drop=('Data0/Profile0.txt',))
    refused(write(tmp_path, 'bad.rasx', archive), 'rigaku', r'Profile|missing')


def test_rasx_omega_scan_is_refused(tmp_path):
    archive = rasx([{'rows': RAS_COUNTS, 'scan': {'AxisName': 'Omega'}}])
    refused(write(tmp_path, 'omega.rasx', archive), 'rigaku', r'\bOmega\b')


@pytest.mark.parametrize('layout', ['ras', 'rasx'])
@pytest.mark.parametrize('wave', ['Ka', 'Ka1'])
def test_rigaku_wave_type_decides_the_second_line(tmp_path, layout, wave):
    # The real files state the beam: MEAS_COND_XG_WAVE_TYPE in RAS, XrayGenerator/WaveType in
    # RASX, Ka (both lines) or Ka1 (a monochromated beam). Neither states a Kalpha2 share.
    if layout == 'ras':
        contents = ras([{'rows': RAS_COUNTS, 'header': {'MEAS_COND_XG_WAVE_TYPE': wave}}])
    else:
        contents = rasx([{'rows': RAS_COUNTS, 'wave_type': wave}])
    loaded = experiment(write(tmp_path, f'beam.{layout}', contents))
    first, second, share = wavelengths(loaded)
    assert first == pytest.approx(1.540593, rel=1e-9), 'Kalpha1 from the file is the wavelength'
    if wave == 'Ka1':
        assert share == 0, 'A Ka1 beam gives no Kalpha2 contribution'
    else:
        assert second == pytest.approx(1.544414, rel=1e-9), (
            'Kalpha2 from the file is the second line'
        )
        assert share > 0, 'A Ka beam carries its Kalpha2 line'


@pytest.mark.parametrize('layout', ['ras', 'rasx'])
def test_rigaku_values_that_are_not_whole_keep_the_square_root_estimate(tmp_path, layout):
    # HyPix files store values that are not whole counts (the first of a real powder scan:
    # 170.554, 170.542, 150.786). They load as given, with sigma = sqrt(y) as the usual
    # estimate, not a counting statistic.
    values = [(20.0, 170.554), (20.02, 170.542), (20.04, 150.786)]
    contents = ras([{'rows': values}]) if layout == 'ras' else rasx([{'rows': values}])
    loaded = experiment(write(tmp_path, f'hypix.{layout}', contents))
    assert_rows(rows(loaded), tuple((x, y, math.sqrt(y)) for x, y in values))


# Axis keys as a real RAS file writes them: the _INTERNAL name, then the name, then the position.
def _ras_axes(omega):
    return {
        'MEAS_COND_AXIS_NAME_INTERNAL-3': 'Omega',
        'MEAS_COND_AXIS_NAME_INTERNAL-4': 'TwoThetaTheta',
        'MEAS_COND_AXIS_NAME-3': 'Omega',
        'MEAS_COND_AXIS_NAME-4': 'TwoThetaTheta',
        'MEAS_COND_AXIS_POSITION-3': omega,
        'MEAS_COND_AXIS_POSITION-4': '36.1024',
    }


def test_ras_map_with_internal_axis_keys_is_refused(tmp_path):
    scans = [
        {'rows': RAS_COUNTS, 'header': _ras_axes(f'{18.0512 + k * 0.5:.4f}')} for k in range(3)
    ]
    refused(write(tmp_path, 'map.ras', ras(scans)), 'rigaku', r'map|Omega|reciprocal')


def test_ras_scans_at_the_same_fixed_axes_stay_datasets(tmp_path):
    scans = [{'rows': RAS_COUNTS, 'header': _ras_axes('18.0512')} for _ in range(2)]
    loaded = datasets(write(tmp_path, 'repeat.ras', ras(scans)))
    assert len(loaded) == 2, 'Repeated 2theta scans at the same omega, chi and phi are datasets'
    for item in loaded:
        assert_rows(rows(item), ((20, 400, 20), (20.02, 361, 19), (20.04, 324, 18)))


def test_damaged_rasx_is_refused(tmp_path):
    archive = rasx([{'rows': RAS_COUNTS}])
    refused(write(tmp_path, 'cut.rasx', archive[: len(archive) // 2]), 'rigaku')


# STOE RAW ------------------------------------------------------------------------------------

STOE_COUNTS = [(i % 20 + 1) ** 2 for i in range(128)]


def stoe_rows():
    return counted(10.0, 0.25, STOE_COUNTS)


@pytest.mark.parametrize('name', ['scan.raw', 'measured.any'])
def test_stoe_raw_is_recognised_by_its_contents(tmp_path, name):
    loaded = experiment(write(tmp_path, name, stoe_raw(10.0, 0.25, STOE_COUNTS)))
    # 128 points from 10 in steps of 0.25, ending at 41.75.
    assert_rows(rows(loaded), stoe_rows())
    # The readers' wavelength place is unconfirmed (a real file gives no anode's lines there).
    assert not wavelengths(loaded)[0], 'A STOE file sets no wavelength; the user gives it'


def test_stoe_raw_of_another_version_names_it(tmp_path):
    contents = stoe_raw(10.0, 0.25, STOE_COUNTS, magic=b'RAW_1.07Powdat')
    refused(write(tmp_path, 'future.raw', contents), 'stoe', r'1\.07')


def test_stoe_raw_whose_end_disagrees_is_refused(tmp_path):
    contents = stoe_raw(10.0, 0.25, STOE_COUNTS, end=50.0)
    refused(write(tmp_path, 'bad.raw', contents), 'stoe', r'end|step|point')


def test_truncated_stoe_raw_is_refused(tmp_path):
    contents = stoe_raw(10.0, 0.25, STOE_COUNTS)
    refused(write(tmp_path, 'cut.raw', contents[:-256]), 'stoe', r'truncat|short|point|block')


# ILL -----------------------------------------------------------------------------------------

# w cycles through 1, 2, 4 and y = w (i + 3)^2, so sigma = sqrt(y / w) = i + 3.
ILL_PAIRS = [((1, 2, 4)[i % 3], (1, 2, 4)[i % 3] * (i + 3) ** 2) for i in range(14)]


def ill_rows(start, step):
    return tuple((start + i * step, y, i + 3) for i, (_, y) in enumerate(ILL_PAIRS))


def test_ill_ins3_weighted_counts(tmp_path):
    loaded = experiment(write(tmp_path, 'd1b.dat', ill_ins3(10.0, 0.2, ILL_PAIRS)), NEUTRON)
    assert_rows(rows(loaded), ill_rows(10.0, 0.2))


def test_ill_ins6_weighted_counts(tmp_path):
    loaded = experiment(write(tmp_path, 'd2b.dat', ill_ins6(5.0, 0.05, ILL_PAIRS)), NEUTRON)
    assert_rows(rows(loaded), ill_rows(5.0, 0.05))


def test_ill_ins5_values_with_equal_monitors(tmp_path):
    values = [float((i + 3) ** 2) for i in range(12)]
    loaded = experiment(write(tmp_path, 'd1a5.dat', ill_ins5(-10.0, 0.1, values)), NEUTRON)
    assert_rows(rows(loaded), tuple((-10 + i * 0.1, y, i + 3) for i, y in enumerate(values)))


def test_ill_ins5_listed_uncertainties(tmp_path):
    values = [100.0 + 10 * i for i in range(12)]
    sigmas = [2.5 + 0.5 * i for i in range(12)]
    file = write(tmp_path, 'd1a5.dat', ill_ins5(20.0, 0.05, values, sigmas=sigmas))
    loaded = experiment(file, NEUTRON)
    assert_rows(
        rows(loaded), tuple(zip([20 + i * 0.05 for i in range(12)], values, sigmas, strict=True))
    )


# Monitors 12000 and 3000: c = 4 by the linear ratio (ADR-0141 point 19, after FullProf's own fit
# of maghem.dat), 16 by WinPLOTR's square. The intensities are kept as given.
def test_ill_ins6_unequal_monitors_scale_the_uncertainty_by_their_ratio(tmp_path):
    pairs = [(1, 100), (4, 81), (2, 50)]
    file = write(tmp_path, 'd2b.dat', ill_ins6(5.0, 0.05, pairs, monitors=(12000.0, 3000.0)))
    # sigma = sqrt(y c / w): sqrt(400), sqrt(81), sqrt(100); the square would give 40, 18, 20.
    assert_rows(rows(experiment(file, NEUTRON)), ((5, 100, 20), (5.05, 81, 9), (5.1, 50, 10)))


def test_ill_ins5_unequal_monitors_scale_the_uncertainty_by_their_ratio(tmp_path):
    file = write(
        tmp_path, 'd1a5.dat', ill_ins5(20.0, 0.5, [25.0, 9.0], monitors=(12000.0, 3000.0))
    )
    # sigma = sqrt(y c): sqrt(100) = 10 and sqrt(36) = 6; the square would give 20 and 12.
    assert_rows(rows(experiment(file, NEUTRON)), ((20, 25, 10), (20.5, 9, 6)))


def test_column_dat_file_loads_as_before(tmp_path):
    file = tmp_path / 'columns.dat'
    file.write_text('10 100 10\n10.1 81 9\n10.2 64 8\n', encoding='ascii')
    assert_rows(rows(experiment(file, NEUTRON)), ((10, 100, 10), (10.1, 81, 9), (10.2, 64, 8)))


def test_ill_ins3_missing_points_is_refused(tmp_path):
    file = write(tmp_path, 'cut.dat', ill_ins3(10.0, 0.2, ILL_PAIRS, points=20))
    refused(file, 'ill', r'\b20\b|\b14\b|point|truncat', kind=NEUTRON)


# The data are copied into the project --------------------------------------------------------


def _copy_case(kind):
    if kind == 'xrdml':
        return xrdml([{'scans': [STEP]}]), counted(10, 0.25, STEP['values']), XRAY
    if kind == 'ras':
        return ras([{'rows': RAS_COUNTS}]), counted(20, 0.02, [400, 361, 324]), XRAY
    if kind == 'rasx':
        return rasx([{'rows': RAS_COUNTS}]), counted(20, 0.02, [400, 361, 324]), XRAY
    if kind == 'raw':
        return stoe_raw(10.0, 0.25, STOE_COUNTS), stoe_rows(), XRAY
    return ill_ins3(10.0, 0.2, ILL_PAIRS), ill_rows(10.0, 0.2), NEUTRON


@pytest.mark.parametrize('kind', ['xrdml', 'ras', 'rasx', 'raw', 'dat'])
def test_lab_data_are_copied_into_the_project(tmp_path, kind):
    contents, expected, setup = _copy_case(kind)
    file = write(tmp_path, f'source.{kind}', contents)
    project = edi.Project(name='lab')
    project.structures.add(edi.StructureFactory.from_cif_path(STRUCTURE))
    if kind in {'raw', 'dat'}:
        # STOE and ILL files give no wavelength edi can confirm; the user gives the instrument's.
        measured = edi.ExperimentFactory.from_data_path(name='lab', data_path=file, **setup)
        measured.instrument.setup_wavelength.value = 1.594
        project.experiments.add(measured)
    else:
        project.experiments.add_from_data_path(name='lab', data_path=file, **setup)
    folder = tmp_path / 'saved'
    project.save_as(folder)
    file.unlink()
    assert_rows(rows(edi.Project.load(folder).experiments['lab']), expected)
