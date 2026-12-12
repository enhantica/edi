"""Writes the small PANalytical, Rigaku and STOE files of folder/ for the native folder-rule gate.

Run from the repository root: python -m tests.fixtures.lab_measured.generate
"""

from pathlib import Path

from tests.fixtures.lab_measured.files import ras, rasx, stoe_raw, xrdml

FOLDER = Path(__file__).resolve().parent / 'folder'
ROWS = [(20.0, 400), (20.02, 361), (20.04, 324)]
FILES = {
    'pattern.xrdml': xrdml([{'scans': [{'start': 10.0, 'end': 10.5, 'values': [100, 81, 64]}]}]),
    'pattern.ras': ras([{'rows': ROWS}]),
    'pattern.rasx': rasx([{'rows': ROWS}]),
    'stoe.raw': stoe_raw(10.0, 0.25, [(i % 20 + 1) ** 2 for i in range(128)]),
    'stoe-future.raw': stoe_raw(10.0, 0.25, [1] * 128, magic=b'RAW_1.07Powdat'),
}


def main():
    FOLDER.mkdir(exist_ok=True)
    for name, contents in FILES.items():
        (FOLDER / name).write_bytes(contents)


if __name__ == '__main__':
    main()
