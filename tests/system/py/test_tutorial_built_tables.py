"""Owner 947aa4bca: table/navigation agreement on real Zensical output."""

import json
import os
import re
import subprocess
import sys
from pathlib import Path
from urllib.parse import unquote, urljoin, urlparse

import pytest
import yaml
from bs4 import BeautifulSoup, SoupStrainer

from tests.fixtures.tutorial_cases.contract import ROOT, cases_for
from tests.fixtures.tutorial_cases.pipeline import stage
from tests.fixtures.tutorial_cases.presentation import RULES

LESSON = '3.3'
# An interface in a lesson's record, its name in the Open in column and its folder on the site.
OPEN_IN = [
    ('app', 'App', 'application'),
    ('python', 'Python', 'python'),
    ('cli', 'Command line', 'cli'),
]
NOTEBOOK = f'lesson-{LESSON}.ipynb'
SITE_URL = 'https://easydiffraction.org/dev/'
BUILD = """import json, pathlib, sys
root = pathlib.Path(sys.argv[1])
sys.path.insert(0, str(root / 'website'))
import build, render_lessons, render_tutorials, render_verification
from prepare_notebooks import setup_source
notebooks = root / 'build/lessons'
notebooks.mkdir(parents=True, exist_ok=True)
_, records = render_lessons.lp.load()
lesson = sys.argv[2]
name = f'lesson-{lesson}'
notebook = render_tutorials._lesson_notebook(
    render_lessons.lp.notebook(records[lesson], records), setup_source(name)
)
cells = [cell for cell in notebook['cells'] if cell['cell_type'] == 'code']
cells[-1]['outputs'] = json.loads(pathlib.Path(sys.argv[4]).read_text(encoding="utf-8"))
notebook['cells'][:0] = [
    {'cell_type': 'markdown', 'metadata': {}, 'source': [
        'A paragraph for the site typography comparison.\\n',
        '\\n',
        '[Documentation](https://easydiffraction.org/) for the site link colour comparison.',
    ]},
]
(notebooks / (name + '.ipynb')).write_text(json.dumps(notebook))
build.write_icon_templates()
render_lessons.write_lesson_lists()
build.LESSON_PAGES.update(render_lessons.render_lessons(notebooks, base_url=sys.argv[3]))
# The Physics page links the Verification pages, which every site build writes.
render_verification.render_verification(skip=True, base_url=sys.argv[3])
config = build._config_text(
    'surfaces', (root / 'website/surfaces/mkdocs.yml').read_text(), sys.argv[3]
)
(root / 'website/surfaces/tables-test.yml').write_text(config)
"""

REDIRECTS = """import pathlib, sys
sys.path.insert(0, 'website')
import build
build._write_redirects(pathlib.Path(sys.argv[1]), sys.argv[2])
"""


def build_site(root, outputs):
    environment = {
        **os.environ,
        'EDI_REQUIRE_RELEASED_LESSONS': '0',
        'PYTHONPATH': str(root / 'website'),
    }
    outputs_path = root / 'lesson-outputs.json'
    outputs_path.write_text(json.dumps(outputs), encoding='utf-8')
    preparation = subprocess.run(
        [sys.executable, '-c', BUILD, str(root), LESSON, SITE_URL, str(outputs_path)],
        cwd=root,
        capture_output=True,
        text=True,
        check=False,
        env=environment,
        timeout=30,
    )
    assert preparation.returncode == 0, (
        'Gate 3: the lesson renderer must prepare the site and its learning paths: '
        + preparation.stderr
    )
    result = subprocess.run(
        [
            sys.executable,
            '-m',
            'zensical',
            'build',
            '--strict',
            '-f',
            str(root / 'website/surfaces/tables-test.yml'),
        ],
        cwd=root / 'website/surfaces',
        env={**environment, 'NO_COLOR': '1'},
        capture_output=True,
        text=True,
        check=False,
        timeout=180,
    )
    (root / 'zensical.log').write_text(result.stdout + result.stderr)
    assert result.returncode == 0, (
        'Gate 3: the isolated real Zensical build must complete before checking built tables: '
        + result.stdout[-3000:]
        + result.stderr[-3000:]
    )
    site = root / 'website/surfaces/site'
    redirects = subprocess.run(
        [sys.executable, '-c', REDIRECTS, str(site), SITE_URL],
        cwd=root,
        capture_output=True,
        text=True,
        check=False,
        env=environment,
        timeout=25,
    )
    assert redirects.returncode == 0, (
        'Gate 3: built lesson redirects must resolve: ' + redirects.stderr
    )
    return site


