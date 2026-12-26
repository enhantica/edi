# SPDX-License-Identifier: BSD-3-Clause
"""Check that the download host applies its redirect rules before a release attaches anything.

The download host serves each component repository's Updates.xml, .sha1 files and meta.7z itself
and redirects every archive to its release asset (ADR-0071, ADR-0111). If the host stopped
applying the rules, an update would fetch nothing, so a release checks the live host first: for
each platform, the first archive the live Updates.xml lists must answer with a redirect to exactly
the asset ``distribution.redirect_rules`` names, and its .sha1 must be served, not redirected.

A host that does not answer, or answers that it is down (502, 503, 504), is asked again for about
two minutes and then reported as unreachable, apart from a wrong answer, which refuses at once.

    python tools/release/redirect_check.py [--base URL]
"""

from __future__ import annotations

import argparse
import json
import sys
import time
import urllib.error
import urllib.request
import xml.etree.ElementTree as ET  # noqa: S405 - the host's own small index, no DTDs
from collections.abc import Callable

from distribution import ROOT, redirect_rules, redirected
from promote import PLATFORMS

# (status, Location header, body) for a URL, without following a redirect.
Fetch = Callable[[str], tuple[int, str, bytes]]
# How long to keep asking a host that does not answer, and the longest pause between two asks.
PATIENCE = 120
PAUSE = 20
DOWN = {502, 503, 504}


class UnreachableError(Exception):
    """The host gave no answer within PATIENCE seconds."""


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


def patient(
    get: Fetch,
    seconds: float = PATIENCE,
    wait: Callable[[float], None] = time.sleep,
    clock: Callable[[], float] = time.monotonic,
) -> Fetch:
    """``get``, asked again while the host does not answer or says it is down."""

    def ask(url: str) -> tuple[int, str, bytes]:
        end, pause = clock() + seconds, 5.0
        while True:
            try:
                answer = get(url)
            except OSError as error:  # URLError, a refused connection, a timeout
                reason = str(getattr(error, 'reason', error))
            else:
                if answer[0] not in DOWN:
                    return answer
                reason = f'answered {answer[0]}'
            if clock() + pause > end:
                raise UnreachableError(f'{url}: {reason}')
            wait(pause)
            pause = min(pause * 2, PAUSE)

    return ask


def problems(base: str, where_of: Callable[[str], str], get: Fetch = fetch) -> list[str]:
    """What is wrong with the host's redirects, one line per platform; empty when they work.

    A platform whose host does not answer gives a line starting ``unreachable:``.
    """
    found = []
    for platform in PLATFORMS.values():
        try:
            found += platform_problems(base, where_of, get, platform)
        except UnreachableError as error:
            found.append(f'unreachable: {platform}: {error}')
    return found


def platform_problems(
    base: str, where_of: Callable[[str], str], get: Fetch, platform: str
) -> list[str]:
    """What is wrong with one platform's redirects."""
    found: list[str] = []
    where = where_of(platform).strip('/')
    status, _, body = get(f'{base}{where}/Updates.xml')
    if status != 200:
        found.append(f'{platform}: {where}/Updates.xml answered {status}')
        return found
    try:
        updates = ET.fromstring(body)  # noqa: S314 - see import
    except ET.ParseError:
        found.append(f'{platform}: {where}/Updates.xml is not XML')
        return found
    listed = [
        f'{package.findtext("Name")}/{package.findtext("Version")}{name}'
        for package in updates.findall('PackageUpdate')
        for name in package.findtext('DownloadableArchives', '').split(',')
        if name
    ]
    if not listed:
        found.append(f'{platform}: {where}/Updates.xml lists no archive')
        return found
    path = f'{where}/{listed[0]}'
    want = redirected(redirect_rules(where, platform), path)
    status, location, _ = get(base + path)
    if status not in {301, 302, 303, 307, 308} or location != want:
        got = f'{status} {location or "(no Location)"}'
        found.append(f'{platform}: {path} answered {got}, not a redirect to {want}')
    status, location, _ = get(f'{base}{path}.sha1')
    if status != 200:
        found.append(f'{platform}: {path}.sha1 answered {status} {location}, not the file itself')
    return found


def main() -> int:
    distribution = json.loads((ROOT / 'data/distribution.json').read_text(encoding='utf-8'))
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('--base', default=distribution['primary_base'])
    args = parser.parse_args()
    stable = distribution['repository_paths']['stable']
    found = problems(args.base, lambda platform: stable.format(platform=platform), patient(fetch))
    for line in found:
        kind, _, rest = line.partition(': ')
        label = 'UNREACHABLE' if kind == 'unreachable' else 'REFUSED'
        shown = rest if label == 'UNREACHABLE' else line
        print(f'redirect-check: {label}: {shown}', file=sys.stderr)
    if not found:
        print(f'redirect-check: {args.base} redirects the archives and serves their .sha1 files')
    return 1 if found else 0


if __name__ == '__main__':
    raise SystemExit(main())
