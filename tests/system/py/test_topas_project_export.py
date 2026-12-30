"""TOPAS field, profile-law, and refusal checks from a hand-written powder job."""

import ast
import hashlib
import json
import math
import operator
import re
from pathlib import Path

import numpy as np
import pytest

from tests.fixtures.project_exports import powder, surface, topas_readback

PROGRAM = 'TOPAS'
MAIN = 'project.inp'
NUMBER = r'[+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?'
OPS = {
    ast.Add: operator.add,
    ast.Sub: operator.sub,
    ast.Mult: operator.mul,
    ast.Div: operator.truediv,
    ast.Pow: operator.pow,
    ast.Lt: operator.lt,
    ast.LtE: operator.le,
    ast.Gt: operator.gt,
    ast.GtE: operator.ge,
}
FUNCTIONS = {'sin': math.sin, 'cos': math.cos, 'tan': math.tan, 'sqrt': math.sqrt, 'abs': abs}
ANGLES = [12, 19, 20, 35, 40, 50, 60, 70, 90, 100]


def topas_value(node, names):
    if isinstance(node, ast.Constant) and isinstance(node.value, (float, int)):
        return node.value
    if isinstance(node, ast.Name):
        return names[node.id.casefold()]
    if isinstance(node, ast.UnaryOp):
        value = topas_value(node.operand, names)
        return -value if isinstance(node.op, ast.USub) else value
    if isinstance(node, ast.BinOp):
        return OPS[type(node.op)](topas_value(node.left, names), topas_value(node.right, names))
    if isinstance(node, ast.Compare) and len(node.ops) == 1:
        return OPS[type(node.ops[0])](
            topas_value(node.left, names), topas_value(node.comparators[0], names)
        )
    if isinstance(node, ast.Call) and isinstance(node.func, ast.Name):
        function = node.func.id.casefold()
        return evaluate_function(function, node.args, names)
    raise ValueError(f'Unsupported TOPAS expression form {type(node).__name__}')


def evaluate_function(function, arguments, names):
    if function == 'if':
        condition, yes, no = arguments
        return topas_value(yes if topas_value(condition, names) else no, names)
    return FUNCTIONS[function](*(topas_value(arg, names) for arg in arguments))


def evaluate(expression, names):
    expression = re.sub(r'\bIf\b', 'IF', expression, flags=re.IGNORECASE).replace('^', '**')
    return topas_value(ast.parse(expression, mode='eval').body, names)


def model_values(text, angle):
    values = {'x': angle, 'th': math.radians(angle / 2), 'pi': math.pi}
    for key, number in re.findall(r'(?mi)^\s*(?:prm|local)\s+!?(\w+)\s+(' + NUMBER + r')', text):
        values[key.casefold()] = float(number)
    return values


def expression(text, field):
    observed = re.search(r'(?mi)^\s*' + field + r'\s*=\s*([^;]+);', text)
    assert observed, 'The TOPAS input states the named profile expression: ' + field
    return observed[1].strip()


def tch_width(angle, *, broadened=False):
    u, v, w, x, y = (powder.CW_WIDTHS[name] for name in 'uvwxy')
    theta = math.radians(angle / 2)
    lor = x * math.tan(theta) + y / math.cos(theta)
    variance = u * math.tan(theta) ** 2 + v * math.tan(theta) + w
    if broadened:
        lor += 0.03 * math.tan(theta) + 0.01 / math.cos(theta)
        variance += 0.0004 * math.tan(theta) ** 2 + 0.000025 / math.cos(theta) ** 2
    gaussian = math.sqrt(variance)
    width = (
        gaussian**5
        + 2.69269 * gaussian**4 * lor
        + 2.42843 * gaussian**3 * lor**2
        + 4.47163 * gaussian**2 * lor**3
        + 0.07842 * gaussian * lor**4
        + lor**5
    ) ** 0.2
    share = lor / width
    return width, 1.36603 * share - 0.47719 * share**2 + 0.11116 * share**3


