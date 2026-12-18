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
RELEASE_SHA256 = '628a8470a8ae48772177c9ebae388c1eb57f0b97e3a3e6ddfcffbcb07a19e3d5'


def cif_text():
    atoms = '\n'.join(
        f'{label} {element} {x} {x} {x} 1 {uiso} Uiso' for label, element, x, uiso in powder.ATOMS
    )
    return f"""data_salt
_cell_length_a 5.6402
_cell_length_b 5.6402
_cell_length_c 5.6402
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


def reference(maud, work):
    template = work / 'default.par'
    with ZipFile(maud / 'lib/Examples.jar') as examples:
        template.write_bytes(examples.read('examples/default.par'))
    cif = work / 'salt.cif'
    cif.write_text(cif_text())
    data = work / 'hand.xy'
    np.savetxt(data, powder.observations('xray'), fmt='%.17g')
    return headless_profile(maud, work, template, cif, data)


def native_control(work):
    from edi import Project  # noqa: PLC0415

    experiment = powder.experiment_text(
        'xray',
        overrides={
            '_instrument.setup_polarization_coefficient': 0.5,
            '_instrument.setup_monochromator_twotheta': 0,
            '_instrument_profile.broad_lorentz_x': 0,
            '_instrument_profile.broad_lorentz_y': 0,
        },
        background='1 0 0',
    )
    source = powder.write_project(work / 'source', 'xray', experiment=experiment)
    project = Project.load(source)
    project.analysis.calculate()
    data = project.experiments['bank'].data
    return np.asarray(data.two_theta), np.asarray(data.intensity_calc) - data.intensity_bkg


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('maud_install', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--replay', type=Path)
    parser.add_argument('--native-check', action='store_true')
    args = parser.parse_args()
    maud = args.maud_install.resolve()
    with tempfile.TemporaryDirectory() as work:
        root = Path(work)
        x, y = reference(maud, root)
        if args.replay:
            candidate_x, candidate_y = headless_profile(maud, root, args.replay.resolve())
            np.testing.assert_array_equal(
                candidate_x, x, err_msg='MAUD must keep the authored grid'
            )
            np.testing.assert_allclose(
                candidate_y,
                y,
                rtol=0,
                atol=1e-4 * max(y),
                err_msg='The emitted and independently authored MAUD jobs must agree',
            )
        if args.native_check:
            native_x, native_y = native_control(root)
            np.testing.assert_array_equal(
                native_x, x, err_msg='Both engines must use the same grid'
            )
            rms = np.sqrt(np.mean((native_y - y) ** 2)) / max(y)
            area_ratio = np.sum(native_y) / np.sum(y)
            print(
                f'MAUD conversion control: RMS/MAUD peak {rms:.10g}, '
                f'native/MAUD area {area_ratio:.10g}'
            )
            if rms > 0.01 or abs(area_ratio - 1) > 0.01:
                raise SystemExit('MAUD conversion exceeds the plan profile or area bound of 1%')
    values = json.dumps(y.tolist(), separators=(',', ':'))
    args.output.write_text(
        json.dumps(
            {
                'maud': RELEASE,
                'release_sha256': RELEASE_SHA256,
                'points': len(x),
                'ycalc_sha256': hashlib.sha256(values.encode()).hexdigest(),
                'ycalc': json.loads(values),
            },
            separators=(',', ':'),
        )
        + '\n'
    )


if __name__ == '__main__':
    main()
