# SPDX-License-Identifier: BSD-3-Clause
"""The lines below the fit results are the same in Python and on both command lines.

The agreed lines of a saved fit are in tests/fixtures/fit_notes, where the app's test reads them
too. The fit's numbers come from textbook formulas (tests/fixtures/auto_fit_negative).
"""

import math
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

import edi
import pytest

from tests.fixtures.auto_fit_negative.projects import CASES, project_files

ROOT = Path(__file__).resolve().parents[3]
FIXTURES = ROOT / 'tests/fixtures/fit_notes'
MISSING = 'Something may be missing: absorption, surface roughness, atom type.'
NUMBER = r'\N{MINUS SIGN}([0-9.]+)\(([0-9]+)\)'


def lines_of(project):
    """Return the lines of the fit the project holds, as the command line prints them."""
    return edi._edi._fit_notes_text(project).splitlines()


def check_best_fit(value, su):
    """Compare the shown value and uncertainty with the best fit of the formulas."""
    values, uncertainties, _ = CASES['angle-absorbed'].best()
    unit = 10.0 ** -len(value.partition('.')[2])
    assert -float(value) == pytest.approx(values['adp_iso'], abs=0.51 * unit), (
        'The line gives the B of the best fit'
    )
    assert int(su) == math.ceil(uncertainties['adp_iso'] / unit), (
        'The line gives its uncertainty, rounded up as everywhere in edi'
    )


def test_a_saved_fit_has_the_agreed_lines():
    agreed = (FIXTURES / 'notes.txt').read_text(encoding='utf-8').splitlines()
    assert len(agreed) == 2, 'The agreed lines are read from their file'
    project = edi.Project.load(str(FIXTURES / 'stored'))
    assert lines_of(project) == agreed, 'A saved fit has the notes that follow from its values'


def test_both_command_lines_and_a_saved_project_say_the_same(tmp_path):
    native = os.environ.get('EDI_CLI_EXECUTABLE') or next(
        (
            str(path)
            for path in (
                ROOT / 'build/ci-consumer/cli/easydiffraction',
                ROOT / 'build/ci/cli/easydiffraction',
            )
            if path.is_file()
        ),
        None,
    )
    assert native, 'The command line program is built'
    said = {}
    for name, command in {'native': [native], 'python': [sys.executable, '-m', 'edi']}.items():
        folder = tmp_path / name / 'angle-absorbed'
        shutil.copytree(FIXTURES / 'angle-absorbed', folder)
        done = subprocess.run(
            [*command, 'fit', str(folder)],
            capture_output=True,
            text=True,
            check=False,
            encoding='utf-8',
        )
        assert done.returncode == 0, f'The fit of the copied project ends well: {done.stderr}'
        said[name] = [line for line in done.stdout.splitlines() if line.startswith('Not physical')]
        assert lines_of(edi.Project.load(str(folder))) == said[name], (
            'The saved project says after reopening what the fit said'
        )
    assert said['native'] == said['python'], 'Both command lines use the same words'
    assert len(said['native']) == 1, 'The one B below zero has one line'
    line = re.fullmatch(f'Not physical: B of Fe is {NUMBER}\\. (.*)', said['native'][0])
    assert line and line[3] == MISSING, 'The line gives the value and what may be missing'
    check_best_fit(line[1], line[2])


def test_auto_fit_says_what_it_held_and_lists_its_steps(tmp_path):
    files = project_files('angle-absorbed')
    for path, content in files.items():
        assert (FIXTURES / 'angle-absorbed' / path).read_bytes() == content, (
            'The committed project is the one its README names'
        )
    shutil.copytree(FIXTURES / 'angle-absorbed', tmp_path / 'angle-absorbed')
    report = edi.Project.load(str(tmp_path / 'angle-absorbed')).fit_sequence()
    assert [(note['title'], note['serious']) for note in report['notes']] == [
        ('Held at 0', False)
    ], 'Auto fit ends with one value held and none that cannot be true'
    line = re.fullmatch(f'B of Fe, it would be {NUMBER}\\. (.*)', report['notes'][0]['text'])
    assert line and line[3] == MISSING, 'The note gives the value and what may be missing'
    check_best_fit(line[1], line[2])
    steps = report['steps']
    assert [step['number'] for step in steps] == list(range(1, len(steps) + 1)), (
        'The steps are numbered in the order they ran'
    )
    assert steps[0]['mark'] == 'kept', 'The first fit is kept'
    assert (steps[-1]['mark'], steps[-1]['text']) == ('held', 'B of Fe held at 0'), (
        'The last step is the one that held B'
    )
    assert steps[-1]['reason'] == f'It would be \N{MINUS SIGN}{line[1]}({line[2]})', (
        'The step gives the same value as the note'
    )
