# SPDX-License-Identifier: BSD-3-Clause
"""Check that the addresses a release is built with answer with what the programs read there.

The app, Python and the command line read the example collection and the lessons from the locations
in ``core/src/online_fetch.cpp``, and the app reads its update feed below the bases in
``data/distribution.json``. A released program keeps these addresses, so a release checks them
first. Each location's ``index.json`` must hold entries, and one of its files must arrive with the
size and digest the index records. Each address must answer itself, without a redirect.

A wrong answer (gone, moved, another document or file) stops the release, from a mirror too. No
answer (a failed connection, 429, 5xx) is asked again for a while; then a first address stops the
release, and a mirror, which the programs read only when the first is down, gives a warning.

With ``--strict`` a mirror without an answer fails the check too. The nightly runs it so: one red
night is a short outage, a week of them a mirror that is gone.

    python tools/release/address_check.py [--strict]
"""

from __future__ import annotations

import argparse
import hashlib
import http.client
import json
import re
import sys
from collections.abc import Callable, Sequence
from operator import itemgetter
from pathlib import Path

from redirect_check import ROOT, Fetch, UnreachableError, fetch, patient

SOURCE = 'core/src/online_fetch.cpp'
FEED = 'releases/stable-v2.json'
# How long to keep asking one address that does not answer; the workflow jobs end after 5 minutes.
PATIENCE = 45


def locations(root: Path = ROOT) -> list[list[str]]:
    """The built-in locations of the collection and of the lessons, each in the order read."""
    text = (root / SOURCE).read_text(encoding='utf-8')
    found = []
    for name in ('default_collection_sources', 'default_tutorials_source'):
        body = re.search(rf'& {name}\(\) \{{\n(.*?)\n\}}', text, re.DOTALL)
        urls = re.findall(r'"(https://[^"]+)"', body[1]) if body else []
        if not urls:
            raise SystemExit(f'address-check: no address in {name} of {SOURCE}')
        found.append(urls)
    return found


def feeds(root: Path = ROOT) -> list[str]:
    """The addresses the app reads its update feed from, as stable_feed_urls builds them."""
    policy = json.loads((root / 'data/distribution.json').read_text(encoding='utf-8'))
    return [base + FEED for base in (policy['primary_base'], *policy['mirror_bases'])]


def persistent(get: Fetch, **timing: Callable) -> Fetch:
    """``get``, asked again on no answer; ``patient`` alone waits on 502, 503 and 504 only."""

    def ask(url: str) -> tuple[int, str, bytes]:
        try:
            answer = get(url)
        except http.client.HTTPException as error:  # the body broke off
            raise OSError(repr(error)) from error
        if answer[0] == 429 or answer[0] >= 500:
            raise OSError(f'answered {answer[0]}')
        return answer

    return patient(ask, PATIENCE, **timing)


def read(url: str, schema: str, rows: str, get: Fetch) -> tuple[list[dict], str]:
    """The ``rows`` of the JSON document at ``url``, or what is wrong with it."""
    status, moved, body = get(url)
    if status != 200:
        return [], f'{url} answered {status}' + (f', moved to {moved}' if moved else '')
    try:
        document = json.loads(body)
    except ValueError:
        return [], f'{url} is not JSON'
    if not isinstance(document, dict) or document.get('schema') != schema:
        return [], f'{url} is not an {schema} document'
    return (document[rows], '') if document.get(rows) else ([], f'{url} has no {rows}')


def location_problem(base: str, get: Fetch) -> str:
    """What is wrong with one location, or nothing."""
    entries, problem = read(f'{base}/index.json', 'edi-data-index/1', 'entries', get)
    if problem:
        return problem
    files = [
        file for entry in entries for file in entry['files'] if {'bytes', 'sha256'} <= {*file}
    ]
    if not files:
        return f'{base}/index.json records no size and digest'
    file = min(files, key=itemgetter('bytes'))
    url = f'{base}/{file["path"]}'
    status, _, body = get(url)
    if status != 200:
        return f'{url} answered {status}'
    if len(body) != file['bytes'] or hashlib.sha256(body).hexdigest() != file['sha256']:
        return f'{url} is not the file its index records'
    return ''


def feed_problem(url: str, get: Fetch) -> str:
    """What is wrong with one update feed, or nothing."""
    return read(url, 'edi.releases/1', 'releases', get)[1]


def problems(
    addresses: list[str], check: Callable[[str, Fetch], str], get: Fetch
) -> tuple[list[str], list[str]]:
    """What stops a release and what only warns, for a first address and its mirrors."""
    stops, warnings = [], []
    for place, address in enumerate(addresses):
        try:
            problem = check(address, get)
        except UnreachableError as error:
            (warnings if place else stops).append(f'no answer from {error}')
        else:
            stops += [problem] if problem else []
    return stops, warnings


def main(get: Fetch | None = None, arguments: Sequence[str] = ()) -> int:
    parser = argparse.ArgumentParser(description=__doc__.partition('\n')[0])
    parser.add_argument('--strict', action='store_true', help='fail on a mirror without an answer')
    strict = parser.parse_args(arguments).strict
    get = get or persistent(fetch)
    checks = [*((group, location_problem) for group in locations()), (feeds(), feed_problem)]
    stops, warnings = [], []
    for addresses, check in checks:
        print('address-check: ' + ', '.join(addresses))
        stop, warning = problems(addresses, check, get)
        stops += stop
        if strict:
            stops += [f'mirror: {line}' for line in warning]
        else:
            warnings += warning
    for line in warnings:
        print(f'::warning::address-check: mirror: {line}')
    for line in stops:
        print(f'address-check: REFUSED: {line}', file=sys.stderr)
    if not stops:
        print(f'address-check: no wrong answer, {len(warnings)} mirrors without an answer')
    return 1 if stops else 0


if __name__ == '__main__':
    raise SystemExit(main(arguments=sys.argv[1:]))
