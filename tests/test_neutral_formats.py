# SPDX-License-Identifier: BSD-3-Clause
"""Numbers, dates and fixed words of edi do not follow the user's language (ADR-0144)."""

from __future__ import annotations

import re
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[1]
CALL = 'use_neutral_formats();'
# An object made in the program, and Qt Test's macros that make one before the first test.
OBJECT = re.compile(r'^ *\w*Application \w+\(argc, argv\);.*\n', re.MULTILINE)
MADE_BY_QT = re.compile(
    r'^(QTEST_MAIN|QTEST_GUILESS_MAIN)\(|quick_test_main_with_setup\(', re.MULTILINE
)
FIRST_STEP = re.compile(r'void (initTestCase|applicationAvailable)\(\) \{\s*')
# Fixtures that check Qt alone, without edi's numbers.
QT_ONLY = {
    'application_errors/probe.cpp',
    'chart_handover/driver.cpp',
    'settings_identity/probe.cpp',
} | {f'onboarding/native/{name}_probe.cpp' for name in ('geometry', 'log', 'payload')}


def _programs() -> list[Path]:
    fixtures = ROOT / 'tests/fixtures'
    app = ROOT / 'app'
    files = [*fixtures.rglob('*.cpp'), *app.glob('*.cpp')]
    files.extend(
        path
        for folder in app.iterdir()
        if folder.name != 'examples' and folder.is_dir()
        for path in folder.rglob('*.cpp')
    )
    exempt = {fixtures / name for name in QT_ONLY}
    texts = {path: path.read_text(encoding='utf-8') for path in files if path not in exempt}
    return sorted(
        path for path, text in texts.items() if OBJECT.search(text) or MADE_BY_QT.search(text)
    )


@pytest.mark.parametrize('path', _programs(), ids=lambda path: str(path.relative_to(ROOT)))
def test_the_formats_are_set_right_after_the_application_object(path: Path) -> None:
    text = path.read_text(encoding='utf-8')
    starts = [match.end() for match in OBJECT.finditer(text)]
    if MADE_BY_QT.search(text):
        step = FIRST_STEP.search(text)
        assert step, 'no first step to set the formats in'
        starts.append(step.end())
    for start in starts:
        assert text[start : start + 80].lstrip().startswith(('edi_app::' + CALL, CALL))


def test_the_app_itself_is_among_the_programs() -> None:
    assert ROOT / 'app/main.cpp' in _programs()


def test_fixed_words_are_compared_without_the_users_language() -> None:
    folded = re.compile(r'\bto(lower|upper)\(')
    files = [
        path
        for name in ('core', 'app/src', 'lib/src', 'cli')
        for path in (ROOT / name).rglob('*.[ch]pp')
    ]
    found = [
        f'{path.relative_to(ROOT)}:{number}'
        for path in files
        if 'third_party' not in path.parts
        for number, line in enumerate(path.read_text(encoding='utf-8').splitlines(), 1)
        if folded.search(line)
    ]
    assert len(files) > 100
    assert not found, 'use edi/ascii_text.hpp'
