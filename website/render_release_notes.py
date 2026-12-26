# SPDX-License-Identifier: BSD-3-Clause
"""Render published GitHub release notes for the user documentation."""

import json
import re
import sys
from html import escape
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/release'))
import versions
from note_sections import SECTION_NAMES

DOCS = Path(__file__).resolve().parent / 'surfaces/docs'
INTERFACES = json.loads(
    (Path(__file__).resolve().parents[1] / 'data/release-interfaces.json').read_text(
        encoding='utf-8'
    )
)
GLYPHS = json.loads((DOCS / 'assets/gui-icons/glyphs.json').read_text(encoding='utf-8'))
SECTION_ICONS = {'Added': 'plus-circle', 'Changed': 'sync', 'Fixed': 'bug'}
NOTE = re.compile(r'^(- .+?) <!-- interfaces: ([a-z,-]+) -->[ \t]*$', re.MULTILINE)
HEADING = re.compile(r'^#{1,6} +(.+?)[ #]*$')
LEGACY_NOTE = re.compile(r'^(- )<!-- interfaces: ([a-z,-]+) --> (.+)$', re.MULTILINE)
RELEASE_DATE = re.compile(r'<!-- edi release date ([0-9]{4}-[0-9]{2}-[0-9]{2}) -->')
# Older notes repeated the version as their own first heading.
VERSION_HEADING = re.compile(r'\A# EasyDiffraction [^\n]*\n+')
MONTHS = ['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec']
# The descriptions of the matching GitHub labels.
DESCRIPTIONS = {
    'desktop': 'Affects the EasyDiffraction desktop app',
    'web': 'Affects the EasyDiffraction web app',
    'python': 'Affects the Python API in scripts or notebooks',
    'cli-python': 'Affects the CLI installed from the Python package',
    'cli-standalone': 'Affects the standalone CLI executable',
}


def _pills(interfaces: list[str]) -> str:
    return ' '.join(
        f'**:{icon}: {short}**{{ .ed-release-interface }}'
        for icon, _, short in (INTERFACES[interface] for interface in interfaces)
    )


def _label_note(match: re.Match[str]) -> str:
    interfaces = match[2].split(',')
    text = match[1]
    for interface in reversed(interfaces):
        _, label, short = INTERFACES[interface]
        text = text.removesuffix(f' `{short}`').removesuffix(f' `{label}`')
    return text + ' ' + _pills(interfaces)


def _label_legacy_note(match: re.Match[str]) -> str:
    interfaces = match[2].split(',')
    text = match[3]
    for interface in interfaces:
        text = text.removeprefix(f'`{INTERFACES[interface][1]}` ')
    return match[1] + text + ' ' + _pills(interfaces)


def _flatten_headings(body: str) -> str:
    """Show the section icons and names without adding them to the table of contents.

    The blank line after a name keeps the notes below it a list: a list cannot follow a paragraph
    directly, and some notes have none after their heading.
    """
    lines, fenced = [], False
    for line in body.splitlines():
        if line.lstrip().startswith(('```', '~~~')):
            fenced = not fenced
        heading = None if fenced else HEADING.match(line)
        if heading:
            lines.extend(['', _section_heading(heading[1]), ''])
        else:
            lines.append(line)
    return '\n'.join(lines).strip()


def _section_heading(heading: str) -> str:
    """A section's icon and name; one written by hand, such as Known problem, has no icon."""
    if heading not in SECTION_NAMES:
        return f'**{heading}**'
    name = SECTION_NAMES[heading]
    code = GLYPHS[SECTION_ICONS[name]]
    return f'**<span class="ed-icon" aria-hidden="true">&#{code};</span> {name}**'


def _date(release: dict) -> str:
    """The release date: the recorded one, else the publication date."""
    recorded = RELEASE_DATE.search(release['body'] or '')
    return recorded[1] if recorded else release['published_at'][:10]


def _day(release: dict) -> str:
    """The release day as users read it: ``26 Nov 2026``, or ``13 Nov`` for an old YYYY.MM.N."""
    date = _date(release)
    if versions.is_new(release['tag_name'].removeprefix('v')):
        return versions.shown_date(date)
    _, month, day = map(int, date.split('-'))
    return f'{day} {MONTHS[month - 1]}'


def _title(release: dict) -> str:
    """The release title, as GitHub shows it: ``v26.17 · 26 Nov 2026``."""
    version = release['tag_name'].removeprefix('v')
    return escape(versions.release_title(version, _date(release)))


def _version_key(release: dict) -> tuple[int, int, int, int]:
    return versions.version_key(release['tag_name'].removeprefix('v'))


def _published(pages: list[list[dict]]) -> list[dict]:
    """The releases without previews and drafts, the highest version first."""
    releases = (
        release
        for page in pages
        for release in page
        if not release['draft'] and not release['prerelease']
    )
    return sorted(releases, key=_version_key, reverse=True)


def latest_release(pages: list[list[dict]]) -> str:
    """The home page line naming the latest published release, or nothing before the first."""
    releases = _published(pages)
    if not releases:
        return ''
    latest = releases[0]
    tag = latest['tag_name']
    # Users read a YY.N version without the tag's "v".
    shown = tag.removeprefix('v') if versions.is_new(tag.removeprefix('v')) else tag
    return (
        '<p class="ed-landing__release" markdown="span">EasyDiffraction '
        f'[{escape(shown)}](changelog.md) · released {_day(latest)}</p>'
    )


def render(pages: list[list[dict]]) -> str:
    """List the releases by version, newest first, without previews."""
    releases = _published(pages)
    sections = [
        # The navigation shows each About page's icon (the nav-icon check).
        "---\nicon: fa5/bullhorn\n---\n\n# What's new",
        (
            'Changes in published EasyDiffraction releases, newest first. '
            'The labels show which part of EasyDiffraction a change affects:'
        ),
        '\n'.join(f'- {_pills([key])} {text}' for key, text in DESCRIPTIONS.items()),
    ]
    for release in releases:
        body = VERSION_HEADING.sub('', release['body'] or '')
        body = NOTE.sub(_label_note, body)
        body = LEGACY_NOTE.sub(_label_legacy_note, body).strip()
        body = _flatten_headings(body)
        sections.extend([f'## [{_title(release)}]({release["html_url"]})', body, '---'])
    if not releases:
        sections.extend([
            '[View releases on GitHub](https://github.com/enhantica/edi/releases){ .md-button }',
            '## Release note example',
            'These example notes show how affected interfaces will appear.',
            _section_heading('Added'),
            '- Read project metadata from a script or notebook. ' + _pills(['python']),
            _section_heading('Changed'),
            '- Improve plot zoom. ' + _pills(['desktop', 'web']),
            _section_heading('Fixed'),
            '- Keep the plot zoom when reopening a project. ' + _pills(['desktop', 'web']),
        ])
    return '\n\n'.join(sections).removesuffix('\n\n---') + '\n'
