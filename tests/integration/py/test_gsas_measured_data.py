"""Independent GSAS observations through the public Python load routes."""

import re
import warnings
from pathlib import Path

import edi
import pytest
from edi.verification import restrict_to_included

from tests.fixtures.gsas_measured.patterns import (
    CENTRED,
    GEOMETRY,
    MANTID,
    MULTIPLIED,
    centred_pattern,
    manual_pattern,
    write_pattern,
)

CW = 'constant wavelength'
TOF = 'time-of-flight'


def options(beam_mode):
    return {'beam_mode': beam_mode, 'radiation_probe': 'neutron', 'scattering_type': 'bragg'}


def experiment(file, beam_mode):
    return edi.ExperimentFactory.from_data_path(
        name='powder', data_path=file, sample_form='powder', **options(beam_mode)
    )


def rows(experiment):
    data = experiment.data
    return tuple(zip(data.axis(), data.intensity_meas, data.intensity_meas_su, strict=True))


def assert_rows(actual, expected):
    assert len(actual) == len(expected), 'Every physical bin is present exactly once'
    for observed, reference in zip(actual, expected, strict=True):
        assert observed == pytest.approx(reference, rel=1e-10, abs=1e-12), (
            'The GSAS axis, intensity and uncertainty agree with the authored observations'
        )


# GSAS Technical Manual LAUR 86-748 (2004), pp. 217-219. CW coordinates are
# centidegrees. The STD errors are sqrt(counts per counter / number of counters).
@pytest.mark.parametrize(
    ('record_type', 'record', 'expected'),
    [
        ('STD', ' 4   100 0    81      64', ((12.5, 100, 5), (12.75, 81, 9), (13, 64, 8))),
        ('blank', ' 4   100 0    81      64', ((12.5, 100, 5), (12.75, 81, 9), (13, 64, 8))),
        (
            'ESD',
            '  100.00    4.25   81.00    3.75   64.00    2.25',
            ((12.5, 100, 4.25), (12.75, 81, 3.75), (13, 64, 2.25)),
        ),
        (
            'ALT',
            '   40000  32.25 1.25   40800  19.75 0.75   41600  13.00 0.25',
            ((12.5, 32.25, 1.25), (12.75, 19.75, 0.75), (13, 13, 0.25)),
        ),
        ('FXY', '1250 100\n1275 81\n1300 64', ((12.5, 100, 10), (12.75, 81, 9), (13, 64, 8))),
        (
            'FXYE',
            '1250 100 4.25\n1275 81 3.75\n1300 64 2.25',
            ((12.5, 100, 4.25), (12.75, 81, 3.75), (13, 64, 2.25)),
        ),
    ],
    ids=['STD', 'implicit-STD', 'ESD', 'ALT', 'FXY', 'FXYE'],
)
def test_constant_wavelength_records(tmp_path, record_type, record, expected):
    records = record.splitlines()
    binning = 'CONST' if record_type == 'ALT' else 'CONS'
    kind = '' if record_type == 'blank' else record_type
    contents = manual_pattern(
        f'BANK 1 3 {len(records)} {binning} 1250 25 0 0 {kind}'.rstrip(), *records
    )
    file = write_pattern(tmp_path, 'powder.raw', contents)
    assert_rows(rows(experiment(file, CW)), expected)


def test_constant_tof_step_gives_the_last_bin_a_width(tmp_path):
    file = write_pattern(
        tmp_path,
        'linear.gda',
        manual_pattern(
            'BANK 1 3 1 CONS 2000 25 0 0 ESD', '  100.00    4.25   81.00    3.75   64.00    2.25'
        ),
    )
    assert_rows(
        rows(experiment(file, TOF)),
        ((2012.5, 4, 0.17), (2037.5, 3.24, 0.15), (2062.5, 2.56, 0.09)),
    )


