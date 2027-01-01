"""Recover the released pin documents of two fixed copies that were changed on purpose.

The layered LaMnO3 copy gives FullProf's strain value in the unit the program has now. The LaTP
copy holds the pins of its template without asymmetry as the released program reports them.
"""

import hashlib
import json
from functools import cache
from pathlib import Path

from tests.fixtures.metadata_transition.microstructure_inputs import restore
from tests.fixtures.path_keys import repository_key


@cache
def rows():
    return json.loads(Path(__file__).with_suffix('.json').read_text(encoding='utf-8'))['files']


def previous_bytes(name, data):
    row = rows().get(repository_key(name))
    if row is not None and hashlib.sha256(data).hexdigest() == row['after_sha256']:
        return restore(data, row)
    return data
