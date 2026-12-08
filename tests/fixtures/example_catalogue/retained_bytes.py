"""Reverse only whole, committed adaptations before checking the older byte witness."""

import hashlib
import json
from pathlib import Path

from tests.fixtures.metadata_transition import schema_six_inputs
from tests.fixtures.metadata_transition.source_bytes import previous_bytes
from tests.fixtures.path_keys import repository_key

HERE = Path(__file__).parent


def retained_bytes(relative, data):
    try:
        data = schema_six_inputs.previous_bytes(relative, data, require_current=True)
        data = previous_bytes(relative, data)
    except ValueError as error:
        raise AssertionError(
            'Retained inputs require every complete committed source byte'
        ) from error
    entries = json.loads((HERE / 'retention-adaptations.json').read_text())['files']
    row = entries.get(repository_key(relative))
    if row is None:
        return data
    before, after = row['before'].encode(), row['after'].encode()
    assert hashlib.sha256(before).hexdigest() == row['before_sha256'], (
        'A retained adaptation must bind its complete original committed input'
    )
    assert hashlib.sha256(after).hexdigest() == row['after_sha256'], (
        'A retained adaptation must bind its complete decided committed replacement'
    )
    assert data == after, (
        'Only the exact committed pin or descriptive adaptation may replace retained bytes'
    )
    return before
