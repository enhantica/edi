"""What Create experiment shows, takes and refuses, in a window that holds only the load groups."""

import pytest

from tests.fixtures.online_links.http import serve_online_files
from tests.integration.app.online_load_host import run_online_host
from tests.integration.app.test_create_collects_until_create import collect_inputs


@pytest.fixture(scope='module')
def served_dialog(tmp_path_factory):
    mailbox = tmp_path_factory.mktemp('create-dialog')
    with (
        serve_online_files() as (origin, payloads, requests, _, _),
        pytest.MonkeyPatch.context() as environment,
    ):
        environment.setenv('NO_PROXY', '127.0.0.1')
        environment.setenv('no_proxy', '127.0.0.1')
        collect_inputs(mailbox, f'{origin}/measured/web-pattern.xye')
        payloads['/measured/web-pattern.xye'] = (mailbox / 'inputs/pattern.xye').read_bytes()
        with run_online_host(
            mailbox,
            session_type='CreateCollectsSession',
            failure_entries=False,
            request_timeout=90,
            hover_enabled=True,
            load_groups_only=True,
        ) as host:
            host.check('ground')
            yield host, requests


@pytest.fixture
def dialog_host(served_dialog):
    return served_dialog[0]


@pytest.mark.parametrize(
    'case',
    [
        'cwl-cancel-first',
        'cwl-create-second',
        'xray-escape-second',
        'xray-create-first',
        'tof-cancel-second',
        'tof-create-first',
    ],
)
def test_only_create_changes_the_project(dialog_host, case):
    dialog_host.check('collect', case)


def test_each_type_shows_its_values_with_their_start(dialog_host):
    dialog_host.check('start_fields')


@pytest.mark.parametrize(
    'case',
    [
        'file-after-file',
        'typed-after-a-file',
        'typed-before-a-file',
        'typed-then-instrument',
        'instrument-over-data',
        'tube-then-single-line',
        'typed-wavelength',
    ],
)
def test_files_fill_the_values_nobody_gave(dialog_host, case):
    dialog_host.check('fill', case)


def test_a_refused_value_turns_create_off_and_says_why(dialog_host):
    dialog_host.check('refused_value')


def test_loading_into_an_existing_experiment_still_asks(dialog_host):
    dialog_host.check('existing_still_asks')


@pytest.mark.parametrize('answers', ['kept', 'declined'])
def test_create_follows_the_answers_about_the_data(dialog_host, answers):
    dialog_host.check('answers_are_kept', answers)


def test_each_further_bank_is_asked_for_in_load_measured_data(dialog_host):
    dialog_host.check('banks')


@pytest.mark.parametrize('loss', ['deleted', 'damaged'])
def test_a_lost_data_file_leaves_the_project_as_it_was(dialog_host, loss):
    dialog_host.check('lost_file', f'data-{loss}')


@pytest.mark.parametrize('loss', ['deleted', 'damaged'])
def test_an_instrument_file_counts_as_it_was_when_chosen(dialog_host, loss):
    dialog_host.check('lost_file', f'instrument-{loss}')


@pytest.mark.parametrize('change', ['closed', 'replaced', 'tutorial'])
def test_the_dialog_closes_and_forgets_with_its_project(dialog_host, change):
    dialog_host.check('leaves_with_project', change)


def test_a_bank_match_is_asked_again_for_other_banks(dialog_host):
    dialog_host.check('bank_match')


def test_create_loads_the_scan_files_that_were_shown(dialog_host):
    dialog_host.check('changed_scan', 'grown')


@pytest.mark.parametrize('loss', ['deleted', 'damaged'])
def test_a_lost_scan_file_leaves_the_project_as_it_was(dialog_host, loss):
    dialog_host.check('changed_scan', loss)


@pytest.mark.parametrize('kind', ['data', 'instrument'])
def test_a_refused_file_changes_nothing_behind_the_dialog(dialog_host, kind):
    dialog_host.check('refused_file', kind)


