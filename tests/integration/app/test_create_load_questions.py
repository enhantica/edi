"""Follow a real Create experiment chooser into each load question."""

import json
from contextlib import contextmanager

import pytest

from tests.integration.app.online_load_host import ROOT, run_online_host, window_manager
from tests.integration.app.test_load_file_families import prepare_inputs


@contextmanager
def question_host(mailbox, **window):
    inputs = prepare_inputs(mailbox)
    series = ROOT / 'tests/fixtures/online_links/series_two_theta.h5'
    inputs['paths'][series.name] = series.as_uri()
    (mailbox / 'load-files.json').write_text(json.dumps(inputs), encoding='utf-8')
    with (
        window_manager() as display,
        run_online_host(
            mailbox,
            session_type='CreateLoadQuestionsSession',
            failure_entries=False,
            request_timeout=90,
            managed_display=True,
            display=display,
            hover_enabled=True,
            **window,
        ) as host,
    ):
        host.check('ground')
        yield host


@pytest.fixture(scope='module')
def create_question_host(tmp_path_factory):
    mailbox = tmp_path_factory.mktemp('create-load-questions')
    with question_host(mailbox, load_groups_only=True) as host:
        yield host


QUESTIONS = [
    pytest.param(kind, answer, id=f'{kind}-{answer}')
    for kind in ('cwl', 'tof', 'files', 'folder', 'series', 'replace', 'refused')
    for answer in (('ok',) if kind == 'refused' else ('ok', 'cancel'))
]
QUESTIONS.extend(pytest.param(kind, 'escape', id=f'{kind}-escape') for kind in ('cwl', 'tof'))


@contextmanager
def window_for(answer, host, mailbox, **window):
    """Give an Escape question a window of its own, and every other question the shared one.

    Under Weston a file chooser that closes can leave its window without a focused item.
    """
    if answer != 'escape':
        yield host
        return
    with question_host(mailbox, **window) as own:
        yield own


def check_question(host, kind, answer, width):
    if kind in {'cwl', 'tof'} and answer in {'ok', 'escape'} and not host.managed_keyboard:
        pytest.skip('Calibration typing and Escape require an X display with a window manager')
    host.check('create_questions', f'{kind}-{answer}-{width}')


@pytest.mark.parametrize(('kind', 'answer'), QUESTIONS)
def test_create_load_question_is_visible_and_answers(create_question_host, kind, answer, tmp_path):
    with window_for(answer, create_question_host, tmp_path, load_groups_only=True) as host:
        check_question(host, kind, answer, 1280)
