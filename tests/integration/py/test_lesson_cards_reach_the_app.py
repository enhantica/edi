"""Every card of a lesson record is in the app as written, and an unknown check is refused.

The lessons took the place of the app tutorials made from the case recipes (ADR-0119). The records
are read here with a YAML reader and compared with the files the app ships, without the tool
that writes them.
"""

import copy
import importlib.util
import json
import sys
from pathlib import Path

import pytest
import yaml

ROOT = Path(__file__).resolve().parents[3]
RECORDS = ROOT / 'docs/user/lessons/records'
SHIPPED = ROOT / 'app/tutorials/lessons'


def cards(record):
    return [card for step in record['steps'] for card in step.get('callouts', [])]


def read(path):
    return yaml.safe_load(path.read_text(encoding='utf-8'))


APP_LESSONS = sorted(path.stem for path in RECORDS.glob('*.yml') if cards(read(path)))


@pytest.fixture(scope='module')
def lesson_tool():
    folder = str(ROOT / 'tools/docs')
    sys.path.insert(0, folder)
    try:
        spec = importlib.util.spec_from_file_location(
            'lesson_pages_subject', ROOT / 'tools/docs/lesson_pages.py'
        )
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
    finally:
        sys.path.remove(folder)
    return module


def test_every_lesson_with_cards_is_in_the_app_and_no_other():
    assert APP_LESSONS, 'The records hold lessons with cards'
    assert sorted(path.stem for path in SHIPPED.glob('*.json')) == APP_LESSONS, (
        'The app ships exactly the lessons whose records have cards'
    )


@pytest.mark.parametrize('lesson', APP_LESSONS)
def test_every_declared_card_is_shipped_as_written(lesson):
    declared = [{'target': '', **card} for card in cards(read(RECORDS / f'{lesson}.yml'))]
    shipped = json.loads((SHIPPED / f'{lesson}.json').read_text(encoding='utf-8'))
    assert [card for page in shipped['pages'] for card in page['steps']] == declared, (
        'The app shows each card with the text, target and check of its record, in order'
    )


def test_an_unknown_card_check_is_refused_by_name(lesson_tool):
    record = read(RECORDS / f'{APP_LESSONS[0]}.yml')
    assert not lesson_tool.check_reasons({'control': record}), (
        'The record as written has only checks that the app knows'
    )
    changed = copy.deepcopy(record)
    card = next(card for card in cards(changed) if card.get('check'))
    card['check'] += ';no-such-check:control'
    problems = lesson_tool.check_reasons({'control': changed})
    assert len(problems) == 1 and 'no-such-check' in problems[0], (
        'A check that the app does not know is refused by its name'
    )


@pytest.mark.parametrize('damage', ['action', 'interface'])
def test_a_step_without_its_action_or_with_a_foreign_interface_is_refused(lesson_tool, damage):
    record = read(RECORDS / f'{APP_LESSONS[0]}.yml')
    assert not lesson_tool.check_steps('control', record), 'The record as written is accepted'
    changed = copy.deepcopy(record)
    step = changed['steps'][-1]
    if damage == 'action':
        step['action'] = ''
    else:
        step['interfaces'] = [*step.get('interfaces', []), 'no-such-interface']
    problems = lesson_tool.check_steps('control', changed)
    assert any(step['id'] in problem for problem in problems), (
        'The refusal names the step that is wrong'
    )