def test_topas_nacl_neutron_scale_fields_and_width_laws(tmp_path):
    source = powder.write_project(tmp_path / 'Powder salt')
    export = surface.export(source, tmp_path / 'topas', PROGRAM, MAIN)
    text = export.read_text()
    assert re.search(r'(?m)^\s*neutron_data\b', text), 'The TOPAS job explicitly uses neutrons'
    assert re.search(r'\bLP_Factor\(\s*90(?:\.0*)?\s*\)', text), (
        'The neutron job uses unpolarised LP geometry'
    )
    scale = re.search(r'(?m)^\s*scale\s+(?:@\s*|!?[A-Za-z_]\w*\s+)?(' + NUMBER + r')', text)
    assert scale, 'The written TOPAS phase declares a scale parameter'
    assert float(scale[1]) == pytest.approx(0.2, rel=1e-6), (
        'The hand-worked NaCl neutron scale maps 0.4 native to 0.2 TOPAS'
    )
    assert re.search(r'(?mi)^\s*space_group\s+["\x27]?F\s*m\s*-3\s*m', text), (
        'The TOPAS cell retains the NaCl space group'
    )
    for element, biso in (('Na', 1.1), ('Cl', 0.9)):
        site = next(
            line for line in text.splitlines() if re.search(r'\bocc\s+' + element + r'\b', line)
        )
        value = re.search(r'\bbeq\s+(?:@\s*|!?[A-Za-z_]\w*\s+)?(' + NUMBER + r')', site)
        assert value and float(value[1]) == pytest.approx(biso, rel=1e-6), (
            'Each site converts native Uiso into its independently specified Biso'
        )
    points = list(export.parent.glob('*.xye'))
    assert len(points) == 1, 'There is one XYE file for the single input pattern'
    np.testing.assert_array_equal(
        np.loadtxt(points[0]),
        powder.observations('neutron'),
        err_msg='TOPAS preserves x, counts and standard uncertainty',
    )
    fwhm = expression(text, 'pv_fwhm')
    mixing = expression(text, 'pv_lor')
    for angle in ANGLES:
        values = model_values(text, angle)
        expected = tch_width(angle)
        assert (evaluate(fwhm, values), evaluate(mixing, values)) == pytest.approx(
            expected, rel=1e-6
        ), 'The exported TCH statements give the hand-calculated width and mixing at this angle'


def test_published_topas_neutron_peak_agrees_with_the_closed_form():
    receipt = Path(powder.__file__).with_name('topas_neutron_area.json')
    observed = json.loads(receipt.read_text())['nacl_200_area']
    expected = 0.2 * 6 * 26.2819 * 6.10298
    assert observed == pytest.approx(expected, rel=0.01), (
        'The independently published TOPAS (200) area agrees with the hand calculation'
    )


def test_rietx_hand_job_matches_the_native_pattern(tmp_path):
    from edi import Project  # noqa: PLC0415

    receipt = Path(powder.__file__).with_name('topas_rietx_profile.json')
    reference = json.loads(receipt.read_text())
    values = json.dumps(reference['ycalc'], separators=(',', ':')).encode()
    assert hashlib.sha256(values).hexdigest() == reference['ycalc_sha256'], (
        'The independent Rietx curve retains its recorded values and provenance'
    )
    source = powder.write_project(tmp_path / 'source')
    project = Project.load(source)
    project.analysis.calculate()
    data = project.experiments['bank'].data
    actual = np.asarray(data.intensity_calc)
    expected = np.asarray(reference['ycalc'])
    assert actual.shape == expected.shape, (
        'Both zero-cycle models calculate on the same angle grid'
    )
    rms = np.sqrt(np.mean((actual - expected) ** 2))
    assert rms <= 0.01 * max(expected), 'The native and Rietx models meet the plan profile bound'
    assert np.sum(actual - data.intensity_bkg) == pytest.approx(np.sum(expected - 10), rel=0.01), (
        'Rietx and the native model agree in background-subtracted area'
    )


def native_background(source, angles):
    from edi import Project  # noqa: PLC0415

    project = Project.load(source)
    project.analysis.calculate()
    data = project.experiments['bank'].data
    return np.asarray(data.intensity_bkg)[np.searchsorted(data.two_theta, angles)]


