"""Reconstruct the archived source only from a complete, committed migration pair."""

import functools
import hashlib
import json
from pathlib import Path

from tests.fixtures.path_keys import repository_key

HERE = Path(__file__).parent


@functools.cache
def rows():
    return json.loads((HERE / 'microstructure-inputs.json').read_text())['files']


def restore(data, row):
    digest = hashlib.sha256(data).hexdigest()
    if digest == row['before_sha256']:
        return data
    assert digest == row['after_sha256'], (
        'The migrated example must match its entire committed replacement source'
    )
    lines = data.decode().splitlines(keepends=True)
    for start, end, removed in reversed(row['spans']):
        lines[start:end] = [removed]
    restored = ''.join(lines).encode()
    assert hashlib.sha256(restored).hexdigest() == row['before_sha256'], (
        'The declared migration recovers every byte of the archived example'
    )
    return restored


def previous_bytes(name, data):
    row = rows().get(repository_key(name))
    return restore(data, row) if row is not None else data


@functools.cache
def by_content():
    return {row['after_sha256']: row for row in rows().values()}


def previous_content(data):
    row = by_content().get(hashlib.sha256(data).hexdigest())
    return restore(data, row) if row is not None else data
