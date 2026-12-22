# SPDX-License-Identifier: BSD-3-Clause
"""Public comparisons and the developer verification cases they extend."""

import ast
import html
import json
import re
import subprocess
from itertools import starmap
from pathlib import Path
from urllib.parse import unquote, urlsplit

import yaml

ROOT = Path(__file__).resolve().parents[3]
DEV_TREE = ROOT / 'docs/dev/verification'
SITE = ROOT / 'website'
COLAB_PREFIX = '/github/enhantica/edi-sites/blob/deploy-docs/'
DEVELOPER_CASES = frozenset([
    'pd-neut-cwl_LBCO_basic',
    'pd-neut-cwl_LBCO_preferred-orientation',
    'pd-neut-cwl_LaB6_11B',
    'pd-neut-cwl_LaB6_absorption',
    'pd-neut-cwl_LaB6_basic',
    'pd-neut-cwl_LaB6_fcj-asymmetry',
    'pd-neut-cwl_PbSO4_basic',
    'pd-neut-cwl_PbSO4_beba-asymmetry',
    'pd-neut-cwl_Y2O3_beta-adp',
    'pd-neut-cwl_Y2O3_isotropic-adp',
    'pd-neut-cwl_YAP_multiphase',
    'pd-neut-cwl_cosio-d20_biso-tied',
    'pd-neut-tof_Fe_pseudo-voigt',
    'pd-neut-tof_NCAF_jorgensen-von-dreele',
    'pd-neut-tof_Si_jorgensen-von-dreele-size-strain',
    'pd-neut-tof_Si_jorgensen-von-dreele',
    'pd-neut-tof_Si_jorgensen',
    'pd-neut-tof_diamond_dream',
    'pd-neut-tof_ferrite-austenite_beer_joint',
    'pd-xray-cwl_LiF_doublet',
    'pd-xray-cwl_LiF_single',
    'pd-xray-cwl_LiF_single_absorption',
    'pd-xray-cwl_LiF_single_polarization',
    'pd-xray-cwl_PbSO4_round-robin',
])
TOLERANCE_FIELDS = (
    'max_profile_difference_percent',
    'max_deviation_percent',
    'min_intensity_ratio',
    'max_intensity_ratio',
    'min_correlation',
)
DEFAULT_LIMITS = (2.5, 6.0, 0.99, 1.01, 0.999)
# Regression pins from the developer notebooks retained by this task.
DEVELOPER_LIMITS = (
    ('pd-neut-cwl_LBCO_basic', (0.11, 0.45, 0.999, 1.001, 0.99999)),
    ('pd-neut-cwl_LBCO_preferred-orientation', (0.11, 0.45, 0.999, 1.001, 0.99999)),
    ('pd-neut-cwl_LaB6_11B', (0.19, 0.58, 0.999, 1.001, 0.99999)),
    ('pd-neut-cwl_LaB6_absorption', (0.2, 0.65, 0.999, 1.001, 0.99999)),
    ('pd-neut-cwl_LaB6_absorption', (0.22, 0.65, 0.998, 1.001, 0.99999)),
    ('pd-neut-cwl_LaB6_absorption', (0.1, 0.12, 0.9995, 1.0015, 0.9999995)),
    ('pd-neut-cwl_LaB6_basic', (0.2, 0.65, 0.999, 1.001, 0.99999)),
    ('pd-neut-cwl_LaB6_fcj-asymmetry', (2.44, 2.04, 0.9993, 1.0007, 0.999)),
    ('pd-neut-cwl_PbSO4_basic', (0.75, 4.5, 0.999, 1.001, 0.99995)),
    ('pd-neut-cwl_PbSO4_beba-asymmetry', (1.3, 7.0, 0.9995, 1.003, 0.9999)),
    ('pd-neut-cwl_Y2O3_beta-adp', (0.01, 0.01, 0.9999, 1.0001, 0.999999)),
    ('pd-neut-cwl_Y2O3_isotropic-adp', (0.01, 0.01, 0.9999, 1.0001, 0.999999)),
    ('pd-neut-cwl_YAP_multiphase', (0.4, 2.5, 0.9995, 1.0005, 0.99999)),
    ('pd-neut-tof_Fe_pseudo-voigt', (0.05, 0.05, 0.9998, 1.0004, 0.9999999)),
    ('pd-neut-tof_NCAF_jorgensen-von-dreele', (0.0093, 0.015, 0.999958, 1.000042, 0.999999998)),
    ('pd-neut-tof_Si_jorgensen-von-dreele-size-strain', (0.44, 0.25, 0.9931, 1.0069, 0.9999963)),
    ('pd-neut-tof_Si_jorgensen-von-dreele', (0.36, 0.2, 0.9943, 1.0057, 0.9999976)),
    ('pd-neut-tof_Si_jorgensen', (0.19, 0.12, 0.99933, 1.00067, 0.99999928)),
    ('pd-neut-tof_diamond_dream', (0.13, 0.087, 0.99937, 1.00063, 0.99999967)),
    ('pd-xray-cwl_LiF_doublet', (0.1, 0.1, 0.9995, 1.0005, 0.999999)),
    ('pd-xray-cwl_LiF_single', (0.1, 0.1, 0.9995, 1.0005, 0.999999)),
    ('pd-xray-cwl_LiF_single_absorption', (0.1, 0.1, 0.9995, 1.0005, 0.999999)),
    ('pd-xray-cwl_LiF_single_polarization', (0.1, 0.1, 0.9995, 1.0005, 0.999999)),
    ('pd-xray-cwl_PbSO4_round-robin', (1.2, 1.0, 0.995, 1.001, 0.99993)),
)
MEASURED_SUFFIXES = {'.dat', '.gss', '.raw', '.xye'}
MEASURED_ATTRIBUTES = {
    'intensity_meas',
    'intensity_meas_su',
    'set_reference_as_measured',
    'set_measured_pattern',
}


