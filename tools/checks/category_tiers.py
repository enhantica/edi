#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Every category of the model has its sidebar place (edi ADR-0118).

A category missing from the table of places in app/src/category_list_model.cpp falls through to
the Extra tab, which is how ISODISTORT's mode norms ended up there as editable groups. This check
reads every category of edi's model from data/category-census.json and refuses one that the table
does not name.

Usage: category_tiers.py               check the tree
       category_tiers.py --self-test   drops one place and expects it refused
"""

from __future__ import annotations

import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CENSUS = ROOT / 'data/category-census.json'
PLACES = ROOT / 'app/src/category_list_model.cpp'
TABLE = re.compile(r'static const QHash<QString, Place> places\{(.*?)\n    \};', re.DOTALL)
KEY = re.compile(r'\{QStringLiteral\("([a-z0-9_]+)"\),')


def problems(census: dict, source: str) -> list[str]:
    table = TABLE.search(source)
    if table is None:
        return [f'{PLACES.relative_to(ROOT)}: no table of places found']
    placed = set(KEY.findall(table.group(1)))
    names = sorted({c['name'].lstrip('_') for c in census['categories']})
    return [
        f'{name}: no sidebar place in {PLACES.relative_to(ROOT)}'
        for name in names
        if name not in placed
    ]


def self_test(census: dict, source: str) -> int:
    name = min(c['name'].lstrip('_') for c in census['categories'])
    planted = re.sub(rf'\{{QStringLiteral\("{name}"\), \{{[^}}]*\}}\}},', '', source, count=1)
    found = problems(census, planted)
    if found != [f'{name}: no sidebar place in {PLACES.relative_to(ROOT)}']:
        print(f'category_tiers self-test: dropping {name} gave {found}', file=sys.stderr)
        return 1
    print('category_tiers self-test: a dropped place is refused')
    return 0


def main() -> int:
    census = json.loads(CENSUS.read_text())
    source = PLACES.read_text()
    if sys.argv[1:] == ['--self-test']:
        return self_test(census, source)
    found = problems(census, source)
    for line in found:
        print(line, file=sys.stderr)
    if not found:
        count = len(census['categories'])
        print(f'category_tiers: {count} census categories all have a sidebar place')
    return 1 if found else 0


if __name__ == '__main__':
    sys.exit(main())
