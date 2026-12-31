"""GSAS observations through the desktop project's ordinary load routes."""

import json
import os
import re
import shutil
import sys

import pytest

from tests.fixtures.gsas_measured.patterns import (
    CENTRED,
    GEOMETRY,
    centred_pattern,
    noisy_tof_rows,
    write_pattern,
)
from tests.integration.app.online_load_host import ROOT, run_online_host

OTHER = ((1210, 10, 1), (1230, 15, 1), (1250, 20, 1))


def fit_inputs(source, project):
    template = ROOT / 'tests/fixtures/correlations/scan-sequential'
    shutil.copytree(template, project, ignore=shutil.ignore_patterns('scan'))
    (project / 'analysis/analysis.edi').write_text(
        '_edi.schema_version 3\n_fitting_mode.type single\n_minimizer.max_iterations 80\n',
        encoding='ascii',
    )
    experiment = next((project / 'experiments').glob('*.edi'))
    stored = experiment.read_text(encoding='ascii')
    experiment.write_text(
        stored[: stored.index('_experiment_type.beam_mode')]
        + '_experiment_type.beam_mode "time-of-flight"\n'
        '_peak_profile.function tof_jorgensen\n'
        '_peak_profile.cutoff_widths 4.2\n'
        '_instrument_profile.rise_alpha_0 0\n'
        '_instrument_profile.rise_alpha_1 0.2971\n'
        '_instrument_profile.decay_beta_0 0.043085\n'
        '_instrument_profile.decay_beta_1 0.002867\n'
        '_instrument_profile.broad_gauss_sigma_0 0\n'
        '_instrument_profile.broad_gauss_sigma_1 40\n'
        '_instrument_profile.broad_gauss_sigma_2 0\n'
        '_instrument_profile.broad_lorentz_gamma_0 0\n'
        '_instrument_profile.broad_lorentz_gamma_1 5\n'
        '_instrument_profile.broad_lorentz_gamma_2 0\n'
        '_instrument.setup_twotheta_bank 90\n'
        '_instrument.calib_d_to_tof_offset 0\n'
        '_instrument.calib_d_to_tof_linear 5000\n'
        '_instrument.calib_d_to_tof_quadratic 0\n'
        '_instrument.calib_d_to_tof_reciprocal 0\n'
        + stored[stored.index('loop_\n_linked_structure') : stored.index('loop_\n_data.two_theta')]
        .replace('_background.origin 40', '_background.origin 3000')
        .replace('ramp 1 1()', 'ramp 1 0')
        .replace('curve 2 2()', 'curve 2 0')
        + 'loop_\n_data.time_of_flight\n_data.intensity_meas\n_data.intensity_meas_su\n'
        '3001 6 1\n3004 7 2\n3010 8 1\n3018 9 2\n',
        encoding='ascii',
    )
    # Starts define widths 2, 4, 8 and 8 us. The last row is the closing edge.
    raw = (
        '3000 12 2\n3002 28 8\n3006 64 8\n3014 72 16\n3022 80 1\n',
        '3000 22 2\n3002 48 8\n3006 104 8\n3014 112 16\n3022 80 1\n',
        '4000 32 2\n4002 68 8\n4006 144 8\n4014 152 16\n4022 80 1\n',
        '4000 42 2\n4002 88 8\n4006 184 8\n4014 192 16\n4022 80 1\n',
    )
    files = []
    names = ('point01.gss', 'point02.gss', 'point01.fxye', 'point02.fxye')
    for index, (leaf, records) in enumerate(zip(names, raw, strict=True)):
        start = 96000 if index < 2 else 128000
        bank = 3 if index < 2 else 7
        files.append(
            write_pattern(
                source,
                leaf,
                f'Synthetic TOF powder\n'
                f'BANK {bank} 5 5 RALF {start} 64 {start} 0.00067 FXYE\n' + records,
            )
        )
    return {
        'files': [file.as_uri() for file in files],
        'names': names,
        'later': [
            ((3001, 11, 1), (3004, 12, 2), (3010, 13, 1), (3018, 14, 2)),
            ((4001, 21, 1), (4004, 22, 2), (4010, 23, 1), (4018, 24, 2)),
        ],
    }


