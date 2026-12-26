"""A small Pawley project: five peaks of a primitive cubic cell on a flat background."""

import math
from pathlib import Path

SCHEMA = '_edi.schema_version 3\n'
CELL = 4.0  # angstrom
WAVELENGTH = 1.5
WIDTH = 0.3  # degrees
MULTIPLICITY = {1: 6, 2: 12, 3: 8, 4: 6, 5: 24}  # by h^2 + k^2 + l^2


def _structure():
    return (
        f'data_cube\n{SCHEMA}_structure.calc_method pawley\n_space_group.name_h_m "P m -3 m"\n'
        f'_cell.length_a {CELL}\n_cell.length_b {CELL}\n_cell.length_c {CELL}\n'
        '_cell.angle_alpha 90\n_cell.angle_beta 90\n_cell.angle_gamma 90\n'
    )


def _experiment():
    rows = []
    for step in range(300):
        angle = 18 + 0.1 * step
        counts = 100.0
        for n, multiplicity in MULTIPLICITY.items():
            centre = 2 * math.degrees(math.asin(WAVELENGTH * math.sqrt(n) / (2 * CELL)))
            off = (angle - centre) / WIDTH
            counts += 400 * multiplicity * math.exp(-4 * math.log(2) * off**2)
        rows.append(f'{angle:.3f} {counts:.5f} {math.sqrt(counts):.6f}\n')
    return (
        f'data_bank\n{SCHEMA}_experiment_type.sample_form powder\n'
        '_experiment_type.radiation_probe neutron\n_experiment_type.scattering_type bragg\n'
        '_experiment_type.beam_mode "constant wavelength"\n'
        '_peak_profile.function cwl_tch_pseudo_voigt\n_peak_profile.cutoff_widths 8\n'
        '_instrument_profile.broad_gauss_u 0\n_instrument_profile.broad_gauss_v 0\n'
        f'_instrument_profile.broad_gauss_w {WIDTH**2:.6f}\n'
        '_instrument_profile.broad_lorentz_x 0\n_instrument_profile.broad_lorentz_y 0\n'
        f'_instrument.setup_wavelength {WAVELENGTH}\n_instrument.calib_twotheta_offset 0\n'
        '_background.type line-segment\nloop_\n_background.id\n_background.position\n'
        '_background.intensity\n1 18 100()\n2 47.9 100()\n'
        'loop_\n_linked_structure.structure_id\n_linked_structure.scale\ncube 1\n'
        'loop_\n_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n' + ''.join(rows)
    )


def project_files(name):
    """Return the files of the project `name` by their path, or none for an unknown name."""
    if name != 'pawley':
        return {}
    texts = {
        'project.edi': SCHEMA + '_metadata.name kept\n',
        'analysis/analysis.edi': SCHEMA + '_fitting_mode.type single\n',
        'structures/cube.edi': _structure(),
        'experiments/bank.edi': _experiment(),
    }
    return {path: text.encode() for path, text in texts.items()}


def write_project(root, name):
    """Write the project `name` into the folder `root`."""
    for path, text in project_files(name).items():
        target = Path(root) / path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(text)
