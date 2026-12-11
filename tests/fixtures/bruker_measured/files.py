"""Small made-up Bruker RAW and BRML files, laid out by the published readers.

Offsets follow xylib's bruker_raw.cpp (versions 1 to 4, its version 3 after the
DIFFRAC plus XCH manual, appendix A), with the version 3 scan type and record
mask as geddes and openreadout read them, and the BRML members and data views
as openreadout describes them. Integers and floats are little-endian.
"""

import io
import struct
import zipfile
from xml.sax.saxutils import escape


def _put(buffer, offset, fmt, *values):
    struct.pack_into('<' + fmt, buffer, offset, *values)


def _text(buffer, offset, size, value):
    raw = value.encode('ascii')[:size]
    buffer[offset : offset + len(raw)] = raw


def write(directory, name, contents):
    file = directory / name
    file.write_bytes(contents)
    return file


def raw_v1(ranges, *, repeat_magic=True):
    """Version 1: 'RAW ' then ranges of a 152-byte header and f32 counts.

    Each range is a dict: start, step, counts, and optionally time, alpha1,
    alpha2, sample. A later range repeats 'RAW ' when repeat_magic is set; the
    early DIFFRAC-AT files did not.
    """
    out = bytearray(b'RAW ')
    for index, item in enumerate(ranges):
        if index and repeat_magic:
            out += b'RAW '
        head = bytearray(152)
        counts = item['counts']
        _put(head, 0, 'I', item.get('points', len(counts)))
        _put(head, 4, 'f', item.get('time', 1.0))
        _put(head, 8, 'f', item['step'])
        _put(head, 12, 'I', 0)
        _put(head, 20, 'f', item['start'])
        _put(head, 24, 'f', item['start'] / 2)
        _put(head, 28, 'f', -1e6)
        _put(head, 32, 'f', -1e6)
        _text(head, 36, 32, item.get('sample', 'made up'))
        _put(head, 68, 'f', item.get('alpha1', 1.5406))
        _put(head, 72, 'f', item.get('alpha2', 1.54439))
        _put(head, 148, 'I', 1 if index + 1 < len(ranges) else 0)
        out += head + struct.pack(f'<{len(counts)}f', *counts)
    return bytes(out)


def raw_v2(ranges, *, alpha1=1.5406, alpha2=1.54439, ratio=0.5, anode='Cu'):
    """Version 2: a 256-byte file header, then ranges of a 64-byte header and f32 counts."""
    out = bytearray(256)
    _text(out, 0, 4, 'RAW2')
    _put(out, 4, 'H', len(ranges))
    _text(out, 168, 20, '01/02/03 04:05:06')
    _text(out, 188, 2, anode)
    _put(out, 190, 'f', alpha1)
    _put(out, 194, 'f', alpha2)
    _put(out, 198, 'f', ratio)
    for item in ranges:
        counts = item['counts']
        head = bytearray(64)
        _put(head, 0, 'H', 64)
        _put(head, 2, 'H', item.get('points', len(counts)))
        _put(head, 8, 'f', item.get('time', 1.0))
        _put(head, 12, 'f', item['step'])
        _put(head, 16, 'f', item['start'])
        _put(head, 46, 'H', item.get('kelvin', 0))
        out += head + struct.pack(f'<{len(counts)}f', *counts)
    return bytes(out)


def raw_v3(
    ranges,
    *,
    alpha1=1.5406,
    alpha2=1.54439,
    ratio=0.5,
    anode='Cu',
    magic='RAW1.01',
    trailing=b'',
):
    """Version 3: a 712-byte file header, then ranges of a 304-byte header.

    A range with positions (the measured 2theta of every point) sets bit 0 of
    the mask at +248 and writes 12-byte records: f32 counts, then f64 2theta.
    'record' overrides the record size at +252, 'scan_type' the code at +196.
    """
    out = bytearray(712)
    _text(out, 0, 8, magic)
    _put(out, 8, 'I', 1)
    _put(out, 12, 'I', len(ranges))
    _text(out, 16, 10, '01/02/03')
    _text(out, 26, 10, '04:05:06')
    _text(out, 326, 60, 'made up')
    _text(out, 608, 4, anode)
    _put(out, 616, 'd', (2 * alpha1 + alpha2) / 3)
    _put(out, 624, 'd', alpha1)
    _put(out, 632, 'd', alpha2)
    _put(out, 648, 'd', ratio)
    for item in ranges:
        counts = item['counts']
        positions = item.get('positions')
        head = bytearray(304)
        _put(head, 0, 'I', 304)
        _put(head, 4, 'I', item.get('points', len(counts)))
        _put(head, 8, 'd', item['start'] / 2)
        _put(head, 16, 'd', item['start'])
        _put(head, 176, 'd', item['step'])
        _put(head, 192, 'f', item.get('time', 1.0))
        _put(head, 196, 'I', item.get('scan_type', 0))
        _put(head, 212, 'f', item.get('kelvin', 0.0))
        _put(head, 248, 'I', 1 if positions else 0)
        _put(head, 252, 'I', item.get('record', 12 if positions else 4))
        _put(head, 256, 'I', 0)
        out += head
        if positions:
            for count, position in zip(counts, positions, strict=True):
                out += struct.pack('<fd', count, position)
        else:
            out += struct.pack(f'<{len(counts)}f', *counts)
    return bytes(out) + trailing


