# SPDX-License-Identifier: BSD-3-Clause
# ruff: noqa: S101 - pytest tests
"""The docs links check on a made-up website, app and lesson records.

pixi run docs-links-test
"""

from __future__ import annotations

import json
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import docs_links

SITE = 'https://easydiffraction.org'


def write(root: Path, path: str, text: str) -> None:
    file = root / path
    file.parent.mkdir(parents=True, exist_ok=True)
    file.write_text(text, encoding='utf-8')


@pytest.fixture
def root(tmp_path: Path) -> Path:
    """A tree whose every link resolves."""
    write(tmp_path, 'website/surfaces/docs/index.md', '# Home\n')
    write(tmp_path, 'website/surfaces/docs/llms.txt', 'index\n')
    write(
        tmp_path,
        'website/surfaces/docs/physics/parameters.md',
        '# Parameters\n\n### Cell length a {#cell-length-a}\n',
    )
    write(tmp_path, 'website/surfaces/docs/physics/index.md', '# Physics\n')
    write(
        tmp_path,
        'website/surfaces/docs/application/analysis/index.md',
        '# Analysis\n\n## Inspect `scan` views\n\n```\n## Not a heading\n```\n\n'
        '<a id="raw-spot"></a>\n',
    )
    write(tmp_path, 'website/surfaces/docs/about/survey.md', '# Survey\n')
    write(
        tmp_path,
        'website/surfaces/docs/assets/reference/dictionary.json',
        json.dumps({'items': [{'uid': 'cell.length_a'}]}),
    )
    write(tmp_path, 'docs/user/lessons/sections.yml', "sections:\n- id: 1\n  lessons: ['1.1']\n")
    write(
        tmp_path,
        'docs/user/lessons/records/1.1.yml',
        "id: '1.1'\ninterfaces: [app, python]\nsteps:\n- id: step-01\n- id: step-02\n",
    )
    write(
        tmp_path,
        'data/assistant/research/catalog.json',
        json.dumps({
            'bundled': [
                {
                    'group': 'physics',
                    'root': 'website/surfaces/docs/physics',
                    'url': f'{SITE}/physics/{{page}}/',
                },
                {'group': 'other', 'root': 'docs', 'url': 'https://example.org/{file}'},
            ]
        }),
    )
    write(
        tmp_path,
        'app/src/app_info.hpp',
        'QString docsUrl() const { return QStringLiteral("https://easydiffraction.org/"); }\n',
    )
    write(
        tmp_path,
        'app/src/session.cpp',
        f'return QUrl(QStringLiteral("{SITE}/physics/parameters/#") + anchor);\n',
    )
    write(
        tmp_path,
        'app/qml/Home.qml',
        'onClicked: open(ApplicationInfo.docsUrl + "about/survey/")\n',
    )
    write(
        tmp_path,
        'app/tutorials/lessons/1.1.json',
        json.dumps({
            'text': f'See [the index]({SITE}/llms.txt). and '
            f'[step 2]({SITE}/python/tutorials/lessons/1.1/#step-02)'
        }),
    )
    write(
        tmp_path,
        'data/assistant/instructions.md',
        f'Read {SITE}/application/analysis/#inspect-scan-views, then '
        f'{SITE}/application/analysis/#raw-spot.\n',
    )
    write(
        tmp_path, 'core/src/report_html.cpp', f'return "{SITE}/physics/parameters/#" + anchor;\n'
    )
    write(tmp_path, 'core/src/online_fetch.cpp', '"https://data.easydiffraction.org"\n')
    return tmp_path


def test_a_tree_whose_links_resolve_has_no_misses(root: Path) -> None:
    misses, items, links = docs_links.check(root)
    assert misses == []
    assert items == 1
    # Written: docsUrl, session, report, survey, two in the lesson, two in the instructions; the
    # catalogue's
    # physics/ and physics/parameters/.
    assert links == 10
    assert f'{SITE}/physics/parameters/#cell-length-a' in docs_links.urls(root)
    assert f'{SITE}/about/survey/' in docs_links.urls(root)
    assert not any(url.endswith('#') for url in docs_links.urls(root))


