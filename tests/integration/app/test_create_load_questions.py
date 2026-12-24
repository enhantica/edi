"""Follow a real Create experiment chooser into each load question."""

import json

import pytest

from tests.integration.app.online_load_host import ROOT, run_online_host
from tests.integration.app.test_load_file_families import prepare_inputs


@pytest.fixture(scope='module')
def create_question_host(tmp_path_factory):
    mailbox = tmp_path_factory.mktemp('create-load-questions')
    inputs = prepare_inputs(mailbox)
    series = ROOT / 'tests/fixtures/online_links/series_two_theta.h5'
    inputs['paths'][series.name] = series.as_uri()
    (mailbox / 'load-files.json').write_text(json.dumps(inputs), encoding='utf-8')
    with run_online_host(
        mailbox,
        session_type='CreateLoadQuestionsSession',
        failure_entries=False,
        request_timeout=90,
        managed_display=True,
        hover_enabled=True,
    ) as host:
        yield host


QUESTIONS = [
    pytest.param(kind, answer, id=f'{kind}-{answer}')
    for kind in ('cwl', 'tof', 'files', 'folder', 'series', 'replace', 'refused')
    for answer in (('ok',) if kind == 'refused' else ('ok', 'cancel'))
]
QUESTIONS.extend(pytest.param(kind, 'escape', id=f'{kind}-escape') for kind in ('cwl', 'tof'))


@pytest.mark.parametrize('width', [1280, 360])
@pytest.mark.parametrize(('kind', 'answer'), QUESTIONS)
def test_create_load_question_is_visible_and_answers(create_question_host, width, kind, answer):
    if (
        kind in {'cwl', 'tof'}
        and answer in {'ok', 'escape'}
        and not create_question_host.managed_keyboard
    ):
        pytest.skip('Calibration typing and Escape require an X display with a window manager')
    create_question_host.check('create_questions', f'{kind}-{answer}-{width}')
