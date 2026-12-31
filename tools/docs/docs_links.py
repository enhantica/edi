#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Every easydiffraction.org link the app, its lessons, the assistant and the report open exists.

Two lists are checked against the website's sources in ``website/surfaces/docs``:

* the parameters page's anchor for each dictionary item, as ``Session::documentationUrl`` and the
  HTML report build it (``physics/parameters/#`` and the uid with ``.`` and ``_`` as ``-``);
* every other ``https://easydiffraction.org`` link written in the app's sources, its lessons and
  tours, the assistant's files and the report and online-fetch code, with the links made at run
  time: the QML's ``ApplicationInfo.docsUrl + "path"`` and the research catalogue's ``{page}``.

A link names a page (a Markdown file, a lesson page the website renders from the lesson records,
or a plain file such as ``llms.txt``) and, after ``#``, an anchor: a ``{#id}``, a raw ``id="…"``
or a heading's slug. ``tools/docs/docs_links_live.py`` opens the same list on the published site.

The address the lessons are downloaded from, in the online-fetch code, stands for the
``index.json`` read there, which the website's build writes from the lesson records.

``--crysta PATH`` takes the items from a crysta checkout's dictionary at the commit edi pins,
which is the list the app links, instead of the website's import of it.

Run: ``python tools/docs/docs_links.py`` (in ``pixi run lint``). Exit 0 when every link resolves,
1 with one line per miss. ``--list`` prints the links instead.
"""

from __future__ import annotations

import argparse
import csv
import html
import json
import re
import subprocess
import sys
import unicodedata
from dataclasses import dataclass
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SITE = 'https://easydiffraction.org'
URL = re.compile(r'https://easydiffraction\.org(?![\w.-])(/[^\s"\'`<>()\[\]\\,]*)?')
# Where the app, its lessons and tours, the assistant and the report keep the links they open.
SOURCES = (
    'app/src',
    'app/qml',
    'app/tutorials',
    'data/assistant',
    'core/src/report_html.cpp',
    'core/src/online_fetch.cpp',
)
SUFFIXES = {'.cpp', '.hpp', '.h', '.qml', '.js', '.mjs', '.json', '.md', '.txt', '.yml', '.yaml'}
DOCS_URL = re.compile(r'QString docsUrl\(\) const \{ return QStringLiteral\("([^"]+)"\); \}')
DOCS_JOIN = re.compile(r'ApplicationInfo\.docsUrl\s*\+\s*"([^"]*)"')
PARAMETERS = 'physics/parameters/'
# The folder ``edi::online`` downloads the lessons from: no page, only the index read there.
LESSONS_SOURCE = f'{SITE}/tutorials/lessons'
LESSONS_INDEX = 'tutorials/lessons/index.json'
FETCH_CODE = 'core/src/online_fetch.cpp'
LESSON = re.compile(r'^(application|python|cli)/tutorials/lessons/([^/]+)/$')
FOLDERS = {'application': 'app', 'python': 'python', 'cli': 'cli'}


@dataclass(frozen=True)
class Link:
    """A link and the file and line that hold it."""

    url: str
    where: str


def anchor(uid: str) -> str:
    """The anchor the app and the report give a dictionary item."""
    return uid.replace('_', '-').replace('.', '-')


def slug(text: str) -> str:
    """Python-Markdown's default heading id (the toc extension's ``slugify``)."""
    text = re.sub(r'<[^>]+>', '', text)
    text = re.sub(r'\[([^\]]*)\]\([^)]*\)', r'\1', text)
    text = html.unescape(text.replace('`', '').replace('*', ''))
    text = unicodedata.normalize('NFKD', text).encode('ascii', 'ignore').decode('ascii')
    text = re.sub(r'[^\w\s-]', '', text).strip().lower()
    return re.sub(r'[-\s]+', '-', text)


def anchors(text: str) -> set[str]:
    """The ids a Markdown page's rendering carries: ``{#id}``, raw ``id="…"`` and heading slugs."""
    found = set(re.findall(r'\{[^}]*#([A-Za-z0-9_:.-]+)[^}]*\}', text))
    found |= set(re.findall(r'\bid="([^"]+)"', text))
    fenced = False
    for line in text.splitlines():
        if line.lstrip().startswith(('```', '~~~')):
            fenced = not fenced
            continue
        heading = re.match(r'#{1,6}\s+(.*?)\s*#*\s*$', line)
        # A heading with its own {#id} has that id instead of a slug.
        if heading and not fenced and not re.search(r'\{[^}]*#', heading[1]):
            found.add(slug(re.sub(r'\{[^}]*\}', '', heading[1])))
    return found


