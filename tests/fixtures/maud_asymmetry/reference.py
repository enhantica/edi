"""CW port of MAUD's Caglioti and pattern asymmetry at revision 3e996f4c."""

from __future__ import annotations

from dataclasses import dataclass

import gemmi
import numpy as np


@dataclass(frozen=True)
class Instrument:
    wavelength: float
    widths: tuple[float, ...]
    mixing: tuple[float, ...]
    coefficients: tuple[float, ...]
    exponents: tuple[float, ...]
    truncation: float
    tan_width: bool
    tan_asymmetry: bool
    reciprocal: bool
    limits: tuple[float, float]


def read_fixture(path):
    block = gemmi.cif.read_file(str(path)).sole_block()

    def values(tag):
        return tuple(gemmi.cif.as_number(value) for value in block.find_values(tag))

    low, high = (values(f'_pd_proc_2theta_range_{end}')[0] for end in ('min', 'max'))
    return Instrument(
        wavelength=values('_diffrn_radiation_wavelength')[0],
        widths=values('_riet_par_caglioti_value'),
        mixing=values('_riet_par_gaussian_value'),
        coefficients=values('_riet_par_asymmetry_value'),
        exponents=values('_riet_par_asymmetry_exp'),
        truncation=values('_riet_par_asymmetry_truncation')[0],
        tan_width=block.find_value('_riet_caglioti_d_dep') == 'true',
        tan_asymmetry=block.find_value('_riet_asymmetry_tan_dep') == 'true',
        reciprocal=block.find_value('_riet_par_asymmetry_reciprocal') == 'true',
        limits=(low, high) if high > low else (20, 150),
    )


def polynomial(x, coefficients):
    return sum(coefficient * x**power for power, coefficient in enumerate(coefficients))


def width_and_mixing(centre, instrument):
    coordinate = np.tan(np.deg2rad(centre / 2)) if instrument.tan_width else centre
    variance = polynomial(coordinate, instrument.widths)
    width = max(8e-14, np.sqrt(max(0, variance)))
    mixing = np.clip(polynomial(centre, instrument.mixing), 0, 1)
    return width, mixing


def pseudo_voigt(delta, width, mixing):
    """MAUD PseudoVoigt.getY with HWHM equal to width / 2."""
    half = width / 2
    z_squared = (delta / half) ** 2
    gauss = np.where(z_squared > 80, 0, np.exp(-np.log(2) * z_squared))
    return (
        mixing / (np.pi * (1 + z_squared)) + (1 - mixing) * np.sqrt(np.log(2) / np.pi) * gauss
    ) / half


def maud_asymmetry(axis, symmetric, instrument):
    """Apply computeAsymmetry to the symmetric intensity array on its original grid."""
    if instrument.truncation == 0 or not any(instrument.coefficients):
        return symmetric.copy()
    rate = polynomial(axis, instrument.coefficients)
    if instrument.tan_asymmetry:
        rate *= np.tan(np.deg2rad(axis / 2))
    active = rate != 0
    if instrument.reciprocal:
        rate[active] = 1 / rate[active]
    rate = np.maximum(1, rate)
    exponent = 1 + polynomial(axis, instrument.exponents)
    direction = 1 if (axis[-1] - axis[0]) * instrument.truncation > 0 else -1
    numerator = symmetric.copy()
    normalizer = np.ones_like(symmetric)
    current = np.arange(axis.size)
    active &= (current + direction >= 0) & (current + direction < axis.size)
    distance = np.zeros_like(axis)
    neighbours = current[active] + direction
    distance[active] = np.abs(axis[neighbours] - axis[active])
    active &= distance < abs(instrument.truncation)
    for step in range(1, axis.size):
        current = current[active]
        rate = rate[active]
        if not current.size:
            break
        neighbours = current + step * direction
        distance = np.abs(axis[neighbours] - axis[current])
        weight = np.exp(
            -rate * distance ** (exponent if np.isscalar(exponent) else exponent[current])
        )
        numerator[current] += weight * symmetric[neighbours]
        normalizer[current] += weight
        # The Java loop tests the previous point's distance and weight.
        next_index = neighbours + direction
        active = (
            (next_index >= 0)
            & (next_index < axis.size)
            & (distance < abs(instrument.truncation))
            & (weight > 0.001)
        )
    return numerator / normalizer


def isolated_peaks(instrument, *, step=0.004):
    low, high = instrument.limits
    if low == 20 and high == 170:
        # film1 crosses MAUD's sub-grid width floor between 80.74 and 139.66 degrees.
        centres = np.r_[np.linspace(23, 78, 6), np.linspace(145, 167, 3)]
    else:
        centres = np.r_[np.linspace(low + 3, 86, 6), np.linspace(100, high - 3, 3)]
    for centre in centres:
        width, mixing = width_and_mixing(centre, instrument)
        half_window = min(max(1.0, 12 * width), 176 - centre)
        radius = int(half_window / step)
        offsets = step * np.arange(-radius, radius + 1)
        symmetric = pseudo_voigt(offsets, width, mixing)
        axis = centre + offsets
        yield centre, axis, symmetric, maud_asymmetry(axis, symmetric, instrument)


def normalized_shape(profile):
    return profile / np.sum(profile)


def relative_l2(actual, expected):
    reference = normalized_shape(expected)
    return np.linalg.norm(normalized_shape(actual) - reference) / np.linalg.norm(reference)


def fcj_profile(axis, centre, width, mixing, apertures):
    """Integrate the Finger-Cox-Jephcoat overlap over the axial divergence."""
    small, large = sorted(apertures)
    cosine = np.cos(np.deg2rad(centre))
    end = min(small + large, abs(np.tan(np.deg2rad(centre))))
    kink = min(end, large - small)
    integral, mass = np.zeros_like(axis), 0.0
    nodes, weights = np.polynomial.legendre.leggauss(48)
    for left, right in ((0.0, kink), (kink, end)):
        if left == right:
            continue
        divergence = left + (nodes + 1) * (right - left) / 2
        diffracted_cosine = cosine * np.sqrt(1 + divergence**2)
        shift = np.rad2deg(np.arccos(diffracted_cosine))
        overlap = (
            np.minimum(1, (small + large - divergence) / (2 * small))
            if small
            else np.ones_like(divergence)
        )
        weight = (
            (right - left)
            * weights
            * overlap
            / ((1 + divergence**2) * np.sqrt(1 - diffracted_cosine**2))
        )
        mass += weight.sum()
        integral += weight @ pseudo_voigt(axis[None, :] - shift[:, None], width, mixing)
    return integral / mass if mass else pseudo_voigt(axis - centre, width, mixing)


def conversion_note_residual(instrument, apertures):
    """The note uses ten midpoint peaks on the default 10 to 150 degree scan."""
    squared_errors = []
    centres = 10 + (np.arange(10) + 0.5) * 14
    for centre in centres:
        width, mixing = width_and_mixing(centre, instrument)
        reach = abs(instrument.truncation) + 20 * width
        axis = centre - reach + np.arange(int(2 * reach / 0.02) + 1) * 0.02
        symmetric = pseudo_voigt(axis - centre, width, mixing)
        maud = maud_asymmetry(axis, symmetric, instrument)
        fcj = fcj_profile(axis, centre, width, mixing, apertures)
        squared_errors.append((np.linalg.norm(fcj - maud) / np.linalg.norm(maud)) ** 2)
    errors = np.array(squared_errors)
    return 100 * np.sqrt(np.mean(errors)), 100 * np.sqrt(np.mean(errors[centres > 90]))
