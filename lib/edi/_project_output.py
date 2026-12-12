# SPDX-License-Identifier: BSD-3-Clause
"""Project output (edi ADR-0039, ADR-0137): every file edi's Python writes into a project folder.

Every write goes through the engine's one in-place writer (crysta's project write set, edi
ADR-0137): the files of one command are replaced together or not at all, one writer at a time,
through a run folder private to that writer, and a link on the way to a file is replaced by a
folder of the project's own, as the native writers do.
"""

from __future__ import annotations

import os
from pathlib import Path

from edi import _edi


def write_project_files(
    root: Path,
    files: list,
    newline: str | None = None,
    based_on: list | None = None,
    rebase=None,
    check=None,
) -> None:
    """Replace every (path, text) of ``files``, inside the project folder ``root``, or none.

    ``based_on``, when given, holds the text each new text was made from: a file that no longer
    holds it refuses the set, so one command's results never land on another's file, unless
    ``rebase(index, text it holds now)`` makes the same new text from it.
    ``check()``, when given, runs under the project's lock before anything moves and raises to
    refuse the set.
    ``newline=''`` keeps the text's own line ends; ``None`` writes the platform's, as a text file.
    """
    if not files:
        return  # nothing to write takes no lock and touches no folder
    keep = newline is not None and not newline  # '' keeps the text's own line ends
    if not keep and os.linesep != '\n':
        files = [(path, text.replace('\n', os.linesep)) for path, text in files]
    _edi._replace_project_files(
        str(Path(root).absolute()),
        [(str(Path(path).absolute()), text) for path, text in files],
        list(based_on or []),
        rebase,
        check,
    )


def write_project_file(root: Path, path: Path, text: str, newline: str | None = None) -> None:
    """Replace ``path``, inside the project folder ``root``, with ``text`` whole."""
    write_project_files(root, [(path, text)], newline)
