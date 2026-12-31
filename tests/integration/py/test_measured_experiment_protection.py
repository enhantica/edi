# SPDX-License-Identifier: BSD-3-Clause
"""Public Python observation and instrument admission, and the CLI command surface."""

import hashlib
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
    r'|new experiment|measured|observations|calibrat'
)
OBSERVATIONS = proof.CW_OBSERVATIONS | {'time_of_flight': [2010.0, 2115.0, 2230.0]}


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
    data = bank.data
    if data is None:
        return None
    return tuple(data.axis()), tuple(data.intensity_meas), tuple(data.intensity_meas_su)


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
        'apparent_sizes',
        'crystallite',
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
        'linked_structure',
        'name',
        'neutron_scattering_length',
        'reflns_absences',
        'reflns_merge',
        'surface_roughness_type',
        'xray_dispersion',
        'xray_form_factor',
    }, 'Any new writable experiment property must be checked for lost data or calibration'
    before = columns(bank), bank.instrument.setup_wavelength.value if not tof else None
    for model in ('pitschke', 'suortti', 'none'):
        if tof and model != 'none':
            with pytest.raises(ValueError, match='constant-wavelength data only'):
                bank.surface_roughness_type = model
        else:
            bank.surface_roughness_type = model
        held = columns(bank), bank.instrument.setup_wavelength.value if not tof else None
        assert held == before, 'A roughness model keeps the measured data and the calibration'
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
def test_public_python_existing_experiment_admission(tmp_path, route):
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
    if route in {'add_from_cif_str', 'add_from_cif_path', 'add_from_edi_path'}:
        with pytest.raises(native.ERRORS, match=REFUSAL):
            operations[route]()
        assert list(collection.names) == ['bank'], (
            'A refused text import leaves the original experiment key'
        )
        assert (columns(bank), bank.instrument.setup_wavelength.value) == before, (
            'A refused text import preserves observations and the pre-existing instrument'
        )
        return

    operations[route]()
    expected_name = 'other' if route == 'project.experiment-other-name' else 'bank'
    replacement = project.experiment
    assert list(collection.names) == [expected_name], (
        'An ordinary Python upsert replaces the single row with the incoming identity'
    )
    if route == 'add_from_data_path':
        assert columns(replacement) == ((62, 63, 65), (25, 29, 19), (2, 3, 4)), (
            'Upserting from a data file installs its independent coordinates, counts and sigmas'
        )
    elif route == 'create':
        assert replacement.data is None, 'Creating under the same key installs a fresh empty row'
    else:
        assert replacement.instrument.setup_wavelength.value == pytest.approx(1.77), (
            'The ordinary replacement holds the incoming experiment and instrument values'
        )
        assert not replacement.data.intensity_meas, (
            'Replacing with a calculation-only experiment removes the previous measured counts'
        )


@pytest.mark.parametrize(
    ('axis', 'kind'), [('two_theta', edi.PdCwlData), ('time_of_flight', edi.PdTofData)]
)
@pytest.mark.parametrize('field', ['axis', 'intensity_meas', 'intensity_meas_su', 'data'])
@pytest.mark.parametrize('clear', [False, True], ids=['change', 'clear'])
def test_public_python_measured_columns_are_atomic(tmp_path, axis, kind, field, clear):
    project = measured(tof=axis == 'time_of_flight')
    bank = project.experiment
    held = bank.data
    instrument = bank.instrument.parameters
    before_instrument = [(parameter.name, parameter.value) for parameter in instrument]
    inputs = observations(axis)
    changed = {name: [value + 1 for value in values] for name, values in inputs.items()}
    if field == 'data':
        bank.data = None if clear else kind(**changed)
        expected = None if clear else tuple(map(tuple, changed.values()))
    else:
        field = axis if field == 'axis' else field
        incoming = (None if field == axis else []) if clear else changed[field]
        setattr(held, field, incoming)
        expected = tuple(map(tuple, (inputs | {field: incoming or []}).values()))
    if clear and field == axis:
        cleared = bank.data
        with pytest.raises(ValueError, match='exactly one of two_theta / time_of_flight'):
            cleared.axis()
        assert (tuple(cleared.intensity_meas), tuple(cleared.intensity_meas_su)) == expected[1:], (
            'Removing the axis leaves the independently stored counts and uncertainties'
        )
    else:
        assert columns(bank) == expected, (
            'The live write changes exactly the declared observation columns on the selected row'
        )
    assert [(parameter.name, parameter.value) for parameter in bank.instrument.parameters] == (
        before_instrument
    ), 'Observation writes preserve the existing instrument parameters'
    if clear:
        # A partial data object can be assembled column by column. Save a complete measured loop.
        bank.data = kind(**changed)
        expected = tuple(map(tuple, changed.values()))
    destination = tmp_path / 'saved'
    project.save_as(destination)
    assert columns(edi.Project.load(destination).experiment) == expected, (
        'Complete measured coordinates, counts and uncertainties survive Save and reopen'
    )


