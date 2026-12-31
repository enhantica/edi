# SPDX-License-Identifier: BSD-3-Clause
"""The site's What's new page: releases only, in version order, one list item per change."""

import importlib.util
from pathlib import Path

import pytest


def load(path):
    source = Path(__file__).resolve().parents[3] / path
    spec = importlib.util.spec_from_file_location(source.stem, source)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


RENDER = load('website/render_release_notes.py')
CHECK = load('website/check_changelog.py')
BOTH = '`desktop` `web` <!-- interfaces: desktop,web -->'


def release(version, published, *, preview=False, draft=False, body=None):
    return {
        'tag_name': f'v{version}',
        'draft': draft,
        'prerelease': preview,
        'published_at': f'{published}T12:00:00Z',
        'html_url': f'https://github.com/enhantica/edi/releases/tag/v{version}',
        'body': body
        or f'## 🐞 Fixed\n- First change. {BOTH}\n- Second. `py` <!-- interfaces: python -->\n',
    }


# The previews were published in the reverse of their version order, and the old release last.
PAGES = [
    [
        release('26.18.1', '2026-12-12', preview=True),
        release('26.18.2', '2026-12-11', preview=True),
        release('26.20', '2026-12-17', draft=True),
        release('26.9', '2026-12-16'),
        release('26.19', '2026-12-15'),
    ],
    [release('2026.11.31', '2026-12-18')],
]


def page_html(versions, *, chips=(2, 1), loose=False):
    sections = []
    for version in versions:
        items = ''.join(
            '<li>Change' + '<strong class="ed-release-interface">x</strong>' * count + '</li>'
            for count in chips
        )
        text = '<p><strong class="ed-release-interface">x</strong></p>' if loose else ''
        sections.append(
            f'<h2 id="v"><a href="https://github.com/enhantica/edi/releases/tag/v{version}">'
            f'v{version}</a></h2>{text}<ul>{items}</ul>'
        )
    return '<ul><li>Legend <strong class="ed-release-interface">x</strong></li></ul>' + ''.join(
        sections
    )


def test_releases_only_in_version_order():
    page = RENDER.render(PAGES)
    titles = [line.split(' · ')[0] for line in page.splitlines() if line.startswith('## [')]
    assert titles == ['## [v26.19', '## [v26.9', '## [v2026.11.31']
    assert 'preview' not in page
    assert '[26.19](changelog.md)' in RENDER.latest_release(PAGES)


def test_a_list_follows_its_section_name_after_a_blank_line():
    lines = RENDER.render(PAGES).splitlines()
    names = [i for i, line in enumerate(lines) if line.endswith('</span> Fixed**')]
    assert len(names) == 3
    assert all(not lines[i + 1] and lines[i + 2].startswith('- First change.') for i in names)


def test_a_section_written_by_hand_is_shown_by_name():
    body = f'## 🐞 Fixed\n\n- A change. {BOTH}\n\n### Known problem\n- A problem to avoid.\n'
    page = RENDER.render([[release('26.20', '2026-12-17', body=body)]])
    assert '\n\n**Known problem**\n\n- A problem to avoid.' in page


@pytest.mark.parametrize(
    ('html', 'expected'),
    [
        (page_html(['26.19', '26.9', '2026.11.31']), None),
        (page_html(['26.19', '26.18.2', '26.9', '2026.11.31']), '26.18.2 is a preview or a draft'),
        (page_html(['26.20', '26.19', '26.9', '2026.11.31']), '26.20 is a preview or a draft'),
        (page_html(['26.9', '26.19', '2026.11.31']), '26.19 is listed below 26.9'),
        (page_html(['2026.11.31', '26.19', '26.9']), '26.19 is listed below 2026.11.31'),
        (page_html(['26.19', '2026.11.31']), '26.9 is missing'),
        (page_html(['26.19', '26.9', '2026.11.31'], chips=(3,)), '1 list items for 2 changes'),
        (page_html(['26.19', '26.9', '2026.11.31'], chips=(1, 2)), 'without its own labels'),
        (page_html(['26.19', '26.9', '2026.11.31'], loose=True), 'outside a list item'),
    ],
)
def test_the_built_page_is_checked(html, expected):
    found = CHECK.problems(html, PAGES)
    if expected is None:
        assert found == []
    else:
        assert any(expected in line for line in found), found
