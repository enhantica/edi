"""Authenticate committed solver retakes before checking the original annotation stage."""

import hashlib
import json
import subprocess
import zipfile
from pathlib import Path

from tests.fixtures.metadata_transition import microstructure_inputs, release_pin_bytes
from tests.fixtures.path_keys import repository_key
from tests.fixtures.stop_defaults import retention

HERE = Path(__file__).parent
ROOT = HERE.resolve().parents[2]
BEFORE = '42491216b12ea0d676a680e2606e513835c8f42d'
INTERMEDIATE = '9d4162bb35cc1f361daf5e1e2fc0860b0def62cd'
AFTER = 'b2c6d9b1547ed6506d2bc36cae5f9a43b748895a'
LAM7O3 = 'docs/user/cli/pd-xray-cwl_lam7o3-p021/expected.json'
LAM7O3_RETARGET = '2a9eb98170b6e2825bfe2b9b8e0f70cb3a83448d'


def previous_bytes(name, data):
    data = release_pin_bytes.before_joint_weight_normalization(name, data)
    name = repository_key(name)
    receipt = json.loads((HERE / 'joined-pin-sources.json').read_text())
    if name == LAM7O3:
        retake = receipt['lam7o3_combined_widths']
        if hashlib.sha256(data).hexdigest() == retake['after_sha256']:
            data = microstructure_inputs.restore(data, retake)
    data = retention.composed_bytes(name, release_pin_bytes.before_beer_retake(name, data))
    row = receipt['files'].get(name)
    if row is None:
        return data
    digest = hashlib.sha256(data).hexdigest()
    if digest == row['before_sha256']:
        return data
    assert digest in {row['after_sha256'], row.get('intermediate_sha256')}, (
        'Pin provenance requires every committed source byte across the solver retake'
    )
    with zipfile.ZipFile(HERE / 'joined-pin-sources.zip') as archive:
        before = archive.read(row['before_sha256'])
    assert hashlib.sha256(before).hexdigest() == row['before_sha256'], (
        'The original annotation witness keeps its complete committed byte identity'
    )
    return before


def lam7o3_combined_receipt():
    from tests.fixtures.example_catalogue.capture_retained_stops import (  # noqa: PLC0415
        require_pin_values_only,
    )
    from tests.fixtures.metadata_transition.schema_six_inputs import reverse_spans  # noqa: PLC0415

    lam_before = subprocess.check_output(
        ['git', 'show', LAM7O3_RETARGET + '^:' + LAM7O3], cwd=ROOT
    )
    lam_after = (ROOT / LAM7O3).read_bytes()
    old_pins, new_pins = json.loads(lam_before), json.loads(lam_after)
    assert new_pins['source'].pop('combined_widths')['kind'] == 'fit-rerun', (
        'The LaM7O3 width retake identifies its rerun as regression provenance'
    )
    require_pin_values_only(old_pins, new_pins)
    return reverse_spans(lam_before, lam_after)


def generate():
    from tests.fixtures.metadata_transition import pin_sources  # noqa: PLC0415

    def git(*args):
        return subprocess.check_output(['git', *args], cwd=ROOT)

    revision = git('rev-parse', AFTER).decode().strip()
    rows, payloads = {}, {}
    sources = {
        name: {'after_sha256': row['after_sha256']}
        for name, row in release_pin_bytes.rows().items()
    }
    sources.update(pin_sources.rows())
    for name, source in sources.items():
        before, after = (git('show', ref + ':' + name) for ref in (BEFORE, revision))
        assert hashlib.sha256(before).hexdigest() == source['after_sha256'], (
            'Every joined retake starts at the original exact annotation witness'
        )
        if before == after:
            continue
        intermediate = git('show', INTERMEDIATE + ':' + name)
        old, new = json.loads(before), json.loads(after)
        assert release_pin_bytes.references(old) == release_pin_bytes.references(
            json.loads(intermediate)
        ), 'Every retained intermediate stage keeps the same physical references and bounds'
        if 'metadata' in source:
            assert old['source']['pins'] == new['source']['pins'] == source['metadata'], (
                'A retake cannot rewrite the original pin-document attribution'
            )
        assert release_pin_bytes.references(old) == release_pin_bytes.references(new), (
            'Solver retakes cannot rebase independent physical references or their bounds'
        )
        old_hash, new_hash = (hashlib.sha256(raw).hexdigest() for raw in (before, after))
        rows[name] = {'before_sha256': old_hash, 'after_sha256': new_hash}
        if intermediate not in {after, before}:
            rows[name]['intermediate_sha256'] = hashlib.sha256(intermediate).hexdigest()
        payloads[old_hash] = before
    with zipfile.ZipFile(HERE / 'joined-pin-sources.zip', 'w', zipfile.ZIP_DEFLATED) as archive:
        for digest, raw in sorted(payloads.items()):
            info = zipfile.ZipInfo(digest, (2026, 11, 15, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            archive.writestr(info, raw)
    (HERE / 'joined-pin-sources.json').write_text(
        json.dumps(
            {
                'claim': 'Committed source-stage receipt only; no numerical fit or recapture',
                'before_revision': BEFORE,
                'intermediate_revision': INTERMEDIATE,
                'after_revision': revision,
                'lam7o3_combined_widths': lam7o3_combined_receipt(),
                'files': rows,
            },
            indent=2,
        )
        + '\n'
    )


if __name__ == '__main__':
    generate()
