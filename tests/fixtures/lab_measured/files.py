"""Small made-up PANalytical, Rigaku, STOE and ILL files, laid out by the published sources.

XRDML follows Malvern Panalytical's XRDMeasurement schemas (1.0 to 1.7 and 2.0 to 2.3): in 1.x
the scan holds `intensities` (counts times the beam attenuation factor), in 2.x `counts` (as
received, before the factor). RAS and RASX follow the self-describing headers that GSAS-II,
Profex and openreadout read. STOE RAW follows the offsets Profex and xrdpattern read. The ILL
layouts are FullProf's Ins=3, Ins=6 and Ins=5 as WinPLOTR's user guide gives them.
"""

import io
import struct
import zipfile


def write(directory, name, contents):
    file = directory / name
    file.write_bytes(contents if isinstance(contents, bytes) else contents.encode('latin-1'))
    return file


def _numbers(values):
    return ' '.join(f'{value:g}' for value in values)


def _wavelength(item):
    return (
        '<usedWavelength intended="K-Alpha">'
        f'<kAlpha1 unit="Angstrom">{item.get("alpha1", 1.540598)}</kAlpha1>'
        f'<kAlpha2 unit="Angstrom">{item.get("alpha2", 1.544426)}</kAlpha2>'
        '<kBeta unit="Angstrom">1.392250</kBeta>'
        f'<ratioKAlpha2KAlpha1>{item.get("ratio", 0.5)}</ratioKAlpha2KAlpha1>'
        '</usedWavelength>'
    )


def _xrdml_scan(scan, major):
    values = scan['values']
    if 'positions' in scan:
        two_theta = f'<listPositions>{_numbers(scan["positions"])}</listPositions>'
    else:
        two_theta = (
            f'<startPosition>{scan["start"]}</startPosition>'
            f'<endPosition>{scan["end"]}</endPosition>'
        )
    parts = [
        (
            f'<positions axis="{scan.get("position_axis", "2Theta")}" unit="deg">'
            f'{two_theta}</positions>'
        ),
        '<positions axis="Omega" unit="deg"><commonPosition>5.0</commonPosition></positions>',
    ]
    if 'factor' in scan:
        parts.append(
            f'<commonBeamAttenuationFactor>{scan["factor"]}</commonBeamAttenuationFactor>'
        )
    if 'factors' in scan:
        parts.append(
            f'<beamAttenuationFactors>{_numbers(scan["factors"])}</beamAttenuationFactors>'
        )
    if 'divergence' in scan:
        parts.append(
            f'<commonDivergenceCorrection>{scan["divergence"]}</commonDivergenceCorrection>'
        )
    if 'times' in scan:
        parts.append(f'<countingTimes unit="seconds">{_numbers(scan["times"])}</countingTimes>')
    else:
        parts.append(
            f'<commonCountingTime unit="seconds">{scan.get("time", 1.0)}</commonCountingTime>'
        )
    tag = 'intensities' if major == 1 else 'counts'
    parts.append(f'<{tag} unit="counts">{_numbers(values)}</{tag}>')
    return (
        f'<scan appendNumber="0" mode="Continuous" scanAxis="{scan.get("axis", "Gonio")}"'
        ' status="Completed"><header>'
        '<startTimeStamp>2024-03-08T11:13:20+01:00</startTimeStamp>'
        '<author><name>made up</name></author></header>'
        f'<dataPoints>{"".join(parts)}</dataPoints></scan>'
    )


def xrdml(measurements, *, version='1.5', root='xrdMeasurements', sample='made up'):
    """An XRDML document: a list of measurements, each a dict with its scans and wavelengths.

    A measurement may give alpha1, alpha2, ratio and measurement_type. Each scan gives values
    and either start and end or positions, and optionally time or times, factor or factors,
    divergence, axis (the scanAxis) and position_axis.
    """
    major = int(version.split('.')[0])
    namespace = f'http://www.xrdml.com/XRDMeasurement/{version}'
    body = []
    for item in measurements:
        scans = ''.join(_xrdml_scan(scan, major) for scan in item['scans'])
        body.append(
            f'<xrdMeasurement measurementType="{item.get("measurement_type", "Scan")}"'
            ' status="Completed" sampleMode="Reflection">'
            f'{_wavelength(item)}'
            '<incidentBeamPath><xRayTube id="1" name="made up tube">'
            f'<anodeMaterial>{item.get("anode", "Cu")}</anodeMaterial></xRayTube>'
            f'</incidentBeamPath>{scans}</xrdMeasurement>'
        )
    return (
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        f'<{root} xmlns="{namespace}" status="Completed">'
        f'<sample type="To be analyzed"><id>{sample}</id><name>{sample}</name></sample>'
        f'{"".join(body)}</{root}>\n'
    ).encode()


