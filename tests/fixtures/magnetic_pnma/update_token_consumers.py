"""Refresh the exact consumer inventory after qualifying all changed fields."""

import argparse
import json
from pathlib import Path

from tests.fixtures.magnetic_pnma import token_census

ROOT = Path(__file__).resolve().parents[3]
FIXTURE = Path(__file__).with_name('token-consumers.json')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('crysta_source', type=Path)
    parser.add_argument('provenance')
    args = parser.parse_args()
    inventory = json.loads(FIXTURE.read_text())
    sources = token_census.source_tree(ROOT, args.crysta_source)
    nodes, _, consumers = token_census.field_consumers(sources)
    inventory['consumers'] = token_census.normalized_consumers(
        nodes, consumers, inventory['aliases']
    )
    inventory['provenance'] = args.provenance
    FIXTURE.write_text(json.dumps(inventory, indent=2) + '\n')


if __name__ == '__main__':
    main()
