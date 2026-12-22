# SPDX-License-Identifier: BSD-3-Clause
"""Run the public comparison through its notebook executor and page renderer."""

import html
import json
import re
import shutil
import sys
from pathlib import Path

import numpy as np
import pytest

from tests.fixtures.public_verification import (
    LAB6,
    STUDY,
    TOF_SHAPES,
    comparison_data,
    comparison_states,
)

ROOT = Path(__file__).resolve().parents[3]
FULLPROF = Path('knowledge/verification/fullprof')
LAB6_MAIN = FULLPROF / 'pd-neut-cwl_lab6_combined/lab6.prf'
LAB6_CONTROL = LAB6_MAIN.with_name('lab6_symmetric.prf')
TOF_REFERENCES = (
    FULLPROF / 'pd-neut-tof_fe_pseudo-voigt/fe_1.prf',
    FULLPROF / 'pd-neut-tof_si-sepd_jorgensen/arg_si.prf',
)
STUDY_REFERENCE = Path('knowledge/comparison/pd-neut-tof-xray-cwl_srco2fe16o27')
STUDY_BANKS = ('high_angle', 'ninety_degree', 'low_angle', 'sxrd')


@pytest.fixture
def failed_verification_page(monkeypatch, tmp_path):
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

    def run(case_id, alter):
        case = cases[case_id]
        monkeypatch.setattr(render_verification, 'records', lambda: [{'cases': [case]}])
        monkeypatch.setattr(render_verification, '_nav_titles', lambda: {case_id: case['title']})
        monkeypatch.setattr(render_verification, 'seed', alter)
        monkeypatch.setattr(sys, 'argv', ['run_notebooks.py', '--verification', case_id])
        assert run_notebooks.main() != 0, 'An unexpected verification failure stops publication'
        executed = render_verification.RUN / f'{case_id}.ipynb'
        assert executed.is_file(), 'The verification runner retains its failed run for diagnostics'
        render_verification.render_verification(require_outputs=True)
        page = (render_verification.PAGES / f'{case_id}.md').read_text()
        return page, case['patterns'], json.loads(executed.read_text())

    return run


def _copy_reference(folder, relative):
    shutil.copytree(ROOT / relative, folder / relative)


def _scale_igor_profile(path):
    before, body = path.read_text().split('BEGIN\n', 1)
    rows, after = body.split('END', 1)
    x, intensity = np.loadtxt(rows.splitlines()).T
    changed = '\n'.join(
        f'{axis:12.3f}{1.25 * value:12.2f}' for axis, value in zip(x, intensity, strict=True)
    )
    path.write_text(f'{before}BEGIN\n{changed}\nEND{after}')


def _stage_study(folder):
    _copy_reference(folder, STUDY_REFERENCE)
    topas = folder / STUDY_REFERENCE / 'topas'
    # These published TOF windows retain each bank's expected disagreement and pins.
    # The synchrotron is last, so this run always perturbs it or stops before it.
    windows = {
        'high_angle': (41_000, 43_000),
        'ninety_degree': (27_000, 29_000),
        'low_angle': (54_000, 56_000),
    }
    for bank in STUDY_BANKS:
        curve_file = topas / f'{bank}.txt.gz'
        axis_file = topas / f'{bank}_axis.txt.gz'
        intensity = np.loadtxt(curve_file)
        axis = np.loadtxt(axis_file)
        if bank in windows:
            start, end = windows[bank]
            selected = (axis >= start) & (axis <= end)
        else:
            peak = int(np.argmax(intensity))
            selected = slice(max(peak - 64, 0), peak + 65)
        np.savetxt(curve_file, intensity[selected])
        np.savetxt(axis_file, axis[selected])
    return topas


def _pattern_sections(page, titles):
    lines = html.unescape(page).splitlines()
    headings = [lines.index(f'## {title}') for title in titles]
    return [
        '\n'.join(lines[start:end])
        for start, end in zip(
            headings, [*headings[1:], lines.index('## What was compared')], strict=True
        )
    ]


def _retained_error(notebook, kind):
    retained = [
        cell.get('outputs', [])
        for cell in notebook['cells']
        if any(output['output_type'] == 'error' for output in cell.get('outputs', []))
    ]
    assert len(retained) == 1, 'The notebook retains exactly one failed cell'
    errors = [output['evalue'] for output in retained[0] if output['output_type'] == 'error']
    assert len(errors) == 1 and kind in errors[0], (
        'The notebook reaches the intended failure in its real execution'
    )
    printed = ''.join(
        ''.join(output['text']) for output in retained[0] if output['output_type'] == 'stream'
    )
    known = re.search(r'Known discrepancy: (.+)', printed)
    return ' '.join(errors[0].split()), known[1].strip() if known else None


