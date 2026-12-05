# SPDX-License-Identifier: BSD-3-Clause
"""Build the CLI projects of the ceria size-strain round robin, Le Mans laboratory X-ray.

The round robin (D. Balzar et al., J. Appl. Cryst. 37, 911 (2004)) measured two CeO2 powders on
the same instruments: an annealed one with narrow lines, used as the instrumental standard, and a
nanocrystalline one with broadened lines. Le Mans recorded both with Cu K-alpha 1 and 2 and a
graphite monochromator in the diffracted beam, 20 to 150 degrees in steps of 0.01 degree.

``pd-xray-cwl_ceo2-round-robin`` is the tutorial's start: the experiment ``standard`` (the annealed
powder, structure ``annealed``) with the instrument's widths free, and the experiment ``sample``
(the broadened powder, structure ``broadened``) with everything fixed, fitted jointly. Each powder
has its own structure, so the two fits do not share a parameter. The tutorial fits the standard,
exports its instrument as ``lemans.irf``, loads that file into the sample, locked, and fits the
sample's size terms.

``pd-xray-cwl_ceo2-round-robin_sample`` is that end: the sample alone, its instrument from
``lemans.irf`` and locked, its size terms, scale, zero, cell and background free.

The builder fits the standard once to write ``lemans.irf`` and the sample once for the starting
values of its scale, zero, cell and background. The patterns are the round robin's ``.xy`` files,
checked by their SHA-256; each uncertainty is the square root of the count.

Usage (writes both projects under ``docs/user/cli/``; neither directory may exist)::

    pixi run python tools/cli_projects/build_ceo2_round_robin.py ROUND_ROBIN_DIR
"""

from __future__ import annotations

import hashlib
import math
import sys
import tempfile
from pathlib import Path

import edi

ROOT = Path(__file__).resolve().parents[2]
CASE_ID = 'pd-xray-cwl_ceo2-round-robin'
SAMPLE_ID = 'pd-xray-cwl_ceo2-round-robin_sample'
FILES = {
    'lebailsh.xy': '68f40c766077489fc57f0a4de8f3e1ea689645bc8179ccbed8f56878e9722f5b',
    'lebailbr.xy': '60f6d32786d79b27600699619b2f98e80596a679bcdfab1bdf6c399d71b4b3e3',
}
CHEBYSHEV_TERMS = 6


def read_pattern(path: Path) -> edi.PdCwlData:
    """The round robin's ``.xy``: two header lines, then 2-theta and counts."""
    digest = hashlib.sha256(path.read_bytes()).hexdigest()
    if digest != FILES[path.name]:
        raise SystemExit(f'refusing: {path} has SHA-256 {digest}, not the round robin file')
    lines = path.read_text(encoding='latin-1').splitlines()[2:]
    rows = [line.split() for line in lines if line.strip()]
    two_theta = [float(row[0]) for row in rows]
    counts = [float(row[1]) for row in rows]
    return edi.PdCwlData(
        two_theta=two_theta,
        intensity_meas=counts,
        intensity_meas_su=[math.sqrt(max(count, 1.0)) for count in counts],
    )


def structure(name: str) -> edi.Structure:
    # Fm-3m, a about 5.41 A, Ce on 4a and O on 8c (the round robin's page). The displacements stay
    # fixed: on these data, without an absorption or roughness term, Ce's goes negative.
    return edi.StructureFactory.from_dict({
        'name': name,
        'space_group': {'name_h_m': 'F m -3 m'},
        'cell': {'length_a': 5.411},
        'atom_sites': [
            {
                'id': 'Ce',
                'type_symbol': 'Ce',
                'wyckoff_letter': 'a',
                'fract': (0.0, 0.0, 0.0),
                'occupancy': 1.0,
                'adp_iso': 0.3,
            },
            {
                'id': 'O',
                'type_symbol': 'O',
                'wyckoff_letter': 'c',
                'fract': (0.25, 0.25, 0.25),
                'occupancy': 1.0,
                'adp_iso': 0.6,
            },
        ],
    })


