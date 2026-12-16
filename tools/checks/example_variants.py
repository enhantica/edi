# SPDX-License-Identifier: BSD-3-Clause
"""Refuse examples that share their measured data without saying so (edi ADR-0048).

An example fitting another one's data another way is a variant: its registry row names the other
in ``variant-of`` and what differs in ``variant``. ``case_records.py`` runs this check, so
``example_catalogue.py`` does too.
"""

from __future__ import annotations

import hashlib
import json
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'dev'))
from example_metadata import example_rows, experiment_blocks, scalars

REGISTRY = Path('docs/user/cli/projects.yml')
CLI_DIR = Path('docs/user/cli')
# What a measured pattern or reflection list is: where each point lies and what was counted there.
DATA_COLUMNS = {
    '_data.two_theta',
    '_data.time_of_flight',
    '_data.intensity_meas',
    '_refln.index_h',
    '_refln.index_k',
    '_refln.index_l',
    '_refln.intensity_meas',
}
# What identifies a linked data file (ADR-0130), the first one given.
DATA_LINKS = tuple(f'_data_source.{key}' for key in ('digest', 'url', 'collection_id', 'path'))


def measured_patterns(text: str) -> list[str]:
    """A digest of each measured pattern or reflection list in an experiment's text.

    The positions and the intensities count, as numbers; calculated columns and uncertainties do
    not, so a saved fit of the same data has the same digest.
    """
    found = []
    for block in re.split(r'^loop_[ \t]*$', text, flags=re.MULTILINE)[1:]:
        names: list[str] = []
        rows: list[list[str]] = []
        for line in block.strip().splitlines():
            if line.startswith('_') and not rows:
                names.append(line.strip())
            elif line.strip() and not line.startswith(('_', 'data_', '#')):
                rows.append(line.split())
            else:
                break
        columns = [index for index, name in enumerate(names) if name in DATA_COLUMNS]
        if rows and any(names[index].endswith('.intensity_meas') for index in columns):
            values = [[float(row[index].split('(')[0]) for index in columns] for row in rows]
            found.append(hashlib.sha256(json.dumps(values).encode()).hexdigest())
    return found


def measured_data(project: Path) -> tuple[str, ...]:
    """What identifies the measured data a project fits; empty for a calculation without data.

    A pattern kept in the project counts by its values, a linked one by its digest or address. A
    sequential fit's data are its whole series, never the one pattern its template holds.
    """
    found: set[str] = set()
    for path in sorted((project / 'experiments').glob('*.edi')):
        for _, text in experiment_blocks(path):
            patterns = measured_patterns(text)
            source = scalars(path, text)
            linked = [source[key] for key in DATA_LINKS if source.get(key)][:1]
            found.update(patterns or linked)
    if found and scalars(project / 'analysis/analysis.edi').get('_fitting_mode.type') == (
        'sequential'
    ):
        found.add('sequential')
    return tuple(sorted(found))


def problems(root: Path) -> list[str]:
    """Every listed example that shares its data with another without saying so (ADR-0048).

    The same data are the same sample on the same instrument, so the data alone decide.
    """
    found = []
    rows = example_rows(root)
    data = {row['id']: measured_data(root / CLI_DIR / row['id'] / 'project') for row in rows}
    parents = {row['id']: row['variant-of'] for row in rows if 'variant-of' in row}
    order = list(data)
    for variant, parent in parents.items():
        if parent not in data:
            found.append(f'{variant}: is a variant of {parent}, which is not a listed example')
        elif parent in parents:
            found.append(f'{variant}: is a variant of {parent}, itself a variant')
        elif order.index(variant) < order.index(parent):
            found.append(f'{variant}: is listed before {parent}, its declared example')
        elif data[variant] != data[parent]:
            found.append(f'{variant}: does not hold the data of {parent}, its declared example')
    page = root / CLI_DIR / 'index.md'
    entries_shown = page.read_text(encoding='utf-8').splitlines() if page.is_file() else []
    found.extend(
        f'{variant}: {CLI_DIR}/index.md does not show it in the entry of {parent}'
        for variant, parent in parents.items()
        if not any(
            f']({parent}/index.md)' in line and f'`{variant}`' in line for line in entries_shown
        )
    )
    first: dict[tuple[str, ...], str] = {}
    for example, held in data.items():
        if not held:
            continue
        other = first.setdefault(held, example)
        if parents.get(example, example) != parents.get(other, other):
            found.append(
                f'{example}: has the sample, instrument and data of {other}; declare it with '
                f'variant-of in {REGISTRY}'
            )
    return found
