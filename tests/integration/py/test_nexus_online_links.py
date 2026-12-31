"""Load reduced NeXus examples and compare their values with independent references."""

import importlib
import json
import math
import shutil

import gemmi
import pytest

from tests.fixtures.online_links.project import (
    FIXTURE,
    SCAN,
    digest,
    link_experiment,
    scan_project,
    tag_value,
)


def edi():
    return importlib.import_module('edi')


def read_data(name, path=None):
    if path is None:
        path = FIXTURE / f'{name}.h5'
    return edi().ExperimentFactory.from_data_path(
        name=name,
        data_path=path,
        sample_form='powder',
        beam_mode='constant wavelength',
        radiation_probe='neutron',
        scattering_type='bragg',
    )


def test_public_nexus_axis_and_counts():
    recorded = json.loads((FIXTURE / 'public_nexus.json').read_text())
    data = read_data('public_replay').data
    observed = sorted(zip(data.two_theta, data.intensity_meas, strict=True))
    expected = sorted(zip(recorded['axis'], recorded['counts'], strict=True))
    assert observed == expected, 'Generic NXdata preserves the published degree and counts pairs'


def test_nexus_reciprocal_axis_and_wavelength_units():
    experiment = read_data('q_nm')
    expected = [math.degrees(2 * math.asin(q * 1.5406 / (4 * math.pi))) for q in (2.0, 3.5)]
    assert list(experiment.data.two_theta) == pytest.approx(expected, abs=1e-8), (
        'Q converts to twice the Bragg angle using the independently known wavelength'
    )
    assert experiment.instrument.setup_wavelength.value == pytest.approx(1.5406), (
        'The measured 0.15406 nm wavelength becomes 1.5406 Å'
    )
    assert list(experiment.data.intensity_meas_su) == [2.5, 6.25], (
        'Signal-specific NXdata errors are standard uncertainties'
    )


@pytest.mark.parametrize(
    ('name', 'diagnostic'),
    [
        ('q_unreachable', r'(?is)(?=.*5\.3)(?=.*(?:unreachable|Bragg|asin))'),
        ('q_no_units', r'(?is)(?=.*wavelength)(?=.*unit)'),
        ('missing_signal', r'(?i)signal'),
    ],
)
def test_nexus_reports_the_malformed_field(tmp_path, name, diagnostic):
    path = tmp_path / 'input.h5'
    shutil.copyfile(FIXTURE / f'{name}.h5', path)
    with pytest.raises((ValueError, RuntimeError), match=diagnostic):
        read_data(name, path)


@pytest.mark.parametrize(
    ('name', 'expected_axis'), [('edges', [10.05, 10.2]), ('centres', [10.04, 10.21])]
)
def test_nexus_histogram_axis_and_plain_data_error_parity(tmp_path, name, expected_axis):
    plain = tmp_path / 'reference.xy'
    plain.write_text(f'{expected_axis[0]} 100\n{expected_axis[1]} 400\n')
    reference = read_data('reference', plain).data
    actual = read_data(name).data
    assert list(actual.two_theta) == pytest.approx(expected_axis, abs=1e-10), (
        'The reader uses centres when supplied and midpoints for a bin-edge-only axis'
    )
    assert list(actual.intensity_meas) == [100.0, 400.0], (
        'The axis convention keeps its bin counts'
    )
    assert list(actual.intensity_meas_su) == list(reference.intensity_meas_su), (
        'The NeXus and plain two-column readers use the same missing-error convention'
    )


@pytest.mark.parametrize('key', ['00007', '43802', '7'])
def test_local_series_open_defers_template_key_validation_until_use(tmp_path, key):
    destination = tmp_path / 'source'
    scan_project(destination, template=key)
    # Keep the recorded size while making an early HDF5 read fail.
    hdf5 = destination / SCAN / 'series.h5'
    hdf5.parent.mkdir(parents=True)
    series = (FIXTURE / 'series.h5').read_bytes()
    hdf5.write_bytes(bytes(len(series)))
    link_experiment(
        destination,
        path=f'{SCAN}/series.h5',
        member='/entry/data/I',
        digest=digest(series),
    )
    project = edi().Project.load(destination)
    saved = tmp_path / 'saved'
    project.save_as(saved)
    assert tag_value(saved, '_sequential_fit.template_file') == key, (
        'Readback preserves a syntactically valid HDF5 key without enumerating the dataset'
    )
    assert tag_value(saved, '_data_source.member') == '/entry/data/I', (
        'The saved project retains the selected HDF5 dataset'
    )
    if key != '00007':
        for exact in (hdf5, saved / SCAN / 'series.h5'):
            exact.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(FIXTURE / 'series.h5', exact)
        with pytest.raises((ValueError, RuntimeError), match=rf'(?<!\d){key}(?!\d)'):
            project.analysis.fit(verbosity='off')


