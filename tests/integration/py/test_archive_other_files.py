# SPDX-License-Identifier: BSD-3-Clause
"""An archive with other files beside its project's folder is never saved over (ADR-0052).

The expected names and bytes are the ones the test packs into the archive.
"""

import zipfile
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[3]
PROJECT = ROOT / 'tests/fixtures/projects/pd-neut-cwl_lbco_simulation/project'
OTHERS = {
    'README.txt': 'read me',
    'a.xye': '1 2 3',
    'b.xye': '4 5 6',
    'c.xye': '7 8 9',
    '.DS_Store': 'finder',
}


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


def test_opening_names_the_other_files(tmp_path, capfd):
    edi.Project.load(packed(tmp_path / 'sent.zip', 'lbco/', OTHERS))
    said = capfd.readouterr().err
    assert (
        'sent.zip also holds files beside the project: README.txt, a.xye, b.xye and 1 more.'
    ) in said, "opening names the user's files and leaves out what a system adds by itself"


@pytest.mark.parametrize(
    ('save', 'way_out'),
    [('save', r'save_as with another name.*overwrite=True'), ('_save_silent', '--overwrite')],
    ids=['script', 'command'],
)
def test_the_other_files_are_never_lost(tmp_path, save, way_out):
    archive = packed(tmp_path / 'sent.zip', 'lbco/', OTHERS)
    before = archive.read_bytes()
    project = edi.Project.load(archive)
    project.metadata.title = 'changed'
    with pytest.raises(edi.IoError, match=rf'README\.txt, a\.xye, b\.xye and 1 more\..*{way_out}'):
        getattr(project, save)()
    assert archive.read_bytes() == before, 'a refused save leaves the archive as it was'
    assert Path(project.location) == archive, 'the project still belongs to its archive'

    project.save_as(tmp_path / 'mine.zip')
    project.save()
    assert edi.Project.load(tmp_path / 'mine.zip').metadata.title == 'changed', (
        "another name takes the change and is the project's own archive from then on"
    )
    assert archive.read_bytes() == before, 'the archive that was opened is left as it was'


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
    ids=['system-files', 'inside-the-folder', 'project-at-the-top'],
)
def test_an_archive_without_them_is_saved_as_before(tmp_path, capfd, top, others, kept):
    archive = packed(tmp_path / 'sent.zip', top, others)
    project = edi.Project.load(archive)
    assert 'beside the project' not in capfd.readouterr().err, (
        'nothing is said when a save loses nothing'
    )
    project.metadata.title = 'changed'
    project.save()
    assert names(archive) >= kept | {'project.edi'}, "the user's files in the project are kept"
    assert edi.Project.load(archive).metadata.title == 'changed', 'the change is saved'
