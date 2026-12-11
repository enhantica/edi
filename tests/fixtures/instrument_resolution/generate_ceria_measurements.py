"""Pack the published sharp and broadened ceria measurements."""

from __future__ import annotations

import argparse
import hashlib
import json
import math
from pathlib import Path

import numpy as np
from GSASII.GSASIIscriptable import G2Project

SOURCE = 'https://mysite.du.edu/~balzar/s-s_rr.htm'
PAPER = 'https://doi.org/10.1107/S0021889804022551'
MEASUREMENTS = {
    'birmingham': ('langf', 1.5406, 227, 3),
    'ill': ('hew', 1.91, 220, 2),
    'isis': ('daym', None, 224, 1),
}


def angular(source, stem, files):
    if stem == 'langf':
        series = []
        for index, seconds in enumerate((20, 70, 80), start=1):
            path = source / f'{files}{index}.xy'
            lines = path.read_text().splitlines()
            raw = np.loadtxt(line for line in lines[2:] if line not in lines[:2])
            if series:
                raw = raw[1:]
            axis, counts = raw[:, :2].T
            series.append(np.column_stack((axis, counts / seconds, np.sqrt(counts) / seconds)))
        return np.concatenate(series)
    raw = np.loadtxt(source / f'{files}.xy', skiprows=2)
    axis, counts = raw[:, :2].T
    return np.column_stack((axis, counts, np.sqrt(counts.clip(min=1))))


def tof(source, output, stem):
    project = G2Project(newgpx=str(output / f'{stem}.gpx'))
    histogram = project.add_powder_histogram(
        str(source / f'{stem}.gs'),
        str(source / 'isishrpd.ins'),
        fmthint='GSAS powder data',
        databank=1,
        instbank=1,
    )
    axis, counts = (np.asarray(histogram.getdata(key)) for key in ('x', 'yobs'))
    weights = np.asarray(histogram.getdata('yweight'))
    included = (weights > 0) & (axis >= 25000) & (axis <= 115000)
    return np.column_stack((axis[included], counts[included], 1 / np.sqrt(weights[included])))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    metadata = {
        'source': SOURCE,
        'paper': PAPER,
        'reference': 'Table 4, zero-strain D_R',
        'measurements': {},
    }
    for key, (stem, wavelength, diameter, uncertainty) in MEASUREMENTS.items():
        values = {}
        for label, suffix in (('sharp', 'sh'), ('broadened', 'br')):
            name = stem + suffix
            values[label] = (
                tof(args.source, args.output, name)
                if wavelength is None
                else angular(args.source, stem, name)
            )
            if len(values[label]) < 1000 or not np.isfinite(values[label]).all():
                raise ValueError(f'The {key} {label} measurement is missing finite samples.')
        d_220 = 5.411858 / math.sqrt(8)
        if wavelength is None:
            # DIFC, DIFA and Zero of the first HRPD bank.
            centre = 48235.19 * d_220 + 1.72 * d_220**2 + 8.0
            half_width = 1800
        else:
            centre = math.degrees(2 * math.asin(wavelength / (2 * d_220)))
            half_width = 1.4
        saved = {}
        for label, rows in values.items():
            window = rows[np.abs(rows[:, 0] - centre) < half_width]
            if len(window) < 25 or not np.all(np.diff(window[:, 0]) > 0):
                raise ValueError(f'The {key} {label} 220 window must be resolved and ordered.')
            directory = args.output / key
            directory.mkdir(exist_ok=True)
            data = directory / f'{label}.tsv'
            np.savetxt(data, window, fmt='%.12g', delimiter='\t')
            saved[label] = {
                'sha256': hashlib.sha256(data.read_bytes()).hexdigest(),
                'rows': len(window),
            }
        metadata['measurements'][key] = {
            'wavelength_angstrom': wavelength,
            'domain_size_angstrom': diameter,
            'uncertainty_angstrom': uncertainty,
            'profile_220': saved,
        }
    (args.output / 'ceria-reference.json').write_text(json.dumps(metadata, indent=2) + '\n')


if __name__ == '__main__':
    main()
