"""Preserve the complete source documents across the linked Crysta CLI retake."""

import hashlib
import json
from functools import cache
from pathlib import Path

from tests.fixtures.metadata_transition.microstructure_inputs import restore
from tests.fixtures.path_keys import repository_key


@cache
def receipt():
    return json.loads(Path(__file__).with_suffix('.json').read_text(encoding='utf-8'))


def previous_bytes(name, data):
    row = receipt()['files'].get(repository_key(name))
    if row is not None and hashlib.sha256(data).hexdigest() == row['after_sha256']:
        return restore(data, row)
    return data


def documents_renewal(name, previous, current):
    row = receipt()['files'].get(repository_key(name))
    return (
        row is not None
        and bool(receipt()['reason'].strip())
        and hashlib.sha256(previous).hexdigest() == row['before_sha256']
        and hashlib.sha256(current).hexdigest() == row['after_sha256']
    )