@pytest.fixture(scope='module')
def built_site(tmp_path_factory):
    root = stage(tmp_path_factory.mktemp('built-tutorial-tables') / 'source')
    return build_site(root, [])


@pytest.fixture(scope='module')
def built_table_style(tmp_path_factory):
    from tests.fixtures.tutorial_cases.browser import observe_html  # noqa: PLC0415
    from tests.integration.py.test_tutorial_empty_project import api  # noqa: PLC0415

    project = api().Project.load(ROOT / 'tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project')
    project.report.html_offline = True
    project.analysis.calculate()
    outputs = [
        {'output_type': 'display_data', 'metadata': {}, 'data': {'text/html': view._repr_html_()}}
        for view in (project.display.parameters.free(), project.display.pattern())
    ]
    root = stage(tmp_path_factory.mktemp('built-tutorial-style') / 'source')
    page = build_site(root, outputs) / f'python/tutorials/lessons/{LESSON}/index.html'
    source = page.read_text().replace(
        '<head>', '<head><base href="' + page.parent.as_uri() + '/">', 1
    )
    result = observe_html(source, tmp_path_factory.mktemp('docs-table-style') / 'browser')
    assert result['docs']['frames'], (
        'Gate 9: typography is observed on a real built-page display table'
    )
    return result['docs']


@pytest.mark.live_examples('The documentation is built with the examples that ship.')
def test_built_display_tables_use_the_page_body_font(built_table_style):
    tables = built_table_style['frames']
    fonts = [font for table in tables for font in table['bodyText']]
    assert fonts and all(font == built_table_style['paragraph'] for font in fonts), (
        'Gate 9: table body text matches a Markdown paragraph family, weight, size and colour'
    )


@pytest.mark.live_examples('The documentation is built with the examples that ship.')
def test_built_chart_text_matches_the_markdown_paragraph_typography(built_table_style):
    values = built_table_style['chartText']
    assert values and all(value == built_table_style['paragraph'] for value in values), (
        'Gate 9: chart axes and tick text match the paragraph family, weight, size and colour'
    )


@pytest.mark.live_examples('The documentation is built with the examples that ship.')
def test_built_display_table_links_use_the_site_colour_without_visited_changes(built_table_style):
    links = [link for table in built_table_style['frames'] for link in table['links']]
    assert links and built_table_style['link'], (
        'Gate 9: the real table and page expose documentation links'
    )
    assert all(link['colour'] == built_table_style['link'] for link in links), (
        'Gate 9: display-table links use the built site link colour'
    )
    # Browsers conceal visited colours from getComputedStyle. Inspect the matching
    # authored :visited declarations too, resolving their colours in the same document.
    assert all(
        colour == built_table_style['link'] for link in links for colour in link['visited']
    ), 'Gate 9: no matching visited-link declaration changes the site link colour'


@pytest.mark.live_examples('The documentation is built with the examples that ship.')
def test_no_built_user_document_links_to_the_developer_site(built_site):
    wrong = []
    for page in built_site.rglob('*.html'):
        for link in BeautifulSoup(
            page.read_text(), 'html.parser', parse_only=SoupStrainer('a')
        ).select('a[href]'):
            address = urlparse(urljoin('https://enhantica.github.io/edi/', link['href']))
            if address.netloc == 'enhantica.github.io' and address.path.startswith('/edi/dev/'):
                wrong.append((page.relative_to(built_site).as_posix(), link['href']))
    assert not wrong, 'Gate 3/5: user documentation never sends users into dev docs: ' + repr(
        wrong
    )


