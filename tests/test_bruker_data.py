# SPDX-License-Identifier: BSD-3-Clause
"""Bruker RAW and BRML files load as measured data (ADR-0138).

Each file is written here byte by byte from the layout in the ADR, and every expected value is
worked out by hand from what was written: x from the start and step, the uncertainty the square
root of the counts.
"""

from __future__ import annotations

import struct
import zipfile
from pathlib import Path

import edi
import pytest

XRAY = {'sample_form': 'powder', 'beam_mode': 'constant wavelength', 'radiation_probe': 'xray'}


def _load(path: Path, **kind: str) -> edi.BraggPdExperiment:
    return edi.ExperimentFactory.from_data_path(name='lab', data_path=path, **(kind or XRAY))


def _banks(path: Path) -> list[edi.BraggPdExperiment]:
    return edi.ExperimentFactory.banks_from_data_path(
        name='lab', data_path=path, beam_mode='constant wavelength', radiation_probe='xray'
    )


def _points(experiment: edi.BraggPdExperiment) -> list[tuple[float, float, float]]:
    data = experiment.data
    return list(
        zip(
            list(data.two_theta),
            list(data.intensity_meas),
            list(data.intensity_meas_su),
            strict=True,
        )
    )


def _pad(data: bytes, size: int) -> bytes:
    assert len(data) <= size
    return data + b'\0' * (size - len(data))


def _floats(values: list[float]) -> bytes:
    return b''.join(struct.pack('<f', v) for v in values)


# Version 1: 'RAW ', then per range a 152-byte header and its float counts.
def _raw1_range(points: list[float], start: float, step: float, more: int, name: bytes) -> bytes:
    header = bytearray(152)
    struct.pack_into('<I', header, 0, len(points))
    struct.pack_into('<f', header, 4, 2.0)  # seconds per step
    struct.pack_into('<f', header, 8, step)
    struct.pack_into('<f', header, 20, start)
    header[36 : 36 + len(name)] = name
    struct.pack_into('<f', header, 68, 1.5)  # K-alpha 1
    struct.pack_into('<f', header, 72, 1.75)  # K-alpha 2, without a ratio
    struct.pack_into('<I', header, 148, more)
    return bytes(header) + _floats(points)


def _raw2(ranges: list[tuple[list[float], float, float]], ratio: float) -> bytes:
    head = bytearray(256)
    head[0:4] = b'RAW2'
    struct.pack_into('<H', head, 4, len(ranges))
    struct.pack_into('<f', head, 190, 1.5)
    struct.pack_into('<f', head, 194, 1.75)
    struct.pack_into('<f', head, 198, ratio)
    body = b''
    for points, start, step in ranges:
        header = bytearray(48)
        struct.pack_into('<HH', header, 0, 48, len(points))
        struct.pack_into('<fff', header, 8, 1.0, step, start)
        struct.pack_into('<H', header, 46, 300)
        body += bytes(header) + _floats(points)
    return bytes(head) + body


def _raw3(
    points: list[float],
    start: float,
    step: float,
    *,
    scan_type: int = 0,
    angles: list[float] | None = None,
    drop: int = 0,
) -> bytes:
    head = bytearray(712)
    head[0:7] = b'RAW1.01'
    struct.pack_into('<I', head, 12, 1)
    head[326:332] = b'sample'
    struct.pack_into('<ddd', head, 624, 1.5, 1.75, 1.4)
    struct.pack_into('<d', head, 648, 0.5)
    header = bytearray(304)
    struct.pack_into('<II', header, 0, 304, len(points))
    struct.pack_into('<d', header, 16, start)
    struct.pack_into('<d', header, 176, step)
    struct.pack_into('<f', header, 192, 1.0)
    struct.pack_into('<I', header, 196, scan_type)
    struct.pack_into('<f', header, 212, 295.0)
    if angles is None:
        struct.pack_into('<II', header, 248, 0, 4)
        data = _floats(points)
    else:
        struct.pack_into('<II', header, 248, 1, 12)
        data = b''.join(struct.pack('<fd', y, x) for y, x in zip(points, angles, strict=True))
    raw = bytes(head) + bytes(header) + data
    return raw[: len(raw) - drop]