class Site:
    """The website's pages as its sources and the lesson records give them."""

    def __init__(self, docs: Path, lessons: dict[str, dict]) -> None:
        self.docs = docs
        self.lessons = lessons

    def page(self, path: str) -> tuple[Path | None, set[str] | None]:
        """The source of a site path and its anchors; ``(None, None)`` when there is no page."""
        lesson = LESSON.match(path)
        if lesson:
            record = self.lessons.get(lesson[2])
            if not record or FOLDERS[lesson[1]] not in record.get('interfaces', []):
                return None, None
            return Path(f'lesson record {lesson[2]}'), {step['id'] for step in record['steps']}
        if path == LESSONS_INDEX:
            return (Path('lesson records'), set()) if self.lessons else (None, None)
        if path and not path.endswith('/'):
            file = self.docs / path
            return (file, set()) if file.is_file() else (None, None)
        stem = path.rstrip('/')
        for candidate in (
            [self.docs / 'index.md']
            if not stem
            else [self.docs / f'{stem}.md', self.docs / stem / 'index.md']
        ):
            if candidate.is_file():
                return candidate, anchors(candidate.read_text(encoding='utf-8'))
        return None, None


def lesson_records(root: Path) -> dict[str, dict]:
    sys.path.insert(0, str(root / 'tools/docs'))
    import lesson_pages  # noqa: PLC0415 - tools/docs is put on the path just above

    return lesson_pages.load(root / 'docs/user/lessons')[1]


def source_files(root: Path) -> list[Path]:
    files = []
    for entry in SOURCES:
        path = root / entry
        if path.is_file():
            files.append(path)
        else:
            files.extend(
                p for p in sorted(path.rglob('*')) if p.is_file() and p.suffix in SUFFIXES
            )
    return files


def written_links(root: Path) -> list[Link]:
    """The links as the sources write them, and those the QML and the research catalogue build."""
    links = []
    info = (root / 'app/src/app_info.hpp').read_text(encoding='utf-8')
    docs_url = DOCS_URL.search(info)
    catalogue = json.loads(
        (root / 'data/assistant/research/catalog.json').read_text(encoding='utf-8')
    )
    for file in source_files(root):
        text = file.read_text(encoding='utf-8', errors='replace')
        relative = file.relative_to(root).as_posix()
        for number, line in enumerate(text.splitlines(), start=1):
            where = f'{relative}:{number}'
            # A template such as the catalogue's {page} is read below, page by page.
            for match in URL.finditer(line):
                if '{' in match[0]:
                    continue
                url = match[0].rstrip('.:;')
                if url == LESSONS_SOURCE and relative == FETCH_CODE:
                    url = f'{SITE}/{LESSONS_INDEX}'
                links.append(Link(url, where))
            for match in DOCS_JOIN.finditer(line):
                if not docs_url:
                    links.append(Link(f'ApplicationInfo.docsUrl + "{match[1]}"', where))
                else:
                    links.append(Link(docs_url[1] + match[1], where))
    for root_entry in catalogue['bundled']:
        template = root_entry['url']
        if not template.startswith(SITE) or '{page}' not in template:
            continue
        where = f'data/assistant/research/catalog.json ({root_entry["group"]})'
        folder = root / root_entry['root']
        # As core/src/research.cpp names a bundled page: its file without .md, an index as its
        # folder.
        for page in sorted(folder.rglob('*.md')):
            name = page.relative_to(folder).with_suffix('').as_posix()
            path = '' if name == 'index' else name.removesuffix('/index')
            field = '{page}'  # noqa: RUF027 - the catalogue's placeholder
            url = template.replace(field, path) if path else template.replace(field + '/', '')
            links.append(Link(url, where))
    return links


