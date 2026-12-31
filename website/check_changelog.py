# SPDX-License-Identifier: BSD-3-Clause
"""Check the built What's new page against the release list it was made from (ADR-0067)."""

import re
import sys
from html.parser import HTMLParser
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/release'))
import versions

TAG = re.compile(r'/releases/tag/v([^/"#?]+)$')
INTERFACES = re.compile(r'^- .*<!-- interfaces: ([a-z,-]+) -->|^- ', re.MULTILINE)


class _Page(HTMLParser):
    """The page's releases in order, each with the number of labels on every list item."""

    def __init__(self) -> None:
        super().__init__()
        self.releases: list[tuple[str, list[int]]] = []
        self.loose = 0
        self._heading = False
        self._items = 0

    def handle_starttag(self, tag: str, attrs: list[tuple[str, str | None]]) -> None:
        values = dict(attrs)
        if tag == 'h2':
            self._heading = True
        elif tag == 'a' and self._heading:
            if match := TAG.search(values.get('href') or ''):
                self.releases.append((match[1], []))
        elif not self.releases:
            return
        elif tag == 'li':
            self._items += 1
            self.releases[-1][1].append(0)
        elif 'ed-release-interface' in (values.get('class') or '').split():
            if self._items:
                self.releases[-1][1][-1] += 1
            else:
                self.loose += 1

    def handle_endtag(self, tag: str) -> None:
        if tag == 'h2':
            self._heading = False
        elif tag == 'li' and self._items:
            self._items -= 1


def problems(html: str, pages: list[list[dict]]) -> list[str]:
    """What is wrong with the built page: the releases listed, their order and their notes."""
    page = _Page()
    page.feed(html)
    shown = [version for version, _ in page.releases]
    published = {
        release['tag_name'].removeprefix('v'): release
        for group in pages
        for release in group
        if not release['draft'] and not release['prerelease']
    }
    found = [
        f'{version} is a preview or a draft, not a release'
        for version in shown
        if version not in published
    ]
    found += [f'{version} is missing' for version in published if version not in shown]
    found += [
        f'{later} is listed below {earlier}'
        for earlier, later in zip(shown, shown[1:], strict=False)
        if versions.is_version(earlier)
        and versions.is_version(later)
        and versions.version_key(later) >= versions.version_key(earlier)
    ]
    for version, items in page.releases:
        if version not in published:
            continue
        notes = [
            len(match[1].split(',')) if match[1] else 0
            for match in INTERFACES.finditer(published[version]['body'] or '')
        ]
        if len(items) != len(notes):
            found.append(f'{version} shows {len(items)} list items for {len(notes)} changes')
        elif items != notes:
            found.append(f'{version} has a change without its own labels')
    if page.loose:
        found.append(f'{page.loose} labels are outside a list item')
    return found
