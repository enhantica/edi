# SPDX-License-Identifier: BSD-3-Clause
"""MkDocs hook: the fit methods on the Examples page as the app's chips, with a filter.

The page's tables name each example's fit methods in words, separated by commas, which
`tools/checks/example_catalogue.py` compares with the projects. Here each word becomes the chip
the app draws, with its label, meaning and colours from `app/examples/tags.json` (edi ADR-0031).
"""

from __future__ import annotations

import html
import json
from pathlib import Path
from typing import TYPE_CHECKING

from mkdocs.exceptions import PluginError

if TYPE_CHECKING:
    from mkdocs.config.defaults import MkDocsConfig
    from mkdocs.structure.files import Files
    from mkdocs.structure.pages import Page

ROOT = Path(__file__).resolve().parents[2]
PAGE = 'user/cli/index.md'
FAMILY = 'calculation'
COLUMN = 'fit method'
MARKER = '<!-- fit-method-filter -->'


def chip(token: str, entry: dict, tone: dict) -> str:
    """One chip: the family's default tinted, the others outlined, as the app draws them."""
    outlined = '' if entry.get('default') else ' ed-tag--outlined'
    return (
        f'<span class="ed-tag{outlined}" data-ed-tag="{FAMILY}" data-ed-token="{token}" '
        f'style="--ed-tag-light:{tone["light"]};--ed-tag-dark:{tone["dark"]}" '
        f'title="{html.escape(entry["meaning"], quote=True)}">{html.escape(entry["label"])}</span>'
    )


def with_chips(markdown: str, registry: dict) -> str:
    """The page with its fit methods as chips and the filter at its marker."""
    methods = registry['tags'][FAMILY]
    by_label = {entry['label']: token for token, entry in methods.items()}
    counts = dict.fromkeys(methods, 0)
    lines = markdown.split('\n')
    examples = 0
    column = None
    for number, line in enumerate(lines):
        if not line.startswith('|'):
            column = None
            continue
        cells = [cell.strip() for cell in line.split('|')[1:-1]]
        if COLUMN in cells:
            column = cells.index(COLUMN)
        elif column is not None and set(cells[column]) != {'-'}:
            chips = []
            for label in cells[column].split(', '):
                token = by_label.get(label)
                if token is None:
                    raise PluginError(f'{PAGE}: {label!r} is no fit method of tags.json')
                counts[token] += 1
                tone = registry['tones'][methods[token]['tone']]
                chips.append(chip(token, methods[token], tone))
            examples += 1
            cells[column] = ' '.join(chips)
            lines[number] = f'| {" | ".join(cells)} |'
    if MARKER not in lines or not all(counts.values()):
        raise PluginError(f'{PAGE}: needs {MARKER} and an example of every fit method')
    options = ''.join(
        f'<option value="{token}">{html.escape(entry["label"])} ({counts[token]})</option>'
        for token, entry in methods.items()
    )
    lines[lines.index(MARKER)] = (
        f'<p><select class="ed-tag-filter" data-example-filter="{FAMILY}" '
        f'aria-label="Fit method"><option value="">All fit methods ({examples})'
        f'</option>{options}</select></p>'
    )
    return '\n'.join(lines)


def on_page_markdown(markdown: str, page: Page, config: MkDocsConfig, files: Files) -> str:  # noqa: ARG001 - MkDocs' signature
    if page.file.src_uri != PAGE:
        return markdown
    registry = json.loads((ROOT / 'app/examples/tags.json').read_text(encoding='utf-8'))
    return with_chips(markdown, registry)