def item_uids(root: Path, crysta: Path | None = None) -> list[str]:
    """The dictionary items, from the website's import of the native dictionary.

    With ``crysta``, a crysta checkout, they are the dictionary at the commit edi pins, which is
    what ``edi::has_item`` reads.
    """
    if crysta is None:
        path = root / 'website/surfaces/docs/assets/reference/dictionary.json'
        return [item['uid'] for item in json.loads(path.read_text(encoding='utf-8'))['items']]
    pixi = (root / 'pixi.toml').read_text(encoding='utf-8')
    pin = re.search(r'^CRYSTA_COMMIT = "([0-9a-f]+)"', pixi, re.MULTILINE)
    if not pin:
        raise SystemExit('docs links: no CRYSTA_COMMIT in pixi.toml')
    uids = set()
    for table in ('items.tsv', 'parameters.tsv'):
        text = subprocess.run(
            ['git', '-C', str(crysta), 'show', f'{pin[1]}:data/dictionary/{table}'],
            check=True,
            capture_output=True,
            text=True,
        ).stdout
        rows = [line for line in text.splitlines() if not line.startswith('#')]
        uids |= {row['uid'] for row in csv.DictReader(rows, delimiter='\t')}
    return sorted(uids)


def check(root: Path, crysta: Path | None = None) -> tuple[list[str], int, int]:
    """The misses, the items checked and the links checked."""
    site = Site(root / 'website/surfaces/docs', lesson_records(root))
    misses = []
    source, ids = site.page(PARAMETERS)
    uids = item_uids(root, crysta)
    if source is None:
        misses.append(f'{PARAMETERS}: no page for the dictionary items')
    else:
        misses += [
            f'dictionary item {uid}: no #{anchor(uid)} on {PARAMETERS}'
            for uid in uids
            if anchor(uid) not in ids
        ]
    links = written_links(root)
    for link in links:
        if not link.url.startswith(SITE):
            misses.append(f'{link.where}: {link.url} is not read: the app no longer gives docsUrl')
            continue
        path, _, fragment = link.url.removeprefix(SITE).lstrip('/').partition('#')
        page, page_ids = site.page(path)
        if page is None:
            misses.append(f'{link.where}: {link.url}: no page {path or "index"}')
        elif link.url.endswith('#') and path != PARAMETERS:
            misses.append(
                f'{link.where}: {link.url}: an anchor built at run time off the parameters page'
            )
        elif fragment and fragment not in page_ids:
            misses.append(f'{link.where}: {link.url}: no #{fragment} on {path or "index"}')
    return misses, len(uids), len(links)


def urls(root: Path, crysta: Path | None = None) -> list[str]:
    """Every distinct link, item anchors included: the list the live check opens."""
    found = {f'{SITE}/{PARAMETERS}#{anchor(uid)}' for uid in item_uids(root, crysta)}
    found |= {link.url for link in written_links(root) if not link.url.endswith('#')}
    return sorted(found)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--root', type=Path, default=ROOT)
    parser.add_argument('--list', action='store_true', help='print the links and stop')
    parser.add_argument(
        '--crysta', type=Path, help='a crysta checkout: check its pinned dictionary'
    )
    args = parser.parse_args()
    if args.list:
        print('\n'.join(urls(args.root, args.crysta)))
        return 0
    misses, items, links = check(args.root, args.crysta)
    for miss in misses:
        print(f'docs links: {miss}')
    print(f'docs links: {items} dictionary items, {links} links, {len(misses)} misses')
    return 1 if misses else 0


if __name__ == '__main__':
    sys.exit(main())
