# SPDX-License-Identifier: BSD-3-Clause
"""Make the same-name negative control for the Web App's 1.2 ZIP reopen.

Run lesson 1.2 through its Save As ZIP card in the browser, then pass the
resulting lbco_simulation.zip and a second directory to this script. In the
lesson's Open project ZIP chooser, select the second file first. The card
must remain blocked. Choose the original archive through the same chooser
and check that the card advances to the reopened pattern. Use the actual
file chooser on both attempts. Keep the two separate folders visible so the
record shows which identical basename was selected.
"""

import argparse
import re
import zipfile
from copy import copy
from pathlib import Path, PurePosixPath

CELL_LENGTH = re.compile(rb"(?m)^(_cell\.length_a[ \t]+)(-?\d+(?:\.\d+)?)([^\d.eE]|$)")


def change_cell_length(match: re.Match[bytes]) -> bytes:
    return match[1] + f"{float(match[2]) + 0.1:.6f}".encode() + match[3]


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("other_directory", type=Path)
    args = parser.parse_args()
    if args.archive.name != "lbco_simulation.zip":
        parser.error("use the lbco_simulation.zip saved by lesson 1.2")
    destination = args.other_directory / args.archive.name
    with zipfile.ZipFile(args.archive) as source:
        changes = {}
        count = 0
        for item in source.infolist():
            path = PurePosixPath(item.filename)
            if item.is_dir() or path.parent.name != "structures":
                continue
            altered, matches = CELL_LENGTH.subn(change_cell_length, source.read(item))
            count += matches
            if matches:
                changes[item.filename] = altered
        if count != 1:
            parser.error(
                "the saved archive must contain one LBCO structure with a cell length a"
            )
        destination.parent.mkdir(parents=True, exist_ok=True)
        with zipfile.ZipFile(
            destination, "x", compression=zipfile.ZIP_DEFLATED
        ) as other:
            for item in source.infolist():
                other.writestr(
                    copy(item), changes.get(item.filename, source.read(item))
                )
    print(destination.resolve())


if __name__ == "__main__":
    main()