@pytest.mark.parametrize('point', ['first', 'middle', 'last'])
def test_topas_segments_keep_their_end_height_and_independent_directions(tmp_path, point):
    heights = {'first': 11, 'middle': 23, 'last': 37}
    sections = (
        'loop_\n_background.id\n_background.position\n_background.intensity\n'
        '1 20 11()\n2 50 23()\n3 90 37()\n'
    )
    experiment = powder.experiment_text(
        'neutron',
        overrides={
            '_background.type': 'line-segment',
            '_background.x_min': None,
            '_background.x_max': None,
        },
        sections=sections,
        background='',
    ).replace('loop_\n_background.id\n_background.order\n_background.coef\n\n', '')
    source = powder.write_project(tmp_path / 'source', experiment=experiment)
    text = surface.export(source, tmp_path / 'topas', PROGRAM, MAIN).read_text()
    terms = [term.strip() for term in re.findall(r'(?mi)^\s*fit_obj\s*=\s*([^;]+);', text)]
    assert len(terms) == 3, (
        'TOPAS writes a separate adjustable equation for every background anchor'
    )
    angles = np.asarray(ANGLES)
    expected = np.interp(angles, [20, 50, 90], [10 if name == point else 0 for name in heights])

    moved = experiment.replace(f' {heights[point]}()', f' {heights[point] + 10}()')
    moved_source = powder.write_project(tmp_path / 'moved', experiment=moved)
    native_delta = native_background(moved_source, angles) - native_background(source, angles)
    np.testing.assert_allclose(
        native_delta,
        expected,
        atol=1e-6,
        rtol=1e-6,
        err_msg='Moving the native anchor gives the same independent piecewise-linear change',
    )
    contributions = []
    for angle in angles:
        factors = model_values(text, angle)
        changed = dict(factors)
        selected = [
            name
            for name, value in factors.items()
            if name not in {'x', 'th', 'pi'} and value == heights[point]
        ]
        assert len(selected) == 1, 'Each segment height has its own free TOPAS parameter'
        changed[selected[0]] += 10
        contributions.append(
            sum(evaluate(term, changed) - evaluate(term, factors) for term in terms)
        )
    np.testing.assert_allclose(
        contributions,
        expected,
        atol=1e-6,
        rtol=1e-6,
        err_msg='Raising one anchor gives its triangle and preserves the exterior height',
    )


@pytest.mark.parametrize(
    ('mode', 'overrides', 'reason'),
    [
        ('tof', {}, r'(?i)time.of.flight|TOF'),
        (
            'neutron',
            {
                '_peak_profile.function': 'cwl_pseudo_voigt',
                '_instrument_profile.broad_lorentz_x': None,
                '_instrument_profile.broad_lorentz_y': None,
                '_instrument_profile.broad_lorentz_z': None,
            },
            r'(?i)pseudo.voigt|profile',
        ),
        (
            'xray',
            {
                '_instrument.setup_polarization_coefficient': 0.75,
                '_instrument.setup_monochromator_twotheta': 0,
            },
            r'(?i)polari',
        ),
        (
            'neutron',
            {'_absorption.type': 'cylinder-hewat', '_absorption.mu_r': 0.3},
            r'(?i)absorption',
        ),
        (
            'neutron',
            {'_instrument.calib_sample_displacement': '-0.0263429()'},
            r'sample displacement is not written to TOPAS',
        ),
    ],
    ids=['tof', 'non-tch', 'polarisation', 'absorption', 'displacement'],
)
def test_topas_names_unsupported_instrument_terms(tmp_path, mode, overrides, reason):
    source = powder.write_project(
        tmp_path / 'source', mode, experiment=powder.experiment_text(mode, overrides=overrides)
    )
    surface.refusal(source, tmp_path / 'topas', PROGRAM, reason)


@pytest.mark.parametrize('method', ['le_bail', 'pawley'])
def test_topas_refuses_extracted_intensities(tmp_path, method):
    source = powder.write_project(
        tmp_path / 'source', structure=powder.phase_text(extras=f'_structure.calc_method {method}')
    )
    surface.refusal(source, tmp_path / 'copy', PROGRAM, '(?i)' + method.replace('_', r'[\s_-]+'))


@pytest.mark.parametrize('interface', ['native', 'python'])
def test_topas_fixed_cli_matches_the_python_copy(tmp_path, interface):
    source = powder.write_project(tmp_path / 'Powder salt')
    before = powder.snapshot(source)
    path = surface.export(source, tmp_path / 'api', PROGRAM, MAIN, fixed=True)
    output = tmp_path / 'command'
    call = surface.command_export(source, output, PROGRAM, interface, fixed=True)
    assert call.returncode == 0, (
        'The CLI accepts the same TOPAS export and fixed flag: ' + call.stderr
    )
    assert (output / path.name).read_bytes() == path.read_bytes(), (
        'Both export entry points write the same TOPAS input'
    )
    assert not re.search(r'(?m)^\s*(?:scale|local|prm)\s+@', path.read_text()), (
        'The fixed TOPAS copy has no free scale or width instructions'
    )
    assert powder.snapshot(source) == before, (
        'TOPAS writes a copy without changing the open project data'
    )


