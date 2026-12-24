# SPDX-License-Identifier: BSD-3-Clause
"""edi reads other programs' words the same in a program with another language (ADR-0144)."""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[1]
PROJECTS = ROOT / 'tests/fixtures/legacy_powder_projects'
# In Turkish the small letter of `I` is a dotless one, so the C library leaves `I` as it is. In
# ISO-8859-9 the first byte of a UTF-8 `ü` is a letter of its own.
LOCALES = {'turkish.UTF-8': 'UTF-8', 'turkish.ISO-8859-9': 'ISO-8859-9'}


@pytest.fixture(scope='module')
def locales(tmp_path_factory: pytest.TempPathFactory) -> Path:
    """Return a folder with the Turkish locales, compiled here: a machine need not have them."""
    folder = tmp_path_factory.mktemp('locales')
    if shutil.which('localedef') is None or not Path('/usr/share/i18n/locales/tr_TR').exists():
        why = 'this machine cannot compile a locale'
        if os.environ.get('RUNNER_OS') == 'Linux':  # CI's Linux job is where these tests count
            pytest.fail(why)
        pytest.skip(why)
    (folder / 'source').write_text('LC_CTYPE\ncopy "tr_TR"\nEND LC_CTYPE\n', encoding='utf-8')
    for name, charmap in LOCALES.items():
        command = ['localedef', '-c', '-i', folder / 'source', '-f', charmap, folder / name]
        made = subprocess.run(command, capture_output=True, text=True, check=False)
        assert (folder / name).is_dir(), made.stderr
    return folder


def run(script: str, locale: str, locales: Path, folder: Path) -> str:
    start = f'import locale\nlocale.setlocale(locale.LC_CTYPE, {locale!r})\nimport edi\n'
    done = subprocess.run(
        [sys.executable, '-W', 'ignore', '-c', start + script],
        cwd=folder,
        env=os.environ | {'LOCPATH': str(locales), 'PYTHONUTF8': '1'},
        capture_output=True,
        encoding='utf-8',
        timeout=60,
        check=False,
    )
    assert done.returncode == 0, done.stderr
    return done.stdout


def test_an_element_in_capitals_is_read_from_gsas(locales: Path, tmp_path: Path) -> None:
    shutil.copytree(PROJECTS / 'gsas', tmp_path / 'gsas')
    project = tmp_path / 'gsas/one.exp'
    text = project.read_text(encoding='utf-8')
    atom = 'CRS1  AT  3A  P         '
    assert text.count(atom) == 1
    project.write_text(text.replace(atom, 'CRS1  AT  3A  SI+4      '), encoding='utf-8')
    script = "print(edi.Project.load('gsas/one.exp').structures[0].atom_sites[2].type_symbol)"
    assert run(script, 'turkish.UTF-8', locales, tmp_path) == 'Si4+\n'


def test_an_element_in_capitals_is_written_to_gsas(locales: Path, tmp_path: Path) -> None:
    shutil.copytree(PROJECTS / 'jana', tmp_path / 'jana')
    script = """
project = edi.Project.load('jana/one.m50')
project.structures[0].atom_sites[0].type_symbol = 'SI'
project.export('GSAS-II', 'copy', fixed=True)
print(edi.Project.load('copy/project.gpx').structures[0].atom_sites[0].type_symbol)
"""
    assert run(script, 'turkish.UTF-8', locales, tmp_path) == 'Si\n'


def test_a_restriction_in_capitals_is_read_from_jana(locales: Path, tmp_path: Path) -> None:
    # The file's `restric Si1 12 Ge1` keeps the two displacement parameters equal.
    shutil.copytree(PROJECTS / 'jana', tmp_path / 'jana')
    project = tmp_path / 'jana/one.m50'
    text = project.read_text(encoding='utf-8')
    for word in ('refine\n', '  restric '):
        assert text.count(word) == 2 - word.startswith(' ')
        text = text.replace(word, word.upper())
    project.write_text(text, encoding='utf-8')
    script = "print(len(edi.Project.load('jana/one.m50').analysis.constraints))"
    assert run(script, 'turkish.UTF-8', locales, tmp_path) == '1\n'


def test_a_letter_of_two_bytes_is_not_cut_in_a_name(locales: Path, tmp_path: Path) -> None:
    (tmp_path / 'jana').mkdir()
    for path in (PROJECTS / 'jana').iterdir():
        shutil.copy(path, tmp_path / 'jana' / path.name.replace('one', 'prüf'))
    script = "print(edi.Project.load('jana/prüf.m50').structures[0].name)"
    assert run(script, 'turkish.ISO-8859-9', locales, tmp_path) == 'pr__f\n'
