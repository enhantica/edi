"""The portrait menu renders the same leading icons as the landscape tabs."""

import json
from pathlib import Path

import pytest
import yaml
from bs4 import BeautifulSoup
from jinja2 import Environment, FileSystemLoader, select_autoescape

ROOT = Path(__file__).resolve().parents[3]
SITE = ROOT / 'website/surfaces'
GLYPHS = json.loads((ROOT / 'tests/fixtures/icon_set/reference.json').read_text(encoding='utf-8'))[
    'glyphs'
]
SECTION_GLYPHS = {
    'Home': 'home',
    'Physics': 'atom-sites',
    'About': 'info',
    'Application': 'graphics',
}


@pytest.fixture
def navigation_templates():
    config = yaml.load((SITE / 'mkdocs.yml').read_text(), Loader=yaml.BaseLoader)
    env = Environment(
        loader=FileSystemLoader(SITE / 'overrides'),
        autoescape=select_autoescape(['html', 'svg']),
    )
    env.filters['url'] = str
    env.globals.update(config=config, features=config['theme']['features'])
    return (
        env.get_template('partials/nav-item.html').module.render,
        env.get_template('partials/tabs-item.html').module.render,
    )


def section_label(link):
    return ''.join(
        part.strip()
        for part in link.strings
        if part.find_parent(attrs={'aria-hidden': 'true'}) is None
    )


def leading_icon(link, container):
    icons = link.select(f'{container}[aria-hidden="true"] svg')
    assert len(icons) == 1 and icons == link.select('svg'), (
        'Each navigation link must have exactly one decorative leading icon'
    )
    (icon,) = icons
    return (
        [path['d'] for path in icon.select('path[d]')],
        [(glyph.get_text(), set(glyph.get('class', []))) for glyph in icon.select('text')],
    )


def expected_icon(title):
    if title == 'User guide':
        asset = SITE / 'overrides/.icons/fa5/book-open.svg'
        book = BeautifulSoup(asset.read_text(encoding='utf-8'), 'html.parser')
        paths = [path['d'] for path in book.select('svg path[d]')]
        assert paths, 'The User guide reference must contain its book outline'
        return paths, []
    codepoint = GLYPHS[SECTION_GLYPHS[title]]
    return [], [(chr(codepoint), {'ed-font-glyph', 'ed-icon', 'ed-solid'})]


@pytest.mark.parametrize(
    ('title', 'route', 'has_sections'),
    [
        ('Home', '/', False),
        ('User guide', '/user-guide/', True),
        ('Physics', '/physics/', True),
        ('About', '/about/', True),
        ('Application', '/application/', True),
    ],
)
def test_section_icon_is_present_in_portrait_menu(
    navigation_templates, title, route, has_sections
):
    portrait, landscape = navigation_templates
    section = {'title': title, 'url': route, 'children': [], 'active': False}
    if has_sections:
        section['children'] = [
            {**section, 'title': '', 'is_index': True},
            {**section, 'title': 'Details', 'url': route + 'detail/'},
        ]
    landscape_markup = BeautifulSoup(landscape(section), 'html.parser')
    tab = landscape_markup.select_one('.md-tabs__link')
    assert tab and section_label(tab) == title and tab.get('href') == route, (
        'The wide navigation tab must provide the section label and destination'
    )
    portrait_markup = BeautifulSoup(portrait(section, 'nav_1', 1, None), 'html.parser')
    link = portrait_markup.select_one('.md-nav__item a.md-nav__link')
    assert link and section_label(link) == title and link.get('href') == route, (
        'The portrait navigation entry must retain the matching section label and target'
    )
    expected = expected_icon(title)
    assert leading_icon(tab, '.ed-interface-icons') == expected, (
        f'The wide navigation tab for {title} must render its expected leading icon'
    )
    assert leading_icon(link, '.ed-nav-leading-icon') == expected, (
        f'The portrait navigation entry for {title} must render the same leading icon as its tab'
    )
