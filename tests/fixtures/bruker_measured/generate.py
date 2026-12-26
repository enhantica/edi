"""Writes the small Bruker files of folder/ that the native folder-rule gate reads.

Run from the repository root: python -m tests.fixtures.bruker_measured.generate
"""

from pathlib import Path

from tests.fixtures.bruker_measured.files import brml, raw_v3, raw_v4

FOLDER = Path(__file__).resolve().parent / 'folder'
FILES = {
    'bruker-v3.raw': raw_v3([{'start': 20.125, 'step': 0.0625, 'counts': [400, 361, 324]}]),
    'bruker-v4.raw': raw_v4([{'start': 5.0, 'step': 0.03125, 'counts': [256, 289, 324]}]),
    'pattern.BRML': brml([{'two_theta': [40.0, 40.5, 41.25], 'values': [81, 64, 49]}]),
    'other-vendor.raw': b'RAW_1.06Powder\x00\x00' + bytes(range(256)) * 4,
    'binary.raw': bytes(range(256)) * 8,
}


def main():
    FOLDER.mkdir(exist_ok=True)
    for name, contents in FILES.items():
        (FOLDER / name).write_bytes(contents)


if __name__ == '__main__':
    main()
