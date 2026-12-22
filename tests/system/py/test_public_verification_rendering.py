# SPDX-License-Identifier: BSD-3-Clause
"""Run the public comparison through its notebook executor and page renderer."""

import json
import re
import shutil
import sys
from pathlib import Path

import markdown
import numpy as np
import pytest
from bs4 import BeautifulSoup

from tests.fixtures.public_verification import LAB6, STUDY, comparison_data, comparison_states

ROOT = Path(__file__).resolve().parents[3]
LAB6_REFERENCE = Path('knowledge/verification/fullprof/pd-neut-cwl_lab6_combined')
STUDY_REFERENCE = Path('knowledge/comparison/pd-neut-tof-xray-cwl_srco2fe16o27')


@pytest.fixture
def verification_page(monkeypatch, tmp_path):
    monkeypatch.syspath_prepend(str(ROOT / 'website'))
    import render_verification  # noqa: PLC0415 - load the production website modules
    import run_notebooks  # noqa: PLC0415 - load the production website modules

    monkeypatch.setenv('EDI_SOURCE_BUILD', '1')
    monkeypatch.setattr(render_verification, 'RUN', tmp_path / 'runs')
    monkeypatch.setattr(render_verification, 'PAGES', tmp_path / 'pages')
    monkeypatch.setattr(render_verification, 'ASSETS', tmp_path / 'assets')
    cases = {
        case['case']: case for group in render_verification.records() for case in group['cases']
    }

    def run(case_id, alter=None):
        case = cases[case_id]
        monkeypatch.setattr(render_verification, 'records', lambda: [{'cases': [case]}])
        monkeypatch.setattr(render_verification, '_nav_titles', lambda: {case_id: case['title']})
        if alter is not None:
            monkeypatch.setattr(render_verification, 'seed', alter)
        monkeypatch.setattr(sys, 'argv', ['run_notebooks.py', '--verification', case_id])
        status = run_notebooks.main()
        assert bool(status) == (alter is not None), (
            'The verification runner exits nonzero only for the deliberately stopped run'
        )
        executed = render_verification.RUN / f'{case_id}.ipynb'
        assert executed.is_file(), 'The verification runner retains the executed notebook'
        cells = json.loads(executed.read_text())['cells']
        outputs = [output for cell in cells for output in cell.get('outputs', [])]
        render_verification.render_verification(require_outputs=True)

        def read(name):
            source = (render_verification.PAGES / f'{name}.md').read_text()
            return BeautifulSoup(
                markdown.markdown(
                    source, extensions=['meta', 'md_in_html', 'attr_list', 'admonition', 'tables']
                ),
                'html.parser',
            )

        return case, read(case_id), read('index'), outputs

    return run


def _scale_igor_profile(path):
    before, body = path.read_text().split('BEGIN\n', 1)
    rows, after = body.split('END', 1)
    x, intensity = np.loadtxt(rows.splitlines()).T
    changed = '\n'.join(
        f'{axis:12.3f}{1.25 * value:12.2f}' for axis, value in zip(x, intensity, strict=True)
    )
    path.write_text(f'{before}BEGIN\n{changed}\nEND{after}')


