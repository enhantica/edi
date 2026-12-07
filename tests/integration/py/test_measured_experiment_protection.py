# SPDX-License-Identifier: BSD-3-Clause
"""Public Python observation and instrument admission, and the CLI command surface."""

import inspect
import re
import subprocess
import sys

import edi
import pytest

from tests.fixtures import calibration_transitions as proof
from tests.fixtures import instrument_cif_source as native
from tests.fixtures import instrument_source_banks as banks

REFUSAL = (
    r'(?i)already exists|already holds|already in the project|existing experiment'
    r'|new experiment|measured|observations|calibrat|locked'
)
OBSERVATIONS = {
    'two_theta': [58.0, 61.0, 63.0],
    'time_of_flight': [2010.0, 2115.0, 2230.0],
    'intensity_meas': [70.0, 72.0, 69.0],
    'intensity_meas_su': [1.0, 3.0, 2.0],
}


def initial(*, tof=False):
    terms = (native.TOF_LAW if tof else native.CW_LAW) | native.sample_terms(tof)
    return native.make_project(native.cif_text(terms, {}), tof=tof, grid=native.default_grid(tof))


def observations(axis):
    return {name: OBSERVATIONS[name] for name in (axis, 'intensity_meas', 'intensity_meas_su')}


def measured(*, tof=False):
    project = initial(tof=tof)
    kind, axis = (edi.PdTofData, 'time_of_flight') if tof else (edi.PdCwlData, 'two_theta')
    project.experiment.data = kind(**observations(axis))
    return project


def columns(bank):
    return tuple(
        tuple(getattr(bank.data, column))
        for column in observations(
            'two_theta' if isinstance(bank.data, edi.PdCwlData) else 'time_of_flight'
        )
    )


def writers(view):
    def writes(name):
        descriptor = inspect.getattr_static(type(view), name)
        return isinstance(descriptor, property) and descriptor.fset is not None

    return {name for name in dir(view) if not name.startswith('_') and writes(name)}


def commands(view):
    return {
        name
        for name in dir(view)
        if not name.startswith('_') and callable(inspect.getattr_static(type(view), name))
    }


@pytest.mark.parametrize('tof', [False, True], ids=['cw', 'tof'])
def test_public_python_experiment_edit_inventory(tof):
    project = measured(tof=tof)
    bank = project.experiment
    actions = {
        'add',
        'add_from_cif_path',
        'add_from_cif_str',
        'add_from_data_path',
        'add_from_edi_path',
        'create',
        'clear',
        'items',
        'keys',
        'remove',
        'show_names',
        'values',
    }
    assert commands(project.experiments) == actions and not writers(project.experiments), (
        'Classify each collection action as insertion, explicit row deletion or readback'
    )
    assert '__setitem__' not in dir(project.experiments) and '__delitem__' in dir(
        project.experiments
    ), 'The collection admits explicit row deletion and exposes no indexed replacement'
    assert 'experiment' in writers(project) and 'experiments' not in writers(project), (
        'The singular project experiment setter is the project-level replacement entry to exercise'
    )
    assert commands(bank) == {
        'essential_values',
        'load_instrument_file',
        'save_instrument_file',
    }, 'Any added experiment command must be screened for observation and instrument replacement'
    assert writers(bank) == {
        'background',
        'background_origin',
        'background_terms',
        'background_type',
        'background_x_max',
        'background_x_min',
        'data',
        'dataset_weight',
        'excluded_reflections',
        'excluded_regions',
        'experiment_type',
        'instrument_locked',
        'linked_structure',
        'name',
        'neutron_scattering_length',
        'reflns_absences',
        'reflns_merge',
        'xray_dispersion',
        'xray_form_factor',
    }, 'Any new writable experiment property must be checked for lost data or calibration'
    axis = 'time_of_flight' if tof else 'two_theta'
    assert writers(bank.data) == set(observations(axis)) and commands(bank.data) == {'axis'}, (
        'All public observation-column writers are exercised and computed columns remain read-only'
    )
    instrument = (
        {
            'calib_d_to_tof_linear',
            'calib_d_to_tof_offset',
            'calib_d_to_tof_quadratic',
            'calib_d_to_tof_reciprocal',
            'setup_twotheta_bank',
        }
        if tof
        else {
            'calib_sample_displacement',
            'calib_sample_transparency',
            'calib_twotheta_offset',
            'setup_monochromator_twotheta',
            'setup_polarization_coefficient',
            'setup_wavelength',
            'setup_wavelength_2',
            'setup_wavelength_2_to_1_ratio',
        }
    )
    assert instrument | {'facility', 'name'} == writers(bank.instrument) and not commands(
        bank.instrument
    ), 'Every public instrument slot is inventoried so new write routes require a protection check'
    assert writers(bank.experiment_type) == {
        'beam_mode',
        'dimensionality',
        'polarisation',
        'radiation_probe',
        'sample_form',
        'scattering_type',
    }, 'New experiment-type writers must be checked for a discarded instrument or observations'


