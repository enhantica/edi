"""Generate size-only cylinder profiles by Fourier transforming the mean overlap."""

from __future__ import annotations

import argparse
import io
from collections import Counter
from functools import lru_cache
from math import asin, cos, degrees, log, pi, sin, sqrt
from pathlib import Path

import numpy as np

A, C = 3.5895, 4.9108
WAVELENGTH = 1.54056
TAU = 1.2
DIAMETERS = (10, 50)
ASPECT_RATIOS = (0.25, 0.5, 1, 2, 4)
LOW, HIGH, STEP = 7, 75, 0.01

# Neutral-atom International Tables C coefficients from Gemmi's IT92 table.
CA = (8.6266, 7.3873, 1.5899, 1.0211, 10.4421, 0.6599, 85.7484, 178.437, 1.3751)
OXYGEN = (3.0485, 2.2868, 1.5463, 0.867, 13.2771, 5.7011, 0.3239, 32.9089, 0.2508)
H = (0.493002, 0.322912, 0.140191, 0.04081, 10.5109, 26.1257, 3.14236, 57.7997, 0.003038)


STRUCTURE = """\
data_portlandite
_edi.schema_version 3
_cell.length_a 3.5895
_cell.length_b 3.5895
_cell.length_c 4.9108
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 120
_space_group.name_h_m 'P -3 m 1'
_space_group.it_number 164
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
Ca Ca 0 0 0.5 b 1 1 0 Biso
O O 0.33333333333333 0.66666666666667 0.233 d 2 1 0 Biso
H H 0.33333333333333 0.66666666666667 0.395 d 2 1 0 Biso
"""

SEED = """\
data_pattern
_edi.schema_version 3
_experiment_type.sample_form powder
_experiment_type.beam_mode 'constant wavelength'
_experiment_type.radiation_probe xray
_experiment_type.scattering_type bragg
_experiment_type.dimensionality 1d
_calculator.type crysta
_scattering_source.xray_form_factor it1992
_scattering_source.xray_dispersion none
_instrument.setup_wavelength 1.54056
_instrument.calib_twotheta_offset 0
_instrument.setup_polarization_coefficient 0.5
_instrument.setup_monochromator_twotheta 0
_peak.type cwl-tch-pseudo-voigt
_peak.broad_gauss_u 0
_peak.broad_gauss_v 0
_peak.broad_gauss_w 1e-8
_peak.broad_lorentz_x 0
_peak.broad_lorentz_y 0
_peak.cutoff_fwhm 1000
_absorption.type none
loop_
_linked_structure.structure_id
_linked_structure.scale
portlandite 0.00005()
loop_
_microstructure.structure_id
_microstructure.size_model
_microstructure.strain_model
portlandite shape none
loop_
_microstructure_shape.structure_id
_microstructure_shape.shape
_microstructure_shape.length_1
_microstructure_shape.length_3
_microstructure_shape.size_tau
portlandite cylinder {diameter}() {height}() {tau}{fit_tau}
loop_
_data.two_theta
_data.id
_data.intensity_meas
_data.intensity_meas_su
"""


def _scattering(coefficients, reciprocal_length):
    a = coefficients[:4]
    b = np.asarray(coefficients[4:8])
    return np.dot(a, np.exp(-b * (reciprocal_length / 2) ** 2)) + coefficients[-1]


@lru_cache(maxsize=1)
def _reflections():
    """Sum symmetry and powder multiplicities in the P -3 m 1 metric."""
    intensities = Counter()
    for h in range(-8, 9):
        for k in range(-8, 9):
            for ell in range(-8, 9):
                basal_index = h * h + h * k + k * k
                q = sqrt(4 * basal_index / (3 * A**2) + (ell / C) ** 2)
                if not 0 < WAVELENGTH * q / 2 < 1:
                    continue
                theta = asin(WAVELENGTH * q / 2)
                if not LOW <= degrees(2 * theta) <= HIGH:
                    continue
                basal_phase = 2 * pi * (h + 2 * k) / 3
                structure_factor = _scattering(CA, q) * cos(pi * ell)
                structure_factor += (
                    2 * _scattering(OXYGEN, q) * cos(basal_phase + 2 * pi * ell * 0.233)
                )
                structure_factor += 2 * _scattering(H, q) * cos(basal_phase + 2 * pi * ell * 0.395)
                lorentz_polarization = (1 + cos(2 * theta) ** 2) / (sin(theta) ** 2 * cos(theta))
                intensities[basal_index, abs(ell)] += structure_factor**2 * lorentz_polarization

    lines = []
    for (basal_index, ell), area in sorted(intensities.items()):
        q = sqrt(4 * basal_index / (3 * A**2) + (ell / C) ** 2)
        theta = asin(WAVELENGTH * q / 2)
        axial = min(1.0, ell / (C * q))
        radial = sqrt(1 - axial**2)
        jacobian = 10 * pi / 180 / WAVELENGTH * cos(theta)
        lines.append((
            degrees(2 * theta),
            radial,
            axial,
            area / max(intensities.values()),
            jacobian,
        ))
    return lines


