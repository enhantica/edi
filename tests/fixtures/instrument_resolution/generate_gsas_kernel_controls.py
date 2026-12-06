"""Replace only the GSAS-II profile kernels with their physical integrals."""

from __future__ import annotations

import argparse
from pathlib import Path

import numpy as np
from generate_gsas_reference import FIXTURES, simulate
from GSASII import GSASIIpwd, pypowder
from scipy.special import erfcx, exp1, ndtr

FCJ_NODES, FCJ_WEIGHTS = np.polynomial.legendre.leggauss(128)


def cw_kernel(pos, sig, gam, shl, x):
    if len(x) < 2:
        return 0.0, 1.0
    cos_pos = np.cos(np.deg2rad(pos))
    xi = (FCJ_NODES + 1) * min(shl, abs(np.tan(np.deg2rad(pos)))) / 2
    sin_angle = np.sqrt(1 - cos_pos**2 * (1 + xi**2))
    # In xi = axial displacement / L, the FCJ endpoint singularity cancels.
    weight = FCJ_WEIGHTS * (shl - xi) / ((1 + xi**2) * sin_angle)
    weight /= weight.sum()
    angle = np.rad2deg(np.arccos(cos_pos * np.sqrt(1 + xi**2)))
    delta = (x[None, :] - angle[:, None]).ravel()
    profile = weight @ pypowder.pypsvfcjo(delta.size, delta, pos, sig, gam, 0.0).reshape(
        len(FCJ_NODES), -1
    )
    return profile, np.trapezoid(100 * profile, x)


def tof_kernel(pos, a, b, sig, gam, x):
    dt = x - pos
    fg = np.sqrt(8 * np.log(2) * sig)
    h = (
        fg**5
        + 2.69269 * fg**4 * gam
        + 2.42843 * fg**3 * gam**2
        + 4.47163 * fg**2 * gam**3
        + 0.07842 * fg * gam**4
        + gam**5
    ) ** 0.2
    q = gam / h
    eta = q * (1.36603 + q * (-0.47719 + q * 0.11116))
    std = h / np.sqrt(8 * np.log(2))

    def gauss(rate, t):
        z = (rate * std + t / std) / np.sqrt(2)
        out = np.empty_like(z)
        good = z >= 0
        out[good] = np.exp(-0.5 * (t[good] / std) ** 2) * erfcx(z[good]) / 2
        out[~good] = np.exp(rate * (t[~good] + rate * std**2 / 2)) * ndtr(-z[~good] * np.sqrt(2))
        return out

    def lorentz(rate, t):
        z = rate * (t + 0.5j * h)
        out = np.empty_like(z)
        direct = np.abs(z) < 300
        out[direct] = np.exp(z[direct]) * exp1(z[direct])
        inv = 1 / z[~direct]
        out[~direct] = inv * (1 + inv * (-1 + inv * (2 - 6 * inv)))
        return -out.imag / np.pi

    # The rising and decaying halves integrate over opposite sides of the peak.
    profile = (
        a
        * b
        / (a + b)
        * ((1 - eta) * (gauss(a, dt) + gauss(b, -dt)) + eta * (lorentz(a, dt) + lorentz(b, -dt)))
    )
    return profile, np.trapezoid(profile, x)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    output = parser.parse_args().output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    GSASIIpwd.getFCJVoigt3 = cw_kernel
    GSASIIpwd.getEpsVoigt = tof_kernel
    for filename, bank, start, stop, count in (
        ('gsas2_hb2a.instprm', 1, 25.0, 115.0, 4501),
        ('isishrpd.prm', 1, 25.0, 110.0, 5000),
        ('isishrpd.prm', 2, 20.0, 80.0, 4500),
    ):
        # HRPD bank 2 has a Bragg centre just below its first measured point.
        padding = 25 if filename == 'isishrpd.prm' and bank == 2 else 0
        simulate(output, filename, bank, (start, stop), count, lower_padding=padding)
        folder = f'{Path(filename).stem}-bank{bank}'
        axis = np.load(output / folder / 'x.npy')
        if not np.array_equal(axis, np.load(FIXTURES / folder / 'x.npy')):
            raise ValueError(f'{folder}: changed the original GSAS-II axis')


if __name__ == '__main__':
    main()