def test_topas_names_magnetic_scattering_in_its_refusal(tmp_path):
    root = Path(__file__).resolve().parents[3]
    control = (
        root / 'tests/fixtures/projects/pd-neut-cwl_cosio-d20_2k/project/structures/cosio.edi'
    )
    structure = control.read_text().replace('data_cosio', 'data_salt', 1)
    source = powder.write_project(tmp_path / 'source', structure=structure)
    surface.refusal(source, tmp_path / 'copy', PROGRAM, r'(?i)magnet|moment')


@pytest.mark.parametrize('sample', ['size', 'strain'], ids=['size-uniaxial', 'strain-stephens'])
def test_topas_names_anisotropic_sample_widths_in_its_refusal(tmp_path, sample):
    structure, sections = powder.anisotropic_sample(sample)
    source = powder.write_project(
        tmp_path / 'source',
        structure=structure,
        experiment=powder.experiment_text('neutron', sections=sections),
    )
    surface.refusal(source, tmp_path / 'copy', PROGRAM, r'(?i)anisotrop|uniaxial|stephens')


def test_topas_xray_doublet_fcj_and_polarisation(tmp_path):
    settings = {
        '_peak_profile.function': 'cwl_tch_pseudo_voigt_fcj',
        '_instrument_profile.asym_fcj_sl': 0.01,
        '_instrument_profile.asym_fcj_dl': 0.02,
        '_instrument.setup_wavelength_2': 1.54439,
        '_instrument.setup_wavelength_2_to_1_ratio': 0.5,
        '_instrument.setup_polarization_coefficient': 0.3,
        '_instrument.setup_monochromator_twotheta': 0,
        '_instrument.calib_twotheta_offset': 0.03,
    }
    source = powder.write_project(
        tmp_path / 'source', 'xray', experiment=powder.experiment_text('xray', overrides=settings)
    )
    text = surface.export(source, tmp_path / 'topas', PROGRAM, MAIN).read_text()
    lp = re.search(r'\bLP_Factor\(\s*(' + NUMBER + r')\s*\)', text)
    assert lp and float(lp[1]) == pytest.approx(
        math.degrees(math.acos(math.sqrt(0.3 / 0.7))), rel=1e-6
    ), 'The TOPAS LP factor holds the independently converted tube polarisation angle'
    scale = re.search(r'(?m)^\s*scale\s+(?:@\s*|!?[A-Za-z_]\w*\s+)?(' + NUMBER + r')', text)
    assert scale and float(scale[1]) == pytest.approx(0.4 * 0.35, rel=1e-6), (
        'The X-ray scale includes the matching polarisation normalization'
    )
    assert len(re.findall(r'\bla\s+(?:!\s*)?(?:1(?:\.0*)?|0\.5)\b', text)) == 2, (
        'Both independent wavelength weights are kept in the emitted lam statements'
    )
    assert 'Finger_et_al(' in text, 'The TOPAS job emits the separate FCJ aperture statement'
    assert re.search(r'(?i)\bZero_Error\([^)]*0\.03', text), (
        'The TOPAS angular zero retains its sign'
    )


def test_topas_retains_the_lead_ion_in_its_table_spelling(tmp_path):
    source = powder.lead_ion_project(tmp_path / 'source')
    text = surface.export(source, tmp_path / 'copy', PROGRAM, MAIN).read_text()
    assert re.search(r'(?mi)^\s*site Pb1\b[^\n]*\bocc Pb\+2(?=\s|$)', text), (
        'TOPAS uses the charged lead entry in its scattering table'
    )


def test_topas_shared_phase_with_independent_bank_widths(tmp_path):
    source = topas_readback.source_project(tmp_path)
    output = surface.export(source, tmp_path / 'copy', PROGRAM, MAIN, fixed=True)
    records = re.split(r'(?m)(?=^xdd\s)', output.read_text())[1:]
    assert len(records) == 2, 'The same phase is exported in two distinct powder banks'
    for block, broadened in zip(records, (True, False), strict=True):
        fwhm = expression(block, 'pv_fwhm')
        mix = expression(block, 'pv_lor')
        for angle in ANGLES:
            values = model_values(block, angle)
            assert (evaluate(fwhm, values), evaluate(mix, values)) == pytest.approx(
                tch_width(angle, broadened=broadened), rel=1e-6
            ), 'The phase widths follow S6 independently in each bank'


