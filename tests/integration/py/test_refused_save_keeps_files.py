# SPDX-License-Identifier: BSD-3-Clause
"""A refused save leaves the project's files as they were, and they open again (ADR-0052).

A program that shows dates in another language may make a save fail at its date. Whether the save
is refused or not, the project on the disk must stay whole.
"""

import locale
import shutil
import subprocess
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[3]
PROJECT = ROOT / 'tests/fixtures/projects/pd-neut-cwl_lbco_simulation/project'
SOURCES = Path('/usr/share/i18n/locales')
# No short month name is an English one in Russian, in any month.
NAME = 'russian.UTF-8'


def files(folder: Path) -> dict[str, bytes]:
    return {
        path.relative_to(folder).as_posix(): path.read_bytes()
        for path in folder.rglob('*')
        if path.is_file()
    }


@pytest.fixture
def russian_dates(tmp_path, monkeypatch):
    """Turns this process's dates to Russian, with a locale compiled for the test."""
    if shutil.which('localedef') is None or not (SOURCES / 'ru_RU').exists():
        pytest.skip('this machine cannot compile a locale')
    source = tmp_path / 'source'
    source.write_text('LC_TIME\ncopy "ru_RU"\nEND LC_TIME\n', encoding='utf-8')
    subprocess.run(
        ['localedef', '-c', '-i', str(source), '-f', 'UTF-8', str(tmp_path / NAME)],
        capture_output=True,
        check=False,
    )
    monkeypatch.setenv('LOCPATH', str(tmp_path))
    before = locale.setlocale(locale.LC_TIME)
    yield lambda: locale.setlocale(locale.LC_TIME, NAME)
    locale.setlocale(locale.LC_TIME, before)


def test_a_save_in_another_language_never_costs_the_project(tmp_path, russian_dates):
    folder = shutil.copytree(PROJECT, tmp_path / 'lbco')
    project = edi.Project.load(folder)
    before = files(folder)
    russian_dates()
    assert locale.nl_langinfo(locale.ABMON_12) != 'Dec', 'the program shows dates in Russian'
    refused = False
    try:
        project.save()
    except edi.IoError:
        refused = True
    locale.setlocale(locale.LC_TIME, 'C')
    if refused:
        assert files(folder) == before, 'a refused save changes no file'
    assert edi.Project.load(folder).name == project.name, 'the project on the disk opens again'
