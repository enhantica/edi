#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Build the public website (surfaces/) into _build/ and check its generated pages and links."""

from __future__ import annotations

import argparse
import contextlib
import errno
import functools
import hashlib
import html
import http.server
import importlib.metadata
import json
import os
import posixpath
import re
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.request
from html import escape
from html.parser import HTMLParser
from pathlib import Path
from urllib.parse import unquote, urlsplit

import yaml
from check_changelog import problems as changelog_problems
from checks.gui_capture import validate_bundle
from checks.gui_topics import validate_topics
from contributors import load as load_contributors
from contributors import with_contributors
from icon_fonts import STYLES, write_icon_templates
from icon_fonts import glyphs as edi_icon_glyphs
from prepare_notebooks import PACKAGE_VERSION
from render_downloads import render as render_downloads
from render_experiments import render as render_experiments
from render_interfaces import render as render_interfaces
from render_learning import render as render_learning
from render_lessons import check_lesson_steps, render_lessons, write_lesson_lists
from render_package_index import listed_wheels, write_package_index
from render_parameter_reference import anchor
from render_parameter_reference import render as render_parameter_reference
from render_release_notes import latest_release
from render_release_notes import render as render_release_notes
from render_tutorials import publish_tutorials
from render_verification import render_verification
from render_workflow import render as render_workflow

ROOT = Path(__file__).resolve().parent
CONCEPTS = {
    'surfaces': (
        'Choose your interface',
        'Application, Python and Command line have their own top-level sections.',
    ),
}


def _write_reference(built: Path, base_url: str) -> None:
    """Publish the same authored text for retrieval, with canonical working links."""
    docs = ROOT / 'surfaces' / 'docs'
    index = [
        '# EasyDiffraction',
        '',
        '> Scientific explanations and interface instructions for the new EasyDiffraction.',
        '',
        'Identify experiment type, radiation, model and units before selecting an equation.',
        'Cite its exact section. Stored-only fields are not active calculation terms.',
        'The model catalogue records the inspected source snapshot. Interface availability',
        ('comes from Features; planned or proposed work is not available functionality.'),
        'This export supplies reference content; it does not implement a chat integration.',
        '',
        f'- [Model and parameter catalogue]({base_url}physics/catalogue.json)',
        '',
        '## Documentation in Markdown',
        '',
    ]
    for source in sorted(docs.rglob('*.md')):
        relative = source.relative_to(docs)
        text = source.read_text(encoding='utf-8')
        # Entry pages share the title "Start here", so the index uses their specific one.
        specific = re.search(
            r'\A---\n.*?^html_title: "(.+?)"$.*?\n---\n', text, flags=re.DOTALL | re.MULTILINE
        )
        text = re.sub(r'\A---\n.*?\n---\n', '', text, count=1, flags=re.DOTALL).lstrip()
        route = relative.parent if relative.name == 'index.md' else relative.with_suffix('')
        canonical = base_url + (route.as_posix().strip('.') + '/').lstrip('/')

        def link(match: re.Match[str], canonical: str = canonical, source: Path = source) -> str:
            value = match.group(1)
            parsed = urlsplit(value)
            if parsed.scheme or parsed.netloc or value.startswith('/'):
                return match.group(0)
            if not parsed.path:
                return '](' + canonical + value + ')'
            target = (source.parent / unquote(parsed.path)).resolve()
            if not target.is_relative_to(docs):
                raise SystemExit(f'Reference link escapes docs: {source}: {value}')
            target_relative = target.relative_to(docs)
            if target.suffix == '.md':
                target_route = (
                    target_relative.parent
                    if target.name == 'index.md'
                    else target_relative.with_suffix('')
                )
                url = base_url + (target_route.as_posix().strip('.') + '/').lstrip('/')
            else:
                url = base_url + target_relative.as_posix()
            if parsed.fragment:
                url += '#' + parsed.fragment
            return '](' + url + ')'

        # Leave code examples unchanged: paths in code are instructions, not document links.
        blocks = re.split(r'(^```[^\n]*\n.*?^```[^\n]*$)', text, flags=re.MULTILINE | re.DOTALL)
        text = ''.join(
            block if number % 2 else re.sub(r'\]\(([^\s)]+)\)', link, block)
            for number, block in enumerate(blocks)
        )
        destination = built / 'reference' / relative
        destination.parent.mkdir(parents=True, exist_ok=True)
        destination.write_text(f'Canonical page: {canonical}\n\n{text}', encoding='utf-8')
        title = re.search(r'^# (.+)$', text, flags=re.MULTILINE)
        label = specific[1] if specific else title[1] if title else relative
        index.append(f'- [{label}]({base_url}reference/{relative.as_posix()})')
    (built / 'llms.txt').write_text('\n'.join(index) + '\n', encoding='utf-8')


def _check_catalogue(built: Path) -> None:
    """A model/parameter lookup must resolve to an actual explanatory heading."""
    physics = built / 'physics'
    catalogue = json.loads((physics / 'catalogue.json').read_text(encoding='utf-8'))
    seen = set()

    class Headings(HTMLParser):
        def __init__(self) -> None:
            super().__init__()
            self.ids: set[str] = set()

        def handle_starttag(self, tag: str, attrs: list[tuple[str, str | None]]) -> None:
            if tag in {'h1', 'h2', 'h3', 'h4'}:
                self.ids.update(value for key, value in attrs if key == 'id' and value)

    for group in ('models', 'parameters'):
        for entry in catalogue[group]:
            identity = (group, entry['category'], entry['id'])
            if identity in seen:
                raise SystemExit(f'Duplicate catalogue entry: {identity}')
            seen.add(identity)
            for field in ('explanation_url', 'parameter_url'):
                if field not in entry:
                    continue
                url = urlsplit(entry[field])
                target = (physics / url.path / 'index.html').resolve()
                if url.scheme or url.netloc or not target.is_relative_to(physics):
                    raise SystemExit(f'Invalid catalogue URL: {entry[field]}')
                parser = Headings()
                parser.feed(target.read_text(encoding='utf-8'))
                if not url.fragment or url.fragment not in parser.ids:
                    raise SystemExit(f'Catalogue heading missing: {entry[field]}')
    print('Scientific catalogue explanation/parameter headings: PASS', flush=True)


def _check_parameter_reference(built: Path) -> None:
    reference = ROOT / 'surfaces/docs/assets/reference'
    if not (reference / 'dictionary.json').exists():
        return
    dictionary = json.loads((reference / 'dictionary.json').read_text())
    links = json.loads((reference / 'parameter-links.json').read_text())
    expected = {row['uid'] for row in dictionary['items']} | {
        row['id'] for row in dictionary['categories']
    }
    if set(links) != expected:
        raise SystemExit('Parameter links must cover the native dictionary exactly')
    target = (built / 'physics/parameters/index.html').read_text()
    for uid, url in links.items():
        if url != 'physics/parameters/#' + anchor(uid) or f'id="{anchor(uid)}"' not in target:
            raise SystemExit(f'Missing native documentation target: {uid}')
    print('Complete native category/item documentation links: PASS', flush=True)


CASE_SURFACES = {'app': 'application', 'python': 'python', 'cli': 'cli'}


def _case_bookmarks(
    old: str, interface: str, routes: dict, records: dict, *, skip_notebooks: bool
) -> dict[str, str]:
    targets = {}
    for bookmark, route in routes.items():
        if 'reference' in route:
            targets[bookmark] = route['reference']
            continue
        if 'guide' in route:
            if interface == 'app':
                targets[bookmark] = route['guide']
            continue
        destination = records[str(route['lesson'])]
        step = next(
            (entry for entry in destination['steps'] if entry['id'] == route['step']), None
        )
        if step is None or step['action'] != route['action']:
            raise SystemExit(f'Tutorial bookmark {old}#{bookmark} lost its lesson action')
        supported = step.get('interfaces', destination['interfaces'])
        if skip_notebooks:
            supported = [name for name in supported if name != 'python']
        shown = interface if interface in supported else supported[0]
        surface = CASE_SURFACES[shown]
        targets[bookmark] = f'{surface}/tutorials/lessons/{destination["id"]}/#{step["id"]}'
    return targets