def _segment(kind, body_size):
    segment = bytearray(body_size)
    _put(segment, 0, 'II', kind, body_size)
    return segment


def raw_v4(ranges, *, alpha1=1.5406, alpha2=1.54439, ratio=0.5, anode='Cu', sample='made up'):
    """Version 4: a 61-byte header, metadata segments, then ranges.

    Segment kind 10 holds a named text, kind 30 the tube's wavelengths. A range
    is a 160-byte header starting with kind 0, then no drive records, then f32
    counts. 'scan' is the range's scan text at +32.
    """
    out = bytearray(61)
    _text(out, 0, 8, 'RAW4.00')
    _text(out, 12, 12, '01/02/2003')
    _text(out, 24, 10, '04:05:06')
    text = _segment(10, 36 + 16)
    _text(text, 12, 24, 'SAMPLEID')
    _text(text, 36, 16, sample)
    out += text
    tube = _segment(30, 120)
    _put(tube, 72, 'd', (2 * alpha1 + alpha2) / 3 if alpha2 else alpha1)
    _put(tube, 80, 'd', alpha1)
    _put(tube, 88, 'd', alpha2)
    _put(tube, 104, 'd', ratio)
    _text(tube, 116, 4, anode)
    out += tube
    for item in ranges:
        counts = item['counts']
        head = bytearray(160)
        _put(head, 0, 'I', 0)
        _text(head, 32, 24, item.get('scan', 'Locked Coupled'))
        _put(head, 72, 'd', item['start'])
        _put(head, 80, 'd', item['step'])
        _put(head, 88, 'I', item.get('points', len(counts)))
        _put(head, 92, 'f', item.get('time', 1.0))
        _put(head, 112, 'd', alpha1)
        _put(head, 136, 'I', item.get('record', 4))
        _put(head, 140, 'I', 0)
        out += head + struct.pack(f'<{len(counts)}f', *counts)
    return bytes(out)


def _value(number):
    return repr(float(number)) if isinstance(number, float) else str(number)


def _route(scan, flag):
    """One DataRoute: MeasuredTime and AbsorptionFactor when given, then 2theta, theta, counts."""
    columns = []
    views = []
    if 'times' in scan:
        views.append(
            f'<RawDataView xsi:type="FixedRawDataView" Start="{len(columns)}" Length="1" '
            'LogicName="MeasuredTime" Unit="s" />'
        )
        columns.append(scan['times'])
    if 'factors' in scan:
        views.append(
            f'<RawDataView xsi:type="FixedRawDataView" Start="{len(columns)}" Length="1" '
            'LogicName="AbsorptionFactor" Unit="" />'
        )
        columns.append(scan['factors'])
    x = scan['two_theta']
    axis = scan.get('axis', 'TwoTheta')
    views.append(
        f'<RawDataView xsi:type="VaryingRawDataView" Start="{len(columns)}" Length="2">'
        '<Varying xsi:type="VaryingStepData2D" LogicName="ScanAxes" VectorLength="2">'
        f'<FieldDefinitions FieldName="{axis}" AxisId="{axis}"><VisibleName>{axis}</VisibleName>'
        '</FieldDefinitions>'
        '<FieldDefinitions FieldName="Theta" AxisId="Theta"><VisibleName>Theta</VisibleName>'
        '</FieldDefinitions><BlankingValue>-9999</BlankingValue></Varying></RawDataView>'
    )
    columns.extend((x, [value / 2 for value in x]))
    size = scan.get('size', (1, 1))
    values = scan['values']
    width = size[0] * size[1]
    views.append(
        f'<RawDataView xsi:type="RecordedRawDataView" Start="{len(columns)}" Length="{width}" '
        'MeasuredDataIndex="0"><Recording VisibleName="Detector" LogicName="ScanCounter" '
        'Category="Count"><Unit Prefix="None" Base="Counts" />'
        f'<Size><X>{size[0]}</X><Y>{size[1]}</Y></Size>'
        '<BlankingValue>-9999</BlankingValue></Recording></RawDataView>'
    )
    columns.extend([values] * width)
    rows = scan.get('rows', len(x))
    datum = ''.join(
        '<Datum>' + ','.join(_value(column[i]) for column in columns) + '</Datum>\n'
        for i in range(rows)
    )
    points = scan.get('points', len(x))
    return (
        f'<DataRoute RouteFlag="{flag}" ProcLevel="0" ProcLevelPre="0">'
        '<ScanInformation ScanName="LockedCoupled" VisibleName="Coupled TwoTheta/Theta">'
        f'<MeasurementPoints>{points}</MeasurementPoints>'
        f'<TimePerStep>{_value(scan.get("time_per_step", 1))}</TimePerStep>'
        '<ScanAxes><ScanAxisInfo AxisId="TwoTheta" AxisName="TwoTheta" Unit="°">'
        f'<Unit Prefix="None" Base="Degree" /><Start>{x[0]}</Start><Stop>{x[-1]}</Stop>'
        '<Increment>0</Increment></ScanAxisInfo></ScanAxes></ScanInformation>\n'
        + datum
        + '<DataViews>'
        + ''.join(views)
        + '</DataViews></DataRoute>'
    )