def inputs(mailbox, project, *, fitting=False):
    source = mailbox / 'inputs'
    source.mkdir(parents=True)
    metadata = '# Temp = 287.375\n' + GEOMETRY
    # Alone in its folder: a scan cannot link a folder that holds other files of the same kind.
    (source / 'single').mkdir()
    single = write_pattern(source / 'single', 'centre.gss', centred_pattern(metadata=metadata))
    banked = write_pattern(
        source,
        'two-banks.gsa',
        centred_pattern(metadata=metadata)
        + '# Total flight path 16.75m, tth 93.5deg, DIFC 5019.25\n'
        'BANK 7 3 3 RALF 38400 640 38400 0.01667 FXYE\n'
        '1210 200 20\n1230 300 20\n1250 400 20\n',
    )
    good = [
        write_pattern(source, f'powder-{i:02}.gsa', centred_pattern(metadata=metadata))
        for i in range(24)
    ]
    broken = write_pattern(
        source, 'broken.gss', centred_pattern(metadata=metadata).replace('1050 140 5\n', '')
    )
    bad = [*good[:12], broken, *good[13:]]
    replacement = write_pattern(
        source,
        'replacement.gsa',
        centred_pattern().split('BANK', 1)[0]
        + '# Total flight path 16.75m, tth 96.5deg, DIFC 5419.25\n'
        'BANK 7 3 3 RALF 38400 640 38400 0.01667 FXYE\n'
        '1210 220 20\n1230 320 20\n1250 420 20\n'
        '# Total flight path 16.25m, tth 79.25deg, DIFC 4621.125\n'
        'BANK 3 3 3 RALF 32000 640 32000 0.02000 FXYE\n'
        '1010 180 10\n1030 240 15\n1050 160 5\n',
    )
    # A prior plain TOF dataset has DIFC 5112.75 and no GSAS bank number. Only the
    # second detector of this file is within 5%; the other file has no such detector.
    detector_pair = (
        centred_pattern(metadata=GEOMETRY).replace('BANK 3', 'BANK 1')
        + '# Total flight path 16.75m, tth 96.5deg, DIFC 5019.25\n'
        'BANK 2 3 3 RALF 38400 640 38400 0.01667 FXYE\n'
        '1210 220 20\n1230 320 20\n1250 420 20\n'
    )
    background_banks = {
        tag: write_pattern(source, f'background-{tag}.gsa', data).as_uri()
        for tag, data in (
            ('bank-2', detector_pair),
            ('no-match', detector_pair.replace('5019.25', '8000.0')),
        )
    }
    thermal = [
        write_pattern(
            source,
            f'point-{i}.gsa',
            centred_pattern(metadata=comment + GEOMETRY).replace('BANK 3', f'BANK {bank}'),
        )
        for i, (bank, comment) in enumerate((
            (3, '# Temp = 281.375\n'),
            (7, '# Temp = 304.625\n'),
            (9, ''),
        ))
    ]
    banked_text = banked.read_text(encoding='ascii')
    ambiguous = write_pattern(
        source,
        'two-nearby.gss',
        banked_text.replace('4321.125', '4965').replace('5019.25', '5190'),
    )
    missing = write_pattern(
        source,
        'no-calibration.gss',
        re.sub(r'^# Total flight path .*\n', '', banked_text, flags=re.MULTILINE),
    )
    plain = write_pattern(source, '00-plain.dat', '2010 5 1\n2030 7 2\n2050 9 3\n')
    (mailbox / 'gsas.json').write_text(
        json.dumps({
            'project': project.as_uri(),
            'single': single.as_uri(),
            'plain': plain.as_uri(),
            'banked': banked.as_uri(),
            'good': [file.as_uri() for file in good],
            'bad': [file.as_uri() for file in bad],
            'rows': CENTRED,
            'otherRows': OTHER,
            'replacement': replacement.as_uri(),
            'backgroundBanks': background_banks,
            'ambiguous': ambiguous.as_uri(),
            'missing': missing.as_uri(),
            'thermal': [file.as_uri() for file in thermal],
            'fitting': fit_inputs(source, project) if fitting else None,
        }),
        encoding='ascii',
    )
    return good


