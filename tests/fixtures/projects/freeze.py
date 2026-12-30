# SPDX-License-Identifier: BSD-3-Clause
"""Copy the app projects and historical output records from a Git revision."""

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


def freeze(revision: str) -> None:
    revision = subprocess.check_output(
        ['git', 'rev-parse', '--verify', f'{revision}^{{commit}}'], cwd=ROOT, text=True
    ).strip()
    metadata = subprocess.check_output(
        ['git', 'show', f'{revision}:app/examples/metadata.json'], cwd=ROOT
    )
    paths = [
        str(CLI / case / entry)
        for case in sorted(json.loads(metadata)['examples'])
        for entry in ('project', 'expected.json')
    ]
    archive = subprocess.check_output(['git', 'archive', revision, '--', *paths], cwd=ROOT)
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
    registry = subprocess.check_output(['git', 'show', f'{revision}:{CLI}/projects.yml'], cwd=ROOT)
    cli_only = sorted(
        row['id'] for row in yaml.safe_load(registry)['projects'] if row['id'] not in projects
    )
    manifest = {'source': revision, 'projects': projects, 'cli_only': cli_only}
    (DESTINATION / 'manifest.json').write_text(
        json.dumps(manifest, indent=2, sort_keys=True) + '\n', encoding='utf-8'
    )


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('revision')
    freeze(parser.parse_args().revision)
