"""Exercise the shared file menu and the app's original reader dispatch."""

import json
import shutil

import pytest

from tests.fixtures.gsas_measured.patterns import CENTRED, GEOMETRY, centred_pattern, write_pattern
from tests.fixtures.load_file_families import INSTRUMENT, POWDER, REFLECTIONS
from tests.integration.app.online_load_host import ROOT, run_online_host


def prepare_inputs(mailbox):
    files = mailbox / 'inputs'
    files.mkdir()
    text_rows = [[21.5, 37, 1.25], [22.75, 43, 2.5], [25.125, 29, 1.5]]
    write_pattern(
        files, 'values.xye', ''.join(' '.join(map(str, row)) + '\n' for row in text_rows)
    )
    low_angle_rows = [[1.5, 37, 1.25], [2.75, 43, 2.5], [4.125, 29, 1.5]]
    write_pattern(
        files, 'low-angle.xye', ''.join(' '.join(map(str, row)) + '\n' for row in low_angle_rows)
    )

    shutil.copyfile(files / 'values.xye', files / 'second.xye')
    for name, lift in [('first-replacement.xye', 100), ('second-replacement.xye', 200)]:
        write_pattern(files, name, ''.join(f'{x} {y + lift} {su}\n' for x, y, su in text_rows))
    write_pattern(files, 'corrupt.xye', 'This file contains no observations.\n')
    write_pattern(files, 'uncalibrated.gsa', centred_pattern())

    selections = {}
    for count in (1, 2):
        folder = mailbox / f'{count}-data-files'
        folder.mkdir()
        paths = []
        for index in range(count):
            path = folder / f'added-{index}.xye'
            path.write_text(f'21.5 {70 + index} 1\n22.75 {80 + index} 1\n25.125 {90 + index} 1\n')
            paths.append(path.as_uri())
        selections[count] = {'folder': folder.as_uri(), 'files': paths}

    # A scan links every such file of its folder, so its two patterns have a folder of their own.
    scan = mailbox / 'scan-files'
    scan.mkdir()
    selections['scan'] = [
        shutil.copyfile(files / name, scan / name).as_uri()
        for name in ('values.xye', 'second.xye')
    ]

    # SaveGSS RALF/FXYE names the 20 microsecond bins. Its Mantid header records that the stored
    # intensities and uncertainties are rates multiplied by 20; CENTRED is the input witness.
    gsas = centred_pattern(metadata=GEOMETRY)
    for name in ('values.gsa', 'bank.raw', 'bank.txt'):
        write_pattern(files, name, gsas)

    # build_nexus.py writes these HDF5 datasets with h5py; h5dump independently reads them
    # as two explicit centres and their counts. Without stored sigma, the counts are Poisson.
    for name in ('values.hdf', 'renamed.dat'):
        shutil.copyfile(ROOT / 'tests/fixtures/online_links/centres.h5', files / name)

    instrument = ROOT / 'tests/fixtures/instrument_resolution'
    for name in ('beam.instprm', 'beam.foreign'):
        shutil.copyfile(instrument / 'gsas2_hb2a.instprm', files / name)
    shutil.copyfile(instrument / 'fullprof/cw-1/lab6.irf', files / 'beam.irf')
    shutil.copyfile(ROOT / 'tests/fixtures/sample_broadening/tof.instprm', files / 'tof.instprm')
    maud = ROOT / 'tests/fixtures/maud_asymmetry/default.par'
    for name in ('beam.par', 'maud.cif'):
        shutil.copyfile(maud, files / name)
    for name, zero in [('beam.prm', 0.0), ('offset.prm', 500.0)]:
        write_pattern(
            files,
            name,
            'INS   BANK  1\n'
            'INS   HTYPE   PNCR\n'
            f'INS  1 ICONS{1.01:10.4f}{0.0:10.4f}{zero:10.4f}\n'
            'INS  1PRCF      2    5   0.001000\n'
            'INS  1PRCF 1   120.0   10.0   280.0    1.4\n'
            'INS  1PRCF 2     2.0\n',
        )
    # Edi writes its own instrument file as .edi and still reads the .cif of earlier versions.
    for name, wavelength in [('beam.cif', 1.2345), ('beam.edi', 1.3456)]:
        write_pattern(
            files,
            name,
            'data_bank\n_edi.schema_version 6\n'
            '_experiment_type.sample_form powder\n'
            '_experiment_type.scattering_type bragg\n'
            "_experiment_type.beam_mode 'constant wavelength'\n"
            '_experiment_type.radiation_probe xray\n'
            '_peak_profile.function cwl_tch_pseudo_voigt\n'
            f'_instrument.setup_wavelength {wavelength}\n'
            '_instrument_profile.broad_gauss_u 0.012\n'
            '_instrument_profile.broad_gauss_v 0\n'
            '_instrument_profile.broad_gauss_w 0.028\n'
            '_instrument_profile.broad_lorentz_x 0.02\n'
            '_instrument_profile.broad_lorentz_y 0.014\n'
            '_instrument_profile.broad_lorentz_z 0.031\n',
        )
    reflections = [[1, 0, 0, 37, 2], [1, 1, 0, 48, 3], [1, 1, 1, 53, 4]]
    write_pattern(
        files,
        'values.hkl',
        ''.join(' '.join(map(str, row)) + '\n' for row in reflections),
    )
    gsas_reference = json.loads((instrument / 'gsas-reference.json').read_text(encoding='utf-8'))
    values = gsas_reference['profiles'][0]['instrument']
    return {
        'families': {'powder': POWDER, 'single crystal': REFLECTIONS, 'instrument': INSTRUMENT},
        'directory': files.as_uri(),
        'selections': selections,
        'paths': {file.name: file.as_uri() for file in files.iterdir()},
        'rows': {
            'text': text_rows,
            'lowAngle': low_angle_rows,
            'gsas': CENTRED,
            'nexus': [[10.04, 100, 10], [10.21, 400, 20]],
        },
        'reflections': reflections,
        'instrument': {
            'instprm': {
                'setup_wavelength': values['Lam'],
                'calib_twotheta_offset': values['Zero'],
            },
            'irf': {'setup_wavelength': 1.54056},
            'prm': {'setup_wavelength': 1.01},
            'maud': {'setup_wavelength': 1.5405982},
            'maud-under-cif': {'setup_wavelength': 1.5405982},
            'cif': {'setup_wavelength': 1.2345},
            'edi': {'setup_wavelength': 1.3456},
        },
    }