def alternate(folder, name='bank'):
    text = native.cif_text(native.CW_LAW | {native.WAVELENGTH: 1.77}, {})
    text = text.replace('data_bank', f'data_{name}', 1)
    text += (
        '\n_data_range.two_theta_min 52\n_data_range.two_theta_max 55\n'
        '_data_range.two_theta_step 1\n'
    )
    cif_path = folder / 'alternate.cif'
    edi_path = folder / 'alternate.edi'
    for path in (cif_path, edi_path):
        path.write_text(text)
    data_path = folder / 'alternate.xy'
    data_path.write_text('62 25 2\n63 29 3\n65 19 4\n')
    return text, cif_path, edi_path, data_path


@pytest.mark.parametrize(
    'route',
    [
        'add',
        'create',
        'add_from_cif_str',
        'add_from_cif_path',
        'add_from_edi_path',
        'add_from_data_path',
        'project.experiment',
        'project.experiment-other-name',
    ],
)
def test_public_python_existing_experiment_refuses_replacement(tmp_path, route):
    project = measured()
    bank = project.experiment
    before = columns(bank), bank.instrument.setup_wavelength.value
    text, cif, edi_file, data = alternate(tmp_path)
    collection = project.experiments
    operations = {
        'add': lambda: collection.add(edi.ExperimentFactory.from_cif_str(text)),
        'create': lambda: collection.create(name='bank', radiation_probe='xray'),
        'add_from_cif_str': lambda: collection.add_from_cif_str(text),
        'add_from_cif_path': lambda: collection.add_from_cif_path(cif),
        'add_from_edi_path': lambda: collection.add_from_edi_path(edi_file),
        'add_from_data_path': lambda: collection.add_from_data_path(
            name='bank',
            data_path=data,
            radiation_probe='xray',
            beam_mode='constant wavelength',
        ),
        'project.experiment': lambda: setattr(
            project, 'experiment', edi.ExperimentFactory.from_cif_str(text)
        ),
        'project.experiment-other-name': lambda: setattr(
            project,
            'experiment',
            edi.ExperimentFactory.from_cif_str(text.replace('data_bank', 'data_other', 1)),
        ),
    }
    with pytest.raises(native.ERRORS, match=REFUSAL):
        operations[route]()
    assert list(collection.names) == ['bank'], (
        'A refused overwrite leaves the original experiment key'
    )
    assert (
        columns(project.experiment),
        project.experiment.instrument.setup_wavelength.value,
    ) == before, 'A refused overwrite preserves measurements and the pre-existing instrument'


@pytest.mark.parametrize(
    ('axis', 'kind'), [('two_theta', edi.PdCwlData), ('time_of_flight', edi.PdTofData)]
)
@pytest.mark.parametrize('field', ['axis', 'intensity_meas', 'intensity_meas_su', 'data'])
@pytest.mark.parametrize('clear', [False, True], ids=['change', 'clear'])
def test_public_python_measured_columns_are_atomic(tmp_path, axis, kind, field, clear):
    project = measured(tof=axis == 'time_of_flight')
    bank = project.experiment
    held = bank.data
    before = columns(bank)
    inputs = observations(axis)
    changed = {name: [value + 1 for value in values] for name, values in inputs.items()}
    if field == 'data':
        owner, field, incoming = bank, 'data', None if clear else kind(**changed)
    else:
        owner = held
        field = axis if field == 'axis' else field
        incoming = (None if field == axis else []) if clear else changed[field]
    with pytest.raises(native.ERRORS, match=REFUSAL):
        setattr(owner, field, incoming)
    assert columns(bank) == before, (
        'A refused write preserves all observation columns on the live row'
    )
    destination = tmp_path / 'saved'
    project.save_as(destination)
    assert columns(edi.Project.load(destination).experiment) == before, (
        'A refused write preserves coordinates, counts and uncertainties after reopen'
    )