@pytest.mark.live_examples('The documentation is built with the examples that ship.')
@pytest.mark.parametrize('case', cases_for('cli'))
def test_each_command_line_tutorial_is_a_local_user_page(case, built_site):
    lessons = ROOT / 'docs/user/lessons'
    successors = yaml.safe_load((lessons / 'case-successors.yml').read_text())['successors']
    successor = str(successors[case]['lesson'])
    record = yaml.safe_load((lessons / 'records' / f'{successor}.yml').read_text())
    folder = 'cli' if 'cli' in record['interfaces'] else 'application'
    route = f'{folder}/tutorials/lessons/{successor}/'
    old = built_site / 'cli/tutorials/cases' / case / 'index.html'
    soup = BeautifulSoup(old.read_text(), 'html.parser')
    assert soup.select_one('link[rel="canonical"]')['href'] == SITE_URL + route, (
        'Gate 5: the case address points to its recorded successor lesson on the user site'
    )
    lesson = BeautifulSoup((built_site / route / 'index.html').read_text(), 'html.parser')
    assert lesson.select_one('main h1') is not None, (
        'Gate 5: the successor URL renders the user lesson'
    )


@pytest.mark.live_examples('The documentation is built with the examples that ship.')
def test_built_colab_address_matches_the_published_lesson_download(built_site):
    page = built_site / f'python/tutorials/lessons/{LESSON}/index.html'
    soup = BeautifulSoup(page.read_text(), 'html.parser')
    links = soup.select('a[href]')
    colab = [link for link in links if 'Open in Google Colab' in link.get_text(' ', strip=True)]
    downloads = [link for link in links if 'Download Notebook' in link.get_text(' ', strip=True)]
    assert len(colab) == len(downloads) == 1, 'Gate 3: the built lesson has both notebook buttons'
    target = urlparse(urljoin(page.as_uri(), downloads[0]['href']))
    path = Path(unquote(target.path))
    expected = f'assets/tutorials/lessons/{NOTEBOOK}'
    assert target.scheme == 'file' and path == built_site / expected and path.is_file(), (
        'Gate 3: Download Notebook resolves to the rendered site lesson file'
    )
    address = urlparse(unquote(colab[0]['href']))
    assert address.netloc == 'colab.research.google.com' and address.path == (
        '/github/enhantica/edi-sites/blob/deploy-docs/dev/' + expected
    ), 'Gate 3: Colab opens the same notebook in the published site subfolder'
    notebook = json.loads(path.read_text(encoding='utf-8'))
    code_cells = [cell for cell in notebook['cells'] if cell['cell_type'] == 'code']
    assert code_cells, 'Gate 3: the published notebook contains executable lesson code'
    install = code_cells[0]
    assert 'hide-in-docs' in install['metadata']['tags'] and "find_spec('edi')" in ''.join(
        install['source']
    ), 'Gate 3: the preview notebook retains the hidden source-build setup cell'
    assert "find_spec('edi')" not in soup.get_text(), (
        'Gate 3: the hidden source setup is omitted from the rendered lesson'
    )
    record = yaml.safe_load((ROOT / f'docs/user/lessons/records/{LESSON}.yml').read_text())
    codes = [''.join(cell['source']).strip() for cell in code_cells]
    authored = [step['python'].strip() for step in record['steps'] if step.get('python')]
    assert authored and codes[1:] == ['import easydiffraction as edi', *authored], (
        'Gate 3: the published notebook preserves the ordered authored lesson code'
    )


def label(item):
    node = item.find(['label', 'a'], recursive=False)
    if node is None:
        container = item.find('div', class_='md-nav__container', recursive=False)
        node = container.find('a', recursive=False) if container is not None else None
    if node is None:
        return ''
    text = node.select_one('.md-ellipsis')
    return (text if text is not None else node).get_text(' ', strip=True)


def children(item):
    navigation = item.find('nav', recursive=False)
    listing = navigation.find('ul', recursive=False) if navigation is not None else None
    return listing.find_all('li', recursive=False) if listing is not None else []


def lesson_ids(links):
    return [
        match.group(1)
        for link in links
        if (match := re.search(r'(?:^|/)lessons/([0-9.]+)/?$', link['href']))
    ]


