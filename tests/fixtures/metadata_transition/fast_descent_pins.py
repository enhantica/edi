"""Recover the earlier receipt bytes for historical source comparisons."""

import functools
import hashlib
import json
from pathlib import Path

from tests.fixtures.metadata_transition.microstructure_inputs import restore
from tests.fixtures.path_keys import repository_key

RECEIPT = Path(__file__).with_suffix('.json')
BASE = '9c405aa0c7c3161731ecd774845d5e04d685c6fd'
LAB6_PIN = 'docs/user/cli/pd-neut-cwl_lab6-11b-echidna_tch-fcj/expected.json'
LAB6_COMBINED = 'e63f02ec7bed3620361a50f3790166f4f4eb63f6'


@functools.cache
def rows():
    return json.loads(RECEIPT.read_text(encoding='utf-8'))['files']


def previous_bytes(name, data):
    row = rows().get(repository_key(name))
    if row is not None:
        combined = row.get('combined_width')
        if combined is not None and hashlib.sha256(data).hexdigest() == combined['after_sha256']:
            data = restore(data, combined)
        if hashlib.sha256(data).hexdigest() == row['after_sha256']:
            return restore(data, row)
    return data


def generate():
    from tests.fixtures.example_catalogue.capture_retained_stops import (  # noqa: PLC0415
        require_pin_values_only,
    )
    from tests.fixtures.metadata_transition.schema_six_inputs import (  # noqa: PLC0415
        ROOT,
        git,
        reverse_spans,
    )

    files = {}
    paths = git('diff', '--name-only', BASE, '--', 'docs/user/cli/**/expected.json')
    for name in paths.decode().splitlines():
        before = git('show', f'{BASE}:{name}')
        after = (ROOT / name).read_bytes()
        combined = None
        if name == LAB6_PIN:
            separate, combined = (
                git('show', f'{rev}:{name}') for rev in (LAB6_COMBINED + '^', LAB6_COMBINED)
            )
            previous_key = b'"param.microstructure.size_lorentz.value"'
            current_key = b'"param.broad_lorentz_y.value"'
            assert separate.count(previous_key) == 1 and combined == separate.replace(
                previous_key, current_key
            ), 'The LaB6 width change retains every FullProf value, tolerance and other byte'
            assert after == combined, 'The LaB6 receipt binds the entire Combined-width pin'
            after = separate
        new = json.loads(after)
        provenance = new['source'].pop('fast_descent')
        assert provenance['engine'] == 'edi (fast descent regression pins)', (
            'Only the declared fast descent rerun may replace a receipt'
        )
        require_pin_values_only(json.loads(before), new)
        files[name] = reverse_spans(before, after)
        if combined is not None:
            files[name]['combined_width'] = reverse_spans(after, combined)
    RECEIPT.write_text(json.dumps({'base': BASE, 'files': files}, indent=2) + '\n')


if __name__ == '__main__':
    generate()
