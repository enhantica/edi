# SPDX-License-Identifier: BSD-3-Clause
"""Check that tools/installer/ifw.json pins the newest Qt Installer Framework Qt serves.

The first job of installers.yml runs it before any installer job. Qt replaces old archives
in place, so an older pin stops downloading: on a newer version, or a pinned archive gone,
it prints the newest version and archive URLs and exits 1. The pin keeps its SHA-256
values; moving it is a normal change.

pixi run ifw-latest-test tests the parsing on saved listings.
"""

from __future__ import annotations

import json
import re
import sys
import urllib.request
from pathlib import Path

REPOSITORY = 'https://download.qt.io/online/qtsdkrepository'
# ifw.json's platform names and the repository folders that hold each one's archive.
FOLDERS = {'linux': 'linux_x64', 'macos': 'mac_x64', 'windows': 'windows_x86'}
PIN = Path(__file__).with_name('ifw.json')

HREF = re.compile(r'href="([^"?/][^"]*)"')
ARCHIVE = re.compile(r'^(\d+)\.(\d+)\.(\d+)-(\d+)-(\d+)ifw-([\w.-]+)\.7z$')


def links(listing: str) -> list[str]:
    """The entries of a repository folder listing, relative to the folder."""
    return HREF.findall(listing)


def newest_tools(listing: str) -> int | None:
    """The highest tools_ifw_N folder in a listing of <platform>/ifw/, as N, or None."""
    numbers = [
        int(m.group(1)) for m in map(re.compile(r'^tools_ifw_(\d+)/$').match, links(listing)) if m
    ]
    return max(numbers, default=None)


def archives(listing: str) -> dict[str, tuple[tuple[int, ...], str]]:
    """The IFW archives of a qt.tools.ifw.N/ listing: {name: (version, variant)}."""
    found: dict[str, tuple[tuple[int, ...], str]] = {}
    for name in links(listing):
        match = ARCHIVE.match(name)
        if match:
            found[name] = (tuple(int(part) for part in match.groups()[:5]), match.group(6))
    return found


def newest_archive(listing: str, variant: str) -> str | None:
    """The newest archive name of a variant (linux-x64, mac-universal, win-x64), or None."""
    candidates = [
        (key, name) for name, (key, kind) in archives(listing).items() if kind == variant
    ]
    return max(candidates)[1] if candidates else None


def variant_of(url: str) -> str | None:
    """The variant an archive URL names, or None."""
    match = ARCHIVE.match(url.rsplit('/', 1)[-1])
    return match.group(6) if match else None


def version_of(url: str) -> str | None:
    """The version an archive URL names, as 4.11.1, or None."""
    match = ARCHIVE.match(url.rsplit('/', 1)[-1])
    return '.'.join(match.groups()[:3]) if match else None


def compare(pin: dict, listings: dict[str, tuple[str, str]]) -> list[str]:
    """The pin's problems, given {platform: (archive folder URL, its listing)}; [] if newest."""
    problems: list[str] = []
    newest: dict[str, str] = {}
    for platform, entry in pin['platforms'].items():
        variant = variant_of(entry['url'])
        if platform not in listings or variant is None:
            problems.append(f'{platform}: cannot read the pinned archive name in {entry["url"]}')
            continue
        folder, listing = listings[platform]
        name = newest_archive(listing, variant)
        if name is None:
            problems.append(f'{platform}: no {variant} archive in {folder}')
            continue
        newest[platform] = folder + name
        if entry['url'] != newest[platform]:
            problems.append(f'{platform}: pinned {entry["url"]}, newest {newest[platform]}')
    versions = {version_of(url) for url in newest.values()}
    if len(versions) == 1 and pin['version'] not in versions:
        problems.append(f'version: pinned {pin["version"]}, newest {versions.pop()}')
    return problems


def fetch(url: str) -> str:
    """One listing from Qt's repository."""
    # Only REPOSITORY's https URLs reach here.
    with urllib.request.urlopen(url, timeout=60) as response:  # noqa: S310
        return response.read().decode('utf-8', 'replace')


def main() -> int:
    """Compare the pin with the newest archives for every platform."""
    pin = json.loads(PIN.read_text())
    listings = {}
    for platform, folder in FOLDERS.items():
        base = f'{REPOSITORY}/{folder}/ifw/'
        number = newest_tools(fetch(base))
        if number is None:
            print(f'{platform}: no tools_ifw_N folder in {base}')
            return 1
        archive_folder = f'{base}tools_ifw_{number}/qt.tools.ifw.{number}/'
        listings[platform] = (archive_folder, fetch(archive_folder))
    problems = compare(pin, listings)
    for problem in problems:
        print(problem)
    if problems:
        print('Move tools/installer/ifw.json, with the SHA-256 values, to the newest archives.')
        return 1
    print(f'Installer Framework {pin["version"]} is the newest Qt serves.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