@pytest.mark.parametrize(
    'case',
    [
        'uncalibrated',
        'calibrated',
        'two_banks',
        'link_refused',
        'bad_middle',
        'copy_scan',
        'dialog_default_copies',
        'banked_replacement',
        'background_replacement:bank-2',
        'background_replacement:no-match',
        'calibration_refuses:ambiguous',
        'calibration_refuses:missing',
        'temperature_scan',
        'mixed_scan_notice',
        'missing_bank_difc',
    ],
)
def test_desktop_gsas_load(tmp_path, case):
    mailbox, project = tmp_path / 'host', tmp_path / 'project'
    original = inputs(mailbox, project)
    # The status bar of the full window asks before measured data are replaced (ADR-0149), and
    # only the full window has the group of a scan's datasets.
    name, _, tag = case.partition(':')
    full_window = {'banked_replacement', 'background_replacement', 'temperature_scan'}
    with run_online_host(
        mailbox,
        load_groups_only=name not in full_window,
        session_type='GsasMeasuredSession',
        failure_entries=False,
        request_timeout=100 if name == 'background_replacement' else 30,
    ) as host:
        host.check(name, tag)

    if case == 'bad_middle':
        assert not any(file.is_file() for file in (project / 'scans').rglob('*')), (
            'A bad GSAS file in the middle leaves no project copies or partial scan'
        )
    if case in {'copy_scan', 'dialog_default_copies'}:
        for file in original:
            file.unlink()
        copies = sorted((project / 'scans').rglob('*.xye'))
        assert len(copies) == len(original), 'Every selected GSAS source is stored in native XYE'
        assert not list(project.rglob('*.gsa')), (
            'The project stores native copies for the GSAS scan'
        )
        for file in copies:
            lines = file.read_text(encoding='utf-8').splitlines()
            comments = '\n'.join(line for line in lines if line.lstrip().startswith('#'))
            assert re.search(r'(?im)^#.*temp.*\b287\.375\b', comments), (
                'The copied data expose the source temperature to scan metadata readers'
            )
            assert re.search(r'(?im)^#.*(?:angle|tth|2theta|twotheta)\W*76\.25(?!\d)', comments), (
                'The copied data expose the source angle, even with an existing calibration'
            )
            data = [
                tuple(map(float, line.split()))
                for line in lines
                if re.match(r'^\s*[+\-]?\d', line)
            ]
            assert data == list(CENTRED), (
                'Native copies retain x, intensity and sigma without the original files'
            )


@pytest.mark.skipif(
    sys.platform != 'linux', reason='The file-probe witness uses a Linux named pipe'
)
@pytest.mark.parametrize('kind', ['plain', 'gsas-last', 'removed-target'])
def test_large_selection_checks_files_off_the_window_thread(tmp_path, kind):
    mailbox, project = tmp_path / 'host', tmp_path / 'project'
    inputs(mailbox, project)
    files = [
        write_pattern(mailbox, f'plain-{index:02}.txt', '3010 8 .5\n3030 11 .75\n3050 7 .25\n')
        for index in range(24)
    ]
    barrier = mailbox / 'held-plain-file.txt'
    os.mkfifo(barrier)
    gsas = write_pattern(mailbox, 'last.txt', centred_pattern())
    plain = [barrier.as_uri(), *(file.as_uri() for file in files)]
    (mailbox / 'worker-probe.json').write_text(
        json.dumps({'plain': plain, 'mixed': [*plain, gsas.as_uri()]}), encoding='ascii'
    )
    # The descriptor keeps the reader open but starved until the window itself handles an event.
    descriptor = os.open(barrier, os.O_RDWR | os.O_NONBLOCK)
    try:
        with run_online_host(
            mailbox,
            load_groups_only=True,
            session_type='GsasMeasuredSession',
            failure_entries=False,
        ) as host:
            host.send('worker_probe', kind)
            heartbeat, _ = host.receive('GSAS_CHECK_HEARTBEAT ')
            expected = {'dialog': False, 'removed': kind == 'removed-target'}
            assert json.loads(heartbeat) == expected, (
                'The window processes a queued event while the file check waits for bytes'
            )
            # The seek back to the start fails on a FIFO, so each format probe needs its own bytes.
            release = b'\0' * (2 * 4096)
            assert os.write(descriptor, release) == len(release), (
                'The held pipe supplies a complete block to both measured-file format probes'
            )
            receipt, output = host.receive('ONLINE_RESULT ')
            host.failed = json.loads(receipt) != {'id': host.sequence, 'passed': True}
            assert not host.failed, (
                f'The released file check respects the selected files and target: {output}'
            )
    finally:
        os.close(descriptor)


