# SPDX-License-Identifier: BSD-3-Clause
"""Run the public comparison through its notebook executor and page renderer."""

import re
import shutil
import sys
from pathlib import Path

import numpy as np

from tests.fixtures.public_verification import LAB6, comparison_data, comparison_states

ROOT = Path(__file__).resolve().parents[3]
LAB6_REFERENCE = Path('knowledge/verification/fullprof/pd-neut-cwl_lab6_combined')


def test_accompanying_control_failure_publishes_separately_from_known_model_difference(
    monkeypatch, tmp_path
):
    monkeypatch.syspath_prepend(str(ROOT / 'website'))
    import render_verification  # noqa: PLC0415 - load the production website modules
    import run_notebooks  # noqa: PLC0415 - load the production website modules

    monkeypatch.setenv('EDI_SOURCE_BUILD', '1')
    monkeypatch.setattr(render_verification, 'RUN', tmp_path / 'runs')
    monkeypatch.setattr(render_verification, 'PAGES', tmp_path / 'pages')
    monkeypatch.setattr(render_verification, 'ASSETS', tmp_path / 'assets')
    case = next(
        case
        for group in render_verification.records()
        for case in group['cases']
        if case['case'] == LAB6
    )
    monkeypatch.setattr(render_verification, 'records', lambda: [{'cases': [case]}])
    monkeypatch.setattr(render_verification, '_nav_titles', lambda: {LAB6: case['title']})

    def seed(folder):
        # Keep the main reference intact. A 25% scale error in the symmetric control
        # makes a roughly 20% discrepancy when scored against that reference.
        target = folder / LAB6_REFERENCE
        shutil.copytree(ROOT / LAB6_REFERENCE, target)
        control = target / 'lab6_symmetric.prf'
        before, body = control.read_text().split('BEGIN\n', 1)
        rows, after = body.split('END', 1)
        x, intensity = np.loadtxt(rows.splitlines()).T
        changed = '\n'.join(
            f'{axis:12.3f}{1.25 * value:12.2f}' for axis, value in zip(x, intensity, strict=True)
        )
        control.write_text(f'{before}BEGIN\n{changed}\nEND{after}')

    monkeypatch.setattr(render_verification, 'seed', seed)
    monkeypatch.setattr(sys, 'argv', ['run_notebooks.py', '--verification', LAB6])
    run_notebooks.main()
    executed = render_verification.RUN / f'{LAB6}.ipynb'
    assert executed.is_file(), (
        'The verification runner preserves the failed control for publication'
    )
    render_verification.render_verification(require_outputs=True)
    page = (render_verification.PAGES / f'{LAB6}.md').read_text()
    title = re.search(
        r'(?im)^(?:#{2,4}\s+|<h[2-4]\b[^>]*>).*'
        r'(?:without\s+(?:the\s+)?(?:axial[- ]divergence|asymmetry)|\bcontrol\b).*',
        page,
    )
    assert title is not None, 'The LaB6 control has a separate rendered outcome'
    main, control = page[: title.start()], page[title.start() :]
    assert re.search(r'quadrature', main, re.IGNORECASE) and re.search(
        r'(?:known|as expected|close to|model difference)', main, re.IGNORECASE
    ), 'The real main comparison keeps the documented model difference and its cause'
    assert 'Does not agree' not in main, 'The known main difference is identified as expected'
    assert re.search(
        r'unexpected|outside[^\n]*limit|does not agree|failed', control, re.IGNORECASE
    ), 'The page reports the unexpected failure beside the control'
    assert re.search(r'\b(?:19\.9\d|20\.0\d)(?:\s*%|\b)', control), (
        'The control reports the changed reference metric in its own outcome'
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