def _overlap(translation, radial, axial):
    disk_offset = np.minimum(translation * radial, 1)
    disk = 2 / pi * (np.arccos(disk_offset) - disk_offset * np.sqrt(1 - disk_offset**2))
    return disk * np.maximum(1 - translation * axial, 0)


@lru_cache(maxsize=10)
def _kernels(aspect_ratio, fine):
    # For number-weighted ln(s) ~ N(-5v/2, v), area weighting gives E[s]=1.
    # Volume weighting shifts the mean of ln(s) to v/2 and gives E[s]=exp(v).
    variance = log(TAU)
    nodes, weights = np.polynomial.legendre.leggauss(192 if fine else 64)
    z = 8 * nodes
    weights = 8 * weights * np.exp(-(z**2) / 2) / sqrt(2 * pi)
    scales = np.exp(variance / 2 + sqrt(variance) * z)
    step = 0.0005 if fine else 0.001
    fft_size = 524288 if fine else 131072
    frequencies = np.fft.rfftfreq(fft_size, step)
    kernels = []
    for _, radial, axial_cosine, _, _ in _reflections():
        axial = axial_cosine / aspect_ratio
        support = 1 / max(radial, axial)
        translation = np.arange(0, 12 * support, step)
        overlap = np.concatenate([
            np.einsum('ij,j->i', _overlap(block[:, None] / scales, radial, axial), weights)
            for block in np.array_split(translation, max(1, len(translation) // 512))
        ])
        overlap[0] *= 0.5
        kernel = 2 * step * np.fft.rfft(overlap, fft_size).real
        kernels.append(kernel)
    return frequencies, kernels


def profile(diameter, aspect_ratio, *, fine=False):
    """Return a Cu K-alpha1 pattern with a 0.01 degree two-theta step and unit point weights."""
    axis = LOW + STEP * np.arange(round((HIGH - LOW) / STEP) + 1)
    values = np.zeros_like(axis)
    frequencies, kernels = _kernels(aspect_ratio, fine)
    for (center, _, _, area, jacobian), kernel in zip(_reflections(), kernels, strict=True):
        offset = np.abs(axis - center) * diameter * jacobian
        values += area * diameter * jacobian * np.interp(offset, frequencies, kernel)
    return axis, values


def project_documents(diameter, height, tau, axis, signal, *, fit_tau=False):
    """Render a disposable edi project around independently supplied observations."""
    stream = io.StringIO()
    stream.write(
        SEED.format(diameter=diameter, height=height, tau=tau, fit_tau='()' if fit_tau else '')
    )
    np.savetxt(
        stream,
        np.column_stack((axis, np.arange(1, axis.size + 1), signal, np.ones_like(axis))),
        fmt=['%.2f', '%d', '%.12g', '%.0f'],
    )
    return {
        'project.edi': b'_edi.schema_version 3\n_metadata.name cylinder\n',
        'analysis/analysis.edi': b'_edi.schema_version 3\n_fitting_mode.type single\n',
        'structures/portlandite.edi': STRUCTURE.encode('ascii'),
        'experiments/pattern.edi': stream.getvalue().encode('ascii'),
    }


def project_files(case_id, *, fine=False):
    """Generate the canonical starting tree of a declared cylinder case."""
    for diameter in DIAMETERS:
        for ratio in ASPECT_RATIOS:
            if case_id == f'd{diameter}-h{ratio}':
                axis, signal = profile(diameter, ratio, fine=fine)
                return project_documents(
                    0.8 * diameter, 1.2 * diameter * ratio, 1.08, axis, signal, fit_tau=True
                )
    raise ValueError(f'Unknown cylinder case {case_id!r}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    parser.add_argument('--fine', action='store_true')
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    for diameter in DIAMETERS:
        for ratio in ASPECT_RATIOS:
            case = f'd{diameter}-h{ratio}'
            for relative, content in project_files(case, fine=args.fine).items():
                path = args.output / case / relative
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(content)


if __name__ == '__main__':
    main()
