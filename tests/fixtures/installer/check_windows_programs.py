# SPDX-License-Identifier: BSD-3-Clause
"""The installer names every program of Windows it starts by its full path."""

import importlib.util
import json
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
SPEC = importlib.util.spec_from_file_location(
    'installer_package', ROOT / 'tools/installer/package.py'
)
PACKAGE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(PACKAGE)
SYSTEM = 'C:\\Windows\\System32\\'
REG, CMD = SYSTEM + 'reg.exe', SYSTEM + 'cmd.exe'
SHELL = SYSTEM + 'WindowsPowerShell\\v1.0\\powershell.exe'


def ran(*present: str, folder: str = 'C:\\Windows', capture: str = '') -> dict:
    """What the scripts answer and start when these files are there."""
    script = Path(__file__).with_name('windows_programs.mjs')
    with tempfile.TemporaryDirectory() as written:
        # As packaging writes them, with the component list in the two that show it.
        for name in ('Installer.qs', 'installscript.qs', 'assistantscript.qs'):
            source = (ROOT / 'tools/installer' / name).read_text(encoding='utf-8')
            (Path(written) / name).write_text(
                PACKAGE.with_component_list(source, 0), encoding='utf-8'
            )
        words = [shutil.which('node'), script, written, folder, capture, *present]
        return json.loads(subprocess.check_output(words, text=True, encoding='utf-8'))


def test_the_theme_and_the_free_space_come_from_the_programs_of_windows():
    assert ran(REG, SHELL) == {'dark': True, 'space': '4096', 'started': [REG, SHELL]}


def test_a_missing_program_is_not_looked_for_elsewhere():
    assert ran() == {'dark': False, 'space': 'NaN', 'started': []}
    assert ran(REG, SHELL, folder='') == {'dark': False, 'space': 'NaN', 'started': []}


def test_the_page_pictures_start_the_command_shell_of_windows():
    started = ran(REG, SHELL, CMD, capture='C:/pages')['started']
    assert started == [REG, SHELL, *[CMD] * 6]