@pytest.mark.parametrize('field', ['two_theta', 'intensity_meas', 'intensity_meas_su'])
def test_public_python_linked_observations_remain_authoritative(tmp_path, field):
    folder = tmp_path / 'linked'
    initial().save_as(folder)
    path = folder / 'experiments/bank.edi'
    data_file = folder / 'patterns/bank.xye'
    data_file.parent.mkdir()
    data_file.write_text('58 70 1\n61 72 3\n63 69 2\n')
    text = re.sub(r'(?m)^_data_range\.[^\n]+\n', '', path.read_text())
    path.write_text(text + '\n_data_source.path patterns/bank.xye\n')
    project = edi.Project.load(folder)
    data = project.experiment.data
    before = tuple(tuple(values) for values in observations('two_theta').values())
    assert columns(project.experiment) == before, (
        'The fixture reads the independent linked pattern'
    )
    values = getattr(data, field)
    values[0] += 5
    with pytest.raises(native.ERRORS, match=REFUSAL):
        setattr(data, field, values)
    assert columns(project.experiment) == before, (
        'Reading or assigning a Python column cannot change any linked observation in memory'
    )
    project.save_as(tmp_path / 'saved')
    assert columns(edi.Project.load(tmp_path / 'saved').experiment) == before, (
        'The measured pattern remains identical after saving and reopening a linked experiment'
    )


def test_public_python_first_live_observations_roundtrip(tmp_path):
    project = initial()
    data = project.experiment.data
    counts = [float(index % 7 + 11) for index in range(len(data.axis()))]
    sigmas = [float(index % 3 + 2) for index in range(len(data.axis()))]
    axis = list(data.axis())
    diagnostic = ''
    try:
        data.intensity_meas = counts
    except native.ERRORS as refusal:
        diagnostic = str(refusal)
    if diagnostic:
        assert re.search(r'(?i)data|measured|observations', diagnostic), (
            f'The first live write must name how the observations are admitted: {diagnostic}'
        )
        assert not len(data.intensity_meas), (
            'Refusing a first leaf write leaves the grid unmeasured'
        )
        detached = edi.PdCwlData(two_theta=axis, intensity_meas=[], intensity_meas_su=[])
        detached.intensity_meas = counts
        detached.intensity_meas_su = sigmas
        project.experiment.data = detached
    else:
        data.intensity_meas_su = sigmas
    destination = tmp_path / 'saved'
    project.save_as(destination)
    saved = edi.Project.load(destination).experiment.data
    assert (list(saved.intensity_meas), list(saved.intensity_meas_su)) == (counts, sigmas), (
        'Writing the first live measurements and their uncertainties must survive Save and reopen'
    )


def instrument_file(folder, *, tof=False):
    name = 'irf-crossover-keeps-both-zeros' if tof else 'irf-cw-preserves-receiver-shifts'
    case = next(case for case in banks.CASES if case.name == name)
    source = banks.source_path(folder, case)
    source.write_text(case.text)
    return source