@pytest.fixture
def bank_publication(tmp_path):
    mailbox = tmp_path / 'host'
    with run_online_host(
        mailbox, load_groups_only=True, session_type='GsasMeasuredSession', failure_entries=False
    ) as host:
        yield mailbox, host


def mantid_bank(number, rows, *, geometry=''):
    # SaveGSS RALF gives the first edge and width in 1/32 us. These centres
    # are 20 us apart, so a recorded count or uncertainty is its rate times 20.
    edge = rows[0][0] - 10
    ticks = 32 * edge
    size = len(rows)
    return (
        geometry
        + f'BANK {number} {size} {size} RALF {ticks} 640 {ticks} {20 / edge:.5f} FXYE\n'
        + ''.join(f'{x} {20 * y} {20 * sigma}\n' for x, y, sigma in rows)
    )


@pytest.mark.parametrize('selection', ['two-gsas', 'with-text'])
def test_batch_calibration_answers_keep_their_source_and_detector(bank_publication, selection):
    mailbox, host = bank_publication
    sample_a = {
        'file': 'north.gss',
        'banks': [
            {'difc': 4350.125, 'rows': CENTRED},
            {'difc': 5019.25, 'rows': OTHER},
        ],
    }
    sample_b = {
        'file': 'south.fxye',
        'banks': [
            {'difc': 6730.875, 'rows': ((1410, 9, 0.5), (1430, 13, 1), (1450, 18, 1.5))},
            {'difc': 5712.75, 'rows': ((1610, 7, 1), (1630, 12, 1), (1650, 16, 2))},
        ],
    }
    plain = {
        'file': 'run_bank1.xye',
        'banks': [{'difc': 3625.5, 'rows': ((1810, 31, 2), (1830, 33, 3), (1850, 38, 4))}],
    }
    files = [sample_a, sample_b if selection == 'two-gsas' else plain]
    for sample in files:
        if sample is plain:
            contents = '1810 31 2\n1830 33 3\n1850 38 4\n'
        else:
            missing, calibrated = sample['banks']
            given_difc = calibrated['difc']
            contents = (
                'Synthetic powder\n# File generated by Mantid:\n'
                '# with Y multiplied by the bin widths.\n'
                + mantid_bank(1, missing['rows'])
                + mantid_bank(
                    2,
                    calibrated['rows'],
                    geometry=f'# Total flight path 16.25m, tth 76.25deg, DIFC {given_difc}\n',
                )
            )
        sample['url'] = write_pattern(mailbox, sample['file'], contents).as_uri()
    (mailbox / 'gsas.json').write_text(json.dumps({'selection': files}), encoding='ascii')
    host.check('batch_difc_identity', selection)


