"""Owner 9eedd683b: folded walkthroughs leave Tutorials and keep working old URLs."""

import importlib.util
import json
import re
from urllib.parse import urljoin, urlsplit

import pytest
import yaml
from bs4 import BeautifulSoup

from tests.fixtures.tutorial_cases.contract import ROOT

RETIRED = {
    'application/first-fit/': 'application/tutorials/',
    'application/scans/': 'application/tutorials/',
    'python/tutorials/example-fit/': 'python/tutorials/',
    'cli/tutorials/example-fit/': 'cli/tutorials/',
}


def walk(value):
    if isinstance(value, dict):
        for key, child in value.items():
            yield key
            yield from walk(child)
    elif isinstance(value, list):
        for child in value:
            yield from walk(child)
    elif isinstance(value, str):
        yield value


@pytest.mark.parametrize('interface', ['Application', 'Python', 'Command line'])
def test_folded_walkthrough_entries_are_gone_from_each_tutorials_section(interface):
    navigation = yaml.load(
        (ROOT / 'website/surfaces/mkdocs.yml').read_text(), Loader=yaml.BaseLoader
    )['nav']
    sections = [
        item[interface] for item in navigation if isinstance(item, dict) and interface in item
    ]
    assert len(sections) == 1, 'Gate 3: every interface has exactly one docs navigation section'
    tutorials = [
        item['Tutorials'] for item in sections[0] if isinstance(item, dict) and 'Tutorials' in item
    ]
    assert len(tutorials) == 1, 'Gate 3: each interface has one Tutorials section'
    entries = list(walk(tutorials[0]))
    assert not {'Example fit', 'Work with a scan'} & set(entries), (
        'Gate 3: Example fit and Work with a scan leave every Tutorials section'
    )
    assert not any(value.removesuffix('.md').strip('/') + '/' in RETIRED for value in entries), (
        'Gate 3: renaming a legacy navigation label cannot leave its retired URL in Tutorials'
    )


def redirect_target(mapping, old):
    seen = set()
    current = old
    while current in mapping:
        assert current not in seen, 'Gate 3: old tutorial URLs redirect without a cycle'
        seen.add(current)
        current = mapping[current]
    assert seen, 'Gate 3: every retired walkthrough URL has an explicit redirect: ' + old
    assert current.startswith(RETIRED[old]) and current != RETIRED[old], (
        'Gate 3: a retired walkthrough leads to a case tutorial on the same interface'
    )
    return current


@pytest.mark.parametrize('old', RETIRED)
def test_old_walkthrough_urls_generate_real_redirects_to_case_tutorials(
    old, tmp_path, monkeypatch
):
    from tests.integration.py.test_tutorial_docs_presentation import (  # noqa: PLC0415
        INTERFACES,
        authored_lessons,
    )

    routes = {
        'application/first-fit/': 'application/tutorials/lessons/2.4/',
        'application/scans/': 'application/tutorials/lessons/6.7/',
        'python/tutorials/example-fit/': 'python/tutorials/lessons/3.3/',
        'cli/tutorials/example-fit/': 'cli/tutorials/lessons/3.3/',
    }
    mapping = json.loads((ROOT / 'website/redirects.json').read_text())
    for new in mapping.values():
        if '/tutorials/cases/' in new:
            continue
        path = tmp_path / new / 'index.html'
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(
            '<title>Page moved - EasyDiffraction</title>' if new in mapping else '<h1>Guide</h1>'
        )
    for route, source in (
        ('application/analysis', 'application/analysis/index.md'),
        ('physics/parameters', 'physics/parameters.md'),
    ):
        markdown = (ROOT / 'website/surfaces/docs' / source).read_text()
        anchors = re.findall(r'\{#([\w-]+)\}', markdown)
        anchors += [
            heading.lower().replace(' ', '-')
            for heading in re.findall(r'^## ([A-Za-z ]+)$', markdown, re.MULTILINE)
        ]
        guide = tmp_path / route / 'index.html'
        guide.parent.mkdir(parents=True, exist_ok=True)
        guide.write_text(''.join(f'<h2 id="{anchor}"></h2>' for anchor in anchors))
    for records in authored_lessons().values():
        for record in records:
            for folder, interface in INTERFACES.items():
                if interface not in record['interfaces']:
                    continue
                path = tmp_path / folder / 'tutorials/lessons' / record['id'] / 'index.html'
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(
                    ''.join(f'<h2 id="{step["id"]}"></h2>' for step in record['steps'])
                )
    monkeypatch.syspath_prepend(str(ROOT / 'website'))
    spec = importlib.util.spec_from_file_location(
        'tutorial_redirect_builder', ROOT / 'website/build.py'
    )
    builder = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(builder)
    builder._write_redirects(tmp_path, 'https://docs.example/preview/')
    page = BeautifulSoup((tmp_path / old / 'index.html').read_text(), 'html.parser')
    refresh = page.find('meta', attrs={'http-equiv': 'refresh'})
    if refresh is not None:
        destination = refresh['content'].split('url=', 1)[1]
    else:
        script = page.find('script')
        assert script is not None, 'The legacy URL emits an automatic browser redirect'
        fallback = re.search(r'\|\| ("[^"]+")\);', script.get_text())
        assert fallback, 'The old page has a destination when no bookmark is supplied'
        destination = json.loads(fallback[1])
    actual = urlsplit(urljoin('https://docs.example/preview/' + old, destination)).path
    canonical = page.find('link', rel='canonical')
    assert actual == '/preview/' + routes[old], (
        'Redirect reaches the approved numbered lesson under a prefix'
    )
    assert canonical is not None and canonical['href'] == 'https://docs.example' + actual, (
        'The legacy page names its exact current canonical tutorial URL'
    )
    assert (tmp_path / routes[old] / 'index.html').is_file(), 'The current destination page exists'


@pytest.mark.parametrize('escape', ['missing', 'cycle', 'wrong-interface', 'overview'])
def test_redirect_observer_refuses_missing_cyclic_and_wrong_destinations(escape):
    old = 'python/tutorials/example-fit/'
    good = 'python/tutorials/cases/pd-neut-cwl_y2o3-spodi/'
    assert redirect_target({old: good}, old) == good, (
        'Gate 3: a valid case redirect passes the observer'
    )
    broken = {
        'missing': {},
        'cycle': {old: old},
        'wrong-interface': {old: 'application/tutorials/cases/pd-neut-cwl_y2o3-spodi/'},
        'overview': {old: 'python/tutorials/'},
    }[escape]
    with pytest.raises(AssertionError, match='Gate 3:'):
        redirect_target(broken, old)