RAS_DEFAULTS = {
    'FILE_SAMPLE': 'made up',
    'HW_XG_TARGET_NAME': 'Cu',
    'HW_XG_WAVE_LENGTH_ALPHA1': '1.540593',
    'HW_XG_WAVE_LENGTH_ALPHA2': '1.544414',
    'MEAS_SCAN_AXIS_X': 'TwoThetaTheta',
    'MEAS_SCAN_MODE': 'CONTINUOUS',
    'MEAS_SCAN_STEP': '0.0200',
    'MEAS_SCAN_SPEED': '2.0000',
    'MEAS_SCAN_SPEED_UNIT': 'deg/min',
    'MEAS_SCAN_START_TIME': '03/07/2025 13:28:15',
    'MEAS_SCAN_UNIT_X': 'deg',
    'MEAS_SCAN_UNIT_Y': 'counts',
}


def ras(scans):
    """A RAS file: each scan is a dict of rows (x, y[, factor]) and header overrides."""
    lines = ['*RAS_DATA_START']
    for scan in scans:
        rows = scan['rows']
        header = {**RAS_DEFAULTS, 'MEAS_DATA_COUNT': str(len(rows)), **scan.get('header', {})}
        lines.append('*RAS_HEADER_START')
        lines += [f'*{key} "{value}"' for key, value in header.items() if value is not None]
        lines += ['*RAS_HEADER_END', '*RAS_INT_START']
        lines += [' '.join(f'{v:.4f}' for v in (row + (1,))[:3]) for row in rows]
        lines.append('*RAS_INT_END')
    lines.append('*RAS_DATA_END')
    return ('\r\n'.join(lines) + '\r\n').encode('latin-1')


RASX_DEFAULTS = {
    'AxisName': 'TwoThetaTheta',
    'Mode': 'CONTINUOUS',
    'Step': '0.0200',
    'Speed': '2.0000',
    'SpeedUnit': 'deg/min',
    'PositionUnit': 'deg',
    'IntensityUnit': 'counts',
}


def _rasx_conditions(scan):
    info = {**RASX_DEFAULTS, **scan.get('scan', {})}
    wave = scan.get('wave_type')
    wave_type = '' if wave is None else f'<WaveType>{wave}</WaveType>'
    fields = ''.join(f'<{key}>{value}</{key}>' for key, value in info.items() if value is not None)
    return (
        '﻿<?xml version="1.0" encoding="utf-8"?>\r\n'
        '<MeasurementConditions><GeneralInformation>'
        f'<SampleName>{scan.get("sample", "made up")}</SampleName></GeneralInformation>'
        '<HardwareConfig><XrayGenerator><TargetName>Cu</TargetName>'
        f'{wave_type}'
        f'<WavelengthKalpha1>{scan.get("alpha1", "1.540593")}</WavelengthKalpha1>'
        f'<WavelengthKalpha2>{scan.get("alpha2", "1.544414")}</WavelengthKalpha2>'
        '</XrayGenerator></HardwareConfig>'
        f'<ScanInformation>{fields}</ScanInformation></MeasurementConditions>'
    ).encode()


def _member(name):
    # A fixed time keeps the archive's bytes the same on every run.
    return zipfile.ZipInfo(name, date_time=(2026, 1, 1, 0, 0, 0))


def rasx(scans, *, numbers=None, drop=()):
    """A RASX archive: scan k goes to Data<numbers[k]>; members named in drop are left out."""
    numbers = numbers or list(range(len(scans)))
    buffer = io.BytesIO()
    with zipfile.ZipFile(buffer, 'w', zipfile.ZIP_DEFLATED) as archive:
        root = ''.join(f'<Data{k} Type="Profile" />' for k in numbers)
        archive.writestr(_member('root.xml'), f'﻿<Root Version="1.1.0.0">{root}</Root>')
        for k, scan in zip(numbers, scans, strict=True):
            profile = ''.join(
                '\t'.join(
                    f'{v:.4f}' if i == 0 else f'{v:g}' for i, v in enumerate((row + (1,))[:3])
                )
                + '\r\n'
                for row in scan['rows']
            )
            members = {
                f'Data{k}/Profile{k}.txt': ('﻿' + profile).encode(),
                f'Data{k}/MesurementConditions{k}.xml': _rasx_conditions(scan),
            }
            for name, data in members.items():
                if name not in drop:
                    archive.writestr(_member(name), data)
    return buffer.getvalue()