def assert_built_order(page, interface):
    soup = BeautifulSoup(page, 'html.parser')
    table = soup.select_one('[data-example-catalogue] table')
    assert table is not None, 'Gate 3: the built overview contains the lesson table'
    table_ids = lesson_ids(table.select('tbody tr > td:first-child a[href]'))
    nav = soup.select_one('.md-nav--primary')
    assert nav is not None, 'Gate 3: the built page contains native site navigation'
    interfaces = [item for item in nav.find_all('li') if label(item) == interface]
    assert len(interfaces) == 1, 'Gate 3: the built navigation names the selected interface once'
    tutorials = [item for item in children(interfaces[0]) if label(item) == 'Tutorials']
    assert len(tutorials) == 1, 'Gate 3: the interface contains one Tutorials section'
    groups = [item for item in children(tutorials[0]) if label(item) == 'Learning path']
    assert len(groups) == 1, 'Gate 3: the Tutorials section contains one Learning path'
    nav_ids = lesson_ids(groups[0].select('a[href]'))
    assert table_ids and table_ids == nav_ids and len(nav_ids) == len(set(nav_ids)), (
        'Gate 3: the built table and navigation list each lesson once and in the same order'
    )


def lessons_offered(interface):
    """The lessons of an interface (None: all) in order, read from their own sources."""
    lessons = ROOT / 'docs/user/lessons'
    sections = yaml.safe_load((lessons / 'sections.yml').read_text(encoding='utf-8'))['sections']
    ordered = [str(lesson) for section in sections for lesson in section['lessons']]
    assert sorted(ordered) == sorted(path.stem for path in (lessons / 'records').glob('*.yml')), (
        'Gate 3: every written lesson belongs to one section of the learning path'
    )
    return [
        lesson
        for lesson in ordered
        if interface is None
        or interface
        in yaml.safe_load((lessons / f'records/{lesson}.yml').read_text(encoding='utf-8'))[
            'interfaces'
        ]
    ]


def assert_lists_lessons(page, expected):
    soup = BeautifulSoup(page, 'html.parser')
    table = soup.select_one('[data-example-catalogue] table')
    assert table is not None, 'Gate 3: each Tutorials overview contains its lesson table'
    listed = lesson_ids(table.select('tbody tr > td:first-child a[href]'))
    assert expected and listed == expected, (
        'Gate 3: the lesson table lists every lesson of its interface once, in order; '
        f'missing: {sorted(set(expected) - set(listed))}'
    )


def assert_opens_in(page, folder, declared):
    """Each row links its lesson's page in the interfaces `declared` for it, and in no other."""
    table = BeautifulSoup(page, 'html.parser').select_one('[data-example-catalogue] table')
    assert table is not None, 'Gate 3: each Tutorials overview contains its lesson table'
    wrong = {}
    for row in table.select('tbody tr'):
        [lesson] = lesson_ids(row.select('td:first-child a[href]'))
        actual = [
            (
                link.get_text(' ', strip=True),
                urlparse(urljoin(f'/{folder}/tutorials/', link['href'])).path,
            )
            for link in row.select('td:nth-child(3) a[href]')
        ]
        expected = [
            (label, f'/{place}/tutorials/lessons/{lesson}/')
            for name, label, place in OPEN_IN
            if name in declared[lesson]
        ]
        if actual != expected:
            wrong[lesson] = actual
    assert not wrong, f'Gate 3: Open in links each interface of a lesson and no other: {wrong}'


def assert_lesson_columns(page):
    soup = BeautifulSoup(page, 'html.parser')
    table = soup.select_one('[data-example-catalogue] table')
    assert table is not None, 'Gate 3: each interface overview contains its lesson table'
    headers = [cell.get_text(' ', strip=True) for cell in table.select('thead th')]
    assert headers == ['Lesson', 'Level', 'Open in', 'Topic'], (
        'Gate 3: the learning path lists one explicit Open in column'
    )
    rows = table.select('tbody tr')
    assert rows and all(
        len(row.find_all('td', recursive=False)) == len(headers) and row.select_one('td a[href]')
        for row in rows
    ), 'Gate 3: each lesson has one linked title and cells matching the declared columns'


@pytest.mark.live_examples('The documentation is built with the examples that ship.')
@pytest.mark.parametrize(
    ('interface', 'folder'), [tuple(item[:2]) for item in RULES['interfaces']]
)
def test_built_tutorial_table_section_order_matches_its_navigation(interface, folder, built_site):
    assert_built_order((built_site / folder / 'tutorials/index.html').read_text(), interface)


@pytest.mark.live_examples('The documentation is built with the examples that ship.')
@pytest.mark.parametrize('folder', ['application', 'python', 'cli'])
def test_built_interface_overview_lists_each_lesson_with_one_open_in_column(folder, built_site):
    assert_lesson_columns((built_site / folder / 'tutorials/index.html').read_text())


