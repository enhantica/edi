# SPDX-License-Identifier: BSD-3-Clause
"""Rebuild the four-pattern SrCo₂Fe₁₆O₂₇ project from the published supplement."""

from __future__ import annotations

import argparse
import gzip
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
    / 'guides'
    / 'srco2fe16o27-joint-refinement'
    / 'seed'
)


def read_profiles(archive: Path) -> gemmi.cif.Document:
    """Open the published pattern file after checking its archive."""
    if hashlib.sha256(archive.read_bytes()).hexdigest() != ARCHIVE_SHA256:
        msg = f'{archive} does not match the published in5078sup2.zip'
        raise ValueError(msg)
    with ZipFile(archive) as source:
        return gemmi.cif.read_string(source.read('CIFs/pdCIF_SrCo2Fe16O27.cif').decode('utf-8'))


def write_topas(archive: Path, destination: Path) -> None:
    """Write TOPAS's calculated intensities and their published axis, one column per file."""
    data = read_profiles(archive)
    destination.mkdir(parents=True, exist_ok=True)
    for bank, (block, axis, _field, points) in BANKS.items():
        for name, tag in (
            (bank, '_pd_calc_intensity_total'),
            (f'{bank}_axis', f'_pd_meas_{axis}'),
        ):
            column = data[block].find_loop(tag)
            if len(column) != points:
                msg = f'{block} has {len(column)} values of {tag}, expected {points}'
                raise ValueError(msg)
            # No time stamp in the header, so the same input gives the same bytes.
            text = '\n'.join(column) + '\n'
            (destination / f'{name}.txt.gz').write_bytes(gzip.compress(text.encode(), mtime=0))


def write_model(refined: Path, destination: Path) -> None:
    """Copy a refined project without its measured patterns: each keeps only its range."""
    with ZipFile(refined) as source:
        for name in source.namelist():
            if name.endswith('/'):
                continue
            path = destination / Path(*Path(name).parts[1:])
            text = source.read(name).decode('utf-8')
            if path.parent.name == 'experiments':
                field = BANKS[path.stem][2]
                text, _, rows = text.partition(f'loop_\n_data.{field}\n')
                axis = [row.split()[0] for row in rows.splitlines() if row and row[0] != '_']
                step = (float(axis[-1]) - float(axis[0])) / (len(axis) - 1)
                text += (
                    f'_data_range.{field}_min {axis[0]}\n'
                    f'_data_range.{field}_max {axis[-1]}\n'
                    f'_data_range.{field}_step {step:.6g}\n'
                )
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text, encoding='utf-8')


def build(archive: Path, destination: Path) -> None:
    data = read_profiles(archive)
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
    parser.add_argument('archive', type=Path, help='published in5078sup2.zip, or the project ZIP')
    parser.add_argument('destination', type=Path, help='new Edi project directory')
    parser.add_argument(
        '--topas',
        action='store_true',
        help="write TOPAS's calculated intensities and axes to the destination instead",
    )
    parser.add_argument(
        '--model',
        action='store_true',
        help='write the refined project ZIP given as archive without its measured patterns',
    )
    args = parser.parse_args()
    write = write_model if args.model else write_topas if args.topas else build
    write(args.archive, args.destination)


if __name__ == '__main__':
    main()