def _assert_failure_attribution(sections, failed_index, error, *, known):
    failed = sections[failed_index]
    warning = re.search(r'(?m)^!!! warning "[^"\n]+"\n\n((?:    [^\n]*\n)+)', failed)
    assert warning is not None, 'The failed comparison has a diagnostic callout'
    assert error in ' '.join(warning[1].split()), (
        'The callout reports the actual notebook failure on the comparison that stopped'
    )
    assert 'as expected' not in failed, 'The failed comparison is not an expected model difference'
    for completed in sections[:failed_index]:
        assert '<iframe ' in completed and completed.count('ed-verification-number"') == 3, (
            'Each earlier completed comparison preserves its chart and three results'
        )
        assert 'Does not agree' not in completed and error not in ' '.join(completed.split()), (
            'The later failure leaves each completed comparison outcome unchanged'
        )
        if known:
            assert 'as expected' in completed, 'The completed comparison keeps its known outcome'
    for unreached in sections[failed_index + 1 :]:
        assert 'Not compared' in unreached and '<iframe ' not in unreached, (
            'Only comparisons after the failed one are reported as unreached'
        )
    return warning[1]


@pytest.mark.parametrize(
    ('case', 'index'),
    [(LAB6, 0), *((STUDY, index) for index in range(len(STUDY_BANKS)))],
)
def test_known_difference_outside_its_pins_reports_the_actual_failure(
    failed_verification_page, case, index
):
    def alter(folder):
        if case == LAB6:
            _copy_reference(folder, LAB6_MAIN.parent)
            _scale_igor_profile(folder / LAB6_MAIN)
        else:
            topas = _stage_study(folder)
            curve = topas / f'{STUDY_BANKS[index]}.txt.gz'
            np.savetxt(curve, 1.25 * np.loadtxt(curve))

    page, titles, notebook = failed_verification_page(case, alter)
    error, ordinary_reason = _retained_error(notebook, 'The known discrepancy changed')
    sections = _pattern_sections(page, titles)
    warning = _assert_failure_attribution(sections, index, error, known=True)
    assert ordinary_reason and ordinary_reason not in warning, (
        'The diagnostic callout replaces the ordinary model explanation with the pin failure'
    )
    assert '<iframe ' in sections[index], 'A numerical pin failure preserves its comparison chart'


@pytest.mark.parametrize(
    ('case', 'index'),
    [
        (LAB6, 1),
        (TOF_SHAPES, 0),
        (TOF_SHAPES, 1),
        *((STUDY, index) for index in range(len(STUDY_BANKS))),
    ],
)
def test_comparison_stopping_before_its_chart_preserves_the_completed_outcomes(
    failed_verification_page, case, index
):
    def alter(folder):
        if case == STUDY:
            topas = _stage_study(folder)
            curve = topas / f'{STUDY_BANKS[index]}.txt.gz'
            np.savetxt(curve, np.loadtxt(curve)[:-1])
            return
        reference = LAB6_CONTROL if case == LAB6 else TOF_REFERENCES[index]
        folders = (LAB6_MAIN.parent,) if case == LAB6 else tuple(p.parent for p in TOF_REFERENCES)
        for directory in folders:
            _copy_reference(folder, directory)
        (folder / reference).unlink()

    kind = (
        'a comparison needs x, reference and candidate of one length'
        if case == STUDY
        else (LAB6_CONTROL if case == LAB6 else TOF_REFERENCES[index]).name
    )
    page, titles, notebook = failed_verification_page(case, alter)
    error, _ = _retained_error(notebook, kind)
    sections = _pattern_sections(page, titles)
    _assert_failure_attribution(sections, index, error, known=case != TOF_SHAPES)
    assert '<iframe ' not in sections[index], 'The failed comparison did not draw a chart'


def test_accompanying_control_failure_publishes_separately_from_known_model_difference(
    failed_verification_page,
):
    def alter(folder):
        _copy_reference(folder, LAB6_CONTROL.parent)
        _scale_igor_profile(folder / LAB6_CONTROL)

    page, _, _ = failed_verification_page(LAB6, alter)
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
