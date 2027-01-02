"""The time-of-flight term in 1/d, which the calculation leaves out, is named with its value.

FullProf places a peak at Zero + Dtt1 d + Dtt2 d^2 + Dtt_1overD / d. Without the last term a peak
of a positive one comes earlier by its value over d, and of a negative one later.
"""

import json
import re
import shutil
from pathlib import Path

import edi
import pytest

SOURCE = Path(__file__).resolve().parents[2] / 'fixtures/c13_t6_background'
CALIBRATION = '1.76210 0.00 0.00000 0.00 90.000'


def imported(told, tmp_path, term):
    for suffix in ('pcr', 'dat', 'bac'):
        shutil.copy(SOURCE / f'pearl.{suffix}', tmp_path)
    control = tmp_path / 'pearl.pcr'
    text = control.read_text()
    assert text.count(CALIBRATION) == 1, 'The control file has one calibration line to change'
    control.write_text(text.replace(CALIBRATION, f'1.76210 0.00 {term} 0.00 90.000'))
    return told(lambda: edi.Project.load(control))


@pytest.fixture
def told(capfd):
    """What the action warns of the term, and its result."""

    def run(action):
        capfd.readouterr()
        result = action()
        lines = capfd.readouterr().err.splitlines()
        return [line for line in lines if '/d ' in line], result

    return run


def calibration_rows(project):
    """The report's rows that say they are not used, with their values."""
    model = json.loads(project.report.model().to_json())
    return [
        row['text']
        for experiment in model['experiments']
        for category in experiment['categories']
        if category['id'] == 'instrument'
        for row in category['rows']
        if row['label'].endswith(', not used')
    ]


def said_of(notes, term):
    """The value a single sentence gives, how far each peak is off, and to which side."""
    assert len(notes) == 1, f'The term is named once: {notes}'
    size, side = re.search(r'([\d.]+)/d \S+ (earlier|later)', notes[0]).groups()
    assert str(term) in notes[0], 'The sentence gives the value with its sign'
    return float(size), side


SIDES = pytest.mark.parametrize(('term', 'side'), [(2.5, 'earlier'), (-0.75, 'later')])


@SIDES
def test_the_term_is_named_at_the_import_and_at_each_opening(told, tmp_path, term, side):
    notes, project = imported(told, tmp_path, term)
    assert said_of(notes, term) == (abs(term), side), 'The import says how far each peak moves'
    assert 'Dtt_1overD' in notes[0], 'It gives the name the control file has'
    assert project.experiments[0].instrument.calib_d_to_tof_reciprocal.value == term, (
        'The value is kept'
    )
    assert not told(project.calculate)[0], 'The first calculation does not say it again'
    project.save_as(tmp_path / 'saved')
    notes, reopened = told(lambda: edi.Project.load(tmp_path / 'saved'))
    assert said_of(notes, term) == (abs(term), side), 'The opening says the same'
    assert not told(reopened.calculate)[0], 'A calculation does not say it again'
    (shown,) = calibration_rows(reopened)
    assert float(shown) == term, 'The report shows the value with a label that says not used'


@SIDES
def test_a_typed_term_is_named_by_the_first_calculation(told, tmp_path, term, side):
    notes, project = imported(told, tmp_path, '0.00000')
    assert not notes, 'There is no term at the import'
    project.experiments[0].instrument.calib_d_to_tof_reciprocal.value = term
    notes, _ = told(project.calculate)
    assert said_of(notes, term) == (abs(term), side), 'The calculation says how far each moves'
    assert not told(project.calculate)[0], 'The next calculation does not repeat it'


def test_a_changed_term_is_named_again(told, tmp_path):
    notes, project = imported(told, tmp_path, 2.5)
    term = project.experiments[0].instrument.calib_d_to_tof_reciprocal
    for value in (200, 0, 7):
        term.value = value
        notes, _ = told(project.calculate)
        if value:
            assert said_of(notes, value) == (value, 'earlier'), 'The new value is said'
        assert bool(notes) == bool(value), 'No term is nothing to say'
        assert not told(project.calculate)[0], 'The next calculation does not repeat it'


def test_a_term_of_zero_is_not_named(told, tmp_path):
    notes, project = imported(told, tmp_path, '0.00000')
    notes += told(project.calculate)[0]
    project.save_as(tmp_path / 'saved')
    notes += told(lambda: edi.Project.load(tmp_path / 'saved'))[0]
    assert not notes, f'Nothing is left out: {notes}'
    assert not calibration_rows(project), 'The report marks no term'
