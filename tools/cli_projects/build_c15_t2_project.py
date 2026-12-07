# SPDX-License-Identifier: BSD-3-Clause
"""Build the CLI project ``pd-xray-cwl_lif_single`` from its FullProf reference.

LiF with Cu K-alpha X-rays: FullProf's fixed profile and structure, the scattering sources
FullProf's are comparable to (``it1992`` f0, ``sasaki1989`` dispersion), the K-alpha doublet, the
monochromator polarization and the cylinder absorption. Its measured pattern is FullProf's
CALCULATED profile (``lif_doublet_absorption_polarized.prf`` minus its ``.bac``, on FullProf's
grid, unit uncertainties), from a FullProf input authored for this project
(``knowledge/verification/fullprof/pd-xray-cwl_lif_doublet-absorption-polarization``).

The doublet's intensity ratio and the absorption's ``mu_r`` are the free set, and they start away
from FullProf's values: ``setup_wavelength_2_to_1_ratio`` (FullProf ``Ratio`` 0.5) and ``mu_r``
(FullProf ``muR`` 0.9). The second wavelength and the polarization stay at FullProf's values:
``setup_polarization_coefficient`` 0.5 and ``setup_monochromator_twotheta`` ``acos(sqrt(Cthm))``,
``Cthm`` 0.8, with the scale at twice the ``.pcr`` scale -- FullProf's characteristic-radiation
factor ``1 + Cthm cos^2(2theta)`` is twice the polarization factor at K = 0.5. FullProf's own two
inputs are then independent references for ``python -m edi fit`` (``expected.json``).

Usage (writes ``docs/user/cli/pd-xray-cwl_lif_single/project/``; the directory must not exist)::

    pixi run python tools/cli_projects/build_c15_t2_project.py
"""

from __future__ import annotations

import sys
from pathlib import Path

import edi
from catalogue_common import sample_lorentzian
from edi import verification as verify

ROOT = Path(__file__).resolve().parents[2]
PROJECT_ID = 'pd-xray-cwl_lif_single'
TARGET = ROOT / 'docs' / 'user' / 'cli' / PROJECT_ID / 'project'

FULLPROF_PROJECT_DIR = 'pd-xray-cwl_lif_doublet-absorption-polarization'
FULLPROF_PRF_FILE = 'lif_doublet_absorption_polarized.prf'
FULLPROF_BAC_FILE = 'lif_doublet_absorption_polarized.bac'

FULLPROF_SPACE_GROUP = 'F m -3 m'
FULLPROF_CELL_LENGTH_A = 4.026700
FULLPROF_ATOM_SITES = [
    # FullProf Atom, Typ, Wyckoff, (X, Y, Z), Occ (chemical), Biso
    ('Li1', 'Li', 'a', (0.0, 0.0, 0.0), 1.0, 1.20000),
    ('F1', 'F', 'b', (0.5, 0.5, 0.5), 1.0, 0.80000),
]
FULLPROF_ZERO = 0.0
FULLPROF_SCALE = 0.01
FULLPROF_WAVELENGTH = 1.540560
FULLPROF_WAVELENGTH_2 = 1.544400
FULLPROF_POLARIZATION_COEFFICIENT = 0.5  # characteristic radiation (Ilo = 0)
FULLPROF_MONOCHROMATOR_TWOTHETA = 26.5650511771  # acos(sqrt(Cthm)), Cthm 0.8
FULLPROF_U = 0.048457
FULLPROF_V = -0.083053
FULLPROF_W = 0.040000
FULLPROF_X = 0.0
FULLPROF_Y = 0.049268
FULLPROF_WDT = 48.0
# FullProf's characteristic-radiation factor 1 + Cthm cos^2(2theta) is 2 P at K = 0.5.
FULLPROF_CHARACTERISTIC_FACTOR = 2.0

# Where the two free parameters start: away from FullProf's Ratio 0.5 and muR 0.9.
START_WAVELENGTH_2_TO_1_RATIO = 0.4
START_MU_R = 0.7


def structure() -> edi.Structure:
    return edi.StructureFactory.from_dict({
        'name': 'lif',
        'space_group': {'name_h_m': FULLPROF_SPACE_GROUP},
        'cell': {'length_a': FULLPROF_CELL_LENGTH_A},
        'atom_sites': [
            {
                'id': site_id,
                'type_symbol': type_symbol,
                'wyckoff_letter': wyckoff,
                'fract': fract,
                'occupancy': occupancy,
                'adp_iso': adp_iso,
            }
            for site_id, type_symbol, wyckoff, fract, occupancy, adp_iso in FULLPROF_ATOM_SITES
        ],
    })


def experiment_text() -> str:
    """The experiment's scalars as ``.edi`` text; ``()`` marks the two free parameters."""
    widths = '\n'.join(sample_lorentzian('lif', size=FULLPROF_Y))
    return f"""data_cu_ka
_edi.schema_version 6
_experiment_type.sample_form powder
_experiment_type.radiation_probe xray
_experiment_type.scattering_type bragg
_experiment_type.beam_mode "constant wavelength"
_scattering_source.xray_form_factor it1992
_scattering_source.xray_dispersion sasaki1989
_peak_profile.function cwl_tch_pseudo_voigt
_instrument_profile.broad_gauss_u {FULLPROF_U}
_instrument_profile.broad_gauss_v {FULLPROF_V}
_instrument_profile.broad_gauss_w {FULLPROF_W}
_instrument_profile.broad_lorentz_x {FULLPROF_X}
_instrument_profile.broad_lorentz_y 0
_peak_profile.cutoff_widths {FULLPROF_WDT}
_instrument.calib_twotheta_offset {FULLPROF_ZERO}
_instrument.setup_wavelength {FULLPROF_WAVELENGTH}
_instrument.setup_polarization_coefficient {FULLPROF_POLARIZATION_COEFFICIENT}
_instrument.setup_monochromator_twotheta {FULLPROF_MONOCHROMATOR_TWOTHETA}
_instrument.setup_wavelength_2 {FULLPROF_WAVELENGTH_2}
_instrument.setup_wavelength_2_to_1_ratio {START_WAVELENGTH_2_TO_1_RATIO}()
_absorption.type cylinder-hewat
_absorption.mu_r {START_MU_R}()
loop_
_linked_structure.structure_id
_linked_structure.scale
lif {FULLPROF_CHARACTERISTIC_FACTOR * FULLPROF_SCALE}

{widths}
"""


def build() -> edi.Project:
    experiment = edi.ExperimentFactory.from_cif_str(experiment_text())
    x, calc_fullprof = verify.load_fullprof_calc_profile(
        FULLPROF_PROJECT_DIR, FULLPROF_PRF_FILE, FULLPROF_BAC_FILE, FULLPROF_ZERO
    )
    verify.set_reference_as_measured(experiment, x, calc_fullprof)
    project = edi.Project()
    project.metadata.name = 'pd_xray_cwl_lif_single'
    project.metadata.title = 'LiF, Cu K-alpha X-ray doublet and absorption against FullProf'
    project.structure = structure()
    project.experiment = experiment
    return project


def main() -> int:
    if TARGET.exists():
        print(f'refusing: {TARGET} exists; remove it to rebuild', file=sys.stderr)
        return 1
    build().save_as(str(TARGET))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