def _check_teaching_targets(old: str, targets: dict[str, str], expected_targets: dict) -> None:
    for bookmark, expected in expected_targets.items():
        target = targets.get(bookmark, '')
        subject = target.partition('/tutorials/lessons/')[2] or target
        if subject != expected:
            raise SystemExit(
                f'Tutorial bookmark {old}#{bookmark} needs {expected}, found {target}'
            )


def _case_redirects(
    fragments: dict[str, dict[str, str]] | None = None, *, skip_notebooks: bool = False
) -> dict[str, str]:
    """Route retired case pages to the covering lesson and preserve their known headings."""
    sys.path.insert(0, str(ROOT.parent / 'tools/docs'))
    import lesson_pages  # noqa: PLC0415 - tools/docs is put on the path above

    _, records = lesson_pages.load()
    cases = yaml.safe_load(
        (ROOT.parent / 'docs/user/lessons/case-successors.yml').read_text(encoding='utf-8')
    )['successors']
    inventory = yaml.safe_load((ROOT / 'checks/case-bookmarks.yml').read_text(encoding='utf-8'))
    census = inventory['pages']
    redirects = {}
    for case, successor in cases.items():
        lesson = records[str(successor['lesson'])]
        routes = successor.get('fragments', {})
        surveyed = set()
        for interface, folder in CASE_SURFACES.items():
            shown = folder if interface in lesson['interfaces'] else 'application'
            old = f'{folder}/tutorials/cases/{case}/'
            base = f'{shown}/tutorials/lessons/{lesson["id"]}/'
            redirects[old] = base
            headings = census.get(old, [])
            surveyed.update(headings[1:])
            targets = _case_bookmarks(
                old, interface, routes, records, skip_notebooks=skip_notebooks
            )
            _check_teaching_targets(old, targets, inventory['teaching_targets'].get(case, {}))
            if fragments is not None:
                fragments[old] = dict.fromkeys(headings, base) | targets
        if case in inventory['deep_links']:
            overview = set(successor.get('overview', []))
            if set(inventory['deep_links'][case]) - routes.keys():
                raise SystemExit(f'Missing direct tutorial bookmark destinations: {case}')
            if surveyed != routes.keys() | overview or routes.keys() & overview:
                raise SystemExit(f'Incomplete split tutorial bookmark dispositions: {case}')
    if missing := census.keys() - redirects.keys():
        raise SystemExit(f'Missing case redirects for: {", ".join(sorted(missing))}')
    return redirects


def _bookmark_redirect(
    root: Path, old: str, relative: str, bookmarks: dict[str, str]
) -> tuple[str, str]:
    """The redirect header and accessible links for any old heading fragments."""
    fragment_links = []
    fragment_routes = {}
    for bookmark, location in bookmarks.items():
        route, separator, step = location.partition('#')
        if not (
            re.fullmatch(r'[a-z0-9_-]+', bookmark)
            and re.fullmatch(r'(?:[a-z0-9_-][a-z0-9_.-]*/)+', route)
            and (not separator or re.fullmatch(r'[a-z0-9_-]+', step))
        ):
            raise SystemExit(f'Invalid tutorial bookmark: {old}#{bookmark} -> {location}')
        path = root / route / 'index.html'
        if not path.is_file() or (step and f'id="{step}"' not in path.read_text()):
            raise SystemExit(
                f'Tutorial bookmark {old}#{bookmark} points to a missing heading: {location}'
            )
        href = posixpath.relpath(route, old) + '/' + separator + step
        fragment_routes['#' + bookmark] = href
        fragment_links.append(
            f'<li id="{bookmark}"><a href="{escape(href, quote=True)}">'
            f'{escape(bookmark.replace("-", " "))}</a></li>'
        )
    if fragment_routes:
        redirect = (
            f'<script>location.replace(({json.dumps(fragment_routes)})[location.hash] '
            f'|| {json.dumps(relative)});</script>'
        )
    else:
        redirect = f'<meta http-equiv="refresh" content="0; url={escape(relative, quote=True)}">'
    links = '<ul>' + ''.join(fragment_links) + '</ul>' if fragment_links else ''
    return redirect, links


def _write_redirects(root: Path, base_url: str, *, skip_notebooks: bool = False) -> None:
    """Keep links to relocated shared guides and tutorial headings valid."""
    redirects = json.loads((ROOT / 'redirects.json').read_text(encoding='utf-8'))
    fragments: dict[str, dict[str, str]] = {}
    cases = _case_redirects(fragments, skip_notebooks=skip_notebooks)
    if set(cases) & set(redirects):
        raise SystemExit('redirects.json repeats a case tutorial redirect')
    # Earlier aliases inherit the same bookmark destinations as the retired case page.
    for old, case in redirects.items():
        if case in cases:
            fragments[old] = fragments[case]
    redirects = {old: cases.get(new, new) for old, new in redirects.items()}
    redirects.update(cases)
    for old, new in redirects.items():
        for route in (old, new):
            if not isinstance(route, str) or not re.fullmatch(r'(?:[a-z0-9_.-]+/)+', route):
                raise SystemExit(f'Invalid redirect route: {route!r}')
        target = root / new / 'index.html'
        destination = root / old / 'index.html'
        if not target.is_file() or (
            destination.exists()
            and '<title>Page moved - EasyDiffraction</title>' not in destination.read_text()
        ):
            raise SystemExit(f'Redirect must point to a page and not replace one: {old} -> {new}')
        relative = posixpath.relpath(new, old) + '/'
        canonical = escape(base_url.rstrip('/') + '/' + new, quote=True)
        redirect, links = _bookmark_redirect(root, old, relative, fragments.get(old, {}))
        destination.parent.mkdir(parents=True, exist_ok=True)
        destination.write_text(
            '<!doctype html><html lang="en"><head><meta charset="utf-8">'
            f'{redirect}<link rel="canonical" href="{canonical}">'
            '<title>Page moved - EasyDiffraction</title></head><body>'
            f'<a href="{escape(relative, quote=True)}">Continue to the User guide</a>'
            f'{links}</body></html>\n',
            encoding='utf-8',
        )


# The hosts the docs are published on, whose /dev/ path is the contributor documentation.
DOCS_HOSTS = {'easydiffraction.org', 'www.easydiffraction.org', 'enhantica.github.io'}


def _own_page(root: Path, base_url: str | None, value: str) -> bool:
    """Whether an absolute address is a page or file of this build, outside its dev/ folder."""
    if not base_url or not value.startswith(base_url):
        return False
    target = (root / unquote(urlsplit(value[len(base_url) :]).path)).resolve()
    if target.is_dir():
        target /= 'index.html'
    return (
        target.is_file() and target.is_relative_to(root) and target.parts[len(root.parts)] != 'dev'
    )


def _check_links(root: Path, base_url: str | None) -> None:
    prefix = urlsplit(base_url).path.rstrip('/') if base_url else ''
    errors = []
    dev_links = []

    class Links(HTMLParser):
        def handle_starttag(self, tag: str, attrs: list[tuple[str, str | None]]) -> None:
            if tag not in {'a', 'img', 'image', 'script', 'link'}:
                return
            for key, value in attrs:
                if key not in {'href', 'src'} or not value:
                    continue
                parsed = urlsplit(value)
                # The public site does not link to the contributor docs (owner, 2026-11-10): no
                # page outside dev/ points into /dev/, on this site's hosts or by a relative path.
                # A site published under /dev/ still names its own pages there.
                public = self.file.relative_to(root).parts[:1] != ('dev',)
                local = (self.file.parent / unquote(parsed.path)).resolve()
                into_dev = (parsed.netloc in DOCS_HOSTS and '/dev/' in parsed.path + '/') or (
                    not parsed.scheme
                    and not parsed.netloc
                    and parsed.path
                    and local.is_relative_to(root / 'dev')
                )
                if public and into_dev and not _own_page(root, base_url, value):
                    dev_links.append(f'{self.file.relative_to(root)}: {value}')
                if parsed.scheme or parsed.netloc or not parsed.path:
                    continue
                path = unquote(parsed.path)
                if path.startswith('/'):
                    if prefix and path.startswith(prefix + '/'):
                        path = path[len(prefix) :]
                    target = root / path.lstrip('/')
                else:
                    target = self.file.parent / path
                target = target.resolve()
                if target.is_dir():
                    target /= 'index.html'
                if not target.is_relative_to(root) or not target.is_file():
                    errors.append(f'{self.file.relative_to(root)}: {value}')

    for file in root.rglob('*.html'):
        parser = Links()
        parser.file = file
        parser.feed(file.read_text(encoding='utf-8'))
    if errors:
        raise SystemExit('Broken generated links/assets:\n' + '\n'.join(errors[:10]))
    if dev_links:
        raise SystemExit(
            'Public pages linking into the contributor docs (/dev/):\n' + '\n'.join(dev_links[:10])
        )
    print('Generated internal links and assets: PASS', flush=True)
    print('No public page links into /dev/: PASS', flush=True)


