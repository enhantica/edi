#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Open every link of ``docs_links.py`` on the published site.

Each page must answer 200 and hold each of its links' anchors as an ``id``.

Run once the release's site is published: ``python tools/docs/docs_links_live.py`` (``--base
URL`` for a site published elsewhere, ``--crysta PATH`` as in ``docs_links.py``). Each page is
fetched once. Exit 0 when every link resolves, 1 with one line per miss.
"""

from __future__ import annotations

import argparse
import sys
import urllib.error
import urllib.request
from collections import defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import docs_links


def fetch(url: str) -> tuple[int, str]:
    # Only https addresses reach here (main checks --base).
    request = urllib.request.Request(url, headers={'User-Agent': 'edi-docs-links'})  # noqa: S310
    try:
        with urllib.request.urlopen(request, timeout=30) as response:  # noqa: S310
            return response.status, response.read().decode('utf-8', errors='replace')
    except urllib.error.HTTPError as error:
        return error.code, ''
    except (urllib.error.URLError, TimeoutError) as error:
        return 0, str(error)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--root', type=Path, default=docs_links.ROOT)
    parser.add_argument('--crysta', type=Path)
    parser.add_argument(
        '--base',
        default=docs_links.SITE,
        help='the published site, as https://… (default: %(default)s)',
    )
    args = parser.parse_args()
    if not args.base.startswith('https://'):
        parser.error('--base must be an https:// address')
    base = args.base.rstrip('/')
    pages: dict[str, set[str]] = defaultdict(set)
    for url in docs_links.urls(args.root, args.crysta):
        page, _, fragment = (base + url.removeprefix(docs_links.SITE)).partition('#')
        pages[page].add(fragment)
    misses = []
    for page, fragments in sorted(pages.items()):
        status, text = fetch(page)
        if status != 200:
            misses.append(f'{page}: HTTP {status or text}')
            continue
        misses += [
            f'{page}#{fragment}: no such anchor'
            for fragment in sorted(fragments - {''})
            if f'id="{fragment}"' not in text
        ]
    for miss in misses:
        print(f'docs links live: {miss}')
    links = sum(len(fragments) for fragments in pages.values())
    print(f'docs links live: {len(pages)} pages, {links} links, {len(misses)} misses')
    return 1 if misses else 0


if __name__ == '__main__':
    sys.exit(main())