def test_undo_is_named_and_shows_the_earlier_experiment(dialog_host):
    dialog_host.check('undo_name')


@pytest.mark.parametrize('data', ['linked', 'copied-scan'])
def test_a_refused_calculation_leaves_no_files_and_no_choice(dialog_host, data):
    dialog_host.check('refused_calculation', data)


@pytest.mark.parametrize('mode', ['default', 'explicit', 'earlier-link'])
def test_a_refused_link_preserves_other_saved_data(dialog_host, mode):
    dialog_host.check('refused_link', mode)


def test_create_is_refused_while_a_fit_runs(dialog_host):
    dialog_host.check('create_during_fit')


def test_undo_save_and_fit_work_behind_the_open_dialog(dialog_host):
    dialog_host.check('project_stays_usable')


@pytest.mark.parametrize('kind', ['data', 'instrument'])
def test_a_refused_file_has_its_reason_under_its_row(dialog_host, kind):
    dialog_host.check('reason_place', kind)


def test_three_files_become_three_experiments(dialog_host):
    dialog_host.check('three_files')


@pytest.mark.parametrize('end', ['create', 'cancel'])
def test_files_left_out_of_a_folder_are_told_with_create(dialog_host, end):
    dialog_host.check('left_out', end)


def test_a_database_entry_is_collected_until_create(dialog_host):
    dialog_host.check('database_entry')


def test_a_web_address_is_collected_until_create(served_dialog):
    host, requests = served_dialog
    host.check('web_address')
    assert ('/measured/web-pattern.xye', None) in requests, (
        'The experiment is made from the file the local server gave for the address'
    )


def test_a_refused_folder_is_named_and_no_earlier_file(dialog_host):
    dialog_host.check('empty_folder')


@pytest.mark.parametrize('change', ['added', 'gone'])
def test_create_takes_name_and_structures_as_they_are_then(dialog_host, change):
    dialog_host.check('changed_behind', change)


@pytest.mark.parametrize('kind', ['data', 'instrument'])
def test_a_refused_file_leaves_no_value_behind(dialog_host, kind):
    dialog_host.check('refused_leaves_no_value', kind)


@pytest.mark.parametrize(
    'order', ['every-bank', 'first-bank-only', 'second-bank-only', 'before-the-data']
)
def test_a_later_instrument_file_gives_the_banks_it_states(dialog_host, order):
    dialog_host.check('bank_order', order)


@pytest.mark.parametrize('kind', ['scan', 'joint'])
def test_old_answers_are_not_used_in_a_project_of_another_kind(dialog_host, kind):
    dialog_host.check('other_project_kind', kind)


@pytest.mark.parametrize('mark', ['fit', 'link'])
def test_undo_of_create_puts_back_fit_record_and_link_choice(dialog_host, mark):
    dialog_host.check('marks_after_undo', mark)


@pytest.mark.parametrize('files', ['one-file', 'two-files'])
def test_undo_of_create_keeps_the_fit_before_it(dialog_host, files):
    dialog_host.check('undo_keeps_fit', files)


@pytest.mark.parametrize('data', ['without-data', 'with-data'])
def test_an_emptied_second_line_is_not_in_the_experiment(dialog_host, data):
    dialog_host.check('emptied_line', data)


@pytest.mark.parametrize('route', ['load-data', 'create'])
def test_several_files_leave_mode_and_fit_record_as_load_data_does(dialog_host, route):
    dialog_host.check('files_into_joint', route)


@pytest.mark.parametrize('fields', ['changed', 'cleared', 'untouched'])
def test_the_fields_hold_for_the_experiment_of_every_file(dialog_host, fields):
    dialog_host.check('fields_of_every_file', fields)


@pytest.mark.parametrize('source', ['two-files', 'one-file'])
def test_a_typed_value_holds_for_patterns_that_state_their_own(dialog_host, source):
    dialog_host.check('patterns_state_values', source)