def _raw4(
    points: list[float], start: float, step: float, *, record: int = 4, two_lines: bool
) -> bytes:
    head = _pad(b'RAW4.00', 61)
    text = bytearray(36 + 8)
    struct.pack_into('<II', text, 0, 10, len(text))
    text[12:20] = b'SAMPLEID'
    text[36:42] = b'quartz'
    tube = bytearray(120)
    struct.pack_into('<II', tube, 0, 30, 120)
    struct.pack_into(
        '<ddddd', tube, 72, 1.5, 1.5, 1.75 if two_lines else 0.0, 1.4, 0.5 if two_lines else 0.0
    )
    tube[116:118] = b'Cu'
    header = bytearray(160)
    header[32:46] = b'Locked Coupled'
    struct.pack_into('<ddI', header, 72, start, step, len(points))
    struct.pack_into('<f', header, 92, 1.0)
    struct.pack_into('<II', header, 136, record, 0)
    data = b''.join(struct.pack('<f', y) + b'\0' * (record - 4) for y in points)
    return head + bytes(text) + bytes(tube) + bytes(header) + data


def _raw_data(datum: str, columns: str, points: int) -> str:
    return f"""<?xml version="1.0"?>
<RawData xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance">
  <DataRoutes>
    <DataRoute RouteFlag="Measured">
      <ScanInformation VisibleName="Coupled TwoTheta/Theta">
        <MeasurementPoints>{points}</MeasurementPoints>
      </ScanInformation>
      {datum}
      <DataViews>{columns}</DataViews>
    </DataRoute>
  </DataRoutes>
  <FixedInformation>
    <Instrument>
      <WaveLengthAlpha1 Unit="Å" Value="1.5" />
      <WaveLengthAlpha2 Unit="Å" Value="1.75" />
      <WaveLengthRatio Unit="" Value="0.5" />
    </Instrument>
  </FixedInformation>
</RawData>
"""


COLUMNS = """
<RawDataView xsi:type="FixedRawDataView" Start="0" Length="1" LogicName="MeasuredTime" />
<RawDataView xsi:type="FixedRawDataView" Start="1" Length="1" LogicName="AbsorptionFactor" />
<RawDataView xsi:type="VaryingRawDataView" Start="2" Length="2">
  <Varying>
    <FieldDefinitions FieldName="TwoTheta" />
    <FieldDefinitions FieldName="Theta" />
  </Varying>
</RawDataView>
<RawDataView xsi:type="RecordedRawDataView" Start="4" Length="1">
  <Recording><Unit Base="Counts" /><Size><X>{x}</X><Y>1</Y></Size></Recording>
</RawDataView>
"""


def _brml(
    path: Path,
    scans: list[list[str]],
    *,
    listed: int | None = None,
    channels: int = 1,
    timed: bool = True,
) -> Path:
    members = [f'Experiment0/RawData{k}.xml' for k in range(len(scans))]
    references = ''.join(
        f'<string>{m.replace("/", chr(92))}</string>' for m in members[: listed or len(scans)]
    )
    if listed:
        references += '<string>Experiment0\\RawData9.xml</string>'
    with zipfile.ZipFile(path, 'w') as archive:
        archive.writestr(
            'Experiment0/DataContainer.xml',
            f'<?xml version="1.0"?><DataContainer><RawDataReferenceList>{references}'
            '</RawDataReferenceList></DataContainer>',
        )
        for member, rows in zip(members, scans, strict=True):
            datum = ''.join(f'<Datum>{row}</Datum>' for row in rows)
            columns = COLUMNS.format(x=channels)
            if not timed:
                columns = columns.replace('LogicName="MeasuredTime"', 'LogicName="Unused"')
            archive.writestr(member, _raw_data(datum, columns, len(rows)))
    return path


def test_a_version_1_file_gives_its_steps_counts_and_first_wavelength(tmp_path: Path) -> None:
    path = tmp_path / 'one.raw'
    path.write_bytes(b'RAW ' + _raw1_range([4.0, 9.0, 16.0], 10.0, 0.5, 0, b'sample'))
    experiment = _load(path)
    assert _points(experiment) == [(10.0, 4.0, 2.0), (10.5, 9.0, 3.0), (11.0, 16.0, 4.0)]
    assert experiment.instrument.setup_wavelength.value == 1.5


