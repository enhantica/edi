# SPDX-License-Identifier: BSD-3-Clause
"""An archive with other files beside its project's folder is never saved over (ADR-0052)."""

import zipfile
from pathlib import Path

import edi
import pytest

ROOT = next(p for p in Path(__file__).resolve().parents if (p / 'docs/user/cli').is_dir())
PROJECT = ROOT / 'docs/user/cli/pd-neut-cwl_lbco_simulation/project'


def packed(archive: Path, top: str, others: dict[str, str]) -> Path:
    """The project's files under `top`, then the others, as a hand-made zip holds them."""
    with zipfile.ZipFile(archive, 'w') as out:
        for file in sorted(p for p in PROJECT.rglob('*') if p.is_file()):
            out.write(file, top + file.relative_to(PROJECT).as_posix())
        for name, text in others.items():
            out.writestr(name, text)
    return archive


def names(archive: Path) -> set[str]:
    with zipfile.ZipFile(archive) as read:
        return set(read.namelist())


OTHERS = {
    'README.txt': 'read me',
    'a.xye': '1 2 3',
    'b.xye': '4 5 6',
    'c.xye': '7 8 9',
    '.DS_Store': 'finder',
}


def test_opening_names_the_other_files(tmp_path, capfd):
    edi.Project.load(packed(tmp_path / 'sent.zip', 'lbco/', OTHERS))
    said = capfd.readouterr().err
    named = 'README.txt, a.xye, b.xye and 1 more.'
    assert f'sent.zip also holds files beside the project: {named}' in said


def test_the_other_files_are_never_lost(tmp_path):
    archive = packed(tmp_path / 'sent.zip', 'lbco/', OTHERS)
    before = archive.read_bytes()
    project = edi.Project.load(archive)
    project.metadata.title = 'changed'
    for save, option in ((project.save, 'save_as'), (project._save_silent, '--overwrite')):
        with pytest.raises(
            edi.IoError, match=rf'README\.txt, a\.xye, b\.xye and 1 more.*{option}'
        ):
            save()
    assert archive.read_bytes() == before
    assert Path(project.location) == archive

    # Another name takes the change, and is the project's own archive from then on.
    project.save_as(tmp_path / 'mine.zip')
    project.save()
    assert edi.Project.load(tmp_path / 'mine.zip').metadata.title == 'changed'
    assert archive.read_bytes() == before


@pytest.mark.parametrize(
    ('top', 'others', 'kept'),
    [
        (
            'lbco/',
            {'.DS_Store': 'finder', '._lbco': 'finder', 'Thumbs.db': 'x', 'desktop.ini': 'x'},
            set(),
        ),
        ('lbco/', {'lbco/notes/beam time.txt': 'mine'}, {'notes/beam time.txt'}),
        ('', {'README.txt': 'read me'}, {'README.txt'}),
    ],
    ids=['system files', 'inside the folder', 'project at the top'],
)
def test_an_archive_without_them_is_saved_as_before(tmp_path, capfd, top, others, kept):
    archive = packed(tmp_path / 'sent.zip', top, others)
    project = edi.Project.load(archive)
    assert 'beside the project' not in capfd.readouterr().err
    project.metadata.title = 'changed'
    project.save()
    assert names(archive) >= kept | {'project.edi'}
    assert edi.Project.load(archive).metadata.title == 'changed'
