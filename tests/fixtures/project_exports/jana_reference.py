"""Inspect a Jana powder structure with the GSAS-II reader in the pinned environment."""

import argparse
import json
from pathlib import Path

from GSASII.imports.G2phase import JANA_ReaderClass


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('m50', type=Path)
    args = parser.parse_args()
    reader = JANA_ReaderClass()
    if not reader.ContentsValidator(str(args.m50)) or not reader.Reader(str(args.m50)):
        raise ValueError(reader.errors)
    general = reader.Phase['General']
    print(
        json.dumps({
            'cell': general['Cell'][1:7],
            'space_group': general['SGData']['SpGrp'],
            'atoms': [
                {'label': atom[0], 'species': atom[1], 'xyz': atom[3:6], 'uiso': atom[10]}
                for atom in reader.Phase['Atoms']
            ],
        })
    )


if __name__ == '__main__':
    main()