@pytest.mark.parametrize('record_type', ['ALT', 'FXY', 'FXYE'])
@pytest.mark.parametrize('binning', ['RALF', 'SLOG'])
def test_tof_start_records_use_the_next_edge(tmp_path, record_type, binning):
    # Edges 2000, 2020, 2040.2, 2060.602 us. ALT edges are rounded to 1/32 us.
    # Use exact ticks for ALT: 2000, 2020, 2040.25, 2060.75 us.
    coef = '64000 640 64000 0.01000' if binning == 'RALF' else '2000 2061 0.0100000 0'
    if record_type == 'ALT':
        records = (
            ''.join(
                f'{x:8d}{y:7.2f}{sigma:5.2f}'
                for x, y, sigma in (
                    (64000, 160, 10),
                    (64640, 162, 10.12),
                    (65288, 164, 10.25),
                    (65944, 999, 1),
                )
            ),
        )
        expected = ((2010, 8, 0.5), (2030.125, 8, 10.12 / 20.25), (2050.5, 8, 0.5))
    elif record_type == 'FXY':
        records = ('2000 100', '2020 121', '2040.2 144', '2060.602 999')
        expected = (
            (2010, 5, 0.5),
            (2030.1, 121 / 20.2, 11 / 20.2),
            (2050.401, 144 / 20.402, 12 / 20.402),
        )
    else:
        records = ('2000 160 10', '2020 161.6 10.1', '2040.2 163.216 10.201', '2060.602 999 1')
        expected = ((2010, 8, 0.5), (2030.1, 8, 0.5), (2050.401, 8, 0.5))
    file = write_pattern(
        tmp_path,
        'edges.gsa',
        manual_pattern(f'BANK 4 4 {len(records)} {binning} {coef} {record_type}', *records),
    )
    assert_rows(rows(experiment(file, TOF)), expected)


@pytest.mark.parametrize(
    'multiplied', [True, False], ids=['multiplied-distribution', 'counts-workspace']
)
def test_mantid_centres_keep_all_bins(tmp_path, multiplied):
    # Mantid SaveGSS SLOG has first edge in BCOEF(1), last centre in BCOEF(2).
    # Edges: 1000, 1020, 1040.4, 1061.208. Widths: 20, 20.4, 20.808 us.
    body = '1010 160 10\n1030.2 224.4 15.3\n1050.804 145.656 5.202\n'
    file = write_pattern(
        tmp_path,
        'logarithmic.fxye',
        'Sample Run: UNKNOWN Vanadium Run: UNKNOWN Wavelength: UNKNOWN\n'
        '# Synthetic powder\n'
        + MANTID
        + (MULTIPLIED if multiplied else '')
        + 'BANK 3 3 3 SLOG 1000 1051 0.0200000 0 FXYE\n'
        + body,
    )
    assert_rows(
        rows(experiment(file, TOF)), ((1010, 8, 0.5), (1030.2, 11, 0.75), (1050.804, 7, 0.25))
    )


def test_measured_zero_retains_its_uncertainty_without_changing_other_bins(tmp_path):
    file = write_pattern(
        tmp_path,
        'zero.gss',
        'Synthetic powder\n'
        + MANTID
        + MULTIPLIED
        + 'BANK 3 5 5 RALF 32000 640 32000 0.02000 FXYE\n'
        '1010 160 10\n1030 0 3\n1050 220 0\n1070 100 0.001\n1090 140 5\n',
    )
    loaded = experiment(file, TOF)
    assert_rows(
        rows(loaded),
        ((1010, 8, 0.5), (1030, 0, 0.15), (1050, 11, 0), (1070, 5, 0.00005), (1090, 7, 0.25)),
    )
    assert restrict_to_included(loaded, loaded.data.axis()).tolist() == [1010, 1030, 1070, 1090], (
        'The measured zero enters the fit and the bin with zero uncertainty stays out'
    )


