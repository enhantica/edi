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
    if args.rietx_source:
        receipt['published_topas64_v6'] = check_published(args.rietx_source.resolve())
    args.output.write_text(json.dumps(receipt, indent=2) + '\n')


if __name__ == '__main__':
    main()
