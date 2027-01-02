"""Repeat the load questions of Create experiment in the whole app at a phone's width."""

import pytest

from tests.integration.app.test_create_load_questions import (
    QUESTIONS,
    check_question,
    question_host,
    window_for,
)


@pytest.fixture(scope='module')
def narrow_host(tmp_path_factory):
    with question_host(tmp_path_factory.mktemp('narrow-load-questions')) as host:
        yield host


@pytest.mark.parametrize(('kind', 'answer'), QUESTIONS)
def test_create_load_question_fits_a_narrow_window(narrow_host, kind, answer, tmp_path):
    with window_for(answer, narrow_host, tmp_path) as host:
        check_question(host, kind, answer, 360)