def test_multiple_banks_ignore_the_incident_monitor(tmp_path):
    file = write_pattern(
        tmp_path,
        'detectors.gsas',
        centred_pattern(metadata=GEOMETRY).replace(
            'BANK 3',
            'BANK 0 3 3 RALF 32000 640 32000 0.02000 FXYE\n'
            '1010 80000 200\n1030 60000 200\n1050 90000 200\nBANK 3',
            1,
        )
        + 'BANK 7 3 3 RALF 38400 640 38400 0.01667 FXYE\n'
        '1210 200 20\n1230 300 20\n1250 400 20\n',
    )
    banks = edi.ExperimentFactory.banks_from_data_path(
        name='powder', data_path=file, **options(TOF)
    )
    assert [bank.name for bank in banks] == ['powder_bank3', 'powder_bank7'], (
        'Only the two numbered detector banks are exposed, in file order'
    )
    assert_rows(rows(banks[0]), CENTRED)
    assert_rows(rows(banks[1]), ((1210, 10, 1), (1230, 15, 1), (1250, 20, 1)))


@pytest.mark.parametrize(
    ('binning', 'coefficients', 'beam'),
    [
        ('RALF', '64000 640 64000 0.01000', TOF),
        ('SLOG', '2000 2040 0.0100000 0', TOF),
        ('LOG6', '2000 102.4 0 0', TOF),
        ('TIME_MAP', '1', TOF),
        ('LPSD', '1250 1 25 0', CW),
        ('COND', '3 .025 1.75 0', CW),
        ('CONQ', '2 .025 1.75 0', CW),
        ('EDS', '1 .025 0 0', CW),
        ('UNKNOWN', '1250 25 0 0', CW),
    ],
    ids=[
        'RALF-implicit',
        'SLOG-implicit',
        'LOG6',
        'TIME_MAP',
        'LPSD',
        'COND',
        'CONQ',
        'EDS',
        'unknown',
    ],
)
def test_unsupported_layout_names_file_without_modifying_a_project(
    tmp_path, binning, coefficients, beam
):
    contents = manual_pattern(
        f'BANK 1 3 1 {binning} {coefficients} STD', ' 1   100 1    81 1    64'
    )
    if binning == 'TIME_MAP':
        contents = manual_pattern(
            'TIME_MAP 1 4 1 TIME_MAP 100',
            '       1    2000      20    2060',
            *contents.splitlines()[1:],
        )
    refuse_layout(tmp_path, contents, beam)


def refuse_layout(tmp_path, contents, beam):
    file = write_pattern(tmp_path, 'unsupported.gda', contents)
    project = edi.Project(name='gsas-refusal')
    original = write_pattern(tmp_path, 'original.xye', '2000 100 5\n2025 81 4\n2050 64 3\n')
    project.experiments.add_from_data_path(
        name='original', data_path=original, sample_form='powder', **options(beam)
    )
    assert list(project.experiments.names) == ['original'], (
        'The control project contains one measured experiment'
    )
    before = rows(project.experiments['original'])
    assert before == ((2000, 100, 5), (2025, 81, 4), (2050, 64, 3)), (
        'The control experiment contains all of the authored XYE measurements'
    )
    with pytest.raises((ValueError, RuntimeError)) as caught:
        project.experiments.add_from_data_path(
            name='rejected', data_path=file, sample_form='powder', **options(beam)
        )
    message = str(caught.value)
    assert file.name in message and 'gsas' in message.lower(), (
        'An unsupported GSAS layout is identified as such and names its source'
    )
    assert list(project.experiments.names) == ['original'], (
        'Refusing a GSAS layout leaves the experiment collection intact'
    )
    assert rows(project.experiments['original']) == before, (
        'Refusing a GSAS layout preserves the existing measurements'
    )