def _render_sources() -> None:
    """Regenerate the pages and assets that are built from source data."""
    render_interfaces()
    render_experiments()
    render_workflow()
    render_parameter_reference()
    render_learning()


def _normalized_base_url(parser: argparse.ArgumentParser, base_url: str) -> str:
    parsed = urlsplit(base_url)
    if (
        parsed.scheme not in {'http', 'https'}
        or not parsed.netloc
        or parsed.query
        or parsed.fragment
    ):
        parser.error('--base-url must be an HTTP(S) URL without a query or fragment')
    return base_url.rstrip('/') + '/'


def _check_navigation(config_data: dict) -> None:
    stages = list(config_data['extra']['workflow_icons'])
    for interface, folder in (
        ('Application', 'application'),
        ('Python', 'python'),
        ('Command line', 'cli'),
    ):
        section = next(entry[interface] for entry in config_data['nav'] if interface in entry)
        groups = {next(iter(entry)): next(iter(entry.values())) for entry in section}
        names = list(groups)
        if names != ['Start here', 'Analysis workflow', 'Tutorials']:
            raise SystemExit(
                f'{interface}: groups must be Start here, Analysis workflow and Tutorials'
            )
        for name, page in (
            ('Start here', f'{folder}/index.md'),
            ('Analysis workflow', f'{folder}/analysis-workflow/index.md'),
            ('Tutorials', f'{folder}/tutorials/index.md'),
        ):
            if groups[name][0] != page:
                raise SystemExit(f'{interface}: {name} must open {page}')
        found = [next(iter(entry)) for entry in groups['Analysis workflow'][1:]]
        if found != stages:
            raise SystemExit(f'{interface}: Analysis workflow must contain {stages}')
    physics = next(entry['Physics'] for entry in config_data['nav'] if 'Physics' in entry)
    groups = [next(iter(entry)) for entry in physics]
    if groups != ['Start here', 'Physical models', 'Verification']:
        raise SystemExit('Physics: groups must be Start here, Physical models and Verification')
    print('Shared interface workflow navigation: PASS', flush=True)


def _front_matter(page: str) -> dict:
    """The YAML header of a docs page, or an empty one."""
    path = ROOT / 'surfaces/docs' / page
    if not path.is_file():
        return {}
    text = path.read_text(encoding='utf-8')
    if not text.startswith('---\n'):
        return {}
    return yaml.safe_load(text[4 : text.index('\n---', 4)]) or {}


def _check_nav_icons(config_data: dict) -> None:
    """A navigation group's entries all have an icon, or none has (the owner, 2026-11-09).

    An entry's icon is the one partials/nav-item.html draws: by its title from the interface,
    workflow or section icons, or from its page's `icon` or `category_glyph`. A group's own
    index page opens the group and is not one of its entries. The site's top entries have the
    icons of its tabs, in the portrait menu too.
    """
    partials = ROOT / 'surfaces/overrides/partials'
    tabs, menu = (
        set(re.findall(r'config\.extra\.(\w+_icons)', (partials / name).read_text('utf-8')))
        for name in ('tabs-item.html', 'nav-item.html')
    )
    if tabs - menu:
        raise SystemExit(f'nav-item.html: draw the icons tabs-item.html draws: {tabs - menu}')
    extra = config_data['extra']
    top_icons = {*extra['interface_icons'], *extra['tab_icons']}
    titles = [next(iter(entry)) for entry in config_data['nav']]
    without_icon = [title for title in titles if title not in top_icons]
    if without_icon:
        raise SystemExit(f'Navigation: top entries without an icon: {without_icon}')
    by_title = {*extra['interface_icons'], *extra['workflow_icons']}

    def has_icon(entry: object) -> bool:
        if isinstance(entry, str):
            meta = _front_matter(entry)
            return bool(meta.get('icon') or meta.get('category_glyph'))
        ((title, value),) = entry.items()
        if title in by_title:
            return True
        if isinstance(value, list):
            # A bold single-page group (Tutorials, AI assistant) shows its index page's icon.
            if len(value) == 1 and isinstance(value[0], str) and value[0].endswith('index.md'):
                return title in extra['section_icons'] or has_icon(value[0])
            return title in extra['section_icons']
        meta = _front_matter(value)
        return bool(meta.get('icon') or meta.get('category_glyph'))

    def walk(name: str, entries: list) -> None:
        listed = [
            entry
            for position, entry in enumerate(entries)
            if not (position == 0 and isinstance(entry, str) and entry.endswith('index.md'))
        ]
        icons = [has_icon(entry) for entry in listed]
        if any(icons) and not all(icons):
            without = [
                entry if isinstance(entry, str) else next(iter(entry))
                for entry, icon in zip(listed, icons, strict=True)
                if not icon
            ]
            raise SystemExit(
                f'Navigation group {name}: some entries have icons, these not: {without}'
            )
        for entry in listed:
            if isinstance(entry, dict):
                ((title, value),) = entry.items()
                if isinstance(value, list):
                    walk(f'{name} > {title}', value)

    for top in config_data['nav']:
        if isinstance(top, dict):
            ((title, value),) = top.items()
            if isinstance(value, list):
                walk(title, value)
    print('Navigation groups have icons on all entries or none: PASS', flush=True)


def _check_application_groups(config_data: dict) -> None:  # noqa: PLR0914 - one walk per menu level
    """The Application menu repeats the app: one page per sidebar group, in the app's order."""
    groups = json.loads((ROOT / 'application-groups.json').read_text(encoding='utf-8'))
    section = next(entry['Application'] for entry in config_data['nav'] if 'Application' in entry)
    workflow = next(
        entry['Analysis workflow'] for entry in section if 'Analysis workflow' in entry
    )
    for stage in workflow[1:]:
        ((title, pages),) = stage.items()
        expected = groups['stages'][title.lower()]
        found = [next(iter(page.items())) for page in pages[1:]]
        if found != [(entry['title'], entry['page']) for entry in expected]:
            raise SystemExit(f'{title}: the menu must follow application-groups.json')
    entries = [entry for stage in groups['stages'].values() for entry in stage]
    known = {name for entry in entries for name in entry.get('components', [])}
    known.update(groups['undocumented']['components'])
    categories = {entry.get('category') for entry in entries}
    categories.update(groups['undocumented']['categories'])
    app = ROOT.parent / 'app'
    for page in ('Project', 'Structure', 'Experiment', 'Analysis', 'Report'):
        source = (app / f'qml/Pages/{page}/{page}Page.qml').read_text(encoding='utf-8')
        found = set(re.findall(r'^\s+(\w+Group) \{', source, flags=re.MULTILINE)) - {
            'CategoryGroup'
        }
        if found - known:
            raise SystemExit(
                f'{page}: add these sidebar groups to the menu: {sorted(found - known)}'
            )
    model = (app / 'src/category_list_model.cpp').read_text(encoding='utf-8')
    placed = set(re.findall(r'QStringLiteral\("(\w+)"\), \{T::', model))
    if placed - categories:
        raise SystemExit(f'Add these app categories to the menu: {sorted(placed - categories)}')
    # Every group a capture actually saw needs an entry, including groups built at run time.
    names = {entry.get('category') for entry in entries} | {
        entry.get('app_group') for entry in entries
    }
    names.update(groups['undocumented']['categories'])
    for sidecar in (ROOT / 'surfaces/docs/assets/gui').glob('*/*.json'):
        items = json.loads(sidecar.read_text(encoding='utf-8')).get('items', {})
        seen = {key[6:] for key in items if key.startswith('group.') and key.count('.') == 1}
        if seen - names:
            raise SystemExit(
                f'{sidecar.name}: add these groups to the menu: {sorted(seen - names)}'
            )
    print('Application menu follows the app sidebar: PASS', flush=True)


