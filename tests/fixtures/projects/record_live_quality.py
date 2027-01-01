# SPDX-License-Identifier: BSD-3-Clause
"""Record the authored end of a fit beside its live app example."""

import argparse
import csv
import hashlib
import json
import math
import re
from pathlib import Path

NAME = re.compile(r'^\d+-after_([a-z0-9_-]+)$')


def finite_uncertainty(text):
    if not text:
        return None
    value = float(text)
    return value if math.isfinite(value) and value >= 0 else None


def recorded_parameters(row):
    for name, value in row.items():
        key = f'{name}.uncertainty'
        if not value or key not in row:
            continue
        su = row[key]
        # An azimuth/polar angle with no s.u. can name any equivalent magnetic domain.
        # Its moment magnitude remains a comparison.
        if name.endswith(('.spherical_azimuthal', '.spherical_polar')) and (
            finite_uncertainty(su) is None
        ):
            continue
        yield name, [value, su]


def point(row):
    """The name of a row: a scan's data file, or the one point of a single fit."""
    return Path(row.get('file_path') or row['point']).name


def point_chi_square(row):
    """(Rwp / Rexp)², as the reduced chi-square of a row is written with two digits."""
    return (float(row['fit_result.r_wp']) / float(row['fit_result.r_exp'])) ** 2


def point_limit(row):
    """What the fit gave and 0.6 % more: two machines ended up to 0.55 % apart."""
    return f'{1.006 * point_chi_square(row):.3f}'


def record(source):
    raw = (source / 'analysis/results.csv').read_bytes()
    rows = list(csv.DictReader(raw.decode().splitlines()))
    if not rows or any(row['fit_result.success'].lower() != 'true' for row in rows):
        raise ValueError(f'The authored results are incomplete: {source.name}')
    points = {}
    for row in rows:
        points[point(row)] = dict(recorded_parameters(row))
    if len(rows) > 1:
        objectives = {'point_chi_square': {point(row): point_limit(row) for row in rows}}
    else:
        analysis = (source / 'analysis/analysis.edi').read_bytes()
        (text,) = re.findall(rb'(?m)^_fit_result\.reduced_chi_square\s+([^\s]+)', analysis)
        objectives = {'chi_square': text.decode()}
    return {
        'source': source.name,
        'results_sha256': hashlib.sha256(raw).hexdigest(),
        **objectives,
        'points': points,
    }


def rendered(document):
    header = {key: value for key, value in document.items() if key != 'points'}
    rows = [
        f'    {json.dumps(key)}: {json.dumps(value, separators=(",", ":"))}'
        for key, value in document['points'].items()
    ]
    return (
        json.dumps(header, indent=2)[:-2] + ',\n  "points": {\n' + ',\n'.join(rows) + '\n  }\n}\n'
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('destination', type=Path)
    args = parser.parse_args()
    for source in sorted(args.source.iterdir()):
        if match := NAME.fullmatch(source.name):
            path = args.destination / match[1] / 'live-quality.json'
            path.write_text(rendered(record(source)), encoding='utf-8')


if __name__ == '__main__':
    main()