@pytest.mark.parametrize(
    ('contents', 'beam'),
    [
        (
            manual_pattern(
                'BANK 1 3 1 RALF 32000 640 32000 .02 ESD',
                '  100.00    4.25   81.00    3.75   64.00    2.25',
            ),
            TOF,
        ),
        (manual_pattern('BANK 1 3 1 SLOG 1000 1040 .02 0', ' 1   100 1    81 1    64'), TOF),
        (
            manual_pattern(
                'BANK 1 3 3 CONS 2000 20 0 0 FXYE', '2000 8 .5', '2020 11 .75', '2045 7 .25'
            ),
            TOF,
        ),
        (
            manual_pattern(
                'BANK 1 3 3 CONS 1250 25 0 0 EXTRA', '1250 100 4', '1275 81 3', '1300 64 2'
            ),
            CW,
        ),
        (centred_pattern(), CW),
        (centred_pattern().replace('1010 160 10', '1000 160 10'), TOF),
        (
            'Synthetic powder\n'
            + MANTID
            + MULTIPLIED
            + 'BANK 3 3 3 RALF 32000 640 32000 0.02000 ALT\n'
            '   32320   8000  500   32960  11000  750   33600   7000  250\n',
            TOF,
        ),
    ],
    ids=[
        'RALF-ESD',
        'SLOG-implicit-STD',
        'uneven-CONS',
        'unknown-record',
        'TOF-as-CW',
        'Mantid-edges',
        'Mantid-ALT-multiplied',
    ],
)
def test_undecided_normalisation_refuses_the_whole_load(tmp_path, contents, beam):
    refuse_layout(tmp_path, contents, beam)


def test_mantid_alt_centres_apply_scale_and_bin_width(tmp_path):
    file = write_pattern(
        tmp_path,
        'centred-alt.gss',
        'Synthetic powder\n' + MANTID + 'BANK 3 3 3 RALF 32000 640 32000 0.02000 ALT\n'
        '   32320 16000010000   32960 22000015000   33600 140000 5000\n',
    )
    assert_rows(rows(experiment(file, TOF)), CENTRED)


def test_manual_alt_without_decimal_uses_four_implied_places(tmp_path):
    record = ''.join(
        f'{x:8d}{y:7d}{sigma:5d}'
        for x, y, sigma in (
            (32000, 1600000, 4000),
            (32640, 2200000, 6000),
            (33280, 1400000, 8000),
            (33920, 200000, 9000),
        )
    )
    file = write_pattern(
        tmp_path, 'legacy.gsa', manual_pattern('BANK 3 4 1 RALF 32000 640 32000 0.02 ALT', record)
    )
    assert_rows(rows(experiment(file, TOF)), ((1010, 8, 0.02), (1030, 11, 0.03), (1050, 7, 0.04)))


@pytest.mark.parametrize(
    ('contents', 'expected'),
    [
        (
            (
                f'Synthetic rebin\n{MANTID}'
                'BANK 3 8 8 RALF 32000 640 32000 0.02000 FXYE\n'
                '1010.00000 160 10\n1030.00000 220 15\n1050.00000 140 5\n1065.00000 60 12\n'
                '1090.00000 480 20\n1130.00000 400 28\n1170.00000 520 36\n1210.00000 560 40\n'
            ),
            (
                (1010, 8, 0.5),
                (1030, 11, 0.75),
                (1050, 7, 0.25),
                (1065, 6, 1.2),
                (1090, 12, 0.5),
                (1130, 10, 0.7),
                (1170, 13, 0.9),
                (1210, 14, 1),
            ),
        ),
        (
            (
                Path(__file__).parents[2]
                / 'fixtures/gsas_measured/uniform-centre-spacing-with-unequal-edges.gss'
            ).read_text(encoding='ascii'),
            ((1010, 8, 0.5), (1025, 11, 0.75), (1040, 7, 0.25), (1055, 6, 1.2)),
        ),
    ],
    ids=['step-changes', 'uniform-centre-spacing-with-unequal-edges'],
)
def test_ralf_centres_obey_header_edge_and_width_across_rebin_sections(
    tmp_path, contents, expected
):
    # Mantid SaveGSS writes RALF centres to five decimal places. Rebin parameters:
    # 1000,20,1060,10,1070,40,1230 or
    # 1000,20,1020,10,1030,20,1050,10,1060.
    file = write_pattern(tmp_path, 'piecewise.gss', contents)
    assert_rows(rows(experiment(file, TOF)), expected)


