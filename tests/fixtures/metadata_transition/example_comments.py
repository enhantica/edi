"""Give back the comment lines the examples held until December 2026, for older byte records."""

import functools
import hashlib
import json
from pathlib import Path

from tests.fixtures.metadata_transition import example_constraints


@functools.cache
def rows():
    return json.loads(Path(__file__).with_suffix('.json').read_text(encoding='utf-8'))


def previous_content(data):
    """The exact earlier bytes of an example file, or the same bytes for any other."""
    data = example_constraints.previous_content(data)
    row = rows().get(hashlib.sha256(data).hexdigest())
    if row is None:
        return data
    lines = data.split(b'\n')
    lines[row['line'] : row['line']] = [line.encode() for line in row['removed']]
    prior = b'\n'.join(lines)
    assert hashlib.sha256(prior).hexdigest() == row['before'], (
        'Only the comment lines may differ from the earlier example'
    )
    return prior


def saved_content(data, source):
    """Put the comment lines a project file held back where a save of that file wrote them.

    A save keeps the comments of project.edi and writes them after the item that came before them.
    """
    row = rows().get(hashlib.sha256(source).hexdigest())
    if row is None:
        return data
    removed = [line.encode() for line in row['removed']]
    lines = data.split(b'\n')
    assert not set(removed) & set(lines), 'A save must not write a comment the file does not hold'
    item = next(line for line in reversed(source.split(b'\n')[: row['line']]) if line.strip())
    places = [index for index, line in enumerate(lines) if line.split() == item.split()]
    assert len(places) == 1, 'The item before the comment lines is saved once, with its value'
    lines[places[0] + 1 : places[0] + 1] = removed
    return b'\n'.join(lines)