def _check_icons(config_data: dict) -> None:
    """Interface symbols come from the app's font; only brand logos may come from elsewhere."""
    available = {path.stem for path in (ROOT / 'surfaces/overrides/.icons/fa5').glob('*.svg')}
    extra = config_data['extra']
    used = {
        *extra['workflow_icons'].values(),
        *extra['section_icons'].values(),
        *extra['tab_icons'].values(),
        *extra['page_icons'].values(),
    }
    edi = edi_icon_glyphs()
    explicit = {name for name in used if '/' in name}
    used -= explicit
    for icons in extra['interface_icons'].values():
        for icon in icons:
            if icon.startswith(('simple/', 'fontawesome/brands/')):
                continue
            if '/' in icon and not icon.startswith('fa5/'):
                explicit.add(icon)
            else:
                used.add(icon.removeprefix('fa5/'))
    sources = [
        *(ROOT / 'surfaces/docs').rglob('*.md'),
        ROOT.parent / 'data/release-interfaces.json',
    ]
    for source in sources:
        text = source.read_text(encoding='utf-8')
        foreign = re.search(
            r':(?:material|lucide|octicons|fontawesome-(?:solid|regular))-[a-z0-9-]+:', text
        )
        declared = re.search(r'\A---\n(?:.*\n)*?icon: (.+)\n(?:.*\n)*?---\n', text)
        if foreign:
            raise SystemExit(f'{source}: use an Edi or Font Awesome 5 icon')
        used.update(re.findall(r':fa5-([a-z0-9-]+):', text))
        explicit.update(
            f'{family}/{name}'
            for family, name in re.findall(r':(ed-solid|ed-light|ed-tech|ed)-([a-z0-9-]+):', text)
        )
        if declared:
            if declared[1].startswith('fa5/'):
                used.add(declared[1].removeprefix('fa5/'))
            else:
                explicit.add(declared[1])
    invalid = {
        ref
        for ref in explicit
        if ref.partition('/')[0] not in STYLES or ref.partition('/')[2] not in edi
    }
    if invalid:
        raise SystemExit(f'Unknown Edi icons: {sorted(invalid)}')
    if used - available:
        raise SystemExit(
            f'Missing fa5 icons, add to render_fa5_icons.py: {sorted(used - available)}'
        )
    print('App icon set: PASS', flush=True)


def _check_dark(bundle: Path) -> None:
    """Every captured scene needs its dark image, unchanged since it was imported."""
    hashes = bundle / 'dark/hashes.json'
    if not hashes.is_file():
        return
    expected = json.loads(hashes.read_text(encoding='utf-8'))
    manifest = json.loads((bundle / 'manifest.json').read_text(encoding='utf-8'))
    scenes = {scene['image'] for scene in manifest['scenes'] if scene['status'] == 'captured'}
    if scenes - set(expected):
        raise SystemExit(f'{bundle.name}: no dark image for {sorted(scenes - set(expected))[:3]}')
    for image, digest in expected.items():
        if hashlib.sha256((bundle / 'dark' / image).read_bytes()).hexdigest() != digest:
            raise SystemExit(f'{bundle.name}: dark image changed: {image}')
    print(f'Dark {bundle.name} images: PASS', flush=True)


def _check_captures(config_data: dict) -> None:
    scenes = []
    capture = ROOT / 'surfaces/docs/assets/gui/y2o3'
    if (capture / 'manifest.json').exists():
        _, captured = validate_bundle(capture)
        scenes.extend(captured)
        print('Native GUI capture bundle: PASS', flush=True)
    for folder in ('scan', 'joint'):
        reference = ROOT / 'surfaces/docs/assets/gui' / folder
        if (reference / 'manifest.json').exists():
            _, captured = validate_bundle(reference, workflow='reference')
            scenes.extend(captured)
            print(f'Native {folder} reference bundle: PASS', flush=True)
    for folder in ('sc', 'magnetic'):
        reference = ROOT / 'surfaces/docs/assets/gui' / folder
        if (reference / 'manifest.json').exists():
            _, captured = validate_bundle(reference, workflow='reference', groups=True)
            # Each group run starts by opening its project; no guide shows that shared scene.
            scenes.extend(scene for scene in captured if scene['id'] != 'group-open')
            print(f'Native {folder} group bundle: PASS', flush=True)
    for folder in ('y2o3', 'scan', 'joint', 'sc', 'magnetic'):
        _check_dark(ROOT / 'surfaces/docs/assets/gui' / folder)
    if scenes:
        validate_topics(ROOT, config_data, scenes)
        print('Workflow topics and native illustration coverage: PASS', flush=True)


# The learning path's pages this build wrote, per site folder (render_lessons), index first.
LESSON_PAGES: dict[str, list[tuple[str, str, str]]] = {}
TUTORIAL_MARKERS = {
    'application': '    # app-tutorial-pages\n',
    'python': '    # python-tutorial-pages\n',
    'cli': '    # cli-tutorial-pages\n',
}


def _assistant_navigation(interface: str) -> str:
    """The interface's AI assistant tutorial, after the learning path, if it exists."""
    page = f'{interface}/tutorials/assistant.md'
    if not (ROOT / 'surfaces/docs' / page).is_file():
        return ''
    # The app's own is the built-in assistant (owner record 2026-11-09); the others use one's own.
    label = 'Built-in assistant' if interface == 'application' else 'AI assistant'
    return f'    - {json.dumps(label)}: {page}\n'


def _lesson_navigation(folder: str) -> str:
    """The learning path under an interface's Tutorials: its index, then a group per section."""
    entries = LESSON_PAGES.get(folder, [])
    if not entries:
        return ''
    (_, _, index), *pages = entries
    lines = ['    - "Learning path":\n', f'      - {index}\n']
    for section in dict.fromkeys(name for name, _, _ in pages):
        lines.append(f'      - {json.dumps(section)}:\n')
        lines.extend(
            f'        - {json.dumps(title)}: {page}\n'
            for name, title, page in pages
            if name == section
        )
    return ''.join(lines)


def _config_text(name: str, original: str, base_url: str | None) -> str:
    """Return the concept's MkDocs configuration with its tutorial menus and the site URL."""
    text = original
    for folder, marker in TUTORIAL_MARKERS.items():
        text = text.replace(marker, _lesson_navigation(folder) + _assistant_navigation(folder))
    if base_url:
        text, count = re.subn(
            r'^site_url:.*$',
            f'site_url: {base_url}' + (f'{name}/' if name != 'surfaces' else ''),
            text,
            flags=re.MULTILINE,
        )
        if count != 1:
            raise SystemExit(f'{name}: expected exactly one site_url setting')
    return text


def _run_zensical(name: str, base_url: str | None) -> None:
    config = ROOT / name / 'mkdocs.yml'
    temporary = None
    original = config.read_text(encoding='utf-8')
    text = _config_text(name, original, base_url)
    if text != original:
        with tempfile.NamedTemporaryFile(
            mode='w',
            dir=config.parent,
            prefix='.preview-',
            suffix='.yml',
            encoding='utf-8',
            delete=False,
        ) as stream:
            stream.write(text)
            temporary = Path(stream.name)
        config = temporary
    try:
        # The site's own Markdown helpers (edi_highlight.py) import from the website folder.
        path = os.pathsep.join(filter(None, [str(ROOT), os.environ.get('PYTHONPATH', '')]))
        subprocess.run(
            [sys.executable, '-m', 'zensical', 'build', '--strict', '-f', str(config)],
            cwd=ROOT / name,
            check=True,
            env={**os.environ, 'PYTHONPATH': path},
        )
    finally:
        if temporary:
            temporary.unlink(missing_ok=True)


