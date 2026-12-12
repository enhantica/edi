# SPDX-License-Identifier: BSD-3-Clause
# ruff: noqa: S101 - pytest tests
"""The Installer Framework check on listings saved from download.qt.io on 2026-12-12.

pixi run ifw-latest-test
"""

from __future__ import annotations

import copy
import json
from pathlib import Path

import ifw_latest

# Rows of download.qt.io/online/qtsdkrepository/linux_x64/ifw/ as served, their first cells cut.
IFW = """<a href="/online/qtsdkrepository/linux_x64/">Parent Directory</a></td></tr>
<a href="tools_ifw_411/">tools_ifw_411/</a></td><td align="right">07-Dec-2026 13:03  </td></tr>
<a href="tools_ifw_410/">tools_ifw_410/</a></td><td align="right">23-Jun-2026 10:12  </td></tr>
<a href="tools_ifw_49/">tools_ifw_49/</a></td><td align="right">11-Mar-2025 09:40  </td></tr>
<a href="?C=N;O=A">Name</a> <a href="/static/style.css">"""

ROW = '<a href="{0}">{0}</a></td><td align="right">07-Dec-2026 13:03  </td><td> 64M </td></tr>\n'


def folder_listing(*names: str) -> str:
    return ''.join(ROW.format(name) for name in names)


STAMP = '4.11.1-0-202612021339'
FOLDER = 'https://download.qt.io/online/qtsdkrepository/{}/ifw/tools_ifw_411/qt.tools.ifw.411/'
VARIANTS = {
    'linux': ('linux_x64', 'linux-x64'),
    'macos': ('mac_x64', 'mac-universal'),
    'windows': ('windows_x86', 'win-x64'),
}


def served(stamp: str = STAMP) -> dict[str, tuple[str, str]]:
    listings: dict[str, tuple[str, str]] = {}
    for platform, (folder, variant) in VARIANTS.items():
        names = [
            f'{stamp}meta.7z',
            f'{stamp}ifw-{variant}.7z',
            f'{stamp}ifw-{variant}.7z.sha1',
            f'{stamp}ifw-{variant}.7z.mirrorlist',
        ]
        listings[platform] = (FOLDER.format(folder), folder_listing(*names))
    return listings


def pin() -> dict:
    return json.loads((Path(ifw_latest.__file__).with_name('ifw.json')).read_text())


def test_newest_tools_folder_is_the_highest_number_not_the_first_or_the_longest() -> None:
    assert ifw_latest.newest_tools(IFW) == 411
    assert ifw_latest.newest_tools(IFW.replace('tools_ifw_49/', 'tools_ifw_412/')) == 412
    assert ifw_latest.newest_tools('<a href="/static/style.css">') is None


def test_only_installer_framework_archives_are_read() -> None:
    listing = served()['linux'][1]
    assert list(ifw_latest.archives(listing)) == [f'{STAMP}ifw-linux-x64.7z']


def test_newest_archive_compares_versions_as_numbers() -> None:
    listing = folder_listing(
        '4.9.0-0-202503110940ifw-linux-x64.7z',
        '4.11.1-0-202612021339ifw-linux-x64.7z',
        '4.10.0-0-202606231012ifw-linux-x64.7z',
    )
    assert (
        ifw_latest.newest_archive(listing, 'linux-x64') == '4.11.1-0-202612021339ifw-linux-x64.7z'
    )
    assert ifw_latest.newest_archive(listing, 'win-x64') is None


def test_the_committed_pin_matches_the_saved_listings() -> None:
    assert ifw_latest.compare(pin(), served()) == []


def test_a_newer_version_is_named_with_its_archive_urls() -> None:
    newer = '4.11.2-0-202701151200'
    problems = ifw_latest.compare(pin(), served(newer))
    linux = f'{FOLDER.format("linux_x64")}{newer}ifw-linux-x64.7z'
    assert f'linux: pinned {pin()["platforms"]["linux"]["url"]}, newest {linux}' in problems
    assert any(
        problem.startswith('macos: ') and problem.endswith(f'{newer}ifw-mac-universal.7z')
        for problem in problems
    )
    assert any(
        problem.startswith('windows: ') and problem.endswith(f'{newer}ifw-win-x64.7z')
        for problem in problems
    )
    assert 'version: pinned 4.11.1, newest 4.11.2' in problems


def test_a_pinned_archive_gone_from_the_repository_is_a_problem() -> None:
    listings = served()
    folder, _ = listings['windows']
    listings['windows'] = (folder, folder_listing(f'{STAMP}meta.7z'))
    assert ifw_latest.compare(pin(), listings) == [f'windows: no win-x64 archive in {folder}']


def test_a_pin_in_an_older_tools_folder_is_a_problem() -> None:
    stale = copy.deepcopy(pin())
    stale['platforms']['linux']['url'] = stale['platforms']['linux']['url'].replace(
        'tools_ifw_411/qt.tools.ifw.411', 'tools_ifw_410/qt.tools.ifw.410'
    )
    problems = ifw_latest.compare(stale, served())
    assert len(problems) == 1 and problems[0].startswith('linux: pinned ')
