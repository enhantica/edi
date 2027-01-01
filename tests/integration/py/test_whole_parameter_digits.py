"""A parameter given as a whole keeps the digits it was given (edi ADR-0152)."""

import re
import shutil
from pathlib import Path

import edi
import pytest

SOURCE = Path(__file__).resolve().parents[2] / 'fixtures/loop_parameter_ids/line-segment'
VALUE = 1.23456789


@pytest.mark.parametrize('form', ['number', 'parameter'])
@pytest.mark.parametrize('free', [False, True], ids=['fixed', 'free'])
def test_a_given_value_keeps_its_digits(tmp_path, form, free):
    shutil.copytree(SOURCE, tmp_path / 'project')
    project = edi.Project.load(tmp_path / 'project')
    (link,) = project.experiment.linked_structures
    if form == 'number':
        link.scale.value = VALUE
        link.scale.free = free
    else:
        link.scale = edi.Parameter(VALUE, None, free)
    assert link.scale.value == VALUE, 'The value is taken as given'
    project.save_as(tmp_path / 'saved')
    (file,) = (tmp_path / 'saved/experiments').glob('*.edi')
    (row,) = re.findall(r'(?m)^(?:_linked_structure\.\w+\n)+(.+)$', file.read_text())
    assert f'{VALUE}{"()" if free else ""}' in row.split(), (
        f'Nobody fitted this value, so the file has all its digits: {row}'
    )
    opened = edi.Project.load(tmp_path / 'saved')
    assert opened.experiment.linked_structures[0].scale.value == VALUE, (
        'Opening the saved project returns the same value'
    )
