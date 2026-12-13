# SPDX-License-Identifier: BSD-3-Clause
"""The section names in release history and their Markdown headings."""

import re

SECTION_HEADINGS = {'Added': '\u2795 Added', 'Changed': '🔄 Changed', 'Fixed': '🐞 Fixed'}
LEGACY_SECTION_ORDER = ('Added', 'Fixed', 'Changed')
SECTION_NAMES = {
    **{name: name for name in SECTION_HEADINGS},
    **{heading: name for name, heading in SECTION_HEADINGS.items()},
}
MARKDOWN_HEADING = re.compile(r'^(#{1,6}[ \t]+)([^\r\n]+?)([ \t]*)(?=\r?$)', re.MULTILINE)


def section_name(heading: str) -> str:
    """Read a section name from a current or historical heading."""
    if heading not in SECTION_NAMES:
        raise ValueError(f'Unknown release note section {heading!r}')
    return SECTION_NAMES[heading]


def canonical_headings(notes: str) -> str:
    """Use emoji headings, preserving the rest of the notes for identity checks."""
    return MARKDOWN_HEADING.sub(
        lambda match: match[1] + SECTION_HEADINGS[section_name(match[2])] + match[3], notes
    )
