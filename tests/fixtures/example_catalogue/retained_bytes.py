"""Reverse only whole, committed adaptations before checking the older byte witness."""

import hashlib
import json
from pathlib import Path

from tests.fixtures import experiment_blocks
from tests.fixtures.c06_t8.seed_updates import seed_update_rows
from tests.fixtures.metadata_transition import fast_descent_pins, schema_six_inputs
from tests.fixtures.metadata_transition.source_bytes import previous_bytes
from tests.fixtures.path_keys import repository_key
from tests.fixtures.unmeasured_powder import retained_yap_experiment

HERE = Path(__file__).parent
# The title named the compound CeCoAl3 until its formula was corrected; nothing else changed.
RENAMED = {
    'docs/user/cli/pd-neut-tof_cecoal-polaris_chebyshev/project/project.edi': (
        '"CeCoAl₃ [Pmma] · POLARIS @ ISIS"'.encode(),
        '"CeCoAl₄ [Pmma] · POLARIS @ ISIS"'.encode(),
    )
}


def retained_bytes(relative, data):
    name = repository_key(relative)
    data = retained_yap_experiment(name, data)
    if name in RENAMED:
        before, after = RENAMED[name]
        assert data.count(after) == 1, 'The corrected title occurs once in the retained project'
        data = data.replace(after, before)
    data = fast_descent_pins.previous_bytes(name, data)
    # The grouped seed stage authenticates the live bytes before reversing the declaration.
    if 'grouped' not in seed_update_rows().get(name, {}):
        data = experiment_blocks.historical_pin_bytes(name, data)
    try:
        data = schema_six_inputs.previous_bytes(name, data, require_current=True)
        data = previous_bytes(name, data)
    except ValueError as error:
        raise AssertionError(
            'Retained inputs require every complete committed source byte'
        ) from error
    entries = json.loads((HERE / 'retention-adaptations.json').read_text())['files']
    row = entries.get(name)
    if row is None:
        return data
    before, after = row['before'].encode(), row['after'].encode()
    assert hashlib.sha256(before).hexdigest() == row['before_sha256'], (
        'A retained adaptation must bind its complete original committed input'
    )
    assert hashlib.sha256(after).hexdigest() == row['after_sha256'], (
        'A retained adaptation must bind its complete decided committed replacement'
    )
    if retake := row.get('later_retake'):
        assert retake['before_sha256'] == row['after_sha256'], (
            'A later retake must start at the complete committed replacement it extends'
        )
        after = retake['after'].encode()
        assert hashlib.sha256(after).hexdigest() == retake['after_sha256'], (
            'A later retake must bind all bytes of its committed replacement'
        )
    assert data == after, (
        'Only the exact committed pin or descriptive adaptation may replace retained bytes'
    )
    return before
