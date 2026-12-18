"""Measure the NaCl peak from rietx's published TOPAS-64 v6 profile."""

import argparse
import hashlib
import json
from pathlib import Path

import numpy as np
from scipy.interpolate import BSpline

RIETX_REVISION = 'c40be3a7ba0f85ddd4166deee621c0e26751cdc2'
SHA256 = '986f9809c2d4d5e362182492a7d7a406f4646d45fff5d25f50df3fec4a2f52c5'


def area(path):
    if hashlib.sha256(path.read_bytes()).hexdigest() != SHA256:
        raise ValueError('This is not the published NaCl P-spline TOPAS reference')
    axis, intensity = np.loadtxt(path).T
    # rietx tests/topas_export_cases.py declares this cubic background.
    breaks = np.linspace(axis[0], axis[-1], 12)
    knots = np.r_[np.repeat(breaks[0], 3), breaks, np.repeat(breaks[-1], 3)]
    background = BSpline(knots, 200 + 30 * np.cos(np.arange(14) / 3), 3)(axis)
    within = abs(axis - 50.3668) <= 6
    return float(np.sum((intensity - background)[within]) * (axis[1] - axis[0]))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('receipt', type=Path)
    args = parser.parse_args()
    args.receipt.write_text(
        json.dumps(
            {
                'rietx_revision': RIETX_REVISION,
                'source': args.source.name,
                'sha256': SHA256,
                'nacl_200_area': area(args.source),
            },
            indent=2,
        )
        + '\n'
    )


if __name__ == '__main__':
    main()