# The assistant prompts link the docs they are published with: the token becomes the build's base
# URL, so a main build names main's site and the dev build the dev site.
DOCS_BASE = 'DOCS_BASE/'
# The address the assistant prompts and llms.txt give, whatever the build's base (owner record
# 2026-11-09).
OFFICIAL_BASE = 'https://easydiffraction.org/'


def _check_tutorial_images() -> None:
    """Refuse a PNG among the tutorial screenshots, which are WebP (owner record 2026-11-09)."""
    gui = ROOT / 'surfaces/docs/assets/gui'
    found = sorted(path.relative_to(gui).as_posix() for path in (gui / 'assistant').rglob('*.png'))
    if found:
        raise SystemExit('tutorial screenshots must be WebP: ' + ', '.join(found[:5]))


# The site-wide table rule (owner record 2026-11-09): every docs table fills the content width,
# from one rule in site-components.css; no other stylesheet sets a table's width or display.
TABLE_SELECTOR = r'(table(:not\(\[class\]\))?|\.md-typeset__(table|scrollwrap))$'
TABLE_SAMPLE = (
    'user-guide/features',
    'user-guide/tutorials',
    'physics/models',
    'python/tutorials',
    'about',
)


def _check_table_width(built: Path) -> None:
    """Refuse a table width rule outside site-components.css, and a sample page without it."""
    shared = (built / 'assets/site-components.css').read_text(encoding='utf-8')
    if '.md-typeset table:not([class]){display:table;width:100%}' not in shared:
        raise SystemExit('site-components.css: the full-width table rule is missing')
    problems = []
    for sheet in sorted((built / 'assets').glob('*.css')):
        if sheet.name == 'site-components.css':
            continue
        rules = re.findall(r'([^{}]+)\{([^{}]*)\}', sheet.read_text(encoding='utf-8'))
        for selector, body in rules:
            # A rule on the table or its wrapper itself, not on its cells.
            tables = any(re.search(TABLE_SELECTOR, part.strip()) for part in selector.split(','))
            if tables and re.search(r'(^|;)\s*(width|display)\s*:', body):
                problems.append(f'{sheet.name}: {selector.strip()}')
    for page in TABLE_SAMPLE:
        text = (built / page / 'index.html').read_text(encoding='utf-8')
        if 'assets/site-components.css' not in text:
            problems.append(f'{page}: the shared stylesheet is not loaded')
        if re.search(r'<table[^>]*style="[^"]*width', text):
            problems.append(f'{page}: a table sets its own width')
    if problems:
        raise SystemExit('docs tables must fill the content width: ' + '; '.join(problems[:5]))


def _check_feature_types() -> None:
    """Refuse a Features row without experiment-type tags, or with a tag the code refuses.

    The owner's rule (record 2026-11-09): each row's tags come from website/feature_types.yml. A
    row that names the setting it stands for (its `code`) may carry a type only when an experiment
    of a matching type takes it. Which types take a setting comes from feature_applicability.json,
    generated with the built module and checked against it by `pixi run cli-projects`, so the site
    build never imports a native module.
    """
    from render_experiments import TYPE_TOKENS, feature_code, feature_types  # noqa: PLC0415

    applicability = json.loads((ROOT / 'feature_applicability.json').read_text(encoding='utf-8'))

    page = (ROOT / 'surfaces/docs/user-guide/features.md').read_text(encoding='utf-8')
    untagged = [
        line.split('](', 1)[0][3:]
        for line in page.splitlines()
        if line.startswith('| [') and 'ed-tag' not in line.split('|')[1]
    ]
    if untagged:
        raise SystemExit('Features rows without experiment-type tags: ' + ', '.join(untagged))
    dimensions = {'sampleForm': 0, 'beamMode': 1, 'probe': 2}
    kinds = [tuple(kind) for kind in applicability['types']]
    refused = []
    for text, entries in feature_types().items():
        code = feature_code(text)
        if not code:
            continue
        key = ';'.join(f'{path}={value}' for path, value in sorted(code.items()))
        if key not in applicability['accepts']:
            raise SystemExit(
                f'Features row {text!r} names {key}, which website/feature_applicability.json '
                'does not record: run python tools/docs/feature_applicability.py --write'
            )
        takes = {tuple(kind) for kind in applicability['accepts'][key]}
        for types in entries:
            if types == 'all':
                refused.append(f'{text}: all types, but it names {code}')
                continue
            named = [TYPE_TOKENS[token] for token in types]
            consistent = [
                kind
                for kind in kinds
                if all(
                    kind[dimensions[family]] in {v for f, v in named if f == family}
                    for family in {f for f, _ in named}
                )
            ]
            accepting = [kind for kind in consistent if kind in takes]
            for family, value in named:
                if not any(kind[dimensions[family]] == value for kind in accepting):
                    refused.append(f'{text}: {value} does not take {code}')
    if refused:
        raise SystemExit('Features tags the code refuses:\n' + '\n'.join(refused))
    print('Features experiment-type tags: PASS')


def _check_availability_marks() -> None:
    """Refuse a bare ✓, ✔ or — in an availability table of any docs page.

    The owner's rule (2026-11-09): availability is a status icon with its label, as the Features
    page draws it. A table is an availability table when a cell holds a status icon, the
    not-available mark, ✓ or ✔; in one, a cell of only ✓, ✔ or — is refused. A — elsewhere (a field
    a format does not have) is not availability.
    """
    marks = ('✓', '✔', '—')
    found = []
    for page in sorted((ROOT / 'surfaces/docs').rglob('*.md')):
        lines = page.read_text(encoding='utf-8').splitlines()
        table: list[tuple[int, list[str]]] = []
        for number, line in enumerate([*lines, ''], start=1):
            text = line.strip()
            if text.startswith('|'):
                table.append((number, [cell.strip() for cell in text.strip('|').split('|')]))
                continue
            cells = [cell for _, row in table for cell in row]
            if table and any(
                ':status-' in cell or ':fa5-times-circle:' in cell or cell in marks[:2]
                for cell in cells
            ):
                found.extend(
                    f'{page.relative_to(ROOT)}:{row_number}: {cell}'
                    for row_number, row in table
                    for cell in row
                    if cell in marks
                )
            table = []
    if found:
        raise SystemExit('Availability tables with bare marks:\n' + '\n'.join(found))
    print('Availability tables use status icons: PASS')


def _check_cif_highlighting(built: Path) -> None:
    """Refuse a CIF or Edi code block that is not highlighted as the app's Text view colours it.

    The owner's record (2026-11-09): every CIF and Edi block on the site goes through
    edi_highlight.py, fenced as ```edi or ```cif.
    """
    from edi_highlight import looks_like_cif  # noqa: PLC0415

    found = []
    for page in sorted(built.rglob('*.html')):
        text = page.read_text(encoding='utf-8')
        for match in re.finditer(
            r'<div class="([^"]*)"><pre[^>]*><span></span><code>(.*?)</code>', text, re.DOTALL
        ):
            if re.search(r'language-(edi|cif)', match[1]):
                continue
            # Highlighted as code of another language (a lesson's Python names .edi files and their
            # fields): its tokens are coloured, so it is not CIF or Edi text left plain.
            if '<span class="' in match[2]:
                continue
            code = html.unescape(re.sub(r'<[^>]+>', '', match[2]))
            if looks_like_cif(code):
                found.append(f'{page.relative_to(built)}: {code.strip().splitlines()[0][:60]}')
    if found:
        raise SystemExit('CIF or Edi blocks without highlighting:\n' + '\n'.join(found[:20]))
    print('CIF and Edi blocks highlighted: PASS')