@pytest.mark.parametrize('tof', [False, True], ids=['cw', 'tof'])
@pytest.mark.parametrize('field', ['axis', 'intensity_meas', 'intensity_meas_su', 'data'])
def test_public_python_linked_observation_edits_survive_reopen(tmp_path, tof, field):
    folder = tmp_path / 'linked'
    initial(tof=tof).save_as(folder)
    path = folder / 'experiments/bank.edi'
    data_file = folder / 'patterns/bank.xye'
    data_file.parent.mkdir()
    axis, kind = ('time_of_flight', edi.PdTofData) if tof else ('two_theta', edi.PdCwlData)
    inputs = observations(axis)
    external = ''.join(
        f'{x:g} {count:g} {sigma:g}\n' for x, count, sigma in zip(*inputs.values(), strict=True)
    ).encode()
    data_file.write_bytes(external)
    text = re.sub(r'(?m)^_data_range\.[^\n]+\n', '', path.read_text())
    path.write_text(text + '\n_data_source.path patterns/bank.xye\n')
    project = edi.Project.load(folder)
    bank = project.experiment
    assert columns(bank) == tuple(map(tuple, inputs.values())), (
        'The fixture reads the independent linked pattern before editing'
    )

    changed = {name: [values[0] + 1, *values[1:]] for name, values in inputs.items()}
    if field == 'data':
        bank.data = kind(**changed)
        expected = changed
    else:
        field = axis if field == 'axis' else field
        setattr(bank.data, field, changed[field])
        expected = inputs | {field: changed[field]}
    edited = tuple(map(tuple, expected.values()))
    assert columns(bank) == edited, (
        'The write changes the requested observations and preserves the other columns'
    )

    project.save()
    assert data_file.read_bytes() == external, (
        'Saving edited observations preserves the linked source bytes'
    )
    data_file.unlink()
    assert columns(edi.Project.load(folder).experiment) == edited, (
        'The project reopens with its edited observations even when the linked source is absent'
    )


@pytest.mark.parametrize('tof', [False, True], ids=['cw', 'tof'])
def test_public_python_whole_pattern_replaces_collection_source(tmp_path, tof):
    folder = tmp_path / 'collection-linked'
    initial(tof=tof).save_as(folder)
    path = folder / 'experiments/bank.edi'
    axis, kind = ('time_of_flight', edi.PdTofData) if tof else ('two_theta', edi.PdCwlData)
    source = observations(axis)
    external = ''.join(
        f'{x:g} {count:g} {sigma:g}\n' for x, count, sigma in zip(*source.values(), strict=True)
    ).encode()
    digest = hashlib.sha256(external).hexdigest()
    text = re.sub(r'(?m)^_data_range\.[^\n]+\n', '', path.read_text())
    path.write_text(
        text + f'\n_data_source.collection_id independent-bank\n_data_source.digest {digest}\n'
    )

    project = edi.Project.load(folder)
    project.save()
    linked = proof.native_block(folder, 'bank')
    assert linked.find_value('_data_source.collection_id') == 'independent-bank' and (
        linked.find_value('_data_source.digest') == digest
    ), 'An unedited project retains the independently declared collection entry and digest'

    edited = {name: [values[0] + 1, *values[1:]] for name, values in source.items()}
    project.experiment.data = kind(**edited)
    project.save()
    saved = proof.native_block(folder, 'bank')
    assert not any(
        saved.find_value('_data_source.' + tag) for tag in ('collection_id', 'digest')
    ), 'Whole-pattern assignment clears the external collection declaration on Save'
    assert columns(edi.Project.load(folder).experiment) == tuple(map(tuple, edited.values())), (
        'The replacement observations reopen directly from the project without collection access'
    )