@pytest.mark.parametrize('format', ['gsas', 'nexus'])
def test_automatic_exclusions_stay_with_the_detector_in_the_fit(bank_publication, format):
    mailbox, host = bank_publication
    # 64 centres at 3010 + 20i us. Bank 1 oscillates for its first 12 bins:
    # its 21-point window has at least 11 large second differences through
    # i=11. At i=12 only 10 are large and the boundary step of 20 is below
    # one third of the local level after scaling. Bank 2 is a reversed
    # double of the same pattern, so its last 12 bins are excluded instead.
    # The 10-unit step on the clean plateau is too small to be excluded.
    rows = noisy_tof_rows()
    x = [row[0] for row in rows[0]]
    if format == 'gsas':
        file = write_pattern(
            mailbox,
            'noisy-banks.gss',
            'Synthetic powder\n# File generated by Mantid:\n'
            '# with Y multiplied by the bin widths.\n'
            + mantid_bank(
                1, rows[0], geometry='# Total flight path 16.25m, tth 76.25deg, DIFC 4350\n'
            )
            + mantid_bank(
                2, rows[1], geometry='# Total flight path 16.75m, tth 93.5deg, DIFC 5020\n'
            ),
        )
    else:
        file = ROOT / 'tests/fixtures/gsas_measured/noisy-banks.nxs'

    (mailbox / 'gsas.json').write_text(
        json.dumps({
            'noisyFile': file.as_uri(),
            'noisyBanks': [
                {'rows': rows[0], 'excluded': [2990, 3230], 'included': x[12:]},
                {'rows': rows[1], 'excluded': [4050, 4290], 'included': x[:52]},
            ],
        }),
        encoding='ascii',
    )
    host.check('bank_local_exclusions')


@pytest.fixture
def calibration_host(tmp_path):
    mailbox = tmp_path / 'host'
    with run_online_host(
        mailbox,
        load_groups_only=True,
        session_type='GsasCalibrationSession',
        failure_entries=False,
        request_timeout=45,
    ) as host:
        yield mailbox, host


def single_bank_without_difc(directory, name, rows):
    content = (
        'Synthetic powder\n# File generated by Mantid:\n'
        '# with Y multiplied by the bin widths.\n' + mantid_bank(1, rows)
    )
    file = write_pattern(directory, name, content)
    return {'file': file.name, 'url': file.as_uri(), 'rows': rows}


@pytest.mark.parametrize('size', [24, 160])
def test_large_gsas_calibration_list_checks_and_publishes_each_file(calibration_host, size):
    mailbox, host = calibration_host
    sources = []
    for index in range(size):
        x = 3010 + 80 * index
        rows = ((x, 7 + index, 0.5), (x + 20, 11 + index, 0.75), (x + 40, 9 + index, 1))
        file = single_bank_without_difc(mailbox, f'profile-{index + 1:03}.gss', rows)
        sources.append({**file, 'difc': 4350 + 7.125 * index})
    (mailbox / 'gsas.json').write_text(json.dumps({'large': sources}), encoding='ascii')
    host.check('large_difc_selection')


def test_copied_gsas_joint_series_keeps_each_groups_entered_difc(calibration_host):
    mailbox, host = calibration_host
    project = mailbox.parent / 'project'
    groups = []
    # The two extensions give two groups with the same two numbered points.
    for extension, difc, first_x in (('gss', 4230.125, 3010), ('fxye', 5742.75, 4010)):
        points = []
        for index in range(2):
            x = first_x + 100 * index
            y = (first_x - 1010) // 100 + 5 * index
            rows = ((x, y, 0.5), (x + 20, y + 4, 1), (x + 40, y + 10, 1.5))
            points.append(
                single_bank_without_difc(mailbox, f'point{index + 1:02}.{extension}', rows)
            )
        groups.append({'difc': difc, 'points': points})
    (mailbox / 'gsas.json').write_text(
        json.dumps({'project': project.as_uri(), 'groups': groups}), encoding='ascii'
    )
    host.check('series_difc')
    copies = {file.name for file in project.rglob('*.xye')}
    expected = {point['file'] + '.xye' for group in groups for point in group['points']}
    assert copies == expected, 'The saved joint series owns all four converted native files'
