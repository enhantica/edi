# SPDX-License-Identifier: BSD-3-Clause
"""Write pd-neut-cwl_lbco-hrpt_nexus's measured data as a plain NeXus file.

The HRPT pattern of pd-neut-cwl_lbco-hrpt, read from a ``x y sy`` file, becomes one NXentry with
an NXdata (2θ in degrees, intensity and its errors) and the monochromator wavelength. h5py writes
it, so the file does not come from edi's own HDF5 writer.

Usage (h5py is not in edi's environments)::

    pixi exec --spec h5py=3.12 --spec python=3.12 -- \
        python tools/cli_projects/build_nexus_example.py \
        hrpt.xye docs/user/cli/pd-neut-cwl_lbco-hrpt_nexus/project/data/hrpt.nxs
"""

from __future__ import annotations

import sys

import h5py
import numpy as np

WAVELENGTH = 1.494  # Å, HRPT's setting for this pattern


def main(source: str, target: str) -> None:
    x, y, sy = np.loadtxt(source, unpack=True)
    with h5py.File(target, 'w', libver='earliest', track_order=True) as f:
        entry = f.create_group('entry')
        entry.attrs['NX_class'] = 'NXentry'
        entry.attrs['default'] = 'data'
        entry['title'] = 'La0.5Ba0.5CoO3 on HRPT'
        mono = entry.create_group('instrument').create_group('monochromator')
        entry['instrument'].attrs['NX_class'] = 'NXinstrument'
        entry['instrument/name'] = 'HRPT'
        mono.attrs['NX_class'] = 'NXmonochromator'
        mono['wavelength'] = WAVELENGTH
        mono['wavelength'].attrs['units'] = 'angstrom'
        data = entry.create_group('data')
        data.attrs['NX_class'] = 'NXdata'
        data.attrs['signal'] = 'intensity'
        data.attrs['axes'] = 'two_theta'
        data['two_theta'] = x
        data['two_theta'].attrs['units'] = 'degrees'
        data['intensity'] = y
        data['intensity'].attrs['units'] = 'counts'
        data['intensity_errors'] = sy


if __name__ == '__main__':
    main(*sys.argv[1:3])
