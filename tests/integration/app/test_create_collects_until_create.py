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
    # Three banks: ICONS gives 48235.19, 34622.11 and 13019.87 us/A.
    shutil.copyfile(
        ROOT / 'tests/fixtures/instrument_resolution/isishrpd.prm', files / 'three-banks.prm'
    )
    for loss in ('deleted', 'damaged'):
        shutil.copyfile(files / 'beam.prm', files / f'instrument-{loss}.prm')
        shutil.copyfile(files / 'values.xye', files / f'data-{loss}.xye')


def data_files(files):
    write_pattern(files, 'late.gsa', MADE_UP + LATE)
    # The comment states tth 76.25deg and DIFC 4321.125, no offset and no quadratic term.
    write_pattern(files, 'stated.gsa', MADE_UP + GEOMETRY + LATE)
    write_pattern(files, 'banks.gsa', MADE_UP + LATE + OTHER)
    others = MADE_UP + LATE.replace('BANK 3', 'BANK 4') + LATE.replace('BANK 3', 'BANK 8')
    write_pattern(files, 'other-banks.gsa', others)
    # build_nexus.py writes difc 74769.1 us/nm, difa -1.54, tzero -9.29 and polar_angle 144.845.
    shutil.copyfile(ROOT / 'tests/fixtures/online_links/tof_bank.h5', files / 'tof_bank.h5')
    rows = ((20 + 0.1 * i, 1000 + (400 if i % 50 == 25 else i % 7 - 2), 30) for i in range(601))
    write_pattern(files, 'earlier.xye', '40 601 1\n44 602 1\n48 603 1\n52 604 1\n')
    write_pattern(files, 'pattern.xye', ''.join(f'{x:g} {y} {su}\n' for x, y, su in rows))


def folder_of_patterns(mailbox, name, count, first=21.5):
    """Patterns of three points; from 1.5 degrees on, offset.prm moves them below zero."""
    folder = mailbox / name
    folder.mkdir()
    for index in range(count):
        points = zip((first, first + 1.25, first + 2.625), (70, 80, 90), strict=True)
        write_pattern(
            folder, f'added-{index}.xye', ''.join(f'{x:g} {y + index} 1\n' for x, y in points)
        )
    return {
        'folder': folder.as_uri(),
        'files': [file.as_uri() for file in sorted(folder.iterdir())],
    }


def linked_projects(mailbox):
    """One project per case, whose bank reads the four counts of the file beside it."""
    projects = {}
    for case in ('default', 'explicit', 'earlier-link'):
        root = mailbox / f'linked-{case}'
        shutil.copytree(ROOT / 'tests/fixtures/loop_parameter_ids/line-segment', root / 'project')
        bank = root / 'project/experiments/bank.edi'
        text = bank.read_text(encoding='utf-8')
        bank.write_text(
            text[: text.index('\nloop_\n_data.two_theta')]
            + '\n_data_source.file_name original.xye\n_data_source.path ../original.xye\n',
            encoding='utf-8',
        )
        write_pattern(root, 'original.xye', '40 501 1\n44 502 1\n48 503 1\n52 504 1\n')
        projects[case] = (root / 'project').as_uri()
    return projects


@pytest.fixture(scope='module')
def collect_host(tmp_path_factory):
    mailbox = tmp_path_factory.mktemp('create-collects')
    inputs = prepare_inputs(mailbox)
    files = mailbox / 'inputs'
    instrument_files(files)
    data_files(files)
    inputs['paths'] = {file.name: file.as_uri() for file in files.iterdir()}
    inputs['linked'] = linked_projects(mailbox)
    inputs['selections'] |= {
        'three': folder_of_patterns(mailbox, 'three-files', 3),
        'growing': folder_of_patterns(mailbox, 'growing-scan', 2),
        'shifted': folder_of_patterns(mailbox, 'shifted-scan', 2, first=1.5),
    }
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
        'typed-then-instrument',
        'gsas-then-silent-data',
        'nexus-then-gsas',
        'nexus-typed-then-gsas',
        'tube-then-single-line',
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
def test_a_lost_data_file_leaves_the_project_as_it_was(collect_host, loss):
    collect_host.check('lost_file', f'data-{loss}')


@pytest.mark.parametrize('loss', ['deleted', 'damaged'])
def test_an_instrument_file_counts_as_it_was_when_chosen(collect_host, loss):
    collect_host.check('lost_file', f'instrument-{loss}')


@pytest.mark.parametrize('change', ['closed', 'replaced', 'tutorial'])
def test_the_dialog_closes_and_forgets_with_its_project(collect_host, change):
    collect_host.check('leaves_with_project', change)


def test_a_bank_match_is_asked_again_for_other_banks(collect_host):
    collect_host.check('bank_match')


def test_a_grown_scan_folder_is_not_loaded_with_old_answers(collect_host):
    collect_host.check('grown_scan')


@pytest.mark.parametrize('kind', ['data', 'instrument'])
def test_a_refused_file_changes_nothing_behind_the_dialog(collect_host, kind):
    collect_host.check('refused_file', kind)


def test_undo_is_named_and_shows_the_earlier_experiment(collect_host):
    collect_host.check('undo_name')


@pytest.mark.parametrize('data', ['linked', 'copied-scan'])
def test_a_refused_calculation_leaves_no_files_and_no_choice(collect_host, data):
    collect_host.check('refused_calculation', data)


@pytest.mark.parametrize('mode', ['default', 'explicit', 'earlier-link'])
def test_a_refused_link_preserves_other_saved_data(collect_host, mode):
    collect_host.check('refused_link', mode)


def test_create_is_refused_while_a_fit_runs(collect_host):
    collect_host.check('create_during_fit')


def test_undo_save_and_fit_work_behind_the_open_dialog(collect_host):
    collect_host.check('project_stays_usable')


def test_ok_of_type_creates_nothing(collect_host):
    collect_host.check('type_dialog')


@pytest.mark.parametrize('kind', ['data', 'instrument'])
def test_a_refused_file_has_its_reason_under_its_row(collect_host, kind):
    collect_host.check('reason_place', kind)


def test_three_files_become_three_experiments(collect_host):
    collect_host.check('three_files')