@pytest.mark.parametrize(
    'first_width_ticks', [64, 128], ids=['tabulated-starts', 'conflicting-header']
)
def test_exact_ralf_starts_use_tabulated_widths(tmp_path, first_width_ticks):
    # The manual's RALF first width is in 1/32 us. The rows use exact bin starts.
    contents = manual_pattern(
        f'BANK 3 4 4 RALF 96000 {first_width_ticks} 96000 0.00067 FXYE',
        '3000 20 2',
        '3002 48 4',
        '3006 128 8',
        '3014 1000 1',
    )
    file = write_pattern(tmp_path, 'tabulated.gsa', contents)
    if first_width_ticks == 64:
        assert_rows(rows(experiment(file, TOF)), ((3001, 10, 1), (3004, 12, 1), (3010, 16, 1)))
    else:
        with pytest.raises((ValueError, RuntimeError)) as caught:
            experiment(file, TOF)
        message = str(caught.value)
        assert (
            file.name in message
            and re.search(r'first|header|BANK', message, re.IGNORECASE)
            and re.search(r'width|step', message, re.IGNORECASE)
        ), 'A contradictory first width identifies the source file and the header convention'


def test_slight_first_bin_width_disagreement_uses_tabulated_edges(tmp_path):
    # RALF records the header width in 1/32 us. The authored edges are in us.
    contents = manual_pattern(
        'BANK 3 4 4 RALF 96000 14.301088 96000 0.00015 FXYE',
        '3000.000000 4.49025 0.449025',
        '3000.449025 12 1.5',
        '3001.199025 7.5 2.5',
        '3002.449025 1000 1',
    )
    file = write_pattern(tmp_path, 'rounded-header.gsa', contents)
    assert_rows(
        rows(experiment(file, TOF)),
        ((3000.2245125, 10, 1), (3000.824025, 16, 2), (3001.824025, 6, 2)),
    )


def test_truncated_bank_names_file_and_both_point_counts(tmp_path):
    file = write_pattern(
        tmp_path,
        'unfinished.gsa',
        manual_pattern(
            'BANK 3 47 47 CONS 2000 25 0 0 FXYE',
            *(f'{2000 + 25 * index} 100 5' for index in range(39)),
        ),
    )
    with pytest.raises((ValueError, RuntimeError)) as caught:
        experiment(file, TOF)
    message = str(caught.value)
    assert file.name in message and all(re.search(rf'\b{n}\b', message) for n in (47, 39)), (
        'A truncated bank reports the file and both the declared and actual point counts'
    )


def test_plain_pattern_can_mention_bank_in_a_comment(tmp_path):
    file = write_pattern(
        tmp_path,
        'ordinary.xye',
        '# Powder data from BANK 3 of the detector\n12.5 100 7\n12.75 81 6\n13 64 5\n',
    )
    assert_rows(rows(experiment(file, CW)), ((12.5, 100, 7), (12.75, 81, 6), (13, 64, 5)))


@pytest.mark.parametrize('route', ['factory', 'banks', 'project'])
@pytest.mark.parametrize('kind', ['tof-gsas', 'plain'])
def test_tof_gsas_units_warning_is_once_per_python_load(tmp_path, route, kind):
    gsas = kind == 'tof-gsas'
    expected = [CENTRED] if gsas else [((2023, 81, 3), (2025, 100, 4), (2027, 121, 5))]
    if gsas:
        content = centred_pattern(metadata=GEOMETRY)
        if route == 'banks':
            # The second Mantid bank also has 20 us bins, starting at 1200 us.
            content += (
                'BANK 7 3 3 RALF 38400 640 38400 0.01667 FXYE\n'
                '1210 200 20\n1230 300 20\n1250 400 20\n'
            )
            expected.append(((1210, 10, 1), (1230, 15, 1), (1250, 20, 1)))
    else:
        content = '# Ordinary measured powder pattern\n2023 81 3\n2025 100 4\n2027 121 5\n'
    file = write_pattern(tmp_path, 'powder.xye', content)
    project = edi.Project()

    # Each call must issue its own warning, even when it reads the same file.
    for _ in range(2):
        with warnings.catch_warnings(record=True) as caught:
            warnings.simplefilter('always')
            if route == 'factory':
                loaded = [experiment(file, TOF)]
            elif route == 'banks':
                loaded = edi.ExperimentFactory.banks_from_data_path(
                    name='powder', data_path=file, **options(TOF)
                )
            else:
                project.experiments.add_from_data_path(
                    name='powder', data_path=file, sample_form='powder', **options(TOF)
                )
                loaded = [item for item in project.experiments if item.name == 'powder']
        assert len(caught) == int(gsas), 'Each TOF GSAS call warns once and plain text stays quiet'
        if gsas:
            message = str(caught[0].message).lower()
            assert 'counts per bin' in message and 'divid' in message and 'width' in message, (
                'The warning explains how the bin counts are converted'
            )
        assert len(loaded) == len(expected), 'Each entry returns all admitted detector banks'
        for detector, reference in zip(loaded, expected, strict=True):
            assert_rows(rows(detector), reference)
        if route == 'project':
            project = edi.Project()


