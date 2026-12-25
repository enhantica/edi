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
PROJECT = ROOT / 'docs/user/cli/pd-neut-cwl_lbco_simulation/project'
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
