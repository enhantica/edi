# SPDX-License-Identifier: BSD-3-Clause
"""Opening a project says which comments and items of its files a save does not keep (ADR-0137).

The expected counts, names and line numbers are those of the lines the test writes into the files.
"""

import shutil
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[3]
PROJECT = ROOT / 'tests/fixtures/projects/pd-neut-cwl_lbco_simulation/project'


@pytest.fixture
def folder(tmp_path):
    return shutil.copytree(PROJECT, tmp_path / 'lbco')


def append(file: Path, text: str) -> None:
    file.write_text(file.read_text(encoding='utf-8') + text, encoding='utf-8')


def line_of(file: Path, item: str) -> int:
    lines = file.read_text(encoding='utf-8').splitlines()
    return next(number for number, line in enumerate(lines, 1) if line.startswith(item))


def warned(folder: Path, capfd) -> str:
    capfd.readouterr()
    edi.Project.load(folder)
    return capfd.readouterr().err


def test_comments_and_unread_items_are_named_until_the_save(folder, capfd):
    experiment = folder / 'experiments/hrpt.edi'
    append(
        experiment,
        '\n# measured twice\n_diffrn.ambient_pressure 100 # kPa\n'
        '_exptl_crystal.colour "#blue"\n'
        'loop_\n_impurity.id\n_impurity.share\nLa2O3 0.5\n',
    )
    append(folder / 'structures/lbco.edi', '\n# from the paper\n')
    pressure, colour, impurity = (
        f'{item} in line {line_of(experiment, item)}'
        for item in ('_diffrn.ambient_pressure', '_exptl_crystal.colour', '_impurity.id')
    )
    words = warned(folder, capfd)
    assert (
        'experiments/hrpt.edi holds 2 comments and items edi does not read '
        f'({pressure}, {colour}, {impurity} and 1 more), which a save does not keep'
    ) in words, (
        'the file, its comments and its unread items with their lines are named; '
        'a # in a value is no comment'
    )
    assert 'structures/lbco.edi holds a comment, which a save does not keep' in words, (
        'each file is named with what it loses'
    )

    edi.Project.load(folder).save()
    assert '_impurity' not in experiment.read_text(encoding='utf-8'), (
        'the save drops what the warning named'
    )
    assert 'does not keep' not in warned(folder, capfd), (
        'a saved project has nothing left to lose, so nothing is said'
    )


def test_a_project_edi_wrote_is_opened_without_a_word(folder, capfd):
    assert 'does not keep' not in warned(folder, capfd), 'an example loses nothing in a save'


def test_an_item_without_a_value_is_not_named(folder, capfd):
    # diffraction-lib writes such lines.
    append(folder / 'experiments/hrpt.edi', '\n_diffrn.ambient_pressure ?\n')
    assert 'does not keep' not in warned(folder, capfd), 'an item without a value loses nothing'


def test_the_project_file_keeps_comments_and_items(folder, capfd):
    record = folder / 'project.edi'
    append(record, '\n# kept\n_my.note "mine"\n')
    assert 'does not keep' not in warned(folder, capfd), 'nothing is said of what is kept'
    edi.Project.load(folder).save()
    saved = record.read_text(encoding='utf-8')
    assert '# kept' in saved, 'the comment is still in project.edi after a save'
    assert '_my.note' in saved, 'the item is still in project.edi after a save'
