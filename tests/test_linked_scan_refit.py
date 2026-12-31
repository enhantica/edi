# SPDX-License-Identifier: BSD-3-Clause
"""A linked scan fitted again in a new process reads the same files (ADR-0130).

The results rows name each point's file by its path, so the files a linked scan is read from keep
their path from one process to the next, and the second fit of a reopened project takes its
points from those rows instead of refusing them.
"""

import csv
import hashlib
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

LATP = Path(__file__).resolve().parents[1] / 'tests/fixtures/projects/pd-xray-cwl_latp-bm01_scan'
FILES = ('latp_311.dat', 'latp_312.dat')  # the template's file and one more


def link_two_files(folder: Path) -> Path:
    """The example's project linked to a collection entry of two of its scan files."""
    entry = 'latp-two-files'
    target = folder / 'collection' / 'data' / entry
    target.mkdir(parents=True)
    for name in FILES:
        shutil.copy(LATP / 'scan' / name, target / name)
    listed = [
        (name, hashlib.sha256((target / name).read_bytes()).hexdigest())
        for name in sorted(FILES, key=str.encode)
    ]
    files = [
        {
            'path': f'data/{entry}/{name}',
            'format': 'dat',
            'sha256': sha,
            'bytes': (target / name).stat().st_size,
        }
        for name, sha in listed
    ]
    document = {
        'schema': 'edi-data-index/1',
        'entries': [{'id': entry, 'kind': 'data', 'files': files}],
    }
    (folder / 'collection' / 'index.json').write_text(json.dumps(document), encoding='utf-8')
    digest = hashlib.sha256(''.join(f'{n}\t{s}\n' for n, s in listed).encode()).hexdigest()
    project = folder / 'project'
    shutil.copytree(LATP / 'project', project)
    experiment = project / 'experiments' / 'bm01.edi'
    values = {
        '_data_source.collection_id': entry,
        '_data_source.digest': digest,
        '_data_source.bytes': str(sum(file['bytes'] for file in files)),
        '_data_source.file_count': str(len(files)),
    }
    lines = []
    for line in experiment.read_text(encoding='utf-8').splitlines():
        tag = line.split(' ', 1)[0]
        lines.append(f'{tag} {values[tag]}' if tag in values else line)
    experiment.write_text('\n'.join(lines) + '\n', encoding='utf-8')
    return project


def fit(project: Path, env: dict[str, str]) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, '-m', 'edi', 'fit', str(project), '--verbosity', 'compact'],
        capture_output=True,
        text=True,
        check=False,
        timeout=600,
        env=env,
    )


def row_files(project: Path) -> list[str]:
    with (project / 'analysis' / 'results.csv').open(newline='', encoding='utf-8') as handle:
        return [row['file_path'] for row in csv.DictReader(handle)]


def test_a_linked_scan_fits_again_in_a_new_process(tmp_path):
    project = link_two_files(tmp_path)
    env = {
        **os.environ,
        'EDI_COLLECTION': str(tmp_path / 'collection'),
        'EDI_CACHE_DIR': str(tmp_path / 'cache'),
    }
    first = fit(project, env)
    assert first.returncode == 0, first.stdout[-1500:] + first.stderr[-1500:]
    files = row_files(project)
    assert sorted(Path(file).name for file in files) == sorted(FILES)

    second = fit(project, env)
    output = second.stdout + second.stderr
    assert 'refusing to resume' not in output, output[-1500:]
    assert second.returncode == 0, output[-1500:]
    assert row_files(project) == files
