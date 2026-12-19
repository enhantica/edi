"""Read an emitted TOPAS job with pinned pytopas and rietx.

Run with their source trees and dependencies on PYTHONPATH. Pass an edi CLI
to create the emitted job from the shared-phase control.
"""

import argparse
import hashlib
import json
import re
import runpy
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

import numpy as np

from tests.fixtures.project_exports import powder

PYTOPAS_REVISION = '12f13e847125a5744000b6d9871c410fdca7ca4a'
RIETX_REVISION = 'c40be3a7ba0f85ddd4166deee621c0e26751cdc2'
BANKS = (
    ('bank', 'neutron', 0.4, 0.2, 90.0, [(1.0, 2.4)]),
    ('bank2', 'xray', 0.6, 0.15, 26.35, [(1.0, 1.54056), (0.5, 1.54439)]),
)
UNSIGNED_NUMBER = r'(?:\d+(?:\.\d*)?|\.\d+)(?:[Ee][+-]?\d+)?'
NUMBER = rf'[+-]?{UNSIGNED_NUMBER}'

# TOPAS-64 input forms and the S7, S8 and S12 worked values.
ORDINARY_HAND_JOB = {
    'Zero_Error': ('Zero_Error(zero, 0.03)',),
    'Specimen_Displacement': ('Specimen_Displacement(displacement, 0.05)',),
    'Finger_et_al': ('Finger_et_al(=sample;, =detector;)',),
    'fit_obj': (
        'fit_obj = first*If(X < 20, 1, If(X < 50, (50 - X)/30, 0));',
        'fit_obj = middle*If(X < 20, 0, If(X < 50, (X - 20)/30, If(X < 90, (90 - X)/40, 0)));',
        'fit_obj = last*If(X < 50, 0, If(X < 90, (X - 50)/40, 1));',
    ),
}
FREE_PARAMETERS = {'sample': 4.35, 'detector': 8.7, 'first': 10, 'middle': 14, 'last': 12}
PARAMETER_ROLES = (*FREE_PARAMETERS, 'zero', 'displacement')
TOKEN = re.compile(rf'{UNSIGNED_NUMBER}|[A-Za-z_]\w*|[^\s]')


def ordinary_source(root):
    sections = (
        'loop_\n_background.id\n_background.position\n_background.intensity\n'
        '1 20 10()\n2 50 14()\n3 90 12()\n'
    )
    experiment = powder.experiment_text(
        'neutron',
        overrides={
            '_peak_profile.function': 'cwl_tch_pseudo_voigt_fcj',
            '_instrument_profile.asym_fcj_sl': '0.01()',
            '_instrument_profile.asym_fcj_dl': '0.02()',
            '_instrument.calib_twotheta_offset': '0.03()',
            '_instrument.calib_sample_displacement': '-0.0263429()',
            '_background.type': 'line-segment',
            '_background.x_min': None,
            '_background.x_max': None,
        },
        sections=sections,
        background='',
    ).replace('loop_\n_background.id\n_background.order\n_background.coef\n\n', '')
    return powder.write_project(root / 'ordinary-source', experiment=experiment)


def match_statement(actual, hand):
    actual_tokens = TOKEN.findall(actual)
    hand_tokens = TOKEN.findall(hand)
    form = hand_tokens[0]
    if len(actual_tokens) != len(hand_tokens):
        raise ValueError(f'{form} must have the argument and operator layout of the hand job')
    parameters = {}
    for value, reference in zip(actual_tokens, hand_tokens, strict=True):
        if reference in PARAMETER_ROLES:
            if not re.fullmatch(r'[A-Za-z_]\w*', value):
                raise ValueError(f'{form} must use a free named parameter for {reference}')
            parameters[reference] = value
        elif re.fullmatch(NUMBER, reference):
            if not re.fullmatch(NUMBER, value) or not np.isclose(
                float(value), float(reference), rtol=1e-6, atol=0
            ):
                raise ValueError(f'{form} must preserve the hand job value {reference}')
        elif value != reference:
            raise ValueError(f'{form} must preserve the hand job token {reference!r}')
    return parameters