def test_an_item_without_its_anchor_is_a_miss(root: Path) -> None:
    write(
        root,
        'website/surfaces/docs/assets/reference/dictionary.json',
        json.dumps({
            'items': [{'uid': 'cell.length_a'}, {'uid': 'instrument_profile.broad_gauss_u'}]
        }),
    )
    misses, items, _ = docs_links.check(root)
    assert items == 2
    assert misses == [
        (
            'dictionary item instrument_profile.broad_gauss_u: '
            'no #instrument-profile-broad-gauss-u on physics/parameters/'
        )
    ]


@pytest.mark.parametrize(
    ('link', 'miss'),
    [
        (f'{SITE}/physics/missing/', 'no page physics/missing/'),
        (
            f'{SITE}/application/analysis/#not-a-heading',
            'no #not-a-heading on application/analysis/',
        ),
        (
            f'{SITE}/python/tutorials/lessons/1.1/#step-03',
            'no #step-03 on python/tutorials/lessons/1.1/',
        ),
        (f'{SITE}/cli/tutorials/lessons/1.1/', 'no page cli/tutorials/lessons/1.1/'),
        (
            f'{SITE}/application/tutorials/lessons/9.9/',
            'no page application/tutorials/lessons/9.9/',
        ),
        (f'{SITE}/robots.txt', 'no page robots.txt'),
        (f'{SITE}/about/survey/#', 'an anchor built at run time off the parameters page'),
    ],
)
def test_a_link_without_its_page_or_anchor_is_a_miss(root: Path, link: str, miss: str) -> None:
    write(root, 'app/qml/Extra.qml', f'Qt.openUrlExternally("{link}")\n')
    misses, _, _ = docs_links.check(root)
    assert len(misses) == 1
    assert misses[0].startswith('app/qml/Extra.qml:1: ')
    assert misses[0].endswith(miss)


def test_a_docs_url_path_and_a_catalogue_page_are_checked(root: Path) -> None:
    write(root, 'app/qml/Bar.qml', 'property string u: ApplicationInfo.docsUrl + "about/gone/"\n')
    write(root, 'website/surfaces/docs/physics/profiles/index.md', '# Profiles\n')
    misses, _, links = docs_links.check(root)
    assert misses == [
        'app/qml/Bar.qml:1: https://easydiffraction.org/about/gone/: no page about/gone/'
    ]
    assert links == 12
    assert f'{SITE}/physics/profiles/' in docs_links.urls(root)


def test_the_lessons_download_address_stands_for_its_index(root: Path) -> None:
    write(root, 'core/src/online_fetch.cpp', f'source = "{SITE}/tutorials/lessons";\n')
    assert docs_links.check(root)[0] == []
    assert f'{SITE}/tutorials/lessons/index.json' in docs_links.urls(root)
    assert f'{SITE}/tutorials/lessons' not in docs_links.urls(root)
    write(root, 'core/src/online_fetch.cpp', f'source = "{SITE}/tutorials/courses";\n')
    assert docs_links.check(root)[0] == [
        f'core/src/online_fetch.cpp:1: {SITE}/tutorials/courses: no page tutorials/courses'
    ]


def test_the_lessons_folder_is_no_page_outside_the_fetch_code(root: Path) -> None:
    write(root, 'app/qml/Lessons.qml', f'"{SITE}/tutorials/lessons"\n')
    assert docs_links.check(root)[0] == [
        f'app/qml/Lessons.qml:1: {SITE}/tutorials/lessons: no page tutorials/lessons'
    ]


def test_the_tests_folder_and_other_hosts_are_not_read(root: Path) -> None:
    write(root, 'app/tests/ui.cpp', f'"{SITE}/nowhere/"\n')
    write(root, 'app/src/web.cpp', '"https://app.easydiffraction.org/nowhere/"\n')
    assert docs_links.check(root)[0] == []


def test_slugs_follow_python_markdown() -> None:
    assert docs_links.slug('Inspect `scan` views') == 'inspect-scan-views'
    assert docs_links.slug('Size & strain — [maps](x.md)') == 'size-strain-maps'
    assert docs_links.anchors('## Cell {#cell-own}\n') == {'cell-own'}
