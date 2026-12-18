"""TOPAS field, profile-law, and refusal checks from a hand-written powder job."""

import ast
import json
import math
import operator
import re
from pathlib import Path

import numpy as np
import pytest

from tests.fixtures.project_exports import powder, surface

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


def tch_width(angle):
    u, v, w, x, y = (powder.CW_WIDTHS[name] for name in 'uvwxy')
    theta = math.radians(angle / 2)
    lor = x * math.tan(theta) + y / math.cos(theta)
    gaussian = math.sqrt(u * math.tan(theta) ** 2 + v * math.tan(theta) + w)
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
        'TOPAS writes a separately refinable equation for every background anchor'
    )
    knot_values = {'first': [1, 0, 0], 'middle': [0, 1, 0], 'last': [0, 0, 1]}[point]
    angles = np.asarray(ANGLES)
    expected = 10 * np.interp(angles, [20, 50, 90], knot_values)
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
    ],
    ids=['tof', 'non-tch', 'polarisation', 'absorption'],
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
    control = root / 'docs/user/cli/pd-neut-cwl_cosio-d20_2k/project/structures/cosio.edi'
    structure = control.read_text().replace('data_cosio', 'data_salt', 1)
    source = powder.write_project(tmp_path / 'source', structure=structure)
    surface.refusal(source, tmp_path / 'copy', PROGRAM, r'(?i)magnet|moment')


@pytest.mark.parametrize(('sample', 'model'), [('size', 'uniaxial'), ('strain', 'stephens')])
def test_topas_names_anisotropic_sample_widths_in_its_refusal(tmp_path, sample, model):
    sections = (
        f'loop_\n_microstructure.structure_id\n_microstructure.{sample}_model\nsalt {model}\n'
    )
    experiment = powder.experiment_text('neutron', sections=sections)
    source = powder.write_project(tmp_path / 'source', experiment=experiment)
    surface.refusal(source, tmp_path / 'copy', PROGRAM, r'(?i)anisotrop|uniaxial|stephens')