def test_topas_ordinary_export_matches_the_hand_calibration_and_background(tmp_path):
    source = topas_readback.ordinary_source(tmp_path)
    text = surface.export(source, tmp_path / 'topas', PROGRAM, MAIN).read_text()
    assert topas_readback.ordinary_statements(text) == 10, (
        'The free export matches all hand-written calibration, FCJ and background statements'
    )


@pytest.mark.parametrize('background', ['bkg', 'fit_obj'], ids=['chebyshev', 'line-segment'])
def test_topas_notes_name_the_statements_the_job_uses(tmp_path, background):
    if background == 'bkg':
        source = powder.write_project(tmp_path / 'source')
    else:
        source = topas_readback.ordinary_source(tmp_path)
    job = surface.export(source, tmp_path / 'topas', PROGRAM, MAIN)
    assert re.search(rf'(?m)^\s*{background}\b', job.read_text()), (
        'The job writes the background of this project with its own TOPAS statement'
    )
    notes = (job.parent / 'export_notes.txt').read_text(encoding='utf-8')
    headings = r'(?m)^(?:Converted|Calculated differently in TOPAS|Not checked):\n'
    sections = [
        [line for line in section.splitlines() if line]
        for section in re.split(headings, notes)[1:]
    ]
    # One word of each note: the data, the peak, the background, the scale and the followers.
    expected = [
        ['.xye', 'pv_fwhm', background, 'LP_Factor', 'equation'],
        ['convolution_step', 'lh 1e-06', 'scattering factors'],
        ['TOPAS'],
    ]
    assert [len(section) for section in sections] == [len(words) for words in expected], (
        'Each section of the notes has one line per conversion, difference and missing check'
    )
    for section, words in zip(sections, expected, strict=True):
        for line, word in zip(section, words, strict=True):
            assert word in line, 'The note names the TOPAS statement or the topic: ' + word


def test_topas_writes_beta_as_u_and_keeps_free_tensor_directions(tmp_path):
    source = powder.beta_source(tmp_path / 'source')
    text = surface.export(source, tmp_path / 'topas', PROGRAM, MAIN).read_text()
    atom = next(line.strip() for line in text.splitlines() if line.strip().startswith('site Na1 '))
    components = re.findall(rf'\bu(\d\d)\s+({NUMBER}|\w+\s+{NUMBER})', atom)
    assert [index for index, _ in components] == list(powder.TENSOR_INDICES), (
        'TOPAS writes all six anisotropic U fields of the source beta atom'
    )
    assert [len(field.split()) for _, field in components] == [2, 1, 1, 2, 1, 1], (
        'Only the two free beta components receive adjustable TOPAS parameters'
    )
    assert [float(field.split()[-1]) for _, field in components] == pytest.approx(
        powder.beta_as_u(), rel=1e-6
    ), 'TOPAS uses the reciprocal lengths for the nonzero diagonal and off-diagonal components'


def test_topas_independent_readback_receipt_has_both_banks_and_published_profiles():
    receipt_file = Path(topas_readback.__file__).with_name('topas_readback.json')
    receipt = json.loads(receipt_file.read_text())
    assert receipt['pytopas_revision'] == topas_readback.PYTOPAS_REVISION, (
        'The emitted grammar statements were parsed with the pinned pytopas'
    )
    assert receipt['rietx_revision'] == topas_readback.RIETX_REVISION, (
        'The emitted structures and published controls use the pinned rietx'
    )
    assert [(row['dataset'], row['phase'], row['scale']) for row in receipt['banks']] == [
        ('bank', 'salt', 0.2),
        ('bank2', 'salt', 0.15),
    ], 'The shared phase retains the two independently converted scales'
    assert all(row['grammar'] == ['xdd', 'bkg', 'formula', 'scale'] for row in receipt['banks']), (
        'Every bank has independent grammar results for data, background, geometry and scale'
    )
    assert receipt['ordinary_hand_statements'] == 11, (
        'pytopas reads the hand and emitted calibration, FCJ and background statements'
    )
    published = receipt['published_topas64_v6']
    assert [row['case'] for row in published] == [
        'nacl_neutron',
        'nacl_xray',
        'nacl_pspline',
        'widths_str',
    ], 'The independent run covers all four published TOPAS-64 v6 controls'
    assert all(0 <= row['max_over_peak'] <= 0.01 for row in published[:3]), (
        'The published NaCl curves meet the independent rietx comparisons'
    )
    assert published[3]['passed'], 'The published width convolution passes its reference check'