def test_a_version_1_file_of_two_ranges_with_the_repeated_magic_gives_two_scans(
    tmp_path: Path,
) -> None:
    path = tmp_path / 'two.raw'
    first = _raw1_range([1.0, 4.0], 10.0, 0.5, 1, b'a')
    second = _raw1_range([25.0], 30.0, 0.25, 0, b'b')
    path.write_bytes(b'RAW ' + first + b'RAW ' + second)
    first_scan, second_scan = _banks(path)
    assert first_scan.name == 'lab_scan1'
    assert second_scan.name == 'lab_scan2'
    assert _points(first_scan) == [(10.0, 1.0, 1.0), (10.5, 4.0, 2.0)]
    assert _points(second_scan) == [(30.0, 25.0, 5.0)]


def test_a_version_2_file_gives_both_tube_lines_and_its_ranges(tmp_path: Path) -> None:
    path = tmp_path / 'two.raw'
    path.write_bytes(_raw2([([9.0, 36.0], 20.0, 0.25), ([49.0], 40.0, 0.5)], 0.5))
    first, second = _banks(path)
    assert _points(first) == [(20.0, 9.0, 3.0), (20.25, 36.0, 6.0)]
    assert _points(second) == [(40.0, 49.0, 7.0)]
    assert first.instrument.setup_wavelength.value == 1.5
    assert first.instrument.setup_wavelength_2.value == 1.75
    assert first.instrument.setup_wavelength_2_to_1_ratio.value == 0.5


def test_a_version_3_file_with_a_constant_step(tmp_path: Path) -> None:
    path = tmp_path / 'three.raw'
    path.write_bytes(_raw3([100.0, 64.0, 0.0, 1.0], 5.0, 0.125))
    experiment = _load(path)
    # A point of no counts is left out, as from every data file.
    assert _points(experiment) == [(5.0, 100.0, 10.0), (5.125, 64.0, 8.0), (5.375, 1.0, 1.0)]
    assert experiment.instrument.setup_wavelength_2.value == 1.75


def test_a_version_3_file_with_the_measured_angle_at_each_point(tmp_path: Path) -> None:
    path = tmp_path / 'measured.raw'
    path.write_bytes(_raw3([4.0, 9.0, 16.0], 5.0, 0.1, angles=[5.0, 5.3, 5.31]))
    assert _points(_load(path)) == [(5.0, 4.0, 2.0), (5.3, 9.0, 3.0), (5.31, 16.0, 4.0)]


def test_a_version_4_file_of_one_wavelength_sets_no_second_line(tmp_path: Path) -> None:
    path = tmp_path / 'four.raw'
    path.write_bytes(_raw4([81.0, 121.0], 15.0, 0.5, two_lines=False))
    experiment = _load(path)
    assert _points(experiment) == [(15.0, 81.0, 9.0), (15.5, 121.0, 11.0)]
    assert experiment.instrument.setup_wavelength.value == 1.5
    assert experiment.instrument.setup_wavelength_2_to_1_ratio.value == 0.0


def test_a_version_4_file_of_two_lines(tmp_path: Path) -> None:
    path = tmp_path / 'four.raw'
    path.write_bytes(_raw4([81.0], 15.0, 0.5, two_lines=True))
    experiment = _load(path)
    assert experiment.instrument.setup_wavelength_2.value == 1.75
    assert experiment.instrument.setup_wavelength_2_to_1_ratio.value == 0.5


def test_a_brml_file_takes_counts_times_the_absorber_factor_and_the_time_of_each_point(
    tmp_path: Path,
) -> None:
    # time, absorber factor, 2-theta, theta, counts times factor
    constant = ['2,1,10.0,5.0,25', '2,4,10.5,5.25,36']
    varying = ['1,1,20.0,10.0,16', '4,1,20.5,10.25,64']
    first, second = _banks(_brml(tmp_path / 'scans.brml', [constant, varying]))
    # 36 stored with a factor of 4 is 9 counts, so the uncertainty is 4 * sqrt(9).
    assert _points(first) == [(10.0, 25.0, 5.0), (10.5, 36.0, 12.0)]
    # Points counted for 1 s and 4 s are per second.
    assert _points(second) == [(20.0, 16.0, 4.0), (20.5, 16.0, 2.0)]
    assert first.instrument.setup_wavelength_2.value == 1.75


