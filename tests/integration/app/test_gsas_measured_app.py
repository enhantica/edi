"""GSAS observations through the desktop project's ordinary load routes."""

import json
import re

import pytest

from tests.fixtures.gsas_measured.patterns import CENTRED, GEOMETRY, centred_pattern, write_pattern
from tests.integration.app.online_load_host import run_online_host

OTHER = ((1210, 10, 1), (1230, 15, 1), (1250, 20, 1))


def inputs(mailbox, project):
    source = mailbox / 'inputs'
    source.mkdir(parents=True)
    metadata = '# Temp = 287.375\n' + GEOMETRY
    single = write_pattern(source, 'centre.gss', centred_pattern(metadata=metadata))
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
    (mailbox / 'gsas.json').write_text(
        json.dumps({
            'project': project.as_uri(),
            'single': single.as_uri(),
            'banked': banked.as_uri(),
            'good': [file.as_uri() for file in good],
            'bad': [file.as_uri() for file in bad],
            'rows': CENTRED,
            'otherRows': OTHER,
            'replacement': replacement.as_uri(),
            'thermal': [file.as_uri() for file in thermal],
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
        'temperature_scan',
    ],
)
def test_desktop_gsas_load(tmp_path, case):
    mailbox, project = tmp_path / 'host', tmp_path / 'project'
    original = inputs(mailbox, project)
    with run_online_host(
        mailbox, load_groups_only=True, session_type='GsasMeasuredSession', failure_entries=False
    ) as host:
        host.check(case)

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
            assert re.search(r'(?im)^#.*(?:angle|tth|2theta).*\b76\.25\b', comments), (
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