def ordinary_statements(text, *, parse=None):
    lines = [line.strip() for line in text.splitlines()]
    parameters = {}
    matched = []
    for form, expected in ORDINARY_HAND_JOB.items():
        emitted = [line for line in lines if re.match(rf'{form}\b', line)]
        if len(emitted) != len(expected):
            raise ValueError(f'The job must write {len(expected)} {form} statement(s)')
        for actual, hand in zip(emitted, expected, strict=True):
            parameters.update(match_statement(actual, hand))
            matched.append((actual, hand))

    if len(set(parameters.values())) != len(PARAMETER_ROLES):
        raise ValueError('The ordinary TOPAS job must keep every free direction independent')
    for role, value in FREE_PARAMETERS.items():
        name = parameters[role]
        declarations = [line for line in lines if re.match(rf'prm\s+!?{name}\b', line)]
        if len(declarations) != 1:
            raise ValueError(f'The ordinary TOPAS job must declare {role} exactly once')
        declaration = re.fullmatch(rf'prm\s+{name}\s+({NUMBER})', declarations[0])
        if not declaration or not np.isclose(float(declaration[1]), value, rtol=1e-6, atol=0):
            raise ValueError(f'The free parameter used for {role} must keep its hand job value')
        matched.append((declarations[0], f'prm {role} {value}'))

    if parse is not None:
        for actual, hand in matched:
            left, right = parse(actual), parse(hand)
            if left[0] != 'topas' or right[0] != 'topas' or left[1][0] != right[1][0]:
                raise ValueError(f'pytopas must read the emitted and hand forms of {hand}')
    return len(matched)


def source_project(root):
    widths = (
        'loop_\n_microstructure.structure_id\n_microstructure.size_model\n'
        '_microstructure.size_lorentz\n_microstructure.size_gauss\n'
        '_microstructure.strain_model\n_microstructure.strain_lorentz\n'
        '_microstructure.strain_gauss\nsalt isotropic 0.01 0.000025 isotropic 0.03 0.0004\n'
    )
    source = powder.write_project(
        root / 'source', experiment=powder.experiment_text('neutron', sections=widths)
    )
    second = powder.experiment_text(
        'xray',
        'bank2',
        links='salt 0.6()',
        overrides={
            '_instrument.setup_wavelength_2': 1.54439,
            '_instrument.setup_wavelength_2_to_1_ratio': 0.5,
            '_instrument.setup_polarization_coefficient': 0.5,
            '_instrument.setup_monochromator_twotheta': 26.35,
        },
    )
    (source / 'experiments/bank2.edi').write_text(second)
    return source


def read_structure(model, dataset):
    from rietx.io.projects.topas import to_structure  # noqa: PLC0415

    (phase,) = to_structure(model, dataset=dataset).phases
    if phase.name != 'salt':
        raise ValueError('The shared phase must occur in both datasets')
    if phase.space_group.replace(' ', '') != 'Fm-3m':
        raise ValueError('The structure reader must preserve the NaCl setting')
    cell = tuple(
        getattr(phase.cell, name).value for name in ('a', 'b', 'c', 'alpha', 'beta', 'gamma')
    )
    np.testing.assert_allclose(cell, [powder.CELL] * 3 + [90] * 3, rtol=1e-6)
    if [atom.label for atom in phase.atoms] != [site[0] for site in powder.ATOMS]:
        raise ValueError('The shared phase loses an atom in the structure reader')
    for atom, (_, _, coord, uiso) in zip(phase.atoms, powder.ATOMS, strict=True):
        actual = [getattr(atom, name).value for name in ('x', 'y', 'z', 'occ', 'biso')]
        np.testing.assert_allclose(actual, [coord] * 3 + [1, uiso * 8 * np.pi**2], rtol=1e-6)
    return phase.scale.value


def statements(block, name, scale, angle):
    from pytopas import TOPASParser  # noqa: PLC0415

    # Compare named statements independently of whitespace and parameter spelling.
    found = re.findall(r'(?m)^\s*(xdd .*|bkg .*|scale .*|LP_Factor\(.*\))$', block)
    expected = [
        f'xdd "{name}.xye" xye_format',
        'bkg 10.0',
        f'LP_Factor({angle})',
        f'scale {scale}',
    ]
    tags = ('xdd', 'bkg', 'formula', 'scale')
    if len(found) != len(expected):
        raise ValueError('The emitted bank must have its data, background, geometry and scale')
    for actual, hand, tag in zip(found, expected, tags, strict=True):
        left = TOPASParser.parse(actual.strip())
        right = TOPASParser.parse(hand)
        if left[0] != 'topas' or left[1][0] != tag or right[1][0] != tag:
            raise ValueError(f'pytopas did not parse the {tag} statement')
        if tag == 'xdd':
            if left != right:
                raise ValueError('The two jobs must refer to the same XYE dataset')
        else:
            fields = r'[-+]?[0-9]+(?:\.[0-9]+)?(?:[eE][-+]?[0-9]+)?'
            np.testing.assert_allclose(
                [float(f) for f in re.findall(fields, actual)],
                [float(f) for f in re.findall(fields, hand)],
                rtol=1e-6,
                err_msg=f'The {tag} statement must preserve its authored setting',
            )
    return list(tags)


