"""Advance experiment byte pins after reversing the documented category moves.

The capture is a JSON list of case, rule, path, capture, before, and after rows.
Each capture names a saved experiment beside the JSON, after the existing
input metadata adapters. Both full-file hashes must match the measured row.
"""

import argparse
import csv
import hashlib
import itertools
import json
from pathlib import Path

from tests.fixtures.project_categories.historical_bytes import units

ROOT = Path(__file__).parent
REASON = 'Experiment category order from crysta 0d3887f43; payload bytes unchanged'
MOVES = {
    b'_instrument': (240, 212),
    b'_excluded_region': (260, 214),
    b'_excluded_reflection': (265, 215),
    b'_linked_structure': (280, 235),
}


def category_order(path):
    rows = (line for line in path.read_text().splitlines() if not line.startswith('#'))
    return {
        row['edi_name'].encode(): (int(row['order']), index)
        for index, row in enumerate(csv.DictReader(rows, delimiter='\t'))
    }


def category(unit):
    return unit[0][0].removeprefix(b'loop:').split(b'.', 1)[0]


def verify_experiment(data, row, before, after):
    head, entries, prefixes, tail = units(data)
    groups = [
        (name, list(group))
        for name, group in itertools.groupby(zip(entries, prefixes, strict=True), key=category)
    ]
    names = [name for name, _ in groups]
    if len(set(names)) != len(names) or names != sorted(names, key=after.__getitem__):
        message = 'The captured experiment must have one block per category in the new order'
        raise ValueError(message)
    original = (
        head
        + b''.join(
            prefix + payload
            for _, group in sorted(groups, key=lambda group: before[group[0]])
            for (_, payload), prefix in group
        )
        + tail
    )
    if hashlib.sha256(original).hexdigest() != row['before']:
        message = f'Only moving experiment categories must recover the prior hash: {row["path"]}'
        raise ValueError(message)
    if hashlib.sha256(data).hexdigest() != row['after']:
        message = f'The new file must reproduce its captured hash: {row["path"]}'
        raise ValueError(message)


def advance(capture, before_categories, after_categories):
    before = category_order(before_categories)
    after = category_order(after_categories)
    if (
        before.keys() != after.keys()
        or {key: (old[0], after[key][0]) for key, old in before.items() if old != after[key]}
        != MOVES
    ):
        message = 'The old and new dictionaries must differ by the four documented order numbers'
        raise ValueError(message)
    rows = json.loads(capture.read_text())
    identities = {(row['case'], row['rule'], row['path']) for row in rows}
    pairs = {(case, path) for case, _, path in identities}
    if (
        len(rows) != len(identities)
        or len(pairs) != 20
        or len({case for case, _ in pairs}) != 9
        or identities
        != {(case, rule, path) for case, path in pairs for rule in ('iucr_19', 'iucr_99')}
    ):
        message = 'The update requires both uncertainty rules for all twenty affected experiments'
        raise ValueError(message)
    pins_path = ROOT / 'saved-main.json'
    transitions_path = ROOT / 'rounded-save-transitions.json'
    pins = json.loads(pins_path.read_text())
    transitions = json.loads(transitions_path.read_text())
    for row in rows:
        case, rule, name = (row[key] for key in ('case', 'rule', 'path'))
        expected = pins['projects'][case][rule]
        if (
            not name.startswith('experiments/')
            or not name.endswith('.edi')
            or expected[name] != row['before']
        ):
            message = 'Only currently pinned experiment files may enter this transition'
            raise ValueError(message)
        verify_experiment((capture.parent / row['capture']).read_bytes(), row, before, after)
        expected[name] = row['after']
        transitions['changes'].append(
            {key: row[key] for key in ('case', 'rule', 'path', 'before', 'after')}
            | {'reason': REASON}
        )
    pins_path.write_text(json.dumps(pins, indent=2, sort_keys=True) + '\n')
    transitions_path.write_text(json.dumps(transitions, indent=2) + '\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('before_categories', type=Path)
    parser.add_argument('after_categories', type=Path)
    args = parser.parse_args()
    advance(args.capture, args.before_categories, args.after_categories)


if __name__ == '__main__':
    main()
