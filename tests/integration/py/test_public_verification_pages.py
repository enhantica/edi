# SPDX-License-Identifier: BSD-3-Clause
"""Public comparisons and the developer verification cases they extend."""

import hashlib
import html
import io
import json
import re
import runpy
import tomllib
from contextlib import redirect_stdout
from pathlib import Path

import numpy as np
import pytest
import yaml
from bs4 import BeautifulSoup
from edi import (
    ExperimentFactory,
    Project,
    _display,  # noqa: PLC2701 - observe the report before IPython
)
from edi import verification as verify

from tests.fixtures.public_verification import (
    FEATURES,
    LAB6,
    MAGNETIC,
    SILICON,
    STUDY,
    TOF_SHAPES,
    XRAY,
    YAP,
    public_verification_source,
    run_verification_notebook,
)

pytestmark = pytest.mark.live_examples(
    'The published verification pages load the examples that ship.'
)

ROOT = Path(__file__).resolve().parents[3]
DEV_TREE = ROOT / 'docs/dev/verification'
SITE = ROOT / 'website'
PUBLIC_TREE = ROOT / 'docs/user/verification'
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
    'pd-neut-tof_Ho2BaCuO5_symmetry-modes',
    'pd-neut-tof-xray-cwl_SrCo2Fe16O27_topas',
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
TOPAS = ROOT / 'knowledge/comparison/pd-neut-tof-xray-cwl_srco2fe16o27/topas'
# Little-endian float64 axis digests measured directly from the four pdCIF loops of in5078sup2.zip.
STUDY_AXES = {
    'high_angle': 'c974a940f4c497cee8c0e6381b610ee9702eafbe6d639794a79e91b3a85d3651',
    'ninety_degree': 'a849676dd5053d7c1ef9463a38ba86a028a73638413afe9b903dfc5a44f6b3fa',
    'low_angle': '10f66198a86d81fa1dcd786a66233ab6aec65ccfcbb5266ec669b61190f46d0f',
    'sxrd': 'aeb90a28a48bcdd97cb809ba9cf03c2fc2633b22e684dd3c96f499af453f9824',
}
BANKS = tuple(STUDY_AXES)
FULLPROF = ROOT / 'knowledge/verification/fullprof'
# File, background file and Zero, excluded intervals recorded by the independent FullProf runs.
FULLPROF_CASES = {
    LAB6: [
        ('pd-neut-cwl_lab6_combined/lab6.prf', None, 0, ()),
        ('pd-neut-cwl_lab6_combined/lab6_symmetric.prf', None, 0, ()),
    ],
    YAP: [('pd-neut-cwl_yalo3-al2o3_combined/yap.prf', None, 0, ())],
    SILICON: [
        (
            'pd-neut-tof_si_combined/si.prf',
            None,
            0,
            ((9000, 10000), (16000, 18000), (29000, 40000)),
        )
    ],
    TOF_SHAPES: [
        (
            'pd-neut-tof_fe_pseudo-voigt/fe_1.prf',
            'fe_1.bac',
            -10.29183,
            ((20000, 40000), (130000, 180000)),
        ),
        (
            'pd-neut-tof_si-sepd_jorgensen/arg_si.prf',
            'arg_si.bac',
            -8.56733,
            ((0, 5000), (10000, 100000)),
        ),
    ],
    MAGNETIC: [
        (
            'pd-neut-cwl_ceb6_two-k/ceb6.prf',
            None,
            0,
            ((0, 6), (33.5, 35), (48.5, 50), (60.3, 62), (64, 180)),
        )
    ],
}
# First public bounds are regression pins (edi 68dc9bd15). Matching prior cases keep their limits.
PUBLIC_LIMITS = {
    LAB6: [(2.7, 2.3, 0.9995, 1.0005, 0.9996), (0.03, 0.02, 0.9995, 1.0005, 0.9999999)],
    YAP: [(0.01, 0.01, 0.9998, 1.0002, 0.99999999)],
    SILICON: [(0.08, 0.08, 0.9985, 1.0015, 0.9999999)],
    TOF_SHAPES: [
        (0.05, 0.05, 0.9998, 1.0004, 0.9999999),
        (0.19, 0.12, 0.99933, 1.00067, 0.99999928),
    ],
    XRAY: [(1.2, 1.0, 0.995, 1.001, 0.99993)],
    MAGNETIC: [(1.4, 1.0, 0.985, 1.015, 0.99995)],
    STUDY: [
        (profile, point, 0.985, 1.015, 0.997)
        for profile, point in [(3.7, 4.6), (2.7, 4.1), (3.8, 7.5), (7.4, 5.7)]
    ],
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


def _without_widening(actual, expected):
    rms, peak, low, high, corr = actual
    old_rms, old_peak, old_low, old_high, old_corr = expected
    return (
        rms <= old_rms
        and peak <= old_peak
        and low >= old_low
        and high <= old_high
        and corr >= old_corr
    )


def _bound_values(tolerances):
    limits = tolerances if tolerances is not None else verify.AgreementTolerances()
    return tuple(getattr(limits, field) for field in TOLERANCE_FIELDS)


def _prf_columns(path):
    text = path.read_text()
    if text.startswith('IGOR'):
        waves = text.splitlines()[1].split(',')
        column = next(i for i, field in enumerate(waves) if field.strip() == 'Icalc')
        body = text.split('BEGIN', 1)[1].split('END', 1)[0].strip()
        # The precision is visible in the exports, including rows where fields touch.
        rows = [
            re.findall(r'[-+]?\d+\.\d{3}|[-+]?\d+\.\d{2}', line)
            for line in body.splitlines()
            if line.strip()
        ]
        return np.asarray([[float(row[0]), float(row[column])] for row in rows]).T
    body = text.split('T.O.F.', 1)[1].splitlines()[1:]
    return np.asarray([
        [float(row[0]), float(row[2])]
        for line in body
        if '(' not in line and (row := line.split())
    ]).T


def _fullprof_profile(row, *, calculation_only=False):
    filename, background, zero, exclusions = row
    path = FULLPROF / filename
    x, signal = _prf_columns(path)
    if background:
        lines = path.with_name(background).read_text().splitlines()
        if 'Background of:' in lines[0] and not lines[0].lstrip().startswith('!'):
            start, step, *_ = lines[0].split()
            y = np.fromstring(' '.join(lines[1:]), sep=' ')
            bx = float(start) + float(step) * np.arange(len(y))
        else:
            bx, y = np.loadtxt(lines, comments='!').T
        signal -= np.interp(x, bx + zero, y)
    included = np.ones(x.size, dtype=bool)
    for lower, upper in exclusions:
        included &= (x < lower) | (x > upper)
        if calculation_only and upper == x[0] and signal[0] != 0:
            # The export explicitly calculated the first point on the lower outer boundary.
            included[0] = True
    # Pin only the observed terminal uncalculated samples of these particular exports below.
    terminal = {
        'lab6.prf': [164.0],
        'lab6_symmetric.prf': [164.0],
        'yap.prf': [150.0],
    }.get(path.name, [])
    included &= ~np.isin(x, terminal)
    if calculation_only and signal[-1] == 0 and signal[-2] != 0:
        included[-1] = False
    return x, signal, included


def _study_profile(bank):
    x = np.loadtxt(TOPAS / f'{bank}_axis.txt.gz', dtype='<f8')
    assert hashlib.sha256(x.tobytes()).hexdigest() == STUDY_AXES[bank], (
        'Each TOPAS axis preserves the order and coordinates of its published supplement loop'
    )
    return x, np.loadtxt(TOPAS / f'{bank}.txt.gz'), np.ones(len(x), dtype=bool)


def _chart_data(document):
    chart = BeautifulSoup(document, 'html.parser').select_one('[data-comparison]')
    assert chart is not None, 'The delivered report view contains the comparison traces'
    return json.loads(chart['data-comparison'])


def _comparison_receipt(monkeypatch, xray=None):
    charts, calls, experiments, loaded_observations = [], [], [], []
    show = verify.show_pattern_comparison
    load_profile = verify.load_fullprof_calc_profile

    def observe_reference(folder, profile, background, zero_shift):
        xray['exports'].append((folder, profile, background, zero_shift))
        return load_profile(folder, profile, background, zero_shift)

    load = Project.load

    def observe_load(*args, **kwargs):
        project = load(*args, **kwargs)
        loaded_observations.extend(
            name
            for name, experiment in project.experiments.items()
            if np.any(experiment.data.intensity_meas)
        )
        return project

    def observe_view(view):
        charts.append(_chart_data(view.html))
        return view

    def observe_grid(project, experiment, **kwargs):
        if xray is not None:
            xray['models'].append(_xray_features(experiment))
        experiments.append((
            experiment.name,
            np.asarray(experiment.data.axis()),
            np.asarray(experiment.data.intensity_calc),
            np.asarray(experiment.data.intensity_meas),
        ))
        return show(project, experiment, **kwargs)

    if xray is not None:
        monkeypatch.setattr(verify, 'load_fullprof_calc_profile', observe_reference)
    monkeypatch.setattr(Project, 'load', staticmethod(observe_load))
    monkeypatch.setattr(_display, '_shown', observe_view)
    monkeypatch.setattr(verify, 'show_pattern_comparison', observe_grid)
    _record_checks(monkeypatch, calls)
    return charts, calls, experiments, loaded_observations


def _record_checks(monkeypatch, calls):
    check = verify.assert_patterns_agree

    def observe(comparisons, **kwargs):
        output = io.StringIO()
        with redirect_stdout(output):
            result = check(comparisons, **kwargs)
        calls.extend(
            (
                reference,
                candidate,
                _bound_values(kwargs.get('pins') or kwargs.get('tolerances')),
                output.getvalue(),
            )
            for _, reference, candidate in comparisons
        )
        return result

    monkeypatch.setattr(verify, 'assert_patterns_agree', observe)


def _xray_features(experiment):
    instrument = experiment.instrument
    profile = experiment.instrument_profile
    function = str(experiment.peak_profile.function).lower()
    if 'fcj' in function:
        coefficients = ('asym_fcj_sl', 'asym_fcj_dl')
    elif 'berar' in function:
        coefficients = ('asym_bb_a0', 'asym_bb_b0', 'asym_bb_a1', 'asym_bb_b1')
    else:
        coefficients = ()
    return {
        'doublet': (
            0 < instrument.setup_wavelength.value != instrument.setup_wavelength_2.value
            and instrument.setup_wavelength_2.value > 0
            and instrument.setup_wavelength_2_to_1_ratio.value > 0
        ),
        'polarization': (
            0 < instrument.setup_polarization_coefficient.value < 1
            and instrument.setup_monochromator_twotheta.value > 0
        ),
        'absorption': (
            'cylinder' in str(experiment.absorption.type).lower()
            and experiment.absorption.mu_r.value > 0
        ),
        'asymmetry': any(getattr(profile, name).value for name in coefficients),
    }


def _pcr_values(lines, first_column):
    index = next(
        i for i, line in enumerate(lines) if line.lstrip('! ').split()[:1] == [first_column]
    )
    header = lines[index].lstrip('! ').split()
    return dict(zip(header, map(float, lines[index + 1].split('!')[0].split()), strict=False))


def _combined_xray_profile(xray):
    assert len(xray['models']) == len(xray['exports']) == 1, (
        'One public X-ray calculation and one independent export exercise the combined corrections'
    )
    model = xray['models'][0]
    assert all(model.values()), (
        f'The plotted X-ray calculation activates every correction: {model}'
    )
    folder, profile, background, zero = xray['exports'][0]
    lines = (FULLPROF / folder / Path(profile).with_suffix('.pcr')).read_text().splitlines()
    pattern = _pcr_values(lines, 'Lambda1')
    coefficients = _pcr_values(lines, 'Pref1')
    control = _pcr_values(lines, 'Job')
    assert (
        control['Job'] == 2
        and 0 < pattern['Lambda1'] != pattern['Lambda2']
        and pattern['Lambda2'] > 0
        and pattern['Ratio'] > 0
        and 0 < pattern['Cthm'] < 1
        and pattern['muR'] > 0
        and (
            (control['Npr'] == 5 and any(coefficients.get(f'Asy{i}', 0) for i in range(1, 5)))
            or (control['Npr'] == 7 and any(coefficients.get(name, 0) for name in ('S_L', 'D_L')))
        )
    ), 'The FullProf input paired with the plotted export activates the same corrections'
    exclusions = ()
    if control['Nex']:
        start = next(i for i, line in enumerate(lines) if 'Excluded regions' in line) + 1
        exclusions = tuple(
            tuple(map(float, line.split())) for line in lines[start : start + int(control['Nex'])]
        )
    return _fullprof_profile(
        (f'{folder}/{profile}', background, zero, exclusions), calculation_only=background is None
    )


def _observed_comparisons(monkeypatch, case):
    charts, calls, experiments, loaded_observations = _comparison_receipt(monkeypatch)
    page = runpy.run_path(str(PUBLIC_TREE / f'{case}.py'))
    if case == LAB6 and len(charts) == 1:
        # The convergence control is calculated and scored without a second public chart.
        experiment = page['symmetric'].experiment
        experiments.append((
            experiment.name,
            np.asarray(experiment.data.axis()),
            np.asarray(experiment.data.intensity_calc),
            np.asarray(experiment.data.intensity_meas),
        ))
    return charts, calls, experiments, loaded_observations


NOTEBOOK_IMPORT = (
    'from pytest import MonkeyPatch\n'
    'from tests.integration.py.test_public_verification_pages import '
    '_comparison_receipt, _record_checks\n'
)
FITTED_DEVELOPER = {'pd-neut-cwl_PbSO4_beba-asymmetry', 'pd-xray-cwl_PbSO4_round-robin'}


@pytest.fixture(scope='module')
def verification_runs():
    public, developer, xray = {}, {}, None
    for case in FEATURES:
        if case == XRAY:
            public[case], xray = run_verification_notebook(
                public_verification_source(ROOT, case),
                ROOT,
                NOTEBOOK_IMPORT + "_xray = {'exports': [], 'models': []}\n"
                '_receipt = _comparison_receipt(MonkeyPatch(), _xray)',
                '(_receipt, _xray)',
            )
        else:
            with pytest.MonkeyPatch.context() as monkeypatch:
                public[case] = _observed_comparisons(monkeypatch, case)
    for case in FITTED_DEVELOPER:
        developer[case] = run_verification_notebook(
            DEV_TREE / f'{case}.py',
            ROOT,
            NOTEBOOK_IMPORT + '_calls = []\n_record_checks(MonkeyPatch(), _calls)',
            '[values for _, _, values, _ in _calls]',
        )
    return public, developer, xray


@pytest.fixture(params=FEATURES)
def public_comparison(request, verification_runs):
    return request.param, verification_runs[0][request.param], verification_runs[2]


def test_public_comparison_uses_the_archived_grid_and_calculated_intensities(  # noqa: PLR0914
    public_comparison,
):
    case, (charts, calls, experiments, loaded_observations), xray = public_comparison
    assert not loaded_observations, (
        'The public notebook never loads a project with measured intensities'
    )
    if case == XRAY:
        expected = [_combined_xray_profile(xray)]
    elif case == STUDY:
        expected = [_study_profile(bank) for bank in BANKS]
    else:
        expected = [_fullprof_profile(row) for row in FULLPROF_CASES[case]]
    chart_counts = {len(expected)} if case != LAB6 else {len(expected) - 1, len(expected)}
    assert len(charts) in chart_counts, (
        'Each public pattern supplies a chart, including every bank and comparison variant'
    )
    assert len(calls) == len(experiments) == len(expected), (
        'Every external profile supplies one exercised agreement check'
    )
    for index, (call, experiment, oracle) in enumerate(
        zip(calls, experiments, expected, strict=True)
    ):
        name, effective_axis, calculated, observed = experiment
        x, intensity, included = oracle
        reference, candidate, _, _ = call
        assert case != STUDY or name == BANKS[index], (
            'Keep the curve assigned to its bank in the paper'
        )
        np.testing.assert_array_equal(effective_axis, x, err_msg='Calculate on the external grid')
        np.testing.assert_allclose(
            reference,
            intensity[included],
            rtol=0,
            atol=1e-8,
            err_msg='Score the independent Icalc column on the selected samples',
        )
        np.testing.assert_array_equal(
            candidate,
            np.asarray(calculated)[included],
            err_msg='Score the independently calculated engine curve',
        )
        if index < len(charts):
            chart = charts[index]
            np.testing.assert_array_equal(
                chart['x'], x[included], err_msg='Plot exactly the compared samples'
            )
            np.testing.assert_array_equal(
                reference,
                chart['reference']['y'],
                err_msg='Plot the same reference that was scored',
            )
            np.testing.assert_array_equal(
                candidate,
                chart['candidate']['y'],
                err_msg='Plot the same candidate that was scored',
            )
        if case == XRAY and np.any(observed):
            np.testing.assert_allclose(
                observed,
                intensity,
                rtol=0,
                atol=1e-8,
                err_msg='A calculated fit target consists only of FullProf Icalc',
            )
        else:
            assert not np.any(observed), 'Measured intensities stay out of public comparisons'


def test_public_comparison_reports_the_checked_limits_and_metrics(public_comparison):
    case, (charts, calls, _, _), _ = public_comparison
    assert len(calls) == len(PUBLIC_LIMITS[case]), (
        'Every comparison has effective agreement limits'
    )
    area_mismatches = []
    for index, ((reference, candidate, limits, output), bound) in enumerate(
        zip(calls, PUBLIC_LIMITS[case], strict=True)
    ):
        assert _without_widening(limits, bound), (
            'Use the effective bounds without relaxing a checked limit'
        )
        delta = np.asarray(candidate) - reference
        values = (
            100 * np.linalg.norm(delta) / np.linalg.norm(reference),
            100 * np.max(np.abs(delta)) / np.max(np.abs(reference)),
        )
        for label, value in zip(('Profile diff (%)', 'Max deviation (%)'), values, strict=True):
            assert re.search(rf'{re.escape(label)}[^\n]*\s{value:.2f}\s+[✅❌]', output), (
                'The reported metric follows the samples selected for that chart'
            )
        if case == STUDY:
            x = charts[index]['x']
            ratio = np.trapezoid(candidate, x) / np.trapezoid(reference, x)
            if not re.search(rf'Area ratio[^\n]*\s{ratio:.6f}\s+[✅❌]', output):
                area_mismatches.append(BANKS[index])
    assert not area_mismatches, (
        'The reported area ratios integrate the curves on the nonuniform TOPAS axes: '
        + ', '.join(area_mismatches)
    )


def test_public_two_phase_displacements_follow_both_live_constraints():
    page = runpy.run_path(str(PUBLIC_TREE / f'{YAP}.py'))
    project = page['project']
    yap, alumina = (project.structures[name].atom_sites for name in ('yalo3', 'al2o3'))
    for leader, dependents in (
        (yap['Y'].adp_iso, (yap['Al'].adp_iso, alumina['Al1'].adp_iso)),
        (yap['O1'].adp_iso, (yap['O2'].adp_iso, alumina['O1'].adp_iso)),
    ):
        new_value = leader.value + 0.17
        leader.value = new_value
        project.analysis.calculate()
        for dependent in dependents:
            assert dependent.user_constrained and dependent.value == pytest.approx(new_value), (
                'Every declared dependent Biso follows a changed source, including across phases'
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


def test_disagreement_explains_the_cause_next_to_the_compared_range(  # noqa: PLR0914
    monkeypatch, tmp_path
):
    renderer, _ = _renderer(monkeypatch, tmp_path)
    case = next(
        case for group in renderer.records() for case in group['cases'] if case['case'] == LAB6
    )
    case = {**case, 'patterns': ['First pattern', 'Second pattern']}
    cause = 'FullProf uses a different quadrature for the axial-divergence tail.'
    outputs = []
    for grid, scale, reason in [
        ([20.13, 22.37, 24.63], 1.001, None),
        ([41.78, 42.12, 46.25], 1.25, cause),
    ]:
        reference = np.asarray([2.0, 12.0, 3.0])
        candidate = reference * scale
        data = {
            'x': grid,
            'reference': {'y': reference.tolist()},
            'candidate': {'y': candidate.tolist()},
        }
        payload = html.escape(json.dumps(data), quote=True)
        view = f'<html><head></head><body data-comparison="{payload}"></body></html>'
        outputs.append({
            'output_type': 'display_data',
            'data': {
                'text/html': f'<iframe srcdoc="{html.escape(view, quote=True)}"></iframe>',
            },
        })
        stream = io.StringIO()
        with redirect_stdout(stream):
            verify.assert_patterns_agree(
                [('FullProf', reference, candidate)],
                known_discrepancy=reason is not None,
                reason=reason,
            )
        outputs.append({'output_type': 'stream', 'text': stream.getvalue()})
    monkeypatch.setattr(renderer, 'records', lambda: [{'cases': [case]}])
    monkeypatch.setattr(renderer, '_nav_titles', lambda: {LAB6: case['title']})
    renderer.RUN.mkdir()
    (renderer.RUN / f'{LAB6}.ipynb').write_text(json.dumps({'cells': [{'outputs': outputs}]}))
    renderer.render_verification(require_outputs=True)
    page = (renderer.PAGES / f'{LAB6}.md').read_text()
    first, _, tail = page.partition('## Second pattern')
    first = first.partition('## First pattern')[2]
    second = tail.partition('## What was compared')[0]
    for section, start, end, profile, peak, ratio in [
        (first, '20.13', '24.63', '0.10 %', '0.10 %', '1.0010'),
        (second, '41.78', '46.25', '25.00 %', '25.00 %', '1.2500'),
    ]:
        cards = BeautifulSoup(section, 'html.parser').select('.ed-verification-number strong')
        assert [card.get_text() for card in cards] == [profile, peak, ratio], (
            'Each comparison displays its own three numeric results'
        )
        assert start in section and end in section, 'Each comparison states its own chart range'
    assert cause not in first and cause in second, 'The cause belongs to the failing comparison'
    assert 'warning' not in first and 'warning' in second, (
        'Only the failing chart carries the warning'
    )


@pytest.mark.parametrize('case', sorted({name for name, _ in DEVELOPER_LIMITS}))
def test_retained_profile_regressions_keep_their_agreement_bounds(
    monkeypatch, case, verification_runs
):
    if case in FITTED_DEVELOPER:
        limits = verification_runs[1][case]
    else:
        calls = []
        _record_checks(monkeypatch, calls)
        runpy.run_path(str(DEV_TREE / f'{case}.py'))
        limits = [values for _, _, values, _ in calls]
    expected = [bounds for name, bounds in DEVELOPER_LIMITS if name == case]
    assert len(limits) == len(expected), 'Retain every previously bounded developer comparison'
    for actual, previous in zip(limits, expected, strict=True):
        assert _without_widening(actual, previous), 'Preserve the effective developer bounds'


def test_pages_publisher_runs_verification_before_strict_site_build():
    workflow = yaml.safe_load((ROOT / '.github/workflows/pages.yml').read_text())['jobs']
    docs = workflow['docs']['steps']
    commands = [step.get('run', '') for step in docs]
    execute = next(
        (i for i, command in enumerate(commands) if 'verification-run' in command), None
    )
    build = next(
        (
            i
            for i, command in enumerate(commands)
            if 'site-build' in command and '--require-outputs' in command
        ),
        None,
    )
    upload = next(
        (i for i, step in enumerate(docs) if step.get('with', {}).get('path') == 'website/_build'),
        None,
    )
    assert (
        execute is not None
        and build is not None
        and upload is not None
        and execute < build < upload
    ), 'The docs artifact is built in strict mode after the verification notebooks execute'
    task = tomllib.loads((ROOT / 'pixi.toml').read_text())['tasks']['verification-run']['cmd']
    assert task[-2:] == ['website/run_notebooks.py', '--verification'], (
        'The publishing task selects the real verification notebook runner'
    )
    publish = '\n'.join(step.get('run', '') for step in workflow['publish-docs']['steps'])
    assert 'pages_update.py' in publish and 'push_deploy_branch.sh site deploy-docs' in publish, (
        'The docs artifact is assembled into the publication tree for Colab'
    )


@pytest.mark.parametrize('same_grid', [True, False], ids=['shared-grid', 'same-count'])
def test_fullprof_terminal_sample_belongs_to_its_own_reference(monkeypatch, tmp_path, same_grid):
    directory = tmp_path / 'case'
    directory.mkdir()
    monkeypatch.setattr(verify, 'bundled_reference_dir', lambda: tmp_path)
    for name, grid, values in [
        ('background.prf', [14, 15, 16], [1, 6, 0]),
        ('calculated.prf', [14, 15, 16] if same_grid else [21, 22, 23], [2, 8, 3]),
    ]:
        rows = '\n'.join(f'{x:.3f} {y:.2f}' for x, y in zip(grid, values, strict=True))
        (directory / name).write_text(f'IGOR\nWAVES TwoTheta, Icalc\nBEGIN\n{rows}\nEND\n')

    first_x, first_y = verify.load_fullprof_calc_profile('case', 'background.prf', None, 0)
    second_x, second_y = verify.load_fullprof_calc_profile('case', 'calculated.prf', None, 0)
    first, second = (
        ExperimentFactory.from_dict({
            'instrument': {'calib_d_to_tof_linear': 7000.0},
            'linked_structure': {'scale': 1.0},
        })
        for _ in range(2)
    )
    verify.use_reference_grid(first, first_x)
    verify.use_reference_grid(second, second_x)
    assert list(verify.restrict_to_included(first, first_y)) == [1, 6], (
        'Omit the background-only endpoint after loading a profile that calculates it'
    )
    assert list(verify.restrict_to_included(second, second_y)) == [2, 8, 3], (
        'Keep the calculated endpoint when another reference has the same sample count'
    )


def test_fullprof_endpoint_and_interior_detector_gap_keep_the_measured_neighbour(
    monkeypatch, tmp_path
):
    directory = tmp_path / 'case'
    directory.mkdir()
    monkeypatch.setattr(verify, 'bundled_reference_dir', lambda: tmp_path)
    (directory / 'profile.prf').write_text(
        'IGOR\nWAVES TwoTheta, Icalc\nBEGIN\n14 6\n15 0\n16 5\n17 8\n18 0\nEND\n'
    )
    x, y = verify.load_fullprof_calc_profile('case', 'profile.prf', None, 0)
    experiment = ExperimentFactory.from_dict({
        'instrument': {'calib_d_to_tof_linear': 7000.0},
        'linked_structure': {'scale': 1.0},
    })
    verify.use_reference_grid(experiment, x)
    experiment.data.intensity_meas_su = [1, 1, 0, 1, 1]

    assert list(verify.restrict_to_included(experiment, x)) == [14, 15, 17], (
        'The comparison keeps the measured neighbour and omits the dead channel and endpoint'
    )
    assert list(verify.restrict_to_included(experiment, y)) == [6, 0, 8], (
        'Zero calculated signal at the measured neighbour still contributes to the comparison'
    )
    assert list(verify.background_only_points(experiment)) == [18], (
        'The detector gap creates no FullProf endpoint on the unchanged reference grid'
    )

    reference = np.array([6, 0, 100, 8, 200])
    candidate = np.array([6, 0, -100, 8, -200])
    included = np.array([6, 0, 8])
    expected = verify.ClosenessMetrics(0, 0, 1, 1)
    for label, left, right in (
        ('Already restricted', included, included),
        ('Full arrays', reference, candidate),
    ):
        scores = verify.pattern_closeness(left, right, experiment)
        assert scores.profile_difference_percent == expected.profile_difference_percent, (
            f'{label} scores use only the fitted intensities for the RMS difference'
        )
        assert scores.max_deviation_percent == expected.max_deviation_percent, (
            f'{label} scores omit both absent calculated intensities from the peak deviation'
        )
        assert scores.intensity_ratio == expected.intensity_ratio, (
            f'{label} scores integrate the same measured stretch'
        )
        assert scores.correlation == pytest.approx(expected.correlation), (
            f'{label} scores correlate the identical included arrays'
        )
        verify.assert_patterns_agree([(label, left, right)], experiment=experiment)
