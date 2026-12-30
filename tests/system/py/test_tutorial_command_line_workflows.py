"""Run the authored CLI successors of the retired case-page workflows (ADR-0119)."""

import os
import sys
from pathlib import Path

import pytest
import yaml

from tests.fixtures.tutorial_cases.contract import ROOT, interfaces_for
from tests.fixtures.tutorial_cases.notebook_fit import local_collection
from tests.integration.py.test_tutorial_fit_stages import FITTING
from tools.docs import lesson_cli, lesson_execution, lesson_pages


@pytest.fixture(scope='module')
def cli_successors(tmp_path_factory):
    start = ROOT / 'docs/user/lessons/case-successors.yml'
    successors = yaml.safe_load(start.read_text())['successors']
    _, lessons = lesson_pages.load()
    declarations = lesson_execution.declarations()
    root = tmp_path_factory.mktemp('visible-cli-successors')
    collection = local_collection(root / 'collection')
    env = {
        **os.environ,
        'PATH': f'{Path(sys.executable).parent}{os.pathsep}{os.environ.get("PATH", "")}',
        'EDI_COLLECTION': str(collection),
        'OMP_NUM_THREADS': '1',
        'OPENBLAS_NUM_THREADS': '1',
    }
    receipts = {}

    def run(case):
        lesson = successors.get(case, {}).get('lesson')
        assert lesson in lessons and 'cli' in lessons[lesson]['interfaces'], (
            f'Every retired CLI case reaches the numbered lesson designated for it: {case}'
        )
        contract = declarations[lesson]['cli']
        assert contract.get('result') or contract.get('saved_result'), (
            f'The successor has an independent displayed or saved result expectation: {lesson}'
        )
        if lesson not in receipts:
            reasons = []
            outcome = lesson_cli.run_lesson(lessons[lesson], root / lesson, env, reasons)
            receipts[lesson] = lesson, outcome, reasons
        return receipts[lesson]

    return run


@pytest.mark.parametrize('case', [case for case in FITTING if 'cli' in interfaces_for(case)])
def test_visible_command_line_edits_and_fits_match_python_stages_and_final_pin(
    case, cli_successors
):
    # Keep the archived node identity while the public authoring system uses numbered lessons.
    lesson, (passed, completed, declared), reasons = cli_successors(case)
    assert passed and completed == declared and declared > 0, (
        f'Every command of the authored successor {lesson} runs and its independent result holds '
        f'for {case}: {completed}/{declared} commands passed. ' + '\n'.join(reasons)
    )
