"""Compare historical oracles through exact, archived metadata migrations."""

import functools
import hashlib
import io
import json
import re
import zipfile
from pathlib import Path

from tests.fixtures import wish_banks
from tests.fixtures.c06_t8 import seed_updates
from tests.fixtures.metadata_transition import (
    d20_background,
    microstructure_inputs,
    pin_sources,
    release_pin_bytes,
    retired_source_fields,
    schema_six_inputs,
    shared_taurine,
    task_inputs,
)
from tests.fixtures.path_keys import repository_key
from tests.fixtures.stop_defaults import example_inputs
from tests.fixtures.table_display import source_uncertainties
from tests.fixtures.table_display.source_uncertainties import previous_bytes as uncertainties

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).parent


@functools.cache
def historical_source_rows():
    return json.loads((HERE / 'sources.json').read_text())['files']


@functools.cache
def historical_source_archive():
    # Index the immutable fixture once without retaining a filesystem handle.
    return zipfile.ZipFile(io.BytesIO((HERE / 'sources.zip').read_bytes()))


@functools.cache
def example_descriptions():
    rows = json.loads((HERE / 'example-descriptions.json').read_text())
    return {row['after']: row for row in rows.values()}


def previous_example_description(data):
    """Recover the exact prior project bytes for the historical source checks."""
    row = example_descriptions().get(hashlib.sha256(data).hexdigest())
    if row is None:
        return data
    description = row['description'].encode()
    prior, count = re.subn(
        rb'(?m)^(_metadata\.description[ \t]+")[^"\r\n]*(")$',
        lambda match: match[1] + description + match[2],
        data,
    )
    assert count == 1 and hashlib.sha256(prior).hexdigest() == row['before'], (
        'Only the example description may differ from the prior project'
    )
    return prior


def previous_bytes(name, data):
    data = previous_example_description(data)
    data = schema_six_inputs.previous_profile_bytes(name, data)
    data = d20_background.previous_bytes(name, data)
    data = shared_taurine.previous_bytes(name, data)
    data = uncertainties(repository_key(name), data)
    data = example_inputs.composed_bytes(name, data)
    data = seed_updates.previous_bytes(name, data)
    data = pin_sources.previous_bytes(name, data)
    data = release_pin_bytes.previous_bytes(name, data)
    data = retired_source_fields.previous_bytes(name, data)
    data = task_inputs.previous_bytes(name, data)
    row = historical_source_rows().get(repository_key(name))
    if row is None:
        return data
    if hashlib.sha256(data).hexdigest() == row['before_sha256']:
        return data
    assert hashlib.sha256(data).hexdigest() == row['after_sha256'], (
        'A live descriptive input must match its entire independently archived source, '
        'including every scientific byte'
    )
    before = historical_source_archive().read(row['before_sha256'])
    assert hashlib.sha256(before).hexdigest() == row['before_sha256'], (
        'Historical source comparisons retain their independently committed complete input'
    )
    return before


_LATP = Path('docs/user/cli/pd-xray-cwl_latp-bm01_scan')


def latp_embedded_source(path, linked):
    descriptor = (
        b'_data_source.collection_id pd-xray-cwl_latp-bm01_scan-scan-files\n'
        b'_data_source.digest 4d432bd065e2ce3bb3fff562137f341d5cdabd8a1d29976a44560d689413d648\n'
        b'_data_source.bytes 11312226\n_data_source.file_count 73\n'
    )
    assert linked.count(descriptor) == 1 and b'_data.intensity_meas' not in linked, (
        'The LATP project links its exact scan without embedding measurements'
    )
    header = b'\nloop_\n_data.two_theta\n_data.id\n_data.intensity_meas\n_data.intensity_meas_su\n'
    observations = (path / 'data/bm01.xye').read_bytes().splitlines()
    rows = []
    for number, line in enumerate(observations, 1):
        angle, intensity, uncertainty = line.split()
        rows.append(b' '.join((angle, str(number).encode(), intensity, uncertainty)) + b'\n')
    return linked.replace(descriptor, b'', 1) + header + b''.join(rows)


def read_previous(path, *, root=ROOT):
    data = wish_banks.read_source(path, root=root)
    if not path.is_relative_to(root):
        return data
    relative = path.relative_to(root)
    if relative == _LATP / 'project/experiments/bm01.edi':
        data = latp_embedded_source(root / _LATP, data)
    return previous_bytes(relative.as_posix(), data)


@functools.cache
def archived_content_pairs():
    """Exact input identities also apply when the runner stages a private source copy."""
    return {row['after_sha256']: row['before_sha256'] for row in historical_source_rows().values()}


def previous_content(data):
    data = previous_example_description(data)
    data = schema_six_inputs.previous_content(data)
    data = microstructure_inputs.previous_content(data)
    data = d20_background.previous_content(data)
    data = source_uncertainties.previous_content(data)
    data = example_inputs.previous_content(data)
    data = task_inputs.previous_content(seed_updates.previous_content(data))
    before_hash = archived_content_pairs().get(hashlib.sha256(data).hexdigest())
    if before_hash is None:
        return data
    before = historical_source_archive().read(before_hash)
    assert hashlib.sha256(before).hexdigest() == before_hash, (
        'A staged input adaptation retains the complete archived pre-migration bytes'
    )
    return before