def _renderer(monkeypatch, tmp_path):
    monkeypatch.syspath_prepend(str(SITE))
    import render_verification  # noqa: PLC0415 - load after adding the website modules

    docs = tmp_path / 'docs'
    (docs / 'physics').mkdir(parents=True)
    monkeypatch.setattr(render_verification, 'RUN', tmp_path / 'runs')
    monkeypatch.setattr(render_verification, 'PAGES', docs / 'physics/verification')
    monkeypatch.setattr(render_verification, 'ASSETS', docs / 'assets/verification')
    return render_verification, docs


def _cases(renderer):
    return [case for group in renderer.records() for case in group['cases']]


def _committed_paths():
    return set(
        subprocess.check_output(
            ['git', 'ls-tree', '-r', '-z', '--name-only', 'HEAD'],
            cwd=ROOT,
            text=True,
        ).split('\0')
    )


def _download(page):
    match = re.search(r'Download Notebook\]\(([^)]+)\)', page)
    assert match, 'Each public verification page offers its notebook for download'
    return match[1]


def _code(notebook):
    return '\n'.join(
        ''.join(cell['source']) for cell in notebook['cells'] if cell['cell_type'] == 'code'
    )


def _staged_reference_paths(tree):
    for node in ast.walk(tree):
        if isinstance(node, ast.Assign) and any(
            isinstance(target, ast.Name) and target.id == 'FILES' for target in node.targets
        ):
            return ast.literal_eval(node.value)
    return []


def test_feature_group_pages_publish_matching_download_and_colab_notebooks(monkeypatch, tmp_path):
    records = yaml.safe_load((SITE / 'verification.yml').read_text(encoding='utf-8'))
    cases = [case for group in records['groups'] for case in group['cases']]
    ids = {case['case'] for case in cases}
    assert len(cases) == len(ids) == 7, 'Publish one verification page per agreed feature group'
    renderer, docs = _renderer(monkeypatch, tmp_path)
    renderer.render_verification(skip=True)
    assert {page.stem for page in renderer.PAGES.glob('*.md')} == {'index', *ids}, (
        'The verification build must publish all feature-group pages and their index'
    )

    committed = _committed_paths()
    for case_id in ids:
        page_path = renderer.PAGES / f'{case_id}.md'
        page = page_path.read_text(encoding='utf-8')
        assert 'What was compared' in page, 'Each public page lists the features it compares'
        # Source links are written relative to the Markdown file. The site rewrites them
        # when it emits directory URLs.
        target = (page_path.parent / unquote(_download(page))).resolve()
        expected = renderer.ASSETS / f'{case_id}.ipynb'
        assert target == expected and target.is_file(), (
            'Each download resolves to the published notebook for that exact comparison'
        )
        match = re.search(r'Open in Google Colab\]\(([^)]+)\)', page)
        assert match, 'Each public verification page has an Open in Google Colab link'
        colab = urlsplit(match[1])
        assert colab.hostname == 'colab.research.google.com', 'Colab opens a Colab notebook'
        assert unquote(colab.path) == COLAB_PREFIX + expected.relative_to(docs).as_posix(), (
            'Colab and Download Notebook open the same verification notebook'
        )

        notebook = json.loads(target.read_text(encoding='utf-8'))
        assert all(not cell.get('outputs') for cell in notebook['cells']), (
            'Published notebook downloads can repeat the comparison from clean inputs'
        )
        tree = ast.parse(_code(notebook))
        _assert_reference_only(tree, committed, case_id)
        _assert_retained_bounds(case_id, tree)


