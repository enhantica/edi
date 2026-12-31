# SPDX-License-Identifier: BSD-3-Clause
"""The texts a user gives a project come back as typed after two saves.

Every expected value is the text typed here. gemmi reads the saved file beside edi.
"""

import shutil
from pathlib import Path

import edi
import gemmi
import pytest

ROOT = Path(__file__).resolve().parents[3]
PROJECT = ROOT / 'tests/fixtures/projects/pd-neut-cwl_lbco_simulation/project'
CHINESE = '磁性材料的中子衍射研究'
ADDRESS = 'https://example.org/' + 'a' * 90


def read_by_gemmi(directory: Path, field: str) -> str:
    """The item's text; a text field starts on the line after `;`, its lines are joined."""
    # The project's file has no block heading, which CIF asks for.
    file = (directory / 'project.edi').read_text(encoding='utf-8')
    block = gemmi.cif.read_string('data_project\n' + file).sole_block()
    text = gemmi.cif.as_string(block.find_value(f'_metadata.{field}'))
    return ' '.join(text.removeprefix('\n').split('\n'))


@pytest.mark.parametrize(
    ('field', 'text'),
    [
        ('name', 'The "cold" run'),
        ('name', CHINESE),
        ('title', 'The "cold" run'),
        ('title', '"quoted"'),
        ('title', CHINESE * 9),
        ('authors', CHINESE),
        ('authors', 'A "b" C'),
        ('description', 'The "cold" run'),
        ('description', CHINESE * 8),
        ('description', f'See {ADDRESS} for the "raw" data'),
    ],
    ids=[
        'name-quotes',
        'name-chinese',
        'title-quotes',
        'title-all-quoted',
        'title-long-chinese',
        'authors-chinese',
        'authors-quotes',
        'description-quotes',
        'description-long-chinese',
        'description-long-word',
    ],
)
def test_a_project_text_comes_back_as_typed(tmp_path, field, text):
    directory = tmp_path / 'project'
    shutil.copytree(PROJECT, directory)
    project = edi.Project.load(directory)
    setattr(project.metadata, field, text)
    for save in ('first', 'second'):
        project.save()
        assert read_by_gemmi(directory, field) == text, (
            f'gemmi reads the {field} as typed after the {save} save'
        )
        project = edi.Project.load(directory)
        assert getattr(project.metadata, field) == text, (
            f'edi opens the {field} as typed after the {save} save'
        )


def test_authors_on_two_lines_are_refused():
    project = edi.Project.load(PROJECT)
    before = project.metadata.authors
    with pytest.raises(ValueError, match='the authors cannot hold a line break'):
        project.metadata.authors = 'A. First\nB. Second'
    assert project.metadata.authors == before, 'A refused text changes nothing'


def test_a_description_line_that_starts_like_a_heading_keeps_its_place(tmp_path):
    directory = tmp_path / 'project'
    shutil.copytree(PROJECT, directory)
    record = directory / 'project.edi'
    text = record.read_text(encoding='utf-8')
    lines = [line for line in text.splitlines() if not line.startswith('_metadata.description')]
    field = [
        '_metadata.description',
        ';',
        'Measured twice.',
        '',
        'data_5K holds the cold run.',
        ';',
    ]
    record.write_text('\n'.join([*lines, *field]) + '\n', encoding='utf-8')
    saved = []
    for _ in range(3):
        project = edi.Project.load(directory)
        assert project.metadata.description == 'Measured twice.\ndata_5K holds the cold run.', (
            'The description is as typed'
        )
        # A changed title, so that every save writes the file.
        project.metadata.title = 'A title'
        project.save()
        text = record.read_text(encoding='utf-8')
        # The time of the save is the one item that may differ.
        kept = [line for line in text.splitlines() if not line.startswith('_metadata.last_mod')]
        saved.append(kept)
    assert saved[1] == saved[0], 'A second save leaves the file as it is'
    assert saved[2] == saved[0], 'A third save leaves the file as it is'
    rows = saved[0]
    assert rows.index('data_5K holds the cold run.') > rows.index('_metadata.description'), (
        'The line stands inside the description'
    )
