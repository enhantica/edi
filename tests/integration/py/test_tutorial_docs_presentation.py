"""Owner records 7836b4a78, e1f08e42b and 9a3e5e7bc at native docs seams."""

import copy
import importlib
import json
import re

import pytest
import yaml
from bs4 import BeautifulSoup

from tests.fixtures.tutorial_cases.contract import (
    ROOT,
    cases_for,
    read_records,
)
from tests.fixtures.tutorial_cases.presentation import (
    assert_overview_tag,
    assert_tag_cell,
    chips,
    notebook,
    text,
)
from tests.fixtures.tutorial_cases.update_builtin_inventory import TOURS
from tests.integration.py.test_tutorial_notebook_contract import record_for


def site_module(name, monkeypatch):
    monkeypatch.syspath_prepend(str(ROOT / 'website'))
    return importlib.import_module(name)


@pytest.mark.parametrize('case', cases_for('python'))
def test_native_page_has_docs_buttons_and_the_one_visible_notebook_tag_cell(
    case, tmp_path, monkeypatch
):
    record = record_for(case)
    document = copy.deepcopy(notebook(case))
    tags = [cell for cell in document['cells'] if chips(text(cell))]
    assert len(tags) == 1, 'Gate 3: each source notebook has one tags cell to publish'
    assert_tag_cell(tags[0], record)
    # No scientific output claim: this probe checks the conversion seam only.
    for cell in document['cells']:
        if cell['cell_type'] == 'code':
            cell['outputs'] = []
    renderer = site_module('render_notebook_pages', monkeypatch)
    source, title = renderer.page(
        document,
        record,
        'notebooks/' + case + '.ipynb',
        renderer._Views(tmp_path / 'views', 'views/'),
    )
    assert title == record['title'], 'Gate 3: native docs keep the complete unique case title'
    headings = list(re.finditer(r'^# (.+)$', source, re.MULTILINE))
    assert len(headings) == 1 and headings[0][1] == record['title'], (
        'Gate 3: native docs have exactly the case H1'
    )
    for label, icon in [
        ('Open in Google Colab', ':simple-googlecolab:'),
        ('Download Notebook', ':fa5-download:'),
    ]:
        assert source.count(label) == 1 and icon in source[: headings[0].start()], (
            'Gate 3: each button has its icon and belongs to docs chrome above the title'
        )
    tag_source = text(tags[0]).strip()
    assert source.count(tag_source) == 1 and source.index(tag_source) > headings[0].start(), (
        'Gate 3: docs publish the same one visible notebook tags cell under the title'
    )
    assert not chips(source.replace(tag_source, '')), (
        'Gate 3: native docs never add a second page-header tags line'
    )


LESSONS = ROOT / 'docs/user/lessons'
INTERFACES = {'application': 'app', 'python': 'python', 'cli': 'cli'}


def authored_lessons():
    sections = yaml.safe_load((LESSONS / 'sections.yml').read_text())['sections']
    return {
        f'{section["id"]}. {section["title"]}': [
            yaml.safe_load((LESSONS / 'records' / f'{lesson}.yml').read_text())
            for lesson in section['lessons']
        ]
        for section in sections
    }


def projection(sections, interface):
    return {
        section: selected
        for section, records in sections.items()
        if (selected := [r for r in records if interface is None or interface in r['interfaces']])
    }


@pytest.fixture
def generated_tables(tmp_path, monkeypatch):
    renderer = site_module('render_lessons', monkeypatch)
    for folder in ['user-guide', *INTERFACES]:
        path = f'{folder}/tutorials/index.md'
        target = tmp_path / path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text((renderer.DOCS / path).read_text())
    monkeypatch.setattr(renderer, 'DOCS', tmp_path)
    entries = renderer.render_lessons(tmp_path / 'notebooks', skip=True)
    renderer.write_lesson_lists()
    return tmp_path, entries


