# SPDX-License-Identifier: BSD-3-Clause
"""Integral breadth and the published Le Mans round-robin size."""

import math

# Balzar et al. (2004), Table 4, Le Mans with standard strain.
LE_MANS_SIZE_ANGSTROM = 224
LE_MANS_RELATIVE_TOLERANCE = 0.05


def volume_weighted_size(wavelength, size_lorentz, size_gauss):
    """Balzar et al. (2004), equation 18, at cos(theta) = 1."""
    lorentz = math.pi / 2 * size_lorentz
    if size_gauss == 0:
        breadth = lorentz
    else:
        gauss = math.sqrt(size_gauss) / 2 * math.sqrt(math.pi / math.log(2))
        ratio = lorentz / (math.sqrt(math.pi) * gauss)
        breadth = gauss * math.exp(-(ratio**2)) / math.erfc(ratio)
    return wavelength / math.radians(breadth)
