"""Give back the comment lines the examples held until December 2026, for older byte records."""

import functools
import hashlib
import json
from pathlib import Path


@functools.cache
def rows():
    return json.loads(Path(__file__).with_suffix('.json').read_text(encoding='utf-8'))


def previous_content(data):
    """The exact earlier bytes of an example file, or the same bytes for any other."""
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