def stoe_raw(start, step, counts, *, points=None, end=None, magic=b'RAW_1.06Powdat', blocks=None):
    """A STOE RAW_1.06Powdat file of one range: a 2048-byte file header, then a 512-byte
    range header at 2048 (u16 points at +34, f32 start +44, end +52, step +60) and i32
    counts. Byte 496 holds the size of the range's data in 512-byte blocks, rounded up and
    without the range header, as the real file has it (5404 points of 4 bytes, 43 blocks)."""
    points = len(counts) if points is None else points
    end = start + (points - 1) * step if end is None else end
    size = 4 * len(counts)
    head = bytearray(2048)
    head[: len(magic)] = magic
    head[16:31] = b'12-Dec-26 10:00'
    head[496] = blocks if blocks is not None else -(-size // 512)
    rng = bytearray(512)
    struct.pack_into('<H', rng, 34, points)
    struct.pack_into('<f', rng, 44, start)
    struct.pack_into('<f', rng, 52, end)
    struct.pack_into('<f', rng, 60, step)
    data = struct.pack(f'<{len(counts)}i', *counts)
    padding = bytes(-len(data) % 512)
    return bytes(head + rng) + data + padding


def _pairs(pairs, width):
    return [
        ''.join(f'{w:2d}{y:{width}d}' for w, y in pairs[i : i + 10])
        for i in range(0, len(pairs), 10)
    ]


def ill_ins3(start, step, pairs, *, points=None, runs=1):
    """FullProf Ins=3 (D1B, D20): run count, date line, numors, nine-plus numbers (field 3 the
    2theta start, field 9 the step), the point count, then rows of 10(i2,f8.0) pairs w, y."""
    points = len(pairs) if points is None else points
    lines = [
        f'{runs:5d}',
        ' 12-DEC-26 10:00:00  MADEUP     made-up pattern',
        '  1  10001    10002',
        (
            f'{1500000:12d}.{600:9d}.{start:9.3f}{0:9.3f}{0:9.3f}{0:9.3f}{0:9.3f}{0:9.3f}'
            f'{step:9.3f}{1.4:9.3f}{1.488:9.3f}{1.422:9.3f}'
        ),
        f'{points:4d} 0.000E+00 0.000E+00 CALIBRATED WITH VANA',
        *_pairs(pairs, 8),
    ]
    return '\n'.join(lines) + '\n'


def ill_ins6(start, step, pairs, *, monitors=(1000.0, 1000.0), temperature=300.0):
    """FullProf Ins=6 (D1A, D2B): title, a fixed-width line with the step in columns 17-24,
    the 2theta start, Monitor1 Monitor2 Tsample Tregulation, rows of 10(i2,f6.0), then -1000."""
    lines = [
        'made-up D2B pattern',
        f'{100:8d}{0:8d}{step:8.3f}{10:8d}{0:8d}{0:8d}',
        f'{start:8.3f}',
        f'{monitors[0]:8.0f}.{monitors[1]:7.0f}.{temperature:8.2f}{0:8.2f}',
        *_pairs(pairs, 6),
        '   -1000',
        '  -10000',
    ]
    return '\n'.join(lines) + '\n'


def ill_ins5(start, step, values, *, sigmas=None, monitors=(1000.0, 1000.0), points=None):
    """FullProf Ins=5: three text lines; n, two numbers, ivari, Monitor1, Monitor2; start, step,
    end; n values in 10f8; when ivari is not 0, n uncertainties follow in the same layout."""
    points = len(values) if points is None else points
    end = start + (len(values) - 1) * step
    ivari = 0 if sigmas is None else 1
    lines = [
        'D1A5 Title: made-up pattern',
        '     Ident:           10001 to  10002',
        'made-up pattern                                                         2theta',
        f'{points:6d}{-1.0:11.3f}{100.0:10.3f}{ivari:5d}{monitors[0]:10.1f}{monitors[1]:12.1f}',
        f'{start:10.4f}{step:10.4f}{end:10.4f}',
    ]
    for block in [values] + ([sigmas] if sigmas is not None else []):
        lines.extend(
            ''.join(f'{v:8.1f}' for v in block[i : i + 10]) for i in range(0, len(block), 10)
        )
    return '\n'.join(lines) + '\n'
