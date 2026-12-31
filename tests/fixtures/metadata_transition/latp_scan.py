"""Reconcile the archived LATP byte pins with the committed linked scan."""

import functools
import hashlib
import json
import subprocess
from pathlib import Path

from tools.testing.project_fixtures import fixed_source_path

CASE = Path('docs/user/cli/pd-xray-cwl_latp-bm01_scan')
EXPERIMENT = CASE / 'project/experiments/bm01.edi'
TEMPLATE = CASE / 'data/bm01.xye'
SCAN_DIR = Path('experiments/bm01_scan')
SCAN_FIELDS = (
    b'_data_source.collection_id pd-xray-cwl_latp-bm01_scan-scan-files\n'
    b'_data_source.digest 4d432bd065e2ce3bb3fff562137f341d5cdabd8a1d29976a44560d689413d648\n'
    b'_data_source.bytes 11312226\n_data_source.file_count 73\n'
)
RECEIPT = Path(__file__).with_suffix('.json')
REVISION = '175b52eceb16e9f147b787743ce66a72ec542a51'
ROOT = RECEIPT.resolve().parents[3]


def digest(data):
    return hashlib.sha256(data).hexdigest()


@functools.cache
def receipt():
    return json.loads(RECEIPT.read_text())


def measured_loop(observations):
    header = b'\nloop_\n_data.two_theta\n_data.id\n_data.intensity_meas\n_data.intensity_meas_su\n'
    rows = []
    for number, line in enumerate(observations.splitlines(), 1):
        angle, intensity, uncertainty = line.split()
        rows.append(b' '.join((angle, str(number).encode(), intensity, uncertainty)) + b'\n')
    return header + b''.join(rows)


def archived_loop():
    data = (ROOT / fixed_source_path(TEMPLATE)).read_bytes()
    assert digest(data) == receipt()['template_sha256'], (
        'The LATP template retains the entire committed observation receipt'
    )
    return measured_loop(data)


def require_link(data):
    assert data.count(SCAN_FIELDS) == 1 and not any(
        line.startswith(b'_data.') for line in data.splitlines()
    ), 'The LATP experiment stores the exact collection link and omits embedded observations'


def previous_bytes(name, data):
    if Path(name) != EXPERIMENT or digest(data) == receipt()['before_sha256']:
        return data
    return archived_experiment(data)


def archived_experiment(data):
    hashes = receipt()
    assert digest(data) == hashes['after_sha256'], (
        'The linked LATP source must match the complete committed experiment'
    )
    require_link(data)
    previous = data.replace(SCAN_FIELDS, b'', 1) + archived_loop()
    assert digest(previous) == hashes['before_sha256'], (
        'The LATP link must recover every independently archived experiment byte'
    )
    return previous


def saved_experiment(data):
    require_link(data)
    assert data.endswith(SCAN_FIELDS), 'The writer keeps the LATP link in the data-source category'
    return data.removesuffix(SCAN_FIELDS) + archived_loop()


def members():
    return sorted((ROOT / fixed_source_path(CASE) / 'scan').iterdir())


def generate():
    before, after, template = (
        subprocess.check_output(['git', 'show', f'{rev}:{path}'], cwd=ROOT)
        for rev, path in (
            (REVISION + '^', EXPERIMENT),
            (REVISION, EXPERIMENT),
            (REVISION, TEMPLATE),
        )
    )
    require_link(after)
    assert after.replace(SCAN_FIELDS, b'', 1) + measured_loop(template) == before, (
        'The committed LATP conversion changes only the observation loop and collection descriptor'
    )
    record = {
        'revision': REVISION,
        'before_sha256': digest(before),
        'after_sha256': digest(after),
        'template_sha256': digest(template),
    }
    RECEIPT.write_text(json.dumps(record, indent=2) + '\n')


if __name__ == '__main__':
    generate()
