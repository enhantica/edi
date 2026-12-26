# SPDX-License-Identifier: BSD-3-Clause
"""Build the simulated NiO D20 project: a Type IV magnetic structure fitted to a synthetic pattern.

NiO orders below 523 K with k = (1/2, 1/2, 1/2) of its face-centred cubic cell. The magnetic space
group is C_c2/c (BNS 15.90), a Type IV group: half of its centring translations reverse time.
The structure follows MAGNDATA entry 1.6 (Ressouche et al., Physica B 385-386 (2006) 394): the
2a x 2b x 2c cubic cell of the parent Fm-3m, the moments along (1, 1, -2).

No measured pattern is used. The script writes a generating project with the values in GENERATE,
calculates it with ``python -m edi calc`` on a D20-like instrument, draws Poisson counts from that
pattern with a fixed seed, and writes the case's project with those counts as its data, their
square roots as the uncertainties, and the start in START, which moves the moment, the scale and
the Gaussian width W away from the generating values. A powder pattern does not tell the direction
of the moment in this cubic cell, so a constraint holds it and the fit finds the size alone.

    python tools/cli_projects/build_nio_d20_synthetic.py
"""

from __future__ import annotations

import math
import re
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np
from catalogue_common import sample_lorentzian

ROOT = Path(__file__).resolve().parents[2]
CASE = 'pd-neut-cwl_nio-d20_synthetic'
SEED = 20261201

# Values the synthetic pattern is calculated from.
GENERATE = {'scale': 0.1, 'moment': (0.78, -1.56), 'w': 0.41}
# Where the fit starts: the moment at two thirds of its size, the scale and W off.
START = {'scale': 0.07, 'moment': (0.5, -1.0), 'w': 0.6}

PROJECT = """\
_edi.schema_version 3

_metadata.name pd-neut-cwl_nio-d20_synthetic
_metadata.title "NiO [C_c2/c] · D20 @ ILL, simulated"
_metadata.description "Magnetic nickel oxide · Simulated neutron data · Magnetic moment fit"
_metadata.authors .
"""

ANALYSIS = """\
_edi.schema_version 3

_fitting_mode.type single

_minimizer.type crysta

loop_
_alias.id
_alias.parameter_unique_name
moment_y nio.atom_site_moment.Ni.crystalaxis_y
moment_z nio.atom_site_moment.Ni.crystalaxis_z

loop_
_constraint.id
_constraint.expression
moment_z "moment_z = -2 * moment_y"
"""

CENTRINGS = [
    'x,y,z,+1', 'x,y+1/4,z+3/4,+1', 'x,y+1/2,z+1/2,+1', 'x,y+3/4,z+1/4,+1',
    'x+1/4,y,z+3/4,+1', 'x+1/4,y+1/4,z+1/2,+1', 'x+1/4,y+1/2,z+1/4,+1', 'x+1/4,y+3/4,z,+1',
    'x+1/2,y,z+1/2,+1', 'x+1/2,y+1/4,z+1/4,+1', 'x+1/2,y+1/2,z,+1', 'x+1/2,y+3/4,z+3/4,+1',
    'x+3/4,y,z+1/4,+1', 'x+3/4,y+1/4,z,+1', 'x+3/4,y+1/2,z+3/4,+1', 'x+3/4,y+3/4,z+1/2,+1',
    'x+3/4,y+3/4,z,-1', 'x+3/4,y,z+3/4,-1', 'x+3/4,y+1/4,z+1/2,-1', 'x+3/4,y+1/2,z+1/4,-1',
    'x,y+3/4,z+3/4,-1', 'x,y,z+1/2,-1', 'x,y+1/4,z+1/4,-1', 'x,y+1/2,z,-1',
    'x+1/4,y+3/4,z+1/2,-1', 'x+1/4,y,z+1/4,-1', 'x+1/4,y+1/4,z,-1', 'x+1/4,y+1/2,z+3/4,-1',
    'x+1/2,y+3/4,z+1/4,-1', 'x+1/2,y,z,-1', 'x+1/2,y+1/4,z+3/4,-1', 'x+1/2,y+1/2,z+1/2,-1',
]  # fmt: skip
OPERATIONS = ['x,y,z,+1', '-y+3/4,-x+3/4,-z,+1', '-x+1/4,-y+3/4,-z,+1', 'y,x+1/2,z,+1']


