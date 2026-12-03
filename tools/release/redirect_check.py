# SPDX-License-Identifier: BSD-3-Clause
"""Check that the download host applies its redirect rules before a release attaches anything.

The download host serves each component repository's Updates.xml, .sha1 files and meta.7z itself
and redirects every archive to its release asset (ADR-0071, ADR-0111). If the host stopped
applying the rules, an update would fetch nothing, so a release checks the live host first: for
each platform, the first archive the live Updates.xml lists must answer with a redirect to exactly
the asset ``distribution.redirect_rules`` names, and its .sha1 must be served, not redirected.

    python tools/release/redirect_check.py [--base URL]
"""

from __future__ import annotations

import argparse
import json
import sys
import urllib.error
import urllib.request
import xml.etree.ElementTree as ET  # noqa: S405 - the host's own small index, no DTDs
from collections.abc import Callable

from distribution import ROOT, redirect_rules, redirected
from promote import PLATFORMS

# (status, Location header, body) for a URL, without following a redirect.
Fetch = Callable[[str], tuple[int, str, bytes]]


class _Stay(urllib.request.HTTPRedirectHandler):
    redirect_request = staticmethod(lambda *_: None)  # report a redirect, never follow it


def fetch(url: str) -> tuple[int, str, bytes]:
    """One request that reports a redirect instead of following it."""
    opener = urllib.request.build_opener(_Stay)
    try:
        with opener.open(url, timeout=30) as response:
            return response.status, response.headers.get('Location', ''), response.read()
    except urllib.error.HTTPError as answer:
        return answer.code, answer.headers.get('Location', ''), b''


def problems(base: str, where_of: Callable[[str], str], get: Fetch = fetch) -> list[str]:
    """What is wrong with the host's redirects, one line per platform; empty when they work."""
    found = []
    for platform in PLATFORMS.values():
        where = where_of(platform).strip('/')
        status, _, body = get(f'{base}{where}/Updates.xml')
        if status != 200:
            found.append(f'{platform}: {where}/Updates.xml answered {status}')
            continue
        try:
            updates = ET.fromstring(body)  # noqa: S314 - see import
        except ET.ParseError:
            found.append(f'{platform}: {where}/Updates.xml is not XML')
            continue
        listed = [
            f'{package.findtext("Name")}/{package.findtext("Version")}{name}'
            for package in updates.findall('PackageUpdate')
            for name in package.findtext('DownloadableArchives', '').split(',')
            if name
        ]
        if not listed:
            found.append(f'{platform}: {where}/Updates.xml lists no archive')
            continue
        path = f'{where}/{listed[0]}'
        want = redirected(redirect_rules(where, platform), path)
        status, location, _ = get(base + path)
        if status not in {301, 302, 303, 307, 308} or location != want:
            got = f'{status} {location or "(no Location)"}'
            found.append(f'{platform}: {path} answered {got}, not a redirect to {want}')
        status, location, _ = get(f'{base}{path}.sha1')
        if status != 200:
            found.append(
                f'{platform}: {path}.sha1 answered {status} {location}, not the file itself'
            )
    return found


def main() -> int:
    distribution = json.loads((ROOT / 'data/distribution.json').read_text(encoding='utf-8'))
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('--base', default=distribution['primary_base'])
    args = parser.parse_args()
    stable = distribution['repository_paths']['stable']
    found = problems(args.base, lambda platform: stable.format(platform=platform))
    for line in found:
        print(f'redirect-check: REFUSED: {line}', file=sys.stderr)
    if not found:
        print(f'redirect-check: {args.base} redirects the archives and serves their .sha1 files')
    return 1 if found else 0


if __name__ == '__main__':
    raise SystemExit(main())