def _check_features_notes() -> None:
    """Refuse a paragraph directly under a table of the Features page.

    The owner's rule (record 2026-11-09): a note's content goes into the hover titles of the cells
    it qualifies or into the linked explanation page. One introductory paragraph per section stays,
    above its table.
    """
    lines = (
        (ROOT / 'surfaces/docs/user-guide/features.md').read_text(encoding='utf-8').splitlines()
    )
    notes = []
    for index, line in enumerate(lines):
        if not line.startswith('|') or (
            index + 1 < len(lines) and lines[index + 1].startswith('|')
        ):
            continue
        after = next((text for text in lines[index + 1 :] if text.strip()), '')
        if after and not after.startswith(('#', '|', '<span id=', '---')):
            notes.append(f'line {index + 1}: {after[:60]}')
    if notes:
        raise SystemExit('Features page: a paragraph sits under a table:\n' + '\n'.join(notes))
    print('No notes under Features tables: PASS')


def _check_heading_icons(built: Path) -> None:
    """Refuse a page whose headings of one level have icons on some and not others.

    The owner's rule (record 2026-11-09) for navigation groups, extended to each page's heading
    levels, which "On this page" lists: icons on all of a level's headings, or on none.
    """
    problems = []
    for page in sorted(built.rglob('index.html')):
        text = page.read_text(encoding='utf-8')
        start = text.find('<article')
        content = text[start : text.find('</article>', start)] if start >= 0 else ''
        levels: dict[str, list[bool]] = {}
        for level, heading in re.findall(
            r'<h([234])\b[^>]*>(.*?)</h\1>', content, flags=re.DOTALL
        ):
            shown = re.sub(r'<a class="headerlink".*?</a>', '', heading, flags=re.DOTALL)
            levels.setdefault(level, []).append(
                any(mark in shown for mark in ('<svg', 'twemoji', 'ed-reference-icon'))
            )
        problems += [
            f'{page.parent.relative_to(built)} h{level}: {sum(icons)} of {len(icons)}'
            for level, icons in levels.items()
            if any(icons) and not all(icons)
        ]
    if problems:
        raise SystemExit(
            'headings of one level need icons on all or none: ' + '; '.join(problems[:8])
        )
    print('Page headings have icons on all of a level or none: PASS', flush=True)


def _check_tutorial_lists(built: Path) -> None:
    """Refuse a Tutorials page that does not link every lesson of its interface."""
    missing = []
    for folder in ('user-guide', 'application', 'python', 'cli'):
        page = built / folder / 'tutorials/index.html'
        text = page.read_text(encoding='utf-8')
        for interface, entries in LESSON_PAGES.items():
            if folder not in {'user-guide', interface}:
                continue
            for _, _, lesson in entries[1:]:
                target = '../../' + lesson.removesuffix('.md') + '/'
                if folder == interface:
                    target = lesson.removeprefix(f'{folder}/tutorials/').removesuffix('.md') + '/'
                if f'href="{target}"' not in text:
                    missing.append(f'{folder}/tutorials: {lesson}')
    if missing:
        raise SystemExit('Tutorials pages missing lessons: ' + '; '.join(missing[:5]))
    print('Every Tutorials page lists its lessons: PASS', flush=True)


class _Utf8Handler(http.server.SimpleHTTPRequestHandler):
    """The local server's handler: text files as UTF-8, as GitHub Pages serves them."""

    def guess_type(self, path: str | Path) -> str:
        kind = super().guess_type(path)
        return kind + '; charset=utf-8' if kind in {'text/plain', 'text/markdown'} else kind


class _QuietServer(http.server.ThreadingHTTPServer):
    """The local server, quiet about a request the browser cancels.

    Navigating away mid-load closes the connection; that is not an error worth a traceback.
    """

    def handle_error(self, request: object, client_address: tuple) -> None:
        if isinstance(sys.exc_info()[1], (BrokenPipeError, ConnectionResetError)):
            return
        super().handle_error(request, client_address)


def _serve(folder: Path) -> None:
    """Serve the built site on 127.0.0.1:8873."""
    try:
        server = _QuietServer(
            ('127.0.0.1', 8873), functools.partial(_Utf8Handler, directory=str(folder))
        )
    except OSError as error:
        if error.errno != errno.EADDRINUSE:
            raise
        # A site-serve left running serves the same folder, so the new build is already there.
        raise SystemExit(
            f'Port 8873 is in use: a server already running there serves the freshly built '
            f'{folder}, so reload the browser, or stop it with: lsof -ti :8873 | xargs kill'
        ) from None
    with contextlib.suppress(KeyboardInterrupt):
        server.serve_forever()


def _write_docs_base(built: Path, base_url: str) -> None:
    """Put the base URL into the built assistant pages; refuse a link the build lacks."""
    for page in sorted(built.rglob('*')):
        if not page.is_file() or page.suffix not in {'.html', '.md', '.json', '.txt'}:
            continue
        text = page.read_text(encoding='utf-8')
        if DOCS_BASE not in text:
            continue
        for target in re.findall(re.escape(DOCS_BASE) + r'([\w./-]*)', text):
            path = built / target
            if not (path.is_file() or (path / 'index.html').is_file()):
                raise SystemExit(
                    f'{page.relative_to(built)}: {DOCS_BASE}{target} is not in the build'
                )
        page.write_text(text.replace(DOCS_BASE, base_url), encoding='utf-8')


def _feedback_dialog_texts(qml: str) -> dict:
    """The app's Help and feedback wording, read from its dialog so the site's form matches.

    ADR-0063 keeps one source for each text.
    """

    def one(pattern: str, what: str) -> re.Match:
        found = re.search(pattern, qml)
        if not found:
            raise SystemExit(f'FeedbackDialog.qml: could not find {what}')
        return found

    contact = {
        key: one(
            rf'objectName: "feedback\.{key}"[^}}]*?placeholderText: qsTr\("([^"]+)"\)',
            f'the {key} field',
        ).group(1)
        for key in ('name', 'email', 'affiliation')
    }
    # The privacy line as the app shows it without the log, system details and AI work report,
    # which only the app sends: who reads the message, the last choice, then the shared sentence.
    privacy = one(
        r'text: qsTr\("([^"]*)"\) \+ " " \+ '
        r'\(includeBox\.checked \?.*: qsTr\("([^"]*)"\)\)+ '
        r'\+ " " \+ qsTr\("([^"]*)"\)',
        'the privacy line',
    )
    # What the app's form says while sending and after the answer, in its status line's order:
    # sending, sent (then "But …" for a file the service did not keep), too many, not sent with a
    # reason, no connection, refused with a reason, failed.
    line = one(
        r'objectName: "feedback\.status"[^\n]*\n(?:[^\n]*\n){0,12}?'
        r'\s*text: dialog\.sending \?([^\n]*)',
        'the status line',
    )
    status_texts = re.findall(r'qsTr\("([^"]*)"\)', line.group(1))
    if len(status_texts) != 8:
        raise SystemExit(f'FeedbackDialog.qml: expected 8 status texts, found {len(status_texts)}')
    close = one(r'text: dialog\.sent \? qsTr\("([^"]*)"\)', 'the Close button').group(1)
    attach = one(
        r'objectName: "feedback\.files\.add"[^}]*?text: qsTr\("([^"]+)"\)'
        r'\s*ToolTip\.text: qsTr\("([^"]+)"\)',
        'the Attach files link',
    )
    files = {
        'attach': attach.group(1),
        'tooltip': attach.group(2),
        'remove': one(
            r'objectName: "feedback\.files\.remove\.[^}]*?text: qsTr\("([^"]+)"\)',
            'the Remove link',
        ).group(1),
        'unreadable': one(
            r'qsTr\("(Not attached, could not be read: %1)"\)', 'the unreadable-file line'
        ).group(1),
        'refused': one(
            r'objectName: "feedback\.files\.error"[^}]*?qsTr\("([^"]+)"\)', 'the limit line'
        ).group(1),
        'notAttached': one(r'qsTr\("(%1 was not attached)"\)', 'the not-attached text').group(1),
        'notAttachedMany': one(r'qsTr\("(%1 were not attached)"\)', 'the not-attached text').group(
            1
        ),
    }
    return {
        'status': dict(
            zip(
                ('sending', 'sent', 'but', 'tooMany', 'notSent', 'offline', 'refused', 'failed'),
                status_texts,
                strict=True,
            )
        ),
        'close': close,
        'files': files,
        'contact': contact,
        'message': json.loads(
            one(
                r'areaObjectName: "feedback\.text"[^}]*?'
                r'placeholderText: qsTr\(("(?:[^"\\]|\\.)+")\)',
                'the message prompt',
            ).group(1)
        ),
        'tooLong': one(
            r'objectName: "feedback\.text\.error"[^}]*?qsTr\("([^"]+)"\)', 'the message limit line'
        ).group(1),
        'privacy': ' '.join(privacy.groups()),
    }