def structure(moment: tuple[float, float], *, free: bool) -> str:
    """The NiO structure with the Ni moment (m, m, mz), its y component free and z tied to it."""
    m, mz = moment
    size = math.sqrt(2 * m * m + mz * mz)
    polar = math.degrees(math.acos(mz / size))
    mark = '()' if free else ''
    operations = '\n'.join(f'{i} {xyz}' for i, xyz in enumerate(OPERATIONS, start=1))
    centrings = '\n'.join(f'{i} {xyz}' for i, xyz in enumerate(CENTRINGS, start=1))
    return f"""\
data_nio

_space_group_magn.number_BNS 15.90
_space_group_magn.name_BNS "C_c  2/c"
_space_group_magn.number_OG 12.8.73
_space_group_magn.name_OG C_2c2/m'
_space_group_magn.point_group_number_Litvin 5.2.13

loop_
_space_group_magn_transforms.id
_space_group_magn_transforms.Pp_abc
_space_group_magn_transforms.source
1 a/4+b/4-c/2,a/4-b/4,-a/2-b/2;0,0,0 BNS
2 a/4+b/4-c/2,a/4-b/4,-a/4-b/4;1/8,1/8,0 OG

_parent_space_group.name_H-M_alt "F  m  -3m"
_parent_space_group.IT_number 225
_parent_space_group.transform_Pp_abc a,b,c;0,0,0
_parent_space_group.child_transform_Pp_abc 2a,2b,2c;0,0,0

loop_
_parent_propagation_vector.id
_parent_propagation_vector.kxkykz
k1 1/2,1/2,1/2

_cell.length_a 8.35
_cell.length_b 8.35
_cell.length_c 8.35
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90

loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.wyckoff_letter
_atom_site.multiplicity
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
Ni Ni 0 0 0 c 32 1 0.3 Biso
O O 0.75 0.5 0 b 32 1 0.4 Biso

_structure_view.show_moments true

loop_
_atom_site_moment.label
_atom_site_moment.crystalaxis_x
_atom_site_moment.crystalaxis_y
_atom_site_moment.crystalaxis_z
_atom_site_moment.symmform
_atom_site_moment.spherical_modulus
_atom_site_moment.spherical_polar
_atom_site_moment.spherical_azimuthal
Ni {m:g} {m:g}{mark} {mz:g} My,My,Mz {size:.5f} {polar:.4f} 45

loop_
_magnetic_form_factor.type_symbol
_magnetic_form_factor.ion
_magnetic_form_factor.approximation
_magnetic_form_factor.j2_coefficient
Ni Ni2+ dipole 0

_edi.schema_version 3

loop_
_space_group_symop_magn_operation.id
_space_group_symop_magn_operation.xyz
{operations}

loop_
_space_group_symop_magn_centering.id
_space_group_symop_magn_centering.xyz
{centrings}
"""


def experiment(values: dict, *, free: bool, tail: str) -> str:
    """The D20-like experiment; ``tail`` is its data range or its data loop."""
    mark = '()' if free else ''
    widths = '\n'.join(sample_lorentzian('nio', size=0.02))
    return f"""\
data_d20

_edi.schema_version 6

_experiment_type.sample_form powder
_experiment_type.beam_mode "constant wavelength"
_experiment_type.radiation_probe neutron
_experiment_type.scattering_type bragg
_experiment_type.dimensionality 1d
_experiment_type.polarisation unpolarised
_instrument.name D20
_instrument.facility ILL

_instrument.setup_wavelength 1.87
_instrument.calib_twotheta_offset 0

_peak_profile.function cwl_tch_pseudo_voigt
_instrument_profile.broad_gauss_u 0.27
_instrument_profile.broad_gauss_v -0.59
_instrument_profile.broad_gauss_w {values['w']:g}{mark}
_instrument_profile.broad_lorentz_x 0
_instrument_profile.broad_lorentz_y 0
_peak_profile.cutoff_widths 8

loop_
_linked_structure.structure_id
_linked_structure.scale
nio {values['scale']:g}{mark}

{widths}

_background.type line-segment

loop_
_background.id
_background.position
_background.intensity
1 10 300
2 150 300
{tail}"""


RANGE = """
_data_range.two_theta_min 10
_data_range.two_theta_max 150
_data_range.two_theta_step 0.1
"""


def write(folder: Path, files: dict[str, str]) -> None:
    for name, text in files.items():
        path = folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding='utf-8')


def calculated(folder: Path) -> tuple[list[str], np.ndarray]:
    """The 2θ values and intensities ``python -m edi calc`` writes into the experiment."""
    subprocess.run([sys.executable, '-m', 'edi', 'calc', str(folder)], check=True, timeout=600)
    text = (folder / 'experiments' / 'd20.edi').read_text(encoding='utf-8')
    rows = re.findall(r'(?m)^\d+ (\S+) (\S+)$', text.split('_data_calc.intensity_calc', 1)[1])
    return [x for x, _ in rows], np.array([float(y) for _, y in rows])


def main() -> None:
    with tempfile.TemporaryDirectory() as temp:
        generating = Path(temp)
        write(
            generating,
            {
                'project.edi': PROJECT,
                'analysis/analysis.edi': ANALYSIS,
                'structures/nio.edi': structure(GENERATE['moment'], free=False),
                'experiments/d20.edi': experiment(GENERATE, free=False, tail=RANGE),
            },
        )
        two_theta, intensity = calculated(generating)
    counts = np.random.default_rng(SEED).poisson(intensity)
    data = '\n'.join(
        f'{x} {n} {math.sqrt(max(n, 1)):.3f}' for x, n in zip(two_theta, counts, strict=True)
    )
    loop = f'\nloop_\n_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n{data}\n'
    write(
        ROOT / 'docs' / 'user' / 'cli' / CASE / 'project',
        {
            'project.edi': PROJECT,
            'analysis/analysis.edi': ANALYSIS,
            'structures/nio.edi': structure(START['moment'], free=True),
            'experiments/d20.edi': experiment(START, free=True, tail=loop),
        },
    )
    print(f'{CASE}: {len(counts)} points, {counts.sum()} counts, seed {SEED}')


if __name__ == '__main__':
    main()
