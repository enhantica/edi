# SPDX-License-Identifier: BSD-3-Clause
"""Copy test inputs and expected records from a Git revision."""

import argparse
import hashlib
import io
import json
import subprocess
import tarfile
from pathlib import Path

import yaml

ROOT = Path(__file__).resolve().parents[3]
DESTINATION = Path(__file__).parent
CLI = Path('docs/user/cli')


def payload_paths(revision: str, cases: set[str]) -> list[str]:
    tracked = subprocess.check_output(
        ['git', 'ls-tree', '-r', '--name-only', revision, '--', str(CLI)], cwd=ROOT, text=True
    ).splitlines()
    payloads = {'project', 'project.h5', 'expected.json', 'data', 'scan'}
    return sorted({
        str(CLI.joinpath(*parts[:2]))
        for path in tracked
        if (parts := Path(path).relative_to(CLI).parts)[0] in cases
        and len(parts) > 1
        and parts[1] in payloads
    })


def freeze(revision: str) -> None:
    revision = subprocess.check_output(
        ['git', 'rev-parse', '--verify', f'{revision}^{{commit}}'], cwd=ROOT, text=True
    ).strip()
    registry = subprocess.check_output(['git', 'show', f'{revision}:{CLI}/projects.yml'], cwd=ROOT)
    rows = yaml.safe_load(registry)['projects']
    cases = {row['id'] for row in rows}
    metadata = subprocess.check_output(
        ['git', 'show', f'{revision}:app/examples/metadata.json'], cwd=ROOT
    )
    cases.update(json.loads(metadata)['examples'])
    archive = subprocess.check_output(
        ['git', 'archive', revision, '--', *payload_paths(revision, cases)], cwd=ROOT
    )
    projects = {}
    with tarfile.open(fileobj=io.BytesIO(archive)) as files:
        for member in files:
            if not member.isfile():
                continue
            relative = Path(member.name).relative_to(CLI)
            case, *parts = relative.parts
            name = Path(*parts).as_posix()
            target = DESTINATION / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            data = files.extractfile(member).read()
            target.write_bytes(data)
            entry = projects.setdefault(case, {'directory': case, 'sha256': {}})
            entry['sha256'][name] = hashlib.sha256(data).hexdigest()
    manifest = {
        'source': revision,
        'projects': projects,
        'cli': [
            {key: row[key] for key in ('id', 'executing', 'offline', 'user-facing') if key in row}
            for row in rows
        ],
    }
    (DESTINATION / 'manifest.json').write_text(
        json.dumps(manifest, indent=2, sort_keys=True) + '\n', encoding='utf-8'
    )


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('revision')
    freeze(parser.parse_args().revision)