def test_public_python_first_live_observations_roundtrip(tmp_path):
    project = initial()
    data = project.experiment.data
    counts = [float(index % 7 + 11) for index in range(len(data.axis()))]
    sigmas = [float(index % 3 + 2) for index in range(len(data.axis()))]
    axis = list(data.axis())
    data.intensity_meas = counts
    data.intensity_meas_su = sigmas
    assert columns(project.experiment) == (tuple(axis), tuple(counts), tuple(sigmas)), (
        'The first live column writes make the calculation grid a measured experiment'
    )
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
        for state in ('file-fixed', 'file-free', 'legacy-lock')
    ]
    + [
        (route, state)
        for route in ('instrument-value', 'peak-value', 'instrument-free', 'peak-free')
        for state in ('file-fixed', 'legacy-lock')
    ],
)
def test_public_python_calibration_preserves_other_terms(tmp_path, state, route):
    project = initial()
    bank = project.experiment
    bank.xray_dispersion = 'none'
    bank.load_instrument_file(str(instrument_file(tmp_path)))
    if state == 'legacy-lock':
        folder = tmp_path / 'legacy'
        project.save_as(folder)
        path = folder / 'experiments/bank.edi'
        path.write_text(path.read_text() + '\n_instrument_file.locked yes\n')
        project = edi.Project.load(folder)
        bank = project.experiment
    if state == 'file-free':
        bank.instrument_profile.broad_gauss_w.free = True

    def calibration():
        wavelength = bank.instrument.setup_wavelength
        width = bank.instrument_profile.broad_gauss_w
        return (
            bank.instrument_file,
            None if wavelength is None else (wavelength.value, wavelength.free),
            None if width is None else (width.value, width.free),
        )

    before = calibration()
    wavelength = bank.instrument.setup_wavelength
    width = bank.instrument_profile.broad_gauss_w
    other = edi.ExperimentFactory.from_scratch(
        name='other',
        sample_form='powder',
        beam_mode='constant wavelength',
        radiation_probe='neutron',
    )
    operations = {
        'instrument-slot': (bank.instrument, 'setup_wavelength', None),
        'peak-slot': (bank.instrument_profile, 'broad_gauss_w', None),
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
    if route.endswith(('-value', '-free')):
        assert before[1][1] is False and before[2][1] is False, (
            'Both authored calibration terms must start fixed.'
        )
        owner, field, value = operations[route]
        setattr(owner, field, value)
        expected = list(before)
        index = 1 if route.startswith('instrument-') else 2
        expected[index] = (value, False) if field == 'value' else (before[index][0], True)
        assert calibration() == tuple(expected), (
            f'{route} must update only the selected ordinary calibration parameter.'
        )
        return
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
        'A type edit can succeed only when the calibration and Free flags survive'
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
        expected = {'fit', 'export', 'export-fullprof', 'instrument'}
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
    # bonds saves only the structure's bond rules and margin.
    expected |= {
        'bonds',
        'list-data',
        'download-data',
        'list-tutorials',
        'download-tutorial',
        'download-all-tutorials',
    }
    assert actions == expected, (
        'Every listed CLI command must be screened for experiment replacement'
    )
    assert subcommands == {'load', 'save'}, (
        'Instrument commands offer calibration loading and export'
    )


@pytest.mark.parametrize('surface', ['native', 'python'])
def test_cli_measured_experiment_accepts_instrument_replacement(tmp_path, surface):
    project = measured()
    folder = tmp_path / 'measured'
    project.save_as(folder)
    before = columns(project.experiment)
    replacement = proof.write_cw_irf(tmp_path / 'replacement.irf', replacement=True)
    result = cli(surface, 'instrument', 'load', str(folder), 'bank', str(replacement))
    assert result.returncode == 0, (
        f'{surface} must accept a replacement on a measured experiment: {result.stderr}'
    )
    saved = edi.Project.load(folder).experiment
    proof.assert_replacement_instrument(saved, replacement)
    assert columns(saved) == before, (
        f'{surface} must preserve the measured axis, intensities and uncertainties on disk'
    )
