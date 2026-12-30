# SPDX-License-Identifier: BSD-3-Clause
"""Record the authored end of a fit beside its live app example."""

import argparse
import csv
import hashlib
import json
import math
import re
from decimal import Decimal
from pathlib import Path

CHI = 'fit_result.reduced_chi_square'
NAME = re.compile(r'^\d+-after_([a-z0-9_-]+)$')


def half_place(text):
    return float(Decimal('0.5').scaleb(Decimal(text).as_tuple().exponent))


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


def record(source):
    raw = (source / 'analysis/results.csv').read_bytes()
    rows = list(csv.DictReader(raw.decode().splitlines()))
    if not rows or any(row['fit_result.success'].lower() != 'true' for row in rows):
        raise ValueError(f'The authored results are incomplete: {source.name}')
    points = {}
    for row in rows:
        key = Path(row['file_path']).name if 'file_path' in row else row['point']
        points[key] = dict(recorded_parameters(row))
    scan = 'file_path' in rows[0]
    if scan:
        chi = sum(float(row[CHI]) for row in rows)
        ceiling = chi + sum(half_place(row[CHI]) for row in rows)
    else:
        analysis = (source / 'analysis/analysis.edi').read_bytes()
        (chi_text,) = re.findall(rb'(?m)^_fit_result\.reduced_chi_square\s+([^\s]+)', analysis)
        text = chi_text.decode()
        chi = float(text)
        ceiling = chi + half_place(text)
    return {
        'source': source.name,
        'results_sha256': hashlib.sha256(raw).hexdigest(),
        'chi_square': chi,
        'chi_square_max': ceiling,
        **(
            {'point_chi_square': {Path(row['file_path']).name: float(row[CHI]) for row in rows}}
            if scan
            else {}
        ),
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