def prepared_mailbox(tmp_path_factory):
    mailbox = tmp_path_factory.mktemp('load-file-menu')
    (mailbox / 'load-files.json').write_text(json.dumps(prepare_inputs(mailbox)), encoding='utf-8')
    return mailbox


@pytest.fixture(scope='module')
def load_file_host(tmp_path_factory):
    mailbox = prepared_mailbox(tmp_path_factory)
    with run_online_host(
        mailbox, load_groups_only=True, session_type='LoadFileMenuSession', failure_entries=False
    ) as host:
        yield host


@pytest.mark.parametrize(
    'route',
    [
        'table-load',
        'table-replace',
        'instrument-cell',
        'create-data',
        'create-instrument',
        'reflections',
    ],
)
def test_load_file_entry_points_show_shared_family_rows(load_file_host, route):
    load_file_host.check('families', route)


@pytest.fixture(scope='module')
def workflow_host(tmp_path_factory):
    mailbox = prepared_mailbox(tmp_path_factory)
    with run_online_host(
        mailbox, session_type='LoadFileMenuSession', failure_entries=False, request_timeout=90
    ) as host:
        host.check('prepare_datasets')
        yield host


def test_datasets_add_opens_the_shared_measured_menu(workflow_host):
    workflow_host.check('families', 'datasets-add')

    checks = [('separate_files', state) for state in ('ordinary', 'replace-scan')]
    checks += [
        ('add_intent', f'{source}-{amount}')
        for source in ('file', 'folder')
        for amount in ('one', 'many')
    ]
    failures = []
    for case, state in checks:
        try:
            workflow_host.check(case, state)
        except AssertionError as error:
            failures.append(str(error))
    assert not failures, 'Every picker mode and pending Add is exercised: ' + '\n'.join(failures)


@pytest.mark.parametrize('kind', ['powder', 'single crystal', 'instrument'])
def test_family_choices_limit_the_real_file_dialog(load_file_host, kind):
    load_file_host.check('filters', kind)


@pytest.mark.parametrize(
    'source',
    [
        'text',
        'gsas',
        'raw',
        'nexus',
        'gsas-under-text',
        'nexus-under-text',
        'instprm',
        'irf',
        'prm',
        'maud',
        'maud-under-cif',
        'cif',
        'edi',
        'reflections',
        'foreign-instrument-suffix',
    ],
)
def test_family_and_all_files_use_the_same_reader(load_file_host, source):
    load_file_host.check('dispatch', source)


def test_create_draft_default_layout_and_simulation(load_file_host):
    load_file_host.check('draft_defaults')


@pytest.mark.parametrize('action', ['cwl-create', 'tof-cancel', 'cwl-cancel-clean'])
def test_create_draft_files_are_one_transaction(load_file_host, action):
    load_file_host.check('draft_files', action)


def test_create_draft_refused_instrument_preserves_data(load_file_host):
    load_file_host.check('draft_instrument_refusal')


@pytest.mark.parametrize('first', ['instrument', 'data'])
def test_create_draft_calculation_refuses_only_the_second_file(load_file_host, first):
    load_file_host.check('draft_calculation_refusal', first)


def test_closing_create_draft_cancels_an_outstanding_file_choice(load_file_host):
    load_file_host.check('draft_interrupted')


@pytest.mark.parametrize(
    'appearance', ['light-ordinary', 'dark-ordinary', 'light-narrow', 'dark-narrow']
)
def test_create_load_menu_entries_accept_real_pointer_input(workflow_host, appearance):
    workflow_host.check('draft_pointer_menus', appearance)


def test_picker_says_when_the_first_calculation_takes_back_the_load(workflow_host):
    workflow_host.check('picker_calculation_takes_back_load')


def test_background_notices_stay_with_rapid_loads_through_cancellation(workflow_host, monkeypatch):
    # The nested waits allow up to 209 seconds, including page readiness and dialog polish.
    monkeypatch.setattr(workflow_host, 'request_timeout', 240)
    workflow_host.check('rapid_background_notices')
