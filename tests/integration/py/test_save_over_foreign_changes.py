# SPDX-License-Identifier: BSD-3-Clause
"""A save never replaces what another program changed since the project was opened (ADR-0137).

The expected names and bytes are those of the changes the test makes in the files.
"""

import os
import shutil
import zipfile
from pathlib import Path

import edi
import pytest
from edi.__main__ import build_parser, main

ROOT = Path(__file__).resolve().parents[3]
PROJECT = ROOT / 'tests/fixtures/projects/pd-neut-cwl_lbco_simulation/project'
MEASURED = ROOT / 'tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project'
MINE = 'Saved from this session'


@pytest.fixture
def folder(tmp_path):
    return shutil.copytree(PROJECT, tmp_path / 'lbco')


def edited(file: Path) -> bytes:
    """What an editor leaves: the file with one more line."""
    file.write_bytes(file.read_bytes() + b'\n# checked by hand\n')
    return file.read_bytes()


def packed(archive: Path, top: str = '', others: dict[str, str] | None = None) -> Path:
    with zipfile.ZipFile(archive, 'w') as out:
        for file in sorted(p for p in PROJECT.rglob('*') if p.is_file()):
            out.write(file, top + file.relative_to(PROJECT).as_posix())
        for name, text in (others or {}).items():
            out.writestr(name, text)
    return archive


def title(place: Path) -> str:
    return edi.Project.load(place).metadata.title


@pytest.mark.parametrize(
    'name',
    ['project.edi', 'structures/lbco.edi', 'experiments/hrpt.edi', 'analysis/analysis.edi'],
    ids=['project', 'structure', 'experiment', 'analysis'],
)
def test_a_changed_file_stops_the_save_and_is_named(folder, name):
    project = edi.Project.load(folder)
    project.metadata.title = MINE
    theirs = edited(folder / name)
    with pytest.raises(
        edi.IoError, match=rf'another program changed {name} since.*overwrite=True'
    ):
        project.save()
    assert (folder / name).read_bytes() == theirs, "the other program's change is still there"
    assert title(folder) != MINE, 'a refused save writes nothing'

    with pytest.raises(edi.IoError, match=rf'changed {name} since.*--overwrite'):
        project._save_silent()
    project.save(overwrite=True)
    assert title(folder) == MINE, 'the save goes over the change once the user says so'
    project.save()


def test_an_added_file_is_named(folder):
    project = edi.Project.load(folder)
    second = folder / 'structures/second.edi'
    shutil.copy(folder / 'structures/lbco.edi', second)
    with pytest.raises(edi.IoError, match=r'changed structures/second\.edi since'):
        project.save()
    assert second.is_file(), 'a file another program added is kept'


def test_a_removed_file_comes_back(folder):
    project = edi.Project.load(folder)
    (folder / 'structures/lbco.edi').unlink()
    project.save()
    assert (folder / 'structures/lbco.edi').is_file(), (
        'nothing is lost by writing a file that is gone, so the save does it'
    )


def test_the_same_content_never_asks(folder):
    project = edi.Project.load(folder)
    project.metadata.title = MINE
    for file in [p for p in folder.rglob('*') if p.is_file()]:
        # As a checkout on another system leaves it: new times and other line ends.
        content = file.read_bytes()
        file.unlink()
        file.write_bytes(content.replace(b'\n', b'\r\n'))
        os.utime(file, (0, 0))
    project.save()
    assert title(folder) == MINE, 'new times and line ends alone are no change'


def test_a_change_within_the_same_time_and_size_asks(folder):
    # A network drive may keep whole seconds only.
    file = folder / 'structures/lbco.edi'
    at = file.stat()
    before = file.read_bytes()
    project = edi.Project.load(folder)
    theirs = before.replace(b'3.8', b'3.7', 1)
    assert theirs != before, 'the example holds a cell edge the test can change'
    file.write_bytes(theirs)
    os.utime(file, ns=(at.st_atime_ns, at.st_mtime_ns))
    with pytest.raises(edi.IoError, match=r'changed structures/lbco\.edi since'):
        project.save()
    assert file.read_bytes() == theirs, "the other program's change is still there"


def test_a_saved_report_never_asks(folder):
    project = edi.Project.load(folder)
    project.report.save()
    assert (folder / 'reports/report.edi').is_file(), 'the report saves its settings by itself'
    project.metadata.title = MINE
    project.save()
    assert title(folder) == MINE, "edi's own writes are no other program's change"


def test_results_and_the_files_of_the_user_never_ask(folder):
    project = edi.Project.load(folder)
    (folder / 'analysis/results.csv').write_text('file,chi2\n')
    (folder / 'notes.txt').write_text('mine')
    project.save()
    assert (folder / 'notes.txt').read_text() == 'mine', "a save carries the user's own files"
    assert (folder / 'analysis/results.csv').is_file(), 'a save carries the results of a scan'