@pytest.mark.live_examples('The documentation is built with the examples that ship.')
@pytest.mark.parametrize(
    ('folder', 'interface'),
    [('user-guide', None), ('application', 'app'), ('python', 'python'), ('cli', 'cli')],
)
def test_built_lesson_table_lists_every_lesson_of_its_interface(folder, interface, built_site):
    assert_lists_lessons(
        (built_site / folder / 'tutorials/index.html').read_text(), lessons_offered(interface)
    )


@pytest.mark.live_examples('The documentation is built with the examples that ship.')
@pytest.mark.parametrize('folder', ['user-guide', 'application', 'python', 'cli'])
def test_built_lesson_table_opens_each_lesson_in_its_declared_interfaces(folder, built_site):
    records = (ROOT / 'docs/user/lessons/records').glob('*.yml')
    assert_opens_in(
        (built_site / folder / 'tutorials/index.html').read_text(),
        folder,
        {
            path.stem: yaml.safe_load(path.read_text(encoding='utf-8'))['interfaces']
            for path in records
        },
    )


def control_page():
    links = [f'<a href="/lessons/{lesson}/">{lesson}</a>' for lesson in ('3.1', '3.3')]
    nav = (
        '<nav class="md-nav--primary"><ul><li><label>Python</label><nav><ul><li>'
        '<label>Tutorials</label><nav><ul><li><label>Learning path</label>'
        + ''.join(links)
        + '</li></ul></nav></li></ul></nav></li></ul></nav>'
    )
    rows = ''.join(f'<tr><td>{link}</td><td></td><td></td><td></td></tr>' for link in links)
    return (
        nav + '<div data-example-catalogue><table><thead><tr>'
        '<th>Lesson</th><th>Level</th><th>Open in</th><th>Topic</th>'
        '</tr></thead><tbody>' + rows + '</tbody></table></div>'
    )


def test_lesson_table_observer_refuses_a_lesson_left_out_of_table_and_navigation():
    good = control_page()
    assert_lists_lessons(good, ['3.1', '3.3'])
    soup = BeautifulSoup(good, 'html.parser')
    for link in soup.select('a[href="/lessons/3.3/"]'):
        (link.find_parent('tr') or link).decompose()
    # Table and navigation still agree with each other here.
    assert_built_order(str(soup), 'Python')
    with pytest.raises(AssertionError, match=r"missing: \['3\.3'\]"):
        assert_lists_lessons(str(soup), ['3.1', '3.3'])


def test_open_in_observer_refuses_a_missing_and_an_undeclared_interface():
    page = (
        '<div data-example-catalogue><table><tbody><tr><td><a href="lessons/3.3/">3.3</a></td>'
        '<td>Beginner</td><td><a href="lessons/3.3/">Python</a> '
        '<a href="../../cli/tutorials/lessons/3.3/">Command line</a></td><td>Fit</td></tr>'
        '</tbody></table></div>'
    )
    assert_opens_in(page, 'python', {'3.3': ['python', 'cli']})
    for declared in (['app', 'python', 'cli'], ['python']):
        with pytest.raises(AssertionError, match=r'Open in links each interface'):
            assert_opens_in(page, 'python', {'3.3': declared})


@pytest.mark.parametrize('escape', ['table-order', 'nav-order', 'interface-column'])
def test_built_html_observers_refuse_order_drift_and_duplicate_interface_columns(escape):
    good = control_page()
    assert_built_order(good, 'Python')
    assert_lesson_columns(good)
    soup = BeautifulSoup(good, 'html.parser')
    if escape == 'table-order':
        rows = soup.select('tbody tr')
        rows[0].insert_before(rows[-1])
    elif escape == 'nav-order':
        links = soup.select('nav a')
        links[0].insert_before(links[-1])
    else:
        soup.select_one('thead tr').append(soup.new_tag('th'))
    if escape == 'interface-column':
        with pytest.raises(AssertionError, match='Gate 3:'):
            assert_lesson_columns(str(soup))
    else:
        with pytest.raises(AssertionError, match='Gate 3:'):
            assert_built_order(str(soup), 'Python')