def test_gsas_geometry_fills_an_unsupplied_python_calibration(tmp_path):
    file = write_pattern(tmp_path, 'geometry.any', centred_pattern(metadata=GEOMETRY))
    loaded = experiment(file, TOF)
    assert_rows(rows(loaded), CENTRED)
    instrument = loaded.instrument
    assert instrument.setup_twotheta_bank.value == pytest.approx(76.25), (
        'The uncalibrated experiment takes the detector angle in degrees'
    )
    assert instrument.calib_d_to_tof_linear.value == pytest.approx(4321.125), (
        'The uncalibrated experiment takes the file DIFC without rescaling'
    )


@pytest.mark.parametrize('layout', ['RALF-FXYE', 'RALF-ALT', 'CONST-ALT'])
def test_fullprof_gsas_regression_pin(tmp_path, layout):
    # The existing FullProf results for these synthetic inputs are exact regression pins.
    root = Path(__file__).resolve().parents[3] / 'knowledge/verification/fullprof'
    if layout == 'CONST-ALT':
        control = (root / 'pd-neut-cwl_pbso4_basic/pbso4.pcr').read_text(encoding='ascii')
        control = control.replace('0   2   6   1', '0   2  12   1')
        path = write_pattern(tmp_path, 'pbso4.pcr', control)
        write_pattern(
            tmp_path,
            'pbso4.dat',
            manual_pattern(
                'BANK 1 3 1 CONST 1250 25 0 0 ALT',
                '  400.00  32.25 1.25  408.00  19.75 0.75  416.00  13.00 0.25',
            ),
        )
        expected = ((12.5, 32.25, 1.25), (12.75, 19.75, 0.75), (13, 13, 0.25))
    else:
        control = (root / 'pd-neut-tof_si-sepd/fixed.pcr').read_text(encoding='ascii')
        control = control.replace(
            '0   2  10   1', '0   2  14   1' if layout == 'RALF-FXYE' else '0   2  12   1'
        )
        path = write_pattern(tmp_path, 'fixed.pcr', control)
        if layout == 'RALF-FXYE':
            write_pattern(
                tmp_path,
                'fit.dat',
                manual_pattern(
                    'BANK 1 4 4 RALF 64000 640 64000 0.01 FXYE',
                    '2000 123.456789 1.23456789',
                    '2020 98.7654321 2.34567891',
                    '2045 87.654321 3.45678912',
                    '2075 10 1',
                ),
            )
            expected = (
                (2000, 6172.83945, 61.72839449999999),
                (2020, 3950.617284, 93.8271564),
                (2045, 2921.8107, 115.226304),
            )
        else:
            record = ''.join(
                f'{x:8d}{y:7d}{sigma:5d}'
                for x, y, sigma in (
                    (64000, 123456, 1234),
                    (64640, 98765, 2345),
                    (65440, 87654, 3456),
                    (66400, 10000, 1000),
                )
            )
            write_pattern(
                tmp_path,
                'fit.dat',
                manual_pattern('BANK 1 4 1 RALF 64000 640 64000 0.01 ALT', record),
            )
            expected = (
                (2000, 617.28, 6.17),
                (2020, 395.06, 9.38),
                (2045, 292.18, 11.520000000000001),
            )
    project = edi.Project.load(path)
    assert rows(project.experiment) == expected, (
        'FullProf keeps its exact existing GSAS observations, errors and position convention'
    )
