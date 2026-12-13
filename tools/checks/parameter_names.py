#!/usr/bin/env python3
"""Every fittable parameter has the owner's three names (app/data/parameter_names.tsv, ADR-0139).

Refused: a fittable item of crysta's dictionary (`refinable: true`) with no row, a row for an item
the dictionary does not have or that is not fittable, a row with an empty name, and a name carrying
a program code (ABSCOR1, Eta0, SyCos ...). A row key is `category.name` or `category.name@variant`.

    python tools/checks/parameter_names.py [--crysta <crysta source>]

The dictionary is read from --crysta, else CRYSTA_CONSUMER_SRC, else build/crysta-src, as
tools/data/build_labels.py reads it.
"""

from __future__ import annotations

import argparse
import csv
import os
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TABLE = ROOT / 'app/data/parameter_names.tsv'
COLUMNS = ['uid', 'full', 'table', 'sidebar']
# Codes of other programs that the owner ruled out of shown names (2026-12-11).
CODES = re.compile(r'ABSCOR|\bEta\d|SyCos|SySin|\bDtt\d|\bZero\b|Extinc\b|\bEXTI\b|_\w+\.\w+')


def fittable(source: Path) -> set[str]:
    path = source / 'data/dictionary/parameters.tsv'
    rows = (
        line for line in path.read_text(encoding='utf-8').splitlines() if not line.startswith('#')
    )
    return {
        row['uid'] for row in csv.DictReader(rows, delimiter='\t') if row['refinable'] == 'true'
    }


def findings(source: Path, table: Path = TABLE) -> list[str]:
    found = []
    with table.open(encoding='utf-8', newline='') as handle:
        reader = csv.reader(handle, delimiter='\t')
        if next(reader, None) != COLUMNS:
            return [f'{table.name}: the first line must be {" ".join(COLUMNS)}']
        rows = list(reader)
    wanted = fittable(source)
    named = set()
    for number, row in enumerate(rows, 2):
        if len(row) != len(COLUMNS):
            found.append(f'{table.name}:{number}: {len(row)} cells, not {len(COLUMNS)}')
            continue
        uid = row[0].split('@')[0]
        named.add(uid)
        if uid not in wanted:
            found.append(
                f'{table.name}:{number}: {row[0]} is not a fittable item of the dictionary'
            )
        for column, name in zip(COLUMNS[1:], row[1:], strict=True):
            if not name:
                found.append(f'{table.name}:{number}: {row[0]} has no {column} name')
            elif CODES.search(name):
                found.append(
                    f'{table.name}:{number}: the {column} name of {row[0]} '
                    f'carries a program code: {name}'
                )
    found += [
        f'{table.name}: the fittable item {uid} has no row' for uid in sorted(wanted - named)
    ]
    return found


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--crysta')
    args = parser.parse_args()
    env = os.environ.get('CRYSTA_CONSUMER_SRC')
    source = Path(args.crysta) if args.crysta else Path(env) if env else ROOT / 'build/crysta-src'
    found = findings(source)
    for line in found:
        print(line, file=sys.stderr)
    if not found:
        print(f'parameter-names: {len(fittable(source))} fittable items, every one named')
    return 1 if found else 0


if __name__ == '__main__':
    sys.exit(main())
