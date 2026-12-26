"""Patterns of body-centred iron from textbook formulas, for the Auto fit rule.

Nothing here calls edi or crysta. Structure factor: F = 2 b exp(-B s^2), s = sin(theta) / lambda.
Constant wavelength: Lorentz factor 1 / (2 sin^2(theta) cos(theta)) and the pseudo-Voigt of
Thompson, Cox and Hastings, J. Appl. Cryst. 20, 79 (1987). Time of flight: d^4 sin(theta) and two
exponentials convolved with a Gaussian, Jorgensen et al., J. Appl. Cryst. 11, 114 (1978).
"""

import math

import numpy as np

CELL = 2.886
LENGTH = 9.45  # fm, iron, Sears 1992
WAVELENGTH = 1.5
BANK = 90.0
DIFC = 10000.0


def reflections(d_min, cell=CELL):
    """Return d and multiplicity of each family of Im-3m with h + k + l even."""
    limit = int(cell / d_min) + 1
    found = {}
    span = range(-limit, limit + 1)
    for h in span:
        for k in span:
            for index in span:
                square = h * h + k * k + index * index
                if square and (h + k + index) % 2 == 0 and cell / math.sqrt(square) >= d_min:
                    found[square] = found.get(square, 0) + 1
    return [(cell / math.sqrt(square), count) for square, count in sorted(found.items())]


def intensity(d, adp_iso):
    """Return F squared in barn for one cell."""
    return (2 * LENGTH / 10 * math.exp(-adp_iso / (4 * d * d))) ** 2


def strengths(d_min, adp_iso):
    """Return d and multiplicity times F squared of each family of the iron cell."""
    return [(d, count * intensity(d, adp_iso)) for d, count in reflections(d_min)]


def constant_wavelength(two_theta, peaks, *, scale, background=0.0, gauss, lorentz):
    """Return the pattern of `peaks`, each a d spacing and its multiplicity times F squared."""
    total = np.full(len(two_theta), float(background))
    for d, strength in peaks:
        theta = math.asin(WAVELENGTH / (2 * d))
        tangent = math.tan(theta)
        gaussian_width = math.sqrt(gauss[0] * tangent**2 + gauss[1] * tangent + gauss[2])
        lorentzian_width = lorentz[0] * tangent + lorentz[1] / math.cos(theta)
        width = (
            gaussian_width**5
            + 2.69269 * gaussian_width**4 * lorentzian_width
            + 2.42843 * gaussian_width**3 * lorentzian_width**2
            + 4.47163 * gaussian_width**2 * lorentzian_width**3
            + 0.07842 * gaussian_width * lorentzian_width**4
            + lorentzian_width**5
        ) ** 0.2
        part = lorentzian_width / width
        mixing = 1.36603 * part - 0.47719 * part**2 + 0.11116 * part**3
        offset = two_theta - 2 * math.degrees(theta)
        lorentzian = 2 / (math.pi * width) / (1 + 4 * (offset / width) ** 2)
        gaussian = (
            2
            / width
            * math.sqrt(math.log(2) / math.pi)
            * np.exp(-4 * math.log(2) * (offset / width) ** 2)
        )
        area = scale * strength
        area /= 2 * math.sin(theta) ** 2 * math.cos(theta)
        total += area * (mixing * lorentzian + (1 - mixing) * gaussian)
    return total


def _tail(rate, offset, variance):
    """Return exp(u) erfc(y) of one exponential with the Gaussian, without overflow."""
    u = rate / 2 * (rate * variance + 2 * offset)
    y = (rate * variance + offset) / math.sqrt(2 * variance)
    result = np.empty(len(offset))
    for i, (a, b) in enumerate(zip(u, y, strict=True)):
        if b < 20:
            result[i] = math.exp(a) * math.erfc(b)
        else:
            series = 1 - 1 / (2 * b * b) + 3 / (4 * b**4)
            result[i] = math.exp(a - b * b) / (b * math.sqrt(math.pi)) * series
    return result


def time_of_flight(time, peaks, *, scale, background=0.0, rise=(0, 0), decay, sigma):
    """Return the pattern of `peaks`, each a d spacing and its multiplicity times F squared."""
    total = np.full(len(time), float(background))
    for d, strength in peaks:
        alpha = rise[0] + rise[1] / d
        beta = decay[0] + decay[1] / d**4
        variance = sigma[0] + sigma[1] * d**2 + sigma[2] * d**4
        offset = time - DIFC * d
        near = np.abs(offset) < 60 * math.sqrt(variance) + 60 / beta
        shape = np.zeros(len(time))
        shape[near] = (
            alpha
            * beta
            / (2 * (alpha + beta))
            * (_tail(alpha, offset[near], variance) + _tail(beta, -offset[near], variance))
        )
        area = scale * strength * d**4
        total += area * math.sin(math.radians(BANK / 2)) * shape
    return total


def single_crystal(d, *, scale, adp_iso):
    return np.array([scale * intensity(spacing, adp_iso) for spacing in d])


def least_squares(model, start, observed, sigma):
    """Fit the named values by Gauss-Newton with halved steps; return values, uncertainties, sum.

    The uncertainties carry the goodness of fit, as edi gives them.
    """
    names = list(start)
    values = np.array([start[name] for name in names], dtype=float)

    def residuals(point):
        calculated = model(**dict(zip(names, map(float, point), strict=True)))
        return (observed - calculated) / sigma

    def slopes(point):
        columns = []
        for i in range(len(names)):
            step = np.zeros(len(names))
            step[i] = 1e-5 * max(abs(point[i]), 1e-2)
            columns.append((residuals(point - step) - residuals(point + step)) / (2 * step[i]))
        return np.array(columns).T

    left = residuals(values)
    for _ in range(200):
        shift = np.linalg.lstsq(slopes(values), left, rcond=None)[0]
        while np.abs(shift).max() > 1e-14:
            trial = residuals(values + shift)
            if trial @ trial <= left @ left:
                break
            shift /= 2
        else:
            break
        gain = left @ left - trial @ trial
        values, left = values + shift, trial
        if gain < 1e-10 * (left @ left):
            break
    total = float(left @ left)
    columns = slopes(values)
    spread = np.linalg.inv(columns.T @ columns) * total / (len(left) - len(names))
    uncertainties = np.sqrt(np.diag(spread))
    return (
        dict(zip(names, map(float, values), strict=True)),
        dict(zip(names, map(float, uncertainties), strict=True)),
        total,
    )


def f_ratio(fixed, best, points, fitted, held):
    """F of the fit with `held` more fixed values (Hamilton, Acta Cryst. 18, 502, 1965)."""
    return (fixed / best - 1) * (points - fitted) / held
