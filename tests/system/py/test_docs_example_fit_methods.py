# SPDX-License-Identifier: BSD-3-Clause
"""The published docs catalogue exposes and applies the example calculation facet."""

import json
import os
import subprocess
from collections import Counter
from pathlib import Path

import pytest
from bs4 import BeautifulSoup

from tests.fixtures.example_catalogue.fit_methods import LABELS, example_methods
from tests.fixtures.report_evolution.observe_browser import chromium
from tests.system.py.test_tutorial_official_site import (
    official_site,  # noqa: F401 - pytest fixture
)

pytestmark = pytest.mark.live_examples('The docs page lists the examples that ship.')

CATALOGUE = 'application/project/examples/index.html'
FILTER = 'select[data-example-filter="calculation"]'
CHIP = '.ed-tag[data-ed-tag="calculation"]'

OBSERVE = """
window.addEventListener('load', () => {
    const catalogue = document.querySelector('[data-example-catalogue]');
    const selector = catalogue.querySelector('select[data-example-filter="calculation"]');
    const result = {};
    for (const option of selector.options) {
        selector.value = option.value;
        selector.dispatchEvent(new Event('change', {bubbles: true}));
        const rows = catalogue.querySelectorAll('[data-example-row]');
        result[option.value] = [...rows].filter(row => row.getClientRects().length)
            .map(row => row.dataset.exampleId);
    }
    const output = document.createElement('pre');
    output.id = 'observed-fit-method-filters';
    output.textContent = JSON.stringify(result);
    document.body.append(output);
});
"""


@pytest.fixture
def catalogue(request):
    supplied = os.environ.get('EDI_DOCS_SITE')
    site = Path(supplied).resolve() if supplied else request.getfixturevalue('official_site')
    page = site / CATALOGUE
    assert page.is_file(), 'The published Zensical application site contains its Examples page'
    return page


def test_docs_rows_show_one_calculation_chip_per_example(catalogue):
    methods = example_methods()
    rows = BeautifulSoup(catalogue.read_text(encoding='utf-8'), 'html.parser').select(
        '[data-example-catalogue] [data-example-row]'
    )
    observed = {}
    for row in rows:
        case = row.get('data-example-id')
        assert case in methods and case not in observed, (
            'Each published catalogue row identifies one distinct registered example'
        )
        observed[case] = [
            (chip.get('data-ed-token'), chip.get_text(' ', strip=True))
            for chip in row.select(CHIP)
        ]
    assert observed == {
        case: [(method, LABELS[method]) for method in listed] for case, listed in methods.items()
    }, 'The docs catalogue shows a calculation chip for each method of the project on every row'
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
    page = tmp_path / 'observed.html'
    base = f'<base href="{catalogue.parent.as_uri()}/">'
    page.write_text(
        document.replace('<head>', '<head>' + base, 1).replace(
            '</body>', f'<script>{OBSERVE}</script></body>', 1
        ),
        encoding='utf-8',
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
    actual = {value: Counter(rows) for value, rows in json.loads(output.get_text()).items()}
    expected = {
        value: Counter(case for case, listed in methods.items() if not value or value in listed)
        for value in ['', *LABELS]
    }
    assert actual == expected, (
        'Changing or clearing the docs filter preserves exactly the matching example identities'
    )