@pytest.mark.parametrize('name', ['second', 'third.zip'])
def test_a_new_place_never_asks(folder, tmp_path, name):
    project = edi.Project.load(folder)
    project.save_as(tmp_path / name)
    project.metadata.title = MINE
    project.save()
    assert title(tmp_path / name) == MINE, 'the project follows its new place'


def test_a_copy_saved_elsewhere_leaves_the_question(folder, tmp_path):
    project = edi.Project.load(folder)
    file = folder / 'experiments/hrpt.edi'
    theirs = edited(file)
    project.export_zip(tmp_path / 'copy.zip')
    with pytest.raises(edi.IoError, match=r'changed experiments/hrpt\.edi since'):
        project.save()
    project.save_as(tmp_path / 'both')
    project.save()
    assert file.read_bytes() == theirs, "another name keeps the other program's change"


def test_a_changed_archive_stops_the_save(tmp_path):
    archive = packed(tmp_path / 'sent.zip')
    project = edi.Project.load(archive)
    other = edi.Project.load(archive)
    other.metadata.title = 'theirs'
    other.save()
    theirs = archive.read_bytes()
    project.metadata.title = MINE
    with pytest.raises(edi.IoError, match=r'another program changed sent\.zip since'):
        project.save()
    assert archive.read_bytes() == theirs, "the other session's archive is still there"
    project.save(overwrite=True)
    assert title(archive) == MINE, 'the save goes over the archive once the user says so'


def test_overwrite_takes_an_archive_with_other_files(tmp_path):
    archive = packed(tmp_path / 'sent.zip', 'lbco/', {'README.txt': 'read me'})
    edi.Project.load(archive).save(overwrite=True)
    with zipfile.ZipFile(archive) as read:
        names = read.namelist()
    assert 'project.edi' in names, 'the archive holds the project'
    assert 'README.txt' not in names, 'the files beside the project go, as the user was told'


@pytest.mark.parametrize('command', ['fit', 'undo'])
def test_the_commands_take_overwrite(command):
    parser = build_parser()
    assert parser.parse_args([command, 'p', '--overwrite']).overwrite is True, (
        'the option the refusal names exists'
    )
    assert parser.parse_args([command, 'p']).overwrite is False, 'a command asks by itself'


def test_a_refused_save_of_a_fit_keeps_the_fit_beside_the_project(folder):
    project = edi.Project.load(folder)
    project.metadata.title = MINE
    file = folder / 'structures/lbco.edi'
    theirs = edited(file)
    kept = folder.with_name('lbco-fitted')
    for place in (kept, folder.with_name('lbco-fitted-2')):
        with pytest.raises(
            edi.IoError,
            match=rf'changed structures/lbco\.edi since.* kept in \S*{place.name}\. .*--overwrite',
        ):
            project._save_silent(False, True)
        assert title(place) == MINE, 'the fit is whole in a new folder beside the project'
    assert file.read_bytes() == theirs, "the other program's change is still there"
    assert title(folder) != MINE, 'the project is as the other program left it'

    project._save_silent(True, True)
    assert title(folder) == MINE, '--overwrite saves in place'
    assert not folder.with_name('lbco-fitted-3').exists(), 'and keeps nothing beside it'


@pytest.mark.parametrize('option', [[], ['--overwrite']], ids=['asked', 'overwrite'])
def test_a_file_changed_during_a_fit_command(tmp_path, monkeypatch, capsys, option):
    folder = shutil.copytree(MEASURED, tmp_path / 'lbco')
    file = folder / 'structures/lbco.edi'
    save = edi.Project._save_fitted
    theirs = []

    def edit_then_save(project, *args):
        theirs.append(edited(file))
        return save(project, *args)

    monkeypatch.setattr(edi.Project, '_save_fitted', edit_then_save)
    code = main(['fit', str(folder), *option])
    kept = tmp_path / 'lbco-fitted'
    if option:
        assert code == 0, 'the user asked to save over any change'
        assert file.read_bytes() != theirs[0], 'the fitted structure is saved in place'
        assert not kept.exists(), 'nothing is left beside the project'
        return
    assert code == 1, 'a command that could not save its fit says so'
    assert 'another program changed structures/lbco.edi' in capsys.readouterr().err, (
        'the changed file is named'
    )
    assert file.read_bytes() == theirs[0], "the other program's change is still there"
    fitted = edi.Project.load(kept).structures['lbco'].atom_sites['La'].adp_iso
    assert fitted.uncertainty, 'the fit is whole in a new folder beside the project'