def test_a_brml_scan_without_a_counting_time_keeps_its_counts(tmp_path: Path) -> None:
    # The first column is no longer the time, so 2 and 4 must not divide the counts.
    (scan,) = _banks(
        _brml(tmp_path / 'untimed.brml', [['2,1,10.0,5.0,25', '4,1,10.5,5.25,36']], timed=False)
    )
    assert _points(scan) == [(10.0, 25.0, 5.0), (10.5, 36.0, 6.0)]


@pytest.mark.parametrize(
    ('content', 'reason'),
    [
        (_raw3([4.0, 9.0], 5.0, 0.1, drop=2), r'Bruker RAW version 3\).*truncated'),
        (_raw3([4.0, 9.0], 5.0, 0.1, scan_type=3), r'Bruker RAW version 3\).*does not move 2θ'),
        (_raw3([4.0, 9.5], 5.0, 0.1), r'Bruker RAW version 3\).*not a number of counts'),
        (
            _raw4([4.0], 15.0, 0.5, record=8, two_lines=True),
            r'Bruker RAW version 4\).*records of 8 bytes',
        ),
        (_pad(b'RAW3.00', 300), "Bruker RAW file of version 'RAW3.00'"),
    ],
)
def test_a_raw_file_that_cannot_be_decided_is_refused(
    tmp_path: Path, content: bytes, reason: str
) -> None:
    path = tmp_path / 'refused.raw'
    path.write_bytes(content)
    with pytest.raises((ValueError, RuntimeError, OSError), match=reason):
        _load(path)


def test_a_raw_file_of_another_maker_is_not_read_as_bruker(tmp_path: Path) -> None:
    path = tmp_path / 'other.raw'
    path.write_bytes(_pad(b'RAW_1.06STADI', 300))
    assert not edi._is_bruker_data_file(str(path))
    with pytest.raises((ValueError, RuntimeError, OSError)):
        _load(path)


@pytest.mark.parametrize(
    ('build', 'reason'),
    [
        (lambda p: _brml(p, [['1,1,10,5,4']], listed=1), r'Bruker BRML\).*incomplete'),
        (lambda p: _brml(p, [['1,1,10,5,4']], channels=1280), r'Bruker BRML\).*detector frame'),
        (
            lambda p: _brml(p, [['1,1,10,5,4', '1,1,10.1,5.05,9.5']]),
            r'Bruker BRML\).*not a number of counts',
        ),
    ],
)
def test_a_brml_file_that_cannot_be_decided_is_refused(tmp_path: Path, build, reason: str) -> None:
    with pytest.raises((ValueError, RuntimeError, OSError), match=reason):
        _load(build(tmp_path / 'refused.brml'))


def test_a_brml_scan_missing_points_is_refused(tmp_path: Path) -> None:
    path = _brml(tmp_path / 'short.brml', [['1,1,10,5,4', '1,1,10.1,5.05,9']])
    with zipfile.ZipFile(path) as archive:
        members = {name: archive.read(name) for name in archive.namelist()}
    text = members['Experiment0/RawData0.xml'].decode()
    members['Experiment0/RawData0.xml'] = text.replace(
        '<MeasurementPoints>2<', '<MeasurementPoints>3<'
    ).encode()
    with zipfile.ZipFile(path, 'w') as archive:
        for name, data in members.items():
            archive.writestr(name, data)
    with pytest.raises((ValueError, RuntimeError, OSError), match='truncated'):
        _load(path)


def test_a_time_of_flight_experiment_refuses_a_bruker_file(tmp_path: Path) -> None:
    path = tmp_path / 'four.raw'
    path.write_bytes(_raw4([81.0], 15.0, 0.5, two_lines=True))
    with pytest.raises((ValueError, RuntimeError, OSError), match='constant wavelength'):
        _load(path, sample_form='powder', beam_mode='time-of-flight', radiation_probe='neutron')
