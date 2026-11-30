#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Every parameter a structure or an experiment lists knows its row.

``Structure::parameters()`` and ``ExperimentBase::parameters()`` in ``core/include/edi/model.hpp``
list the parameters a fit, a save and Python's ``parameters`` and ``free_parameters`` walk.
``detail::point_parameters`` links each of them to its category's row, which is how a parameter
finds its project: without the link, fixing a shared parameter taken from ``free_parameters``
fixed that copy alone and the group stayed free. This check refuses a category the parameter
walk reads that ``point_parameters`` does not point.

Run: ``python tools/checks/parameter_links.py`` (in ``pixi run lint``). Exit 0 when clean, 1 with
one line per problem.
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path


def body(source: str, head: str) -> str:
    """The braced body of the function whose definition starts with ``head``."""
    start = source.find(head)
    if start < 0:
        raise ValueError(f'no definition starting {head!r}')
    i = source.index('{', start)
    depth = 0
    for j in range(i, len(source)):
        if source[j] == '{':
            depth += 1
        elif source[j] == '}':
            depth -= 1
            if depth == 0:
                return source[i + 1 : j]
    raise ValueError(f'unbalanced body after {head!r}')


def walked(text: str, owner: str = '') -> set[str]:
    """The members a body reads.

    They are ``member.parameters()``, ``point_parameters(owner.member)`` and range-for loops
    over ``owner.member``.
    """
    prefix = re.escape(owner + '.') if owner else ''
    members = set(re.findall(r'(?<![\w>.])' + prefix + r'(\w+)\.parameters\(\)', text))
    members |= set(re.findall(r'point_parameters\(' + prefix + r'(\w+)\)', text))
    members |= set(re.findall(r':\s*' + prefix + r'(\w+)\)', text))
    return members


def problems(root: Path) -> list[str]:
    source = (root / 'core/include/edi/model.hpp').read_text(encoding='utf-8')
    out = []
    for cls, var in (('Structure', 'structure'), ('ExperimentBase', 'experiment')):
        listed = walked(body(source, f'inline std::vector<Parameter*> {cls}::parameters()'))
        pointed = walked(body(source, f'inline void point_parameters({cls}& {var})'), var)
        if not listed:
            out.append(f'{cls}::parameters(): no category found; the check no longer reads it')
        out.extend(
            f'{cls}::parameters() lists {member}, not pointed by point_parameters({cls}&)'
            for member in sorted(listed - pointed)
        )
    return out


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--root', type=Path, default=Path(__file__).resolve().parents[2])
    found = problems(parser.parse_args().root)
    for problem in found:
        print(f'parameter links: {problem}')
    return 1 if found else 0


if __name__ == '__main__':
    sys.exit(main())
