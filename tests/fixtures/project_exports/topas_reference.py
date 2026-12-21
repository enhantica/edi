"""Measure the NaCl peak from rietx's published TOPAS-64 v6 profile."""

import argparse
import hashlib
import json
import runpy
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


def rietx_profile(source_tree):
    """Evaluate the same zero-cycle model as the hand-written native job."""
    import rietx as rx  # noqa: PLC0415

    from tests.fixtures.project_exports import powder  # noqa: PLC0415

    controls = runpy.run_path(source_tree / 'tests/topas_export_cases.py')
    instrument = controls['_tchz'](
        rx.Instrument.constant_wavelength_neutron(2.4),
        **{key: powder.CW_WIDTHS[key] for key in 'uvwxy'},
    )
    instrument = instrument.model_copy(
        update={
            'background': controls['BackgroundChebyshev'](
                coefficients=[controls['P'](value=10.0)]
            ),
        }
    )
    # rietx holds the neutron structure-factor convention that its TOPAS writer scales by 100.
    structure = rx.Structure(phases=[controls['nacl'](scale=0.002)])
    reference = rx.Refinement(structure, instrument, history=False)
    grid = np.asarray([point[0] for point in powder.observations('neutron')])
    return np.asarray(reference.predict(grid)).tolist()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('receipt', type=Path)
    parser.add_argument('--rietx-source', type=Path)
    args = parser.parse_args()
    if args.rietx_source:
        values = json.dumps(rietx_profile(args.rietx_source), separators=(',', ':'))
        args.receipt.with_name('topas_rietx_profile.json').write_text(
            json.dumps(
                {
                    'rietx_revision': RIETX_REVISION,
                    'ycalc_sha256': hashlib.sha256(values.encode()).hexdigest(),
                    'ycalc': json.loads(values),
                },
                separators=(',', ':'),
            )
            + '\n'
        )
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
