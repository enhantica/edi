"""Create experiment changes the project only when Create is pressed."""

import json
import shutil

import pytest

from tests.fixtures.gsas_measured.patterns import GEOMETRY, MANTID, MULTIPLIED, write_pattern
from tests.integration.app.online_load_host import ROOT, run_online_host
from tests.integration.app.test_load_file_families import prepare_inputs

# RALF counts in 1/32 us: three bins of 20 us from 20000 us on, near 2.8 A for a DIFC of 7000.
LATE = 'BANK 3 3 3 RALF 640000 640 640000 0.00100 FXYE\n20010 160 10\n20030 220 15\n20050 140 5\n'
OTHER = LATE.replace('BANK 3', 'BANK 7')
MADE_UP = 'Synthetic powder\n' + MANTID + MULTIPLIED


def instrument_files(files):
    tof = (ROOT / 'tests/fixtures/sample_broadening/tof.instprm').read_text(encoding='utf-8')
    for old, new in (
        ('difC:16000.0', 'difC:7476.91'),
        ('difA:0.0', 'difA:-1.54'),
        ('Zero:0.0', 'Zero:-9.19'),
    ):
        assert old in tof, f'The instrument file states {old} before it is changed'
        tof = tof.replace(old, new)
    write_pattern(files, 'conversion.instprm', tof)
    # ICONS gives 1.540500, 1.544300 and, as the last number, the ratio 0.500000.
    shutil.copyfile(
        ROOT / 'tests/fixtures/legacy_powder_projects/gsas/lab.prm', files / 'tube.prm'
    )
    for loss in ('deleted', 'damaged'):
        shutil.copyfile(files / 'beam.prm', files / f'instrument-{loss}.prm')
        shutil.copyfile(files / 'values.xye', files / f'data-{loss}.xye')


def data_files(files):
    write_pattern(files, 'late.gsa', MADE_UP + LATE)
    # The comment states tth 76.25deg and DIFC 4321.125, no offset and no quadratic term.
    write_pattern(files, 'stated.gsa', MADE_UP + GEOMETRY + LATE)
    write_pattern(files, 'banks.gsa', MADE_UP + LATE + OTHER)
    # build_nexus.py writes difc 74769.1 us/nm, difa -1.54, tzero -9.29 and polar_angle 144.845.
    shutil.copyfile(ROOT / 'tests/fixtures/online_links/tof_bank.h5', files / 'tof_bank.h5')
    rows = ((20 + 0.1 * i, 1000 + (400 if i % 50 == 25 else i % 7 - 2), 30) for i in range(601))
    write_pattern(files, 'pattern.xye', ''.join(f'{x:g} {y} {su}\n' for x, y, su in rows))


@pytest.fixture(scope='module')
def collect_host(tmp_path_factory):
    mailbox = tmp_path_factory.mktemp('create-collects')
    inputs = prepare_inputs(mailbox)
    files = mailbox / 'inputs'
    instrument_files(files)
    data_files(files)
    inputs['paths'] = {file.name: file.as_uri() for file in files.iterdir()}
    (mailbox / 'load-files.json').write_text(json.dumps(inputs), encoding='utf-8')
    with run_online_host(
        mailbox,
        session_type='CreateCollectsSession',
        failure_entries=False,
        request_timeout=90,
        hover_enabled=True,
    ) as host:
        yield host


@pytest.mark.parametrize('project', ['first', 'second'])
@pytest.mark.parametrize('end', ['cancel', 'escape', 'create'])
@pytest.mark.parametrize('kind', ['cwl', 'xray', 'tof'])
def test_only_create_changes_the_project(collect_host, kind, end, project):
    collect_host.check('collect', f'{kind}-{end}-{project}')


def test_each_type_shows_its_values_with_their_start(collect_host):
    collect_host.check('start_fields')


@pytest.mark.parametrize(
    'case',
    [
        'gsas',
        'nexus',
        'typed-then-gsas',
        'typed-offset-then-nexus',
        'nexus-then-typed',
        'instrument-then-gsas',
        'gsas-then-instrument',
        'wavelength-file',
        'tube-file',
        'typed-wavelength',
    ],
)
def test_files_fill_the_values_nobody_gave(collect_host, case):
    collect_host.check('fill', case)


def test_a_refused_value_turns_create_off_and_says_why(collect_host):
    collect_host.check('refused_value')


def test_loading_into_an_existing_experiment_still_asks(collect_host):
    collect_host.check('existing_still_asks')


@pytest.mark.parametrize('answers', ['kept', 'declined'])
def test_create_follows_the_answers_about_the_data(collect_host, answers):
    collect_host.check('answers_are_kept', answers)


def test_each_further_bank_is_asked_for_in_load_measured_data(collect_host):
    collect_host.check('banks')


@pytest.mark.parametrize('loss', ['deleted', 'damaged'])
@pytest.mark.parametrize('kind', ['data', 'instrument'])
def test_a_lost_file_leaves_the_project_as_it_was(collect_host, kind, loss):
    collect_host.check('lost_file', f'{kind}-{loss}')