def _write_feedback_form(built: Path) -> None:
    """Give the Get in touch form the app's feedback address and wording, one source each."""
    preferences = (ROOT.parent / 'app/qml/Globals/Preferences.qml').read_text(encoding='utf-8')
    found = re.findall(
        r'^\s*property string feedbackEndpoint: "(https://[^"]+)"', preferences, flags=re.MULTILINE
    )
    if len(found) != 1:
        raise SystemExit('Preferences.qml: expected one https feedbackEndpoint default')
    texts = _feedback_dialog_texts(
        (ROOT.parent / 'app/qml/Components/FeedbackDialog.qml').read_text(encoding='utf-8')
    )
    form = {'endpoint': found[0], **texts}
    # The app's own message rules (limits, the report text, which files a 201 kept), wrapped so the
    # page has one name for them.
    payload = (ROOT.parent / 'app/feedback/Payload.js').read_text(encoding='utf-8')
    payload = payload.replace('.pragma library\n', '', 1)
    (built / 'assets/feedback-form.js').write_text(
        f'window.edFeedbackForm = {json.dumps(form, ensure_ascii=False)};\n'
        'window.edFeedbackPayload = (function () {\n'
        f'{payload}\n'
        '  return { filesProblem, textProblem, reportText, unconfirmedFiles, maxFiles,\n'
        '           maxFileBytes, maxTotalBytes };\n'
        '})();\n',
        encoding='utf-8',
    )


# A stylesheet or script with a hand-set version, in a configuration list or a template link.
HAND_VERSION = re.compile(r'\.(?:css|js)(?:[\'"]\s*\|\s*url\s*\}\})?\?v=')
ASSET_LINK = re.compile(r'(?P<attr>href|src)="(?P<url>[^"?#:]+\.(?:css|js))(?:\?v=[^"#]*)?"')
ICON_CHARACTER = re.compile(r'(?:[\ue000-\uf8ff]|&(?:amp;)?#(?P<decimal>\d{5});)[ \t]*')
PLAIN_NAV_TITLE = re.compile(
    r'(?P<opening><title>|data-md-component="header-topic">\s*<span class="md-ellipsis">\s*'
    r'|class="md-footer__title">\s*<span class="md-footer__direction">[^<]*</span>'
    r'\s*<div class="md-ellipsis">\s*'
    r'|class="md-footer__link md-footer__link--(?:prev|next)" aria-label=")'
    r'(?P<title>[^<"]+)'
)


def _without_icon_characters(text: str) -> str:
    """Drop icon font characters from text whose icon markup was stripped by Zensical."""

    def replace(match: re.Match) -> str:
        decimal = match['decimal']
        if decimal is None or 0xE000 <= int(decimal) <= 0xF8FF:
            return ''
        return match[0]

    return ICON_CHARACTER.sub(replace, text)


def _clean_navigation_icons(built: Path) -> None:
    """Keep stripped icon characters out of page titles, navigation labels and search."""
    for page in built.rglob('*.html'):
        text = page.read_text(encoding='utf-8')
        changed = PLAIN_NAV_TITLE.sub(
            lambda match: match['opening'] + _without_icon_characters(match['title']), text
        )
        if changed != text:
            page.write_text(changed, encoding='utf-8')

    search = built / 'search.json'
    data = json.loads(search.read_text(encoding='utf-8'))
    for item in data['items']:
        item['title'] = _without_icon_characters(item['title']).strip()
        item['text'] = _without_icon_characters(item['text'])
        item['path'] = [_without_icon_characters(title).strip() for title in item['path']]
    search.write_text(
        json.dumps(data, ensure_ascii=False, separators=(',', ':')), encoding='utf-8'
    )


def _check_hand_versions(name: str) -> None:
    """Refuse a hand-written ?v= on a stylesheet or script link; the build sets each one."""
    sources = [ROOT / name / 'mkdocs.yml', *sorted((ROOT / name / 'overrides').rglob('*.html'))]
    found = [
        f'{path.relative_to(ROOT)}:{number}'
        for path in sources
        if path.is_file()
        for number, line in enumerate(path.read_text(encoding='utf-8').splitlines(), 1)
        if HAND_VERSION.search(line)
    ]
    if found:
        raise SystemExit(
            'Stylesheet and script links get ?v= from the build; drop the hand-written ones: '
            + ', '.join(found)
        )
    print('No hand-written asset versions: PASS', flush=True)


def _version_assets(built: Path) -> None:
    """Give every local stylesheet and script link a ?v= from a short hash of the file it names.

    The host's CDN keeps an asset for a week, so a changed file needs a new URL (landing.css kept a
    hand-set tag and stayed stale for days); a hash changes exactly when the content does.
    """
    digests: dict[Path, str] = {}

    def versioned(page: Path, match: re.Match) -> str:
        url = match['url']
        target = (built / url.lstrip('/')) if url.startswith('/') else (page.parent / url)
        target = target.resolve()
        if not target.is_relative_to(built.resolve()) or not target.is_file():
            return match[0]
        if target not in digests:
            digests[target] = hashlib.sha256(target.read_bytes()).hexdigest()[:12]
        return f'{match["attr"]}="{url}?v={digests[target]}"'

    for page in built.rglob('*.html'):
        text = page.read_text(encoding='utf-8')
        changed = ASSET_LINK.sub(lambda match, page=page: versioned(page, match), text)
        if changed != text:
            page.write_text(changed, encoding='utf-8')
    print(f'Asset links versioned by content ({len(digests)} files): PASS', flush=True)


def _build_concept(
    name: str, base_url: str | None, output: Path, *, skip_notebooks: bool = False
) -> None:
    _check_hand_versions(name)
    _run_zensical(name, base_url)
    built = ROOT / name / 'site'
    if not (built / 'index.html').is_file():
        raise SystemExit(f'{name}: the build did not produce its homepage')
    if name == 'surfaces':
        _write_reference(built, OFFICIAL_BASE)
        _check_tutorial_images()
        _check_tutorial_lists(built)
        check_lesson_steps(built, skip_notebooks=skip_notebooks)
        _check_table_width(built)
        _check_heading_icons(built)
        _check_features_notes()
        _check_availability_marks()
        _check_cif_highlighting(built)
        _check_feature_types()
        _write_docs_base(built, OFFICIAL_BASE)
        _write_feedback_form(built)
        for asset in (
            'app/qml/Components/HomeSeasons.js',
            'app/qml/Components/DecemberIntro.js',
            'app/qml/Components/JanuarySnow.js',
            'app/qml/Components/JanuarySnowFrames.js',
            'app/web/DecemberHatSvg.js',
        ):
            source = ROOT.parent / asset
            shutil.copyfile(source, built / 'assets' / source.name)
        _check_catalogue(built)
        _check_parameter_reference(built)
        _clean_navigation_icons(built)
    _version_assets(built)
    assembled = output if name == 'surfaces' else output / name
    if assembled.exists() and name != 'surfaces':
        shutil.rmtree(assembled)
    shutil.copytree(built, assembled, dirs_exist_ok=name == 'surfaces')
    if name == 'surfaces':
        _write_redirects(
            assembled, base_url or 'http://127.0.0.1:8873/', skip_notebooks=skip_notebooks
        )


