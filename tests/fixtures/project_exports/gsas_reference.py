"""Build and calculate hand-written CW and TOF jobs with the pinned GSAS-II engine.

From the edi root, use the Python in tools/deps/gsas-ii to run this module.
Pass an exported project as --replay to calculate it with the same reader and
compare its profile against the independently constructed job.
"""

import argparse
import hashlib
import json
import math
import tempfile
from pathlib import Path

import numpy as np
from GSASII import GSASIIscriptable, GSASIIstrMath

from tests.fixtures.project_exports.powder import (
    ATOMS,
    BANK,
    CELL,
    CW_WIDTHS,
    DIFC,
    SCALE,
    TOF_WIDTHS,
    observations,
)

REVISION = '46b3d7b541d344f9506848c37b35737b1a87ddac'


def phase_cif():
    cell = '\n'.join(f'_cell_length_{axis} {CELL}' for axis in 'abc')
    atoms = '\n'.join(
        f'{label} {element} {x} {x} {x} 1 {uiso} Uiso' for label, element, x, uiso in ATOMS
    )
    return f"""data_salt
_space_group_name_H-M_alt 'F m -3 m'
{cell}
_cell_angle_alpha 90
_cell_angle_beta 90
_cell_angle_gamma 90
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


def instrument(mode):
    if mode == 'tof':
        return {
            'Type': 'PNT',
            'Bank': 1,
            'fltPath': DIFC / (505.632 * math.sin(math.radians(BANK / 2))),
            '2-theta': BANK,
            'difC': DIFC,
            'difA': -1.54,
            'difB': 0,
            'Zero': 0,
            'alpha': TOF_WIDTHS['rise_alpha_1'],
            'beta-0': TOF_WIDTHS['decay_beta_0'],
            'beta-1': TOF_WIDTHS['decay_beta_1'],
            'beta-q': 0,
            'sig-0': TOF_WIDTHS['broad_gauss_sigma_0'],
            'sig-1': TOF_WIDTHS['broad_gauss_sigma_1'],
            'sig-2': TOF_WIDTHS['broad_gauss_sigma_2'],
            'sig-q': 0,
            'X': TOF_WIDTHS['broad_lorentz_gamma_1'],
            'Y': TOF_WIDTHS['broad_lorentz_gamma_2'],
            'Z': TOF_WIDTHS['broad_lorentz_gamma_0'],
        }
    gaussian = {k.upper(): CW_WIDTHS[k] * 10000 / (8 * math.log(2)) for k in 'uvw'}
    return {
        'Type': 'PNC',
        'Bank': 1,
        'Lam': 2.4,
        'Zero': 0,
        'Polariz.': 0,
        'Azimuth': 0,
        'SH/L': 0,
        'X': 100 * CW_WIDTHS['y'],
        'Y': 100 * CW_WIDTHS['x'],
        'Z': 100 * CW_WIDTHS['z'],
        **gaussian,
    }


def hand_job(directory, mode):
    project = GSASIIscriptable.G2Project(newgpx=str(directory / 'hand.gpx'))
    cif = directory / 'salt.cif'
    cif.write_text(phase_cif())
    phase = project.add_phase(str(cif), phasename='salt', fmthint='CIF')
    points = np.asarray(observations(mode), dtype=np.float64)
    measured = directory / 'bank.xye'
    np.savetxt(measured, points)
    parameters = {key: [value, value, 0] for key, value in instrument(mode).items()}
    bank = project.add_powder_histogram(
        str(measured), [parameters, {}], phases=[phase], fmthint='Topas xye'
    )
    # The XYE reader treats TOF abscissae as edges. The job starts at the given bin centres.
    x, counts, sigma = points.T
    bank.data['data'][1] = [
        x,
        counts,
        1 / sigma**2,
        *[np.zeros_like(x) for _ in range(3)],
    ]
    bank.data['Limits'] = [(x[0], x[-1]), [x[0], x[-1]]]
    bank.SampleParameters['Scale'] = [
        SCALE * CELL**3 * (1 if mode == 'tof' else 100),
        False,
    ]
    bank.set_refinements({
        'Background': {
            'type': 'chebyschev-1',
            'coeffs': [10.0],
            'no. coeffs': 1,
            'refine': False,
        }
    })
    phase.setSampleProfile(bank, 'size', 'isotropic', 1e6, LGmix=1.0)
    phase.setSampleProfile(bank, 'microstrain', 'isotropic', 0.0, LGmix=1.0)
    return project


def profile(project):
    project.data['Controls']['data']['max cyc'] = 0
    project.do_refinements([{}])
    bank = project.histograms()[0]
    return np.asarray(bank.getdata('ycalc')).tolist()


def check_beam_factor_motion():
    # Keep d and 2-theta fixed in the separate width calculation. These are
    # coefficient changes, independent of the simultaneous peak-position shift.
    controls = {'p:SizeType': 'isotropic', 'p:MustrainType': 'isotropic'}
    parameters = {'p:Size;mx': 1.0, 'p:Mustrain;i': 0.0, 'p:Mustrain;mx': 1.0}
    theta = math.radians(30)
    reflection = [1, 0, 0, 1, 1.0, 60]
    for mode in ('neutron', 'tof'):
        tof = mode == 'tof'
        controls['h:histType'] = 'PNT' if tof else 'PNC'
        parameters['p:Size;i'] = 1e-4 * DIFC / 0.75 if tof else 1.8 * 2.4 / (math.pi * 1.0)
        widths = []
        for factor in (1, 1.01):
            parameters['h:difC'] = DIFC * factor
            _, gamma = GSASIIstrMath.GetSampleSigGam(
                reflection, 0, 2.4 * factor, None, None, None, 'h:', 'p:', controls, parameters
            )
            widths.append(gamma if tof else gamma * math.cos(theta))
        np.testing.assert_allclose(
            widths,
            [0.75, 0.7575] if tof else [1, 1.01],
            rtol=1e-10,
            err_msg='GSAS-II changes its Lorentzian coefficient when its beam factor moves',
        )
        print(f'{mode} Lorentzian size coefficient: {widths[0]:.10g} to {widths[1]:.10g}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    parser.add_argument('--replay', type=Path)
    parser.add_argument('--mode', choices=('neutron', 'tof'), default='neutron')
    parser.add_argument('--beam-witness', action='store_true')
    args = parser.parse_args()
    if args.beam_witness:
        check_beam_factor_motion()
    with tempfile.TemporaryDirectory() as work:
        root = Path(work)
        expected = profile(hand_job(root, args.mode))
        if args.replay:
            # GSAS-II writes the solved profile back to its input job.
            candidate = root / 'candidate.gpx'
            candidate.write_bytes(args.replay.read_bytes())
            actual = profile(GSASIIscriptable.G2Project(gpxfile=str(candidate)))
            if len(actual) != len(expected) or max(
                abs(a - b) for a, b in zip(actual, expected, strict=True)
            ) > 1e-4 * max(expected):
                raise ValueError(
                    'The exported and hand-written GSAS-II jobs calculate different profiles'
                )
    lock = Path('tools/deps/gsas-ii/pixi.lock')
    values = json.dumps(expected, separators=(',', ':'))
    args.output.write_text(
        json.dumps(
            {
                'mode': args.mode,
                'gsas_ii': REVISION,
                'lock_sha256': hashlib.sha256(lock.read_bytes()).hexdigest(),
                'ycalc_sha256': hashlib.sha256(values.encode()).hexdigest(),
                'ycalc': expected,
            },
            separators=(',', ':'),
        )
        + '\n'
    )


if __name__ == '__main__':
    main()