def experiment(name: str, structure_id: str, pattern: edi.PdCwlData) -> edi.ExperimentBase:
    """A Le Mans experiment with the widths, scale, zero and background free."""
    terms = '\n'.join(
        f'{order + 1} {order} {100.0 if order == 0 else 0.0}()' for order in range(CHEBYSHEV_TERMS)
    )
    built = edi.ExperimentFactory.from_cif_str(f"""data_{name}
_edi.schema_version 3
_experiment_type.sample_form powder
_experiment_type.radiation_probe xray
_experiment_type.scattering_type bragg
_experiment_type.beam_mode "constant wavelength"
_peak.type cwl-tch-pseudo-voigt
_peak.cutoff_fwhm 30.0
_peak.broad_gauss_u 0.004()
_peak.broad_gauss_v -0.002()
_peak.broad_gauss_w 0.002()
_peak.broad_lorentz_x 0.01()
_peak.broad_lorentz_y 0.02()
_instrument.calib_twotheta_offset 0.0()
_instrument.setup_wavelength 1.540560
_instrument.setup_wavelength_2 1.544400
_instrument.setup_wavelength_2_to_1_ratio 0.5
_instrument.setup_polarization_coefficient 0.5
_instrument.setup_monochromator_twotheta 26.57
_background.type chebyshev
_background.x_min 20.0
_background.x_max 150.0
loop_
_background.id
_background.order
_background.coef
{terms}
loop_
_linked_structure.structure_id
_linked_structure.scale
{structure_id} 1.0()
""")
    built.data = pattern
    return built


def project(name: str, title: str, description: str = '') -> edi.Project:
    built = edi.Project()
    built.metadata.name = name
    built.metadata.title = title
    if description:
        built.metadata.description = description
    # A new project holds one unnamed structure and experiment; the builder adds its own.
    built.structures.clear()
    built.experiments.clear()
    return built


def fix_all(experiment: edi.ExperimentBase) -> None:
    for parameter in experiment.parameters:
        parameter.free = False


def main(argv: list[str]) -> int:
    if len(argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    source = Path(argv[1])
    cli = ROOT / 'docs' / 'user' / 'cli'
    targets = {key: cli / key / 'project' for key in (CASE_ID, SAMPLE_ID)}
    for target in targets.values():
        if target.exists():
            print(f'refusing: {target} exists; remove it to rebuild', file=sys.stderr)
            return 1
    standard_data = read_pattern(source / 'lebailsh.xy')
    sample_data = read_pattern(source / 'lebailbr.xy')

    # The calibration: the standard alone, its cell free with the instrument.
    calibration = project('calibration', 'calibration')
    calibration.structures.add(structure('annealed'))
    calibration.experiments.add(experiment('standard', 'annealed', standard_data))
    calibration.structures['annealed'].cell.length_a.free = True
    calibration.analysis.fit()

    # The end: the sample alone, the instrument from lemans.irf, the size terms free.
    sample = project(
        SAMPLE_ID,
        'CeO₂ [Fm-3m] · Laboratory X-ray',
        'Size-strain round robin · broadened sample, instrument file',
    )
    sample.structures.add(structure('broadened'))
    sample.experiments.add(experiment('sample', 'broadened', sample_data))
    with tempfile.TemporaryDirectory() as folder:
        irf = Path(folder) / 'lemans.irf'
        calibration.experiments['standard'].save_instrument_file(str(irf))
        sample.experiments['sample'].load_instrument_file(str(irf))
    fitted = sample.experiments['sample']
    sample.structures['broadened'].cell.length_a.free = True
    # The sample's size terms start near the broadened widths and are free.
    fitted.peak.broad_lorentz_size = 0.1
    fitted.peak.broad_gauss_size = 0.03
    fitted.peak.broad_lorentz_size.free = True
    fitted.peak.broad_gauss_size.free = True
    sample.save_as(str(targets[SAMPLE_ID]))

    # The tutorial's start: the standard to calibrate, the sample fixed at the scale, zero, cell
    # and background of its fit, its widths the defaults until the instrument file arrives.
    start = edi.Project.load(str(targets[SAMPLE_ID]))
    start.analysis.fit()
    case = project(
        CASE_ID,
        'CeO₂ [Fm-3m] · Laboratory X-ray',
        'Size-strain round robin · instrument from a standard',
    )
    case.structures.add(structure('annealed'))
    case.structures.add(structure('broadened'))
    case.experiments.add(experiment('standard', 'annealed', standard_data))
    case.experiments.add(experiment('sample', 'broadened', sample_data))
    case.structures['annealed'].cell.length_a.free = True
    case.structures['broadened'].cell.length_a = start.structures['broadened'].cell.length_a.value
    fitted, settled = case.experiments['sample'], start.experiments['sample']
    scale = settled.linked_structures['broadened'].scale.value
    fitted.linked_structures['broadened'].scale = scale
    fitted.instrument.calib_twotheta_offset = settled.instrument.calib_twotheta_offset.value
    for term, value in zip(fitted.background_terms, settled.background_terms, strict=True):
        term.coef = value.coef.value
    fitted.peak.broad_lorentz_size = 0.1
    fitted.peak.broad_gauss_size = 0.03
    fix_all(fitted)
    case.analysis.fitting_mode = 'joint'
    case.save_as(str(targets[CASE_ID]))
    return 0


if __name__ == '__main__':
    raise SystemExit(main(sys.argv))
