"""The iron pattern of projects.py with peaks whose tails are longer than those of a Lorentzian.

Each peak is eta times a Lorentzian plus 1 - eta times a Gaussian of the same width, the
pseudo-Voigt of G. K. Wertheim et al., Rev. Sci. Instrum. 45, 1369 (1974), here with eta above 1,
which is no physical peak shape. The project fits a pseudo-Voigt with eta as a parameter.
"""

import math

import numpy as np

from tests.fixtures.auto_fit_groups import projects
from tests.fixtures.auto_fit_rule import patterns

MIXING = 1.7
# Narrow peaks, a cell 2.2 % off and the atoms on a wrong place.
START = {'z': 0.25, 'a': 2.95 * 1.022, 'c': 4.18 * 0.978} | {
    name: projects.TRUTH[name] * 0.16 for name in 'uvw'
}


def calculate(angles, mixing, along_angle=0.0, **v):
    """Return the pattern at the measured angles, for the values named in projects.TRUTH.

    The mixing at a peak is `mixing` plus `along_angle` times its angle in degrees.
    """
    part = 2 * (angles - angles[0]) / (angles[-1] - angles[0]) - 1
    total = v['level'] + v['slope'] * part
    for (_, along), (d, count) in projects._families(v['a'], v['c']):
        theta = math.asin(patterns.WAVELENGTH / (2 * d))
        tangent = math.tan(theta)
        width = math.sqrt(v['u'] * tangent**2 + v['v'] * tangent + v['w'])
        offset = (angles - 2 * math.degrees(theta) - v['zero']) / width
        lorentzian = 2 / math.pi / (1 + 4 * offset**2)
        gaussian = 2 * math.sqrt(math.log(2) / math.pi) * np.exp(-4 * math.log(2) * offset**2)
        wave = math.cos(2 * math.pi * math.sqrt(along) * v['z']) ** 2
        area = v['scale'] * count * patterns.intensity(d, v['adp_iso']) * wave
        area /= 2 * math.sin(theta) ** 2 * math.cos(theta)
        share = mixing + along_angle * 2 * math.degrees(theta)
        total += area / width * (share * lorentzian + (1 - share) * gaussian)
    return total


def project_files(mixing=MIXING, noise=1, truth=(), start=(), along_angle=0.0):
    """Return the files of the project at its poor start, with eta 0.5.

    Noise multiplies the uncertainties and the scatter; truth and start replace single values.
    """
    case = projects.Case(start=projects.NEAR | START | dict(start))
    projects.CASES['long-tails'] = case
    try:
        files = {path: raw.decode() for path, raw in projects.project_files('long-tails').items()}
    finally:
        del projects.CASES['long-tails']
    pure = calculate(case.angles, mixing, along_angle, **projects.TRUTH | dict(truth))
    sigma = noise * np.sqrt(pure)
    observed = pure + sigma * np.where(np.arange(len(pure)) % 2, -1.0, 1.0)

    def rows(*columns):
        return '\n'.join(
            f'{angle:.10g} {value:.10g} {error:.10g}'
            for angle, value, error in zip(case.angles, *columns, strict=True)
        )

    text = files['experiments/bank.edi'].replace(rows(*case.observations()), rows(observed, sigma))
    text = text.replace(
        'cwl_tch_pseudo_voigt',
        'cwl_pseudo_voigt_berar_baldinozzi\n'
        '_peak_profile.mixing_eta_0 0.5\n_peak_profile.mixing_eta_1 0',
    )
    files['experiments/bank.edi'] = '\n'.join(
        line for line in text.split('\n') if 'broad_lorentz' not in line
    )
    return {path: text.encode() for path, text in files.items()}
