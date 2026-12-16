# SPDX-License-Identifier: BSD-3-Clause
"""The published docs catalogue exposes and applies the example calculation facet."""

import json
import shutil
import subprocess
from collections import Counter

import pytest
from bs4 import BeautifulSoup
from mkdocs.commands.build import build
from mkdocs.config import load_config

from tests.fixtures.example_catalogue.fit_methods import LABELS, example_methods
from tests.fixtures.example_catalogue.fit_regression import REGISTRY, ROOT
from tests.system.py.test_tutorial_pattern_toolbar import chromium

CATALOGUE = ROOT / REGISTRY.parent / 'index.md'
FILTER = 'select[data-example-filter="calculation"]'
CHIP = '.ed-tag[data-ed-tag="calculation"]'

OBSERVE = """
window.addEventListener('load', () => {
    const selector = document.querySelector('select[data-example-filter="calculation"]');
    const result = {};
    for (const option of selector.options) {
        selector.value = option.value;
        selector.dispatchEvent(new Event('change', {bubbles: true}));
        const visible = document.querySelectorAll('.md-content article tr:not([hidden])');
        result[option.value] = [...visible].filter(row => row.closest('tbody'))
            .map(row => [...row.querySelectorAll('a[href]')]
                .map(link => link.getAttribute('href')));
    }
    const output = document.createElement('pre');
    output.id = 'observed-fit-method-filters';
    output.textContent = JSON.stringify(result);
    document.body.append(output);
});
"""


def project_id(links, methods):
    for link in links:
        for part in link.split('/'):
            case = part.removesuffix('.zip')
            if case in methods:
                return case
    return None


@pytest.fixture(scope='module')
def catalogue(tmp_path_factory):
    stage = tmp_path_factory.mktemp('docs-example-catalogue')
    source = stage / 'docs'
    destination = source / CATALOGUE.relative_to(ROOT / 'docs')
    destination.parent.mkdir(parents=True)
    shutil.copy2(CATALOGUE, destination)
    feature_source = source / 'dev/features.md'
    feature_source.parent.mkdir()
    shutil.copy2(ROOT / 'docs/dev/features.md', feature_source)
    config = load_config(
        config_file=str(ROOT / 'mkdocs.yml'),
        docs_dir=str(source),
        site_dir=str(stage / 'site'),
        nav=[destination.relative_to(source).as_posix()],
        plugins=[],
        strict=False,
    )
    for asset in [*config.extra_javascript, *config.extra_css]:
        path = str(asset)
        original = ROOT / 'docs' / path
        if original.is_file():
            target = source / path
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(original, target)
    build(config)
    return stage / 'site/user/cli/index.html'


def test_docs_rows_show_one_calculation_chip_per_example(catalogue):
    methods = example_methods()
    rows = BeautifulSoup(catalogue.read_text(encoding='utf-8'), 'html.parser').select(
        '.md-content article table tbody tr'
    )
    observed = {}
    for row in rows:
        case = project_id([link['href'] for link in row.select('a[href]')], methods)
        assert case and case not in observed, (
            'Each docs catalogue row links one distinct registered example'
        )
        observed[case] = [
            (chip.get('data-ed-token'), chip.get_text(' ', strip=True))
            for chip in row.select(CHIP)
        ]
    assert observed == {case: [(method, LABELS[method])] for case, method in methods.items()}, (
        'The docs catalogue shows one calculation chip with the project method on every row'
    )
    assert all('same data:' not in row.get_text(' ', strip=True).casefold() for row in rows), (
        'The docs example rows contain no Same data line'
    )


def test_docs_filter_selects_exactly_the_examples_with_each_method(catalogue, tmp_path):
    document = catalogue.read_text(encoding='utf-8')
    soup = BeautifulSoup(document, 'html.parser')
    selector = soup.select_one(FILTER)
    assert selector is not None, 'The public examples catalogue exposes a calculation filter'
    assert Counter(option['value'] for option in selector.select('option')) == Counter([
        '',
        *LABELS,
    ]), 'The filter offers all three calculation methods and a clear choice'
    page = catalogue.with_name('observed.html')
    page.write_text(
        document.replace('</body>', f'<script>{OBSERVE}</script></body>'), encoding='utf-8'
    )
    run = subprocess.run(
        [
            chromium(),
            '--headless',
            '--no-sandbox',
            '--disable-dev-shm-usage',
            '--no-first-run',
            '--no-default-browser-check',
            '--disable-background-networking',
            '--host-resolver-rules=MAP * ~NOTFOUND',
            f'--user-data-dir={tmp_path / "profile"}',
            '--dump-dom',
            page.as_uri(),
        ],
        capture_output=True,
        text=True,
        check=False,
        timeout=20,
    )
    output = BeautifulSoup(run.stdout, 'html.parser').select_one('#observed-fit-method-filters')
    assert run.returncode == 0 and output, (
        f'The real docs filter reports visible rows after each selection: {run.stderr}'
    )
    methods = example_methods()
    actual = {
        value: Counter(project_id(links, methods) for links in rows)
        for value, rows in json.loads(output.get_text()).items()
    }
    expected = {
        value: Counter(case for case, method in methods.items() if not value or value == method)
        for value in ['', *LABELS]
    }
    assert actual == expected, (
        'Changing or clearing the docs filter preserves exactly the matching example identities'
    )
