"""Generate the hand-authored X-ray control in MAUD 3.06, with no GUI.

Pass --replay to compare a candidate project with the independent FilePar job
and --native-check to check the plan's conversion bounds with edi's calculation.
"""

import argparse
import hashlib
import json
import subprocess
import tempfile
from pathlib import Path
from zipfile import ZipFile

import numpy as np

from tests.fixtures.project_exports import powder

RELEASE = '3.06'
CASES = ('plain', 'broadened', 'doublet', 'two-phases')
RELEASE_SHA256 = '628a8470a8ae48772177c9ebae388c1eb57f0b97e3a3e6ddfcffbcb07a19e3d5'


def cif_text(cell=powder.CELL, name='salt'):
    atoms = '\n'.join(
        f'{label} {element} {x} {x} {x} 1 {uiso} Uiso' for label, element, x, uiso in powder.ATOMS
    )
    return f"""data_{name}
_cell_length_a {cell}
_cell_length_b {cell}
_cell_length_c {cell}
_cell_angle_alpha 90
_cell_angle_beta 90
_cell_angle_gamma 90
_space_group_name_H-M_alt 'F m -3 m'
loop_
_atom_site_label
_atom_site_type_symbol
_atom_site_fract_x
_atom_site_fract_y
_atom_site_fract_z
_atom_site_occupancy
_atom_site_U_iso_or_equiv
_atom_site_adp_type
{atoms}
"""


def seed_resources(maud, work):
    # The headless run uses the release's own tables and avoids first-run unpacking in Java.
    documents = work / 'maud/doc'
    documents.mkdir(parents=True, exist_ok=True)
    with ZipFile(maud / 'lib/Files.jar') as resources:
        for name in resources.namelist():
            if name.startswith('files/') and not name.endswith('/'):
                target = documents / Path(name).name
                target.write_bytes(resources.read(name))
    with ZipFile(maud / 'lib/ij.jar') as imagej:
        (documents / 'IJ_Props.txt').write_bytes(imagej.read('IJ_Props.txt'))


def headless_profile(maud, work, template, *inputs):
    result = work / 'profile.xye'
    jars = sorted(path for path in (maud / 'lib').glob('*.jar') if not path.name.startswith('.'))
    classpath = ':'.join(str(path) for path in jars)
    runner = Path(__file__).with_name('MaudProfile.java')
    subprocess.run(
        [
            maud / 'jdk/bin/java',
            '--enable-native-access=ALL-UNNAMED',
            '--add-opens',
            'java.base/java.net=ALL-UNNAMED',
            '-Djava.awt.headless=true',
            f'-Duser.home={work}',
            '-cp',
            classpath,
            runner,
            template,
            result,
            *inputs,
        ],
        cwd=maud,
        check=True,
        timeout=30,
    )
    x, y, background = np.loadtxt(result).T
    return x, y - background


def reference(maud, work, case):
    template = work / 'default.par'
    with ZipFile(maud / 'lib/Examples.jar') as examples:
        template.write_bytes(examples.read('examples/default.par'))
    cif = work / 'salt.cif'
    cif.write_text(cif_text())
    data = work / 'hand.xy'
    np.savetxt(data, powder.observations('xray'), fmt='%.17g')
    if case == 'two-phases':
        second = work / 'second.cif'
        second.write_text(cif_text(6.1, 'second'))
        return headless_profile(maud, work, template, cif, data, case, second)
    return headless_profile(maud, work, template, cif, data, case)


def native_source(directory, case):
    sections = ''
    if case == 'broadened':
        sections = (
            'loop_\n_microstructure.structure_id\n_microstructure.size_model\n'
            '_microstructure.size_lorentz\n_microstructure.strain_model\n'
            '_microstructure.strain_gauss\nsalt isotropic 0.1 isotropic 0.01\n'
        )
    overrides = {
        '_instrument.setup_polarization_coefficient': 0.5,
        '_instrument.setup_monochromator_twotheta': 26.35,
        '_instrument_profile.broad_lorentz_x': 0,
        '_instrument_profile.broad_lorentz_y': 0,
        '_peak_profile.cutoff_widths': 60,
    }
    if case == 'doublet':
        overrides.update({
            '_instrument.setup_wavelength_2': 1.54439,
            '_instrument.setup_wavelength_2_to_1_ratio': 0.5,
        })
    links = 'salt 0.4()\nsecond 0.22' if case == 'two-phases' else 'salt 0.4()'
    experiment = powder.experiment_text(
        'xray', overrides=overrides, sections=sections, links=links, background='1 0 0'
    )
    source = powder.write_project(directory, 'xray', experiment=experiment)
    if case == 'two-phases':
        second = powder.phase_text('second').replace(str(powder.CELL), '6.1')
        (source / 'structures/second.edi').write_text(second)
    return source


def native_control(source):
    from edi import Project  # noqa: PLC0415

    project = Project.load(source)
    project.analysis.calculate()
    data = project.experiments['bank'].data
    return np.asarray(data.two_theta), np.asarray(data.intensity_calc) - data.intensity_bkg


def compare(hand, trial):
    x, y = hand
    other_x, other_y = trial
    np.testing.assert_array_equal(other_x, x, err_msg='Both outputs retain the measured grid')
    difference = other_y - y
    return {
        'max_over_peak': float(np.max(np.abs(difference)) / max(y)),
        'rms_over_peak': float(np.sqrt(np.mean(difference**2)) / max(y)),
        'net_area_relative_error': float(abs(np.sum(difference)) / np.sum(y)),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('maud_install', type=Path)
    parser.add_argument('output', type=Path)
    emit = parser.add_mutually_exclusive_group()
    emit.add_argument('--replay', type=Path)
    emit.add_argument('--edi-cli', type=Path)
    parser.add_argument('--native-check', action='store_true')
    parser.add_argument('--case', choices=CASES, default='plain')
    args = parser.parse_args()
    maud = args.maud_install.resolve()
    with tempfile.TemporaryDirectory() as work:
        root = Path(work)
        seed_resources(maud, root)
        hand = reference(maud, root, args.case)
        source = native_source(root / 'source', args.case)
        candidate = args.replay
        if args.edi_cli:
            candidate = root / 'edi-export/project.par'
            subprocess.run(
                [args.edi_cli.resolve(), 'export', 'MAUD', source, candidate.parent, '--fixed'],
                check=True,
                timeout=15,
            )
        x, y = hand
        values = json.dumps(y.tolist(), separators=(',', ':'))
        receipt = {
            'case': args.case,
            'maud': RELEASE,
            'release_sha256': RELEASE_SHA256,
            'cycles': 0,
            'monochromator': 26.35,
            'points': len(x),
            'ycalc_sha256': hashlib.sha256(values.encode()).hexdigest(),
            'ycalc': json.loads(values),
        }
        if args.native_check:
            receipt['native'] = compare(hand, native_control(source))
        if candidate:
            receipt['emitted_sha256'] = hashlib.sha256(candidate.read_bytes()).hexdigest()
            receipt['replay'] = compare(hand, headless_profile(maud, root, candidate.resolve()))
    args.output.write_text(json.dumps(receipt, separators=(',', ':'), allow_nan=False) + '\n')
    if receipt.get('replay', {}).get('max_over_peak', 0) > 1e-4:
        raise SystemExit('The emitted MAUD job exceeds the same-job profile bound')
    if (
        max(
            receipt.get('native', {}).get(key, 0)
            for key in ('rms_over_peak', 'net_area_relative_error')
        )
        > 0.01
    ):
        raise SystemExit('MAUD conversion exceeds the 1% profile or area bound')


if __name__ == '__main__':
    main()
