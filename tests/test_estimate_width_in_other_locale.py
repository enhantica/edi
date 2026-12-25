# SPDX-License-Identifier: BSD-3-Clause
"""A decimal width of the background estimate is read under a decimal comma (ADR-0144)."""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[1]
# Its experiment file holds `_background_estimate.width 7.25`.
PROJECT = ROOT / 'tests/fixtures/background_estimate/projects/lifecycle-guided'
LOCALE = 'russian.UTF-8'
SCRIPT = f"""
import locale, sys, edi
locale.setlocale(locale.LC_NUMERIC, "{LOCALE}")
assert locale.localeconv()["decimal_point"] == ","
print(repr(edi.Project.load(sys.argv[1]).experiments[0].background_estimate.width))
"""


def test_a_decimal_width_of_the_background_estimate_is_read(tmp_path: Path) -> None:
    if shutil.which('localedef') is None or not Path('/usr/share/i18n/locales/ru_RU').exists():
        pytest.skip('this machine cannot compile a locale')
    source = tmp_path / 'source'
    source.write_text('LC_NUMERIC\ncopy "ru_RU"\nEND LC_NUMERIC\n', encoding='utf-8')
    subprocess.run(
        ['localedef', '-c', '-i', str(source), '-f', 'UTF-8', str(tmp_path / LOCALE)],
        capture_output=True,
        check=False,
    )
    done = subprocess.run(
        [sys.executable, '-W', 'ignore', '-c', SCRIPT, str(PROJECT)],
        env=os.environ | {'LOCPATH': str(tmp_path)},
        capture_output=True,
        text=True,
        check=False,
        timeout=60,
    )
    assert done.returncode == 0, done.stderr
    assert float(done.stdout.split()[-1]) == 7.25