@pytest.mark.parametrize('interface', ['user-guide', 'application', 'python', 'cli'])
def test_overview_has_one_sectioned_table_with_record_tags_and_accessible_links(
    interface, generated_tables
):
    folder, _ = generated_tables
    index = folder / interface / 'tutorials/index.md'
    [_, payload, _] = re.split(r'<!-- /?lesson-list -->', index.read_text())
    expected = projection(authored_lessons(), INTERFACES.get(interface))
    sections = dict(re.findall(r'^## (.+)\n((?:(?!^## ).|\n)*)', payload, re.MULTILINE))
    tours = sections.pop('App tours', None)
    assert list(sections) == list(expected), (
        'The numbered overview sections follow the independent learning-path order'
    )
    if interface in {'application', 'user-guide'}:
        assert tours is not None, 'The all-interface and App overviews include the three tours'
        assert re.findall(r'\[([^]]+)\]\(', tours) == list(TOURS.values()), (
            'The overview names each approved tour exactly once and in order'
        )
    else:
        assert tours is None, 'App tours belong to the App and combined overviews'
    for name, records in expected.items():
        lines = [line for line in sections[name].splitlines() if line.startswith('- ')]
        assert len(lines) == len(records), 'Each selected lesson gets exactly one numbered row'
        for line, record in zip(lines, records, strict=True):
            title = f'{record["id"]}. {record["title"]}'
            assert title in line and record['level'] in line, (
                'Each numbered row publishes its authored title and level'
            )
            selected = (
                record['interfaces'] if interface == 'user-guide' else [INTERFACES[interface]]
            )
            expected_paths = {
                folder / name / 'tutorials/lessons' / f'{record["id"]}.md'
                for name, key in INTERFACES.items()
                if key in selected
            }
            actual = [
                (index.parent / href).resolve() for href in re.findall(r'\]\(([^)]+)\)', line)
            ]
            assert len(actual) == len(expected_paths) and set(actual) == expected_paths, (
                'Each lesson offers one accessible link per declared interface'
            )
            assert all(path.is_file() for path in actual), 'Every listed lesson link resolves'


@pytest.mark.parametrize('interface', ['Application', 'Python', 'Command line'])
def test_built_navigation_groups_short_titles_under_the_five_iconed_sections(
    interface, generated_tables, monkeypatch
):
    _, entries = generated_tables
    builder = site_module('build', monkeypatch)
    monkeypatch.setattr(builder, 'LESSON_PAGES', entries)
    config = builder._config_text(
        'surfaces', (ROOT / 'website/surfaces/mkdocs.yml').read_text(), None
    )
    document = yaml.load(config, Loader=yaml.BaseLoader)
    [groups] = [
        item[interface] for item in document['nav'] if isinstance(item, dict) and interface in item
    ]
    [tutorials] = [
        item['Tutorials'] for item in groups if isinstance(item, dict) and 'Tutorials' in item
    ]
    [path] = [
        item['Learning path']
        for item in tutorials
        if isinstance(item, dict) and 'Learning path' in item
    ]
    folder = {'Application': 'application', 'Python': 'python', 'Command line': 'cli'}[interface]
    assert path[0] == f'{folder}/tutorials/lessons/index.md', (
        'Native navigation starts with its actual learning-path index'
    )
    expected = projection(authored_lessons(), INTERFACES[folder])
    if folder == 'application':
        assert list(path[1]) == ['App tours'], 'App navigation gives the tours their own group'
        assert [next(iter(row)) for row in path[1]['App tours']] == list(TOURS.values()), (
            'App navigation retains the three approved tour titles in order'
        )
    groups = path[2:] if folder == 'application' else path[1:]
    assert [next(iter(group)) for group in groups] == list(expected), (
        'The built navigation follows the numbered lesson section order'
    )
    for group, (section, records) in zip(groups, expected.items(), strict=True):
        assert group[section] == [
            {f'{r["id"]}. {r["title"]}': f'{folder}/tutorials/lessons/{r["id"]}.md'}
            for r in records
        ], 'Numbered navigation keeps the complete authored title and destination for every lesson'


@pytest.mark.parametrize('damage', ['label', 'glyph', 'missing-icon', 'visible-icon', 'token'])
def test_overview_tag_observer_refuses_changed_content_or_accessibility(damage):
    record = read_records()[0]
    tag = next(item for item in record['tags'] if item['facet'] == 'purpose')
    registry = json.loads((ROOT / 'app/examples/tags.json').read_text())
    definition = registry['tags'][tag['facet']][tag['value']]
    chip = BeautifulSoup(
        '<a class="ed-tag" data-ed-tag="purpose" data-ed-token="'
        + tag['value']
        + '"><span class="ed-reference-icon" aria-hidden="true">'
        + definition['glyph']
        + '</span>'
        + tag['label']
        + '</a>',
        'html.parser',
    ).a
    assert_overview_tag(chip, tag)
    if damage == 'label':
        chip.contents[-1].replace_with('Another label')
    elif damage == 'token':
        chip['data-ed-token'] = 'unknown'
    elif damage == 'missing-icon':
        chip.span.decompose()
    elif damage == 'visible-icon':
        del chip.span['aria-hidden']
    else:
        chip.span.string = 'X'
    with pytest.raises(AssertionError):
        assert_overview_tag(chip, tag)