def _called(node, member):
    return (
        isinstance(node, ast.Call)
        and isinstance(node.func, ast.Attribute)
        and node.func.attr == member
    )


def _depends_on(expression, name, bindings, seen=frozenset()):
    for node in ast.walk(expression):
        if not isinstance(node, ast.Name):
            continue
        if node.id == name:
            return True
        if (
            node.id in bindings
            and node.id not in seen
            and _depends_on(bindings[node.id], name, bindings, seen | {node.id})
        ):
            return True
    return False


def _assert_fullprof_flow(tree, inputs, case_id):
    assignments = [node for node in ast.walk(tree) if isinstance(node, ast.Assign)]
    bindings = {
        target.id: node.value
        for node in assignments
        for target in node.targets
        if isinstance(target, ast.Name)
    }
    for node in assignments:
        if not _called(node.value, 'load_fullprof_calc_profile'):
            continue
        folder, profile, *_ = node.value.args
        folder = ast.literal_eval(bindings.get(getattr(folder, 'id', None), folder))
        profile = ast.literal_eval(bindings.get(getattr(profile, 'id', None), profile))
        reference_file = f'knowledge/verification/fullprof/{folder}/{profile}'
        assert reference_file in inputs, (
            f'{case_id}: the loaded FullProf calculation must be its committed export'
        )
        grid, signal = node.targets[0].elts
        assert any(
            _called(call, 'use_reference_grid') and _depends_on(call.args[1], grid.id, bindings)
            for call in ast.walk(tree)
        ), f'{case_id}: seed the calculation from the grid returned by the reference export'

        charts = [call for call in ast.walk(tree) if _called(call, 'show_pattern_comparison')]
        assert charts, f'{case_id}: the reference calculation must be shown on a comparison chart'
        for chart in charts:
            curves = {keyword.arg: keyword.value for keyword in chart.keywords}
            assert _depends_on(curves['reference'], signal.id, bindings), (
                f'{case_id}: the reference curve must flow from the calculated export'
            )
            assert not _depends_on(curves['candidate'], signal.id, bindings), (
                f'{case_id}: EasyDiffraction must calculate the candidate independently'
            )


def _assert_reference_only(tree, committed, case_id):
    inputs = _staged_reference_paths(tree)
    assert inputs and set(inputs) <= committed, (
        f'{case_id}: the portable comparison must obtain all its inputs from committed files'
    )
    assert any(
        path.endswith(('.prf', '.tsv', '.txt.gz', '.csv', '.npz', '.npy')) for path in inputs
    ), f'{case_id}: the notebook must ship a calculated reference output with its inputs'
    assert all(Path(path).suffix.lower() not in MEASURED_SUFFIXES for path in inputs), (
        f'{case_id}: the downloaded notebook must leave measured diffraction files behind'
    )
    _assert_fullprof_flow(tree, inputs, case_id)
    for node in ast.walk(tree):
        if isinstance(node, ast.Attribute):
            assert node.attr not in MEASURED_ATTRIBUTES, (
                f'{case_id}: the comparison reads calculated profiles without measured intensities'
            )
        if isinstance(node, ast.Constant) and isinstance(node.value, str):
            value = node.value.lower()
            assert Path(value).suffix not in MEASURED_SUFFIXES, (
                f'{case_id}: a local path must not supply measured data absent from the download'
            )
            assert Path(value).name not in {'fp2k', 'fp2k.exe', 'fullprof.exe'}, (
                f'{case_id}: FullProf runs when the reference is authored, outside notebook tests'
            )