def test_series_file_beside_the_project_survives_a_save_in_place(tmp_path):
    source = tmp_path / 'source'
    scan_project(source, template='00007')
    analysis = source / 'analysis/analysis.edi'
    text = analysis.read_text()
    declared = f'_sequential_fit.data_dir {SCAN}\n'
    assert text.count(declared) == 1, 'The scan declares its data folder once'
    analysis.write_text(text.replace(declared, '_sequential_fit.data_dir .\n'))
    series = (FIXTURE / 'series.h5').read_bytes()
    file = source / 'series.h5'
    file.write_bytes(series)
    link_experiment(source, path='series.h5', member='/entry/data/I', digest=digest(series))
    project = edi().Project.load(source)
    project.metadata.title = 'saved in place'
    project.save()
    assert file.read_bytes() == series, 'Saving in place keeps every byte of the series file'
    reopened = edi().Project.load(source)
    assert reopened.metadata.title == 'saved in place', 'The save in place wrote the change'
    assert tag_value(source, '_data_source.member') == '/entry/data/I', (
        'The saved project still names the dataset that holds its points'
    )


def test_linked_series_round_trip_keeps_member_and_block_table(tmp_path):
    source = tmp_path / 'source'
    scan_project(source, template=None)
    series = (FIXTURE / 'series.h5').read_bytes()
    checksum = digest(series)
    member = '/entry/data/I'
    table = f'edi-blocks/1\n{len(series)} {checksum} 4194304\n{checksum}\n'
    table_digest = digest(table.encode())
    link_experiment(
        source,
        url='https://example.invalid/series.h5',
        digest=checksum,
        bytes=len(series),
        member=member,
        blocks_digest=table_digest,
    )
    with (source / 'experiments/d20.edi').open('a', encoding='utf-8') as stream:
        stream.write(f'_data_source.blocks\n;{table}\n;\n')

    tags = ('member', 'blocks_digest', 'blocks')
    for name in ('saved', 'reopened'):
        destination = tmp_path / name
        edi().Project.load(source).save_as(destination)
        document = gemmi.cif.read_file(str(destination / 'experiments/d20.edi'))
        experiment = document.sole_block()
        observed = tuple(
            gemmi.cif.as_string(experiment.find_value(f'_data_source.{tag}') or '') for tag in tags
        )
        assert observed == (member, table_digest, table), (
            'The selected dataset, table digest and exact table text stay on the same saved link'
        )
        source = destination


def test_nonnumeric_hdf5_template_key_is_refused_at_open(tmp_path):
    destination = tmp_path / 'source'
    scan_project(destination, template='x7')
    link_experiment(destination, path=f'{SCAN}/series.h5', member='/entry/data/I')
    with pytest.raises((ValueError, RuntimeError), match=r'(?is)(?=.*template)(?=.*x7)'):
        edi().Project.load(destination)


def read_tof(name):
    return edi().ExperimentFactory.from_data_path(
        name=name,
        data_path=FIXTURE / f'{name}.h5',
        sample_form='powder',
        beam_mode='time-of-flight',
        radiation_probe='neutron',
        scattering_type='bragg',
    )


def test_nexus_tof_bank_calibration_and_units():
    experiment = read_tof('tof_bank')
    bank = experiment.instrument
    linear = bank.calib_d_to_tof_linear.value
    quadratic = bank.calib_d_to_tof_quadratic.value
    offset = bank.calib_d_to_tof_offset.value
    reciprocal = bank.calib_d_to_tof_reciprocal.value
    assert (linear, quadratic, offset, reciprocal) == pytest.approx((
        7476.91,
        -1.54,
        -9.29,
        0.0,
    )), 'The detector coefficients use microseconds and Å, including the absent reciprocal term'
    assert bank.setup_twotheta_bank.value == pytest.approx(144.845), (
        'The loaded instrument uses the detector bank scattering angle'
    )
    spacing = 2.0
    tof = linear * spacing + quadratic * spacing**2 + offset + reciprocal / spacing
    assert tof == pytest.approx(14938.37), 'The sampled detector calibration preserves its TOF'
    assert list(experiment.data.time_of_flight) == [10000.0, 15000.0], (
        'The NeXus TOF axis remains in microseconds'
    )


def test_nexus_missing_tof_unit_names_detector_field():
    with pytest.raises(
        (ValueError, RuntimeError), match=r'(?is)(?=.*instrument/bank1/difc)(?=.*unit)'
    ):
        read_tof('tof_missing_unit')