@pytest.mark.parametrize(
    ('case_id', 'reference', 'missing', 'error_text', 'charts_before_stop'),
    [
        pytest.param(
            STUDY, STUDY_REFERENCE, 'topas/sxrd.txt.gz', 'sxrd.txt.gz', 0, id='study-shared-setup'
        ),
        pytest.param(
            LAB6, LAB6_REFERENCE, None, 'The known discrepancy changed', 1, id='crossed-pin'
        ),
        pytest.param(
            LAB6,
            LAB6_REFERENCE,
            'lab6_symmetric.prf',
            'lab6_symmetric.prf',
            1,
            id='between-comparisons',
        ),
    ],
)
def test_stopped_verification_shows_one_error_and_no_results(
    verification_page, case_id, reference, missing, error_text, charts_before_stop
):
    def alter(folder):
        shutil.copytree(ROOT / reference, folder / reference)
        if missing is None:
            _scale_igor_profile(folder / reference / 'lab6.prf')
        else:
            (folder / reference / missing).unlink()

    case, page, overview, outputs = verification_page(case_id, alter)
    errors = [output['evalue'] for output in outputs if output['output_type'] == 'error']
    assert len(errors) == 1 and error_text in errors[0], (
        'The retained notebook reached the intended error'
    )
    charts = [
        output
        for output in outputs
        if '<iframe ' in ''.join(output.get('data', {}).get('text/html', ''))
    ]
    assert len(charts) == charts_before_stop, (
        'The notebook reached the intended stage of comparison'
    )
    error = ' '.join(errors[0].split())
    warnings = page.select('.admonition.warning')
    assert len(warnings) == 1 and error in ' '.join(warnings[0].stripped_strings), (
        'The page puts the actual notebook error in one warning'
    )
    assert ' '.join(page.stripped_strings).count(error) == 1, (
        'The page shows the actual error once'
    )
    assert [heading.get_text() for heading in page.select('h1,h2,h3,h4,h5,h6')] == [
        case['title']
    ], 'An unfinished page retains its title and omits comparison and feature headings'
    assert not page.select('iframe, .ed-verification-range, .ed-verification-numbers, table'), (
        'An unfinished page omits all charts, compared ranges, numbers and feature rows'
    )
    lead = BeautifulSoup(case['lead'], 'html.parser').get_text(' ', strip=True)
    assert lead not in page.get_text(' ', strip=True), (
        'An unfinished page omits the lead for a completed run'
    )
    links = [link.get_text() for link in page.select('a[href]')]
    assert (
        any('Download Notebook' in link for link in links)
        and any('Open in Google Colab' in link for link in links)
        and any(' files' in link for link in links)
    ), 'An unfinished page retains all three links'
    for report in (page, overview):
        badges = report.select('.ed-agreement')
        assert (
            len(badges) == 1
            and re.search(
                r'unfinished|stopped|incomplete|did not finish',
                badges[0].get_text(),
                re.IGNORECASE,
            )
            and 'differs' not in badges[0].get_text().lower()
        ), 'The page and its overview row each show an unfinished-run badge'


def test_finished_lab6_keeps_its_stated_difference_and_control_outcome(verification_page):
    case, page, _, _ = verification_page(LAB6)
    main, control = case['patterns']
    assert [heading.get_text() for heading in page.select('h2')][:2] == [main, control], (
        'The finished main pattern and control have separate comparisons'
    )
    warnings = page.select('.admonition.warning')
    assert len(warnings) == 1 and warnings[0].find_previous_sibling('h2').get_text() == main, (
        'The expected main difference is the only warning on the finished page'
    )
    main_result = warnings[0].get_text(' ', strip=True)
    assert 'Differs from FullProf, as expected' in main_result and 'quadrature' in main_result, (
        'The finished main comparison states its expected difference and cause'
    )
    assert len(page.select('iframe')) == 2, 'The finished comparison and control each have a chart'
    cards = [card.get_text() for card in page.select('.ed-verification-number strong')]
    assert len(cards) == 6 and float(cards[3].rstrip(' %')) <= 0.03, (
        'The control shows its own profile difference within its documented bound'
    )


def test_comparison_draws_every_sample_of_the_published_synchrotron_scan(tmp_path):
    folder = ROOT / 'knowledge/comparison/pd-neut-tof-xray-cwl_srco2fe16o27/topas'
    x = np.loadtxt(folder / 'sxrd_axis.txt.gz')
    reference = np.loadtxt(folder / 'sxrd.txt.gz')
    # A small scale difference gives the real chart three finite, non-identical traces.
    data = comparison_data(x, reference, 1.03 * reference)
    state = comparison_states(ROOT, tmp_path, {**data, 'initialOnly': True})
    assert state['drawn'] == [147_500, 147_500, 147_500], (
        'The renderer draws the complete published synchrotron axis in all three traces'
    )
    assert state['first']['legend']['x'] in {0, 1}, (
        'The real legend placement completes on the published scan'
    )