def raw_data_xml(scan, *, alpha1=1.5406, alpha2=1.54439, ratio=0.5, anode='Cu'):
    """One RawData member. 'decoy' adds a calculated route before the measured one."""
    routes = ''
    if 'decoy' in scan:
        routes += _route(scan['decoy'], 'Calculated')
    routes += _route(scan, 'Measured')
    return (
        '<?xml version="1.0"?>\n'
        '<RawData xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" '
        'xmlns:xsd="http://www.w3.org/2001/XMLSchema">'
        '<MeasurementStatus>Measured</MeasurementStatus>'
        '<TimeStampStarted>2003-02-01T04:05:06+00:00</TimeStampStarted>'
        f'<DataRoutes>{routes}</DataRoutes>'
        '<FixedInformation><Instrument xsi:type="GoniometerInfo"><PrimaryTracks><TrackInfoData>'
        '<MountedOptics><InfoData xsi:type="TubeMountInfoData"><Tube LogicName="Tube">'
        f'<WaveLengthAlpha1 Unit="Å" Value="{alpha1}" />'
        f'<WaveLengthAlpha2 Unit="Å" Value="{alpha2}" />'
        f'<WaveLengthRatio Unit="" Value="{ratio}" />'
        f'<TubeMaterial>{escape(anode)}</TubeMaterial>'
        '</Tube></InfoData></MountedOptics></TrackInfoData></PrimaryTracks></Instrument>'
        '</FixedInformation></RawData>\n'
    )


def _member(name):
    """A fixed time stamp, so the same scans always give the same bytes."""
    info = zipfile.ZipInfo(name, date_time=(2003, 2, 1, 4, 5, 6))
    info.compress_type = zipfile.ZIP_DEFLATED
    return info


def brml(scans, *, listed=None, container=True, members=None, **tube):
    """A BRML zip: Experiment0/DataContainer.xml listing Experiment0/RawData<k>.xml.

    'listed' names the members the container lists (default: one per scan),
    'members' the ones actually written (default: the same), so a listed member
    can be left out.
    """
    names = [f'Experiment0/RawData{index}.xml' for index in range(len(scans))]
    listed = names if listed is None else listed
    members = names if members is None else members
    buffer = io.BytesIO()
    with zipfile.ZipFile(buffer, 'w', zipfile.ZIP_DEFLATED) as archive:
        if container:
            archive.writestr(
                _member('Experiment0/DataContainer.xml'),
                '<?xml version="1.0"?>\n<DataContainer '
                'xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" '
                f'RawDataLength="{len(listed)}"><RawDataReferenceList>'
                + ''.join(f'<string>{name}</string>' for name in listed)
                + '</RawDataReferenceList><MeasurementInfo SampleName="made up" />'
                '</DataContainer>\n',
            )
        for name, scan in zip(names, scans, strict=True):
            if name in members:
                archive.writestr(_member(name), raw_data_xml(scan, **tube))
        archive.writestr(
            _member('experimentCollection.xml'), '<?xml version="1.0"?>\n<Experiments />\n'
        )
    return buffer.getvalue()