def check_published(rietx_source):
    subprocess.run(
        [
            sys.executable,
            '-m',
            'pytest',
            '--noconftest',
            '-p',
            'no:cacheprovider',
            '-o',
            'addopts=',
            '-q',
            'tests/test_topas_whole_input.py::test_the_neutron_case_is_what_topas_computes',
            'tests/test_topas_whole_input.py::test_the_xray_case_is_what_topas_computes',
            'tests/test_topas_whole_input.py::test_the_pspline_case_is_what_topas_computes',
            'tests/test_projects_topas.py::test_topas_convolves_the_written_width_lines',
        ],
        cwd=rietx_source,
        check=True,
        timeout=20,
    )
    controls = runpy.run_path(rietx_source / 'tests/topas_export_cases.py')
    profiles = []
    for case in ('nacl_neutron', 'nacl_xray', 'nacl_pspline', 'widths_str'):
        path = rietx_source / f'tests/data/topas_export_{case}_ycalc.txt'
        row = {'case': case, 'published_sha256': hashlib.sha256(path.read_bytes()).hexdigest()}
        if case == 'widths_str':
            row['passed'] = True
        else:
            model, _ = controls[f'case_{case}']()
            x, y = np.loadtxt(path, unpack=True)
            trial = np.asarray(model.predict(x))
            row.update(points=len(x), max_over_peak=float(np.max(np.abs(trial - y)) / max(trial)))
        profiles.append(row)
    return profiles


def replay(path):
    from rietx.io.projects.topas import read_topas_inp  # noqa: PLC0415

    text = path.read_text()
    model = read_topas_inp(path)
    if model.n_datasets != len(BANKS) or model.data_files != ['bank.xye', 'bank2.xye']:
        raise ValueError('The independent reader must see both shared-phase powder datasets')
    blocks = re.split(r'(?m)(?=^xdd\s)', text)[1:]
    result = []
    for dataset, (block, bank) in enumerate(zip(blocks, BANKS, strict=True)):
        name, mode, _, scale, angle, lines = bank
        path_xye = path.with_name(model.data_files[dataset])
        np.testing.assert_array_equal(np.loadtxt(path_xye), powder.observations(mode))
        grammar = statements(block, name, scale, angle)
        np.testing.assert_allclose(read_structure(model, dataset), scale, rtol=1e-6)
        radiation = re.findall(r'\bla\s+(\S+)\s+lo\s+(\S+)', block)
        np.testing.assert_allclose([[float(a), float(b)] for a, b in radiation], lines, rtol=1e-6)
        if ('neutron_data' in block) != (mode == 'neutron'):
            raise ValueError('Each dataset must retain its radiation probe')
        result.append({
            'dataset': name,
            'phase': 'salt',
            'scale': scale,
            'lp_factor': angle,
            'grammar': grammar,
            'xye_sha256': hashlib.sha256(path_xye.read_bytes()).hexdigest(),
        })
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    inputs = parser.add_mutually_exclusive_group(required=True)
    inputs.add_argument('--edi-cli', type=Path)
    inputs.add_argument('--replay', type=Path)
    parser.add_argument('--rietx-source', type=Path)
    args = parser.parse_args()
    with TemporaryDirectory() as work:
        root = Path(work)
        path = args.replay
        if args.edi_cli:
            path = root / 'copy/project.inp'
            subprocess.run(
                [
                    args.edi_cli.resolve(),
                    'export',
                    'TOPAS',
                    source_project(root),
                    path.parent,
                    '--fixed',
                ],
                check=True,
                timeout=15,
            )
        receipt = {
            'pytopas_revision': PYTOPAS_REVISION,
            'rietx_revision': RIETX_REVISION,
            'inp_sha256': hashlib.sha256(path.read_bytes()).hexdigest(),
            'banks': replay(path),
        }
        if args.edi_cli:
            from pytopas import TOPASParser  # noqa: PLC0415

            ordinary = root / 'ordinary'
            subprocess.run(
                [args.edi_cli.resolve(), 'export', 'TOPAS', ordinary_source(root), ordinary],
                check=True,
                timeout=15,
            )
            receipt['ordinary_hand_statements'] = ordinary_statements(
                (ordinary / 'project.inp').read_text(), parse=TOPASParser.parse
            )
    if args.rietx_source:
        receipt['published_topas64_v6'] = check_published(args.rietx_source.resolve())
    args.output.write_text(json.dumps(receipt, indent=2) + '\n')


if __name__ == '__main__':
    main()