RELEASES_API = 'https://api.github.com/repos/enhantica/edi/releases?per_page=100&page={}'
RELEASES_CACHE = ROOT / '.cache/edi-releases.json'


def _release_page(number: int) -> list[dict]:
    request = urllib.request.Request(  # noqa: S310 - a fixed https address
        RELEASES_API.format(number),
        headers={'Accept': 'application/vnd.github+json', 'User-Agent': 'edi-site-build'},
    )
    with urllib.request.urlopen(request, timeout=10) as response:  # noqa: S310
        return json.loads(response.read())


def _with_latest_release(page: str, releases: list[list[dict]]) -> str:
    """The home page with the latest release named below its buttons."""
    return page.replace('<!-- latest-release -->', latest_release(releases), 1)


def _check_changelog(output: Path, releases: list[list[dict]] | None) -> None:
    """What's new lists every release once, newest version first, each change on its own line."""
    if releases is None:
        return  # the placeholder page of a build without the release list
    html = (output / 'changelog/index.html').read_text(encoding='utf-8')
    if found := changelog_problems(html, releases):
        raise SystemExit("What's new: " + '; '.join(found))


def _local_releases() -> list[list[dict]] | None:
    """Fetch the release list for a local build as pages.yml does, cached for an hour.

    CI builds without it, and an offline build keeps the placeholder page.
    """
    if os.environ.get('CI'):
        return None
    if RELEASES_CACHE.is_file() and time.time() - RELEASES_CACHE.stat().st_mtime < 3600:
        return json.loads(RELEASES_CACHE.read_bytes())
    pages: list[list[dict]] = []
    while not pages or len(pages[-1]) == 100:
        try:
            pages.append(_release_page(len(pages) + 1))
        except (OSError, ValueError) as error:
            print(f"What's new: could not fetch the releases ({error}); showing the placeholder.")
            return None
    RELEASES_CACHE.parent.mkdir(exist_ok=True)
    RELEASES_CACHE.write_text(json.dumps(pages), encoding='utf-8')
    return pages


def _stable_release(pages: list[list[dict]], tag: str) -> list[list[dict]]:
    current = [
        release
        for page in pages
        for release in page
        if release['tag_name'] == tag and not release['draft'] and not release['prerelease']
    ]
    if len(current) != 1:
        raise SystemExit(f'Expected one published stable release for {tag}')
    selected = [current]
    if not listed_wheels(selected):
        raise SystemExit(f'{tag} has no verified Python wheels')
    return selected


def _render_release_pages(originals: dict[Path, str], pages: list[list[dict]]) -> None:
    docs = ROOT / 'surfaces/docs'
    tag = os.environ.get('EDI_DOCS_TAG')
    current = _stable_release(pages, tag) if tag else pages
    (docs / 'changelog.md').write_text(render_release_notes(pages), encoding='utf-8')
    home = docs / 'index.md'
    home.write_text(_with_latest_release(originals[home], current), encoding='utf-8')
    for kind, path in (('online', 'application/desktop.md'), ('cli', 'cli/standalone.md')):
        page = docs / path
        content = render_downloads(originals[page], current, kind=kind)
        if tag and content == originals[page]:
            raise SystemExit(f'{tag} has no {kind} downloads')
        page.write_text(content, encoding='utf-8')
    if tag:
        setup = docs / 'python/setup.md'
        setup.write_text(originals[setup].replace(PACKAGE_VERSION, tag[1:]), encoding='utf-8')


def _publish_package_index(output: Path, pages: list[list[dict]]) -> None:
    if os.environ.get('EDI_DOCS_TAG'):
        pages = [[release for release in page if not release['prerelease']] for page in pages]
    write_package_index(output, pages)


def main() -> None:  # noqa: PLR0915 - the build, step by step
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('concept', choices=[*CONCEPTS, 'all'], nargs='?', default='all')
    parser.add_argument('--base-url', help='Public site root, including the repository URL prefix')
    parser.add_argument('--github-releases', type=Path, help='Paginated GitHub release JSON')
    # The published site refuses a tutorial notebook that was not run; a local build shows its code
    # under a note, or skips the notebook pages for speed (owner record 2026-11-09).
    parser.add_argument(
        '--require-outputs', action='store_true', help='Refuse a tutorial notebook without outputs'
    )
    parser.add_argument(
        '--no-notebooks', action='store_true', help='Skip the tutorial notebook pages'
    )
    parser.add_argument('--serve', action='store_true', help='Serve the built site afterwards')
    args = parser.parse_args()
    if args.require_outputs and args.no_notebooks:
        parser.error('--require-outputs and --no-notebooks exclude each other')
    write_icon_templates()
    _render_sources()
    if args.base_url:
        args.base_url = _normalized_base_url(parser, args.base_url)
    config_data = yaml.load((ROOT / 'surfaces/mkdocs.yml').read_text(), Loader=yaml.BaseLoader)
    _check_navigation(config_data)
    _check_nav_icons(config_data)
    _check_application_groups(config_data)
    _check_icons(config_data)
    _check_captures(config_data)
    version = importlib.metadata.version('zensical')
    if version != '0.0.73':
        raise SystemExit(f'Expected Zensical 0.0.73; found {version}. Install requirements.txt.')
    names = list(CONCEPTS) if args.concept == 'all' else [args.concept]
    output = ROOT / '_build'
    if args.concept == 'all' and output.exists():
        shutil.rmtree(output)
    changelog = ROOT / 'surfaces/docs/changelog.md'
    releases = None
    desktop = ROOT / 'surfaces/docs/application/desktop.md'
    cli = ROOT / 'surfaces/docs/cli/standalone.md'
    home = ROOT / 'surfaces/docs/index.md'
    about = ROOT / 'surfaces/docs/about/index.md'
    overviews = [
        ROOT / 'surfaces/docs' / folder / 'tutorials/index.md'
        for folder in ('user-guide', 'application', 'python', 'cli')
    ]
    originals = {
        path: path.read_text(encoding='utf-8')
        for path in (
            changelog,
            desktop,
            cli,
            ROOT / 'surfaces/docs/python/setup.md',
            home,
            about,
            *overviews,
        )
    }
    try:
        about.write_text(
            with_contributors(originals[about], load_contributors()), encoding='utf-8'
        )
        if 'surfaces' in names:
            write_lesson_lists()
            LESSON_PAGES.clear()
            LESSON_PAGES.update(
                render_lessons(
                    ROOT.parent / 'build/lessons',
                    require_outputs=args.require_outputs,
                    skip=args.no_notebooks,
                    base_url=args.base_url,
                )
            )
            render_verification(
                require_outputs=args.require_outputs,
                skip=args.no_notebooks,
                base_url=args.base_url,
            )
        if args.github_releases:
            releases = json.loads(args.github_releases.read_bytes())
            _render_release_pages(originals, releases)
        elif 'surfaces' in names and (releases := _local_releases()) is not None:
            changelog.write_text(render_release_notes(releases), encoding='utf-8')
            home.write_text(_with_latest_release(originals[home], releases), encoding='utf-8')
        for name in names:
            _build_concept(name, args.base_url, output, skip_notebooks=args.no_notebooks)
    finally:
        for path, original in originals.items():
            path.write_text(original, encoding='utf-8')
    if 'surfaces' in names:
        _check_changelog(output, releases)
        _publish_package_index(output, releases if args.github_releases else [])
        shutil.rmtree(output / 'assets/tutorials/notebooks', ignore_errors=True)
        publish_tutorials(
            output / 'tutorials',
            ROOT.parent / 'build/lessons',
            require_receipts=os.environ.get('EDI_REQUIRE_RELEASED_LESSONS') == '1',
        )
    _check_links(output.resolve(), args.base_url)
    command = f'python -m http.server 8873 --bind 127.0.0.1 --directory {output}'
    print(f'Preview: {command}', flush=True)
    if args.serve:
        _serve(output)


if __name__ == '__main__':
    main()