def test_developer_site_keeps_the_single_feature_verification_cases():
    config = yaml.safe_load((ROOT / 'mkdocs.yml').read_text(encoding='utf-8'))
    verification = next(
        entry['Verification']
        for section in config['nav']
        if isinstance(section, dict)
        for entry in next(iter(section.values()), [])
        if isinstance(entry, dict) and 'Verification' in entry
    )
    expected_pages = {f'dev/verification/{case}.ipynb' for case in DEVELOPER_CASES}
    assert expected_pages <= set(verification), (
        'Every single-feature verification notebook remains reachable on the developer site'
    )
    assert {source.stem for source in DEV_TREE.glob('*.py')} >= DEVELOPER_CASES, (
        'Every developer verification notebook retains its executable source'
    )


def test_disagreement_explains_the_cause_next_to_the_compared_range(monkeypatch, tmp_path):
    renderer, _ = _renderer(monkeypatch, tmp_path)
    case = next(case for case in _cases(renderer) if '-cwl_' in case['case'])
    cause = 'The reference integrates the asymmetric tail with a different quadrature.'
    # The agreement table reports an out-of-tolerance profile difference while the other
    # metrics pass. The notebook itself completed and therefore still has a chart.
    stream = (
        '  Profile diff (%)  < 2.50  3.00 ❌\n'
        '  Max deviation (%)  < 6.00  4.00 ✅\n'
        '  Area ratio  (0.99, 1.01)  1.0000 ✅\n'
        '  Shape correlation  > 0.999  0.9999 ✅\n'
        f'  Known discrepancy: {cause}\n'
    )
    payload = html.escape(json.dumps({'x': [20.13, 22.37, 24.63]}), quote=True)
    view = f'<html><head></head><body data-comparison="{payload}"></body></html>'
    iframe = f'<iframe srcdoc="{html.escape(view, quote=True)}"></iframe>'
    notebook = {
        'cells': [
            {
                'outputs': [
                    {'output_type': 'stream', 'text': stream},
                    {
                        'output_type': 'display_data',
                        'data': {
                            'text/html': iframe,
                        },
                    },
                ]
            }
        ]
    }
    stem = case['case']
    monkeypatch.setattr(renderer, 'records', lambda: [{'cases': [case]}])
    monkeypatch.setattr(renderer, '_nav_titles', lambda: {stem: case['title']})
    renderer.RUN.mkdir()
    (renderer.RUN / f'{stem}.ipynb').write_text(json.dumps(notebook), encoding='utf-8')
    renderer.render_verification(require_outputs=True)
    page = (renderer.PAGES / f'{stem}.md').read_text(encoding='utf-8')
    assert re.search(r'differs|does not agree', page, re.IGNORECASE), (
        'A reader must see that the compared profile disagrees'
    )
    assert '20.13' in page and '24.63' in page, (
        'The page states the endpoints of the reference grid that the comparison used'
    )
    assert '3.00 %' in page, 'The displayed profile difference retains the failing metric'
    assert cause in page, 'The page states the cause of the disagreement from the comparison'


def _limits(tree):
    for node in ast.walk(tree):
        if not (
            isinstance(node, ast.Call)
            and isinstance(node.func, ast.Attribute)
            and node.func.attr == 'AgreementTolerances'
        ):
            continue
        fields = {keyword.arg: ast.literal_eval(keyword.value) for keyword in node.keywords}
        yield tuple(starmap(fields.get, zip(TOLERANCE_FIELDS, DEFAULT_LIMITS, strict=True)))


def _assert_retained_bounds(case, tree):
    expected = [bounds for name, bounds in DEVELOPER_LIMITS if name == case]
    if not expected:
        return
    actual = list(_limits(tree))
    assert len(actual) == len(expected), (
        f'{case}: retain each developer profile comparison with its independent limits'
    )
    for (rms, peak, low, high, corr), (old_rms, old_peak, old_low, old_high, old_corr) in zip(
        actual, expected, strict=True
    ):
        assert (
            rms <= old_rms
            and peak <= old_peak
            and low >= old_low
            and high <= old_high
            and corr >= old_corr
        ), f'{case}: retain or tighten each earlier profile verification bound'


def test_retained_profile_regressions_keep_their_agreement_bounds():
    for case in sorted({name for name, _ in DEVELOPER_LIMITS}):
        tree = ast.parse((DEV_TREE / f'{case}.py').read_text(encoding='utf-8'))
        _assert_retained_bounds(case, tree)
