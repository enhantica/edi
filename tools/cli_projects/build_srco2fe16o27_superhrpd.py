# SPDX-License-Identifier: BSD-3-Clause
"""Rebuild the four-pattern SrCo₂Fe₁₆O₂₇ project from the published supplement."""

from __future__ import annotations

import argparse
import hashlib
import math
import shutil
from pathlib import Path
from zipfile import ZipFile

import gemmi

ARCHIVE_SHA256 = 'bc2d1a0939c5951dabc763f1e67f867efd6843ce9f6d77020bed05f7285029c6'
BANKS = {
    'high_angle': ('High-Angle_Bank_Co2.dat_0', 'time_of_flight', 'time_of_flight', 9952),
    'ninety_degree': ('90-Degree_Bank_Co2.dat_0', 'time_of_flight', 'time_of_flight', 9951),
    'low_angle': ('Low-Angle_Bank_Co2.dat_0', 'time_of_flight', 'time_of_flight', 5746),
    'sxrd': ('Co2.xye_0', '2theta_scan', 'two_theta', 147500),
}
SEED = (
    Path(__file__).resolve().parents[2]
    / 'docs'
    / 'user'
    / 'cli'
    / 'pd-neut-tof-xray-cwl_srco2fe16o27-superhrpd'
    / 'seed'
)


def build(archive: Path, destination: Path) -> None:
    if hashlib.sha256(archive.read_bytes()).hexdigest() != ARCHIVE_SHA256:
        msg = f'{archive} does not match the published in5078sup2.zip'
        raise ValueError(msg)
    with ZipFile(archive) as source:
        data = gemmi.cif.read_string(source.read('CIFs/pdCIF_SrCo2Fe16O27.cif').decode('utf-8'))
    shutil.copytree(SEED, destination)
    for bank, (block, axis, field, points) in BANKS.items():
        rows = data[block].find('_pd_', [f'meas_{axis}', 'meas_intensity_total', 'proc_ls_weight'])
        if len(rows) != points:
            msg = f'{block} has {len(rows)} observations, expected {points}'
            raise ValueError(msg)
        path = destination / 'experiments' / f'{bank}.edi'
        with path.open('a', encoding='utf-8') as stream:
            stream.write(
                f'\nloop_\n_data.{field}\n_data.id\n_data.intensity_meas\n_data.intensity_meas_su\n'
            )
            for index, (x, y, weight) in enumerate(rows, start=1):
                sigma = 1 / math.sqrt(float(weight))
                stream.write(f'{x} {index} {y} {sigma:.14g}\n')


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('archive', type=Path, help='published in5078sup2.zip')
    parser.add_argument('destination', type=Path, help='new Edi project directory')
    args = parser.parse_args()
    build(args.archive, args.destination)


if __name__ == '__main__':
    main()
