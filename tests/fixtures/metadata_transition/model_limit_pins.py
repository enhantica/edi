"""Give back the pins from before a fit went on to a limit of the model, for older records."""

import functools
import hashlib
import json
import subprocess
from pathlib import Path

from tests.fixtures.metadata_transition.microstructure_inputs import restore

RECEIPT = Path(__file__).with_suffix('.json')
ROOT = Path(__file__).resolve().parents[3]
FORMER_DESCENT = 'fast-descent-and-ladder'


@functools.cache
def rows():
    return json.loads(RECEIPT.read_text(encoding='utf-8'))


@functools.cache
def linked_cli_retakes():
    receipt = json.loads(RECEIPT.with_name('linked-cli-retakes.json').read_text(encoding='utf-8'))
    assert receipt['source_commit'] == 'c03a00d27f2e3708a8ed95f65bf47b8f29b4633e', (
        'The retained reference must name the reviewed source commit'
    )
    return receipt['files']


def before_linked_cli_retake(name, data):
    """The reviewed retake authorizes an exact document, including all its bounds."""
    row = linked_cli_retakes().get(name)
    if row is not None and hashlib.sha256(data).hexdigest() == row['after_sha256']:
        return restore(data, row)
    return data


def previous_bytes(name, data):
    """The exact earlier bytes of a renewed pin file, or the same bytes for any other."""
    data = before_linked_cli_retake(name, data)
    row = rows().get(name)
    if row is None or hashlib.sha256(data).hexdigest() != row['after_sha256']:
        return data
    return restore(data, row)


def generate(names, base='HEAD'):
    """Record the pin files `names` against `base`: only pinned values and the reason differ."""
    from tests.fixtures.example_catalogue.capture_retained_stops import (  # noqa: PLC0415
        require_pin_values_only,
    )
    from tests.fixtures.metadata_transition.schema_six_inputs import reverse_spans  # noqa: PLC0415

    files = json.loads(RECEIPT.read_text(encoding='utf-8')) if RECEIPT.exists() else {}
    for name in names:
        before = subprocess.check_output(['git', 'show', f'{base}:{name}'], cwd=ROOT)
        after = (ROOT / name).read_bytes()
        earlier, current = json.loads(before), json.loads(after)
        renamed = FORMER_DESCENT in earlier.get('variants', {})
        if renamed:
            earlier['variants']['combined'] = earlier['variants'].pop(FORMER_DESCENT)
        reason = current['source'].pop('model_limits', None) or current['source'].pop(
            'renewed_start', {}
        )
        assert reason.get('kind') == 'fit-rerun' or (renamed and earlier == current), (
            'A renewed pin must say why it was fitted again'
        )
        require_pin_values_only(earlier, current)
        files[name] = reverse_spans(before, after)
    RECEIPT.write_text(json.dumps(files, indent=2, sort_keys=True) + '\n', encoding='utf-8')
