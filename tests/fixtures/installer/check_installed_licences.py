# SPDX-License-Identifier: BSD-3-Clause
"""Install the desktop app's licence files by the app's own CMake rules and compare every text."""

import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
MATH = ROOT / 'third_party/jkqtmathtext'
FONTS = ROOT / 'app/resources/fonts/licenses'
# The text each name must hold: the plain names are edi's, a component's text names its component.
EXPECTED = {
    'LICENSE': ROOT / 'LICENSE',
    'COPYING': ROOT / 'COPYING',
    'THIRD-PARTY-NOTICES': ROOT / 'THIRD-PARTY-NOTICES',
    'DEPENDENCIES.md': ROOT / 'DEPENDENCIES.md',
    'DISTRIBUTION-LICENSE.md': ROOT / 'app/DISTRIBUTION-LICENSE.md',
    'PT-Sans-OFL.txt': FONTS / 'PT-Sans-OFL.txt',
    'PT-Mono-OFL.txt': FONTS / 'PT-Mono-OFL.txt',
    'Noto-Sans-OFL.txt': FONTS / 'Noto-Sans-OFL.txt',
    'Noto-Sans-Mono-OFL.txt': FONTS / 'Noto-Sans-Mono-OFL.txt',
    'JKQtPlotter-LICENSE': MATH / 'LICENSE',
    'XITS-OFL.txt': MATH / 'lib/jkqtmathtext/resources/xits/OFL.txt',
}


def test_each_licence_text_is_installed_under_its_own_name(tmp_path):
    build, stage = tmp_path / 'build', tmp_path / 'stage'
    (tmp_path / 'CMakeLists.txt').write_text(
        'cmake_minimum_required(VERSION 3.26)\nproject(licences LANGUAGES NONE)\n'
        f'set(PROJECT_SOURCE_DIR "{ROOT.as_posix()}")\nset(CMAKE_INSTALL_DOCDIR doc)\n'
        + licence_rules(),
        encoding='utf-8',
    )
    for command in (
        ['cmake', '-G', 'Ninja', '-S', tmp_path, '-B', build],
        ['cmake', '--install', build, '--component', 'desktop', '--prefix', stage],
    ):
        subprocess.run(command, check=True, timeout=30, capture_output=True)
    installed = {path.name: path.read_bytes() for path in (stage / 'doc').iterdir()}
    wrong = [name for name, text in EXPECTED.items() if installed.get(name) != text.read_bytes()]
    assert not wrong, f'Installed with another text, or not at all: {wrong}'
    assert installed.keys() == EXPECTED.keys(), 'A new licence file needs its line in this test.'
    beside = [name for name, data in installed.items() if (build / name).read_bytes() != data]
    assert not beside, f'Another text beside the built app than in the installed one: {beside}'


def test_the_notices_give_the_installed_names():
    notices = (ROOT / 'THIRD-PARTY-NOTICES').read_text(encoding='utf-8')
    named = re.findall(r'bundled\b.* as (\S+)\.$', notices, re.MULTILINE)
    assert named == ['JKQtPlotter-LICENSE', 'XITS-OFL.txt']


def licence_rules():
    """The commands of app/CMakeLists.txt that list, copy and install the licence files."""
    text = (ROOT / 'app/CMakeLists.txt').read_text(encoding='utf-8')
    rules = re.findall(
        r'^ *set\(EDI_APP_\w*LICENCE\w*\s[^)]+\)'
        r'|^foreach\(\w+ IN LISTS EDI_APP_LICENCE_FILES\)$.*?^endforeach\(\)$'
        r'|^install\(FILES \$\{EDI_APP_LICENCE\w*\}[^)]*\)',
        text,
        re.MULTILINE | re.DOTALL,
    )
    assert rules[-1].startswith('install('), 'The install rule of the licence files was not found.'
    return '\n'.join(rules) + '\n'