@pytest.mark.parametrize(
    ('route', 'state'),
    [
        (route, state)
        for route in ('instrument-slot', 'peak-slot', 'type-slot', 'type-leaf')
        for state in ('file-locked', 'file-unlocked', 'explicit-lock')
    ]
    + [
        (route, state)
        for route in ('instrument-value', 'peak-value', 'instrument-free', 'peak-free')
        for state in ('file-locked', 'explicit-lock')
    ],
)
def test_public_python_cannot_clear_calibration(tmp_path, state, route):
    project = initial()
    bank = project.experiment
    if state.startswith('file'):
        bank.load_instrument_file(str(instrument_file(tmp_path)))
    bank.instrument_locked = state != 'file-unlocked'

    def calibration():
        wavelength = bank.instrument.setup_wavelength
        width = bank.peak.broad_gauss_w
        return (
            bank.instrument_file,
            bank.instrument_locked,
            None if wavelength is None else (wavelength.value, wavelength.free),
            None if width is None else (width.value, width.free),
        )

    before = calibration()
    wavelength = bank.instrument.setup_wavelength
    width = bank.peak.broad_gauss_w
    other = edi.ExperimentFactory.from_scratch(
        name='other',
        sample_form='powder',
        beam_mode='constant wavelength',
        radiation_probe='neutron',
    )
    operations = {
        'instrument-slot': (bank.instrument, 'setup_wavelength', None),
        'peak-slot': (bank.peak, 'broad_gauss_w', None),
        'instrument-value': (wavelength, 'value', wavelength.value + 0.02),
        'peak-value': (width, 'value', width.value + 0.02),
        'instrument-free': (wavelength, 'free', True),
        'peak-free': (width, 'free', True),
        'type-slot': (bank, 'experiment_type', other.experiment_type),
        'type-leaf': (
            bank.experiment_type,
            'radiation_probe',
            other.experiment_type.radiation_probe,
        ),
    }
    try:
        setattr(*operations[route])
    except native.ERRORS as refusal:
        diagnostic = str(refusal)
        assert re.search(REFUSAL, diagnostic), (
            f'{route} must explain calibration protection: {diagnostic}'
        )
    else:
        assert route.startswith('type-'), (
            f'{route} must name why an authored term cannot be cleared or edited'
        )
    assert calibration() == before, (
        'A type edit can succeed only when its calibration and lock survive'
    )


def cli(surface, *args):
    if surface == 'native':
        return proof.cli(*args)
    return subprocess.run(
        [sys.executable, '-m', 'edi', *args],
        capture_output=True,
        text=True,
        timeout=15,
        check=False,
    )


@pytest.mark.parametrize('surface', ['native', 'python'])
def test_cli_experiment_command_inventory(surface):
    root, instrument = (
        cli(surface, *args).stdout
        for args in [
            ('--help',),
            ('instrument', '--help'),
        ]
    )
    if surface == 'native':
        actions = set(re.findall(r'(?m)^\s*(?:Usage: )?edi ([\w-]+)', root))
        subcommands = set(re.findall(r'(?m)^\s*(?:Usage: )?edi instrument ([\w-]+)', instrument))
        expected = {'fit', 'export-fullprof', 'instrument'}
    else:
        actions = set(re.search(r'\{(fit,[^}]+)\}', root)[1].split(','))
        subcommands = set(re.findall(r'^ {4}([\w-]+)\s{2,}', instrument, re.MULTILINE))
        expected = {
            'fit',
            'calc',
            'export',
            'undo',
            'instrument',
            'collection',
            'magnetic',
            'report',
        }
    expected |= {
        'list-data',
        'download-data',
        'list-tutorials',
        'download-tutorial',
        'download-all-tutorials',
    }
    assert actions == expected, (
        'Every listed CLI command must be screened for experiment replacement'
    )
    assert subcommands == {'load', 'save', 'lock', 'unlock'}, (
        'Instrument commands offer first load, export and explicit Lock/Unlock'
    )


@pytest.mark.parametrize('surface', ['native', 'python'])
def test_cli_measured_experiment_refuses_instrument_load(tmp_path, surface):
    project = measured()
    folder = tmp_path / 'measured'
    project.save_as(folder)
    before = {
        path.relative_to(folder): path.read_bytes() for path in folder.rglob('*') if path.is_file()
    }
    initial_file = instrument_file(tmp_path)
    result = cli(surface, 'instrument', 'load', str(folder), 'bank', str(initial_file))
    assert result.returncode != 0 and re.search(REFUSAL, result.stderr), (
        f'{surface} must explain its post-measurement instrument load refusal: {result.stderr}'
    )
    after = {
        path.relative_to(folder): path.read_bytes() for path in folder.rglob('*') if path.is_file()
    }
    assert after == before, (
        f'{surface} must leave every project file unchanged after refusing the load'
    )
